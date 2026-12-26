#!/usr/bin/env python3
"""Prefill the esp_hosted SDIO mempools and keep streaming reads from asserting.

The C6 delivers one read of about 1.6 to 3 KB. Streaming mode accepts that
in a 4 KB slot reserved while Wi-Fi starts. A larger read is dropped and
drained instead of aborting the sdio_read task. The component is fetched,
not committed, so this reapplies after every fetch.
"""

from __future__ import annotations

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

PREFILL_DECL = (
    "void mempool_prefill(struct mempool *mp, int count);\n"
)
PREFILL_FN = """
void mempool_prefill(struct mempool *mp, int count)
{
#ifdef H_USE_MEMPOOL
	void *held[32];
	int n = count;
	int got = 0;
	if (!mp || n <= 0) {
		return;
	}
	if (n > 32) {
		n = 32;
	}
	for (int i = 0; i < n; i++) {
		void *buf = mempool_alloc(mp, (int)mp->block_size, 0);
		if (!buf) {
			break;
		}
		held[got++] = buf;
	}
	for (int i = 0; i < got; i++) {
		mempool_free(mp, held[i]);
	}
	ESP_LOGI(MEM_TAG, "prefilled %d/%d blocks of %u", got, count, (unsigned)mp->block_size);
#else
	(void)mp;
	(void)count;
#endif
}
"""

SDIO_OLD = """\tbuf_mp_g = mempool_create(MAX_SDIO_BUFFER_SIZE);
#ifdef H_USE_MEMPOOL
\tassert(buf_mp_g);
#endif
"""
SDIO_NEW = """\tbuf_mp_g = mempool_create(MAX_SDIO_BUFFER_SIZE);
#ifdef H_USE_MEMPOOL
\tassert(buf_mp_g);
\t/* Four blocks. The pool still grows from the heap. Filling the
\t * whole TX+RX depth held about 64 KB and left the voice task with
\t * no internal block. */
\tmempool_prefill(buf_mp_g, 4);
#endif
"""

STA_OLD = """\tchannel->memp = mempool_create(MAX_TRANSPORT_BUFFER_SIZE);
#ifdef H_USE_MEMPOOL
\tassert(channel->memp);
#endif
"""
STA_NEW = """\tchannel->memp = mempool_create(MAX_TRANSPORT_BUFFER_SIZE);
#ifdef H_USE_MEMPOOL
\tassert(channel->memp);
\t/* STA carries the association burst. Other interfaces only need a few. */
\tmempool_prefill(channel->memp, if_type == ESP_STA_IF ? 4 : 1);
#endif
"""


def patch_text(path: Path, old: str, new: str, label: str) -> str:
    text = path.read_text()
    if new in text:
        return text
    if old not in text:
        raise SystemExit(f"{path}: {label} anchor missing")
    return text.replace(old, new, 1)


def shrink_existing(root: Path) -> None:
    hosted = root / "managed_components" / "espressif__esp_hosted"
    pairs = (
        (hosted / "host/drivers/transport/sdio/sdio_drv.c",
         "mempool_prefill(buf_mp_g, H_SDIO_TX_Q + H_SDIO_RX_Q);",
         "mempool_prefill(buf_mp_g, 4);"),
        (hosted / "host/drivers/transport/transport_drv.c",
         "mempool_prefill(channel->memp, if_type == ESP_STA_IF ? H_SDIO_TX_Q : 4);",
         "mempool_prefill(channel->memp, if_type == ESP_STA_IF ? 4 : 1);"),
    )
    for path, old, new in pairs:
        if not path.is_file():
            continue
        text = path.read_text()
        if old in text:
            path.write_text(text.replace(old, new, 1))


