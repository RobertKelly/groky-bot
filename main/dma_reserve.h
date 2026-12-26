#pragma once

void dma_reserve_boot(void);
unsigned dma_reserve_tls_held(void);
unsigned dma_reserve_ml_held(void);
unsigned dma_reserve_held(void);
void dma_reserve_tls_release(void);
void dma_reserve_tls_reclaim(void);
void dma_reserve_ml_release(void);
void dma_reserve_ml_reclaim(void);
