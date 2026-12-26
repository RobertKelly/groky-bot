#pragma once

/* Local mode (docs/LOCAL_NOTES.md): notes kept on Groky itself.
 *
 * The note and read_notes voice tools (with notes_local on) and the
 * tailnet routes /v1/local/notes use these rules, with no ESP-IDF code:
 * cleaning and clipping the text, note ids ("note-" + 12 hex digits), the
 * 200-note cap, the JSON answers, and a file format for LittleFS
 * (/storage/notes.bin) with a CRC so a torn write is detected. Tested on
 * the host by tests/test_local_notes.c. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Limits: text length and note count. */
#define LOCAL_NOTE_TEXT_MAX 1000 /* Unicode code points, as Python len() counts */
#define LOCAL_NOTES_MAX 200
/* GET /v1/notes reads aloud only the newest ten. */
#define LOCAL_NOTES_READ_LAST 10
/* "note-" + 12 lowercase hex digits + NUL. */
#define LOCAL_NOTE_ID_MAX 18
/* A code point is at most 4 UTF-8 bytes. */
#define LOCAL_NOTE_TEXT_BYTES (LOCAL_NOTE_TEXT_MAX * 4 + 1)

typedef struct {
    char id[LOCAL_NOTE_ID_MAX];
    int64_t created_at; /* Unix seconds, 0 when the clock was not set */
    char *text;         /* owned, cleaned */
} local_note_t;

typedef struct {
    local_note_t items[LOCAL_NOTES_MAX]; /* oldest first */
    size_t count;
} local_notes_t;

typedef enum {
    LOCAL_NOTE_OK = 0,
    LOCAL_NOTE_EMPTY,  /* missing, not a string, or blank after cleaning: 400 "text" */
    LOCAL_NOTE_MEMORY, /* out of memory; nothing changed */
    LOCAL_NOTE_FULL,   /* import only: more than LOCAL_NOTES_MAX notes */
} local_note_result_t;

void local_notes_init(local_notes_t *s);
void local_notes_free(local_notes_t *s);

/* Cleans raw into out: CR, LF and TAB become spaces,
 * other controls (0x00-0x08, 0x0b, 0x0c, 0x0e-0x1f, 0x7f) are dropped,
 * ends are stripped, then at most 1000 code points, stripped again.
 * Returns the length written, or -1 when out is too small. */
int local_note_clean(const char *raw, char *out, size_t cap);

/* "note-%012llx" from the low 48 bits of rnd. */
void local_note_id(uint64_t rnd, char out[LOCAL_NOTE_ID_MAX]);

/* POST /v1/notes. Cleans text; on LOCAL_NOTE_OK, *added (optional) points
 * at the stored note. When full, the oldest note is dropped. An id already in use gets a new one from rnd + 1. */
local_note_result_t local_notes_add(local_notes_t *s, const char *text, int64_t now, uint64_t rnd,
                                   const local_note_t **added);

/* DELETE /v1/notes/<id>. True when a note was removed. */
bool local_notes_remove(local_notes_t *s, const char *id);

/* Import one note as stored (an earlier export). The text is cleaned
 * again; an id that is not in the note id shape, a duplicate id, a blank
 * text or a full store is refused. */
local_note_result_t local_notes_append(local_notes_t *s, const char *id, const char *text, int64_t created_at);
bool local_note_id_ok(const char *id);

/* The answers, byte for byte in shape:
 * 201 {"ok":true,"note":{"id":..,"text":..,"created_at":..},"function_call_output":"Noted. ..."}
 * 200 {"ok":true,"notes":[..],"function_call_output":"Read these notes aloud, briefly: a | b"}
 * 200 {"ok":true,"id":..}  (after a delete)
 * They return the length, or -1 when out is too small (out is then ""). */
int local_notes_add_json(const local_note_t *note, char *out, size_t cap);
int local_notes_list_json(const local_notes_t *s, char *out, size_t cap);
int local_notes_delete_json(const char *id, char *out, size_t cap);

/* Only the line the voice model hears (function_call_output of GET). */
int local_notes_read_spoken(const local_notes_t *s, char *out, size_t cap);

/* File format "GN01": magic, u16 count, then per note u16 id_len, id,
 * i64 created_at, u16 text_len, text (little endian), and a CRC-32 of all
 * bytes before it. Encode returns the size, 0 on error. Decode replaces s;
 * on a bad file s is left empty and false is returned. */
size_t local_notes_encode(const local_notes_t *s, uint8_t *out, size_t cap);
bool local_notes_decode(local_notes_t *s, const uint8_t *in, size_t len);
/* Upper bound of an encoded store. */
#define LOCAL_NOTES_FILE_MAX (10 + LOCAL_NOTES_MAX * (2 + 17 + 8 + 2 + LOCAL_NOTE_TEXT_BYTES) + 4)

#ifdef __cplusplus
}
#endif

/* ---- slice 2: routing the note tools and the tailnet routes ---------- */

typedef enum {
    LOCAL_NOTES_CALL_NONE = 0, /* not a notes call, or notes_local is off (Grok Bot keeps notes) */
    LOCAL_NOTES_CALL_ADD,       /* POST /v1/notes (note) with notes_local on */
    LOCAL_NOTES_CALL_LIST,      /* GET /v1/notes (read_notes) with notes_local on */
} local_notes_call_t;

/* Which tool call voice_client's JOB_PLAN may answer locally. Only
 * the exact path /v1/notes with the matching method, and only when
 * notes_local is on. */
local_notes_call_t local_notes_voice_call(bool notes_local, bool get, const char *path);

/* The "text" of a POST body:
 * *text is a malloc'd decoded string when the body is a JSON object whose
 * "text" is a string, else NULL. Returns 0, or 400 when the body is not a
 * JSON object ({"error":"body"}). A repeated "text" keeps the last. */
int local_notes_body_text(const char *body, size_t len, char **text);

typedef enum {
    LOCAL_NOTES_HTTP_NONE = 0,
    LOCAL_NOTES_HTTP_LIST,   /* GET /v1/local/notes */
    LOCAL_NOTES_HTTP_ADD,    /* POST /v1/local/notes */
    LOCAL_NOTES_HTTP_DELETE, /* DELETE /v1/local/notes/<id> */
} local_notes_http_t;

/* Route a request URI (query string ignored) and method ("GET", "POST",
 * "PUT", "DELETE"). id gets the delete id, percent-decoded ("" otherwise).
 * PUT on the collection is the migration import and is not routed yet. */
local_notes_http_t local_notes_http_route(const char *method, const char *uri, char *id, size_t id_cap);

/* ---- files (/storage/notes.bin, .bak, .tmp) --------------------------- */

typedef enum {
    LOCAL_NOTES_FILE_OK = 0,    /* loaded (from bin, or recovered from tmp / bak) */
    LOCAL_NOTES_FILE_MISSING,   /* no notes file yet: s is empty */
    LOCAL_NOTES_FILE_BAD,       /* files exist but none decodes: s is empty, nothing overwritten */
    LOCAL_NOTES_FILE_IO,        /* read or out of memory */
} local_notes_file_t;

/* dir is "/storage" on Groky. Recovery: a valid notes.bin; else a valid
 * notes.tmp (a save cut before the rename) promoted to notes.bin; else a
 * valid notes.bak moved back. */
local_notes_file_t local_notes_file_load(const char *dir, local_notes_t *s);

/* notes.tmp written and flushed, the old notes.bin renamed to notes.bak,
 * then notes.tmp renamed to notes.bin. False on any error. */
bool local_notes_file_save(const char *dir, const local_notes_t *s);
