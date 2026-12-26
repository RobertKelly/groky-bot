#include "key_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "mbedtls/gcm.h"
#include "mbedtls/sha256.h"
#include "nvs.h"

#include "internal_call.h"

/* Never log a key value, the device secret, the derived key or the setup
 * token. Names, counts and error codes only. */
static const char *TAG = "keys";

#define NS_KEYS "groky_keys"   /* one encrypted blob per key */
#define NS_META "groky_kmeta"  /* device secret + setup token */
#define META_SECRET "secret"
#define META_SETUP "setup"

/* NVS key names are limited to 15 characters. */
static const char *const NVS_KEY[KEY_SETUP_COUNT] = {
    [KEY_SETUP_XAI_API_KEY] = "xai",
    [KEY_SETUP_GROKBOT_WEBHOOK_URL] = "wh_url",
    [KEY_SETUP_GROKBOT_WEBHOOK_AUTH] = "wh_auth",
    [KEY_SETUP_SPEAK_TOKEN] = "speak_tok",
};

static SemaphoreHandle_t s_lock;
static bool s_ready;
static bool s_have_key;
static uint8_t s_key[32];
static uint32_t s_bits;
static volatile uint32_t s_generation;
static char s_token[KEY_SETUP_TOKEN_MAX + 1];
/* SHA-256 of stored values that requests are checked against (speak
 * token, webhook secret), filled on first use, dropped on any write. A
 * compare then needs no NVS read or decrypt. Digests only, never values. */
static uint8_t s_digest[KEY_SETUP_COUNT][32];
static uint32_t s_digest_bits;

/* ---- mbedTLS glue ------------------------------------------------------ */

static mbedtls_gcm_context *gcm_new(const uint8_t key[32])
{
    mbedtls_gcm_context *g = heap_caps_malloc(sizeof(*g), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (g == NULL) {
        return NULL;
    }
    mbedtls_gcm_init(g);
    if (mbedtls_gcm_setkey(g, MBEDTLS_CIPHER_ID_AES, key, 256) != 0) {
        mbedtls_gcm_free(g);
        free(g);
        return NULL;
    }
    return g;
}

static void gcm_done(mbedtls_gcm_context *g)
{
    mbedtls_gcm_free(g);
    free(g);
}

static int m_gcm_encrypt(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                         size_t aad_len, const uint8_t *in, size_t len, uint8_t *out, uint8_t tag[16])
{
    (void)ctx;
    mbedtls_gcm_context *g = gcm_new(key);
    if (g == NULL) {
        return -1;
    }
    int rc = mbedtls_gcm_crypt_and_tag(g, MBEDTLS_GCM_ENCRYPT, len, iv, 12, aad, aad_len, in, out,
                                       KEY_SETUP_TAG_LEN, tag);
    gcm_done(g);
    return rc == 0 ? 0 : -1;
}

static int m_gcm_decrypt(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                         size_t aad_len, const uint8_t *in, size_t len, const uint8_t tag[16], uint8_t *out)
{
    (void)ctx;
    mbedtls_gcm_context *g = gcm_new(key);
    if (g == NULL) {
        return -1;
    }
    int rc = mbedtls_gcm_auth_decrypt(g, len, iv, 12, aad, aad_len, tag, KEY_SETUP_TAG_LEN, in, out);
    gcm_done(g);
    return rc == 0 ? 0 : -1;
}

static int m_sha256(void *ctx, const uint8_t *in, size_t len, uint8_t out[32])
{
    (void)ctx;
    return mbedtls_sha256(in, len, out, 0) == 0 ? 0 : -1;
}

static int m_random(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    /* ESP32-P4 keeps the SAR ADC entropy source on after boot, so this is
     * the hardware TRNG (see the IDF "Random Number Generation" page). */
    esp_fill_random(out, len);
    return 0;
}

static const key_setup_crypto_t CRYPTO = {
    .ctx = NULL,
    .gcm_encrypt = m_gcm_encrypt,
    .gcm_decrypt = m_gcm_decrypt,
    .sha256 = m_sha256,
    .random = m_random,
};

/* ---- helpers (internal stack only) ------------------------------------ */

static void lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

static uint32_t read_bits(void)
{
    uint32_t bits = 0;
    nvs_handle_t h;
    if (nvs_open(NS_KEYS, NVS_READONLY, &h) != ESP_OK) {
        return 0; /* namespace not made yet: nothing stored */
    }
    for (int i = 0; i < KEY_SETUP_COUNT; i++) {
        size_t n = 0;
        if (nvs_get_blob(h, NVS_KEY[i], NULL, &n) == ESP_OK && n > KEY_SETUP_BLOB_OVERHEAD) {
            bits |= 1u << i;
        }
    }
    nvs_close(h);
    return bits;
}

/* Load the device secret and derive s_key. With make, a missing secret is
 * created (never replaced: an existing secret that cannot be used is an
 * error, so stored keys are not orphaned by a transient failure). */
static esp_err_t load_key(bool make)
{
    if (s_have_key) {
        return ESP_OK;
    }
    uint8_t mac[6];
    esp_err_t err = esp_efuse_mac_get_default(mac);
    if (err != ESP_OK) {
        return err;
    }
    nvs_handle_t h;
    err = nvs_open(NS_META, make ? NVS_READWRITE : NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t secret[32];
    size_t n = sizeof(secret);
    err = nvs_get_blob(h, META_SECRET, secret, &n);
    if (err == ESP_OK && n != sizeof(secret)) {
        err = ESP_ERR_INVALID_SIZE;
    } else if (err == ESP_ERR_NVS_NOT_FOUND && make) {
        esp_fill_random(secret, sizeof(secret));
        err = nvs_set_blob(h, META_SECRET, secret, sizeof(secret));
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "device secret created");
        }
    }
    nvs_close(h);
    if (err == ESP_OK) {
        err = key_setup_derive_key(&CRYPTO, secret, mac, sizeof(mac), s_key) == 0 ? ESP_OK : ESP_FAIL;
        s_have_key = err == ESP_OK;
    }
    key_setup_wipe(secret, sizeof(secret));
    return err;
}

