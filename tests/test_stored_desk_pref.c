#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "nvs.h"
#include "ux_prefs.h"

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

#define MAX_ENTRIES 32
#define MAX_HANDLES 8
#define MAX_LOG 64

typedef struct {
    bool used;
    char ns[NVS_NS_NAME_MAX_SIZE];
    char key[NVS_KEY_NAME_MAX_SIZE];
    nvs_type_t type;
    uint8_t u8;
    char str[64];
} entry_t;

typedef struct {
    bool used;
    bool writable;
    char ns[NVS_NS_NAME_MAX_SIZE];
} handle_t;

static entry_t s_entries[MAX_ENTRIES];
static handle_t s_handles[MAX_HANDLES];
static char s_opened[MAX_LOG][NVS_NS_NAME_MAX_SIZE];
static int s_opened_n;
static char s_read[MAX_LOG][NVS_KEY_NAME_MAX_SIZE];
static int s_read_n;

static entry_t *find(const char *ns, const char *key)
{
    for (int i = 0; i < MAX_ENTRIES; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].ns, ns) == 0 && strcmp(s_entries[i].key, key) == 0) {
            return &s_entries[i];
        }
    }
    return NULL;
}

static entry_t *add(const char *ns, const char *key, nvs_type_t type)
{
    entry_t *e = find(ns, key);
    for (int i = 0; e == NULL && i < MAX_ENTRIES; i++) {
        if (!s_entries[i].used) {
            e = &s_entries[i];
        }
    }
    if (e != NULL) {
        memset(e, 0, sizeof(*e));
        e->used = true;
        snprintf(e->ns, sizeof(e->ns), "%s", ns);
        snprintf(e->key, sizeof(e->key), "%s", key);
        e->type = type;
    }
    return e;
}

static bool ns_exists(const char *ns)
{
    for (int i = 0; i < MAX_ENTRIES; i++) {
        if (s_entries[i].used && strcmp(s_entries[i].ns, ns) == 0) {
            return true;
        }
    }
    return false;
}

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle)
{
    if (s_opened_n < MAX_LOG) {
        snprintf(s_opened[s_opened_n++], NVS_NS_NAME_MAX_SIZE, "%s", namespace_name);
    }
    if (open_mode == NVS_READONLY && !ns_exists(namespace_name)) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    for (int i = 0; i < MAX_HANDLES; i++) {
        if (!s_handles[i].used) {
            s_handles[i].used = true;
            s_handles[i].writable = open_mode == NVS_READWRITE;
            snprintf(s_handles[i].ns, sizeof(s_handles[i].ns), "%s", namespace_name);
            *out_handle = (nvs_handle_t)(i + 1);
            return ESP_OK;
        }
    }
    return ESP_FAIL;
}

void nvs_close(nvs_handle_t handle)
{
    if (handle >= 1 && handle <= MAX_HANDLES) {
        s_handles[handle - 1].used = false;
    }
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    return handle >= 1 && handle <= MAX_HANDLES && s_handles[handle - 1].used ? ESP_OK : ESP_FAIL;
}

esp_err_t nvs_get_u8(nvs_handle_t h, const char *key, uint8_t *out)
{
    if (s_read_n < MAX_LOG) {
        snprintf(s_read[s_read_n++], NVS_KEY_NAME_MAX_SIZE, "%s", key);
    }
    if (h < 1 || h > MAX_HANDLES || !s_handles[h - 1].used) {
        return ESP_FAIL;
    }
    entry_t *e = find(s_handles[h - 1].ns, key);
    if (e == NULL || e->type != NVS_TYPE_U8) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    *out = e->u8;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t h, const char *key, uint8_t v)
{
    if (h < 1 || h > MAX_HANDLES || !s_handles[h - 1].used || !s_handles[h - 1].writable) {
        return ESP_FAIL;
    }
    entry_t *e = add(s_handles[h - 1].ns, key, NVS_TYPE_U8);
    if (e == NULL) {
        return ESP_ERR_NO_MEM;
    }
    e->u8 = v;
    return ESP_OK;
}

static void seed_u8(const char *ns, const char *key, uint8_t v)
{
    add(ns, key, NVS_TYPE_U8)->u8 = v;
}

static void seed_str(const char *ns, const char *key, const char *v)
{
    snprintf(add(ns, key, NVS_TYPE_STR)->str, sizeof(((entry_t *)0)->str), "%s", v);
}

static bool opened(const char *ns)
{
    for (int i = 0; i < s_opened_n; i++) {
        if (strcmp(s_opened[i], ns) == 0) {
            return true;
        }
    }
    return false;
}

static bool read_key(const char *key)
{
    for (int i = 0; i < s_read_n; i++) {
        if (strcmp(s_read[i], key) == 0) {
            return true;
        }
    }
    return false;
}

int main(void)
{
    seed_u8("groky_ux", "vol", 33);
    seed_u8("groky_ux", "bright", 50);
    seed_u8("groky_ux", "out_desk", 1);
    seed_u8("groky_out", "mode", 1);
    seed_str("groky_out", "host", "desk.example");
    seed_str("groky_sec", "devkey", "not-a-real-key");

    ux_prefs_load();
    const ux_prefs_t *p = ux_prefs();
    expect("saved prefs next to a stored desk preference still load", p->volume == 33 && p->brightness == 50 &&
                                                                          ux_prefs_have_volume());
    expect("boot never reads the stored out_desk preference", !read_key("out_desk"));
    expect("boot never opens the old desk link namespace", !opened("groky_out"));
    expect("boot never opens the old device key namespace", !opened("groky_sec"));
    expect("only groky_ux is opened", s_opened_n == 1 && opened("groky_ux"));

    ux_prefs_set_volume(40);
    ux_prefs_set_dnd(true);
    expect("saving prefs writes no output key", !read_key("out_desk") && !opened("groky_out"));
    entry_t *desk = find("groky_ux", "out_desk");
    entry_t *mode = find("groky_out", "mode");
    entry_t *host = find("groky_out", "host");
    entry_t *key = find("groky_sec", "devkey");
    expect("the stored desk keys are left in NVS, unchanged",
           desk != NULL && desk->u8 == 1 && mode != NULL && mode->u8 == 1 && host != NULL &&
               strcmp(host->str, "desk.example") == 0 && key != NULL && strcmp(key->str, "not-a-real-key") == 0);
    expect("the new volume is saved", find("groky_ux", "vol") != NULL && find("groky_ux", "vol")->u8 == 40);

    if (s_failed != 0) {
        fprintf(stderr, "%d stored desk preference checks failed\n", s_failed);
        return 1;
    }
    printf("stored desk preference checks passed\n");
    return 0;
}
