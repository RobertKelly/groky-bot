#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "push_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

int voice_client_submit_progress(const char *line, const char **why);
int voice_client_submit_question(const char *line, const char *request_id, const char **why);
void voice_client_turn_context(char *transcript, size_t tcap, char *history, size_t hcap);
void voice_client_followup_posted(int status);
bool voice_client_conversation_active(void);
esp_err_t voice_client_submit_push(const char *text);

esp_err_t local_mode_grokbot_followup(const char *request_id, const char *text, const char *status);
void local_mode_quiet(push_quiet_t *out);

void push_esp_start(void);
push_admit_t push_esp_submit(const char *line, bool urgent, int ttl_s);
int push_esp_pending(void);
bool push_esp_quiet_now(void);

#ifdef __cplusplus
}
#endif
