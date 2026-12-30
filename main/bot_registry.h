#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOT_REG_MAX 8
#define BOT_ID_MAX 33
#define BOT_NAME_MAX 33
#define BOT_ALIAS_MAX 4
#define BOT_ALIAS_LEN 25
#define BOT_PERSONA_MAX 513
#define BOT_SNAPSHOT_MAX 1025
#define BOT_SHA_HEX 65
#define BOT_AVATAR_MAX (256 * 1024)
#define BOT_LIST_JSON_MAX 16384
#define BOT_GET_JSON_MAX 24576
#define BOT_STATUS_JSON_MAX 2048
#define BOT_INSTR_MAX 3072
#define BOT_STALE_S 1800
#define BOT_REVERT_MS 180000
#define BOT_PICKER_IDLE_MS 5000
#define BOT_GROKY_ID "groky"
#define BOT_GROKY_NAME "Groky"

typedef enum {
    BOT_AVATAR_NONE = 0,
    BOT_AVATAR_PNG,
    BOT_AVATAR_JPEG,
} bot_avatar_kind_t;

typedef struct {
    char id[BOT_ID_MAX];
    char name[BOT_NAME_MAX];
    char aliases[BOT_ALIAS_MAX][BOT_ALIAS_LEN];
    int alias_count;
    char persona[BOT_PERSONA_MAX];
    char snapshot[BOT_SNAPSHOT_MAX];
    int64_t updated_epoch;
    char avatar_sha256[BOT_SHA_HEX];
    bool has_avatar;
} bot_entry_t;

typedef struct {
    bot_entry_t bots[BOT_REG_MAX];
    int count;
    int selected;
    int64_t last_talk_ms;
} bot_registry_t;

typedef struct {
    bool open;
    int highlight;
    int64_t idle_ms;
} bot_picker_t;

void bot_registry_init(bot_registry_t *reg);
const bot_entry_t *bot_registry_groky(void);
bool bot_id_ok(const char *id);
bool bot_name_ok(const char *name);
bot_avatar_kind_t bot_avatar_kind(const uint8_t *data, size_t n);
bool bot_avatar_size_ok(size_t n);

int bot_registry_parse_list(bot_registry_t *reg, const char *json, size_t len);
int bot_registry_parse_saved(bot_registry_t *reg, const char *json, size_t len);
int bot_registry_parse_status(const char *json, size_t len, char *text, size_t text_cap, int64_t *updated_epoch);
int bot_registry_get_json(const bot_registry_t *reg, char *out, size_t cap);
int bot_registry_find(const bot_registry_t *reg, const char *id);
int bot_registry_match(const bot_registry_t *reg, const char *spoken);
bool bot_registry_select_index(bot_registry_t *reg, int index, int64_t now_ms);
bool bot_registry_select_spoken(bot_registry_t *reg, const char *spoken, int64_t now_ms);
void bot_registry_note_talk(bot_registry_t *reg, int64_t now_ms);
bool bot_registry_tick(bot_registry_t *reg, int64_t now_ms, bool talking);
const bot_entry_t *bot_registry_selected(const bot_registry_t *reg);
bool bot_registry_is_groky(const bot_registry_t *reg);
int bot_registry_instructions(const bot_registry_t *reg, int64_t now_epoch, char *out, size_t cap);
bool bot_registry_snapshot_stale(const bot_entry_t *bot, int64_t now_epoch);
int bot_registry_age_phrase(int64_t age_s, char *out, size_t cap);
bool bot_registry_update_status(bot_registry_t *reg, const char *id, const char *text, int64_t updated_epoch);
bool bot_registry_set_avatar_sha(bot_registry_t *reg, const char *id, const char *sha_hex, bool has_avatar);
const char *bot_registry_webhook_bot(const bot_registry_t *reg);

#define BOT_FACE_GROKY 0
#define BOT_FACE_PICKER 1
#define BOT_FACE_BOT 2
#define BOT_PAINT_NONE 0
#define BOT_PAINT_HIDE 1
#define BOT_PAINT_FACE 2
#define BOT_PAINT_RING 4

typedef struct {
    int mode;
    int sel;
    int highlight;
    int count;
    int voice;
    bool primed;
} bot_face_seen_t;

void bot_face_seen_init(bot_face_seen_t *seen);
int bot_face_seen_update(bot_face_seen_t *seen, int mode, int sel, int highlight, int count, int voice,
                         bool pixels_dirty);

void bot_picker_init(bot_picker_t *picker);
bool bot_picker_open(bot_picker_t *picker, const bot_registry_t *reg, int64_t now_ms);
bool bot_picker_open_at(bot_picker_t *picker, int count, int selected, int64_t now_ms);
void bot_picker_close(bot_picker_t *picker);
bool bot_picker_is_open(const bot_picker_t *picker);
void bot_picker_note(bot_picker_t *picker, int64_t now_ms);
bool bot_picker_tick(bot_picker_t *picker, int64_t now_ms);
void bot_picker_rotate(bot_picker_t *picker, const bot_registry_t *reg, int delta, int64_t now_ms);
void bot_picker_rotate_n(bot_picker_t *picker, int count, int delta, int64_t now_ms);
bool bot_picker_press(bot_picker_t *picker, bot_registry_t *reg, int64_t now_ms);
bool bot_picker_tap_index(bot_picker_t *picker, bot_registry_t *reg, int index, int64_t now_ms);
bool bot_picker_in_top_band(int y0);
bool bot_picker_top_swipe(int y0, int dx, int dy);
bool bot_picker_close_swipe(int dx, int dy);
int bot_picker_hit(int count, int x, int y, int panel_px);
void bot_picker_slot(int count, int index, int panel_px, int *x, int *y);

#ifdef __cplusplus
}
#endif
