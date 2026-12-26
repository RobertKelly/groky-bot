#include "dma_budget.h"

int dma_largest_ok(unsigned largest)
{
    return largest >= GROKY_DMA_TLS_MIN;
}

int dma_tailnet_keep(unsigned largest, int registered)
{
    if (largest >= GROKY_DMA_TLS_MIN) {
        return 1;
    }
    if (registered && largest > GROKY_DMA_AES_FAIL_MAX) {
        return 1;
    }
    return 0;
}

unsigned dma_tls_headroom(unsigned largest_free, unsigned tls_held)
{
    return tls_held > largest_free ? tls_held : largest_free;
}

int dma_boot_budget_ok(unsigned internal_free, unsigned dma_largest, unsigned tls_held, unsigned ml_held)
{
    unsigned free_with_reserve = internal_free + tls_held + ml_held;
    unsigned headroom = dma_tls_headroom(dma_largest, tls_held);
    return free_with_reserve >= GROKY_INTERNAL_BOOT_MIN && headroom >= GROKY_DMA_TLS_MIN;
}
