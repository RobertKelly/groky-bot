#pragma once

#include <stddef.h>

#define GROKY_DMA_AES_FAIL_MAX 11264u
#define GROKY_DMA_TLS_MIN 16384u
#define GROKY_DMA_AFTER_HTTP_MIN GROKY_DMA_TLS_MIN
#define GROKY_DMA_TLS_RESERVE 24576u
#define GROKY_DMA_ML_RESERVE 16384u
#define GROKY_INTERNAL_BOOT_MIN 65536u

int dma_largest_ok(unsigned largest);
int dma_tailnet_keep(unsigned largest, int registered);
unsigned dma_tls_headroom(unsigned largest_free, unsigned tls_held);
int dma_boot_budget_ok(unsigned internal_free, unsigned dma_largest, unsigned tls_held, unsigned ml_held);
