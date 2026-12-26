#include "event_bus.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static QueueHandle_t s_queue;

void event_bus_init(void)
{
    s_queue = xQueueCreate(24, sizeof(groky_event_t));
}

void event_bus_post(groky_evt_type_t type, int32_t arg, const char *text)
{
    if (s_queue == NULL) {
        return;
    }
    groky_event_t evt = {
        .type = type,
        .arg = arg,
    };
    if (text != NULL) {
        strncpy(evt.text, text, sizeof(evt.text) - 1);
    }
    (void)xQueueSend(s_queue, &evt, 0);
}

bool event_bus_receive(groky_event_t *evt, uint32_t timeout_ms)
{
    if (s_queue == NULL || evt == NULL) {
        return false;
    }
    return xQueueReceive(s_queue, evt, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