def patch_tree(root: Path) -> None:
    shrink_existing(root)
    hosted = root / "managed_components" / "espressif__esp_hosted"
    if not hosted.is_dir():
        print(f"esp_hosted not fetched yet, skip {hosted}")
        return
    header = hosted / "host/drivers/mempool/mempool.h"
    source = hosted / "host/drivers/mempool/mempool.c"
    sdio = hosted / "host/drivers/transport/sdio/sdio_drv.c"
    transport = hosted / "host/drivers/transport/transport_drv.c"
    htext = header.read_text()
    if PREFILL_DECL not in htext:
        anchor = "void mempool_free(struct mempool* mp, void *mem);\n"
        if anchor not in htext:
            raise SystemExit(f"{header}: declaration anchor missing")
        htext = htext.replace(anchor, anchor + PREFILL_DECL, 1)
        header.write_text(htext)
    stext = source.read_text()
    if "void mempool_prefill(" not in stext:
        stext = stext.rstrip() + "\n" + PREFILL_FN
        source.write_text(stext + "\n")
    if "mempool_prefill(buf_mp_g, 4)" not in sdio.read_text():
        sdio.write_text(patch_text(sdio, SDIO_OLD, SDIO_NEW, "sdio pool"))
    if "mempool_prefill(channel->memp, if_type == ESP_STA_IF ? 4 : 1)" not in transport.read_text():
        transport.write_text(patch_text(transport, STA_OLD, STA_NEW, "sta pool"))
    print(f"patched {hosted}")


RX_ASSERT_OLD = """\t\trxbuff = sdio_rx_get_buffer(len_from_slave);
\t\tassert(rxbuff);
"""
RX_ASSERT_NEW = """\t\trxbuff = sdio_rx_get_buffer(len_from_slave);
\t\tif (!rxbuff) {
\t\t\tESP_LOGE(TAG, "drop rx, no buffer for %u bytes", (unsigned)len_from_slave);
\t\t\tSDIO_DRV_UNLOCK();
\t\t\tcontinue;
\t\t}
"""
STREAM_ASSERT_OLD = """\t\t*buf = (uint8_t *)MEM_ALLOC(len);
\t\tassert(*buf);
"""
STREAM_ASSERT_NEW = """\t\t/* Slot stays reserved. A failed grow must not throw it away. */
\t\tif (*buf) {
\t\t\tgroky_sdio_log_drop(len);
\t\t\tESP_LOGE(TAG, "rx stream %u larger than slot %u", (unsigned)len,
\t\t\t\t(unsigned)double_buf.buffer[index].buf_size);
\t\t\treturn NULL;
\t\t}
\t\t*buf = (uint8_t *)MEM_ALLOC(len);
\t\tif (!*buf) {
\t\t\tgroky_sdio_log_drop(len);
\t\t\tESP_LOGE(TAG, "rx stream buf %u failed", (unsigned)len);
\t\t\treturn NULL;
\t\t}
"""


def soften_asserts(root: Path) -> None:
    hosted = root / "managed_components" / "espressif__esp_hosted"
    sdio = hosted / "host/drivers/transport/sdio/sdio_drv.c"
    if not sdio.is_file():
        return
    text = sdio.read_text()
    changed = False
    if "drop rx, no buffer" not in text:
        if RX_ASSERT_OLD not in text:
            raise SystemExit(f"{sdio}: rx assert anchor missing")
        text = text.replace(RX_ASSERT_OLD, RX_ASSERT_NEW, 1)
        changed = True
    if "rx stream buf" not in text:
        if STREAM_ASSERT_OLD not in text:
            raise SystemExit(f"{sdio}: stream assert anchor missing")
        text = text.replace(STREAM_ASSERT_OLD, STREAM_ASSERT_NEW, 1)
        changed = True
    if changed:
        sdio.write_text(text)
        print(f"softened rx asserts in {sdio}")


