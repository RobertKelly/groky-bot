/* Host test for main/groky_nvs_copy.c: settings saved under the old
 * NVS namespaces are copied to the groky_ ones once.
 *
 * Build: gcc -Wall -Werror -I tests/nvs_stub -I main tests/test_nvs_copy.c main/groky_nvs_copy.c
 * The NVS API below is an in-memory fake with the IDF semantics the
 * migration relies on (read-only open of a missing namespace fails, writes
 * need a read-write handle). */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "groky_nvs_copy.h"
#include "nvs.h"

static int s_failed;

static void expect(const char *name, bool cond)
{
    printf("%s %s\n", cond ? "ok" : "FAIL", name);
    if (!cond) {
        s_failed++;
    }
}

const char *esp_err_to_name(esp_err_t code)
{
    return code == ESP_OK ? "ESP_OK" : "error";
}

/* ---- in-memory NVS ---- */

#define MAX_ENTRIES 256
#define MAX_NS 32
#define MAX_HANDLES 16

typedef struct {
    bool used;
    char ns[NVS_NS_NAME_MAX_SIZE];
    char key[NVS_KEY_NAME_MAX_SIZE];
    nvs_type_t type;
    unsigned char data[128];
    size_t len;
} entry_t;

static entry_t s_entries[MAX_ENTRIES];
static char s_ns[MAX_NS][NVS_NS_NAME_MAX_SIZE];
static int s_ns_count;
static struct {
    bool open;
    int ns;
    nvs_open_mode_t mode;
} s_handles[MAX_HANDLES];
static int s_open_iterators;
static int s_writes_under_iterator;
static const char *s_fail_set_key; /* a set of this key fails */

struct nvs_opaque_iterator_t {
    bool all;
    char ns[NVS_NS_NAME_MAX_SIZE];
    int at;
};

static void nvs_reset(void)
{
    memset(s_entries, 0, sizeof(s_entries));
    memset(s_handles, 0, sizeof(s_handles));
    s_ns_count = 0;
    s_open_iterators = 0;
    s_writes_under_iterator = 0;
    s_fail_set_key = NULL;
}

static int ns_index(const char *ns, bool create)
{
    for (int i = 0; i < s_ns_count; i++) {
        if (strcmp(s_ns[i], ns) == 0) {
            return i;
        }
    }
    if (!create || s_ns_count == MAX_NS || strlen(ns) >= NVS_NS_NAME_MAX_SIZE) {
        return -1;
    }
    snprintf(s_ns[s_ns_count], sizeof(s_ns[0]), "%s", ns);
    return s_ns_count++;
}

static entry_t *find(const char *ns, const char *key)
{
    for (int i = 0; i < MAX_ENTRIES; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].ns, ns) == 0 && strcmp(s_entries[i].key, key) == 0) {
            return &s_entries[i];
        }
    }
    return NULL;
}

static esp_err_t raw_set(const char *ns, const char *key, nvs_type_t type, const void *data, size_t len)
{
    entry_t *e = find(ns, key);
    if (e == NULL) {
        for (int i = 0; i < MAX_ENTRIES && e == NULL; i++) {
            if (!s_entries[i].used) {
                e = &s_entries[i];
            }
        }
    }
    if (e == NULL || len > sizeof(e->data) || strlen(key) >= NVS_KEY_NAME_MAX_SIZE) {
        return ESP_FAIL;
    }
    ns_index(ns, true);
    e->used = true;
    snprintf(e->ns, sizeof(e->ns), "%s", ns);
    snprintf(e->key, sizeof(e->key), "%s", key);
    e->type = type;
    memcpy(e->data, data, len);
    e->len = len;
    return ESP_OK;
}

static const char *handle_ns(nvs_handle_t h)
{
    if (h == 0 || h > MAX_HANDLES || !s_handles[h - 1].open) {
        return NULL;
    }
    return s_ns[s_handles[h - 1].ns];
}

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle)
{
    int ns = ns_index(namespace_name, open_mode == NVS_READWRITE);
    if (ns < 0) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    for (int i = 0; i < MAX_HANDLES; i++) {
        if (!s_handles[i].open) {
            s_handles[i].open = true;
            s_handles[i].ns = ns;
            s_handles[i].mode = open_mode;
            *out_handle = (nvs_handle_t)(i + 1);
            return ESP_OK;
        }
    }
    return ESP_FAIL;
}

void nvs_close(nvs_handle_t h)
{
    if (h >= 1 && h <= MAX_HANDLES) {
        s_handles[h - 1].open = false;
    }
}

