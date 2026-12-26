#!/usr/bin/env python3
"""Put the esp_websocket_client task stack in PSRAM.

The component creates that task with xTaskCreatePinnedToCore, which
always uses internal RAM, and the task deletes itself. A caps stack has
to be deleted with vTaskDeleteWithCaps. The managed component is not
committed, so this reapplies the change after every fetch.
"""

from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REL = Path("espressif__esp_websocket_client") / "esp_websocket_client.c"
CANDIDATES = (
    ROOT / "managed_components" / REL,
    ROOT / "factory" / "managed_components" / REL,
)

OLD_CREATE = (
    "    if (xTaskCreatePinnedToCore(esp_websocket_client_task, "
    "client->config->task_name ? client->config->task_name : \"websocket_task\",\n"
    "                                client->config->task_stack, client, client->config->task_prio, "
    "&client->task_handle, client->config->task_core_id) != pdTRUE) {"
)
NEW_CREATE = (
    "    if (xTaskCreatePinnedToCoreWithCaps(esp_websocket_client_task, "
    "client->config->task_name ? client->config->task_name : \"websocket_task\",\n"
    "                                client->config->task_stack, client, client->config->task_prio, "
    "&client->task_handle, client->config->task_core_id, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdTRUE) {"
)
OLD_DELETE = "    vTaskDelete(NULL);"
NEW_DELETE = "    vTaskDeleteWithCaps(NULL);"
INCLUDE = '#include "freertos/idf_additions.h"\n#include "esp_heap_caps.h"\n'
OLD_DISPATCH = (
    "        esp_websocket_client_dispatch_event(client, WEBSOCKET_EVENT_DATA, client->rx_buffer, rlen);\n"
    "\n"
    "        client->payload_offset += rlen;\n"
    "    } while (client->payload_offset < client->payload_len);"
)
NEW_DISPATCH = (
    "        xSemaphoreGiveRecursive(client->lock);\n"
    "        esp_websocket_client_dispatch_event(client, WEBSOCKET_EVENT_DATA, client->rx_buffer, rlen);\n"
    "        if (xSemaphoreTakeRecursive(client->lock, portMAX_DELAY) != pdPASS) {\n"
    "            esp_websocket_free_buf(client, false);\n"
    "            return ESP_FAIL;\n"
    "        }\n"
    "        if (!client->run || client->transport == NULL) {\n"
    "            esp_websocket_free_buf(client, false);\n"
    "            return ESP_FAIL;\n"
    "        }\n"
    "\n"
    "        client->payload_offset += rlen;\n"
    "        if (client->payload_offset < client->payload_len) {\n"
    "            xSemaphoreGiveRecursive(client->lock);\n"
    "            taskYIELD();\n"
    "            if (xSemaphoreTakeRecursive(client->lock, portMAX_DELAY) != pdPASS) {\n"
    "                esp_websocket_free_buf(client, false);\n"
    "                return ESP_FAIL;\n"
    "            }\n"
    "        }\n"
    "    } while (client->payload_offset < client->payload_len);"
)
OLD_RECV = (
    "            } else if (read_select > 0) {\n"
    "                xSemaphoreTakeRecursive(client->lock, lock_timeout);\n"
    "                if (esp_websocket_client_recv(client) == ESP_FAIL) {\n"
    "                    ESP_LOGE(TAG, \"Error receive data\");\n"
    "                    esp_websocket_client_abort_connection(client, WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT);\n"
    "                }\n"
    "                xSemaphoreGiveRecursive(client->lock);\n"
    "            } else {"
)
NEW_RECV = (
    "            } else if (read_select > 0) {\n"
    "                xSemaphoreTakeRecursive(client->lock, lock_timeout);\n"
    "                if (esp_websocket_client_recv(client) == ESP_FAIL) {\n"
    "                    ESP_LOGE(TAG, \"Error receive data\");\n"
    "                    esp_websocket_client_abort_connection(client, WEBSOCKET_ERROR_TYPE_TCP_TRANSPORT);\n"
    "                }\n"
    "                xSemaphoreGiveRecursive(client->lock);\n"
    "                taskYIELD();\n"
    "            } else {"
)


def patch_one(path: Path) -> None:
    text = path.read_text()
    changed = False
    if OLD_CREATE in text:
        text = text.replace(OLD_CREATE, NEW_CREATE, 1)
        changed = True
    if OLD_DELETE in text and NEW_DELETE not in text:
        text = text.replace(OLD_DELETE, NEW_DELETE, 1)
        changed = True
    if "idf_additions.h" not in text:
        text = text.replace('#include "freertos/task.h"\n', '#include "freertos/task.h"\n' + INCLUDE, 1)
        changed = True
    if OLD_DISPATCH in text:
        text = text.replace(OLD_DISPATCH, NEW_DISPATCH, 1)
        changed = True
    if OLD_RECV in text:
        text = text.replace(OLD_RECV, NEW_RECV, 1)
        changed = True
    if changed:
        path.write_text(text)
        print(f"patched {path}")
    else:
        print(f"already patched {path}")


def main() -> None:
    found = False
    for path in CANDIDATES:
        if not path.is_file():
            print(f"websocket client not fetched yet, skip {path}")
            continue
        found = True
        patch_one(path)
    if not found:
        print("no websocket client copy fetched yet")


if __name__ == "__main__":
    main()
