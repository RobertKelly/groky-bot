#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Console input from two ports (UART0 and USB-JTAG).
 *
 * The console task reads both ports. The host may send the same bytes to
 * both ports, so each port has its own line: the two copies never mix, and a finished line that is the same as a line
 * the other port finished a moment ago is dropped as the second copy.
 * A port used on its own is never affected: a repeat only counts when it
 * comes from the other port. Pure C so host tests can drive it. */

#define CONSOLE_INPUT_PORTS 2
#define CONSOLE_INPUT_LINE 256
/* How close the two copies of one line can finish, in ms. */
#define CONSOLE_INPUT_DUP_MS 300u

typedef enum {
    CONSOLE_INPUT_NONE = 0, /* no line finished */
    CONSOLE_INPUT_LINE_READY, /* a line finished: take it with console_input_line */
    CONSOLE_INPUT_EMPTY,      /* an empty line finished (prompt only) */
    CONSOLE_INPUT_DUPLICATE,  /* the other port's copy of a line already taken */
} console_input_event_t;

typedef struct {
    char line[CONSOLE_INPUT_LINE];
    int used;
    bool ate_nl; /* the last byte ended a line (CRLF counts once) */
} console_input_port_t;

typedef struct {
    console_input_port_t port[CONSOLE_INPUT_PORTS];
    char last[CONSOLE_INPUT_LINE];
    int last_port;     /* port that ran the last line, -1 if none */
    uint32_t last_ms;  /* when it ran */
    bool last_paired;  /* its copy from the other port was already dropped */
} console_input_t;

void console_input_init(console_input_t *in);
/* Feed one byte from port (0 or 1). now_ms is a millisecond clock. */
console_input_event_t console_input_feed(console_input_t *in, int port, uint8_t ch, uint32_t now_ms);
/* The finished line of port, valid after CONSOLE_INPUT_LINE_READY. */
const char *console_input_line(const console_input_t *in, int port);
int console_input_used(const console_input_t *in, int port);