RESERVE_ANCHOR = (
    "\tdouble_buf.read_index = -1; // indicates we are not reading anything\n"
    "\tdouble_buf.write_index = 0; // we will write into the first buffer\n"
)
# Stable marker. tune_stream inserts this once and refuses to insert it again.
SLOT_SENTINEL = "GROKY_SLOT_RESERVE"
# Both slots MEM_ALLOC(8192) while Wi-Fi starts.
# The sentinel is only there so a second configure does not allocate again.
RESERVE_BLOCK = """\
\t/* GROKY_SLOT_RESERVE: both receive slots are 8 KB, allocated once at init. */
\tfor (int stream_i = 0; stream_i < 2; stream_i++) {
\t\tdouble_buf.buffer[stream_i].buf = (uint8_t *)MEM_ALLOC(8192);
\t\tif (double_buf.buffer[stream_i].buf) {
\t\t\tdouble_buf.buffer[stream_i].buf_size = 8192;
\t\t}
\t}
"""

_RESERVE_COMMENT = (
    r"[ \t]*/\* (?:The slave aggregates|One 8 KB slot|GROKY_SLOT_RESERVE:)"
    r"(?:.|\n)*?\*/\n"
)
_SLOT_BODY = (
    r"[ \t]*static const int slot_bytes\[2\] = \{8192, (?:4096|8192)\};\n"
    r"[ \t]*for \(int stream_i = 0; stream_i < 2; stream_i\+\+\) \{\n"
    r"[ \t]*double_buf\.buffer\[stream_i\]\.buf = \(uint8_t \*\)MEM_ALLOC\(slot_bytes\[stream_i\]\);\n"
    r"[ \t]*if \(double_buf\.buffer\[stream_i\]\.buf\) \{\n"
    r"[ \t]*double_buf\.buffer\[stream_i\]\.buf_size = slot_bytes\[stream_i\];\n"
    r"[ \t]*\}\n"
    r"[ \t]*\}\n"
)
_RESERVE_PATTERNS = (
    re.compile(_RESERVE_COMMENT + r"[ \t]*\{\n" + _SLOT_BODY + r"[ \t]*\}\n"),
    re.compile(r"[ \t]*\{\n" + _SLOT_BODY + r"[ \t]*\}\n"),
    re.compile(
        r"[ \t]*for \(int stream_i = 0; stream_i < 2; stream_i\+\+\) \{\n"
        r"[ \t]*double_buf\.buffer\[stream_i\]\.buf = \(uint8_t \*\)MEM_ALLOC\(8192\);\n"
        r"[ \t]*if \(double_buf\.buffer\[stream_i\]\.buf\) \{\n"
        r"[ \t]*double_buf\.buffer\[stream_i\]\.buf_size = 8192;\n"
        r"[ \t]*\}\n"
        r"[ \t]*\}\n"
    ),
    re.compile(_RESERVE_COMMENT),
)

PKT_ALLOC_OLD = (
    "\t\tpkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);\n"
    "\t\tassert(pkt_rxbuff);\n"
)
PKT_ALLOC_NEW = """\
\t\tpkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
\t\tif (!pkt_rxbuff) {
\t\t\tgroky_sdio_log_drop(len);
\t\t\tESP_LOGE(TAG, "drop rx, pkt alloc failed");
\t\t\treturn ESP_FAIL;
\t\t}
"""


def reservation_count(text: str) -> int:
    return text.count(SLOT_SENTINEL)


def _strip_reservations(text: str) -> str:
    previous = None
    while previous != text:
        previous = text
        if RESERVE_BLOCK in text:
            text = text.replace(RESERVE_BLOCK, "", 1)
        for pattern in _RESERVE_PATTERNS:
            text = pattern.sub("", text, count=1)
    return text


