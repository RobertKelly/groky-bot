#!/usr/bin/env python3
from __future__ import annotations

import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import patch_websocket_stack as patch  # noqa: E402

FAILED = 0

PRISTINE = """\
#include "freertos/task.h"

static esp_err_t esp_websocket_client_recv(esp_websocket_client_handle_t client)
{
        if (rlen == 0 && client->last_opcode == WS_TRANSPORT_OPCODES_NONE) {
            ESP_LOGV(TAG, "esp_transport_read timeouts");
            esp_websocket_free_buf(client, false);
            return ESP_OK;
        }
        esp_websocket_client_dispatch_event(client, WEBSOCKET_EVENT_DATA, client->rx_buffer, rlen);

        client->payload_offset += rlen;
    } while (client->payload_offset < client->payload_len);
}

static void esp_websocket_client_task(void *pv)
{
            } else if (read_select > 0) {
                xSemaphoreTakeRecursive(client->lock, lock_timeout);
                if (esp_websocket_client_recv(client) == ESP_FAIL) {
                    ESP_LOGE(TAG, "Error receive data");
                    esp_websocket_client_abort_connection(client, WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT);
                }
                xSemaphoreGiveRecursive(client->lock);
            } else {
                ESP_LOGV(TAG, "Read poll timeout: skipping esp_transport_poll_read().");
            }
    if (xTaskCreatePinnedToCore(esp_websocket_client_task, client->config->task_name ? client->config->task_name : "websocket_task",
                                client->config->task_stack, client, client->config->task_prio, &client->task_handle, client->config->task_core_id) != pdTRUE) {
    }
    vTaskDelete(NULL);
}
"""


def expect(name: str, cond: bool) -> None:
    global FAILED
    if cond:
        print(f"ok {name}")
        return
    print(f"FAIL {name}", file=sys.stderr)
    FAILED += 1


def check_voice_wiring() -> None:
    voice = (ROOT / "main" / "voice_client.c").read_text()
    turn = (ROOT / "main" / "voice_turn.c").read_text()
    expect("websocket task priority sits below the voice task", "WS_TASK_PRIO 4" in voice and ".task_prio = WS_TASK_PRIO" in voice)
    expect("inbound frames stamp the live-receive clock", "s_rx_us = esp_timer_get_time();" in voice)
    expect("a busy lock on a receiving socket does not reconnect",
           "voice_turn_send_busy_keeps_session(verdict)" in voice and "send_should_reconnect(sent)" in voice)
    expect("a busy outbound control message stays queued", "xQueueSendToFront(s_out, &json, 0)" in voice)
    expect("session.update retries after a busy lock",
           "if (!s_session_update_sent) {\n                    continue;\n                }" in voice)
    expect("send verdict takes inbound liveness", "bool rx_live)" in (ROOT / "main" / "voice_turn.h").read_text())
    expect("live inbound busy lock returns VOICE_SEND_BUSY", "return rx_live ? VOICE_SEND_BUSY : VOICE_SEND_LOST;" in turn)


def main() -> None:
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "esp_websocket_client.c"
        path.write_text(PRISTINE)
        patch.patch_one(path)
        text = path.read_text()
        expect("DATA dispatch releases the client lock",
               "xSemaphoreGiveRecursive(client->lock);\n        esp_websocket_client_dispatch_event(client, WEBSOCKET_EVENT_DATA" in text)
        expect("DATA dispatch takes the client lock back",
               "esp_websocket_client_dispatch_event(client, WEBSOCKET_EVENT_DATA, client->rx_buffer, rlen);\n        if (xSemaphoreTakeRecursive(client->lock, portMAX_DELAY)" in text)
        expect("fragmented frames yield between reads",
               "if (client->payload_offset < client->payload_len) {\n            xSemaphoreGiveRecursive(client->lock);\n            taskYIELD();" in text)
        expect("receive loop yields after a frame",
               "xSemaphoreGiveRecursive(client->lock);\n                taskYIELD();\n            } else {" in text)
        expect("websocket stack still moves to PSRAM", "xTaskCreatePinnedToCoreWithCaps" in text)
        patch.patch_one(path)
        again = path.read_text()
        expect("second patch leaves the receive path unchanged", again == text)
    check_voice_wiring()
    if FAILED:
        raise SystemExit(f"{FAILED} websocket lock patch checks failed")
    print("websocket lock patch checks passed")


if __name__ == "__main__":
    main()
