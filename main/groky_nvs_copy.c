#include "groky_nvs_copy.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "nvs_copy";

const char *const GROKY_NVS_COPY_NS[] = {
    "ux", "out", "wifi", "cfg", "face", "alarm", "voice", "sec", "ota", "ble", NULL,
};

static const char *copy_suffix(const char *ns)
{
    if (ns == NULL || strncmp(ns, GROKY_NVS_NS_PREFIX, strlen(GROKY_NVS_NS_PREFIX)) == 0) {
        return NULL;
    }
    size_t len = strlen(ns);
    for (size_t i = 0; GROKY_NVS_COPY_NS[i] != NULL; i++) {
        size_t slen = strlen(GROKY_NVS_COPY_NS[i]);
        if (len > slen + 1 && ns[len - slen - 1] == '_' && strcmp(ns + len - slen, GROKY_NVS_COPY_NS[i]) == 0) {
            return GROKY_NVS_COPY_NS[i];
        }
    }
    return NULL;
}

bool groky_nvs_copy_name(const char *old_ns, char *out, size_t out_len)
{
    const char *suffix = copy_suffix(old_ns);
    if (suffix == NULL || out == NULL || strlen(old_ns) + 1 > NVS_NS_NAME_MAX_SIZE) {
        return false;
    }
    size_t need = strlen(GROKY_NVS_NS_PREFIX) + strlen(suffix);
    if (need + 1 > out_len || need + 1 > NVS_NS_NAME_MAX_SIZE) {
        return false;
    }
    memcpy(out, GROKY_NVS_NS_PREFIX, strlen(GROKY_NVS_NS_PREFIX));
    memcpy(out + strlen(GROKY_NVS_NS_PREFIX), suffix, strlen(suffix) + 1);
    return true;
}

static esp_err_t copy_var(nvs_handle_t from, nvs_handle_t to, const char *key, nvs_type_t type)
{
    esp_err_t err;
    switch (type) {
#define COPY_INT(T, ctype, fn)                                  \
    case T: {                                                   \
        ctype v;                                                \
        err = nvs_get_##fn(from, key, &v);                      \
        return err == ESP_OK ? nvs_set_##fn(to, key, v) : err;  \
    }
    COPY_INT(NVS_TYPE_U8, uint8_t, u8)
    COPY_INT(NVS_TYPE_I8, int8_t, i8)
    COPY_INT(NVS_TYPE_U16, uint16_t, u16)
    COPY_INT(NVS_TYPE_I16, int16_t, i16)
    COPY_INT(NVS_TYPE_U32, uint32_t, u32)
    COPY_INT(NVS_TYPE_I32, int32_t, i32)
    COPY_INT(NVS_TYPE_U64, uint64_t, u64)
    COPY_INT(NVS_TYPE_I64, int64_t, i64)
#undef COPY_INT
    case NVS_TYPE_STR:
    case NVS_TYPE_BLOB: {
        size_t len = 0;
        err = type == NVS_TYPE_STR ? nvs_get_str(from, key, NULL, &len) : nvs_get_blob(from, key, NULL, &len);
        if (err != ESP_OK) {
            return err;
        }
        void *buf = malloc(len > 0 ? len : 1);
        if (buf == NULL) {
            return ESP_ERR_NO_MEM;
        }
        if (type == NVS_TYPE_STR) {
            err = nvs_get_str(from, key, buf, &len);
            if (err == ESP_OK) {
                err = nvs_set_str(to, key, buf);
            }
        } else {
            err = nvs_get_blob(from, key, buf, &len);
            if (err == ESP_OK) {
                err = nvs_set_blob(to, key, buf, len);
            }
        }
        free(buf);
        return err;
    }
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

typedef struct {
    char key[NVS_KEY_NAME_MAX_SIZE];
    nvs_type_t type;
} copy_key_t;

/* Copy one old namespace. ESP_OK when it is absent or fully copied. */
static esp_err_t migrate_ns(const char *old_ns, const char *groky, copy_key_t *keys)
{
    /* Collect the keys first: no writes while an iterator is open. */
    size_t count = 0;
    bool truncated = false;
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, old_ns, NVS_TYPE_ANY, &it);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        if (nvs_entry_info(it, &info) == ESP_OK) {
            if (count < GROKY_NVS_MIGRATE_MAX_KEYS) {
                memcpy(keys[count].key, info.key, sizeof(keys[count].key));
                keys[count].key[sizeof(keys[count].key) - 1] = '\0';
                keys[count].type = info.type;
                count++;
            } else {
                truncated = true;
            }
        }
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        return err;
    }
    if (count == 0) {
        return ESP_OK;
    }
    if (truncated) {
        ESP_LOGW(TAG, "%s has over %d keys, copying the first %d", old_ns, GROKY_NVS_MIGRATE_MAX_KEYS,
                 GROKY_NVS_MIGRATE_MAX_KEYS);
    }

    nvs_handle_t from;
    nvs_handle_t to;
    err = nvs_open(old_ns, NVS_READONLY, &from);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_open(groky, NVS_READWRITE, &to);
    if (err != ESP_OK) {
        nvs_close(from);
        return err;
    }
    int copied = 0;
    esp_err_t result = ESP_OK;
    for (size_t i = 0; i < count; i++) {
        esp_err_t have = nvs_find_key(to, keys[i].key, NULL);
        if (have == ESP_OK) {
            continue; /* the Groky value wins */
        }
        esp_err_t e = have == ESP_ERR_NVS_NOT_FOUND ? copy_var(from, to, keys[i].key, keys[i].type) : have;
        if (e == ESP_OK) {
            copied++;
        } else {
            ESP_LOGW(TAG, "%s/%s not copied: %s", old_ns, keys[i].key, esp_err_to_name(e));
            if (result == ESP_OK) {
                result = e;
            }
        }
    }
    esp_err_t c = nvs_commit(to);
    if (result == ESP_OK) {
        result = c;
    }
    nvs_close(to);
    nvs_close(from);
    if (copied > 0) {
        ESP_LOGI(TAG, "copied %d setting(s) from %s to %s", copied, old_ns, groky);
    }
    return result;
}

