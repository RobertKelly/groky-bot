#include "console_input.h"

#include <string.h>

void console_input_init(console_input_t *in)
{
    if (in == NULL) {
        return;
    }
    memset(in, 0, sizeof(*in));
    in->last_port = -1;
}

const char *console_input_line(const console_input_t *in, int port)
{
    return in->port[port].line;
}

int console_input_used(const console_input_t *in, int port)
{
    return in->port[port].used;
}

console_input_event_t console_input_feed(console_input_t *in, int port, uint8_t ch, uint32_t now_ms)
{
    console_input_port_t *p;
    if (in == NULL || port < 0 || port >= CONSOLE_INPUT_PORTS) {
        return CONSOLE_INPUT_NONE;
    }
    p = &in->port[port];
    if (ch == '\r') {
        ch = '\n';
    }
    if (ch == '\n') {
        if (p->used == 0) {
            bool again = p->ate_nl;
            p->ate_nl = true;
            return again ? CONSOLE_INPUT_NONE : CONSOLE_INPUT_EMPTY;
        }
        p->ate_nl = true;
        p->line[p->used] = '\0';
        p->used = 0;
        if (in->last_port >= 0 && in->last_port != port && !in->last_paired &&
            (uint32_t)(now_ms - in->last_ms) <= CONSOLE_INPUT_DUP_MS && strcmp(in->last, p->line) == 0) {
            in->last_paired = true;
            return CONSOLE_INPUT_DUPLICATE;
        }
        strcpy(in->last, p->line);
        in->last_port = port;
        in->last_ms = now_ms;
        in->last_paired = false;
        return CONSOLE_INPUT_LINE_READY;
    }
    p->ate_nl = false;
    if (ch == 0x7f || ch == '\b') {
        if (p->used > 0) {
            p->used--;
        }
        return CONSOLE_INPUT_NONE;
    }
    if (p->used >= CONSOLE_INPUT_LINE - 1) {
        return CONSOLE_INPUT_NONE;
    }
    p->line[p->used++] = (char)ch;
    return CONSOLE_INPUT_NONE;
}