esp_err_t nvs_commit(nvs_handle_t h)
{
    return handle_ns(h) != NULL ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t nvs_find_key(nvs_handle_t h, const char *key, nvs_type_t *out_type)
{
    const char *ns = handle_ns(h);
    entry_t *e = ns != NULL ? find(ns, key) : NULL;
    if (e == NULL) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (out_type != NULL) {
        *out_type = e->type;
    }
    return ESP_OK;
}

static esp_err_t h_get(nvs_handle_t h, const char *key, nvs_type_t type, void *out, size_t *len)
{
    const char *ns = handle_ns(h);
    entry_t *e = ns != NULL ? find(ns, key) : NULL;
    if (e == NULL || e->type != type) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (out == NULL) {
        *len = e->len;
        return ESP_OK;
    }
    if (*len < e->len) {
        return ESP_FAIL;
    }
    memcpy(out, e->data, e->len);
    *len = e->len;
    return ESP_OK;
}

static esp_err_t h_set(nvs_handle_t h, const char *key, nvs_type_t type, const void *data, size_t len)
{
    const char *ns = handle_ns(h);
    if (ns == NULL || s_handles[h - 1].mode != NVS_READWRITE) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_open_iterators > 0) {
        s_writes_under_iterator++;
    }
    if (s_fail_set_key != NULL && strcmp(key, s_fail_set_key) == 0) {
        return ESP_FAIL;
    }
    return raw_set(ns, key, type, data, len);
}

#define INT_API(fn, ctype, T)                                               \
    esp_err_t nvs_get_##fn(nvs_handle_t h, const char *key, ctype *out)     \
    {                                                                       \
        size_t len = sizeof(*out);                                          \
        return h_get(h, key, T, out, &len);                                 \
    }                                                                       \
    esp_err_t nvs_set_##fn(nvs_handle_t h, const char *key, ctype v)        \
    {                                                                       \
        return h_set(h, key, T, &v, sizeof(v));                             \
    }
INT_API(u8, uint8_t, NVS_TYPE_U8)
INT_API(i8, int8_t, NVS_TYPE_I8)
INT_API(u16, uint16_t, NVS_TYPE_U16)
INT_API(i16, int16_t, NVS_TYPE_I16)
INT_API(u32, uint32_t, NVS_TYPE_U32)
INT_API(i32, int32_t, NVS_TYPE_I32)
INT_API(u64, uint64_t, NVS_TYPE_U64)
INT_API(i64, int64_t, NVS_TYPE_I64)

esp_err_t nvs_get_str(nvs_handle_t h, const char *key, char *out, size_t *length)
{
    return h_get(h, key, NVS_TYPE_STR, out, length);
}

esp_err_t nvs_set_str(nvs_handle_t h, const char *key, const char *value)
{
    return h_set(h, key, NVS_TYPE_STR, value, strlen(value) + 1);
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *length)
{
    return h_get(h, key, NVS_TYPE_BLOB, out, length);
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *value, size_t length)
{
    return h_set(h, key, NVS_TYPE_BLOB, value, length);
}

