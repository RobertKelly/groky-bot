#pragma once

#include <stdbool.h>

/* On-screen settings. Text is allowed only while this menu is open. */
void settings_ui_open(void);
void settings_ui_close(void);
void settings_ui_prompt_ota(void);
void settings_ui_dismiss_ota(void);
/* Also true while another modal overlay (the Tailscale login QR) holds
 * the glass: the face pauses gestures and keeps the backlight up. */
bool settings_ui_is_open(void);
