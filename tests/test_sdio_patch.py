#!/usr/bin/env python3
"""The SDIO slot reservation is inserted once, and a failed alloc is a drop."""

from __future__ import annotations

import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import check_hosted_mempool  # noqa: E402
import patch_hosted_mempool as patch  # noqa: E402

# Upstream shape: no reservation, and the queue alloc asserts.
PRISTINE = """\
static const char TAG[] = "H_SDIO_DRV";

static inline uint8_t * sdio_rx_get_buffer(uint32_t len)
{
	int index = double_buf.write_index;
	uint8_t ** buf = &double_buf.buffer[index].buf;

	if (len > double_buf.buffer[index].buf_size) {
		if (*buf) {
			g_h.funcs->_h_free(*buf);
		}
		*buf = (uint8_t *)MEM_ALLOC(len);
		assert(*buf);
		double_buf.buffer[index].buf_size = len;
	}
	return *buf;
}

static esp_err_t sdio_push_data_to_queue(uint8_t * buf, uint32_t buf_len)
{
	uint8_t * pkt_rxbuff = NULL;
	uint16_t len = 0;

	do {
		pkt_rxbuff = sdio_buffer_alloc(MEMSET_REQUIRED);
		assert(pkt_rxbuff);
	} while (buf_len);
	return ESP_OK;
}

static void sdio_read_task(void)
{
	uint8_t *rxbuff = NULL;
	uint32_t len_from_slave;
	while (1) {
		rxbuff = sdio_rx_get_buffer(len_from_slave);
		assert(rxbuff);
	}
}

static void sdio_init(void)
{
	double_buf.read_index = -1; // indicates we are not reading anything
	double_buf.write_index = 0; // we will write into the first buffer
}
"""

OLD_BLOCK = """\
	/* One 8 KB slot covers a read rounded up past 4 KB. The other stays
	 * at 4 KB so the TLS handshake still has a DMA block. */
	{
		static const int slot_bytes[2] = {8192, 4096};
		for (int stream_i = 0; stream_i < 2; stream_i++) {
			double_buf.buffer[stream_i].buf = (uint8_t *)MEM_ALLOC(slot_bytes[stream_i]);
			if (double_buf.buffer[stream_i].buf) {
				double_buf.buffer[stream_i].buf_size = slot_bytes[stream_i];
			}
		}
	}
"""

BOTH_8192 = """\
	for (int stream_i = 0; stream_i < 2; stream_i++) {
		double_buf.buffer[stream_i].buf = (uint8_t *)MEM_ALLOC(8192);
		if (double_buf.buffer[stream_i].buf) {
			double_buf.buffer[stream_i].buf_size = 8192;
		}
	}
"""


def expect(label: str, cond: bool) -> None:
    if not cond:
        raise SystemExit(f"fail {label}")
    print(f"ok {label}")


def apply_three(text: str) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        dest = (
            root
            / "managed_components/espressif__esp_hosted/host/drivers/transport/sdio/sdio_drv.c"
        )
        dest.parent.mkdir(parents=True)
        dest.write_text(text)
        patch.soften_asserts(root)
        patch.tune_stream(root)
        once = dest.read_text()
        patch.soften_asserts(root)
        patch.tune_stream(root)
        patch.soften_asserts(root)
        patch.tune_stream(root)
        thrice = dest.read_text()
    expect("run 1 and run 3 are the same bytes", once == thrice)
    expect("one reservation after three runs", thrice.count("GROKY_SLOT_RESERVE") == 1)
    golden = (ROOT / "tests" / "golden" / "sdio_slot_reserve.txt").read_text()
    expect("one slot_bytes declaration is absent", thrice.count("slot_bytes") == 0)
    expect("pkt alloc assert stays", thrice.count("assert(pkt_rxbuff)") == 1)
    expect("pkt alloc drop is absent", "drop rx, pkt alloc failed" not in thrice)
    expect("reservation matches the golden block", thrice.count(golden) == 1)
    expect("patch block is the golden file", patch.RESERVE_BLOCK == golden)
    problems, reserves = check_hosted_mempool.audit_text(thrice)
    expect(f"audit clean ({problems})", problems == [] and reserves == 1)
    return thrice


def test_pristine_three_times() -> None:
    apply_three(PRISTINE)


def test_six_old_copies_collapse() -> None:
    dirty = PRISTINE.replace(patch.RESERVE_ANCHOR, patch.RESERVE_ANCHOR + OLD_BLOCK * 6, 1)
    expect("fixture starts with six copies", dirty.count("static const int slot_bytes[2]") == 6)
    once = patch.ensure_slot_reservation(dirty)
    twice = patch.ensure_slot_reservation(once)
    thrice = patch.ensure_slot_reservation(twice)
    expect("six copies become one", once.count("GROKY_SLOT_RESERVE") == 1)
    expect("collapsed slots are both 8192", "MEM_ALLOC(8192)" in once and "8192, 4096" not in once)
    expect("collapse stays byte-identical", once == twice == thrice)


def test_both_8192_becomes_one_split() -> None:
    dirty = PRISTINE.replace(patch.RESERVE_ANCHOR, patch.RESERVE_ANCHOR + BOTH_8192, 1)
    once = patch.ensure_slot_reservation(dirty)
    twice = patch.ensure_slot_reservation(once)
    expect("8192 pair is replaced once", once.count("GROKY_SLOT_RESERVE") == 1)
    expect("8192 pair result is stable", once == twice)
    expect("both slots are 8192", once.count("MEM_ALLOC(8192)") == 1 and "8192, 4096" not in once)


def test_one_4kb_reservation_is_replaced() -> None:
    dirty = PRISTINE.replace(patch.RESERVE_ANCHOR, patch.RESERVE_ANCHOR + OLD_BLOCK, 1)
    dirty = dirty.replace("One 8 KB slot", "GROKY_SLOT_RESERVE: one 8 KB slot", 1)
    expect("starts as one 4 KB reservation", dirty.count("GROKY_SLOT_RESERVE") == 1)
    once = patch.ensure_slot_reservation(dirty)
    twice = patch.ensure_slot_reservation(once)
    expect("4 KB reservation becomes two 8 KB slots", "MEM_ALLOC(8192)" in once and "8192, 4096" not in once)
    expect("replacement stays byte-identical", once == twice and once.count("GROKY_SLOT_RESERVE") == 1)


def test_audit_rejects_a_duplicate() -> None:
    tuned = apply_three(PRISTINE)
    doubled = tuned.replace(patch.RESERVE_BLOCK, patch.RESERVE_BLOCK * 2, 1)
    problems, reserves = check_hosted_mempool.audit_text(doubled)
    expect("audit rejects two reservations", reserves == 2 and any("count 2" in item for item in problems))


def main() -> None:
    test_pristine_three_times()
    test_six_old_copies_collapse()
    test_both_8192_becomes_one_split()
    test_one_4kb_reservation_is_replaced()
    test_audit_rejects_a_duplicate()
    print("sdio patch checks passed")


if __name__ == "__main__":
    main()
