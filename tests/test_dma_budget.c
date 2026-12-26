#include "dma_budget.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failed;

static void expect(const char *name, int cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", name);
        g_failed++;
    } else {
        printf("ok %s\n", name);
    }
}

#define HEAP_BYTES 65536
#define HEAP_HDR 8

typedef struct {
    unsigned char mem[HEAP_BYTES];
} fake_heap_t;

static void heap_init(fake_heap_t *h)
{
    memset(h->mem, 0, sizeof(h->mem));
    unsigned free_size = HEAP_BYTES - HEAP_HDR;
    memcpy(h->mem, &free_size, sizeof(free_size));
}

static unsigned block_size(const fake_heap_t *h, unsigned off)
{
    unsigned size;
    memcpy(&size, h->mem + off, sizeof(size));
    return size & 0x7fffffffu;
}

static int block_used(const fake_heap_t *h, unsigned off)
{
    unsigned size;
    memcpy(&size, h->mem + off, sizeof(size));
    return (size & 0x80000000u) != 0;
}

static void set_block(fake_heap_t *h, unsigned off, unsigned size, int used)
{
    unsigned word = size | (used ? 0x80000000u : 0);
    memcpy(h->mem + off, &word, sizeof(word));
}

static unsigned heap_largest(const fake_heap_t *h)
{
    unsigned off = 0;
    unsigned largest = 0;
    while (off + HEAP_HDR <= HEAP_BYTES) {
        unsigned size = block_size(h, off);
        if (size < HEAP_HDR || off + size > HEAP_BYTES) {
            break;
        }
        if (!block_used(h, off) && size - HEAP_HDR > largest) {
            largest = size - HEAP_HDR;
        }
        off += size;
    }
    return largest;
}

static unsigned heap_free_bytes(const fake_heap_t *h)
{
    unsigned off = 0;
    unsigned total = 0;
    while (off + HEAP_HDR <= HEAP_BYTES) {
        unsigned size = block_size(h, off);
        if (size < HEAP_HDR || off + size > HEAP_BYTES) {
            break;
        }
        if (!block_used(h, off)) {
            total += size - HEAP_HDR;
        }
        off += size;
    }
    return total;
}

static int heap_alloc(fake_heap_t *h, unsigned bytes)
{
    unsigned need = (bytes + HEAP_HDR + 3u) & ~3u;
    unsigned off = 0;
    while (off + HEAP_HDR <= HEAP_BYTES) {
        unsigned size = block_size(h, off);
        if (size < HEAP_HDR || off + size > HEAP_BYTES) {
            break;
        }
        if (!block_used(h, off) && size >= need) {
            unsigned remain = size - need;
            if (remain >= HEAP_HDR + 4) {
                set_block(h, off, need, 1);
                set_block(h, off + need, remain, 0);
            } else {
                set_block(h, off, size, 1);
            }
            return (int)(off + HEAP_HDR);
        }
        off += size;
    }
    return -1;
}

static void heap_free(fake_heap_t *h, int ptr)
{
    unsigned off;
    unsigned size;
    unsigned next;
    if (ptr < (int)HEAP_HDR) {
        return;
    }
    off = (unsigned)ptr - HEAP_HDR;
    size = block_size(h, off);
    set_block(h, off, size, 0);
    next = off + size;
    if (next + HEAP_HDR <= HEAP_BYTES && !block_used(h, next)) {
        unsigned nsize = block_size(h, next);
        set_block(h, off, size + nsize, 0);
        size += nsize;
    }
    if (off > 0) {
        unsigned prev = 0;
        while (prev + HEAP_HDR <= HEAP_BYTES) {
            unsigned psize = block_size(h, prev);
            if (psize < HEAP_HDR || prev + psize > HEAP_BYTES) {
                break;
            }
            if (prev + psize == off && !block_used(h, prev)) {
                set_block(h, prev, psize + size, 0);
                break;
            }
            prev += psize;
        }
    }
}

