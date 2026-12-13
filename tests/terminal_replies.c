/* Run the same requests as scripts/riptel-loopback.py in one session.
 * Input and output use one hex record per request for binary-safe pipes. */
#include "ripscrip.h"
#include "drawing.h"
#include <stdio.h>

static uint8_t framebuffer[640 * 400];
static uint16_t palette[256];

void palette_write_rgb565(uint8_t i, uint16_t v) { palette[i] = v; }
uint16_t palette_read_rgb565(uint8_t i) { return palette[i]; }
void riplib_host_tx(const char *bytes, int len) {
    for (int i = 0; i < len; i++) printf("%02x", (unsigned)(uint8_t)bytes[i]);
}

static int digit(int ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

int main(void) {
    static rip_state_t s;
    comp_context_t ctx = {0};
    ctx.target = framebuffer;
    draw_init(framebuffer, 640, 640, 400);
    rip_init_first(&s);
    s.tw_use_cells = true;
    int ch, status = 0;
    while ((ch = getchar()) != EOF) {
        if (ch == '\n') { putchar('\n'); continue; }
        int hi = digit(ch), lo = digit(getchar());
        if (hi < 0 || lo < 0) { status = 1; break; }
        rip_process(&s, &ctx, (uint8_t)(hi * 16 + lo));
    }
    psram_arena_destroy(&s.psram_arena);
    return status;
}
