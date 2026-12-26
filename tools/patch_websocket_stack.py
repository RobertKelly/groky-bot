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
