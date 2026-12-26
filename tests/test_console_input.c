#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "console_input.h"

static console_input_t in;
static int runs;

/* Type text (with its line ending) on port, one byte at a time, starting at
 * t0 ms. Returns how many lines ran. */
static int type(int port, const char *text, uint32_t t0)
{
    int ran = 0;
    for (size_t i = 0; text[i] != '\0'; i++) {
        console_input_event_t ev = console_input_feed(&in, port, (uint8_t)text[i], t0 + (uint32_t)i);
        if (ev == CONSOLE_INPUT_LINE_READY) {
            ran++;
            runs++;
        }
    }
    return ran;
}

/* Both ports get the same bytes, interleaved as the console task reads
 * them: all of UART0's bytes, then all of USB-JTAG's. */
static int both(const char *text, uint32_t t0)
{
    return type(0, text, t0) + type(1, text, t0 + 1);
}

int main(void)
{
    console_input_init(&in);

    /* The bug: one typed "say" reaches both ports and ran twice. */
    assert(both("say hello\r", 1000) == 1);
    assert(strcmp(console_input_line(&in, 0), "say hello") == 0);

    /* Byte by byte interleaving of the two copies still runs once. */
    {
        int ran = 0;
        const char *t = "say again\n";
        for (size_t i = 0; t[i] != '\0'; i++) {
            ran += console_input_feed(&in, 0, (uint8_t)t[i], 2000 + (uint32_t)i) == CONSOLE_INPUT_LINE_READY;
            ran += console_input_feed(&in, 1, (uint8_t)t[i], 2000 + (uint32_t)i) == CONSOLE_INPUT_LINE_READY;
        }
        assert(ran == 1);
    }

    /* The same command typed twice on one port runs twice. */
    assert(type(0, "say hello\r", 3000) == 1);
    assert(type(0, "say hello\r", 3050) == 1);
    assert(type(1, "beep\r", 3100) == 1);
    assert(type(1, "beep\r", 3150) == 1);

    /* Only UART0 connected. */
    assert(type(0, "status\r\n", 4000) == 1);
    /* Only USB-JTAG connected. */
    assert(type(1, "status\r\n", 5000) == 1);

    /* Different commands on the two ports both run. */
    assert(type(0, "mute\r", 6000) == 1);
    assert(type(1, "unmute\r", 6010) == 1);

    /* The same line on the other port long afterwards is a new command. */
    assert(type(0, "wake\r", 7000) == 1);
    assert(type(1, "wake\r", 7000 + CONSOLE_INPUT_DUP_MS + 5) == 1);

    /* Three identical lines, one on UART0 and two on USB-JTAG: only the
     * second copy is dropped. */
    assert(type(0, "beep\r", 8000) == 1);
    assert(type(1, "beep\r", 8001) == 0);
    assert(type(1, "beep\r", 8002) == 1);

    /* CRLF counts as one line ending, and empty lines do not run. */
    console_input_init(&in);
    assert(console_input_feed(&in, 0, '\r', 9000) == CONSOLE_INPUT_EMPTY);
    assert(console_input_feed(&in, 0, '\n', 9000) == CONSOLE_INPUT_NONE);
    assert(type(0, "\r\n", 9010) == 0);

    /* Backspace edits only that port's line. */
    console_input_init(&in);
    type(0, "sax", 10000);
    type(1, "statu", 10000);
    console_input_feed(&in, 0, 0x7f, 10001);
    assert(type(0, "y hi\r", 10002) == 1);
    assert(strcmp(console_input_line(&in, 0), "say hi") == 0);
    assert(type(1, "s\r", 10010) == 1);
    assert(strcmp(console_input_line(&in, 1), "status") == 0);

    /* A line longer than the buffer is cut, not overrun. */
    console_input_init(&in);
    for (int i = 0; i < CONSOLE_INPUT_LINE + 20; i++) {
        console_input_feed(&in, 0, 'x', 12000);
    }
    assert(console_input_used(&in, 0) == CONSOLE_INPUT_LINE - 1);

    printf("console_input ok (%d commands ran)\n", runs);
    return 0;
}