int main(void)
{
    fake_heap_t heap;
    int tls;
    int ml;
    int a;
    int b;
    int c;
    int stolen;
    unsigned largest_before;
    unsigned largest_after;
    unsigned reserved;

    expect("TLS floor is above the AES failure sizes", GROKY_DMA_TLS_MIN > GROKY_DMA_AES_FAIL_MAX);
    expect("TLS floor passes", dma_largest_ok(GROKY_DMA_TLS_MIN));
    expect("21 KB headroom passes", dma_largest_ok(21504));
    expect("22.5 KB headroom passes", dma_largest_ok(23040));
    expect("19456 is enough for TLS", dma_largest_ok(19456));
    expect("9216 fails", !dma_largest_ok(9216));
    expect("11264 fails", !dma_largest_ok(11264));
    expect("8064 after http fails", !dma_largest_ok(8064));
    expect("one byte under the TLS floor fails", !dma_largest_ok(GROKY_DMA_TLS_MIN - 1));

    expect("keep a registered tailnet at 19456", dma_tailnet_keep(19456, 1));
    expect("keep an unregistered start at 19456", dma_tailnet_keep(19456, 0));
    expect("keep a registered tailnet just above the AES failure size",
           dma_tailnet_keep(GROKY_DMA_AES_FAIL_MAX + 1, 1));
    expect("stop an unregistered start under the TLS floor", !dma_tailnet_keep(GROKY_DMA_TLS_MIN - 1, 0));
    expect("stop a registered tailnet at the AES failure size", !dma_tailnet_keep(GROKY_DMA_AES_FAIL_MAX, 1));
    expect("stop when AES DMA already failed", !dma_tailnet_keep(9216, 1) && !dma_tailnet_keep(9216, 0));
    expect("keep when TLS headroom is intact", dma_tailnet_keep(23552, 1) && dma_tailnet_keep(21504, 0));

    expect("held TLS reserve counts as headroom", dma_tls_headroom(7168, GROKY_DMA_TLS_RESERVE) == GROKY_DMA_TLS_RESERVE);
    expect("free block wins when it is larger than the reserve", dma_tls_headroom(32768, GROKY_DMA_TLS_RESERVE) == 32768);
    expect("boot budget passes with reserve covering TLS",
           dma_boot_budget_ok(40000, 7168, GROKY_DMA_TLS_RESERVE, GROKY_DMA_ML_RESERVE));
    expect("boot budget fails when free plus reserve is under the internal floor",
           !dma_boot_budget_ok(10000, 23552, 0, 0));
    expect("boot budget fails when neither free DMA nor reserve meets TLS",
           !dma_boot_budget_ok(80000, 8192, 0, 0));
    expect("boot budget passes at the measured post-HTTP DMA block",
           dma_boot_budget_ok(80000, 23552, 0, 0));

    heap_init(&heap);
    tls = heap_alloc(&heap, GROKY_DMA_TLS_RESERVE);
    ml = heap_alloc(&heap, GROKY_DMA_ML_RESERVE);
    expect("early reserve takes contiguous TLS and tailnet blocks", tls > 0 && ml > 0);
    reserved = GROKY_DMA_TLS_RESERVE;
    a = heap_alloc(&heap, 4096);
    b = heap_alloc(&heap, 8192);
    c = heap_alloc(&heap, 4096);
    heap_free(&heap, b);
    stolen = heap_alloc(&heap, 4096);
    largest_after = heap_largest(&heap);
    expect("later 4 KiB stacks cannot take the held TLS block",
           dma_tls_headroom(largest_after, reserved) >= GROKY_DMA_TLS_MIN);
    expect("held reserve still satisfies the boot budget",
           dma_boot_budget_ok(80000, largest_after, reserved, GROKY_DMA_ML_RESERVE));
    heap_free(&heap, tls);
    reserved = 0;
    expect("releasing the TLS reserve restores a contiguous block", heap_largest(&heap) >= GROKY_DMA_TLS_MIN);
    (void)a;
    (void)c;
    (void)stolen;
    (void)ml;

    heap_init(&heap);
    largest_before = heap_largest(&heap);
    {
        int slots[8];
        int i;
        for (i = 0; i < 8; i++) {
            slots[i] = heap_alloc(&heap, 8192);
        }
        for (i = 0; i < 8; i += 2) {
            heap_free(&heap, slots[i]);
        }
        largest_after = heap_largest(&heap);
        expect("without a reserve, freeing every other 8 KiB block leaves holes under the TLS floor",
               largest_before >= GROKY_DMA_TLS_MIN && largest_after < GROKY_DMA_TLS_MIN);
        expect("fragmented boot budget fails without a held reserve",
               !dma_boot_budget_ok(heap_free_bytes(&heap), largest_after, 0, 0));
    }

    if (g_failed) {
        fprintf(stderr, "%d dma budget checks failed\n", g_failed);
        return 1;
    }
    printf("dma budget checks passed\n");
    return 0;
}
