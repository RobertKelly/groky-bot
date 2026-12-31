#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bot_registry.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOT_FACE_PX 720
#define BOT_RING_PX 88

void bot_store_init(void);
bool bot_store_ready(void);
int bot_store_replace(const char *json, size_t len, char *answer, size_t cap);
int bot_store_status(const char *id, const char *json, size_t len, char *answer, size_t cap);
int bot_store_avatar(const char *id, const uint8_t *data, size_t len, char *answer, size_t cap);
int bot_store_get_json(char *out, size_t cap);
const char *bot_store_selected_id(void);
const char *bot_store_selected_name(void);
int bot_store_selected_index(void);
bool bot_store_selected_has_avatar(void);
bool bot_store_copy_name(int index, char *out, size_t cap);
const char *bot_store_webhook_bot(void);
bool bot_store_is_groky(void);
void bot_store_note_talk(void);
bool bot_store_select_spoken(const char *spoken);
bool bot_store_select_index(int index);
bool bot_store_tick(bool talking);
int bot_store_count(void);
bool bot_store_copy_entry(int index, bot_entry_t *out);
int bot_store_instructions(char *out, size_t cap);
bool bot_store_copy_face(uint8_t *dst, size_t cap, int *px);
bool bot_store_copy_ring(int index, uint8_t *dst, size_t cap, int *px);
bool bot_store_take_dirty(void);

void bot_picker_ui_init(void *screen);
bool bot_picker_ui_open_now(void);
void bot_picker_ui_open(void);
void bot_picker_ui_close(void);
void bot_picker_ui_tick(int64_t now_ms, bool down, int x, int y, bool released, int dx, int dy, bool tap);
void bot_picker_ui_encoder(int delta, bool pressed);
void bot_face_ui_tick(int voice_state);

#ifdef __cplusplus
}
#endif
