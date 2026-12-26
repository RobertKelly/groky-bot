#pragma once

/* Notes kept on Groky, device side (docs/LOCAL_NOTES.md, slice 2): the
 * notes_local switch, the LittleFS files and the lock shared by the voice
 * tool worker and the HTTP server. The rules are in local_notes.c. */

#include <stdbool.h>
#include <stddef.h>

/* Voice tool worker, JOB_PLAN. NULL when the notes_local switch is off
 * (Grok Bot keeps notes), the path is not /v1/notes, or the local store
 * could not be loaded, saved or allocated. Otherwise a malloc'd answer in
 * the /v1/notes shape and *status 201 / 200 / 400. Runs file I/O on an
 * internal stack. */
char *local_notes_voice(bool get, const char *path, const char *body, int *status);

#include "local_notes.h"

/* The tailnet routes /v1/local/notes (speak_server.c), whatever the switch:
 * they only touch the store on Groky. *answer is malloc'd (free it) or NULL
 * on 503 (store unavailable). Returns the HTTP status: 200, 201, 400, 404,
 * 503. */
int local_notes_http(local_notes_http_t op, const char *body, size_t len, const char *id, char **answer);
