#include "dma_reserve.h"

#include "dma_budget.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "dma";

static SemaphoreHandle_t s_mu;
static void *s_tls;
static void *s_ml;
static unsigned s_tls_held;
static unsigned s_ml_held;

static void lock(void)
{
    if (s_mu != NULL) {
        xSemaphoreTake(s_mu, portMAX_DELAY);
    }
}

static void unlock(void)
{
    if (s_mu != NULL) {
        xSemaphoreGive(s_mu);
    }
}

static void *alloc_dma(unsigned bytes)
{
    return heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
}

void dma_reserve_boot(void)
{
    if (s_mu == NULL) {
        s_mu = xSemaphoreCreateMutex();
    }
    lock();
    if (s_tls == NULL) {
        s_tls = alloc_dma(GROKY_DMA_TLS_RESERVE);
        s_tls_held = s_tls != NULL ? GROKY_DMA_TLS_RESERVE : 0;
    }
    if (s_ml == NULL) {
        s_ml = alloc_dma(GROKY_DMA_ML_RESERVE);
        s_ml_held = s_ml != NULL ? GROKY_DMA_ML_RESERVE : 0;
    }
    unlock();
    ESP_LOGI(TAG, "reserve tls %u ml %u", s_tls_held, s_ml_held);
    if (s_tls_held < GROKY_DMA_TLS_MIN) {
        ESP_LOGE(TAG, "tls reserve failed");
    }
}

unsigned dma_reserve_tls_held(void)
{
    return s_tls_held;
}

unsigned dma_reserve_ml_held(void)
{
    return s_ml_held;
}

unsigned dma_reserve_held(void)
{
    return s_tls_held + s_ml_held;
}

void dma_reserve_tls_release(void)
{
    lock();
    if (s_tls != NULL) {
        heap_caps_free(s_tls);
        s_tls = NULL;
        s_tls_held = 0;
    }
    unlock();
}

void dma_reserve_tls_reclaim(void)
{
    unsigned largest;
    lock();
    if (s_tls == NULL) {
        largest = (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        if (largest >= GROKY_DMA_TLS_RESERVE + GROKY_DMA_TLS_MIN) {
            s_tls = alloc_dma(GROKY_DMA_TLS_RESERVE);
            s_tls_held = s_tls != NULL ? GROKY_DMA_TLS_RESERVE : 0;
        }
        if (s_tls == NULL) {
            ESP_LOGW(TAG, "tls reclaim deferred largest %u", largest);
        }
    }
    unlock();
}

void dma_reserve_ml_release(void)
{
    lock();
    if (s_ml != NULL) {
        heap_caps_free(s_ml);
        s_ml = NULL;
        s_ml_held = 0;
    }
    unlock();
}

void dma_reserve_ml_reclaim(void)
{
    lock();
    if (s_ml == NULL) {
        s_ml = alloc_dma(GROKY_DMA_ML_RESERVE);
        s_ml_held = s_ml != NULL ? GROKY_DMA_ML_RESERVE : 0;
        if (s_ml == NULL) {
            ESP_LOGW(TAG, "ml reclaim failed");
        }
    }
    unlock();
}
