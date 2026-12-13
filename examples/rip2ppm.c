/*
 * rip2ppm — Render a RIPscrip stream to a PPM image
 *
 * Reads RIPscrip wire bytes from a file (or stdin), runs them through
 * the parser, and writes the final 640x400 framebuffer to a PPM image.
 *
 * Build: cmake -DRIPLIB_BUILD_EXAMPLES=ON .. && cmake --build .
 * Run:   ./rip2ppm input.rip output.ppm
 *        ./rip2ppm input.rip          (PPM goes to stdout)
 *        ./rip2ppm - output.ppm       (RIP from stdin)
 *        ./rip2ppm --text-cells -     (RIPtel units for |w)
 */

#include "ripscrip.h"
#include "drawing.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

#define W 640
#define H 400

static uint8_t fb[W * H];

static void rgb565_to_rgb888(uint16_t v, uint8_t out[3]) {
    out[0] = (uint8_t)((v >> 8) & 0xF8);  /* R: 5 bits high */
    out[1] = (uint8_t)((v >> 3) & 0xFC);  /* G: 6 bits middle */
    out[2] = (uint8_t)((v << 3) & 0xF8);  /* B: 5 bits low */
}

int main(int argc, char *argv[]) {
    bool text_cells = argc > 1 && strcmp(argv[1], "--text-cells") == 0;
    int first = text_cells ? 2 : 1;
    if (argc < first + 1 || argc > first + 2) {
        fprintf(stderr, "Usage: %s [--text-cells] INFILE [OUTFILE]\n", argv[0]);
        fprintf(stderr, "  --text-cells  Interpret |w coordinates as RIPtel text cells\n");
        fprintf(stderr, "  INFILE  — '.rip' wire bytes, or '-' for stdin\n");
        fprintf(stderr, "  OUTFILE — '.ppm' image, or omit for stdout\n");
        return 1;
    }

    /* RIP and P6 are binary. The Windows CRT otherwise treats SUB as EOF
     * and translates newlines on pipes and redirected standard streams. */
#if defined(_WIN32)
    if ((strcmp(argv[first], "-") == 0 && _setmode(_fileno(stdin), _O_BINARY) == -1) ||
        (argc == first + 1 && _setmode(_fileno(stdout), _O_BINARY) == -1)) {
        perror("binary standard stream");
        return 1;
    }
#endif
    FILE *in = (strcmp(argv[first], "-") == 0) ? stdin : fopen(argv[first], "rb");
    if (!in) { perror(argv[first]); return 1; }

    static rip_state_t s;
    comp_context_t ctx;
    memset(&s, 0, sizeof(s));
    memset(&ctx, 0, sizeof(ctx));
    memset(fb, 0, sizeof(fb));
    ctx.target = fb;
    draw_init(fb, W, W, H);
    rip_init_first(&s);
    s.tw_use_cells = text_cells;

    int c;
    while ((c = fgetc(in)) != EOF)
        rip_process(&s, &ctx, (uint8_t)c);
    if (in != stdin) fclose(in);

    FILE *out;
    if (argc == first + 2) {
        out = fopen(argv[first + 1], "wb");
        if (!out) { perror(argv[first + 1]); psram_arena_destroy(&s.psram_arena); return 1; }
    } else {
        out = stdout;
    }

    fprintf(out, "P6\n%d %d\n255\n", W, H);
    uint8_t rgb[3];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t idx = fb[y * W + x];
            rgb565_to_rgb888(palette_read_rgb565(idx), rgb);
            fwrite(rgb, 1, 3, out);
        }
    }

    if (out != stdout) fclose(out);
    psram_arena_destroy(&s.psram_arena);
    return 0;
}
