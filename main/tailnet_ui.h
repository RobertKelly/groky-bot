#pragma once

#include <stdbool.h>

/* Tailscale login QR on the round glass. While a login is pending it shows
 * the login link as a QR (with a caption and the link text) inside the
 * visible circle. It leaves when the login completes, after
 * TAILNET_QR_TIMEOUT_MS, or on a tap. Settings, when open, win: the QR
 * waits until the menu closes. */

/* Creates the LVGL timer that keeps the QR in step with tailnet_snapshot().
 * Takes the display lock; call from a task once the display is up. */
void tailnet_ui_start(void);

/* True while the QR covers the face. settings_ui_is_open() reports it as
 * well, so face.c pauses its gestures and face_ux keeps the backlight up,
 * exactly as for the settings menu. */
bool tailnet_ui_is_open(void);