def ensure_slot_reservation(text: str) -> str:
    """Leave exactly one slot reservation. A second call returns the same bytes."""
    if (
        text.count(RESERVE_BLOCK) == 1
        and reservation_count(text) == 1
        and "slot_bytes" not in text
        and "8192, 4096" not in text
        and "The slave aggregates" not in text
    ):
        return text
    text = _strip_reservations(text)
    if reservation_count(text) != 0 or "slot_bytes" in text or "MEM_ALLOC(8192)" in text:
        raise SystemExit("slot reservation strip left a copy behind")
    if RESERVE_ANCHOR not in text:
        raise SystemExit("double-buf anchor missing")
    return text.replace(RESERVE_ANCHOR, RESERVE_ANCHOR + RESERVE_BLOCK, 1)


def restore_pkt_assert(text: str) -> str:
    """Keep assert(pkt_rxbuff). A later drop replacement is reverted."""
    if PKT_ALLOC_NEW in text:
        return text.replace(PKT_ALLOC_NEW, PKT_ALLOC_OLD)
    return text

KEEP_SLOT_OLD = """\
\tif (len > 8192) {
\t\tESP_LOGE(TAG, "rx stream %u exceeds cap", (unsigned)len);
\t\treturn NULL;
\t}
\tif (len > double_buf.buffer[index].buf_size) {
\t\tif (*buf) {
\t\t\t// free already allocated memory
\t\t\tg_h.funcs->_h_free(*buf);
\t\t}
\t\t*buf = (uint8_t *)MEM_ALLOC(len);
\t\tif (!*buf) {
\t\t\tESP_LOGE(TAG, "rx stream buf %u failed", (unsigned)len);
\t\t\tdouble_buf.buffer[index].buf_size = 0;
\t\t\treturn NULL;
\t\t}
\t\tdouble_buf.buffer[index].buf_size = len;
\t\tESP_LOGD(TAG, "buf %d size: %ld", index, double_buf.buffer[index].buf_size);
\t}
\treturn *buf;
"""

KEEP_SLOT_NEW = """\
\tif (len > 8192) {
\t\tgroky_sdio_log_drop(len);
\t\tESP_LOGE(TAG, "rx stream %u exceeds cap", (unsigned)len);
\t\treturn NULL;
\t}
\tif (*buf != NULL && len <= double_buf.buffer[index].buf_size) {
\t\treturn *buf;
\t}
\t/* Slot stays reserved. A failed grow must not throw the buffer away. */
\tif (*buf != NULL) {
\t\tgroky_sdio_log_drop(len);
\t\tESP_LOGE(TAG, "rx stream %u larger than slot %u", (unsigned)len,
\t\t\t(unsigned)double_buf.buffer[index].buf_size);
\t\treturn NULL;
\t}
\t*buf = (uint8_t *)MEM_ALLOC(len);
\tif (!*buf) {
\t\tgroky_sdio_log_drop(len);
\t\tESP_LOGE(TAG, "rx stream buf %u failed", (unsigned)len);
\t\treturn NULL;
\t}
\tdouble_buf.buffer[index].buf_size = len;
\treturn *buf;
"""

DROP_LOG_FN = """
#include "esp_heap_caps.h"

void groky_sdio_rx_dropped(uint32_t len) __attribute__((weak));
void groky_sdio_rx_dropped(uint32_t len)
{
	(void)len;
}

static void groky_sdio_log_drop(uint32_t len)
{
	ESP_LOGE(TAG, "drop rx len %u dma free %u largest %u",
		(unsigned)len,
		(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
		(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
	groky_sdio_rx_dropped(len);
}
"""

CAP_ANCHOR = "\tif (len > double_buf.buffer[index].buf_size) {\n"
CAP_INSERT = """\
\tif (len > 8192) {
\t\tESP_LOGE(TAG, "rx stream %u exceeds cap", (unsigned)len);
\t\treturn NULL;
\t}
""" + CAP_ANCHOR