typedef char copy_ns_t[NVS_NS_NAME_MAX_SIZE];

static esp_err_t find_old_ns(copy_ns_t *names, size_t *count)
{
    *count = 0;
    nvs_iterator_t it = NULL;
    esp_err_t err = nvs_entry_find(NVS_DEFAULT_PART_NAME, NULL, NVS_TYPE_ANY, &it);
    esp_err_t result = ESP_OK;
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        if (nvs_entry_info(it, &info) == ESP_OK) {
            info.namespace_name[sizeof(info.namespace_name) - 1] = '\0';
            bool seen = copy_suffix(info.namespace_name) == NULL;
            for (size_t i = 0; i < *count && !seen; i++) {
                seen = strcmp(names[i], info.namespace_name) == 0;
            }
            if (!seen) {
                if (*count < GROKY_NVS_MIGRATE_MAX_NS) {
                    memcpy(names[*count], info.namespace_name, sizeof(names[0]));
                    (*count)++;
                } else {
                    result = ESP_ERR_NO_MEM;
                }
            }
        }
        err = nvs_entry_next(&it);
    }
    nvs_release_iterator(it);
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        return err;
    }
    return result;
}

static size_t prefix_len(const char *ns)
{
    return strlen(ns) - strlen(copy_suffix(ns)) - 1;
}

static int prefix_votes(const copy_ns_t *names, size_t count, const char *ns)
{
    int votes = 0;
    size_t plen = prefix_len(ns);
    for (size_t i = 0; i < count; i++) {
        if (prefix_len(names[i]) == plen && strncmp(names[i], ns, plen) == 0) {
            votes++;
        }
    }
    return votes;
}

esp_err_t groky_nvs_copy_settings(void)
{
    nvs_handle_t meta;
    uint8_t done = 0;
    if (nvs_open(GROKY_NVS_MIGRATE_NS, NVS_READONLY, &meta) == ESP_OK) {
        esp_err_t got = nvs_get_u8(meta, GROKY_NVS_MIGRATE_KEY, &done);
        nvs_close(meta);
        if (got == ESP_OK && done != 0) {
            return ESP_OK;
        }
    }

    copy_ns_t *names = calloc(GROKY_NVS_MIGRATE_MAX_NS, sizeof(*names));
    copy_key_t *keys = calloc(GROKY_NVS_MIGRATE_MAX_KEYS, sizeof(*keys));
    if (names == NULL || keys == NULL) {
        free(names);
        free(keys);
        return ESP_ERR_NO_MEM;
    }
    size_t count = 0;
    esp_err_t result = find_old_ns(names, &count);
    const bool scanned = result == ESP_OK;
    for (size_t i = 0; scanned && GROKY_NVS_COPY_NS[i] != NULL; i++) {
        const char *old_ns = NULL;
        int best = 0;
        bool tied = false;
        for (size_t n = 0; n < count; n++) {
            if (copy_suffix(names[n]) != GROKY_NVS_COPY_NS[i]) {
                continue;
            }
            int votes = prefix_votes(names, count, names[n]);
            if (votes > best) {
                best = votes;
                old_ns = names[n];
                tied = false;
            } else if (votes == best) {
                tied = true;
            }
        }
        if (old_ns == NULL) {
            continue;
        }
        if (tied) {
            ESP_LOGW(TAG, "several namespaces end in _%s, none copied", GROKY_NVS_COPY_NS[i]);
            continue;
        }
        char groky[NVS_NS_NAME_MAX_SIZE];
        if (!groky_nvs_copy_name(old_ns, groky, sizeof(groky))) {
            continue;
        }
        esp_err_t err = migrate_ns(old_ns, groky, keys);
        if (err != ESP_OK && result == ESP_OK) {
            ESP_LOGW(TAG, "%s: %s", old_ns, esp_err_to_name(err));
            result = err;
        }
    }
    free(keys);
    free(names);
    if (result != ESP_OK) {
        return result;
    }

    esp_err_t err = nvs_open(GROKY_NVS_MIGRATE_NS, NVS_READWRITE, &meta);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(meta, GROKY_NVS_MIGRATE_KEY, 1);
    if (err == ESP_OK) {
        err = nvs_commit(meta);
    }
    nvs_close(meta);
    return err;
}
