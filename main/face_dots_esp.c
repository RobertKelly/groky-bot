#include "face_dots.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

/* One writer at a time is not guaranteed (voice task, HTTP task, device
 * link task), so the small state is guarded by a spinlock. */
static face_dots_t s_dots;
static bool s_init;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void face_dots_post(face_dots_event_t ev)
{
    portENTER_CRITICAL(&s_mux);
    if (!s_init) {
        face_dots_init(&s_dots);
        s_init = true;
    }
    face_dots_event(&s_dots, ev, now_ms());
    portEXIT_CRITICAL(&s_mux);
}

face_dots_view_t face_dots_view_now(void)
{
    face_dots_view_t v;
    portENTER_CRITICAL(&s_mux);
    if (!s_init) {
        face_dots_init(&s_dots);
        s_init = true;
    }
    face_dots_tick(&s_dots, now_ms());
    v = face_dots_view(&s_dots);
    portEXIT_CRITICAL(&s_mux);
    return v;
}