static esp_err_t write_token(const char *token)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_META, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, META_SETUP, token);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static esp_err_t new_token(void)
{
    char t[KEY_SETUP_TOKEN_HEX + 1];
    if (key_setup_new_token(&CRYPTO, t, sizeof(t)) != 0) {
        return ESP_FAIL;
    }
    esp_err_t err = write_token(t);
    if (err == ESP_OK) {
        if (key_setup_token_replace(s_token, sizeof(s_token), t) != 0) {
            err = ESP_FAIL;
        }
    }
    key_setup_wipe(t, sizeof(t));
    return err;
}

/* ---- jobs (run_on_internal_stack) ------------------------------------- */

static esp_err_t init_job(void *arg)
{
    (void)arg;
    nvs_handle_t h;
    bool have_token = false;
    if (nvs_open(NS_META, NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof(s_token);
        have_token = nvs_get_str(h, META_SETUP, s_token, &n) == ESP_OK &&
                     key_setup_token_valid(s_token);
        nvs_close(h);
    }
    if (!have_token) {
        memset(s_token, 0, sizeof(s_token));
        esp_err_t err = new_token();
        if (err != ESP_OK) {
            return err;
        }
        ESP_LOGI(TAG, "setup token created (USB console: keysetup token)");
    }
    s_bits = read_bits();
    esp_err_t err = load_key(false);
    if (err == ESP_ERR_NVS_NOT_FOUND && s_bits != 0) {
        /* Blobs without the secret that sealed them can never open. */
        nvs_handle_t kh;
        if (nvs_open(NS_KEYS, NVS_READWRITE, &kh) == ESP_OK) {
            nvs_erase_all(kh);
            nvs_commit(kh);
            nvs_close(kh);
        }
        ESP_LOGW(TAG, "no device secret: cleared %d unreadable key(s)", __builtin_popcount(s_bits));
        s_bits = read_bits();
    } else if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "device key: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

static esp_err_t apply_job(void *arg)
{
    const key_setup_req_t *req = arg;
    bool need_key = false;
    for (int i = 0; i < req->count; i++) {
        need_key |= !req->items[i].clear;
    }
    if (need_key) {
        esp_err_t err = load_key(true);
        if (err != ESP_OK) {
            return err;
        }
    }
    uint8_t *plain = heap_caps_malloc(KEY_SETUP_VALUE_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *blob = heap_caps_malloc(KEY_SETUP_BLOB_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    nvs_handle_t h = 0;
    esp_err_t err = (plain == NULL || blob == NULL) ? ESP_ERR_NO_MEM : nvs_open(NS_KEYS, NVS_READWRITE, &h);
    bool opened = err == ESP_OK;
    for (int i = 0; err == ESP_OK && i < req->count; i++) {
        const key_setup_item_t *it = &req->items[i];
        if (key_setup_name(it->id) == NULL) {
            err = ESP_ERR_INVALID_ARG;
            break;
        }
        if (it->clear) {
            err = nvs_erase_key(h, NVS_KEY[it->id]);
            if (err == ESP_ERR_NVS_NOT_FOUND) {
                err = ESP_OK;
            }
            continue;
        }
        if (!key_setup_value_ok(it->id, it->value, it->len)) {
            err = ESP_ERR_INVALID_ARG;
            break;
        }
        size_t bl = 0;
        memcpy(plain, it->value, it->len);
        if (key_setup_seal(&CRYPTO, s_key, it->id, plain, it->len, blob, KEY_SETUP_BLOB_MAX, &bl) != 0) {
            err = ESP_FAIL;
        } else {
            err = nvs_set_blob(h, NVS_KEY[it->id], blob, bl);
        }
        key_setup_wipe(plain, it->len);
    }
    if (opened) {
        esp_err_t c = nvs_commit(h);
        if (err == ESP_OK) {
            err = c;
        }
        nvs_close(h);
    }
    if (blob != NULL) {
        key_setup_wipe(blob, KEY_SETUP_BLOB_MAX);
    }
    free(plain);
    free(blob);
    s_bits = read_bits();
    s_digest_bits = 0;
    key_setup_wipe(s_digest, sizeof(s_digest));
    return err;
}

typedef struct {
    int id;
    char *out;
    size_t cap;
    size_t len;
} get_job_t;

static esp_err_t get_job(void *arg)
{
    get_job_t *job = arg;
    esp_err_t err = load_key(false);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t *blob = heap_caps_malloc(KEY_SETUP_BLOB_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *plain = heap_caps_malloc(KEY_SETUP_VALUE_MAX, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    nvs_handle_t h;
    err = (blob == NULL || plain == NULL) ? ESP_ERR_NO_MEM : nvs_open(NS_KEYS, NVS_READONLY, &h);
    if (err == ESP_OK) {
        size_t bl = KEY_SETUP_BLOB_MAX;
        err = nvs_get_blob(h, NVS_KEY[job->id], blob, &bl);
        nvs_close(h);
        size_t pl = 0;
        if (err == ESP_OK &&
            key_setup_open(&CRYPTO, s_key, job->id, blob, bl, plain, KEY_SETUP_VALUE_MAX, &pl) != 0) {
            err = ESP_ERR_INVALID_CRC;
        }
        if (err == ESP_OK && pl + 1 > job->cap) {
            err = ESP_ERR_INVALID_SIZE;
        }
        if (err == ESP_OK) {
            memcpy(job->out, plain, pl);
            job->out[pl] = '\0';
            job->len = pl;
        }
        key_setup_wipe(plain, KEY_SETUP_VALUE_MAX);
    }
    free(blob);
    free(plain);
    return err;
}

/* get_job, then keep only the value's SHA-256 in s_digest[id]. */
static esp_err_t digest_job(void *arg)
{
    int id = *(const int *)arg;
    /* PSRAM: only read here (no flash write runs while it is touched). */
    char *val = heap_caps_malloc(KEY_SETUP_VALUE_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (val == NULL) {
        return ESP_ERR_NO_MEM;
    }
    get_job_t job = {.id = id, .out = val, .cap = KEY_SETUP_VALUE_MAX + 1, .len = 0};
    esp_err_t err = get_job(&job);
    if (err == ESP_OK) {
        err = mbedtls_sha256((const uint8_t *)val, job.len, s_digest[id], 0) == 0 ? ESP_OK : ESP_FAIL;
    }
    if (err == ESP_OK) {
        s_digest_bits |= 1u << id;
    }
    key_setup_wipe(val, KEY_SETUP_VALUE_MAX + 1);
    free(val);
    return err;
}

static esp_err_t rotate_job(void *arg)
{
    (void)arg;
    return new_token();
}

static esp_err_t set_token_job(void *arg)
{
    const char *token = arg;
    if (!key_setup_token_valid(token)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = write_token(token);
    if (err == ESP_OK) {
        if (key_setup_token_replace(s_token, sizeof(s_token), token) != 0) {
            return ESP_FAIL;
        }
    }
    return err;
}

/* ---- public ----------------------------------------------------------- */

void key_store_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGW(TAG, "key store off: no memory");
            return;
        }
    }
    lock();
    esp_err_t err = run_on_internal_stack(init_job, NULL);
    s_ready = err == ESP_OK;
    uint32_t bits = s_bits;
    unlock();
    if (!s_ready) {
        ESP_LOGW(TAG, "key store off: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(TAG, "key store ready (%d of %d set)", __builtin_popcount(bits), KEY_SETUP_COUNT);
}

bool key_store_ready(void)
{
    return s_ready;
}

uint32_t key_store_status_bits(void)
{
    if (!s_ready) {
        return 0;
    }
    lock();
    uint32_t bits = s_bits;
    unlock();
    return bits;
}

bool key_store_is_set(int id)
{
    return key_setup_name(id) != NULL && (key_store_status_bits() & (1u << id)) != 0;
}

esp_err_t key_store_apply(const key_setup_req_t *req)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (req == NULL || req->count <= 0 || req->count > KEY_SETUP_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    esp_err_t err = run_on_internal_stack(apply_job, (void *)req);
    s_generation++;
    unlock();
    return err;
}

uint32_t key_store_generation(void)
{
    return s_generation;
}

esp_err_t key_store_get(int id, char *out, size_t cap, size_t *len)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (key_setup_name(id) == NULL || out == NULL || cap == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    get_job_t job = {.id = id, .out = out, .cap = cap, .len = 0};
    lock();
    esp_err_t err = run_on_internal_stack(get_job, &job);
    unlock();
    if (err != ESP_OK) {
        out[0] = '\0';
        return err;
    }
    if (len != NULL) {
        *len = job.len;
    }
    return ESP_OK;
}

bool key_store_value_eq(int id, const char *got)
{
    if (!s_ready || key_setup_name(id) == NULL || got == NULL || got[0] == '\0' ||
        strlen(got) > KEY_SETUP_VALUE_MAX) {
        return false;
    }
    uint8_t want[32];
    bool have = false;
    lock();
    if ((s_bits & (1u << id)) != 0) {
        if ((s_digest_bits & (1u << id)) == 0) {
            (void)run_on_internal_stack(digest_job, &id);
        }
        have = (s_digest_bits & (1u << id)) != 0;
        if (have) {
            memcpy(want, s_digest[id], sizeof(want));
        }
    }
    unlock();
    if (!have) {
        return false; /* unset (or unreadable): never a match */
    }
    uint8_t h[32];
    bool ok = mbedtls_sha256((const uint8_t *)got, strlen(got), h, 0) == 0;
    unsigned diff = ok ? 0u : 1u;
    for (size_t i = 0; i < sizeof(h); i++) {
        diff |= (unsigned)(h[i] ^ want[i]);
    }
    key_setup_wipe(h, sizeof(h));
    key_setup_wipe(want, sizeof(want));
    return diff == 0;
}

bool key_store_setup_token_ok(const char *got)
{
    if (!s_ready) {
        return false;
    }
    lock();
    bool ok = key_setup_token_eq(got, s_token);
    unlock();
    return ok;
}

esp_err_t key_store_copy_setup_token(char *out, size_t cap)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (out == NULL || cap < sizeof(s_token)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    memcpy(out, s_token, sizeof(s_token));
    unlock();
    return ESP_OK;
}

esp_err_t key_store_rotate_setup_token(void)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    lock();
    esp_err_t err = run_on_internal_stack(rotate_job, NULL);
    unlock();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "setup token rotated");
    }
    return err;
}

esp_err_t key_store_set_setup_token(const char *token)
{
    if (!s_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!key_setup_token_valid(token)) {
        return ESP_ERR_INVALID_ARG;
    }
    lock();
    esp_err_t err = run_on_internal_stack(set_token_job, (void *)token);
    unlock();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "setup token set");
    }
    return err;
}