DRAIN_OLD = """\
\t\tif (!rxbuff) {
\t\t\tESP_LOGE(TAG, "drop rx, no buffer for %u bytes", (unsigned)len_from_slave);
\t\t\tSDIO_DRV_UNLOCK();
\t\t\tcontinue;
\t\t}
"""
DRAIN_NEW = """\
\t\tif (!rxbuff) {
\t\t\tESP_LOGE(TAG, "drop rx, no buffer for %u bytes", (unsigned)len_from_slave);
\t\t\tuint32_t left = len_from_slave;
\t\t\tuint8_t scratch[512];
\t\t\twhile (left) {
\t\t\t\tuint32_t n = left > sizeof(scratch) ? (uint32_t)sizeof(scratch) : left;
#if H_SDIO_RX_BLOCK_ONLY_XFER
\t\t\t\tuint32_t block_n = ((n + ESP_BLOCK_SIZE - 1) / ESP_BLOCK_SIZE) * ESP_BLOCK_SIZE;
\t\t\t\tif (g_h.funcs->_h_sdio_read_block(sdio_handle,
\t\t\t\t\t\tESP_SLAVE_CMD53_END_ADDR - left, scratch, block_n, ACQUIRE_LOCK)) {
\t\t\t\t\tbreak;
\t\t\t\t}
#else
\t\t\t\tif (g_h.funcs->_h_sdio_read_block(sdio_handle,
\t\t\t\t\t\tESP_SLAVE_CMD53_END_ADDR - left, scratch, n, ACQUIRE_LOCK)) {
\t\t\t\t\tbreak;
\t\t\t\t}
#endif
\t\t\t\tleft -= n;
\t\t\t}
\t\t\tsdio_rx_byte_count = (sdio_rx_byte_count + (len_from_slave - left)) % ESP_RX_BYTE_MAX;
\t\t\tSDIO_DRV_UNLOCK();
\t\t\tcontinue;
\t\t}
"""


def tune_stream(root: Path) -> None:
    sdio = root / "managed_components" / "espressif__esp_hosted" / "host/drivers/transport/sdio/sdio_drv.c"
    if not sdio.is_file():
        return
    text = sdio.read_text()
    original = text
    try:
        text = ensure_slot_reservation(text)
    except SystemExit as exc:
        raise SystemExit(f"{sdio}: {exc}") from exc
    if "rx stream %u exceeds cap" not in text:
        if CAP_ANCHOR not in text:
            raise SystemExit(f"{sdio}: stream grow anchor missing")
        text = text.replace(CAP_ANCHOR, CAP_INSERT, 1)
    if "uint8_t scratch[512]" not in text and DRAIN_OLD in text:
        text = text.replace(DRAIN_OLD, DRAIN_NEW, 1)
    if "slot stays reserved" not in text and KEEP_SLOT_OLD in text:
        text = text.replace(KEEP_SLOT_OLD, KEEP_SLOT_NEW, 1)
    if "static void groky_sdio_log_drop" not in text:
        anchor = "static const char TAG[] = \"H_SDIO_DRV\";\n"
        if anchor not in text:
            raise SystemExit(f"{sdio}: tag anchor missing")
        text = text.replace(anchor, anchor + DROP_LOG_FN, 1)
    if "drop rx, no buffer for %u bytes" in text and "groky_sdio_log_drop(len_from_slave)" not in text:
        text = text.replace(
            'ESP_LOGE(TAG, "drop rx, no buffer for %u bytes", (unsigned)len_from_slave);',
            "groky_sdio_log_drop(len_from_slave);\n"
            '\t\t\tESP_LOGE(TAG, "drop rx, no buffer for %u bytes", (unsigned)len_from_slave);',
            1,
        )
    text = restore_pkt_assert(text)
    if text != original:
        sdio.write_text(text)
    print(f"tuned streaming rx in {sdio} reservations {reservation_count(text)}")


def main() -> None:
    patch_tree(ROOT)
    soften_asserts(ROOT)
    tune_stream(ROOT)
    patch_tree(ROOT / "factory")
    soften_asserts(ROOT / "factory")
    tune_stream(ROOT / "factory")


if __name__ == "__main__":
    main()