static esp_err_t iter_seek(nvs_iterator_t it)
{
    for (; it->at < MAX_ENTRIES; it->at++) {
        if (s_entries[it->at].used && (it->all || strcmp(s_entries[it->at].ns, it->ns) == 0)) {
            return ESP_OK;
        }
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_entry_find(const char *part_name, const char *namespace_name, nvs_type_t type,
                         nvs_iterator_t *output_iterator)
{
    (void)type;
    *output_iterator = NULL;
    if (part_name == NULL || strcmp(part_name, NVS_DEFAULT_PART_NAME) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_iterator_t it = calloc(1, sizeof(*it));
    it->all = namespace_name == NULL;
    snprintf(it->ns, sizeof(it->ns), "%s", it->all ? "" : namespace_name);
    if (iter_seek(it) != ESP_OK) {
        free(it);
        return ESP_ERR_NVS_NOT_FOUND;
    }
    s_open_iterators++;
    *output_iterator = it;
    return ESP_OK;
}

esp_err_t nvs_entry_next(nvs_iterator_t *iterator)
{
    (*iterator)->at++;
    if (iter_seek(*iterator) != ESP_OK) {
        free(*iterator);
        *iterator = NULL;
        s_open_iterators--;
        return ESP_ERR_NVS_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t nvs_entry_info(const nvs_iterator_t iterator, nvs_entry_info_t *out_info)
{
    const entry_t *e = &s_entries[iterator->at];
    snprintf(out_info->namespace_name, sizeof(out_info->namespace_name), "%s", e->ns);
    snprintf(out_info->key, sizeof(out_info->key), "%s", e->key);
    out_info->type = e->type;
    return ESP_OK;
}

void nvs_release_iterator(nvs_iterator_t iterator)
{
    if (iterator != NULL) {
        free(iterator);
        s_open_iterators--;
    }
}

/* ---- helpers ---- */

static void put_str(const char *ns, const char *key, const char *v)
{
    raw_set(ns, key, NVS_TYPE_STR, v, strlen(v) + 1);
}

static void put_u8(const char *ns, const char *key, uint8_t v)
{
    raw_set(ns, key, NVS_TYPE_U8, &v, 1);
}

static bool has_str(const char *ns, const char *key, const char *v)
{
    entry_t *e = find(ns, key);
    return e != NULL && e->type == NVS_TYPE_STR && strcmp((const char *)e->data, v) == 0;
}

static bool has_u8(const char *ns, const char *key, uint8_t v)
{
    entry_t *e = find(ns, key);
    return e != NULL && e->type == NVS_TYPE_U8 && e->data[0] == v;
}

static void drop(const char *ns, const char *key)
{
    entry_t *e = find(ns, key);
    if (e != NULL) {
        e->used = false;
    }
}

static char s_old_wifi[NVS_NS_NAME_MAX_SIZE];
static char s_old_ux[NVS_NS_NAME_MAX_SIZE];
static char s_old_cfg[NVS_NS_NAME_MAX_SIZE];
static char s_old_alarm[NVS_NS_NAME_MAX_SIZE];
static char s_old_sec[NVS_NS_NAME_MAX_SIZE];

static void seed_old_settings(void)
{
    put_str(s_old_wifi, "ssid", "home");
    put_str(s_old_wifi, "pass", "secret");
    put_str(s_old_cfg, "url", "http://host.example:8787");
    put_u8(s_old_ux, "volume", 40);
    put_u8(s_old_ux, "dim", 1);
    int32_t neg = -7;
    raw_set(s_old_ux, "tz", NVS_TYPE_I32, &neg, sizeof(neg));
    uint64_t big = 0x0102030405060708ull;
    raw_set(s_old_ux, "stamp", NVS_TYPE_U64, &big, sizeof(big));
    unsigned char blob[5] = {1, 2, 3, 0, 9};
    raw_set(s_old_alarm, "state", NVS_TYPE_BLOB, blob, sizeof(blob));
    put_str(s_old_sec, "key", "device-key");
}

int main(void)
{
    char out[NVS_NS_NAME_MAX_SIZE];

    snprintf(s_old_wifi, sizeof(s_old_wifi), "legacy_wifi");
    snprintf(s_old_ux, sizeof(s_old_ux), "legacy_ux");
    snprintf(s_old_cfg, sizeof(s_old_cfg), "legacy_cfg");
    snprintf(s_old_alarm, sizeof(s_old_alarm), "legacy_alarm");
    snprintf(s_old_sec, sizeof(s_old_sec), "legacy_sec");

    /* Name mapping. */
    expect("wifi maps to groky_wifi", groky_nvs_copy_name(s_old_wifi, out, sizeof(out)) &&
                                          strcmp(out, "groky_wifi") == 0);
    expect("alarm maps to groky_alarm", groky_nvs_copy_name(s_old_alarm, out, sizeof(out)) &&
                                            strcmp(out, "groky_alarm") == 0);
    expect("any prefix maps", groky_nvs_copy_name("x_ota", out, sizeof(out)) && strcmp(out, "groky_ota") == 0);
    expect("a groky_ name is not an old name", !groky_nvs_copy_name("groky_wifi", out, sizeof(out)));
    expect("an empty prefix is not an old name", !groky_nvs_copy_name("_wifi", out, sizeof(out)));
    expect("a bare suffix is not an old name", !groky_nvs_copy_name("wifi", out, sizeof(out)));
    expect("an unknown suffix is not an old name", !groky_nvs_copy_name("ml_config", out, sizeof(out)));
    expect("a suffix must follow an underscore", !groky_nvs_copy_name("legacywifi", out, sizeof(out)));
    expect("NULL is not an old name", !groky_nvs_copy_name(NULL, out, sizeof(out)));
    expect("a short buffer is refused", !groky_nvs_copy_name(s_old_wifi, out, 5));
    char big[40];
    expect("a name over 15 characters is refused", !groky_nvs_copy_name("averyverylong_wifi", big, sizeof(big)));
    for (int i = 0; GROKY_NVS_COPY_NS[i] != NULL; i++) {
        char old_ns[40];
        snprintf(old_ns, sizeof(old_ns), "legacy_%s", GROKY_NVS_COPY_NS[i]);
        expect("every old namespace fits NVS", strlen(old_ns) < NVS_NS_NAME_MAX_SIZE &&
                                                      groky_nvs_copy_name(old_ns, out, sizeof(out)));
    }

    /* A device with old settings: everything is copied, Groky values win. */
    nvs_reset();
    seed_old_settings();
    put_u8("groky_ux", "volume", 75); /* already set in groky_ux */
    expect("migration succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("wifi ssid copied", has_str("groky_wifi", "ssid", "home"));
    expect("wifi password copied", has_str("groky_wifi", "pass", "secret"));
    expect("cfg string copied", has_str("groky_cfg", "url", "http://host.example:8787"));
    expect("device key copied", has_str("groky_sec", "key", "device-key"));
    expect("u8 copied", has_u8("groky_ux", "dim", 1));
    expect("a Groky value is not overwritten", has_u8("groky_ux", "volume", 75));
    entry_t *e = find("groky_ux", "tz");
    expect("i32 copied", e != NULL && e->type == NVS_TYPE_I32 && *(int32_t *)e->data == -7);
    e = find("groky_ux", "stamp");
    expect("u64 copied", e != NULL && e->type == NVS_TYPE_U64 && *(uint64_t *)e->data == 0x0102030405060708ull);
    e = find("groky_alarm", "state");
    expect("blob copied byte for byte", e != NULL && e->type == NVS_TYPE_BLOB && e->len == 5 &&
                                            memcmp(e->data, (unsigned char[]){1, 2, 3, 0, 9}, 5) == 0);
    expect("old settings are left in place", has_str(s_old_wifi, "ssid", "home"));
    expect("marker set", has_u8(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY, 1));
    expect("no NVS writes while an iterator is open", s_writes_under_iterator == 0);
    expect("every iterator released", s_open_iterators == 0);

    /* Runs once: a setting the user cleared later stays cleared. */
    drop("groky_wifi", "ssid");
    expect("second run succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("a cleared setting is not copied back", find("groky_wifi", "ssid") == NULL);

    /* A new device: nothing to copy, the marker is still set. */
    nvs_reset();
    expect("fresh device succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("fresh device gets the marker", has_u8(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY, 1));
    expect("fresh device has no groky_wifi", find("groky_wifi", "ssid") == NULL);

    /* A failed copy leaves no marker, and the next boot finishes it. */
    nvs_reset();
    seed_old_settings();
    s_fail_set_key = "pass";
    expect("a failed copy is reported", groky_nvs_copy_settings() != ESP_OK);
    expect("no marker after a failed copy", find(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY) == NULL);
    expect("other keys were still copied", has_str("groky_wifi", "ssid", "home") &&
                                               has_str("groky_cfg", "url", "http://host.example:8787"));
    s_fail_set_key = NULL;
    expect("retry succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("retry copies the missing key", has_str("groky_wifi", "pass", "secret"));
    expect("retry sets the marker", has_u8(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY, 1));

    /* Another component's namespaces are not touched. */
    nvs_reset();
    seed_old_settings();
    put_str("ml_config", "k", "v");
    put_str("microlink", "k", "v");
    expect("foreign namespaces succeed", groky_nvs_copy_settings() == ESP_OK);
    expect("ml_config not copied", find("groky_config", "k") == NULL && find("groky_microlink", "k") == NULL);

    /* Two old names for one suffix: the prefix with more namespaces wins. */
    nvs_reset();
    seed_old_settings();
    put_str("legacy_ota", "slot", "old");
    put_str("other_ota", "slot", "foreign");
    expect("majority succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("the prefix with more namespaces is copied", has_str("groky_ota", "slot", "old"));
    expect("majority still copies the rest", has_str("groky_wifi", "ssid", "home"));

    /* A tie copies nothing for that suffix, the rest is copied once. */
    nvs_reset();
    seed_old_settings();
    put_str("aa_ble", "peer", "a");
    put_str("bb_ble", "peer", "b");
    expect("tie succeeds", groky_nvs_copy_settings() == ESP_OK);
    expect("a tied suffix is not copied", find("groky_ble", "peer") == NULL);
    expect("tie still copies the rest", has_str("groky_wifi", "ssid", "home"));
    expect("tie sets the marker", has_u8(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY, 1));
    expect("tied namespaces are left in place", has_str("aa_ble", "peer", "a") && has_str("bb_ble", "peer", "b"));

    /* Too many candidate namespaces: nothing copied, no marker. */
    nvs_reset();
    seed_old_settings();
    for (int i = 0; i <= GROKY_NVS_MIGRATE_MAX_NS; i++) {
        char ns[NVS_NS_NAME_MAX_SIZE];
        snprintf(ns, sizeof(ns), "p%d_face", i);
        put_u8(ns, "k", 1);
    }
    expect("too many namespaces is reported", groky_nvs_copy_settings() != ESP_OK);
    expect("too many namespaces copies nothing", find("groky_wifi", "ssid") == NULL);
    expect("too many namespaces leaves no marker", find(GROKY_NVS_MIGRATE_NS, GROKY_NVS_MIGRATE_KEY) == NULL);
    expect("scan releases every iterator", s_open_iterators == 0);

    if (s_failed) {
        printf("%d failed\n", s_failed);
        return 1;
    }
    printf("nvs settings copy checks passed\n");
    return 0;
}
