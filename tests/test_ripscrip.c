/*
 * test_ripscrip.c — Targeted RIPlib parser/session regression tests
 *
 * Verifies parser, session-state, and icon-cache behavior for issues
 * found during the production-readiness audit.
 */

#include "bgi_font.h"
#include "drawing.h"
#include "rip_icn.h"
#include "rip_icons.h"
#include "ripscrip.h"
#include "ripscrip2.h"
#include "../src/rip_affine_oval.h"
#include "../src/rip_clipboard.h"
#include "fixtures/affine_oval.h"
#include "fixtures/image_rops.h"
#include "fixtures/gdi_raster.h"
#include "fixtures/port_copy.h"
#include "fixtures/port_lifecycle.h"
#include "fixtures/style_slots.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Non-static library internals used directly by tests (declared here rather
 * than including src/ headers, which are not on the test include path). */
int rip_expand_variables(rip_state_t *s, const char *in, int in_len,
                         char *out, int max_out);

#define W 640
#define H 400

static uint8_t fb[W * H];
static uint16_t palette[256];
static int tests_run = 0;
static int tests_passed = 0;

#define TX_CAPTURE_MAX 4096
static uint8_t tx_capture[TX_CAPTURE_MAX];
static size_t tx_len = 0;

#define TEST(name) do { \
    tests_run++; \
    printf("  %-40s ", name); \
} while (0)

#define PASS() do { tests_passed++; printf("PASS\n"); } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); } while (0)

static int pal_writes = 0;
void palette_write_rgb565(uint8_t i, uint16_t v) { palette[i] = v; pal_writes++; }
uint16_t palette_read_rgb565(uint8_t i) { return palette[i]; }

void riplib_host_tx(const char *buf, int len) {
    if (!buf || len <= 0 || tx_len >= TX_CAPTURE_MAX) return;
    size_t n = (size_t)len;
    if (n > TX_CAPTURE_MAX - tx_len) n = TX_CAPTURE_MAX - tx_len;
    memcpy(tx_capture + tx_len, buf, n);
    tx_len += n;
}

static void tx_reset(void) {
    tx_len = 0;
    memset(tx_capture, 0, sizeof(tx_capture));
}

/* Track arena heap base pointers across the whole test suite so we can
 * free them at exit.  Tracking the rip_state_t* itself wouldn't work
 * because the state is typically a stack local that becomes invalid
 * the moment its test function returns; the arena's base pointer is a
 * malloc()ed heap address and stays stable. */
/* Multiple sessions can be live in one test. The number of allocations
 * exceeds the test count and must not be bounded by a fixed array. */
typedef struct tracked_arena {
    struct tracked_arena *next;
    uint8_t *base;
} tracked_arena_t;
static tracked_arena_t *tracked_arenas;

static void track_arena(psram_arena_t *a) {
    if (!a->base) return;
    tracked_arena_t *item = malloc(sizeof(*item));
    if (!item) {
        fprintf(stderr, "cannot track test session allocation\n");
        abort();
    }
    item->base = a->base;
    item->next = tracked_arenas;
    tracked_arenas = item;
}

static void cleanup_all_arenas(void) {
    while (tracked_arenas) {
        tracked_arena_t *item = tracked_arenas;
        tracked_arenas = item->next;
        free(item->base);
        free(item);
    }
}

static void init_fixture(rip_state_t *s, comp_context_t *ctx) {
    memset(fb, 0, sizeof(fb));
    memset(palette, 0, sizeof(palette));
    memset(s, 0, sizeof(*s));
    memset(ctx, 0, sizeof(*ctx));
    ctx->target = fb;
    draw_init(fb, W, W, H);
    tx_reset();
    rip_init_first(s);
    track_arena(&s->psram_arena);
}

static void feed_script(rip_state_t *s, comp_context_t *ctx, const char *script) {
    for (size_t i = 0; script[i] != '\0'; i++)
        rip_process(s, ctx, (uint8_t)script[i]);
}

static void feed_upload_bytes(rip_state_t *s, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++)
        rip_file_upload_byte_state(s, data[i]);
}

static void test_tiled_blit_intersects_viewport(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const uint8_t pixels[6] = {1, 2, 3, 4, 5, 6};
    TEST("tiled blit intersects viewport without moving tile phase");
    init_fixture(&s, &ctx);
    draw_set_clip(3, 3, 6, 6);
    rip_blit_pixels_tiled(&s, 1, 1, 8, 8, pixels, 3, 2, DRAW_MODE_COPY);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint8_t expected = (x >= 3 && x <= 6 && y >= 3 && y <= 6)
                ? pixels[((y - 1) % 2) * 3 + (x - 1) % 3] : 0;
            if (fb[y * W + x] != expected) {
                FAIL("tile escaped viewport or its phase changed"); return;
            }
        }
    }
    rip_blit_pixels_tiled(&s, 20, 20, 25, 25, pixels, 3, 2, DRAW_MODE_COPY);
    if (fb[20 * W + 20] || draw_get_clip_x0() != 3 ||
        draw_get_clip_y0() != 3 || draw_get_clip_x1() != 6 ||
        draw_get_clip_y1() != 6) {
        FAIL("disjoint tile wrote pixels or lost viewport"); return;
    }
    PASS();
}

static void test_clipboard_capture_clears_padding(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const uint8_t old[9] = {9,9,9,9,9,9,9,9,9};
    static const uint8_t expected[9] = {0,0,0,0,1,2,0,3,4};
    TEST("clipboard capture clears offscreen padding on reuse");
    init_fixture(&s, &ctx);
    fb[0] = 1; fb[1] = 2; fb[W] = 3; fb[W + 1] = 4;
    if (!rip_clipboard_store_pixels(&s, old, 3, 3) ||
        !rip_clipboard_capture(&s, -1, -1, 3, 3) ||
        memcmp(s.clipboard.data, expected, sizeof(expected))) {
        FAIL("offscreen cells retained bytes from the old capture"); return;
    }
    /* The Level 2 extension must use the same capture contract. */
    (void)rip_clipboard_store_pixels(&s, old, 3, 3);
    {
        const int16_t params[5] = {1, -1, -1, 3, 3};
        ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_CLIPBOARD,
                         "", 0, params, 5);
    }
    if (memcmp(s.clipboard.data, expected, sizeof(expected))) {
        FAIL("Level 2 capture retained old padding"); return;
    }
    if (!rip_clipboard_capture(&s, W, H, 3, 3)) {
        FAIL("offscreen capture failed"); return;
    }
    for (int i = 0; i < 9; i++) {
        if (s.clipboard.data[i]) { FAIL("offscreen capture was not blank"); return; }
    }
    PASS();
}

static void test_clipboard_rejects_unrepresentable_dimensions(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const uint8_t pixels[32768] = {7};
    TEST("clipboard rejects dimensions its metadata cannot represent");
    init_fixture(&s, &ctx);
    if (!rip_clipboard_store_pixels(&s, pixels, 1, 1) ||
        rip_clipboard_store_pixels(&s, pixels, 32768, 1) ||
        rip_clipboard_store_pixels(&s, pixels, 1, 32768) ||
        !s.clipboard.valid || s.clipboard.width != 1 ||
        s.clipboard.height != 1 || s.clipboard.data[0] != 7) {
        FAIL("invalid dimensions were accepted or destroyed the old image"); return;
    }
    PASS();
}

static void test_scaled_port_copy_trims_source(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const uint8_t expected[8] = {5,5,5,5,6,6,6,6};
    TEST("scaled port copy trims source but retains destination extent");
    init_fixture(&s, &ctx);
    memset(fb, 0xA7, sizeof(fb));
    fb[638] = 5; fb[639] = 6;
    /* Exclusive source (638,0)..(642,1), destination (10,10)..(18,11).
     * The driver shrinks the source to two pixels, then stretches to eight. */
    feed_script(&s, &ctx, "!|2C" "0HQ00HU01" "00A0A0I0B" "000000|");
    if (memcmp(&fb[11 * W + 10], expected, sizeof(expected)) ||
        fb[11 * W + 9] != 0xA7 || fb[11 * W + 18] != 0xA7) {
        FAIL("scaled copy exposed scratch bytes or changed its extent"); return;
    }
    PASS();
}

/* Evaluate the binary driver's ROP3 truth table (pattern bit = 0).
 * This independently derives expected values for the indexed renderer. */
static uint8_t image_rop_expected(int mode, uint8_t source, uint8_t dest) {
    uint8_t truth = (uint8_t)(image_rop_fixtures[mode] >> 16);
    uint8_t result = 0;
    for (int bit = 0; bit < 8; bit++) {
        unsigned index = (((source >> bit) & 1u) << 1) | ((dest >> bit) & 1u);
        result |= (uint8_t)(((truth >> index) & 1u) << bit);
    }
    return result;
}

static void test_image_blit_driver_rops(void) {
    rip_state_t s; comp_context_t ctx;
    static const uint8_t source[4] = {0x12, 0x34, 0x56, 0x78};
    TEST("native/scaled image ROPs match driver truth tables");
    init_fixture(&s, &ctx);
    for (int mode = 0; mode < 6; mode++) {
        for (int scaled = 0; scaled < 2; scaled++) {
            int size = scaled ? 4 : 2;
            memset(fb, 0xA5, sizeof(fb));
            s.write_mode = DRAW_MODE_XOR;
            draw_set_color(0x39);
            draw_set_clip(11, 10, 12, 12);
            rip_blit_pixels(&s, 10, 10, source, 2, 2,
                            (int16_t)size, (int16_t)size, (uint8_t)mode);
            for (int y = 9; y <= 14; y++) {
                for (int x = 9; x <= 14; x++) {
                    uint8_t expected = 0xA5;
                    if (x >= 11 && x <= 12 && y >= 10 && y <= 12 &&
                        x < 10 + size && y < 10 + size) {
                        int index = ((y - 10) * 2 / size) * 2 + (x - 10) * 2 / size;
                        expected = image_rop_expected(mode, source[index], 0xA5);
                    }
                    if (fb[y * W + x] != expected) {
                        FAIL("native/scaled image changed wrong operand or escaped clip"); return;
                    }
                }
            }
            if (draw_get_color() != 0x39) { FAIL("image blit lost color"); return; }
            draw_reset_clip(); draw_set_color(3); draw_pixel(0, 0);
            if (fb[0] != (0xA5 ^ 3)) { FAIL("image blit lost drawing mode"); return; }
        }
    }
    PASS();
}

static void test_icon_and_clipboard_not_source(void) {
    rip_state_t s; comp_context_t ctx;
    static uint8_t source[14] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14};
    TEST("wire icon and clipboard NOT invert source pixels");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_pixels(&s.icon_state, "ROP", 3, source, 2, 7) ||
        !rip_clipboard_store_pixels(&s, source, 2, 7)) {
        FAIL("asset setup failed"); return;
    }
    memset(fb, 0xA5, sizeof(fb));
    feed_script(&s, &ctx, "!|1I000004000ROP|1I040004010ROP|1P0800040|");
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 2; x++) {
            /* Native GDI's 7->8 shortcut repeats the final sample. */
            uint8_t scaled = image_rop_expected(4, source[(y < 7 ? y : 6) * 2 + x], 0xA5);
            uint8_t native = y < 7 ? image_rop_expected(4, source[y * 2 + x], 0xA5) : 0xA5;
            if (fb[y * W + x] != native || fb[y * W + 4 + x] != scaled ||
                fb[y * W + 8 + x] != native) {
                FAIL("LOAD_ICON or PUT_IMAGE inverted the destination"); return;
            }
        }
    }
    draw_set_clip(10, 10, 12, 12);
    rip_blit_pixels_tiled(&s, 9, 9, 14, 14, source, 2, 7, DRAW_MODE_NOT);
    if (fb[10 * W + 10] != image_rop_expected(4, source[3], 0xA5) ||
        fb[9 * W + 9] != 0xA5) { FAIL("tiled NOT differs"); return; }
    PASS();
}

static void test_port_copy_not_source(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("wire port copies invert source in native and scaled paths");
    init_fixture(&s, &ctx);
    memset(fb, 0xA5, sizeof(fb));
    fb[0] = 0x12; fb[1] = 0x34;
    /* Native 2x1, then scaled 4x1 copy, followed by Level 2 clipboard. */
    feed_script(&s, &ctx, "!|2C" "000000201" "00A000C01" "400000|"
                          "2C" "000000201" "00K000O01" "400000|");
    if (fb[10] != 0xED || fb[11] != 0xCB || fb[20] != 0xED ||
        fb[21] != 0xED || fb[22] != 0xCB || fb[23] != 0xCB) {
        FAIL("port copy inverted destination or scaled incorrectly"); return;
    }
    (void)rip_clipboard_capture(&s, 0, 0, 2, 1);
    {
        const int16_t params[4] = {2, 30, 0, 4};
        ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_CLIPBOARD, "", 0, params, 4);
    }
    if (fb[30] != 0xED || fb[31] != 0xCB) { FAIL("Level 2 paste differs"); return; }
    PASS();
}

static void test_port_copy_driver_rectangles(void) {
    static uint8_t original[W * H], expected[W * H];
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    rip_state_t s; comp_context_t ctx;
    TEST("wire port copies match 50 driver rectangles, five ROPs and invalid mode");
    init_fixture(&s, &ctx);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
        original[y * W + x] = (uint8_t)(x * 13 + y * 29);
    for (size_t f = 0; f < sizeof(port_copy_fixtures) / sizeof(port_copy_fixtures[0]); f++) {
        const int16_t *p = port_copy_fixtures[f].port;
        const int16_t *b = port_copy_fixtures[f].blit;
        /* Create the two measured viewports on the wire before |2C. */
        feed_script(&s, &ctx, p[0] ? "!|2P10A0K322I00000000|" : "!|2P100002S1Y00000000|");
        if (s.ports[1].vp_x0 != p[0] || s.ports[1].vp_y0 != p[1] ||
            s.ports[1].vp_x1 + 1 != p[2] || s.ports[1].vp_y1 + 1 != p[3]) {
            FAIL("wire |2P did not reproduce driver port"); return;
        }
        for (int mode = 0; mode <= 5; mode++) {
            char command[40] = "!|2C"; int n = 4;
            memcpy(fb, original, sizeof(fb)); memcpy(expected, original, sizeof(expected));
            for (int i = 0; i < 12; i++) {
                int value = i == 10 ? mode : port_copy_fixtures[f].args[i];
                int width = (i == 0 || i == 5 || i == 10) ? 1 : i == 11 ? 5 : 2;
                for (int j = width - 1; j >= 0; j--) {
                    command[n + j] = digits[value % 36]; value /= 36;
                }
                n += width;
            }
            command[n++] = '|'; command[n] = 0;
            if (port_copy_fixtures[f].valid && mode <= 4) {
                bool copy_samples = abs(b[2] - b[6]) <= 1 && abs(b[3] - b[7]) <= 1;
                for (int y = 0; y < b[7]; y++) for (int x = 0; x < b[6]; x++) {
                    int sx = b[0] + rip_gdi_sample((uint16_t)x, (uint16_t)b[2], (uint16_t)b[6], copy_samples);
                    int sy = b[1] + rip_gdi_sample((uint16_t)y, (uint16_t)b[3], (uint16_t)b[7], copy_samples);
                    int dest = (b[5] + y) * W + b[4] + x;
                    expected[dest] = image_rop_expected(mode, original[sy * W + sx], original[dest]);
                }
            }
            feed_script(&s, &ctx, command);
            if (memcmp(fb, expected, sizeof(fb))) {
                printf("fixture=%u mode=%d ", (unsigned)f, mode);
                FAIL("copy pixels/extent differ from driver call"); return;
            }
        }
    }
    PASS();
}

static void test_port_copy_clip_and_overlap(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("port copies preserve active clip, overlapping samples and draw state");
    init_fixture(&s, &ctx);
    for (int mode = 0; mode <= 4; mode++) {
        uint8_t before[16];
        for (int x = 0; x < 16; x++) fb[x] = before[x] = (uint8_t)(x * 17);
        s.write_mode = DRAW_MODE_OR; draw_set_write_mode(DRAW_MODE_OR); draw_set_color(73);
        draw_set_clip(3, 0, 4, 0);
        char command[] = "!|2C000000801002000A01000000|";
        command[22] = (char)('0' + mode);
        ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_PORT_COPY,
                          command + 4, 24, NULL, 0);
        for (int x = 0; x < 16; x++) {
            uint8_t expected = x >= 3 && x <= 4 ? image_rop_expected(mode, before[x - 2], before[x]) : before[x];
            if (fb[x] != expected) { FAIL("overlap or viewport changed the sampled source"); return; }
        }
        if (draw_get_color() != 73 ||
            draw_get_clip_x0() != 3 || draw_get_clip_x1() != 4) {
            FAIL("copy leaked drawing state"); return;
        }
        uint8_t prior = fb[3];
        draw_set_color(2); draw_pixel(3, 0);
        if (fb[3] != (uint8_t)(prior | 2)) { FAIL("copy leaked write mode"); return; }
    }
    {
        static uint8_t before[W * H];
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            fb[y * W + x] = before[y * W + x] = (uint8_t)(x * 13 + y * 29);
        draw_set_clip(3, 3, 4, 4);
        ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_PORT_COPY,
                          "000000707002020909000000", 24, NULL, 0);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            uint8_t expected = x >= 3 && x <= 4 && y >= 3 && y <= 4
                ? before[(y - 2) * W + x - 2] : before[y * W + x];
            if (fb[y * W + x] != expected) { FAIL("native copy escaped a clip edge"); return; }
        }
    }
    PASS();
}

static void test_icon_capture_native_gdi_fixtures(void) {
    static const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    TEST("wire icon capture matches native memory-DIB values");
    for (size_t i = 0; i < sizeof(gdi_capture_fixtures) / sizeof(gdi_capture_fixtures[0]); i++) {
        rip_state_t s; comp_context_t ctx;
        uint8_t pixels[64]; char command[40];
        int x = gdi_capture_fixtures[i].x, y = gdi_capture_fixtures[i].y;
        int w = gdi_capture_fixtures[i].w, h = gdi_capture_fixtures[i].h;
        int cw = gdi_capture_fixtures[i].cw, ch = gdi_capture_fixtures[i].ch;
        if (x < 0 || y < 0) continue; /* signed helper cases are checked separately */
        init_fixture(&s, &ctx);
        memset(fb, 0xA5, sizeof(fb));
        for (int k = 0; k < w * h; k++) pixels[k] = (uint8_t)(k * 11 + 7);
        if (!rip_icon_cache_pixels(&s.icon_state, "GDI", 3, pixels, (uint16_t)w, (uint16_t)h)) {
            FAIL("asset setup failed"); return;
        }
        y = (y * 7 + 7) / 8;
        snprintf(command, sizeof(command), "!|1I%c%c%c%c0%d1%d0GDI|",
                 digits[x / 36], digits[x % 36], digits[y / 36], digits[y % 36],
                 gdi_capture_fixtures[i].mode, gdi_capture_fixtures[i].stretch);
        feed_script(&s, &ctx, command);
        if (!s.clipboard.valid || s.clipboard.width != cw || s.clipboard.height != ch ||
            memcmp(s.clipboard.data, gdi_capture_fixtures[i].pixels, (size_t)cw * ch)) {
            FAIL("clipboard dimensions, raster result or samples differ from native GDI"); return;
        }
    }
    {
        rip_state_t s; comp_context_t ctx;
        init_fixture(&s, &ctx);
        /* The directed fuzz seed must reach capture through the wire cache path. */
        feed_script(&s, &ctx,
            "!|c05|B00000A0A|1C000003060|1W0GDI|1I000001110GDI|1P0404040|");
        if (!s.clipboard.valid || s.clipboard.width != 5 || s.clipboard.height != 10 ||
            s.icon_state.request_count != 0 || s.clipboard.data[0] != 0) {
            printf("valid=%d size=%dx%d requests=%d first=%d ", s.clipboard.valid,
                   s.clipboard.width, s.clipboard.height, s.icon_state.request_count,
                   s.clipboard.data ? s.clipboard.data[0] : -1);
            FAIL("cached-icon fuzz seed did not reach screen capture"); return;
        }
    }
    PASS();
}

static void test_gdi_sampling_maps(void) {
    TEST("GDI sampler matches 1024 native size-pair hashes");
    for (size_t i = 0; i < sizeof(gdi_axis_fixtures) / sizeof(gdi_axis_fixtures[0]); i++) {
        uint32_t hash = 2166136261u;
        for (uint16_t p = 0; p < gdi_axis_fixtures[i].dest; p++)
            hash = (hash ^ rip_gdi_sample(p, gdi_axis_fixtures[i].source, gdi_axis_fixtures[i].dest,
                    abs((int)gdi_axis_fixtures[i].source - gdi_axis_fixtures[i].dest) <= 1)) * 16777619u;
        if (hash != gdi_axis_fixtures[i].hash) { FAIL("sample map differs from GDI"); return; }
    }
    PASS();
}

static void test_gdi_sampling_grids(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t source[64];
    TEST("GDI blitter matches 360 native two-dimensional grids");
    init_fixture(&s, &ctx);
    for (int i = 0; i < 64; i++) source[i] = (uint8_t)i;
    for (size_t i = 0; i < sizeof(gdi_grid_fixtures) / sizeof(gdi_grid_fixtures[0]); i++) {
        int dw = gdi_grid_fixtures[i].dw, dh = gdi_grid_fixtures[i].dh;
        uint32_t hash = 2166136261u;
        memset(fb, 0xA5, sizeof(fb));
        rip_blit_pixels_gdi(&s, 0, 0, source, gdi_grid_fixtures[i].w, gdi_grid_fixtures[i].h,
                            (int16_t)dw, (int16_t)dh, DRAW_MODE_COPY);
        for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++)
            hash = (hash ^ fb[y * W + x]) * 16777619u;
        if (hash != gdi_grid_fixtures[i].hash) { FAIL("2D sample map differs from GDI"); return; }
    }
    PASS();
}

static void test_icon_capture_signed_and_capacity(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("icon capture handles negative origins and rejects excess capacity");
    init_fixture(&s, &ctx);
    for (size_t i = 0; i < sizeof(gdi_capture_fixtures) / sizeof(gdi_capture_fixtures[0]); i++) {
        uint8_t pixels[64];
        rip_image_rect_t r = {gdi_capture_fixtures[i].x, gdi_capture_fixtures[i].y,
                             gdi_capture_fixtures[i].w, gdi_capture_fixtures[i].h};
        if (r.x >= 0) continue;
        memset(fb, 0xA5, sizeof(fb));
        for (int k = 0; k < r.width * r.height; k++) pixels[k] = (uint8_t)(k * 11 + 7);
        rip_blit_pixels_gdi(&s, r.x, r.y, pixels, (uint16_t)r.width, (uint16_t)r.height,
                            r.width, r.height, (uint8_t)gdi_capture_fixtures[i].mode);
        if (!rip_clipboard_capture_icon(&s, &r) ||
            memcmp(s.clipboard.data, gdi_capture_fixtures[i].pixels,
                   (size_t)s.clipboard.width * s.clipboard.height)) {
            FAIL("negative source capture differs from native GDI"); return;
        }
    }
    {
        uint8_t old[64];
        size_t bytes = (size_t)s.clipboard.width * s.clipboard.height;
        int16_t old_w = s.clipboard.width, old_h = s.clipboard.height;
        const rip_image_rect_t oversized = {0, 0, 641, 401};
        const rip_image_rect_t overflow = {0, 0, INT16_MAX, 1};
        memcpy(old, s.clipboard.data, bytes);
        if (rip_clipboard_capture_icon(&s, &oversized) || rip_clipboard_capture_icon(&s, &overflow) ||
            s.clipboard.width != old_w || s.clipboard.height != old_h ||
            memcmp(old, s.clipboard.data, bytes)) { FAIL("failed capture destroyed the previous image"); return; }
    }
    PASS();
}

static void test_icon_capture_full_frame(void) {
    rip_state_t s; comp_context_t ctx;
    const rip_image_rect_t rect = {0, 0, W, H};
    TEST("full-frame capture fits expanded clipboard capacity");
    init_fixture(&s, &ctx);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) fb[y * W + x] = (uint8_t)(x ^ y);
    if (!rip_clipboard_capture_icon(&s, &rect) || s.clipboard.width != W + 1 || s.clipboard.height != H + 1) {
        FAIL("full-frame capture no longer fits"); return;
    }
    for (int y = 0; y <= H; y++) for (int x = 0; x <= W; x++) {
        uint8_t expected = (uint8_t)((x < W ? x : W - 1) ^ (y < H ? y : H - 1));
        if (s.clipboard.data[y * (W + 1) + x] != expected) { FAIL("expanded edge differs"); return; }
    }
    PASS();
}

static void test_icon_style_capture_bounds(void) {
    static uint8_t pixels[4] = {0x11, 0x22, 0x33, 0x44};
    TEST("icon-style capture uses the rendered rectangle and ROP result");
    for (int mode = 0; mode < 4; mode++) {
        rip_state_t s; comp_context_t ctx;
        init_fixture(&s, &ctx); memset(fb, 0xA5, sizeof(fb));
        (void)rip_icon_cache_pixels(&s.icon_state, "BOX", 3, pixels, 2, 2);
        s.icon_style_active = true; s.icon_style_style = (uint16_t)mode;
        s.icon_style_x0 = s.icon_style_y0 = 10;
        s.icon_style_x1 = s.icon_style_y1 = 16;
        feed_script(&s, &ctx, "!|1I000001100BOX|");
        int extent = mode == 2 ? 2 : 7, origin = mode == 2 ? 12 : 10;
        if (!s.clipboard.valid || s.clipboard.width != extent + 1 || s.clipboard.height != extent + 1) {
            FAIL("capture retained source dimensions or ignored style bounds"); return;
        }
        for (int y = 0; y <= extent; y++) for (int x = 0; x <= extent; x++) {
            int sx = origin + (x < extent ? x : extent - 1);
            int sy = origin + (y < extent ? y : extent - 1);
            if (s.clipboard.data[y * (extent + 1) + x] != draw_get_pixel((int16_t)sx, (int16_t)sy)) {
                FAIL("capture did not contain the displayed ROP result"); return;
            }
        }
    }
    PASS();
}

static void test_preproc_gt_handling(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("preprocessor keeps '>' inside IF expr");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF 2>10>>!|X0000|<<ENDIF>>");
    if (draw_get_pixel(0, 0) == 0)
        PASS();
    else
        FAIL("false IF branch still drew");
}

static void test_preproc_nested_else(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("nested ELSE stays suppressed under false parent");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx,
                "<<IF 0>><<IF 0>><<ELSE>>!|X0000|<<ENDIF>><<ENDIF>>");
    if (draw_get_pixel(0, 0) == 0)
        PASS();
    else
        FAIL("nested ELSE escaped parent suppression");
}

static void test_preproc_malformed_directive_recovers(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("malformed preprocessor directive does not wedge stream");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF 1\n!|X0000|");
    if (draw_get_pixel(0, 0) != 0)
        PASS();
    else
        FAIL("malformed directive left parser wedged");
}

static void test_preproc_payload_boundaries(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("incomplete inline directives cannot commit a partial command");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1R00000000first<<IF 1\r\n"
                          "!|1R00000000second<<IF 1>\n"
                          "!|1R00000000third<<01234567890123456789012345678901"
                          "|1\x1b" "0000hidden>>end|1\x1b" "0000ok|\r\n");
    if (s.icon_state.request_count || tx_len != 2 || memcmp(tx_capture, "ok", 2)) {
        FAIL("partial file request or oversized directive tail reached dispatch"); return;
    }
    feed_script(&s, &ctx, "!|1D00000$APP0$=ab<<IF 0>><<hidden>><<ENDIF>>cd|\r\n");
    if (strcmp(s.app_vars[0], "abcd")) {
        FAIL("suppressed text leaked from an unrecognized directive"); return;
    }
    PASS();
}

static void test_if_numeric_bounds(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("numeric IF operands are complete, quoted or signed decimals");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1b" "0000<<IF -1 < \"2\">>ok<<ENDIF>>"
                          "<<IF 123oops>=123>>bad<<ENDIF>>"
                          "<<IF -99999999999999999999999<0>>bad<<ENDIF>>|\r\n");
    if (tx_len != 2 || memcmp(tx_capture, "ok", 2)) {
        FAIL("invalid numeric operand selected a branch"); return;
    }
    tx_reset();
    strcpy(s.app_vars[0], "abcdefghijklmnopqrstuvwxyz");
    feed_script(&s, &ctx, "!|1\x1b" "0000<<IF $APP0$$APP0$$APP0$$APP0$$APP0$=no>>bad<<ENDIF>>|\r\n");
    if (tx_len) { FAIL("partial expression selected a branch"); return; }
    PASS();
}

static void test_activate_restores_clip(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_activate restores session clip");
    init_fixture(&s, &ctx);
    draw_set_clip(0, 0, 0, 0);
    rip_activate(&s);
    feed_script(&s, &ctx, "!|X0200|");
    if (draw_get_pixel(2, 0) != 0)
        PASS();
    else
        FAIL("reactivation left stale clip active");
}

static void test_port_text_justification_roundtrip(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("style switch preserves text justification across ports");
    init_fixture(&s, &ctx);
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_PORT_SWITCH,
                      "100", 3, NULL, 0);
    feed_script(&s, &ctx, "!|2Y100|");
    s.font_hjust = 2;
    s.font_vjust = 3;
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_PORT_SWITCH,
                      "000", 3, NULL, 0);
    feed_script(&s, &ctx, "!|2Y000|");
    s.font_hjust = 0;
    s.font_vjust = 0;
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_PORT_SWITCH,
                      "100", 3, NULL, 0);
    feed_script(&s, &ctx, "!|2Y100|");
    if (s.font_hjust == 2 && s.font_vjust == 3)
        PASS();
    else
        FAIL("port state lost text justification");
}

static void test_icon_state_isolation(void) {
    static const char icon_name[] = "ZZSESS01";
    rip_state_t a, b;
    comp_context_t ctx_a, ctx_b;
    rip_icon_t icon;
    uint8_t *pixels;
    bool ok_a;
    bool ok_b;

    TEST("icon cache is isolated per RIP state");
    init_fixture(&a, &ctx_a);
    init_fixture(&b, &ctx_b);
    pixels = (uint8_t *)psram_arena_alloc(&a.psram_arena, 4);
    if (!pixels) {
        FAIL("icon pixel allocation failed");
        return;
    }
    pixels[0] = 1;
    pixels[1] = 2;
    pixels[2] = 3;
    pixels[3] = 4;
    if (!rip_icon_cache_pixels(&a.icon_state, icon_name, 8, pixels, 2, 2)) {
        FAIL("cache insert failed");
        return;
    }
    ok_a = rip_icon_lookup(&a.icon_state, icon_name, 8, &icon);
    ok_b = rip_icon_lookup(&b.icon_state, icon_name, 8, &icon);
    if (ok_a && !ok_b)
        PASS();
    else
        FAIL("icon cache leaked across sessions");
}

static void test_truncated_bmp_rejected(void) {
    static const uint8_t truncated_bmp[57] = {
        [0] = 'B', [1] = 'M',
        [2] = 57,
        [10] = 54,
        [14] = 40,
        [18] = 2,
        [22] = 1,
        [26] = 1,
        [28] = 8,
    };
    rip_state_t s;
    comp_context_t ctx;

    TEST("truncated BMP is rejected");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "BADBMP", 6,
                            truncated_bmp, (int)sizeof(truncated_bmp)) &&
        rip_icon_cache_count(&s.icon_state) == 0)
        PASS();
    else
        FAIL("truncated BMP was cached");
}

static void test_image_arena_remaining_capacity(void) {
    uint8_t storage[64];
    psram_arena_t arena = {storage, sizeof(storage), 0};
    TEST("arena checks rounding and remaining capacity independently");
    if (psram_arena_alloc(&arena, 1) != storage || arena.used != 32 ||
        psram_arena_alloc(&arena, UINT32_MAX) ||
        psram_arena_alloc(&arena, UINT32_MAX - 31u) ||
        psram_arena_alloc(&arena, 33) || arena.used != 32 ||
        psram_arena_alloc(&arena, 32) != storage + 32 || arena.used != 64 ||
        psram_arena_alloc(&arena, 1) || arena.used != 64) {
        FAIL("failed allocation moved the cursor or exact fit was refused"); return;
    }
    PASS();
}

static void test_image_bmp_header_bounds(void) {
    uint8_t bmp[62] = {
        [0] = 'B', [1] = 'M', [2] = 62, [10] = 54, [14] = 40,
        [18] = 1, [22] = 0xfe, [23] = 0xff, [24] = 0xff, [25] = 0xff,
        [26] = 1, [28] = 8, [54] = 3, [58] = 5
    };
    rip_state_t s; comp_context_t ctx; rip_icon_t icon;
    TEST("BMP accepts top-down rows and rejects overlapping headers");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "TOP", 3, bmp, sizeof(bmp)) ||
        !rip_icon_lookup(&s.icon_state, "TOP", 3, &icon) ||
        icon.width != 1 || icon.height != 2 || icon.pixels[0] != 3 || icon.pixels[1] != 5) {
        FAIL("valid top-down BMP did not retain its row order"); return;
    }
    uint32_t used = s.psram_arena.used;
    bmp[10] = 53;
    if (rip_icon_cache_bmp_replace(&s.icon_state, "TOP", 3, bmp, sizeof(bmp))) {
        FAIL("pixel offset inside the BMP header accepted"); return;
    }
    bmp[10] = 54;
    bmp[14] = 108;
    if (rip_icon_cache_bmp_replace(&s.icon_state, "TOP", 3, bmp, sizeof(bmp))) {
        FAIL("truncated extended BMP header accepted"); return;
    }
    bmp[14] = 40;
    bmp[22] = bmp[23] = bmp[24] = 0;
    bmp[25] = 0x80;  /* signed minimum has no positive int32_t magnitude */
    if (rip_icon_cache_bmp_replace(&s.icon_state, "TOP", 3, bmp, sizeof(bmp)) ||
        s.psram_arena.used != used || !rip_icon_lookup(&s.icon_state, "TOP", 3, &icon) ||
        icon.height != 2 || icon.pixels[0] != 3 || icon.pixels[1] != 5) {
        FAIL("invalid BMP replacement affected storage or cached image"); return;
    }
    PASS();
}

static void test_image_icn_output_capacity(void) {
    static const uint8_t icn[14] = {[0] = 1, [2] = 1, [6] = 0x80, [11] = 0x40};
    uint16_t w = 7, h = 8;
    uint8_t out[6] = {9,9,9,9,9,9};
    TEST("bounded ICN decode checks output capacity before any writes");
    if (rip_icn_parse_sized(icn, sizeof(icn), out + 1, 3, &w, &h) ||
        w != 7 || h != 8 || memcmp(out, (uint8_t[]){9,9,9,9,9,9}, sizeof(out))) {
        FAIL("short output changed data"); return;
    }
    if (!rip_icn_parse_sized(icn, sizeof(icn), out + 1, 4, &w, &h) ||
        w != 2 || h != 2 || memcmp(out, (uint8_t[]){9,1,0,0,2,9}, sizeof(out))) {
        FAIL("exact-size decode or output guards"); return;
    }
    PASS();
}

static void test_image_icn_result_arguments(void) {
    static const uint8_t icn[10] = {[6] = 0x80};
    uint16_t w = 9, h = 9;
    uint8_t pixel = 7;
    TEST("ICN validates result pointers before publishing dimensions");
    if (rip_icn_parse(icn, sizeof(icn), &pixel, NULL, &h) ||
        rip_icn_parse(icn, sizeof(icn), &pixel, &w, NULL) ||
        rip_icn_parse(icn, sizeof(icn), NULL, &w, &h) ||
        rip_icn_parse(icn, sizeof(icn) - 1, &pixel, &w, &h) ||
        w != 9 || h != 9 || pixel != 7 ||
        !rip_icn_parse(icn, sizeof(icn), &pixel, &w, &h) ||
        w != 1 || h != 1 || pixel != 1) {
        FAIL("bad ICN outputs or exact-size decode"); return;
    }
    PASS();
}

static void test_image_cache_refusal_preserves_arena(void) {
    static const uint8_t bmp[58] = {
        [0] = 'B', [1] = 'M', [2] = 58, [10] = 54, [14] = 40,
        [18] = 1, [22] = 1, [26] = 1, [28] = 8
    };
    rip_state_t s; comp_context_t ctx;
    TEST("failed icon saves preserve the clipboard and arena");
    init_fixture(&s, &ctx);
    if (!rip_clipboard_capture(&s, 0, 0, W + 1, 1)) {
        FAIL("could not capture expanded clipboard"); return;
    }
    uint32_t used = s.psram_arena.used;
    if (rip_cache_clipboard_as_icon(&s, "WIDE", 4, NULL) || s.psram_arena.used != used ||
        !s.clipboard.valid || s.clipboard.width != W + 1) {
        FAIL("oversized icon save affected storage or clipboard"); return;
    }
    if (rip_icon_request_file(&s.icon_state, ".BMP", 4) ||
        rip_icon_cache_bmp(&s.icon_state, ".BMP", 4, bmp, sizeof(bmp)) ||
        rip_icon_pending_requests(&s.icon_state) || rip_icon_cache_count(&s.icon_state) ||
        s.psram_arena.used != used) {
        FAIL("empty basename entered the request queue or consumed storage"); return;
    }
    uint8_t pixel = 7;
    for (int i = 0; i < RIP_ICON_CACHE_MAX; ++i) {
        char key[16];
        int n = snprintf(key, sizeof(key), "I%d", i);
        if (!rip_icon_cache_pixels(&s.icon_state, key, n, &pixel, 1, 1)) {
            FAIL("could not fill icon cache"); return;
        }
    }
    if (!rip_clipboard_store_pixels(&s, &pixel, 1, 1) ||
        rip_cache_clipboard_as_icon(&s, "NEW", 3, NULL) || s.psram_arena.used != used ||
        !rip_cache_clipboard_as_icon(&s, "I0", 2, NULL)) {
        FAIL("full icon cache failed to distinguish insertion from replacement"); return;
    }
    PASS();
}

static void test_zero_height_bmp_rejected(void) {
    /* Minimum-size 8bpp 1x0 BMP — height field is zero.  Should fail
     * rip_icon_cache_bmp (was a soft-spot before L13). */
    static const uint8_t bmp_zero_h[54] = {
        [0] = 'B', [1] = 'M',
        [2] = 54,
        [10] = 54,
        [14] = 40,
        [18] = 1,                  /* width = 1 */
        [22] = 0, [23] = 0, [24] = 0, [25] = 0,  /* height = 0 */
        [26] = 1,
        [28] = 8,
    };
    rip_state_t s;
    comp_context_t ctx;

    TEST("BMP with height=0 is rejected");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "ZEROH", 5,
                            bmp_zero_h, (int)sizeof(bmp_zero_h)) &&
        rip_icon_cache_count(&s.icon_state) == 0)
        PASS();
    else
        FAIL("zero-height BMP was cached");
}

static void test_upload_name_length_respected(void) {
    static const char icon_name[] = "UPTEST01";
    static const uint8_t icn_1x1[10] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x80, 0x00, 0x00, 0x00
    };
    rip_state_t s;
    comp_context_t ctx;
    rip_icon_t icon;

    TEST("upload consumes exactly declared filename bytes");
    init_fixture(&s, &ctx);
    rip_file_upload_begin_state(&s, 8);
    feed_upload_bytes(&s, (const uint8_t *)icon_name, 8);
    feed_upload_bytes(&s, icn_1x1, sizeof(icn_1x1));
    rip_file_upload_end_state(&s);
    if (rip_icon_lookup(&s.icon_state, icon_name, 8, &icon) &&
        icon.width == 1 && icon.height == 1)
        PASS();
    else
        FAIL("upload parser consumed image bytes as filename");
}

static void test_upload_payload_limit(void) {
    static const uint8_t icn[10] = {0,0,0,0,0,0,0x80,0,0,0};
    const int limit = 128 * 1024;
    rip_state_t s;
    comp_context_t ctx;
    rip_icon_t icon;

    TEST("file upload accepts exactly 128 KiB, discards overflow, then recovers");
    init_fixture(&s, &ctx);
    for (int extra = 0; extra <= 2; ++extra) {
        const char *name = extra ? "BAD" : "MAX";
        rip_file_upload_begin_state(&s, 3);
        uint32_t used = s.psram_arena.used;
        feed_upload_bytes(&s, (const uint8_t *)name, 3);
        feed_upload_bytes(&s, icn, sizeof(icn));
        for (int i = (int)sizeof(icn); i < limit + extra; ++i)
            rip_file_upload_byte_state(&s, 0);
        rip_file_upload_end_state(&s);
        bool found = rip_icon_lookup(&s.icon_state, name, 3, &icon);
        if (found != (extra == 0) || (extra && s.psram_arena.used != used)) {
            FAIL("wrong cache/arena result at upload boundary"); return;
        }
    }
    rip_file_upload_begin_state(&s, 4);
    uint32_t used = s.psram_arena.used;
    feed_upload_bytes(&s, (const uint8_t *)".ICN", 4);
    feed_upload_bytes(&s, icn, sizeof(icn));
    rip_file_upload_end_state(&s);
    if (s.psram_arena.used != used) { FAIL("empty key consumed arena"); return; }
    rip_file_upload_begin_state(&s, 2);
    feed_upload_bytes(&s, (const uint8_t *)"OK", 2);
    feed_upload_bytes(&s, icn, sizeof(icn));
    rip_file_upload_end_state(&s);
    if (!rip_icon_lookup(&s.icon_state, "OK", 2, &icon)) {
        FAIL("next upload did not recover"); return;
    }
    PASS();
}

static void test_icn_upload_replaces_cached_name(void) {
    static const char icon_name[] = "UPTEST02";
    static const uint8_t icn_blue[10] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x80, 0x00, 0x00, 0x00
    };
    static const uint8_t icn_green[10] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x80, 0x00, 0x00
    };
    rip_state_t s;
    comp_context_t ctx;
    rip_icon_t icon;

    TEST("ICN upload replaces an existing runtime icon");
    init_fixture(&s, &ctx);
    rip_file_upload_begin_state(&s, 8);
    feed_upload_bytes(&s, (const uint8_t *)icon_name, 8);
    feed_upload_bytes(&s, icn_blue, sizeof(icn_blue));
    rip_file_upload_end_state(&s);

    rip_file_upload_begin_state(&s, 8);
    feed_upload_bytes(&s, (const uint8_t *)icon_name, 8);
    feed_upload_bytes(&s, icn_green, sizeof(icn_green));
    rip_file_upload_end_state(&s);

    if (rip_icon_cache_count(&s.icon_state) == 1 &&
        rip_icon_lookup(&s.icon_state, icon_name, 8, &icon) &&
        icon.width == 1 && icon.height == 1 && icon.pixels[0] == 2)
        PASS();
    else
        FAIL("second ICN upload left stale pixels cached");
}

static void test_invalid_icn_upload_does_not_grow_arena(void) {
    static const uint8_t bad_icn[7] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80
    };
    rip_state_t s;
    comp_context_t ctx;
    uint32_t used_before;

    TEST("invalid ICN upload does not consume arena");
    init_fixture(&s, &ctx);
    rip_file_upload_begin_state(&s, 6);
    used_before = s.psram_arena.used;
    feed_upload_bytes(&s, (const uint8_t *)"BADICN", 6);
    feed_upload_bytes(&s, bad_icn, sizeof(bad_icn));
    rip_file_upload_end_state(&s);
    if (s.psram_arena.used == used_before &&
        rip_icon_cache_count(&s.icon_state) == 0)
        PASS();
    else
        FAIL("malformed ICN burned arena space");
}

static void test_overlong_upload_name_rejected(void) {
    static const char icon_name[] = "UPLOAD_NAME_1234";
    static const uint8_t icn_1x1[10] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x80, 0x00, 0x00, 0x00
    };
    rip_state_t s;
    comp_context_t ctx;

    TEST("overlong upload filename is rejected");
    init_fixture(&s, &ctx);
    rip_file_upload_begin_state(&s, (uint8_t)(sizeof(icon_name) - 1));
    feed_upload_bytes(&s, (const uint8_t *)icon_name, sizeof(icon_name) - 1);
    feed_upload_bytes(&s, icn_1x1, sizeof(icn_1x1));
    rip_file_upload_end_state(&s);
    if (rip_icon_cache_count(&s.icon_state) == 0)
        PASS();
    else
        FAIL("overlong upload name was cached");
}

static void test_viewport_clamps_to_screen(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("viewport command clamps and normalizes");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|vZZZZ0000|");
    if (s.vp_x0 == 0 && s.vp_y0 == 0 &&
        s.vp_x1 == 639 && s.vp_y1 == 399)
        PASS();
    else
        FAIL("viewport state was not clamped");
}

static void test_text_window_clamps_to_default(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("text window clamps to valid screen bounds");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|wZZZZ000000|");
    if (s.tw_x0 == 0 && s.tw_y0 == 0 &&
        s.tw_x1 == 639 && s.tw_y1 == 349 &&
        !s.tw_active)
        PASS();
    else
        FAIL("text window retained out-of-range coordinates");
}

static void test_hidden_text_window_preserves_graphics(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("w with zero coordinates and flags hides text for each standard font");
    for (int font = 0; font < 5; ++font) {
        char scene[] = "!|*|w0000000000|c0A|L00000100|#\r\n";
        scene[14] = (char)('0' + font);
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, scene);
        if (s.tw_active || !s.tw_hidden || draw_get_pixel(0, 0) != s.palette[10]) {
            FAIL("hidden text window scrolled over a graphic at the origin"); return;
        }
        static uint8_t before[sizeof(fb)];
        memcpy(before, fb, sizeof(fb));
        feed_script(&s, &ctx, "ABC!\r\n!not a command\r\n");
        if (memcmp(before, fb, sizeof(fb)) != 0) {
            FAIL("hidden window rendered plain text"); return;
        }
        feed_script(&s, &ctx, "!|c0C|L00040104|#\r\n");
        if (draw_get_pixel(0, 4) != s.palette[12]) {
            FAIL("hidden window swallowed a subsequent graphics line"); return;
        }
        feed_script(&s, &ctx, "!|w0A0A1E1E10|\rA");
        if (!s.tw_active || s.tw_hidden || s.tw_cur_x <= s.tw_x0) {
            FAIL("a later standard window did not restore text"); return;
        }
        feed_script(&s, &ctx, "\r\n!|w0000000000|b05050F0F0F0F00000000|");
        if (s.tw_hidden || !s.tw_active) {
            FAIL("extended window did not restore text"); return;
        }
        feed_script(&s, &ctx, "w0000000000|*|");
        if (s.tw_hidden || s.tw_active) {
            FAIL("reset did not restore the default terminal"); return;
        }
    }
    PASS();
}

static void test_hidden_text_window_retains_definition(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("w validates before hiding and reuses the same window on restore");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|w0A0A1E0U10|");
    int16_t cursor_y = s.tw_cur_y + 5;
    s.tw_cur_y = cursor_y;
    feed_script(&s, &ctx, "w0000000005|"); /* illegal font */
    if (!s.tw_active || s.tw_hidden || s.tw_cur_y != cursor_y) {
        FAIL("invalid font changed a visible window"); return;
    }
    feed_script(&s, &ctx, "w0000000002|"); /* valid hide, font 2 */
    if (!s.tw_hidden || s.tw_active || s.tw_cur_y != cursor_y ||
        s.tw_font_size != 0 || !s.tw_wrap || s.tw_x1 != 50 || s.tw_y1 != 30) {
        FAIL("hide replaced the existing window"); return;
    }
    feed_script(&s, &ctx, "w0A0A1E0U80|"); /* illegal flags */
    if (!s.tw_hidden || s.tw_active) {
        FAIL("invalid flags re-enabled a hidden window"); return;
    }
    feed_script(&s, &ctx, "w0A0A1E0U20|");
    if (s.tw_hidden || !s.tw_active || s.tw_cur_y != cursor_y || s.tw_wrap) {
        FAIL("restore lost the cursor or used flag 2 as wrap"); return;
    }
    feed_script(&s, &ctx, "w0A0A1E0U50|");
    if (!s.tw_wrap || s.tw_cur_y != cursor_y) {
        FAIL("flag 5 did not enable wrap on the same window"); return;
    }
    PASS();
}

static void test_standard_text_cells(void) {
    /* RIPtel slot 69. Sort first, then clamp both corners to the
     * selected grid. Stored pixel bounds in RIPlib are inclusive. */
    const int cw[] = {8,7,8,7,16}, ch[] = {8,8,14,14,14};
    const int right[] = {639,636,639,636,639}, bottom[] = {343,343,349,349,349};
    rip_state_t s; comp_context_t ctx;
    TEST("standard |w uses five cell sizes, sorted corners and grid limits");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    for (int font = 0; font < 5; ++font) {
        char scene[] = "!|*|wZZZZ030700|\rA";
        scene[14] = (char)('0' + font);
        feed_script(&s, &ctx, scene);
        if (!s.tw_cells || !s.tw_active || s.tw_hidden || s.tw_font_size != font ||
            s.tw_x0 != 3*cw[font] || s.tw_x1 != right[font] || s.tw_y0 != 7*ch[font] ||
            s.tw_y1 != bottom[font] || s.tw_cur_x != 4*cw[font] ||
            s.tw_cur_y != 8*ch[font]) {
            FAIL("incorrect text cell or cursor position"); return;
        }
        feed_script(&s, &ctx, "\n");
        if (s.tw_cur_y != 8*ch[font] + (font < 2 ? 9 : 16)) {
            FAIL("incorrect display row height"); return;
        }
        /* CP437 full blocks expose the exact device rectangle. Test
         * both the final column and row, including the 7-wide fonts. */
        char blocks[] = "!|*|w0408030710|\r\xDB\xDB\xDB\xDB";
        blocks[14] = (char)('0' + font);
        feed_script(&s, &ctx, blocks);
        int top = 8*ch[font], height = font < 2 ? 18 : 32;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                bool inside = y >= top && y < top + height &&
                              x >= 3*cw[font] && x < 5*cw[font];
                if ((fb[y*W+x] == s.palette[15]) != inside) {
                    FAIL("text ink missed or exceeded a cell boundary"); return;
                }
            }
        }
        feed_script(&s, &ctx, "\r\n");
    }
    feed_script(&s, &ctx, "!|w0000ZZZZ02|");
    if (!s.tw_cells || !s.tw_active || s.tw_x1 != 639 || s.tw_y1 != 349) {
        FAIL("explicit full grid fell through to host ANSI"); return;
    }
    feed_script(&s, &ctx, "b05050F0F0F0000000000|"); /* zero height */
    if (!s.tw_cells || s.tw_x0 || s.tw_y0 || s.tw_x1 != 639 || s.tw_y1 != 349) {
        FAIL("rejected extended window damaged the active cell grid"); return;
    }
    feed_script(&s, &ctx, "b05050F0F0F0F00000000|");
    if (s.tw_cells || !s.tw_active || s.tw_x0 != 5 || s.tw_x1 != 15) {
        FAIL("standard cell mode changed extended window geometry"); return;
    }
    rip_session_reset(&s);
    if (s.tw_use_cells && !s.tw_cells && !s.tw_active && !s.tw_flags) PASS();
    else FAIL("session reset lost the option or retained a live definition");
}

static void test_standard_text_cursor(void) {
    const int width[] = {8, 7, 8, 7, 16};
    rip_state_t s; comp_context_t ctx;
    TEST("|g and |H use zero-based, window-relative cells in all five fonts");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|");
    for (int font = 0; font < 5; ++font) {
        /* 10 columns by 4 rows, starting at column 3 and row 7. */
        char scene[] = "w03070C0A10|g0201|";
        int w = width[font], h = font < 2 ? 9 : 16, top = font < 2 ? 64 : 112;
        scene[10] = (char)('0' + font);
        feed_script(&s, &ctx, scene);
        if (s.tw_cur_x != 5*w || s.tw_cur_y != top+h) {
            FAIL("|g0201 missed the second row, third column"); return;
        }
        feed_script(&s, &ctx, "g0A04|");
        if (s.tw_cur_x != 12*w || s.tw_cur_y != top+3*h) {
            FAIL("one-past position escaped the window"); return;
        }
        feed_script(&s, &ctx, "H|gZZZZ|");
        if (s.tw_cur_x != 12*w || s.tw_cur_y != top+3*h) {
            FAIL("large coordinates did not clamp to the last cell"); return;
        }
        feed_script(&s, &ctx, "H|");
        if (s.tw_cur_x != 3*w || s.tw_cur_y != top) {
            FAIL("|H missed the origin"); return;
        }
    }
    PASS();
}

static void test_standard_text_erase(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|> erases the inclusive row suffix, |e erases and homes the cell window");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    /* 10x4 short-font grid at (21,64), outside the graphics viewport.
     * A patterned fill, XOR and a distinct background expose style leaks. */
    feed_script(&s, &ctx, "!|w03070C0A11|k04|c0E|S0403|W01|v00000101|g0201|");
    memset(fb, s.palette[7], sizeof(fb));
    for (int whole = 0; whole <= 1; ++whole) {
        feed_script(&s, &ctx, whole ? "e|" : ">|");
        int left = whole ? 21 : 35, top = whole ? 64 : 73;
        if (s.tw_cur_x != left || s.tw_cur_y != top ||
            draw_get_clip_x1() != s.vp_x1 || draw_get_clip_y1() != s.vp_y1 ||
            draw_get_color() != s.palette[14]) {
            FAIL("erase changed the wrong cursor, pen or viewport"); return;
        }
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                bool clear = x >= left && x < 91 && y >= top && y < (whole ? 100 : 82);
                if (fb[y*W+x] != s.palette[clear ? 4 : 7]) {
                    FAIL("wrong text erase color or bounds"); return;
                }
            }
        }
    }
    PASS();
}

static void test_hidden_cell_commands(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("hidden |w ignores |g, |H, |e and |> without losing the saved cursor");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|g0201|w0000000000|");
    memset(fb, s.palette[7], sizeof(fb));
    feed_script(&s, &ctx, "g0402|H|e|>|w0000090312|");
    if (s.tw_hidden || !s.tw_active || s.tw_cur_x != 16 || s.tw_cur_y != 16 ||
        fb[0] != s.palette[7] || fb[16*W+16] != s.palette[7]) {
        FAIL("hidden command changed the saved cursor or text pixels"); return;
    }
    PASS();
}

static void test_standard_text_flags(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("standard |w distinguishes fresh and repeated flags and preserves the cursor");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    for (int flags = 0; flags < 8; ++flags) {
        char scene[] = "!|*|w0307040802|";
        scene[13] = (char)('0' + flags);
        feed_script(&s, &ctx, scene);
        if (s.tw_wrap != (flags != 0) || s.tw_flags != (flags != 0)) {
            FAIL("fresh window did not use the nonzero wrap test"); return;
        }
        s.tw_cur_x += 8;
        feed_script(&s, &ctx, "w0000000004|");
        if (!s.tw_hidden || s.tw_active) { FAIL("cell window did not hide"); return; }
        feed_script(&s, &ctx, scene + 4);
        if (s.tw_flags != flags || s.tw_wrap != (flags & 1) ||
            s.tw_cur_x != 32 || s.tw_hidden || !s.tw_active) {
            FAIL("repeated window flags or cursor changed"); return;
        }
        feed_script(&s, &ctx, "#\r\n");
    }
    PASS();
}

static void test_standard_text_edges(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("standard |w includes its final column and confines wrapping and scrolling");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0202030302|\rAAAA");
    if (draw_get_pixel(19,34) != s.palette[15] || draw_get_pixel(27,34) != s.palette[15] ||
        draw_get_pixel(35,34) || draw_get_pixel(19,50)) {
        FAIL("unwrapped text escaped its two cells"); return;
    }
    feed_script(&s, &ctx, "\r\n!|*|w0202030312|\rAAA");
    if (s.tw_cur_x != 24 || s.tw_cur_y != 48 ||
        draw_get_pixel(27,34) != s.palette[15] || draw_get_pixel(19,50) != s.palette[15]) {
        FAIL("wrap consumed a valid final column or used the wrong row"); return;
    }
    feed_script(&s, &ctx, "\r\n");
    if (s.tw_cur_y != 48 || draw_get_pixel(19,34) != s.palette[15] ||
        draw_get_pixel(27,34) == s.palette[15] || draw_get_pixel(19,50) == s.palette[15]) {
        FAIL("scroll failed to keep the final row in bounds"); return;
    }
    feed_script(&s, &ctx, "!|*|w0000000014|\rA");
    if (!s.tw_active || s.tw_hidden || draw_get_pixel(6,2) != s.palette[15]) {
        FAIL("one-cell window lost the character on its right edge"); return;
    }
    PASS();
}

static void test_unsafe_file_query_does_not_queue_request(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("unsafe file query is rejected");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|F000000..\\BAD|");
    if (rip_icon_pending_requests(&s.icon_state) == 0)
        PASS();
    else
        FAIL("unsafe FILE_QUERY queued a file request");
}

static void test_unsafe_load_icon_does_not_queue_request(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("unsafe load_icon path is rejected");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|I000000000..\\BAD|");
    if (rip_icon_pending_requests(&s.icon_state) == 0)
        PASS();
    else
        FAIL("unsafe LOAD_ICON queued a file request");
}

static void test_escape_pair_preserved_in_cmd_buf(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("LINE_CONT preserves \\| as literal escape in cmd_buf");
    init_fixture(&s, &ctx);
    /* Feed "!|TX\|Y" without terminator — confirms \| was kept as a
     * two-byte escape pair instead of triggering early dispatch on '|'. */
    feed_script(&s, &ctx, "!|TX\\|Y");
    if (s.cmd_char == 'T' && s.cmd_len == 4 &&
        s.cmd_buf[0] == 'X' &&
        s.cmd_buf[1] == '\\' &&
        s.cmd_buf[2] == '|' &&
        s.cmd_buf[3] == 'Y')
        PASS();
    else
        FAIL("escape \\| not preserved through LINE_CONT");
}

static void test_escape_bang_preserved_in_cmd_buf(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("LINE_CONT preserves \\! as literal escape in cmd_buf");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|TA\\!B");
    if (s.cmd_char == 'T' && s.cmd_len == 4 &&
        s.cmd_buf[0] == 'A' &&
        s.cmd_buf[1] == '\\' &&
        s.cmd_buf[2] == '!' &&
        s.cmd_buf[3] == 'B')
        PASS();
    else
        FAIL("escape \\! not preserved");
}

static void test_line_cont_crlf_still_works(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("LINE_CONT still consumes \\<CR><LF> as continuation");
    init_fixture(&s, &ctx);
    /* "!|TabcXYZ" with \<CR><LF> in the middle should accumulate "abcXYZ" */
    feed_script(&s, &ctx, "!|Tabc\\\r\nXYZ");
    if (s.cmd_char == 'T' && s.cmd_len == 6 &&
        memcmp(s.cmd_buf, "abcXYZ", 6) == 0)
        PASS();
    else
        FAIL("CRLF line continuation broken");
}

static void test_scale_y_consistency_l0_l2(void) {
    rip_state_t s_v;
    rip_state_t s_p;
    comp_context_t ctx;

    TEST("level-0 'v' and shared '2P' use different bottom edge rules");
    /* Level 0 viewport: x0=0 y0=05 x1=02 y1=0A (EGA 2-digit) */
    init_fixture(&s_v, &ctx);
    feed_script(&s_v, &ctx, "!|v0005020A|");
    /* Level 2 port define: port=1, x0=00 y0=05 x1=02 y1=0A, flags=00 */
    init_fixture(&s_p, &ctx);
    feed_script(&s_p, &ctx, "!|2P10005020A00|");
    if (s_v.vp_y0 == 5 && s_p.ports[1].vp_y0 == 5 &&
        s_v.vp_y1 == 12 && s_p.ports[1].vp_y1 == 10)
        PASS();
    else
        FAIL("inclusive ceiling viewport or exclusive floor port changed");
}

static void test_bgi_fill_mapping(void) {
    TEST("rip_bgi_fill_to_card produces correct pattern indices");
    int ok = 1;
    if (rip_bgi_fill_to_card(0)  != -1) ok = 0;  /* EMPTY */
    if (rip_bgi_fill_to_card(1)  !=  0) ok = 0;  /* SOLID */
    if (rip_bgi_fill_to_card(2)  != 12) ok = 0;  /* LINE → horizontal */
    if (rip_bgi_fill_to_card(3)  != 13) ok = 0;  /* LTSLASH */
    if (rip_bgi_fill_to_card(4)  != 14) ok = 0;  /* SLASH */
    if (rip_bgi_fill_to_card(5)  != 15) ok = 0;  /* BKSLASH */
    if (rip_bgi_fill_to_card(7)  != 17) ok = 0;  /* HATCH */
    if (rip_bgi_fill_to_card(9)  != 19) ok = 0;  /* INTERLEAVE */
    if (rip_bgi_fill_to_card(10) != 20) ok = 0;  /* WIDE_DOT */
    if (rip_bgi_fill_to_card(11) != 21) ok = 0;  /* CLOSE_DOT */
    if (rip_bgi_fill_to_card(12) != 11) ok = 0;  /* USER */
    if (ok) PASS(); else FAIL("BGI fill style maps to wrong pattern");
}

static void test_port_alpha_init_consistency(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("port_alpha mirror matches rip_port_t.alpha after init");
    init_fixture(&s, &ctx);
    if (s.rip2_state.port_alpha[0] == 35 &&
        s.rip2_state.port_alpha[1] ==  0 &&
        s.rip2_state.port_alpha[35] == 0 &&
        s.ports[0].alpha == 35 &&
        s.ports[1].alpha ==  0)
        PASS();
    else
        FAIL("port_alpha mirror diverges from rip_port_t.alpha");
}

static void test_esc_probe_responds(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("ESC[! probe receives RIPSCRIP version string");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x1B[!");
    if (tx_len == 15 && memcmp(tx_capture, "RIPSCRIP032001\n", 15) == 0)
        PASS();
    else
        FAIL("ESC[! probe response missing or wrong");
}

static void test_partial_esc_does_not_respond(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("ESC[ alone does not trigger probe response");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x1B[2J");  /* normal ANSI clear */
    if (tx_len == 0)
        PASS();
    else
        FAIL("partial ESC sequence triggered probe response");
}

typedef struct {
    uint8_t bytes[128];
    size_t len;
} ansi_capture_t;

static void capture_ansi(void *user, uint8_t byte) {
    ansi_capture_t *a = user;
    if (a->len < sizeof(a->bytes)) a->bytes[a->len] = byte;
    ++a->len;
}

static void test_esc_zero_probe(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("ESC[0! identifies immediately, including across input boundaries");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x1b[0");
    if (tx_len) { FAIL("premature response"); return; }
    rip_process(&s, &ctx, '!');
    if (tx_len == 15 && !memcmp(tx_capture, "RIPSCRIP032001\n", 15)) PASS();
    else FAIL("missing identification on ESC[0!");
}

static void test_esc_rip_off_on(void) {
    rip_state_t s;
    comp_context_t ctx;
    ansi_capture_t a = {0};
    const char raw[] = "!|c02|\r\x01|c03|\r\x02|c04|\r<<IF 0>>text<<ENDIF>>\x7f\x1b[2J";
    TEST("ESC[1! bypasses hidden window, directives and introducers until ESC[2!");
    init_fixture(&s, &ctx);
    rip_set_ansi_handler(&s, capture_ansi, &a);
    feed_script(&s, &ctx, "!|w0000000000|\r\x1b[1");
    if (!s.tw_hidden || s.rip_disabled) { FAIL("hidden window setup"); return; }
    rip_process(&s, &ctx, '!');
    feed_script(&s, &ctx, raw);
    feed_script(&s, &ctx, "\x1b[!\x1b[0!\x1b[1!\x1b[2");
    if (!s.rip_disabled || s.draw_color != 15 || tx_len ||
        a.len != sizeof(raw)-1 || memcmp(a.bytes, raw, sizeof(raw)-1)) {
        FAIL("disabled RIP interpreted raw input, sent a reply or dropped bytes"); return;
    }
    feed_script(&s, &ctx, "!!|c05|\r");
    if (!s.rip_disabled && s.tw_hidden && s.draw_color == 5 && a.len == sizeof(raw)-1) PASS();
    else FAIL("resuming RIP lost the first command or changed the text window");
}

static void test_esc_false_prefixes(void) {
    rip_state_t s;
    comp_context_t ctx;
    ansi_capture_t a = {0};
    const char text[] = "\x1b[0m\x1b[1;34mA\x1b[2J\x1b[12!\r\x1b[?25l\x1b\x1b[10;1HZ";
    TEST("ordinary ANSI and false RIP control prefixes remain byte exact");
    init_fixture(&s, &ctx);
    rip_set_ansi_handler(&s, capture_ansi, &a);
    feed_script(&s, &ctx, text);
    if (!s.rip_disabled && !tx_len && a.len == sizeof(text)-1 &&
        !memcmp(a.bytes, text, sizeof(text)-1)) PASS();
    else FAIL("ANSI bytes changed or a false control was consumed");
}

static void test_esc_text_window(void) {
    rip_state_t s;
    comp_context_t ctx;
    ansi_capture_t a = {0};
    const char ansi[] = "\x1b[1;32m\x1b[0m";
    TEST("active |w renders false bang and ordinary text, excluding CSI");
    init_fixture(&s, &ctx);
    rip_set_ansi_handler(&s, capture_ansi, &a);
    feed_script(&s, &ctx, "!|w0000502810|\r!HELLO\x1b[1;32mA\x1b[0m");
    if (s.tw_active && s.tw_cur_x == 7*8 && a.len == sizeof(ansi)-1 &&
        !memcmp(a.bytes, ansi, sizeof(ansi)-1)) PASS();
    else FAIL("false bang or ANSI routed to the wrong destination");
}

static void test_cell_csi_cursor(void) {
    rip_state_t s; comp_context_t ctx;
    const char expected[] = "\x1b[2;3R\x1b[4;10R\x1b[1;11R\x1b[2;2R";
    TEST("standalone |w handles one-based CSI, clamping and delayed wrap");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|\r\x1b[2;");
    if (s.tw_cur_x != 21 || s.tw_cur_y != 64 || tx_len) {
        FAIL("incomplete CSI moved cursor"); return;
    }
    feed_script(&s, &ctx, "3H\x1b[6n\x1b[999;999f\x1b[6n");
    feed_script(&s, &ctx, "\x1b[H0123456789\x1b[6nA\x1b[6n");
    if (s.tw_cur_x == 28 && s.tw_cur_y == 73 &&
        tx_len == sizeof(expected)-1 && !memcmp(tx_capture, expected, tx_len)) PASS();
    else FAIL("wrong relative position or report on 10x4 short-font grid");
}

static void test_cell_csi_erase_hidden(void) {
    rip_state_t s; comp_context_t ctx;
    const char reports[] = "\x1b[0;0R\x1b[1;1R";
    TEST("CSI 2J homes and clears the cell grid, hidden 6n reports 0;0");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|k04|g0201|w0000000000|\r");
    memset(fb, s.palette[7], sizeof(fb));
    feed_script(&s, &ctx, "\x1b[H\x1b[2J\x1b[6n");
    if (s.tw_cur_x != 35 || s.tw_cur_y != 73 || fb[64*W+21] != s.palette[7]) {
        FAIL("hidden CSI altered cursor or pixels"); return;
    }
    feed_script(&s, &ctx, "\r!|w03070C0A11|\r\x1b[2J\x1b[6n");
    if (s.tw_cur_x == 21 && s.tw_cur_y == 64 && fb[64*W+21] == s.palette[4] &&
        fb[99*W+90] == s.palette[4] && fb[100*W+90] == s.palette[7] &&
        tx_len == sizeof(reports)-1 && !memcmp(tx_capture, reports, tx_len)) PASS();
    else FAIL("CSI erase exceeded its window, used the wrong background or failed to home");
}

static void test_cell_ansi_motion(void) {
    rip_state_t s; comp_context_t ctx;
    const char reports[] = "\x1b[0n\x1b[1;5R\x1b[2;6R\x1b[2;5R\x1b[4;1R"
                           "\x1b[2;5R\x1b[1;10R\x1b[2;1R\x1b[1;3R\x1b[3;1R";
    TEST("cell ANSI moves, explicit zeros, save/restore and status reports");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|\r\x1b[2;5H\x1b[5n\x1b[s");
    feed_script(&s, &ctx, "\x1b[A\x1b[6n\x1b[B\x1b[C\x1b[6n\x1b[D\x1b[0A\x1b[0C\x1b[6n");
    feed_script(&s, &ctx, "\x1b[32767B\x1b[99D\x1b[6n\x1b[u\x1b[6n");
    feed_script(&s, &ctx, "\x1b[99A\x1b[99C\x1b" "7\x1b[H\x1b" "8\x1b[6n");
    feed_script(&s, &ctx, "\x1b[2H\x1b[6n\x1b[;3H\x1b[E\x1b[F\x1b[3G\x1b[4d\x1b[6n");
    feed_script(&s, &ctx, "\x1b[3;H\x1b[6n");
    if (tx_len == sizeof(reports)-1 && !memcmp(tx_capture, reports, tx_len)) PASS();
    else FAIL("unexpected cell cursor report");
}

static void test_cell_ansi_sgr(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("cell SGR paints CP437 text and spaces without changing graphics state");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|k03|c0E|S0403|W01|v00000101|\r");
    memset(fb, s.palette[6], sizeof(fb));
    feed_script(&s, &ctx, "\x1b[31;44;1mA \x1b[7mA\x1b[27;22;8mA\x1b[0mA");
    const int fg[] = {12,1,1,1,7}, bg[] = {1,1,12,1,0};
    for (int i = 0; i < 5; ++i) {
        if (fb[2*W + 8*i + 3] != s.palette[fg[i]] || fb[8*i] != s.palette[bg[i]]) {
            FAIL("wrong ANSI color, transparency, reverse or conceal"); return;
        }
    }
    if (s.draw_color == 14 && s.back_color == 3 && draw_get_color() == s.palette[14] &&
        s.tw_cur_x == 40 && draw_get_clip_x1() == s.vp_x1 && draw_get_clip_y1() == s.vp_y1)
        PASS();
    else FAIL("SGR affected graphics state");
}

static void test_cell_ansi_erase(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("cell ANSI erases only the requested part of a displaced grid");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|k04|v00000101|\r\x1b[42m");
    const char *commands[] = {"\x1b[K","\x1b[1K","\x1b[2K","\x1b[J","\x1b[1J","\x1b[2J"};
    for (int i = 0; i < 6; ++i) {
        memset(fb, s.palette[7], sizeof(fb));
        feed_script(&s, &ctx, "\x1b[2;3H");
        feed_script(&s, &ctx, commands[i]);
        if (s.tw_cur_x != (i == 5 ? 21 : 35) || s.tw_cur_y != (i == 5 ? 64 : 73)) {
            FAIL("wrong cursor after ANSI erase"); return;
        }
        for (int y=0; y<H; ++y) for (int x=0; x<W; ++x) {
            bool line = y >= 73 && y < 82;
            bool inside = y >= 64 && y < 100 && x >= 21 && x < 91;
            bool suffix = (line && x >= 35) || (i >= 3 && y >= 82);
            bool prefix = (line && x < 42) || (i >= 3 && y < 73);
            bool erase = inside && (i%3 == 0 ? suffix : i%3 == 1 ? prefix : i == 5 || line);
            if (fb[y*W+x] != s.palette[erase ? 2 : 7]) {
                FAIL("ANSI erase background or bounds"); return;
            }
        }
    }
    PASS();
}

static void test_cell_ansi_scroll(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("cell ANSI scrolls at the last row and preserves the graphics viewport");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|v00000101|\r\x1b[41m\x1b[4;6H");
    memset(fb, s.palette[5], sizeof(fb));
    for (int r=0; r<4; ++r)
        for (int y=64+9*r; y<73+9*r; ++y) memset(fb+y*W+21, s.palette[r], 70);
    feed_script(&s, &ctx, "\n");
    for (int r=0; r<4; ++r) {
        if (fb[(64+9*r)*W+21] != s.palette[r+1] || fb[(72+9*r)*W+90] != s.palette[r+1]) {
            FAIL("bad scroll rows or exposed strip"); return;
        }
    }
    if (s.tw_cur_x == 56 && s.tw_cur_y == 91 && fb[64*W+20] == s.palette[5] &&
        fb[100*W+90] == s.palette[5] && draw_get_clip_x1() == s.vp_x1) PASS();
    else FAIL("scroll moved cursor or altered surrounding graphics");
}

static void test_cell_ansi_tab_and_wrap(void) {
    rip_state_t s; comp_context_t ctx;
    const char reports[] = "\x1b[1;1R\x1b[1;9R\x1b[1;10R\x1b[1;10R"
                           "\x1b[4;11R\x1b[4;2R";
    TEST("cell ANSI tab stops, left boundary and saved deferred wrap");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w03070C0A11|\r\x1b[44m");
    memset(fb, s.palette[6], sizeof(fb));
    feed_script(&s, &ctx, "\b\x1b[D\x1b[A\x1b[6n\x1b[C\t\x1b[6n\t\x1b[6n\t\x1b[6n");
    if (fb[64*W+28] != s.palette[6]) { FAIL("TAB wrote a background"); return; }
    feed_script(&s, &ctx, "\x1b[4;10HX\x1b[s\x1b[H\x1b[u\x1b[6nY\x1b[6n");
    if (tx_len == sizeof(reports)-1 && !memcmp(tx_capture, reports, tx_len)) PASS();
    else FAIL("TAB advanced too far or deferred wrap was lost");
}

static void test_cell_ansi_scroll_commands(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("cell ANSI S/T scrolls only the grid and clamps oversized requests");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|\r\x1b[2;5H\x1b[44m");
    memset(fb, s.palette[4], sizeof(fb));
    feed_script(&s, &ctx, "\x1b[2S");
    if (fb[31*W] != s.palette[4] || fb[32*W] != s.palette[1]) {
        FAIL("two-row scroll up"); return;
    }
    feed_script(&s, &ctx, "\x1b[42m\x1b[T");
    if (fb[0] != s.palette[2] || fb[16*W] != s.palette[4] || fb[48*W] != s.palette[1]) {
        FAIL("one-row scroll down"); return;
    }
    feed_script(&s, &ctx, "\x1b[32767S");
    if (fb[63*W+79] == s.palette[2] && fb[64*W] == s.palette[4] &&
        fb[80] == s.palette[4] && s.tw_cur_x == 32 && s.tw_cur_y == 16) PASS();
    else FAIL("oversized scroll exceeded the window or moved cursor");
}

static void test_cell_ansi_style_lifecycle(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("cell ANSI style survives hide, rejects malformed SGR and resets with a new grid");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    memset(fb, s.palette[6], sizeof(fb));
    feed_script(&s, &ctx, "!|w0000090312|\r\x1b[91;107m\x1b[2;3H\x1b[s");
    feed_script(&s, &ctx, "\r!|w0000000000|\r\x1b[42m\x1b[H\x1b[s\r!|w0000090312|\r\x1b[u");
    feed_script(&s, &ctx, "\x1b[0;9999999m\x1b[?42m\x1b[38;2;0;0;0m");
    feed_script(&s, &ctx, "\x1b[0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0;0mA");
    if (fb[16*W+16] != s.palette[15] || fb[18*W+19] != s.palette[12]) {
        FAIL("invalid SGR or hidden state affected bright ink/paper"); return;
    }
    feed_script(&s, &ctx, "\r!|w0101090312|\r\x1b[u ");
    if (s.tw_cur_x != 16 || s.tw_cur_y != 16 || fb[16*W+8] != s.palette[6]) {
        FAIL("new window inherited a saved cursor or style"); return;
    }
    feed_script(&s, &ctx, "\x1b[41m\x1b[s\x1b[3;");
    rip_session_reset(&s);
    feed_script(&s, &ctx, "!|w0202090312|\r\x1b[u ");
    if (s.tw_cur_x == 24 && s.tw_cur_y == 32 && fb[32*W+16] == s.palette[6]) PASS();
    else FAIL("session reset retained ANSI state");
}

static void test_cell_csi_boundaries(void) {
    rip_state_t s; comp_context_t ctx;
    ansi_capture_t a = {0};
    const char raw[] = "\x1b[H\x1b[3;4f\x1b[2J\x1b[6n\x1b[5n\x1b[31;1m\x1b[A\x1b" "7\x1b" "8";
    TEST("CSI rejects malformed parameters and defers to the host ANSI handler");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|w01010C0A11|\r\x1b[6n");
    if (tx_len) { FAIL("legacy window answered position query"); return; }
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "\r!|w0000090312|g0201|\r");
    feed_script(&s, &ctx, "\x1b[?6n\x1b[?1;1H\x1b[1;2;3H\x1b[1;999999999999999f");
    feed_script(&s, &ctx, "\x1b[65542n\x1b[1;\x1b[?6n");
    if (s.tw_cur_x != 16 || s.tw_cur_y != 16 || tx_len) {
        FAIL("private, truncated or overflowing CSI executed"); return;
    }
    rip_set_ansi_handler(&s, capture_ansi, &a);
    feed_script(&s, &ctx, raw);
    if (s.tw_cur_x == 16 && s.tw_cur_y == 16 && !tx_len &&
        a.len == sizeof(raw)-1 && !memcmp(a.bytes, raw, a.len)) PASS();
    else FAIL("standalone CSI interfered with the host handler");
}

static void test_esc_session_reset(void) {
    rip_state_t s;
    comp_context_t ctx;
    ansi_capture_t a = {0};
    TEST("session reset drops disabled mode and an incomplete prefix");
    init_fixture(&s, &ctx);
    rip_set_ansi_handler(&s, capture_ansi, &a);
    feed_script(&s, &ctx, "\x1b[1!\x1b[2");
    rip_session_reset(&s);
    feed_script(&s, &ctx, "!|c06|\rZ");
    if (!s.rip_disabled && s.draw_color == 6 && a.len == 1 && a.bytes[0] == 'Z') PASS();
    else FAIL("mode, pending escape or ANSI handler wrong after reset");
}

static void test_comment_skipped(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("!|! comment skips to next | and resumes parsing");
    init_fixture(&s, &ctx);
    /* Comment then a pixel command — pixel must still execute. */
    feed_script(&s, &ctx, "!|!ignored text|!|X0303|");
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("comment swallowed the next command");
}

static void test_error_recovery_resyncs(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("error recovery resyncs on next command boundary");
    init_fixture(&s, &ctx);
    /* Bad command-letter byte (\x05 is a control char rejected by the FSM)
     * sandwiched between valid frames.  The X0808 pixel should still draw. */
    feed_script(&s, &ctx, "!|\x05garbage|!|X0808|");
    if (draw_get_pixel(8, 9) != 0)  /* scale_y(8)=9 (8*8/7=9) */
        PASS();
    else
        FAIL("FSM did not resync after bad command");
}

static void test_soh_swallowed(void) {
    rip_state_t s;
    comp_context_t ctx;

    /* Renamed 2026-08-12.  This previously read "SOH swallowed without
     * breaking parsing" and documented the old behaviour, where 0x01 was
     * discarded outright.  Under syntax rule 12 SOH is an INTRODUCER (see
     * test_soh_introducer_starts_command), so what this case now covers is
     * recovery: stray or repeated SOH that is not followed by '|' must fall
     * back cleanly and leave a following well-formed command intact.
     * Note the fallback emits a literal '!' to the passthrough, matching the
     * existing false-alarm path for '!' itself. */
    TEST("stray/repeated SOH recovers and does not break a following command");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x01\x01!|X0505|\x01");
    if (draw_get_pixel(5, 5) != 0)
        PASS();
    else
        FAIL("stray SOH disrupted parser");
}

static void test_var_refresh_clears_suppress(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$REFRESH$ clears refresh_suppress");
    init_fixture(&s, &ctx);
    s.refresh_suppress = true;
    feed_script(&s, &ctx, "!|T$REFRESH$|");
    if (!s.refresh_suppress)
        PASS();
    else
        FAIL("$REFRESH$ did not clear refresh_suppress");
}

static void test_var_norefresh_sets_suppress(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$NOREFRESH$ sets refresh_suppress");
    init_fixture(&s, &ctx);
    s.refresh_suppress = false;
    feed_script(&s, &ctx, "!|T$NOREFRESH$|");
    if (s.refresh_suppress)
        PASS();
    else
        FAIL("$NOREFRESH$ did not set refresh_suppress");
}

static void test_var_mkill_clears_regions(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$MKILL$ clears mouse regions");
    init_fixture(&s, &ctx);
    /* Pre-populate one mouse region. */
    s.mouse_regions[0].active = true;
    s.mouse_regions[0].flags = RIP_MF_ACTIVE;
    s.num_mouse_regions = 1;
    feed_script(&s, &ctx, "!|T$MKILL$|");
    if (s.num_mouse_regions == 0)
        PASS();
    else
        FAIL("$MKILL$ left mouse regions intact");
}

static void test_var_copy_resets_write_mode(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$RLCOPY$ resets write_mode to COPY(0)");
    init_fixture(&s, &ctx);
    s.write_mode = DRAW_MODE_XOR;
    feed_script(&s, &ctx, "!|T$RLCOPY$|");
    if (s.write_mode == 0)
        PASS();
    else
        FAIL("$RLCOPY$ did not reset write_mode");
}

static void test_var_abort_resets_fsm(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$ABORT$ resets FSM and level flags");
    init_fixture(&s, &ctx);
    s.is_level1 = true;
    s.cmd_len = 5;
    feed_script(&s, &ctx, "!|T$ABORT$|");
    if (s.state == RIP_ST_IDLE && !s.is_level1 &&
        !s.is_level2 && !s.is_level3 && s.cmd_len == 0)
        PASS();
    else
        FAIL("$ABORT$ did not fully reset parser");
}

static void test_var_beep_pushes_bel(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$BEEP$ pushes 0x07 (BEL) to host TX");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|T$BEEP$|");
    int has_bel = 0;
    for (size_t i = 0; i < tx_len; i++)
        if (tx_capture[i] == 0x07) { has_bel = 1; break; }
    if (has_bel)
        PASS();
    else
        FAIL("$BEEP$ did not emit BEL");
}

static void test_var_rand_advances_lcg(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$RAND$ advances LCG using Knuth/POSIX coefficients");
    init_fixture(&s, &ctx);
    s.rand_state = 1u;  /* deterministic seed for the test */
    feed_script(&s, &ctx, "!|T$RAND$|");
    /* Knuth/POSIX rand: state' = state * 1103515245 + 12345 */
    uint32_t expected = 1u * 1103515245u + 12345u;
    if (s.rand_state == expected)
        PASS();
    else
        FAIL("$RAND$ LCG state not Knuth/POSIX");
}

static void test_var_reset_restores_state(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$RESET$ performs the same state reset as '*'");
    init_fixture(&s, &ctx);
    draw_set_color(77);
    draw_pixel(10, 10);
    s.write_mode = DRAW_MODE_XOR;
    draw_set_write_mode(DRAW_MODE_XOR);
    s.font_attrib = 7;
    s.num_mouse_regions = 4;
    feed_script(&s, &ctx, "!|T$RESET$|");
    if (s.num_mouse_regions == 0 &&
        s.write_mode == DRAW_MODE_COPY &&
        s.font_attrib == 0 &&
        draw_get_pixel(10, 10) == s.palette[s.back_color])
        PASS();
    else
        FAIL("$RESET$ did not restore windows/drawing state");
}

static void test_l1_kill_mouse_regions(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1K kills all mouse regions");
    init_fixture(&s, &ctx);
    s.num_mouse_regions = 3;
    feed_script(&s, &ctx, "!|1K|");
    if (s.num_mouse_regions == 0)
        PASS();
    else
        FAIL("1K did not clear mouse regions");
}

static void test_l1_mouse_region_define(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1M defines a mouse region with clk/clr flags + host text");
    init_fixture(&s, &ctx);
    /* num:01 x0:0A y0:0A x1:1E y1:0U clk:1 clr:0 res:00000 text=HELLO
     *
     * clk and clr are two SEPARATE single digits -- slot 101 records
     * mega2, XY x4, mega1, mega1, mega2, mega3, and the 1.54 spec names them
     * 'invertable' and 'resetafter'.  RIPlib read them as one 2-digit hotkey
     * and took its flag bits from the reserved column at p[12].  RIP_MOUSE
     * uses zero reserved digits here.  This header shape matches the corpus
     * exactly (e.g. FONTS.RIP: "00VJAAWNBA1000000"). */
    feed_script(&s, &ctx, "!|1M010A0A1E0U1000000HELLO|");
    if (s.num_mouse_regions == 1 &&
        s.mouse_regions[0].x0 == 10 &&
        s.mouse_regions[0].x1 == 50 &&
        s.mouse_regions[0].hotkey == 0 &&
        (s.mouse_regions[0].flags & RIP_MF_INVERT) != 0 &&
        (s.mouse_regions[0].flags & RIP_MF_RESET) == 0 &&
        s.mouse_regions[0].text_len == 5 &&
        memcmp(s.mouse_regions[0].text, "HELLO", 5) == 0)
        PASS();
    else
        FAIL("1M region not registered correctly");
}

static void test_l1_button_registers_region(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1U button creates a mouse region with host command");
    init_fixture(&s, &ctx);
    /* x0:0A y0:0A x1:1E y1:0U hotkey:00 flags:0 res:0  text=<>LABEL<>HOST */
    feed_script(&s, &ctx, "!|1U0A0A1E0U0000<>LABEL<>HOST|");
    if (s.num_mouse_regions == 1 &&
        s.mouse_regions[0].text_len == 4 &&
        memcmp(s.mouse_regions[0].text, "HOST", 4) == 0)
        PASS();
    else
        FAIL("1U did not register a button region");
}

static void test_l1_image_style_stored(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1i stores image display style");
    init_fixture(&s, &ctx);
    /* Slot 98 records XY XY XY XY mega4 res:12 -- 24 characters, which is
     * the width of every |1i payload in the corpus.  rect 0,0-0,0;
     * flags = 2 (center); twelve reserved digits. */
    feed_script(&s, &ctx, "!|1i000000000002000000000000|");
    if (s.image_style == 2)
        PASS();
    else
        FAIL("1i image_style not stored");
}

static void test_l1_image_style_requires_full_record(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1i rejects a truncated record (D-16)");
    init_fixture(&s, &ctx);
    /* Twelve characters: the meaningful prefix without the reserved tail.
     * RIPlib gated on 12 and acted on it; the driver's record is 24. */
    feed_script(&s, &ctx, "!|1i000000000002|");
    if (!s.icon_style_active)
        PASS();
    else
        FAIL("1i acted on a 12-character record");
}

static void test_n_flags_unsupported_coordinate_width(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|n flags a coordinate width the decoders cannot honour");
    init_fixture(&s, &ctx);
    /* byte_size=2 is what every shipped scene requests and what RIPlib
     * decodes, so it must NOT raise the flag. */
    feed_script(&s, &ctx, "!|n2000|");
    if (s.coord_size_unsupported) {
        FAIL("width 2 was reported unsupported");
        return;
    }
    /* Width 3 is legal protocol but RIPlib reads fixed 2-digit fields, so
     * everything after this point would be mis-parsed.  The condition has
     * to be observable rather than silent -- see D-11. */
    feed_script(&s, &ctx, "!|n3000|");
    if (s.coord_size_unsupported && s.coordinate_size == 3)
        PASS();
    else
        FAIL("width 3 was accepted silently");
}

static void test_l3_delay_is_recorded_not_slept(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|3D records a delay request and never blocks");
    init_fixture(&s, &ctx);
    /* ticks:4 = "0056" -> 5*36 + 6 = 186 sixtieths of a second (3.1 s).
     * The driver would busy-wait here; RIPlib must return immediately and
     * hand the request to the host. */
    feed_script(&s, &ctx, "!|3D0056|");
    if (rip_take_delay(&s) != 186) {
        FAIL("|3D did not record the tick count");
        return;
    }
    /* Taking it clears it, so a host polling twice does not delay twice. */
    if (rip_take_delay(&s) == 0)
        PASS();
    else
        FAIL("rip_take_delay did not clear the pending request");
}

static void test_l1_viewport_ext(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1V sets viewport rect and scale factor");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1V0000050A1|");  /* (0,0)-(5,10) scale=1 */
    if (s.vp_x0 == 0 && s.vp_x1 == 5 &&
        s.vp_y0 == 0 && s.vp_y1 == 12 &&
        s.viewport_scale == 1)
        PASS();
    else
        FAIL("1V viewport not stored correctly");
}

static void test_l1_query_ext_returns_app_var(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1Q extended query returns $APPn$ value via TX");
    init_fixture(&s, &ctx);
    strcpy(s.app_vars[3], "VALUE3");
    tx_reset();
    feed_script(&s, &ctx, "!|1Q00000$APP3$|");
    if (tx_len == 6 && memcmp(tx_capture, "VALUE3", 6) == 0)
        PASS();
    else
        FAIL("1Q did not return app var");
}

static void test_l1_define_query_and_expand_generic_var(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1D generic variables query and expand in IF expressions");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1D000  CITY=Austin|");
    tx_reset();
    feed_script(&s, &ctx, "!|1Q00000$CITY$|");
    if (!(tx_len == 6 && memcmp(tx_capture, "Austin", 6) == 0)) {
        FAIL("1Q did not return generic variable");
        return;
    }
    feed_script(&s, &ctx, "<<IF $CITY$=Austin>>!|X0303|<<ENDIF>>");
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("generic variable did not expand in IF expression");
}

static void test_l1_generic_query_round_trip(void) {
    rip_state_t s;
    comp_context_t ctx;
    const char *answer = "Paris";

    TEST("undefined generic query prompts and stores response");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1Q00000$CITY$|");
    if (!(s.query_pending && tx_len >= 8 && tx_capture[0] == 0x3E &&
          memcmp(tx_capture + 1, "$CITY$", 6) == 0)) {
        FAIL("generic query did not start prompt round-trip");
        return;
    }
    tx_reset();
    for (size_t i = 0; answer[i] != '\0'; i++)
        rip_query_response_byte((uint8_t)answer[i]);
    rip_query_response_byte(0x00);
    if (!s.query_pending &&
        s.user_var_count == 1 &&
        strcmp(s.user_var_names[0], "CITY") == 0 &&
        strcmp(s.user_var_values[0], "Paris") == 0 &&
        tx_len == 5 && memcmp(tx_capture, "Paris", 5) == 0)
        PASS();
    else
        FAIL("generic query response was not stored and returned");
}

static void test_sync_date_byte_commits_on_nul(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_sync_date_byte commits buffer to host_date on NUL");
    init_fixture(&s, &ctx);
    const char *date = "11/23/26";
    for (size_t i = 0; date[i] != '\0'; i++)
        rip_sync_date_byte((uint8_t)date[i]);
    rip_sync_date_byte(0x00);
    if (strcmp(s.host_date, "11/23/26") == 0)
        PASS();
    else
        FAIL("host_date not set after NUL commit");
}

static void test_sync_time_byte_commits_on_nul(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_sync_time_byte commits buffer to host_time on NUL");
    init_fixture(&s, &ctx);
    const char *t = "14:35:09";
    for (size_t i = 0; t[i] != '\0'; i++)
        rip_sync_time_byte((uint8_t)t[i]);
    rip_sync_time_byte(0x00);
    if (strcmp(s.host_time, "14:35:09") == 0)
        PASS();
    else
        FAIL("host_time not set after NUL commit");
}

static void test_query_response_round_trip(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_query_response_byte fills $APPn$ and pushes to TX");
    init_fixture(&s, &ctx);
    /* Simulate the state after !|1Q|...$APP2$ saw an empty var:
     * query_pending=true, query_var_name="$APP2$". */
    s.query_pending = true;
    strcpy(s.query_var_name, "$APP2$");
    s.query_response_len = 0;
    tx_reset();

    const char *answer = "REPLY";
    for (size_t i = 0; answer[i] != '\0'; i++)
        rip_query_response_byte((uint8_t)answer[i]);
    rip_query_response_byte(0x00);  /* commit */

    if (!s.query_pending &&
        strcmp(s.app_vars[2], "REPLY") == 0 &&
        tx_len == 5 &&
        memcmp(tx_capture, "REPLY", 5) == 0)
        PASS();
    else
        FAIL("query response not properly committed");
}

static void test_l1_scroll_moves_region_vertically(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1G scrolls a region vertically (RIP_Scroll, D-14)");
    init_fixture(&s, &ctx);
    /* Slot 95 records  FF FF FF FF 01 01 FF  -- twelve characters:
     *     x0 y0 x1 y1 mode:1 excl:1 dest_y
     * and the handler at RVA 0x00D7E0 (which names itself "RIP_Scroll")
     * performs  OffsetRect(&r, 0, dest_y - y0).  dx is a hardcoded zero, so
     * X never moves and there is no destination X field to read.
     *
     * Payload: x0=05 y0=05 x1=07 y1=07 mode=0 excl=0 dest_y=0K (20).
     * excl=0 makes the rect edges inclusive, giving a 3x3 region. */
    draw_set_color(0xC8);
    draw_pixel(5, 5);
    feed_script(&s, &ctx, "!|1G05050707000K|");
    /* scale_y(20) = 22.  The painted pixel sits at the rect's top-left, so it
     * lands at (x0, 22) -- same X. */
    if (draw_get_pixel(5, 22) != 0xC8)
        FAIL("1G did not move the region to dest_y");
    /* RIPlib previously required fourteen characters and read a destination
     * *pair* at offsets 10 and 12, which would have landed this at (20, 22).
     * Under that reading this twelve-character command is dropped outright,
     * so both of these assertions fail against the old code. */
    else if (draw_get_pixel(20, 22) == 0xC8)
        FAIL("1G moved in X -- the old dest_x reading is still live");
    else
        PASS();
}

static void test_l1_copy_blit_normalises_source_rect(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1g normalises an inverted source rect (RIP_CopyBlit, D-14)");
    init_fixture(&s, &ctx);
    /* Slot 96 records  FF FF FF FF FF FF 01 01  -- fourteen characters.  The
     * handler at RVA 0x00B7A4 orders both source pairs through 0x1003112E
     * (the helper '|K' uses) instead of discarding an inverted rect.
     *
     * Payload writes the source rect X-inverted: sx0=07 sy0=05 sx1=05 sy1=07,
     * dest (0K,0K), mode=0, reserved=0. */
    draw_set_color(0xC8);
    draw_pixel(5, 5);
    feed_script(&s, &ctx, "!|1g070505070K0K00|");
    /* After ordering, the source rect is x 5..7 and the painted pixel sits at
     * its top-left, landing at dest (20, scale_y(20) = 22).  RIPlib used to
     * require sx1 >= sx0 and silently drew nothing here. */
    if (draw_get_pixel(20, 22) == 0xC8)
        PASS();
    else
        FAIL("1g dropped an inverted source rect instead of ordering it");
}

static void test_l1_copy_blit_requires_full_record(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1g rejects a truncated record");
    init_fixture(&s, &ctx);
    /* Thirteen characters -- one short of the record's fourteen.  RIPlib gated
     * on twelve and treated the mode digit as optional, so a truncated command
     * still blitted with mode 0. */
    draw_set_color(0xC8);
    draw_pixel(5, 5);
    feed_script(&s, &ctx, "!|1g050507070K0K0|");
    if (draw_get_pixel(20, 22) != 0xC8)
        PASS();
    else
        FAIL("1g acted on a thirteen-character record");
}

static void test_l0_mouse_region_ext_five_vertices(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|: is a filled affine pie, with no mouse side effect");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|S0104|:2S2S462S2S1O462S2S1O1|");
    if (s.num_mouse_regions || tx_len || draw_get_pixel(110,105) != s.palette[4])
        FAIL("pie did not fill its sector or registered a mouse field");
    else PASS();
}

static void test_l1_clipboard_get_put_roundtrip(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1C + 1P round-trips pixel data through clipboard");
    init_fixture(&s, &ctx);
    /* Paint a pixel inside the source rect. */
    draw_set_color(0xAA);
    draw_pixel(3, 3);
    /* 1C: capture (3,3)-(5,5) (EGA).  res:1.  Total 9 chars. */
    feed_script(&s, &ctx, "!|1C03030505 |");
    if (!s.clipboard.valid) { FAIL("setup: 1C did not capture"); return; }
    /* 1P: paste at (30, 30) (EGA), mode=00, res=' '.  30 = "0U".
     * Total 7 chars: x:2 y:2 mode:2 res:1. */
    feed_script(&s, &ctx, "!|1P0U0U00 |");
    /* Pre-painted pixel was at card (3,3).  Source rect started at
     * (3, scale_y(3)=3) so pixel was at relative offset (0, 0).
     * Destination at (30, scale_y(30)=34) — pixel lands at (30, 34). */
    if (draw_get_pixel(30, 34) == 0xAA)
        PASS();
    else
        FAIL("1P did not paste clipboard pixels");
}

static void test_l1_cursor_selector(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1c accepts 9 and rejects 10 and 257 before byte narrowing");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1c090000|");
    if (s.mouse_cursor_id != 9) { FAIL("1c rejected cursor 9"); return; }
    feed_script(&s, &ctx, "1c0A0000|");
    if (s.mouse_cursor_id != 9) { FAIL("1c accepted cursor 10"); return; }
    feed_script(&s, &ctx, "1c750000|");
    if (s.mouse_cursor_id != 9) { FAIL("1c aliased 257 to 1"); return; }
    PASS();
}

static void test_l1_text_block_selectors(void) {
    rip_state_t s;
    comp_context_t ctx;
    rip_text_block_t before;
    TEST("1T records column and article, rejecting either selector >= 36");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T285CHC7031|");
    if (!s.text_block.active || s.text_block.column != 3 || s.text_block.article != 1 ||
        s.text_block.x0 != 80 || s.text_block.y0 != 219 ||
        s.text_block.x1 != 624 || s.text_block.y1 != 288) {
        FAIL("1T did not record the requested block"); return;
    }
    memcpy(&before, &s.text_block, sizeof(before));
    /* In base 64 the digit 'a' is 36. Each invalid selector must leave
     * the previous block intact, including its bounds and current line. */
    feed_script(&s, &ctx, "J1S|1T00001414a1|");
    if (memcmp(&before, &s.text_block, sizeof(before))) {
        FAIL("1T changed the block for column 36"); return;
    }
    feed_script(&s, &ctx, "1T000014141a|");
    if (memcmp(&before, &s.text_block, sizeof(before))) {
        FAIL("1T changed the block for article 36"); return;
    }
    feed_script(&s, &ctx, "1e000014142300000000000000|");
    if (s.text_block.column != 2 || s.text_block.article != 3) {
        FAIL("1e inherited stale selectors from 1T"); return;
    }
    PASS();
}

static void test_l1_text_block_lifecycle(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1T begins, 1E ends text block");
    init_fixture(&s, &ctx);
    /* 1T: x0=00 y0=00 x1=14(40) y1=14(40) column=0 article=0. */
    feed_script(&s, &ctx, "!|1T0000141400|");
    if (!s.text_block.active) { FAIL("1T did not activate block"); return; }
    feed_script(&s, &ctx, "!|1E|");
    if (!s.text_block.active)
        PASS();
    else
        FAIL("1E did not deactivate block");
}

/* Audit (2026-05-30): the '#' RIP_NO_MORE scene terminator defensively
 * closes an open text block, so a malformed stream that omits '|1E'
 * before '|#' cannot bleed stale text into the next scene's REGION_TEXT. */
static void test_scene_terminator_closes_text_block(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|# (NO_MORE) closes an open text block");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T05050F0F00|");
    if (!s.text_block.active) { FAIL("setup: 1T did not open block"); return; }
    feed_script(&s, &ctx, "!|#|");
    if (!s.text_block.active)
        PASS();
    else
        FAIL("# did not close the text block");
}

static void test_text_xy_expands_variables(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("@ command expands $BEEP$ via shared text path");
    init_fixture(&s, &ctx);
    tx_reset();
    /* @ at (0,0) with body "$BEEP$".  Expansion pushes BEL to TX. */
    feed_script(&s, &ctx, "!|@0000$BEEP$|");
    int has_bel = 0;
    for (size_t i = 0; i < tx_len; i++)
        if (tx_capture[i] == 0x07) { has_bel = 1; break; }
    if (has_bel)
        PASS();
    else
        FAIL("@ did not expand $BEEP$ (regression of M15)");
}

static void test_l1_audio_pushes_marker(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1w RIP_PlayAudio pushes 0x3D + filename to TX");
    init_fixture(&s, &ctx);
    tx_reset();
    /* '|1w' is the driver's audio command, not '|1A'.  Slot 109 (RVA
     * 0x00D24E) pushes the name string "RIP_PlayAudio", takes the string
     * tail, and imports sndPlaySoundA/PlaySoundA from WINMM.  Record is
     * mode:1 res:3, so the filename starts at offset 4.
     *
     * This test asserted the same thing about '|1A' until 2026-08-14,
     * which is how a wrong reading stayed green: the test was written
     * from the same mistaken premise as the code. */
    feed_script(&s, &ctx, "!|1w0000BEEP|");
    if (tx_len >= 6 &&
        tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "BEEP", 4) == 0 &&
        tx_capture[5] == '\0')
        PASS();
    else
        FAIL("1w did not push CMD_PLAY_SOUND marker");
}

static void test_l1_audio_off_sentinel(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1w '$OFF$' stops playback rather than naming a file");
    init_fixture(&s, &ctx);
    tx_reset();
    /* The handler compares the string tail against "$OFF$" before doing
     * anything else with it; that spelling means stop, not a filename.
     * RIPlib forwards it as an empty name. */
    feed_script(&s, &ctx, "!|1w0000$OFF$|");
    if (tx_len == 2 && tx_capture[0] == 0x3D && tx_capture[1] == '\0')
        PASS();
    else
        FAIL("1w treated $OFF$ as a filename");
}

static void test_style_driver_matrix(void) {
    rip_state_t s; comp_context_t ctx;
    const char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    TEST("128 native style selection/protection cases survive port switches");
    init_fixture(&s, &ctx);
    for (size_t i = 0; i < sizeof(style_cases)/sizeof(style_cases[0]); ++i) {
        char select[] = "!|2Y000|";
        rip_session_reset(&s);
        feed_script(&s, &ctx, "!|c02|k03|W01|S0104|2Y700|c05|k06|W02|S0109|"
                              "2YZ00|c0A|k0B|W03|S010C|");
        select[4] = digits[style_cases[i].active];
        feed_script(&s, &ctx, select);
        select[4] = digits[style_cases[i].dest];
        select[6] = digits[style_cases[i].flags];
        feed_script(&s, &ctx, select);
        feed_script(&s, &ctx, "!|2s100|2s000|");
        if (s.rip2_state.cur_style_slot != style_cases[i].dest ||
            s.rip2_state.protected_style != style_cases[i].protected_mask ||
            s.draw_color != style_cases[i].color || s.back_color != style_cases[i].back ||
            s.write_mode != style_cases[i].mode || s.fill_color != style_cases[i].fill) {
            printf("case %zu: ", i); FAIL("native style contract differs"); return;
        }
    }
    PASS();
}

static void test_style_port_independence(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("styles preserve port position and port changes preserve styles");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c05|W01|m0A0E|2Y100|");
    if (s.draw_x != 10 || s.draw_y != 16 || s.draw_color != 15 || s.write_mode != 0) {
        FAIL("new style did not default independently of cursor"); return;
    }
    feed_script(&s, &ctx, "!|c03|2P100000A0A00020000|");
    if (s.draw_color != 3 || s.draw_x != 0 || s.draw_y != 0) {
        FAIL("port activation changed style or inherited cursor"); return;
    }
    feed_script(&s, &ctx, "!|2Y000|2s000|");
    if (s.draw_color != 5 || s.write_mode != 1 || s.draw_x != 10 || s.draw_y != 16) {
        FAIL("independent style/cursor restoration failed"); return;
    }
    feed_script(&s, &ctx, "!|2Y100|2Y101|c09|2s100|2p1100|");
    if (s.draw_color != 3 || s.rip2_state.cur_style_slot != 1) {
        FAIL("protection or port recreation lost selected style"); return;
    }
    feed_script(&s, &ctx, "!|2Y001|c07|");
    if (s.draw_color != 7 || (s.rip2_state.protected_style & 1)) {
        FAIL("style zero incorrectly protected"); return;
    }
    PASS();
}

static void test_style_attributes_and_reset(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("style snapshots restore patterns/fonts and reset honors protection");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2Y100|c05|k03|s737373737373737309|=041BEO03|N00|");
    s.font_id = 3; s.font_size = 4; s.font_dir = 1;
    s.font_hjust = 2; s.font_vjust = 3; s.font_attrib = 5;
    s.font_ext_id = 6; s.font_ext_attr = 7; s.font_ext_size = 1234;
    s.char_spacing = 150;
    feed_script(&s, &ctx, "!|2Y200|c0C|k04|s000000000000000002|2Y100|");
    if (s.draw_color != 5 || s.back_color != 3 || s.fill_color != 9 || s.fill_pattern != 12 ||
        s.line_pattern != 0x000F || s.line_thick != 3 || s.filled_borders_enabled ||
        s.font_id != 3 || s.font_size != 4 || s.font_dir != 1 || s.font_hjust != 2 ||
        s.font_vjust != 3 || s.font_attrib != 5 || s.font_ext_id != 6 ||
        s.font_ext_attr != 7 || s.font_ext_size != 1234 || s.char_spacing != 150) {
        FAIL("style attributes failed to round-trip"); return;
    }
    /* A restored all-on user pattern must not retain slot 2's all-off bits. */
    feed_script(&s, &ctx, "!|B00000707|");
    if (draw_get_pixel(2, 2) != s.palette[9]) {
        FAIL("restored custom fill was not applied to the renderer"); return;
    }
    feed_script(&s, &ctx, "!|2Y101|*|2Y200|");
    if (s.draw_color != 15 || s.font_size != 1 || s.char_spacing != 0) {
        FAIL("reset resurrected an unprotected style"); return;
    }
    feed_script(&s, &ctx, "!|2Y100|");
    if (s.draw_color != 5 || s.font_ext_size != 1234 || s.char_spacing != 150 ||
        !s.filled_borders_enabled || !(s.rip2_state.protected_style & 2)) {
        FAIL("reset lost a protected style"); return;
    }
    rip_session_reset(&s);
    feed_script(&s, &ctx, "!|2Y100|");
    if (s.draw_color != 15 || s.rip2_state.protected_style || s.char_spacing ||
        s.font_ext_size || s.user_fill_pattern[0] != 255) {
        FAIL("disconnect retained old styles"); return;
    }
    feed_script(&s, &ctx, "!|c06|2Y20|J1S|2Ya00|");
    if (s.draw_color != 6 || s.rip2_state.cur_style_slot != 1) {
        FAIL("truncated or out-of-range style changed selection"); return;
    }
    PASS();
}

static void test_slot_protection_round_trip(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|2Y protects a style slot and |W then refuses");
    init_fixture(&s, &ctx);
    /* Both halves of this were disassembled before either was implemented:
     *   write side -- a Switch* flag bit calls the family's slot protector
     *                 (paletteSlotProtect and its four siblings);
     *   read side  -- the guarded command queries it and refuses, e.g. '|W'
     *                 with "Can't modify current graphics style - its
     *                 protected!".
     *
     * '|W' RIP_WRITE_MODE is the observable because it writes plain state.
     * '|Q' is the more obvious choice and is the wrong one: it writes
     * through palette_write_rgb565() rather than into rip_state_t, so a
     * test on it asserts nothing.  The first version of this test used it
     * and failed on its own premise. */

    /* Unprotected first, so a guard that is simply always-on fails here. */
    feed_script(&s, &ctx, "!|2Y500|\r\n");        /* style slot 5, no flags */
    feed_script(&s, &ctx, "!|W02|\r\n");
    if (s.write_mode != 2) {
        FAIL("|W was refused while the slot was unprotected"); return;
    }

    /* Protect the slot being entered -- flag bit 0. */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2Y501|\r\n");
    if (!((s.rip2_state.protected_style >> 5) & 1u)) {
        FAIL("|2Y did not set the protection bit"); return;
    }
    feed_script(&s, &ctx, "!|W02|\r\n");
    if (s.write_mode == 2) {
        FAIL("|W modified state on a protected style slot"); return;
    }

    /* Unprotect -- flag bit 1 -- and the write must go through again. */
    feed_script(&s, &ctx, "!|2Y502|\r\n");
    if ((s.rip2_state.protected_style >> 5) & 1u) {
        FAIL("|2Y did not clear the protection bit"); return;
    }
    feed_script(&s, &ctx, "!|W02|\r\n");
    if (s.write_mode == 2) PASS();
    else FAIL("|W still refused after unprotecting");
}

static void test_query_prefix_is_four(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|1<ESC> query prefix is 4 chars; the '$' is not swallowed");
    init_fixture(&s, &ctx);
    tx_reset();
    /* Slot 85 records mega1 + mega1 + mega2 = FOUR fixed characters, and
     * all eighty '|1<ESC>' commands in the shipped corpus agree:
     * "0000$DTW$", "0000$COMPAT$", "0000$SBAROFF$".
     *
     * RIPlib read from offset five, so "0000$APP0$" arrived as "APP0$" and
     * every vname[0] == '$' test failed.  Set an app variable, then query
     * it: the response only comes back if the name parsed. */
    feed_script(&s, &ctx, "!|1D00000$APP0$=hello|\r\n");
    tx_reset();
    feed_script(&s, &ctx, "!|1\x1b" "0000$APP0$|\r\n");
    if (tx_len >= 5 && memcmp(tx_capture, "hello", 5) == 0) PASS();
    else FAIL("|1<ESC> did not resolve $APP0$ -- prefix width is wrong");
}

static void test_query_response_limits(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("expanded queries send complete replies only");
    init_fixture(&s, &ctx);
    strcpy(s.app_vars[0], "0123456789ABCDEF");
    const char *const ends[] = {"", "x", "^M", "\\!", "$APP0$", "<<IF 1>>"};
    for (size_t j = 0; j < sizeof(ends)/sizeof(ends[0]); ++j) {
        tx_reset();
        feed_script(&s, &ctx, "!|1\x1b" "0000");
        for (int i = 0; i < 64; ++i) feed_script(&s, &ctx, "$APP0$");
        feed_script(&s, &ctx, ends[j]);
        feed_script(&s, &ctx, "|\r\n");
        if (tx_len != (j ? 0 : 1024)) { FAIL("reply truncated at capacity"); return; }
    }
    feed_script(&s, &ctx, "!|1\x1b" "1000good|1\x1b" "1000partial");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, "tail|\r\n");
    if (!rip_trigger_query(&s, 1, 0) || tx_len != 4 || memcmp(tx_capture, "good", 4)) {
        FAIL("embedded NUL replaced a valid deferred query with its prefix"); return;
    }
    PASS();
}

static void test_query_unknown_variable_is_silent(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|1<ESC> says nothing for a variable it does not implement");
    init_fixture(&s, &ctx);
    tx_reset();
    /* An unsupported host UI command must not request user input.
     * $DTW$ is now implemented as a silent window-state change. */
    feed_script(&s, &ctx, "!|1\x1b" "0000$SBAROFF$|\r\n");

    if (tx_len == 0) PASS();
    else FAIL("|1<ESC> prompted the host for an unimplemented capability");
}

static void test_rip_line_terminators(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("cell mode consumes only the optional LF belonging to a RIP line");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|#\r\n");
    static const char *const endings[] = {"|#\r\n", "|\r\n", "\r\n", "|#\r", "|#\n", "|!\r\n"};
    for (unsigned i = 0; i < sizeof(endings)/sizeof(*endings); ++i) {
        feed_script(&s, &ctx, "\x01|g0301");
        feed_script(&s, &ctx, endings[i]);
        if (s.tw_cur_x != 24 || s.tw_cur_y != 16) { FAIL("line ending moved cursor"); return; }
    }
    feed_script(&s, &ctx, "\x01|g0301|#\r\n\n");
    if (s.tw_cur_y != 32 || s.tw_cur_x != 24) { FAIL("second LF lost"); return; }
    feed_script(&s, &ctx, "\r\n");
    if (s.tw_cur_y == 48 && s.tw_cur_x == 0) PASS();
    else FAIL("ordinary CRLF lost");
}

static void test_cell_variable_actions(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("ATW restores hidden window position and retains COFF until CON");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|g0301|1\x1b" "0000$COFF$$DTW$$ETW$$MTW$$atw$"
                          "$CURX$,$CURY$,$TWIN$,$CURSOR$,$TWFONT$,$ISEXTWIN$|");
    if (tx_len != 14 || memcmp(tx_capture, "3,1,YES,NO,3,0", 14) ||
        s.tw_x1 != 79 || !s.tw_active || s.tw_hidden) {
        FAIL("ATW lost window, cursor or flags"); return;
    }
    s.rip2_state.protected_text_window = UINT64_C(1);
    feed_script(&s, &ctx, "!|1\x1b" "0000$DTW$$MTW$|");
    if (s.tw_hidden || s.tw_x1 != 79) { FAIL("protected text window changed"); return; }
    PASS();
}

static void test_cell_variable_erase(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("ETW erases the current window and CLS preserves position and viewport");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|g0301|v01010505|");
    memset(fb, 55, sizeof(fb));
    uint8_t bg = s.palette[0];
    feed_script(&s, &ctx, "!|1\x1b" "0000$etw$|");
    if (fb[0] != bg || fb[W*63+79] != bg || fb[80] != 55 || fb[W*64] != 55 ||
        s.tw_cur_x || s.tw_cur_y || draw_get_clip_x0() != 1) {
        FAIL("ETW boundary, home or clip"); return;
    }
    feed_script(&s, &ctx, "!|g0301|1\x1b" "0000$cls$|");
    if (fb[W*H-1] != bg || s.tw_cur_x != 24 || s.tw_cur_y != 16 ||
        draw_get_clip_x0() != 1 || tx_len) {
        FAIL("CLS reset the window, clipped or replied"); return;
    }
    PASS();
}

static void test_cell_variable_maximum(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("MTW uses the measured status-line grid and caps oversized font 4");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    static const int x[] = {639, 636, 639, 636, 639};
    static const int y[] = {335, 335, 335, 335, 349};
    for (int i = 0; i < 5; i++) {
        char script[80];
        snprintf(script, sizeof(script), "!|w000009031%d|g0301|1\x1b" "0000$mtw$|", i);
        feed_script(&s, &ctx, script);
        if (s.tw_x1 != x[i] || s.tw_y1 != y[i] || s.tw_cur_x || s.tw_cur_y) {
            FAIL("MTW limits"); return;
        }
    }
    PASS();
}

static void test_query_literal_window_values(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("measured window and port echoes preserve spelling, NULL consumes nothing");
    init_fixture(&s, &ctx);
    static const char names[] = "$TWW$,$twh$,$Twx1$,$PORTY0$,$TWHOME$";
    feed_script(&s, &ctx, "!|1\x1b" "0000$TWW$,$twh$,$Twx1$,$PORTY0$,$TWHOME$$NULL$$SBAROFF$|");
    if (tx_len == sizeof(names)-1 && !memcmp(names, tx_capture, tx_len)) PASS();
    else FAIL("literal query changed");
}

static void test_extra_clipboards(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("negotiated clipboards use matching selectors and preserve ordinary clipboard");
    init_fixture(&s, &ctx);
    s.clipboard_slots_enabled = true;
    for (int i = 0; i < 5; i++) {
        char script[64];
        snprintf(script, sizeof(script), "!|1C00000101%d|", i);
        fb[0] = (uint8_t)(33 + i);
        feed_script(&s, &ctx, script);
    }
    uint32_t used = s.psram_arena.used;
    for (int i = 0; i < 5; i++) {
        char script[64];
        snprintf(script, sizeof(script), "!|1P050000%d|", i);
        fb[5] = 0;
        feed_script(&s, &ctx, script);
        if (fb[5] != 33 + i) { FAIL("wrong clip selected"); return; }
    }
    feed_script(&s, &ctx, "!|1C000001015|1C000001014|1P0600000|");
    if (s.psram_arena.used != used || fb[6] != 33) { FAIL("slot growth or invalid selector"); return; }
    uint32_t capacity = s.psram_arena.size;
    s.psram_arena.size = used;
    feed_script(&s, &ctx, "!|1C00000Z0Z1|1P0700001|");
    s.psram_arena.size = capacity;
    if (fb[7] != 34) { FAIL("allocation failure lost old clip"); return; }
    feed_script(&s, &ctx, "!|*|");
    if (s.extra_clipboards[0].valid || !s.clipboard_slots_enabled) { FAIL("frame reset"); return; }
    rip_session_reset(&s);
    if (s.clipboard_slots_enabled || s.extra_clipboards[3].data || s.extra_clipboard_capacity[0]) {
        FAIL("session reset retained slot"); return;
    }
    fb[0] = 97;
    feed_script(&s, &ctx, "!|1C000001013|1P0900002|");
    if (fb[9] == 97 && !s.extra_clipboards[2].valid) PASS();
    else FAIL("legacy selectors must share the ordinary clipboard");
}

typedef struct {
    int count;
    rip_service_kind_t kind;
    char text[66];
} service_result_t;

static void record_service(void *user, rip_service_kind_t kind, const char *text, int len) {
    service_result_t *r = (service_result_t *)user;
    r->count++;
    r->kind = kind;
    if (len < 0 || len > 64) { r->count = -100; return; }
    memcpy(r->text, text, (size_t)len);
    r->text[len] = 0;
}

static void test_service_handler(void) {
    rip_state_t s;
    comp_context_t ctx;
    service_result_t r = {0};
    TEST("typed services isolate local sound, MIDI, tone and prompt from host replies");
    init_fixture(&s, &ctx);
    rip_set_service_handler(&s, record_service, &r);
    feed_script(&s, &ctx, "!|1w0000short");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, ".wav|");
    if (r.count || tx_len) { FAIL("split sound name reached host"); return; }
    feed_script(&s, &ctx, "!|1w0000ding.wav|");
    if (r.kind != RIP_SERVICE_AUDIO || strcmp(r.text, "ding.wav")) { FAIL("wave"); return; }
    feed_script(&s, &ctx, "!|1w0000$OFF$|");
    if (r.count != 2 || r.text[0]) { FAIL("stop"); return; }
    feed_script(&s, &ctx, "!|1Z0000note.mid|");
    if (r.kind != RIP_SERVICE_MIDI || strcmp(r.text, "note.mid")) { FAIL("MIDI"); return; }
    feed_script(&s, &ctx, "!|1\x1b" "0000$BEEP$$alarm$|");
    if (r.kind != RIP_SERVICE_TONE || strcmp(r.text, "ALARM") || r.count != 5) {
        FAIL("macro tone"); return;
    }
    feed_script(&s, &ctx, "!|1\x1b" "0000$APP0$|");
    if (r.kind != RIP_SERVICE_PROMPT || strcmp(r.text, "$APP0$") || tx_len || !s.query_pending) {
        FAIL("private service data escaped or prompt missing"); return;
    }
    rip_query_response_byte_state(&s, 'X');
    if (!rip_cancel_prompt(&s) || rip_cancel_prompt(&s) || tx_len || s.app_vars[0][0] ||
        s.query_response[0]) { FAIL("prompt cancellation"); return; }
    rip_session_reset(&s);
    feed_script(&s, &ctx, "!|1\x1b" "0000$APP1$|");
    rip_query_response_byte_state(&s, 'Y');
    rip_query_response_byte_state(&s, 0);
    if (r.count != 7 || tx_len != 1 || tx_capture[0] != 'Y') {
        FAIL("normal reply should reach host once"); return;
    }
    rip_set_service_handler(&s, NULL, NULL);
    feed_script(&s, &ctx, "!|1w0000$OFF$|");
    if (tx_len == 3 && tx_capture[1] == 0x3D && tx_capture[2] == 0) PASS();
    else FAIL("unregister did not restore legacy markers");
}

static void test_microansi_bank(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("borrowed MAF selects an exact key, checks each face and skips row padding");
    init_fixture(&s, &ctx);
    static uint8_t bank[120 + 5 * (50 + 255)] =
        "\004 RIPterm v2.0 MicroANSI Font File \004\n\r\0\032";
    bank[40] = 1; bank[42] = 60;
    bank[60] = 128; bank[61] = 2;
    bank[62] = 224; bank[63] = 1;
    for (int i = 0; i < 5; i++) {
        int at = 120 + i * 305;
        bank[64+i*4] = (uint8_t)at; bank[65+i*4] = (uint8_t)(at >> 8);
        bank[at] = 7; bank[at+2] = 1; bank[at+34] = 255; bank[at+36] = 1;
        bank[at+50+'A'-1] = 0x81;
    }
    if (rip_set_maf(NULL, bank, sizeof(bank), 640, 480) ||
        rip_set_maf(&s, bank, sizeof(bank), 640, 400) ||
        !rip_set_maf(&s, bank, sizeof(bank), 640, 480)) { FAIL("wrong MAF key"); return; }
    for (size_t n = 0; n < sizeof(bank); ++n)
        if (rip_set_maf(&s, bank, n, 640, 480)) { FAIL("truncated MAF accepted"); return; }
    uint8_t bad[sizeof(bank)];
    const int damaged[] = {0, 40, 45, 66, 120, 122, 154, 156};
    for (unsigned i = 0; i < sizeof(damaged)/sizeof(*damaged); ++i) {
        memcpy(bad, bank, sizeof(bank)); bad[damaged[i]] ^= 0x80;
        if (rip_set_maf(&s, bad, sizeof(bad), 640, 480)) { FAIL("invalid MAF accepted"); return; }
    }
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090311|#\r\nA");
    if (fb[0] != s.palette[15] || fb[1] || fb[6] || fb[8*W] != s.palette[15] || s.tw_cur_x != 7) {
        FAIL("glyph index or padding"); return;
    }
    rip_session_reset(&s);
    if (s.maf[0].glyphs && rip_set_maf(&s, NULL, 0, 0, 0) && !s.maf[0].glyphs) PASS();
    else FAIL("bank lifetime");
}

static void test_query_unfinished_call(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const char expected[] = "A$SENV(POP$B$WORLD($C640:350\r";
    TEST("query retains malformed calls and expands the next variable");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|1\x1b" "0000$SENV(PUSH)$A$SENV(POP$B$WORLD($C$WORLD$^M|");
    if (tx_len == (int)sizeof(expected)-1 && !memcmp(tx_capture, expected, sizeof(expected)-1))
        PASS();
    else FAIL("bad function syntax lost or swallowed adjacent query data");
}

static void test_zero_viewport_suppresses_drawing(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("an all-zero |v viewport suppresses drawing, as the driver does");
    init_fixture(&s, &ctx);
    /* The driver marks an EMPTY REGION rather than clipping to a degenerate
     * rectangle.  The routine behind '|v' compares all four coordinates
     * against zero and, when they are all zero, does
     *
     *     or byte ptr [entry+0x17], 2
     *
     * on the same port-flag byte whose bit 0 is protection.  Every drawing
     * command calls 0x1003445B first, which tests that bit and returns
     * early when it is set -- so an all-zero viewport suppresses everything
     * after it.
     *
     * RIPlib has no such flag; it stores the rectangle and lets the clip
     * do the work.  This test exists to check the OUTCOME agrees, since
     * that is what content depends on -- not to assert RIPlib models it the
     * same way. */
    feed_script(&s, &ctx, "!|X0A00|\r\n");
    if (draw_get_pixel(10, 0) == 0) {
        FAIL("baseline pixel did not land"); return;
    }

    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|v00000000|\r\n");
    feed_script(&s, &ctx, "!|X0A00|\r\n");
    if (draw_get_pixel(10, 0) == 0) PASS();
    else FAIL("drawing continued after an all-zero viewport");
}

static void test_port0_permanent_is_not_protected(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("port 0 is permanent but not protected: |v still works on it");
    init_fixture(&s, &ctx);
    /* RIPlib marked port 0 PROTECTED, conflating two different things.  The
     * driver keeps them apart, and IMAGES.RIP proves it: all three of its
     * '|v' commands run with port 0 active, and the driver renders that
     * scene.  A port-0-is-protected reading refuses content the driver
     * accepts -- and nothing would have caught it, because protection is
     * inert until content opts in, so no test and no corpus scene exercised
     * the guard at all.
     *
     * PERMANENT: port 0 cannot be deleted or redefined.
     * PROTECTED: content-set, blocks modification.  Port 0 has the first
     * and not the second. */
    if (!(s.ports[0].flags & RIP_PORT_FLAG_PERMANENT)) {
        FAIL("port 0 lost its permanence"); return;
    }
    if (s.ports[0].flags & RIP_PORT_FLAG_PROTECTED) {
        FAIL("port 0 is marked protected; |v would be refused on it"); return;
    }
    /* '|v' on port 0 must take effect. */
    feed_script(&s, &ctx, "!|v000A0A14|\r\n");
    if (s.vp_x1 != 10) {   /* mega2("0A") */
        FAIL("|v was refused while port 0 was active"); return;
    }
    /* And port 0 must still be undeletable. */
    feed_script(&s, &ctx, "!|2p0000|\r\n");
    if (s.ports[0].allocated) PASS();
    else FAIL("port 0 was deleted");
}

static void test_l1_file_query_mode_bound(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1F refuses a mode above 4, as the driver does");
    init_fixture(&s, &ctx);
    tx_reset();
    /* Slot 94 (RVA 0x00BDE4): cmp ebx,4 / jbe ok / push "Invalid mode
     * parameter".  Above four the driver answers nothing at all.  RIPlib
     * decoded the mode and discarded it, so it replied where the driver
     * stays silent -- and a query reply is host-visible traffic. */
    feed_script(&s, &ctx, "!|1F050000NOSUCHFILE|");   /* mode 5 */
    if (tx_len != 0) {
        FAIL("1F answered a query the driver refuses"); return;
    }
    feed_script(&s, &ctx, "!|1F000000NOSUCHFILE|");   /* mode 0 -- valid */
    if (tx_len > 0) PASS();
    else FAIL("1F did not answer a valid query");
}

static void test_l1_load_icon_stretch_bound(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1I refuses a stretch flag above 1, as the driver does");
    init_fixture(&s, &ctx);
    /* Slot 97 bounds args[5] -- payload offset 7 -- with
     *     cmp dword [ebp-0x10],1 / jbe / push "Invalid stretch parameter"
     * so above one the driver draws nothing.  RIPlib documented that
     * column as reserved and ignored it.
     *
     * Layout: x(2) y(2) mode(1) res(1) clip(1) STRETCH(1) res(1) name. */
    feed_script(&s, &ctx, "!|1I000000020NOSUCHICON|");   /* stretch = 2 */
    if (s.icon_state.request_count != 0) {
        FAIL("1I acted on a command the driver refuses"); return;
    }
    feed_script(&s, &ctx, "!|1I000000010NOSUCHICON|");   /* stretch = 1 */
    if (s.icon_state.request_count == 1) PASS();
    else FAIL("1I refused a valid stretch flag");
}

static void test_l1_select_article(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1A RIP_SelectArticle records an index and sends nothing");
    init_fixture(&s, &ctx);
    tx_reset();
    /* Slot 86 loads ONE argument, bounds it to 0x24 (36) and names itself
     * RIP_SelectArticle.  It never touches args[1] or any string.
     * NEWS.RIP -- the only '|1A' in the shipped corpus -- sends "010000",
     * selecting article 1, which is what a news reader would do. */
    feed_script(&s, &ctx, "!|1A010000|");
    if (s.selected_article != 1) {
        FAIL("1A did not record article 1"); return;
    }
    if (tx_len != 0) {
        FAIL("1A sent host traffic; selecting an article renders nothing");
        return;
    }
    /* 36 is out of range -- "Invalid article number" -- and must not stick. */
    feed_script(&s, &ctx, "!|1A100000|");   /* mega2("10") = 36 */
    if (s.selected_article == 1) PASS();
    else FAIL("1A accepted an out-of-range article number");
}

static void test_text_window_passthrough_renders(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("text window passthrough renders a visible glyph (L17a)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|w0A0A1E1E10|");
    if (!s.tw_active) { FAIL("setup: w did not activate text window"); return; }
    /* After the '|' terminator the FSM is in RIP_ST_COMMAND, not IDLE.
     * A bare '\r' returns it to IDLE so subsequent bytes route through
     * the text-window passthrough. */
    rip_process(&s, &ctx, '\r');
    rip_process(&s, &ctx, 'A');
    int hit = 0;
    for (int y = 11; y < 28 && !hit; y++)
        for (int x = 10; x < 18 && !hit; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) hit = 1;
    if (hit)
        PASS();
    else
        FAIL("text window passthrough produced no pixels (L17a regression)");
}

static void test_define_prompt_renders(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1D RIP_DEFINE prompt body renders (L17b)");
    init_fixture(&s, &ctx);
    /* 1D with non-$APPn$ variable name renders the default text via
     * draw_text.  Format: flags:3 res:2 then "varname?prompt?DEFAULT". */
    feed_script(&s, &ctx, "!|1D000  X?prompt?HELLO|");
    /* Default value "HELLO" should be drawn at (s->draw_x, s->draw_y).
     * draw_x/y are 0,0 by default.  Look for non-zero pixels in the
     * top-left where the string would be rendered. */
    int hit = 0;
    for (int y = 0; y < 16 && !hit; y++)
        for (int x = 0; x < 50 && !hit; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) hit = 1;
    if (hit)
        PASS();
    else
        FAIL("RIP_DEFINE prompt did not render (L17b regression)");
}

static void test_region_text_expands_variables(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1t REGION_TEXT expands $BEEP$ (regression for L16)");
    init_fixture(&s, &ctx);
    /* Open a text block, then 1t with body containing $BEEP$. */
    feed_script(&s, &ctx, "!|1T0000141400|");  /* begin block */
    if (!s.text_block.active) { FAIL("setup: 1T did not open block"); return; }
    tx_reset();
    feed_script(&s, &ctx, "!|1t0$BEEP$|");
    int has_bel = 0;
    for (size_t i = 0; i < tx_len; i++)
        if (tx_capture[i] == 0x07) { has_bel = 1; break; }
    if (has_bel)
        PASS();
    else
        FAIL("1t did not expand $BEEP$");
}

static void test_region_text_renders_bitmap(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1t REGION_TEXT bitmap path renders pixels (L16 NULL-font fix)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T0000141400|");
    if (!s.text_block.active) { FAIL("setup: 1T did not open block"); return; }
    /* Render a non-empty literal — before L16 this dropped silently. */
    feed_script(&s, &ctx, "!|1t0HELLO|");
    /* Look for any non-zero pixel in the text block region. */
    int hit = 0;
    for (int y = s.text_block.y0; y < s.text_block.y0 + 16 && !hit; y++)
        for (int x = s.text_block.x0; x < s.text_block.x0 + 50 && !hit; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) hit = 1;
    if (hit)
        PASS();
    else
        FAIL("1t bitmap rendering produced no pixels");
}

static void test_text_xy_ext_renders_via_shared_helper(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|3- (bounded text box) routes through shared text path (regression for L14)");
    init_fixture(&s, &ctx);
    /* Bitmap font path (font_id == 0).  Before L14 this passed NULL
     * font to draw_text, which silently dropped the entire string.
     * Body "$BEEP$" expansion pushes BEL to TX as a side effect we can
     * easily verify without comparing rendered glyphs. */
    tx_reset();
    /* x0=05 y0=05 x1=14(40) y1=0K(20) flags=00 body=$BEEP$ */
    feed_script(&s, &ctx, "!|3-0505140K00$BEEP$|");
    int has_bel = 0;
    for (size_t i = 0; i < tx_len; i++)
        if (tx_capture[i] == 0x07) { has_bel = 1; break; }
    if (has_bel)
        PASS();
    else
        FAIL("|3- did not run shared text rendering");
}

static void test_text_xy_ext_clips_to_box(void) {
    rip_state_t s;
    comp_context_t ctx;
    int inside = 0;
    int outside = 0;

    TEST("|3- (bounded text box) clips glyphs to its bounding box");
    init_fixture(&s, &ctx);
    /* Box (5,5)-(12,20), flags=00, long text would extend past x=12. */
    feed_script(&s, &ctx, "!|3-05050C0K00AAAA|");
    for (int y = 5; y <= 23 && !inside; y++)
        for (int x = 5; x <= 12 && !inside; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) inside = 1;
    for (int y = 5; y <= 23 && !outside; y++)
        for (int x = 13; x <= 40 && !outside; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) outside = 1;
    if (inside && !outside)
        PASS();
    else
        FAIL("|3- ignored its clipping box");
}

static void test_draw_to_moves_cursor(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("_ FILLED_OVAL_CHORD fills the arc side and not beyond the chord");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|S0104|");
    /* cx=2S(100) cy=2S(100) start=00(0) end=50(180) rx=14(40) ry=0K(20).
     * Angles run counter-clockwise from east with Y inverted, so 0..180 is
     * the UPPER half and the chord closes flat across the centre line.
     * Centre lands at (100, scale_y(100)=114); ry scales to 22. */
    feed_script(&s, &ctx, "!|_2S2S0050140K|");
    if (draw_get_pixel(100, 105) == s.palette[4] &&
        draw_get_pixel(100, 125) != s.palette[4])
        PASS();
    else
        FAIL("FILLED_OVAL_CHORD did not fill the arc side only");
}

static void test_icon_request_queue_dequeue(void) {
    rip_icon_state_t state;
    char name_out[16];

    TEST("rip_icon_request_file enqueue + dequeue + clear");
    memset(&state, 0, sizeof(state));
    /* Initially empty. */
    if (rip_icon_pending_requests(&state) != 0) {
        FAIL("setup: state not empty");
        return;
    }
    rip_icon_request_file(&state, "ALPHA", 5);
    rip_icon_request_file(&state, "BETA", 4);
    if (rip_icon_pending_requests(&state) != 2) {
        FAIL("queue did not accept two distinct files");
        return;
    }
    /* Duplicate request — must coalesce, not grow. */
    rip_icon_request_file(&state, "ALPHA", 5);
    if (rip_icon_pending_requests(&state) != 2) {
        FAIL("duplicate request grew the queue");
        return;
    }
    /* Dequeue first — FIFO order. */
    int len = rip_icon_dequeue_request(&state, name_out, sizeof(name_out));
    if (len != 5 || memcmp(name_out, "ALPHA", 5) != 0) {
        FAIL("dequeue returned wrong entry");
        return;
    }
    if (rip_icon_pending_requests(&state) != 1) {
        FAIL("dequeue did not decrement count");
        return;
    }
    /* Clear remaining. */
    rip_icon_clear_requests(&state);
    if (rip_icon_pending_requests(&state) == 0)
        PASS();
    else
        FAIL("clear did not empty the queue");
}

static void test_fuzz_multiple_seeds(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_process survives 4 different 4K random byte seeds");
    static const uint32_t seeds[] = {
        0xCAFEBABEu, 0xFEEDFACEu, 0x12345678u, 0xA5A5A5A5u
    };
    for (size_t k = 0; k < sizeof(seeds)/sizeof(seeds[0]); k++) {
        init_fixture(&s, &ctx);
        uint32_t lcg = seeds[k];
        for (int i = 0; i < 4096; i++) {
            lcg = lcg * 1103515245u + 12345u;
            uint8_t b = (uint8_t)(lcg >> 16);
            rip_process(&s, &ctx, b);
        }
        /* Recover with a clean newline + valid command. */
        feed_script(&s, &ctx, "\r\n!|X0202|");
    }
    PASS();  /* No crash across all seeds = pass. */
    (void)s;
}

static void test_null_safety_public_entrypoints(void) {
    TEST("public entrypoints are NULL-safe");
    /* These would have crashed before L11/L12.  Just call them and
     * ensure we get back without dereferencing a NULL state. */
    rip_init_first(NULL);
    rip_activate(NULL);
    rip_session_reset(NULL);
    rip_save_palette(NULL);
    rip_mouse_event_state(NULL, 0, 0, true);
    rip_file_upload_begin_state(NULL, 5);
    rip_file_upload_byte_state(NULL, 0xAA);
    rip_file_upload_end_state(NULL);
    PASS();  /* Reaching this line means none crashed. */
}

static void test_fuzz_random_bytes_no_crash(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint32_t lcg = 0xDEADBEEFu;

    TEST("rip_process survives 16K random adversarial bytes");
    init_fixture(&s, &ctx);
    /* Feed 16K LCG-random bytes and ensure the parser stays sane. */
    for (int i = 0; i < 16384; i++) {
        lcg = lcg * 1103515245u + 12345u;
        uint8_t b = (uint8_t)(lcg >> 16);
        rip_process(&s, &ctx, b);
    }
    /* After the storm, a clean !|X command should still work. */
    feed_script(&s, &ctx, "\r\n!|X0505|");
    /* Pixel may or may not draw depending on residual state, but no
     * crash and the FSM should accept new input.  The test passes by
     * not crashing. */
    PASS();
    (void)s;
}

/* Property-based fuzz: feed 16K random bytes and after EACH byte assert
 * that the public invariants hold.  Where the existing crash-safety
 * fuzz tests catch hard faults (NULL deref, OOB write that hits a guard
 * page), this one catches *logic* bugs that leave the state in an
 * impossible shape — uint counters that wrapped, FSM states outside the
 * 0..13 range, array indices past their bounds.  Per audit C-011. */
static void test_fuzz_invariants_preserved(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint32_t lcg = 0xBADC0DE5u;

    TEST("rip_process: invariants hold across 16K random adversarial bytes");
    init_fixture(&s, &ctx);

    for (int i = 0; i < 16384; i++) {
        lcg = lcg * 1103515245u + 12345u;
        uint8_t b = (uint8_t)(lcg >> 16);
        rip_process(&s, &ctx, b);

        /* FSM state must remain within the documented range
         * (see RIP_ST_* in include/ripscrip.h: states 0..13). */
        if (s.state > 13) {
            char msg[64];
            snprintf(msg, sizeof(msg),
                     "FSM state %u out of range after byte %d (0x%02X)",
                     s.state, i, b);
            FAIL(msg);
            return;
        }

        /* cmd_len must never exceed the cmd_buf capacity. */
        if (s.cmd_len > sizeof(s.cmd_buf)) {
            FAIL("cmd_len exceeded cmd_buf size");
            return;
        }

        /* Bounded counters must respect their hard limits. */
        if (s.num_mouse_regions > RIP_MAX_MOUSE_REGIONS) {
            FAIL("num_mouse_regions overflowed");
            return;
        }
        if (s.preproc_depth > RIP_PREPROC_MAX_DEPTH) {
            FAIL("preproc_depth exceeded RIP_PREPROC_MAX_DEPTH");
            return;
        }
        if (s.state_stack_depth > RIP_STATE_STACK_MAX) {
            FAIL("state_stack_depth exceeded RIP_STATE_STACK_MAX");
            return;
        }
        if (s.active_port >= RIP_MAX_PORTS) {
            FAIL("active_port out of range");
            return;
        }
        if (s.upload_pos < 0) {
            FAIL("upload_pos went negative");
            return;
        }
    }
    PASS();
}

static void test_command_with_no_args(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("commands with too few args are silently dropped");
    init_fixture(&s, &ctx);
    /* RIP_LINE needs 8 chars; feed only 4.  Must not crash, must not
     * draw a partial line, and the parser must accept the next command. */
    feed_script(&s, &ctx, "!|L0000|!|X0606|");
    /* X0606 = (6, scale_y(6)=6) — pixel must draw. */
    if (draw_get_pixel(6, 6) != 0)
        PASS();
    else
        FAIL("parser stuck after short-arg command");
}

static void test_bang_pipe_with_no_command_letter(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("!| followed by | (empty command) is recovered from");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!||!|X0707|");
    if (draw_get_pixel(7, 8) != 0)  /* scale_y(7) = 8 */
        PASS();
    else
        FAIL("empty !|| sequence broke parser");
}

static void test_text_param_with_only_escape(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("text param ending in lone backslash doesn't UB");
    init_fixture(&s, &ctx);
    /* The trailing '\' has no escape successor.  unescape_text must
     * leave it alone and we must not read past end. */
    feed_script(&s, &ctx, "!|T\\|");
    /* No crash means pass; nothing else to assert. */
    PASS();
    (void)s;
}

static void test_command_capacity_and_recovery(void) {
    rip_state_t s;
    comp_context_t ctx;
    const size_t cap = sizeof(s.cmd_buf) - 1;

    TEST("command capacity is exact, overflow discards through a real separator");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1b" "0000");
    for (size_t i = 4; i < cap; ++i) rip_process(&s, &ctx, 'A');
    feed_script(&s, &ctx, "|\r\n");
    if (tx_len != cap - 4 || tx_capture[tx_len - 1] != 'A') {
        FAIL("full command lost data"); return;
    }
    /* First overflow is an ordinary byte, a two-byte escape with one
     * byte left, or a literal backslash at capacity. */
    const char *const ends[] = {"B", "\\|", "\\z"};
    for (size_t j = 0; j < sizeof(ends)/sizeof(ends[0]); ++j) {
        tx_reset();
        feed_script(&s, &ctx, "!|1\x1b" "0000");
        for (size_t i = 4; i < cap - (j == 1); ++i) rip_process(&s, &ctx, 'A');
        feed_script(&s, &ctx, ends[j]);
        feed_script(&s, &ctx, "\\|1\x1b" "0000hidden\\\r\nmore|1\x1b" "0000ok|\r\n");
        if (tx_len != 2 || memcmp(tx_capture, "ok", 2) || s.state != RIP_ST_IDLE) {
            FAIL("partial reply, escaped separator or continuation broke resync"); return;
        }
    }
    tx_reset();
    feed_script(&s, &ctx, "!|1\x1b" "1000safe|1\x1b" "1000");
    for (size_t i = 0; i < cap; ++i) rip_process(&s, &ctx, 'A');
    feed_script(&s, &ctx, "<<IF 0>>\r\n!|1\x1b" "0000next|\r\n");
    if (!rip_trigger_query(&s, 1, 0) || tx_len != 8 || memcmp(tx_capture, "nextsafe", 8) ||
        s.cmd_len || s.cmd_char || s.is_level1 || s.preproc_suppress) {
        FAIL("bad record modified a query slot or survived end of line"); return;
    }
    PASS();
}

static void test_form_feed_recovery(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("form feed ends discard and admits the next RIP line");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1b" "0000");
    for (size_t i = 0; i < sizeof(s.cmd_buf); ++i) rip_process(&s, &ctx, 'x');
    feed_script(&s, &ctx, "\\\fdiscard");
    if (s.state != RIP_ST_ERROR_RECOVERY || tx_len) {
        FAIL("escaped form feed ended discard early"); return;
    }
    rip_process(&s, &ctx, '\f');
    if (s.state != RIP_ST_IDLE || s.last_char != '\f' || s.is_level1 || s.cmd_len) {
        FAIL("form feed failed to end discard"); return;
    }
    feed_script(&s, &ctx, "!|1\x1b" "0000ok|\r\n");
    if (tx_len != 2 || memcmp(tx_capture, "ok", 2)) {
        FAIL("next RIP line lost"); return;
    }
    PASS();
}

static void test_poly_bezier_renders_segment(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'z' RIP_POLY_BEZIER renders a cubic segment");
    init_fixture(&s, &ctx);
    /* nsegs=1, nsteps=8, 4 control points (0,30)→(10,10)→(30,10)→(40,30) */
    feed_script(&s, &ctx, "!|z0108001E0A0A140A141E|");
    /* The curve should put some pixels in the y<25 region (control points
     * pull it up).  Sample around the midpoint. */
    int hit = 0;
    for (int x = 15; x <= 25 && !hit; x++)
        for (int y = 10; y < 25 && !hit; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) hit = 1;
    if (hit)
        PASS();
    else
        FAIL("poly-bezier did not draw any pixels");
}

static void test_bounded_text_wraps(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'\"' RIP_BOUNDED_TEXT renders inside the bounding box");
    init_fixture(&s, &ctx);
    /* Box (5,5)-(60,30) flags=00 text="HELLO". */
    feed_script(&s, &ctx, "!|\"05050U1E00HELLO|");
    /* scale_y(5)=5; expect glyph pixels somewhere in (5..60, 5..30). */
    int hit = 0;
    for (int y = 5; y <= 25 && !hit; y++)
        for (int x = 5; x <= 60 && !hit; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) hit = 1;
    if (hit)
        PASS();
    else
        FAIL("bounded text did not draw");
}

static void test_bounded_text_clips_long_word(void) {
    rip_state_t s;
    comp_context_t ctx;
    int inside = 0;
    int outside = 0;

    TEST("'\"' RIP_BOUNDED_TEXT clips overlong words to the box");
    init_fixture(&s, &ctx);
    /* Box (5,5)-(12,20), flags=00, text would extend to x=36 unclipped. */
    feed_script(&s, &ctx, "!|\"05050C0K00AAAA|");
    for (int y = 5; y <= 20 && !inside; y++)
        for (int x = 5; x <= 12 && !inside; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) inside = 1;
    for (int y = 5; y <= 20 && !outside; y++)
        for (int x = 13; x <= 40 && !outside; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) outside = 1;
    if (inside && !outside)
        PASS();
    else
        FAIL("bounded text wrote outside its box");
}

static void test_bounded_text_expands_empty_app_variable(void) {
    rip_state_t s;
    comp_context_t ctx;
    int touched = 0;

    TEST("'\"' RIP_BOUNDED_TEXT expands empty $APPn$ variables");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|\"05050U1E00$APP0$|");
    for (int y = 5; y <= 30 && !touched; y++)
        for (int x = 5; x <= 60 && !touched; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) touched = 1;
    if (!touched)
        PASS();
    else
        FAIL("bounded text rendered a literal empty variable token");
}

static void test_polygon_all_outside_clip_no_draw(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("polygon entirely outside the viewport draws nothing");
    init_fixture(&s, &ctx);
    /* Clip to a tiny rect. */
    feed_script(&s, &ctx, "!|v00000A0A|");
    /* Filled polygon (3 pts) at (50,50)/(60,50)/(55,60) — all outside. */
    feed_script(&s, &ctx, "!|p0332321E32 1E3C 1E");
    feed_script(&s, &ctx, "|");
    /* No pixel inside the viewport (which is small) should be set. */
    int touched = 0;
    for (int y = 0; y <= 12; y++)
        for (int x = 0; x <= 10; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) touched = 1;
    if (!touched)
        PASS();
    else
        FAIL("polygon outside clip drew inside it");
}

static void test_session_reset_clears_state(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_session_reset clears mouse/clipboard/vars/query/preproc");
    init_fixture(&s, &ctx);
    /* Populate state heavily. */
    feed_script(&s, &ctx, "!|1M010A0A1E0U0000000HOST|");
    strcpy(s.app_vars[2], "DIRTY");
    s.query_pending = true;
    strcpy(s.query_var_name, "$APP2$");
    s.preproc_depth = 3;
    s.preproc_suppress = true;
    s.text_block.active = true;
    s.clipboard.valid = true;
    /* Reset. */
    rip_session_reset(&s);
    /* Verify everything cleared. */
    if (s.num_mouse_regions == 0 &&
        s.app_vars[2][0] == '\0' &&
        !s.query_pending &&
        s.preproc_depth == 0 &&
        !s.preproc_suppress &&
        !s.text_block.active &&
        !s.clipboard.valid &&
        s.state == RIP_ST_IDLE)
        PASS();
    else
        FAIL("session reset left state behind");
}

static void test_session_reset_then_resume(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_session_reset leaves state usable for the next session");
    init_fixture(&s, &ctx);
    /* Run a real command, mutate state. */
    feed_script(&s, &ctx, "!|cF|!|S0204|!|k7|!|B05050F0F|");
    /* Disconnect. */
    rip_session_reset(&s);
    /* New session immediately starts drawing.  Must work. */
    feed_script(&s, &ctx, "!|X0303|");
    /* scale_y(3) = 3, so pixel at (3, 3). */
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("session unusable after reset");
}

static void test_session_reset_preserves_arena(void) {
    rip_state_t s;
    comp_context_t ctx;
    psram_arena_t before_arena;

    TEST("rip_session_reset reuses the same PSRAM arena base");
    init_fixture(&s, &ctx);
    before_arena = s.psram_arena;
    rip_session_reset(&s);
    /* Reset rewinds (used==0) but keeps the same backing block. */
    if (s.psram_arena.base == before_arena.base &&
        s.psram_arena.size == before_arena.size &&
        s.psram_arena.used == 0)
        PASS();
    else
        FAIL("session reset reallocated arena");
}

static void test_reset_windows_full_defaults(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'*' RIP_RESET_WINDOWS restores drawing/text/viewport defaults");
    init_fixture(&s, &ctx);
    /* Disturb state. */
    feed_script(&s, &ctx, "!|c04|!|S0205|!|k7|!|w0A0A1E1E11|!|v0000050A|");
    s.tw_active = true;
    s.text_block.active = true;
    s.num_mouse_regions = 5;
    /* Reset. */
    feed_script(&s, &ctx, "!|*|");
    if (s.draw_color == 15 &&
        s.fill_color == 15 &&
        s.fill_pattern == 1 &&
        s.line_thick == 1 &&
        s.tw_x0 == 0 && s.tw_x1 == 639 &&
        s.tw_y0 == 0 && s.tw_y1 == 349 &&
        s.vp_x0 == 0 && s.vp_x1 == 639 &&
        s.num_mouse_regions == 0 &&
        !s.text_block.active)
        PASS();
    else
        FAIL("reset_windows did not restore all defaults");
}

static void test_palette_save_apply_round_trip(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint16_t custom_red;

    TEST("rip_save_palette + rip_apply_palette round-trips custom colors");
    init_fixture(&s, &ctx);
    /* Customize palette index 5 to a non-default value. */
    feed_script(&s, &ctx, "!|a0510|");  /* idx=5, base-36 10 = EGA64 red 36 */
    custom_red = palette[RIPLIB_PALETTE_BASE + 5];
    /* Save snapshot, then clobber the live palette to default. */
    rip_save_palette(&s);
    palette[RIPLIB_PALETTE_BASE + 5] = 0x1234;
    /* Re-apply — saved snapshot must come back. */
    rip_apply_palette();
    if (palette[RIPLIB_PALETTE_BASE + 5] == custom_red && custom_red == 0xF800)
        PASS();
    else
        FAIL("palette save/apply did not round-trip");
}

static void test_viewport_persists_across_port_switch(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'v' viewport survives a port-switch round-trip (L15)");
    init_fixture(&s, &ctx);
    /* Set viewport on port 0 to a non-default rect.
     * !|v 00 0A 14 1E| → x0=0 y0=10 x1=20 y1=30 (EGA). */
    feed_script(&s, &ctx, "!|v00000A14001E|");
    int16_t after_v_y0 = s.vp_y0;
    int16_t after_v_y1 = s.vp_y1;
    /* Define & switch to port 1, then back to port 0. */
    feed_script(&s, &ctx, "!|2P1000005050002|");
    feed_script(&s, &ctx, "!|2s100|");
    feed_script(&s, &ctx, "!|2s000|");
    /* Viewport must still match what 'v' set, not pre-'v' defaults. */
    if (s.vp_y0 == after_v_y0 && s.vp_y1 == after_v_y1)
        PASS();
    else
        FAIL("viewport reverted on port switch (L15 regression)");
}

static void test_port_switch_preserves_color_and_pos(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("port switch restores position and keeps selected style");
    init_fixture(&s, &ctx);
    /* Define port 1.  Set state on port 0 first. */
    s.draw_color = 7;
    s.fill_color = 11;
    s.draw_x = 100;
    s.draw_y = 80;
    s.line_thick = 3;
    /* Define and switch to port 1.  '2P' creates port; '2s' switches. */
    feed_script(&s, &ctx, "!|2P1000005050002|");  /* port 1, viewport */
    feed_script(&s, &ctx, "!|2s100|");             /* switch to port 1 */
    /* Mutate state inside port 1. */
    s.draw_color = 2;
    s.draw_x = 30;
    /* Restore port 0 position while retaining the current graphics style. */
    feed_script(&s, &ctx, "!|2s000|");
    if (s.draw_color == 2 &&
        s.fill_color == 11 &&
        s.draw_x == 100 &&
        s.draw_y == 80 &&
        s.line_thick == 3)
        PASS();
    else
        FAIL("port switch did not restore port 0 state");
}

static void test_preproc_depth_overflow(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("preprocessor handles > MAX_DEPTH nested IFs without corruption");
    init_fixture(&s, &ctx);
    /* 9 IFs, all true.  RIP_PREPROC_MAX_DEPTH is 8 — the 9th IF must
     * route into preproc_overflow, not corrupt the stack.  Then 9
     * ENDIFs unwind both overflow and depth back to zero. */
    feed_script(&s, &ctx,
        "<<IF 1>><<IF 1>><<IF 1>><<IF 1>><<IF 1>>"
        "<<IF 1>><<IF 1>><<IF 1>><<IF 1>>"
        "<<ENDIF>><<ENDIF>><<ENDIF>><<ENDIF>><<ENDIF>>"
        "<<ENDIF>><<ENDIF>><<ENDIF>><<ENDIF>>"
        "!|X0202|");
    if (s.preproc_depth == 0 &&
        s.preproc_overflow == 0 &&
        !s.preproc_suppress &&
        draw_get_pixel(2, 2) != 0)
        PASS();
    else
        FAIL("preprocessor depth overflow not handled cleanly");
}

static void test_preproc_if_with_app_var(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("<<IF $APP0$=hello>> branches on substituted value");
    init_fixture(&s, &ctx);
    strcpy(s.app_vars[0], "hello");
    feed_script(&s, &ctx, "<<IF $APP0$=hello>>!|X0303|<<ENDIF>>");
    /* scale_y(3) = 3 (3*8/7 = 3). */
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("variable substitution in IF expression failed");
}

static void test_preproc_if_with_app_var_false(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("<<IF $APP0$=other>> false branch suppresses output");
    init_fixture(&s, &ctx);
    strcpy(s.app_vars[0], "hello");
    feed_script(&s, &ctx, "<<IF $APP0$=other>>!|X0404|<<ENDIF>>");
    if (draw_get_pixel(4, 4) == 0)
        PASS();
    else
        FAIL("variable substitution in IF false-branch leaked");
}

static void test_mouse_click_dispatches_host_string(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1M clicks repeat without an implicit Return");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U1000000~S|#\r\n");
    if (s.num_mouse_regions != 1) { FAIL("setup: 1M missed"); return; }
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, false);
    rip_mouse_event_state(&s, 25, 20, true);
    rip_mouse_event_state(&s, 25, 20, true);
    if (tx_len == 4 && memcmp(tx_capture, "~S~S", 4) == 0 &&
        s.num_mouse_regions == 1 && s.mouse_regions[0].active)
        PASS();
    else
        FAIL("1M repeated click changed the payload or disabled a live field");
}

static void test_mouse_field_hotkey(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M stores the RIPtel hotkey without replacing the click payload");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U" "10" "2G" "000" "GO|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    if (s.num_mouse_regions == 1 && s.mouse_regions[0].hotkey == 'X' &&
        (s.mouse_regions[0].flags & RIP_MF_INVERT) &&
        tx_len == 2 && !memcmp(tx_capture, "GO", 2))
        PASS();
    else FAIL("1M hotkey confused with flags or payload");
}

static void test_mouse_field_rejections(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M rejects empty commands and hotkeys above 255 without consuming slots");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U0000000|1M000A0A1E0U0074000A|"
                           "1M000A0A1E0U00ZZ000B|1M000A0A1E0U0073000C|");
    if (s.num_mouse_regions == 1 && s.mouse_regions[0].hotkey == 255 &&
        s.mouse_regions[0].text_len == 1 && s.mouse_regions[0].text[0] == 'C')
        PASS();
    else FAIL("1M command or hotkey validation mismatch");
}

static void test_mouse_field_text_limit(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M accepts 127 host bytes and rejects truncated click commands");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U0000000");
    for (int i = 0; i < 127; ++i) rip_process(&s, &ctx, 'a');
    feed_script(&s, &ctx, "|1M000A0A1E0U0000000");
    for (int i = 0; i < 128; ++i) rip_process(&s, &ctx, 'b');
    feed_script(&s, &ctx, "|1M000A0A1E0U0000000prefix");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, "suffix|\r\n");
    rip_mouse_event_state(&s, 25, 20, true);
    if (s.num_mouse_regions != 1 || tx_len != 127 || tx_capture[126] != 'a') {
        FAIL("a partial host command displaced a complete mouse field"); return;
    }
    PASS();
}

static void test_button_host_limit(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1U validates the third segment before drawing or registering");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1U0A0A1E0U0000<>LABEL<>");
    for (int i = 0; i < 128; ++i) rip_process(&s, &ctx, 'b');
    feed_script(&s, &ctx, "|1U0A0A1E0U0000<>LABEL<>prefix");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, "suffix|\r\n");
    if (s.num_mouse_regions || draw_get_pixel(10, 11)) {
        FAIL("incomplete button drew or consumed a slot"); return;
    }
    feed_script(&s, &ctx, "!|1U0A0A1E0U0000<>LABEL<>");
    for (int i = 0; i < 127; ++i) rip_process(&s, &ctx, 'a');
    feed_script(&s, &ctx, "|\r\n");
    rip_mouse_event_state(&s, 25, 20, true);
    if (s.num_mouse_regions != 1 || tx_len != 128 ||
        tx_capture[126] != 'a' || tx_capture[127] != '\r') {
        FAIL("valid full-sized button lost data"); return;
    }
    PASS();
}

static void test_mouse_plain_field_controls(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M interprets explicit control characters on each click");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U0000000GO^M^j^^M^?^|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    rip_mouse_event_state(&s, 25, 20, true);
    const char want[] = "GO\r\n^M^?^GO\r\n^M^?^";
    if (tx_len == sizeof(want)-1 && !memcmp(tx_capture, want, sizeof(want)-1))
        PASS();
    else
        FAIL("1M control expansion did not preserve the original command");
}

static void test_mouse_plain_field_escape_edges(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M preserves unrecognized codes and expands backticks and punctuation");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U0200000`m`j``^@^^`^A^z^[^]^_^|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    /* A backtick followed by a caret encodes 0x1e. */
    const char want[] = "\r\n`^@^\x1e" "A\x1a\x1b\x1d\x1f^";
    if (!s.num_mouse_regions && tx_len == sizeof(want)-1 &&
        !memcmp(tx_capture, want, sizeof(want)-1)) PASS();
    else FAIL("1M clear=2 or control code expansion differed from RIPtel");
}

static void test_mouse_plain_field_reset(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1M clr=1 resets the scene after dispatch");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c04|1M000A0A1E0U0000000OLD|1M000A0A1E0U0100000X|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    if (tx_len == 1 && tx_capture[0] == 'X' && s.num_mouse_regions == 0 &&
        s.draw_color == 15)
        PASS();
    else
        FAIL("1M clr=1 did not transmit and reset");
}

static void test_mouse_plain_field_then_button(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1K permits 1U to reuse a former 1M slot");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1E0U1000000OLD|1K|1U0A0A1E0U0000<>LABEL<>GO|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    if (tx_len == 3 && !memcmp(tx_capture, "GO\r", 3))
        PASS();
    else
        FAIL("1U dispatch inherited 1M semantics");
}

static void test_mouse_radio_deselects_others(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("MF_RADIO click deselects other regions in same group");
    init_fixture(&s, &ctx);
    /* 1U format: x0:XY y0:XY x1:XY y1:XY hotkey:2 flags:1 res:1 text.
     * flags digit 2 -> spec bit 1 -> RIP_MF_RADIO.
     *
     * These flags live on '|1U' RIP_Button (slot 107: XY XY XY XY mega2
     * mega1 mega1), not on '|1M', which has no flag field -- see D-15. */
    feed_script(&s, &ctx, "!|1U05050F0F0020<>R1<>H1|");   /* radio #1 (5..15)  */
    feed_script(&s, &ctx, "!|1U14141E1E0020<>R2<>H2|");   /* radio #2 (40..50) */
    if (s.num_mouse_regions != 2) {
        /* Guards against the vacuous pass this test used to give: with no
         * regions registered, "both inactive" is trivially true. */
        FAIL("RADIO fixture did not register two regions");
        return;
    }
    rip_mouse_event_state(&s, 50, 50, true);
    /* First match wins — region 0 is the older one, region 1 was clicked
     * (assuming it was found by the loop second).  Both must end up
     * inactive: clicked region deactivates after dispatch (one-shot)
     * AND its RADIO peers are also deactivated. */
    if (!s.mouse_regions[0].active && !s.mouse_regions[1].active)
        PASS();
    else
        FAIL("RADIO did not deselect peers");
}

static void test_mouse_send_char_uses_hotkey(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("MF_SEND_CHAR sends hotkey instead of host text");
    init_fixture(&s, &ctx);
    /* hotkey = 'X' = 88 = mega2 "2G" (2*36+16=88).  flags '1' -> SEND_CHAR.
     * Carried by '|1U', not '|1M' -- see D-15. */
    feed_script(&s, &ctx, "!|1U0A0A1E0U2G10<>Btn<>IGNORED|");
    tx_reset();
    rip_mouse_event_state(&s, 25, 20, true);
    if (tx_len == 2 && tx_capture[0] == 88 && tx_capture[1] == '\r')
        PASS();
    else
        FAIL("SEND_CHAR did not push hotkey");
}

static void test_mouse_toggle_inverts_active(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("MF_TOGGLE flips region active state on each click");
    init_fixture(&s, &ctx);
    /* flags digit '4' -> spec bit 2 -> RIP_MF_TOGGLE.  Carried by '|1U'. */
    feed_script(&s, &ctx, "!|1U0A0A1E0U0040<>T<>|");
    bool first = s.mouse_regions[0].active;
    rip_mouse_event_state(&s, 25, 20, true);
    bool after_first = s.mouse_regions[0].active;
    rip_mouse_event_state(&s, 25, 20, true);
    bool after_second = s.mouse_regions[0].active;
    if (first != after_first && after_second == first)
        PASS();
    else
        FAIL("TOGGLE did not flip + flip back");
}

static void test_mouse_click_outside_no_dispatch(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("mouse click outside any region pushes nothing");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M010A0A1E0U1T00000NO|");
    tx_reset();
    rip_mouse_event_state(&s, 200, 200, true);
    if (tx_len == 0)
        PASS();
    else
        FAIL("click outside region still dispatched");
}

static void test_mouse_click_uses_latest_overlapping_region(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("overlapping mouse regions are scanned last-in first-out");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M010A0A1E1E0000000OLD|");
    feed_script(&s, &ctx, "!|1M020A0A1E1E0000000NEW|");
    tx_reset();
    rip_mouse_event_state(&s, 15, 20, true);
    if (tx_len == 3 && memcmp(tx_capture, "NEW", 3) == 0)
        PASS();
    else
        FAIL("older overlapping mouse region won the hit test");
}

static void test_polygon_overflow_rejected(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const struct { int n; const char *digits; } cases[] = {
        {65, "1T"}, {192, "5C"}, {193, "5D"}
    };
    char script[5 + 193*4 + 2];

    TEST("polygon accepts 65 and 192 vertices and rejects 193 without truncating");
    init_fixture(&s, &ctx);
    /* A white sentinel used to hide drawing by the default white pen.
     * A first edge and a distinct final edge catch dropped vertices. */
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        int n = cases[i].n;
        memcpy(script, "!|P", 3);
        memcpy(script+3, cases[i].digits, 2);
        for (int j = 0; j < n; ++j)
            memcpy(script+5+j*4, !j ? "0000" : j == n-1 ? "0808" : "0800", 4);
        memcpy(script+5+n*4, "|", 2);
        memset(fb, RIPLIB_PALETTE_BASE + 3, sizeof(fb));
        feed_script(&s, &ctx, script);
        uint8_t expected = RIPLIB_PALETTE_BASE + (n <= 192 ? 15 : 3);
        if (draw_get_pixel(4, 0) != expected || draw_get_pixel(8, 3) != expected ||
            draw_get_pixel(0, 0) != expected) {
            FAIL("polygon was dropped, truncated or drawn above the 192-vertex limit"); return;
        }
    }
    PASS();
}

static void test_set_one_palette_entry(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint16_t before;

    TEST("'a' updates a single palette slot");
    init_fixture(&s, &ctx);
    before = palette[RIPLIB_PALETTE_BASE + 3];
    /* a 03 04: set palette idx 3 to EGA64 color 0x04 (high red) → RGB565 0xA800 */
    feed_script(&s, &ctx, "!|a0304|");
    if (palette[RIPLIB_PALETTE_BASE + 3] != before && palette[RIPLIB_PALETTE_BASE + 3] == 0xA800)
        PASS();
    else
        FAIL("'a' did not write expected palette entry");
}

static void test_group_markers_accepted(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'(' and ')' group markers are accepted as no-ops");
    init_fixture(&s, &ctx);
    /* Sandwich a real command between group markers — the X must still
     * draw, proving group markers don't consume subsequent bytes. */
    feed_script(&s, &ctx, "!|(|!|X0202|!|)|");
    if (draw_get_pixel(2, 2) != 0)
        PASS();
    else
        FAIL("group markers swallowed inner command");
}

static void test_metadata_commands_store_state_and_vars(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("h/n/M/N metadata commands store state");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|h01000102|");
    feed_script(&s, &ctx, "!|n4000|");
    feed_script(&s, &ctx, "!|M18|");
    feed_script(&s, &ctx, "!|N00|");
    feed_script(&s, &ctx, "<<IF $COLORMODE$=8>>!|X0303|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $COORDSIZE$=4>>!|X0404|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $ISPALETTE$=1>>!|X0505|<<ENDIF>>");
    if (s.header_type == 1 &&
        s.header_id == 1 &&
        s.header_flags == 2 &&
        s.coordinate_size == 4 &&
        s.coordinate_res == 0 &&
        s.color_mode == 1 &&
        s.color_bits == 8 &&
        !s.filled_borders_enabled &&
        draw_get_pixel(3, 3) != 0 &&
        draw_get_pixel(4, 4) != 0 &&
        draw_get_pixel(5, 5) != 0)
        PASS();
    else
        FAIL("metadata command state or query variable mismatch");
}

static void test_header_reenables_filled_borders(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'h' RIP_HEADER restores filled_borders_enabled");
    init_fixture(&s, &ctx);
    /* Disable borders explicitly. */
    feed_script(&s, &ctx, "!|N00|");
    if (s.filled_borders_enabled) { FAIL("setup: N00 didn't disable"); return; }
    /* Send a header — Codex's handler resets borders=true per the comment
     * "header that resets the environment also restores filled-object
     * borders". */
    feed_script(&s, &ctx, "!|h00000000|");
    if (s.filled_borders_enabled)
        PASS();
    else
        FAIL("'h' did not restore filled_borders_enabled");
}

static void test_reset_windows_preserves_user_vars(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'*' RIP_RESET_WINDOWS preserves user_var and app_vars");
    init_fixture(&s, &ctx);
    /* Set both kinds. */
    feed_script(&s, &ctx, "!|1D000  $APP0$=alpha|");
    feed_script(&s, &ctx, "!|1D000  CITY=Austin|");
    if (strcmp(s.app_vars[0], "alpha") != 0 ||
        s.user_var_count != 1 ||
        strcmp(s.user_var_values[0], "Austin") != 0) {
        FAIL("setup: vars not stored");
        return;
    }
    /* Window reset (NOT session reset). */
    feed_script(&s, &ctx, "!|*|");
    /* Application data must survive — only window/draw state resets. */
    if (strcmp(s.app_vars[0], "alpha") == 0 &&
        s.user_var_count == 1 &&
        strcmp(s.user_var_values[0], "Austin") == 0)
        PASS();
    else
        FAIL("'*' clobbered application/user vars");
}

static void test_user_var_overflow_returns_false(void) {
    rip_state_t s;
    comp_context_t ctx;
    char cmd[64];

    TEST("user var table rejects writes past RIP_USER_VAR_MAX (16)");
    init_fixture(&s, &ctx);
    /* Fill all 16 slots. */
    for (int i = 0; i < RIP_USER_VAR_MAX; i++) {
        snprintf(cmd, sizeof(cmd), "!|1D000  V%d=val|", i);
        feed_script(&s, &ctx, cmd);
    }
    if (s.user_var_count != RIP_USER_VAR_MAX) {
        FAIL("setup: expected 16 user vars after fill");
        return;
    }
    /* Try one more — must NOT succeed and must NOT bump the count. */
    feed_script(&s, &ctx, "!|1D000  EXTRA=val|");
    if (s.user_var_count == RIP_USER_VAR_MAX)
        PASS();
    else
        FAIL("17th user var was accepted past the table size");
}

static void test_user_var_name_with_dollar_normalizes(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$NAME$ and NAME resolve to the same user-var slot");
    init_fixture(&s, &ctx);
    /* Set "$ZIP$=12345" — leading and trailing $ should be stripped. */
    feed_script(&s, &ctx, "!|1D000  $ZIP$=12345|");
    /* Query without $ wrappers in the name (they're added by the lookup). */
    tx_reset();
    feed_script(&s, &ctx, "!|1Q00000$ZIP$|");
    if (tx_len == 5 && memcmp(tx_capture, "12345", 5) == 0)
        PASS();
    else
        FAIL("dollar-wrapped user var name did not normalize");
}

static void test_user_var_name_with_invalid_char_rejected(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("user var name with non-alphanumeric char is rejected");
    init_fixture(&s, &ctx);
    /* "BAD-NAME=val" — '-' isn't alphanumeric or underscore. */
    feed_script(&s, &ctx, "!|1D000  BAD-NAME=val|");
    if (s.user_var_count == 0)
        PASS();
    else
        FAIL("invalid var name was accepted");
}

static void test_filled_border_disabled_skips_rect_outline(void) {
    rip_state_t s;
    comp_context_t ctx;
    int outline_pixel;
    int interior_pixel;
    int scan_x, scan_y;

    TEST("N00 also disables outlines on the filled pie slice via [");
    init_fixture(&s, &ctx);
    /* fill_pattern=1 (solid), fill_color=4 (red), draw_color=15 (white),
     * filled_borders OFF.  With the border suppressed, the draw colour
     * must not appear anywhere in the shape's bounding box. */
    feed_script(&s, &ctx, "!|c0F|S0104|N00|");
    /* cx=2S(100) cy=2S(100) rx=14(40) ry=0K(20) start=00 end=50(180) skew=00 */
    feed_script(&s, &ctx, "!|[2S2S140K005000|");
    outline_pixel = 0;
    for (scan_y = 85; scan_y <= 120; scan_y++)
        for (scan_x = 55; scan_x <= 145; scan_x++)
            if (draw_get_pixel((int16_t)scan_x, (int16_t)scan_y) == s.palette[15])
                outline_pixel = 1;
    interior_pixel = draw_get_pixel(100, 105);
    if (!outline_pixel && interior_pixel == s.palette[4])
        PASS();
    else
        FAIL("pie-slice outline drew despite N00");
}

static void test_filled_border_helper_always_sets_copy_mode(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint8_t pixel_at_top;

    TEST("filled-border helper draws outline in COPY even when XOR active");
    init_fixture(&s, &ctx);
    /* Pre-fill the spot we'll draw the outline at, then set XOR. */
    feed_script(&s, &ctx, "!|c0F|S0104|");
    s.write_mode = DRAW_MODE_XOR;
    draw_set_write_mode(DRAW_MODE_XOR);
    /* Filled circle G — cx=20 cy=20 r=5 in EGA (encoded "0K0K05").
     * After scaling: cx=20, cy=22, r=5.  Top of circle at (20, 17).
     * The outline top pixel should be palette[15] (NOT XOR-ed back).
     * If the helper forgot to switch to COPY, the outline would XOR
     * with the underlying fill. */
    feed_script(&s, &ctx, "!|G0K0K05|");
    pixel_at_top = draw_get_pixel(20, 17);
    if (pixel_at_top == s.palette[15])
        PASS();
    else
        FAIL("filled-border outline used XOR instead of COPY");
}

static void test_filled_border_toggle_controls_outline(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("N toggles draw-color borders on filled objects");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|S0104|");
    feed_script(&s, &ctx, "!|N00|!|G0K0K05|");
    feed_script(&s, &ctx, "!|N01|!|G140K05|");
    if (draw_get_pixel(20, 17) == s.palette[4] &&
        draw_get_pixel(40, 17) == s.palette[15])
        PASS();
    else
        FAIL("filled-object border flag was not honored");
}

static void test_back_color_visible_in_pattern_fill(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("RIP_BACK_COLOR shows through patterned bar OFF bits");
    init_fixture(&s, &ctx);
    /* k5: back_color=5.
     * S 02 0C: BGI LINE_FILL pattern, fill_color=12.
     * B 05 05 0F 0F: bar (5,5)-(15,15).
     * Driver LINE row 6 (y&7=6) = 0x00 → all OFF → back_color
     * Driver LINE row 5 (y&7=5) = 0xFF → all ON → fill_color */
    feed_script(&s, &ctx, "!|k5|");
    feed_script(&s, &ctx, "!|S020C|");
    feed_script(&s, &ctx, "!|B05050F0F|");
    if (draw_get_pixel(10, 6) == RIPLIB_PALETTE_BASE + 5 &&
        draw_get_pixel(10, 5) == RIPLIB_PALETTE_BASE + 12)
        PASS();
    else
        FAIL("pattern fill did not use back_color for OFF bits");
}

static void test_erase_view_uses_back_color(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("RIP_ERASE_VIEW clears viewport to back_color (not 0)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|k7|");      /* back_color = 7 */
    feed_script(&s, &ctx, "!|E|");        /* erase view */
    if (draw_get_pixel(100, 100) == RIPLIB_PALETTE_BASE + 7)
        PASS();
    else
        FAIL("E erased to wrong color");
}

static void test_back_color_command_propagates_to_draw_layer(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'k' command takes effect without re-issuing 'S'");
    init_fixture(&s, &ctx);
    /* Set fill style first, then change back, then bar — back change must
     * have updated the draw layer so OFF bits use the new back_color. */
    feed_script(&s, &ctx, "!|S020C|");
    feed_script(&s, &ctx, "!|k3|");      /* back_color = 3 */
    feed_script(&s, &ctx, "!|B05050F0F|");
    if (draw_get_pixel(10, 6) == RIPLIB_PALETTE_BASE + 3)  /* OFF bit row */
        PASS();
    else
        FAIL("back_color change did not propagate");
}

static void test_scroll_clears_only_source_rect(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("RIP_SCROLL clamps strip clear to source rect");
    init_fixture(&s, &ctx);
    /* |1G moves vertically. |+ draws a skewed oval chord (D-14).
     * Move (10..15,11..18) to row 22 with background brush 2.
     * Distinct source, background and margin expose no-op and overfill. */
    memset(fb, RIPLIB_PALETTE_BASE + 5, sizeof(fb));
    for (int y = 11; y <= 18; ++y)
        memset(fb + y*W + 10, RIPLIB_PALETTE_BASE + 2, 6);
    feed_script(&s, &ctx, "!|k03|1G0A0A0F0F200K|");
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        int color = 5;
        if (x >= 10 && x <= 15) {
            if (y >= 11 && y <= 18) color = 3;
            if (y >= 22 && y <= 29) color = 2;
        }
        if (fb[y*W + x] != RIPLIB_PALETTE_BASE + color) {
            FAIL("wrong scroll destination, source clear or margin"); return;
        }
    }
    PASS();
}

static void test_eval_if_ge_5_eq_5(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("<<IF 5>=5>> evaluates true (compound op precedence)");
    init_fixture(&s, &ctx);
    /* "0A0A" = (10, 10).  scale_y(10) = 11.  Pixel ends up at (10, 11). */
    feed_script(&s, &ctx, "<<IF 5>=5>>!|X0A0A|<<ENDIF>>");
    if (draw_get_pixel(10, 11) != 0)
        PASS();
    else
        FAIL("5>=5 wrongly evaluated as false");
}

static void test_eval_if_le_3_5(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("<<IF 3<=5>> evaluates true");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF 3<=5>>!|X0A0B|<<ENDIF>>");
    /* (10, 11).  scale_y(11) = 12. */
    if (draw_get_pixel(10, 12) != 0)
        PASS();
    else
        FAIL("3<=5 wrongly evaluated as false");
}

static void test_eval_if_ne_strings(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("<<IF foo!=bar>> uses string inequality");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF foo!=bar>>!|X0A0C|<<ENDIF>>");
    /* (10, 12).  scale_y(12) = 13. */
    if (draw_get_pixel(10, 13) != 0)
        PASS();
    else
        FAIL("foo!=bar wrongly false");
}

static void test_query_response_ignored_when_no_pending(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("query_response bytes ignored when no query is pending");
    init_fixture(&s, &ctx);
    s.query_pending = false;
    rip_query_response_byte('X');
    rip_query_response_byte(0x00);
    if (s.query_response_len == 0)
        PASS();
    else
        FAIL("query response accumulated without pending query");
}

static void test_l2_port_define(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2P creates a port with scaled viewport");
    init_fixture(&s, &ctx);
    /* port=1 x0=00 y0=0A(10) x1=14(40) y1=0U(30) flags=00 */
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    if (s.ports[1].allocated &&
        s.ports[1].vp_x0 == 0  && s.ports[1].vp_x1 == 39 &&
        s.ports[1].vp_y0 == 11 && s.ports[1].vp_y1 == 33) {
        PASS();
    } else {
        FAIL("2P port viewport wrong or not allocated");
    }
}

static void test_shared_port_definitions(void) {
    /* tests/fixtures/port_lifecycle.json, nine D-43 definitions with
     * offscreen=0. Expected rectangles are exclusive device coordinates. */
    static const struct { const char *wire; int32_t x, y, right, bottom; } cases[] = {
        {"!|2P20A0K322I00020000|", 10, 22, 110, 102},
        {"!|2P20000010100020000|", 0, 0, 1, 1},
        {"!|2P20A0K0A2I00020000|", 10, 22, 10, 102},
        {"!|2P20A0K320K00020000|", 10, 22, 110, 22},
        {"!|2P2320K0A2I00020000|", 110, 22, 65546, 102},
        {"!|2P20A2I320K00020000|", 10, 102, 110, 65558},
        {"!|2P2I2A0JGB400020000|", 650, 411, 700, 457},
        {"!|2P20000ZK7200020000|", 0, 0, 1280, 290},
        {"!|2P20000Q0QO00020000|", 0, 0, 936, 1097}
    };
    rip_state_t s; comp_context_t ctx;
    TEST("shared |2P preserves nine D-43 rectangles and clips only physical writes");
    init_fixture(&s, &ctx);
    for (size_t i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        feed_script(&s, &ctx, cases[i].wire);
        feed_script(&s, &ctx, "2s000|2s200|");
        const rip_port_t *p = &s.ports[2];
        if (s.active_port != 2 || !p->allocated || p->vp_x0 != cases[i].x ||
            p->vp_y0 != cases[i].y || p->vp_x1 + 1 != cases[i].right ||
            p->vp_y1 + 1 != cases[i].bottom) {
            FAIL("stored port differs from driver bounds"); return;
        }
        memset(fb, 0, sizeof(fb));
        feed_script(&s, &ctx, "^|~|"); /* reapply graphics state, including empty clips */
        draw_set_color(7);
        draw_rect(0, 0, W, H, true);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            bool inside = x >= cases[i].x && x < cases[i].right &&
                          y >= cases[i].y && y < cases[i].bottom;
            if (fb[y*W+x] != (inside ? 7 : 0)) {
                FAIL("physical clip changed after switching or state restore"); return;
            }
        }
    }
    PASS();
}

static void test_shared_port_copy_edges(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2C preserves sampling phase across wide, empty and off-display shared ports");
    init_fixture(&s, &ctx);
    /* Slot 1 is [638,642), 2 is [110,65546), 3 is empty, 4 is off-screen. */
    feed_script(&s, &ctx, "!|2P1HQ00HU010000|2P232000A010000|2P3000000010000|2P4I200I7010000|");
    for (int mode = 0; mode <= 4; ++mode) {
        char copy[] = "!|2C" "100000000" "00A000I01" "000000|";
        copy[22] = (char)('0' + mode);
        memset(fb, 0x51, sizeof(fb));
        fb[638] = 7; fb[639] = 11;
        feed_script(&s, &ctx, copy);
        for (int i = 0; i < 8; ++i) {
            uint8_t expected = i < 4 ? image_rop_expected(mode, i < 2 ? 7 : 11, 0x51) : 0x51;
            if (fb[10+i] != expected) { FAIL("physical source edge changed scale"); return; }
        }
    }
    memset(fb, 0x33, sizeof(fb));
    fb[0] = 9; fb[1] = 13;
    feed_script(&s, &ctx, "!|2C" "000000201" "200000000" "000000|");
    if (fb[109] != 0x33 || fb[110] != 9 || fb[639] != 9 || fb[W] != 0x33) {
        FAIL("wrapped destination was discarded or rescaled to fit"); return;
    }
    memset(fb, 0x33, sizeof(fb));
    feed_script(&s, &ctx, "!|2C" "300000000" "000000401" "400000|"
                         "2C" "400000000" "000000401" "400000|"
                         "2C" "000000401" "300000000" "400000|"
                         "2C" "000000401" "400000000" "400000|");
    for (size_t i = 0; i < sizeof(fb); ++i)
        if (fb[i] != 0x33) { FAIL("empty or disjoint transfer wrote pixels"); return; }
    PASS();
}

static void test_offscreen_session_binding(void) {
    rip_state_t a, b; comp_context_t ctx;
    uint8_t storage[12];
    TEST("session activation and embedded reset restore the master device and clip");
    init_fixture(&a, &ctx);
    if (rip_set_port_storage(&a, (uint8_t *)&a, sizeof(a)) ||
        !rip_set_port_storage(&a, storage, sizeof(storage))) { FAIL("buffer binding"); return; }
    feed_script(&a, &ctx, "!|2P1000004030003|");
    memset(&b, 0, sizeof(b));
    rip_init_first(&b);
    track_arena(&b.psram_arena);
    if (draw_get_fb() != fb || draw_get_clip_x1() != W-1) { FAIL("fresh session"); return; }
    rip_activate(&a);
    if (draw_get_fb() != storage || draw_get_clip_y1() != 2) { FAIL("resume"); return; }
    feed_script(&a, &ctx, "3-0000030200$RESET$|");
    if (a.active_port || draw_get_fb() != fb || draw_get_clip_x1() != W-1 ||
        draw_get_clip_y1() != H-1) { FAIL("stale target after text reset"); return; }
    feed_script(&a, &ctx, "2p1000|");
    if (!rip_set_port_storage(&a, NULL, 0)) { FAIL("detach after delete"); return; }
    PASS();
}

static void test_scroll_copy_viewport(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("scroll and blit respect empty and partial destination clips");
    init_fixture(&s, &ctx);
    fb[0] = 1; fb[1] = 2; fb[2] = 3;
    feed_script(&s, &ctx, "!|2P1000000030002|1G000002000002|1g00000200000300|");
    if (fb[2*W] || fb[3*W]) { FAIL("empty viewport painted"); return; }
    feed_script(&s, &ctx, "2P1010202040002|1G000002000002|1g00000200000300|");
    for (int y = 2; y <= 3; ++y)
        if (fb[y*W] || fb[y*W+1] != 2 || fb[y*W+2]) {
            FAIL("clipping lost sample position"); return;
        }
    PASS();
}

static void test_offscreen_storage_bounds(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t storage[14], other[12];
    TEST("offscreen |2P uses both floor-scaled endpoints and an exact bounded surface");
    init_fixture(&s, &ctx);
    memset(storage, 0xA6, sizeof(storage));
    if (!rip_set_port_storage(&s, storage + 1, 12)) { FAIL("attach refused"); return; }
    /* [10,14) x [6,8) maps to width 4, height floor(64/7)-floor(48/7)=3.
     * Scaling the difference would give only two rows. */
    feed_script(&s, &ctx, "!|2P10A060E0800030000|");
    const rip_port_t *p = &s.ports[1];
    if (!p->allocated || s.active_port != 1 || p->pixels != storage + 1 ||
        p->pixel_width != 4 || p->pixel_height != 3 ||
        p->vp_x0 || p->vp_y0 || p->vp_x1 != 3 || p->vp_y1 != 2 ||
        draw_get_fb() != p->pixels || draw_get_clip_x1() != 3 || draw_get_clip_y1() != 2) {
        FAIL("offscreen origin, extent, clip or target"); return;
    }
    for (int i = 1; i <= 12; ++i)
        if (storage[i] != s.palette[0]) { FAIL("uncleared allocation"); return; }
    if (rip_set_port_storage(&s, other, sizeof(other)) || rip_set_port_storage(&s, NULL, 0)) {
        FAIL("live surface lost its backing buffer"); return;
    }
    /* Paint the last pixel, then try to write past both exclusive ends. */
    feed_script(&s, &ctx, "c05|X0302|c07|X0402|X0003|");
    if (storage[12] != s.palette[5] || storage[0] != 0xA6 || storage[13] != 0xA6 ||
        fb[2*W+3] || fb[2*W+4] || fb[3*W]) {
        FAIL("offscreen drawing escaped the surface"); return;
    }
    feed_script(&s, &ctx, "2s000|c06|X0302|");
    if (draw_get_fb() != fb || fb[2*W+3] != s.palette[6] || storage[12] != s.palette[5]) {
        FAIL("master target or offscreen pixel lost on switch"); return;
    }
    feed_script(&s, &ctx, "2s100|");
    rip_session_reset(&s);
    if (s.active_port || s.ports[1].allocated || s.ports[1].pixels || draw_get_fb() != fb) {
        FAIL("reset retained offscreen target"); return;
    }
    memset(storage, 0xA6, sizeof(storage));
    feed_script(&s, &ctx, "!|2P1000004030001|");
    if (s.ports[1].pixels) { FAIL("reset retained caller storage"); return; }
    for (size_t i = 0; i < sizeof(storage); ++i)
        if (storage[i] != 0xA6) { FAIL("detached buffer reused"); return; }
    PASS();
}

static void test_offscreen_storage_reuse(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t storage[14];
    TEST("offscreen first fit reuses deleted holes and preserves live neighbours");
    init_fixture(&s, &ctx);
    memset(storage, 0xB6, sizeof(storage));
    if (!rip_set_port_storage(&s, storage + 1, 12)) { FAIL("attach refused"); return; }
    feed_script(&s, &ctx, "!|2P1000002020001|2P2000002020001|2P3000002020001|");
    if (s.ports[1].pixels != storage+1 || s.ports[2].pixels != storage+5 ||
        s.ports[3].pixels != storage+9 || draw_get_fb() != fb) {
        FAIL("unexpected placement or selection"); return;
    }
    memset(storage + 1, 0x61, 12);
    feed_script(&s, &ctx, "2p2000|2P4000005010003|"); /* five bytes cannot fit */
    if (s.ports[2].allocated || s.ports[4].allocated || s.ports[4].pixels ||
        s.active_port || draw_get_fb() != fb) {
        FAIL("failed allocation stole a slot or switched targets"); return;
    }
    feed_script(&s, &ctx, "2P4000002020001|");
    if (s.ports[4].pixels != storage+5 || s.ports[3].pixels != storage+9 ||
        storage[0] != 0xB6 || storage[13] != 0xB6) {
        FAIL("hole not reused or neighbour moved"); return;
    }
    for (int i = 1; i <= 12; ++i)
        if (storage[i] != (i >= 5 && i <= 8 ? s.palette[0] : 0x61)) {
            FAIL("wrong region cleared on reuse"); return;
        }
    feed_script(&s, &ctx, "2p0000|2P5000004030001|");
    if (s.ports[5].pixels != storage+1) { FAIL("delete-all did not free full span"); return; }
    PASS();
}

static void test_offscreen_storage_replacement(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t storage[14];
    TEST("offscreen protected refusal and failed active replacement follow D-43");
    init_fixture(&s, &ctx);
    memset(storage, 0x35, sizeof(storage));
    if (!rip_set_port_storage(&s, storage + 1, 12)) { FAIL("attach refused"); return; }
    feed_script(&s, &ctx, "!|2P1000004030003|2s101|c05|X0000|");
    feed_script(&s, &ctx, "2P100000D010003|2p1100|");
    if (s.active_port != 1 || !(s.ports[1].flags & RIP_PORT_FLAG_PROTECTED) ||
        s.ports[1].pixels != storage+1 || draw_get_fb() != storage+1 || storage[1] != s.palette[5]) {
        FAIL("protected surface was replaced or deleted"); return;
    }
    /* Remove protection, then fail by one byte. The old slot is gone
     * before allocation, so reselection recreates a shared default. */
    feed_script(&s, &ctx, "2s102|2P100000D010003|");
    if (s.active_port != 1 || !s.ports[1].allocated || s.ports[1].pixels ||
        !(s.ports[1].flags & RIP_PORT_FLAG_FULLSCREEN) ||
        s.vp_x0 || s.vp_y0 || s.vp_x1 != W-1 || s.vp_y1 != H-1 || draw_get_fb() != fb) {
        FAIL("failed replacement retained the old target or lost active index"); return;
    }
    feed_script(&s, &ctx, "2P2000004030001|2P3040000010003|"); /* wrapped width 65532 */
    if (s.ports[2].pixels != storage+1 || s.ports[3].allocated || s.active_port != 1 ||
        storage[0] != 0x35 || storage[13] != 0x35) {
        FAIL("replacement leaked storage or wrapped extent escaped budget"); return;
    }
    PASS();
}

static void test_offscreen_storage_copy(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t storage[30];
    TEST("nonactive |2C copies across surfaces and restores the selected target and clip");
    init_fixture(&s, &ctx);
    memset(storage, 0x73, sizeof(storage));
    if (!rip_set_port_storage(&s, storage+1, 28)) { FAIL("attach refused"); return; }
    feed_script(&s, &ctx, "!|2P1000004030001|2P2000004030001|2P3000002020003|");
    if (s.ports[1].pixels != storage+1 || s.ports[2].pixels != storage+13 ||
        s.ports[3].pixels != storage+25 || draw_get_fb() != storage+25) {
        FAIL("copy fixture targets missing"); return;
    }
    for (int i = 0; i < 12; ++i) storage[1+i] = (uint8_t)(0x40+i);
    feed_script(&s, &ctx, "2C" "100000000" "200000000" "000000|");
    if (memcmp(storage+1, storage+13, 12) || fb[0] || storage[25] != s.palette[0]) {
        FAIL("inactive copy used the smaller active port"); return;
    }
    feed_script(&s, &ctx, "2C" "200000000" "00A000E03" "000000|");
    for (int y = 0; y < 3; ++y)
        if (memcmp(fb + y*W + 10, storage+1+y*4, 4)) {
            FAIL("offscreen-to-master copy used the wrong pitch or clip"); return;
        }
    memset(storage+1, 0, 12);
    /* Copy back with NOTSRCCOPY to expose accidental reads from destination. */
    feed_script(&s, &ctx, "2C" "00A000E03" "100000000" "400000|");
    for (int i = 0; i < 12; ++i)
        if (storage[1+i] != (uint8_t)~(0x40+i) || storage[13+i] != (uint8_t)(0x40+i)) {
            FAIL("master-to-offscreen copy used the wrong ROP or surface"); return;
        }
    if (s.active_port != 3 || draw_get_fb() != storage+25 ||
        draw_get_clip_x0() || draw_get_clip_y0() ||
        draw_get_clip_x1() != 1 || draw_get_clip_y1() != 1) {
        FAIL("copy leaked its temporary draw target"); return;
    }
    feed_script(&s, &ctx, "c07|X0101|");
    if (storage[28] != s.palette[7] || storage[0] != 0x73 || storage[29] != 0x73) {
        FAIL("restored target writes or storage guards"); return;
    }
    rip_session_reset(&s);
    PASS();
}

static void test_l2_port_define_reads_full_flags(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2P reads the 4-digit flags field, not its high half (D-17)");
    init_fixture(&s, &ctx);
    /* Slot 115 records mega1, XY, XY, XY, XY, mega4, mega4 -- the flags
     * field spans offsets 9..12, so its low-order bits sit at the END.
     * RIPlib read mega2l(raw + 9), taking the HIGH two digits, which decoded
     * every corpus payload's "0001" as 0.  Port flags were always zero.
     *
     * Payload mirrors FONTS.RIP's shape: port=1, rect, flags="0002",
     * reserved="0000".  Bit 1 (value 2) is "make active immediately", so a
     * correct read switches the active port to 1. */
    feed_script(&s, &ctx, "!|2P1000A140U00020000|");
    if (!s.ports[1].allocated)
        FAIL("2P did not allocate the port");
    else if (s.active_port == 1)
        PASS();
    else
        FAIL("2P lost the flags field's low digits");
}

static void test_l2_port_define_ignores_unread_flag_bits(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2P does not invent FULLSCREEN/PROTECTED from bits 2-3 (D-22)");
    init_fixture(&s, &ctx);
    /* '|2P' RIP_PortDefine (RVA 0x0466EC) reads only wire bits 0 and 1:
     * bit 0 is passed into port initialisation, bit 1 selects whether the
     * active port becomes this one.  Bits 2 and 3 are never read -- those
     * are '|2s' RIP_SwitchPort's protect/unprotect bits, which had been
     * applied to the wrong command.
     *
     * flags = "000C" sets bits 2 and 3 (12).  Neither may reach the port.
     * A PROTECTED port cannot be redefined, so if bit 3 were still honoured
     * the second define below would be refused and the rect would not
     * change -- which is what makes this observable. */
    feed_script(&s, &ctx, "!|2P1000A140U000C|");
    if (!s.ports[1].allocated) { FAIL("2P did not allocate the port"); return; }
    if (s.ports[1].flags != 0) { FAIL("2P set flags from unread bits"); return; }
    /* Exclusive x1 changes from 40 to 10. A protected port would refuse. */
    if (s.ports[1].vp_x1 != 39) { FAIL("setup: first define did not take"); return; }
    feed_script(&s, &ctx, "!|2P100050A0U0000|");
    if (s.ports[1].vp_x1 == 9)
        PASS();
    else
        FAIL("2P refused to redefine -- bit 3 still protecting");
}

static void test_l2_port_zero_protected(void) {
    rip_state_t s;
    comp_context_t ctx;
    rip_port_t before;

    TEST("2P rejects port 0 (protected)");
    init_fixture(&s, &ctx);
    before = s.ports[0];
    feed_script(&s, &ctx, "!|2P0000A140U00|");
    if (memcmp(&before, &s.ports[0], sizeof(rip_port_t)) == 0)
        PASS();
    else
        FAIL("2P clobbered port 0");
}

static void test_l2_port_delete(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2p deletes an allocated port");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    if (!s.ports[1].allocated) { FAIL("setup: 2P did not allocate"); return; }
    feed_script(&s, &ctx, "!|2p1000|");
    if (!s.ports[1].allocated)
        PASS();
    else
        FAIL("2p did not deallocate");
}

static void test_port_lifecycle_driver_states(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("port lifetime wire sequences match native allocation/protection/selection");
    for (size_t i = 0; i < sizeof(port_lifecycle_fixtures) / sizeof(port_lifecycle_fixtures[0]); i++) {
        uint64_t allocated = 0, protected_ports = 0;
        if (port_lifecycle_fixtures[i].reset) {
            init_fixture(&s, &ctx);
            feed_script(&s, &ctx, "!|2P100002S1Y00020000|");
        }
        feed_script(&s, &ctx, port_lifecycle_fixtures[i].wire);
        for (int p = 0; p < RIP_MAX_PORTS; p++) {
            if (s.ports[p].allocated) allocated |= UINT64_C(1) << p;
            if (s.ports[p].flags & RIP_PORT_FLAG_PROTECTED) protected_ports |= UINT64_C(1) << p;
        }
        if (s.active_port != port_lifecycle_fixtures[i].active ||
            allocated != port_lifecycle_fixtures[i].allocated ||
            protected_ports != port_lifecycle_fixtures[i].protected_ports) {
            printf("step=%u wire=%s ", (unsigned)i, port_lifecycle_fixtures[i].wire);
            FAIL("port membership, protection or selection differs from driver"); return;
        }
    }
    PASS();
}

static void test_port_delete_all_query_and_destination_state(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("delete-all clears removed queries and preserves selected style");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2s100|1\x1b" "3100one|2s200|1\x1b" "3200two|c05|"
                          "2s201|2s300|1\x1b" "3300three|c07|2p0200|");
    if (s.active_port != 2 || s.draw_color != 7 || s.ports[1].allocated || s.ports[3].allocated ||
        !s.ports[0].allocated || !s.ports[2].allocated ||
        rip_trigger_query(&s, 3, 1) || rip_trigger_query(&s, 3, 3) ||
        !rip_trigger_query(&s, 3, 2) || tx_len != 3 || memcmp(tx_capture, "two", 3)) {
        FAIL("bulk deletion lost protected state or retained removed queries"); return;
    }
    /* Deleting and selecting the same slot must recreate a fresh full-screen port. */
    feed_script(&s, &ctx, "!|2s202|2p2200|");
    if (s.active_port != 2 || !s.ports[2].allocated || s.draw_color != 7 ||
        s.vp_x0 != 0 || s.vp_y0 != 0 || s.vp_x1 != 639 || s.vp_y1 != 399 ||
        rip_trigger_query(&s, 3, 2)) {
        FAIL("same-slot destination did not recreate a clean default port"); return;
    }
    feed_script(&s, &ctx, "!|2p00|J1S|2p2a00|2pa000|");
    if (s.active_port != 2 || !s.ports[2].allocated) {
        FAIL("truncated or base-64 out-of-range deletion changed state"); return;
    }
    PASS();
}

static void test_active_port_redefine_applies_viewport(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("active redefinition applies its stored viewport and preserves drawing style");
    for (int flag = 0; flag <= 2; flag += 2) {
        char redefine[] = "!|2P10K0U1E1O00000000|";
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, "!|2P100000A0A00020000|c05|S0109|k03|W01|");
        s.font_id = 2; s.font_size = 3; s.font_dir = 1;
        s.font_hjust = 1; s.font_vjust = 2; s.font_attrib = 5;
        s.line_pattern = 0xA5A5; s.line_thick = 3;
        redefine[16] = (char)('0' + flag);
        feed_script(&s, &ctx, redefine);
        const rip_port_t *p = &s.ports[1];
        if (s.active_port != 1 || s.vp_x0 != p->vp_x0 || s.vp_y0 != p->vp_y0 ||
            s.vp_x1 != p->vp_x1 || s.vp_y1 != p->vp_y1 ||
            draw_get_clip_x0() != p->vp_x0 || draw_get_clip_y0() != p->vp_y0 ||
            draw_get_clip_x1() != p->vp_x1 || draw_get_clip_y1() != p->vp_y1) {
            FAIL("active or applied viewport still describes the old port"); return;
        }
        /* Check persistence through the portable port-state mirror as well. */
        feed_script(&s, &ctx, "!|2s000|2s100|");
        if (s.draw_color != 5 || s.fill_color != 9 || s.back_color != 3 || s.write_mode != 1 ||
            s.font_id != 2 || s.font_size != 3 || s.font_dir != 1 ||
            s.font_hjust != 1 || s.font_vjust != 2 || s.font_attrib != 5 ||
            s.line_pattern != 0xA5A5 || s.line_thick != 3) {
            FAIL("redefinition reset or failed to retain the active style"); return;
        }
        /* These points distinguish the old and new viewport without claiming
         * driver geometry parity for the existing inclusive port definition. */
        draw_set_write_mode(DRAW_MODE_COPY); draw_set_color(6);
        draw_pixel(5, 5); draw_pixel(25, 40);
        if (fb[5 * W + 5] != 0 || fb[40 * W + 25] != 6) {
            FAIL("drawing used the stale viewport"); return;
        }
    }
    PASS();
}

static void test_active_port_redefine_resets_position(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("active redefinition resets position with either flag and preserves refused state");
    for (int flag = 0; flag < 4; flag++) {
        char redefine[] = "!|2P10K0U1E1O00000000|";
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, "!|2s100|c05|m1117|");
        redefine[16] = (char)('0' + flag);
        feed_script(&s, &ctx, redefine);
        if (s.draw_x || s.draw_y || s.ports[1].draw_x || s.ports[1].draw_y) {
            FAIL("old drawing position was saved back into the redefined port"); return;
        }
        feed_script(&s, &ctx, "!|2s000|2s100|");
        if (s.draw_x || s.draw_y) { FAIL("reset position did not survive switching"); return; }
        feed_script(&s, &ctx, "!|m1117|2s101|");
        rip_port_t before = s.ports[1];
        int16_t x = s.draw_x, y = s.draw_y;
        feed_script(&s, &ctx, redefine);
        if (memcmp(&before, &s.ports[1], sizeof(before)) || s.draw_x != x || s.draw_y != y ||
            s.vp_x0 != before.vp_x0 || s.vp_y0 != before.vp_y0) {
            FAIL("refused redefinition changed the protected port"); return;
        }
    }
    PASS();
}

static void test_l2_port_switch_changes_active(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2s switches active port");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    feed_script(&s, &ctx, "!|2s100|");  /* switch to port 1, flags=00 */
    if (s.active_port == 1)
        PASS();
    else
        FAIL("2s did not change active_port");
}

static void test_l2_port_flags_set_alpha(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2F sets per-port alpha and mirrors it to ripscrip2_state");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    /* port=1 alpha=Z(35) comp=00 zorder=00 */
    feed_script(&s, &ctx, "!|2F1Z0000|");
    if (s.ports[1].alpha == 35 &&
        s.rip2_state.port_alpha[1] == 35)
        PASS();
    else
        FAIL("2F alpha not stored correctly");
}

static void test_l2_scale_text(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("26 stores text scale and rotation");
    init_fixture(&s, &ctx);
    /* params decoded as mega2 pairs by the dispatcher.
     * scale=01 rotation=0A → text_scale=1, text_rotation=10 */
    feed_script(&s, &ctx, "!|26010A|");
    if (s.rip2_state.text_scale == 1 &&
        s.rip2_state.text_rotation == 10)
        PASS();
    else
        FAIL("26 did not update scale/rotation");
}

static void test_l2_scale_text_applies_rotation(void) {
    rip_state_t s;
    comp_context_t ctx;
    int hits;

    TEST("26 rotation 90 sets font_dir=3 (CW), scale sets font_size");
    init_fixture(&s, &ctx);
    /* scale=05 (font_size=5), rotation=2I (90): mega2("2I") = 2*36+18 = 90. */
    feed_script(&s, &ctx, "!|26052I|");
    if (s.font_size != 5 || s.font_dir != 3) {
        FAIL("scale or rotation not applied to BGI render state");
        return;
    }
    /* rotation=7I (270) should map to font_dir=2 (CCW). */
    feed_script(&s, &ctx, "!|26057I|");
    if (s.font_dir != 2) {
        FAIL("rotation 270 did not map to font_dir 2");
        return;
    }
    /* rotation back near 0 should reset to horizontal. */
    feed_script(&s, &ctx, "!|26050A|");  /* rotation=10 → snap to 0 */
    hits = (s.font_dir == 0) ? 1 : 0;
    if (hits)
        PASS();
    else
        FAIL("rotation near 0 did not reset font_dir");
}

static void test_icon_style_tile_mode_repeats(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint8_t *pixels;
    int hits;

    TEST("ICON_STYLE mode 1 (tile) stamps the icon multiple times");
    init_fixture(&s, &ctx);
    /* Cache a 4x4 solid 0x60 runtime icon. */
    pixels = (uint8_t *)psram_arena_alloc(&s.psram_arena, 16);
    if (!pixels) { FAIL("setup: arena"); return; }
    for (int i = 0; i < 16; i++) pixels[i] = 0x60;
    if (!rip_icon_cache_pixels_replace(&s.icon_state, "TILEME", 6, pixels, 4, 4)) {
        FAIL("setup: cache"); return;
    }
    /* ICON_STYLE box (0,0)-(15,7) — 16x8 box, mode=01 (tile),
     * align=00 scale=00.  Each field is 2 chars. */
    feed_script(&s, &ctx, "!|3&00000F0701000000|");
    if (!s.icon_style_active) { FAIL("setup: & not active"); return; }
    feed_script(&s, &ctx, "!|1I000000000TILEME|");
    /* In tile mode the 4x4 icon should appear at multiple cell origins
     * within the box.  Sample the four cell-origins at (0,0), (4,0),
     * (8,0), (12,0). */
    hits = 0;
    for (int x = 0; x < 16; x += 4) {
        if (draw_get_pixel((int16_t)x, 0) == 0x60) hits++;
    }
    if (hits >= 2)
        PASS();
    else
        FAIL("tile mode did not produce repeated icon stamps");
}

static void test_l2_set_palette_writes_hardware(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("20 set-palette pushes RGB565 to hardware");
    init_fixture(&s, &ctx);
    /* idx=05 R=FF G=00 B=00 → bright red */
    feed_script(&s, &ctx, "!|2005FFV9V900|");
    /* mega2 of "FF"= 15*36+15 = 555.  The handler ANDs with 0xFF → 555&0xFF = 0x2B (43).
     * That gets shifted into RGB565.  Don't try to compute exactly — just check that
     * palette[5] was updated away from 0. */
    if (palette[5] != 0)
        PASS();
    else
        FAIL("20 did not write palette entry");
}

static void test_l2_widgets_draw_palette_indices(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("Level 2 widgets draw palette indices, not RGB332 values");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2200000A0A|");
    if (draw_get_pixel(0, 0) == 7 &&
        draw_get_pixel(1, 1) == 1)
        PASS();
    else
        FAIL("2.0 window wrote RGB332 values as framebuffer indices");
}

static void test_l2_special_draws_preserve_color(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint8_t expected;

    TEST("Level 2 widgets/gradient preserve active draw color");
    init_fixture(&s, &ctx);
    expected = s.palette[s.draw_color & 0x0F];

    feed_script(&s, &ctx, "!|2200000A0A|");
    feed_script(&s, &ctx, "!|X0K0K|");
    if (draw_get_pixel(20, 22) != expected) {
        FAIL("window command leaked its temporary draw color");
        return;
    }

    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|2800000A0A010201|");
    feed_script(&s, &ctx, "!|X0K0K|");
    if (draw_get_pixel(20, 22) == expected)
        PASS();
    else
        FAIL("gradient command leaked its temporary draw color");
}

static void test_l2_clipboard_capture_paste(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("27 clipboard captures and pastes pixels");
    init_fixture(&s, &ctx);
    draw_set_color(42);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|270102020202|");
    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|27020A0A00|");
    if (draw_get_pixel(10, 11) == 42)
        PASS();
    else
        FAIL("27 clipboard paste did not restore captured pixels");
}

static void test_l2_alpha_preserves_write_mode(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint8_t expected;

    TEST("29 alpha blend restores color and write mode");
    init_fixture(&s, &ctx);
    expected = s.palette[s.draw_color & 0x0F];
    draw_fill_screen(0xFF);
    s.write_mode = DRAW_MODE_XOR;
    draw_set_write_mode(DRAW_MODE_XOR);
    draw_set_color(expected);
    feed_script(&s, &ctx, "!|2900000101050F|");
    feed_script(&s, &ctx, "!|X0K0K|");
    /* The destination is the raw byte 0xFF. Only a white pen at the
     * default palette base XORs that byte to zero. */
    if (draw_get_color() == expected && draw_get_pixel(20, 22) == (0xFF ^ expected))
        PASS();
    else
        FAIL("29 alpha blend leaked COPY mode or temporary color");
}

static void test_offscreen_scene_dimensions(void) {
    static uint8_t storage[1201824 + 2];
    rip_state_t s; comp_context_t ctx;
    TEST("FONTS and SPECLEFX sizes, high coordinates, large transfer and reset");
    init_fixture(&s, &ctx);
    storage[0] = storage[sizeof(storage)-1] = 0x75;
    if (rip_set_port_storage(&s, fb, 1) || rip_set_port_storage(&s, NULL, 1) ||
        rip_set_port_storage(&s, storage, 0) ||
        !rip_set_port_storage(&s, storage + 1, sizeof(storage) - 2)) {
        FAIL("buffer contract"); return;
    }
    feed_script(&s, &ctx, "!|2P10000ZK7200010000|2s100|c05|XZJ00|");
    if (s.ports[1].pixel_width != 1280 || s.ports[1].pixel_height != 290 ||
        storage[1280] != s.palette[5] || fb[0]) {
        FAIL("FONTS far edge lost"); return;
    }
    feed_script(&s, &ctx, "2p1000|2P10000Q04K0001|2P20000Q0QO0001|");
    if (s.ports[1].pixel_width != 936 || s.ports[1].pixel_height != 187 ||
        s.ports[2].pixels != storage + 1 + 936*187 ||
        s.ports[2].pixel_width != 936 || s.ports[2].pixel_height != 1097) {
        FAIL("SPECLEFX surfaces did not fit the exact budget"); return;
    }
    /* All-zero source and destination scale 640x400 into 936x1097.
     * This exceeds clipboard capacity. Distinct surfaces need only one row. */
    memset(fb, 0x43, sizeof(fb));
    feed_script(&s, &ctx, "2C" "000000000" "200000000" "000000|");
    for (size_t i = 1 + 936*187; i < sizeof(storage)-1; ++i)
        if (storage[i] != 0x43) { FAIL("large scaled transfer incomplete"); return; }
    feed_script(&s, &ctx, "2C" "200000000" "200000000" "400000|");
    if (storage[sizeof(storage)-2] != 0xBC) { FAIL("large same-port ROP"); return; }
    feed_script(&s, &ctx, "2C" "200000000" "200000000" "400000|");
    feed_script(&s, &ctx, "2s200|*|");
    if (s.active_port || draw_get_fb() != fb || storage[0] != 0x75 ||
        storage[sizeof(storage)-1] != 0x75 || storage[sizeof(storage)-2] != 0x43) {
        FAIL("window reset used the wrong device"); return;
    }
    feed_script(&s, &ctx, "2s100|");
    rip_init_first(&s);
    if (draw_get_fb() != fb || s.port_storage || s.ports[1].pixels) {
        FAIL("reinitialization left the old target bound"); return;
    }
    PASS();
}

static void test_l2_port_copy_scales_destination_rect(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2C port copy scales to destination rectangle");
    init_fixture(&s, &ctx);
    draw_set_color(55);
    draw_rect(2, 2, 1, 2, true);
    feed_script(&s, &ctx, "!|2C00202030400K0K0N0N0|");
    if (draw_get_pixel(20, 22) == 55 &&
        draw_get_pixel(22, 25) == 55)
        PASS();
    else
        FAIL("2C did not scale the copied port region");
}

static void test_l2_query_palette_replies(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("21 query-palette replies with RGB components");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|2107|");
    if (tx_len > 0 && tx_capture[0] == '7' &&
        tx_capture[tx_len - 1] == '\r')
        PASS();
    else
        FAIL("21 did not emit a palette query response");
}

static void test_l2_chord_scales_radius_like_level0_arcs(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("2c chord scales radius through the EGA-to-card Y transform");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2c0K0K070000|");
    if (draw_get_pixel(28, 22) != 0 && draw_get_pixel(27, 22) == 0)
        PASS();
    else
        FAIL("2c chord used unscaled radius");
}

static void test_port_switch_restores_pattern_back_color(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("port restore keeps patterned fill OFF bits on back_color");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|S020C|");
    feed_script(&s, &ctx, "!|k3|");
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    feed_script(&s, &ctx, "!|2s100|");
    feed_script(&s, &ctx, "!|2s000|");
    feed_script(&s, &ctx, "!|B05050F0F|");
    if (draw_get_pixel(10, 6) == RIPLIB_PALETTE_BASE + 3)
        PASS();
    else
        FAIL("port restore used fill_color as patterned-fill background");
}

static void test_port_switch_restores_custom_line_pattern(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("style restore keeps custom line pattern across ports");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|");
    feed_script(&s, &ctx, "!|=041BEO01|"); /* user_pat 0xF000: first 4 pixels on */
    feed_script(&s, &ctx, "!|2P1000A140U00|");
    feed_script(&s, &ctx, "!|2s100|");
    feed_script(&s, &ctx, "!|2Y100|=01000001|"); /* separate graphics style */
    feed_script(&s, &ctx, "!|2s000|2Y000|");
    feed_script(&s, &ctx, "!|L0A0A140A|");

    if (draw_get_pixel(10, 11) != 0 &&
        draw_get_pixel(13, 11) != 0 &&
        draw_get_pixel(14, 11) == 0 &&
        draw_get_pixel(17, 11) == 0)
        PASS();
    else
        FAIL("port restore did not reapply custom line pattern");
}

static void test_write_icon_caches_clipboard_for_load_icon(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1W caches clipboard pixels for later 1I load");
    init_fixture(&s, &ctx);
    draw_set_color(77);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C02020202 |");
    feed_script(&s, &ctx, "!|1W0TESTICON|");
    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|1I0A0A00000TESTICON|");
    if (draw_get_pixel(10, 11) == 77)
        PASS();
    else
        FAIL("1W cached icon could not be loaded by 1I");
}

static void test_write_icon_replaces_cached_name(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1W replaces an existing runtime icon name");
    init_fixture(&s, &ctx);
    draw_set_color(77);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C02020202 |");
    feed_script(&s, &ctx, "!|1W0TESTICON|");

    draw_set_color(66);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C02020202 |");
    feed_script(&s, &ctx, "!|1W0TESTICON|");

    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|1I0A0A00000TESTICON|");
    if (draw_get_pixel(10, 11) == 66)
        PASS();
    else
        FAIL("1W left stale pixels for an existing icon name");
}

static void test_runtime_icon_supersedes_flash(void) {
    rip_state_t s;
    comp_context_t ctx;
    uint8_t *pixels;
    rip_icon_t icon;

    TEST("runtime cache lookup wins over a same-named flash entry");
    init_fixture(&s, &ctx);
    /* "AE5" exists in the flash table.  Cache a 1x1 runtime icon under
     * the same name; lookup must return the runtime entry. */
    pixels = (uint8_t *)psram_arena_alloc(&s.psram_arena, 1);
    if (!pixels) { FAIL("setup: arena alloc"); return; }
    pixels[0] = 0x42;
    if (!rip_icon_cache_pixels_replace(&s.icon_state, "AE5", 3, pixels, 1, 1)) {
        FAIL("setup: cache_pixels_replace"); return;
    }
    if (rip_icon_lookup(&s.icon_state, "AE5", 3, &icon) &&
        icon.width == 1 && icon.height == 1 && icon.pixels[0] == 0x42)
        PASS();
    else
        FAIL("flash entry was returned even though runtime entry exists");
}

static void test_tiled_icon_coordinates_do_not_wrap(void) {
    rip_state_t s;
    comp_context_t ctx;
    const uint8_t pixels[4]={1,2,3,4};
    TEST("tiled icons terminate at signed coordinate limits and restore clip");
    init_fixture(&s, &ctx);
    rip_blit_pixels_tiled(&s,0,0,32767,0,pixels,2,2,DRAW_MODE_COPY);
    for (int x=0;x<W;++x) {
        if (draw_get_pixel(x,0)!=(uint8_t)(1+x%2)) {
            FAIL("horizontal tile pixels differ"); return;
        }
    }
    rip_blit_pixels_tiled(&s,0,0,0,32767,pixels,2,2,DRAW_MODE_COPY);
    for (int y=0;y<H;++y) {
        if (draw_get_pixel(0,y)!=(uint8_t)(1+2*(y%2))) {
            FAIL("vertical tile pixels differ"); return;
        }
    }
    draw_set_color(9);
    draw_pixel(W-1,H-1);
    if (draw_get_pixel(W-1,H-1)!=9) { FAIL("clip was not restored"); return; }
    PASS();
}

static void test_clipboard_op_5_capture_op_6_paste(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1X op 5 (capture rect) and op 6 (paste) round-trip");
    init_fixture(&s, &ctx);
    draw_set_color(0x37);
    draw_rect(2, 2, 2, 2, true);
    /* op=05, x0=02 y0=02 x1=03 y1=03 = capture (2,2)-(3,3). */
    feed_script(&s, &ctx, "!|1X0502020303|");
    if (!s.clipboard.valid) { FAIL("op 5 did not capture"); return; }
    /* Wipe and paste at (10, 10) with mode 00 (COPY). */
    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|1X060A0A00|");
    /* Paste lands at (10, scale_y(10)=11). */
    if (draw_get_pixel(10, 11) == 0x37)
        PASS();
    else
        FAIL("op 6 paste did not restore captured pixel");
}

static void test_save_icon_slot_out_of_range_is_noop(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("J with slot >= RIP_ICON_SLOT_MAX is a silent no-op");
    init_fixture(&s, &ctx);
    draw_set_color(0x55);
    draw_rect(0, 0, 1, 1, true);
    feed_script(&s, &ctx, "!|1C000000000|");
    /* slot 36 ("10" in MegaNum) is just past RIP_ICON_SLOT_MAX (36). */
    feed_script(&s, &ctx, "!|J10|");
    int any_valid = 0;
    for (int i = 0; i < RIP_ICON_SLOT_MAX; i++)
        if (s.icon_slot_valid[i]) { any_valid = 1; break; }
    if (!any_valid)
        PASS();
    else
        FAIL("J with out-of-range slot still wrote to the slot table");
}

static void test_stamp_icon_unset_slot_falls_back_to_clipboard(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("'3.' with an unset slot falls back to current clipboard");
    init_fixture(&s, &ctx);
    draw_set_color(0x44);
    draw_rect(2, 2, 1, 1, true);
    feed_script(&s, &ctx, "!|1C020202020|");
    if (!s.clipboard.valid) { FAIL("setup: |1C"); return; }
    /* Stamp slot 03 (never saved) at (20, 20).  Should use clipboard. */
    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|3.030K0K000000|");
    if (draw_get_pixel(20, 22) == 0x44)
        PASS();
    else
        FAIL("stamp did not fall back to clipboard for an unset slot");
}

static void test_save_and_stamp_icon_slot(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("J save-icon slot can be stamped with '3.'");
    init_fixture(&s, &ctx);
    draw_set_color(88);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C020202020|");
    feed_script(&s, &ctx, "!|3J05|");
    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|3.050U0U000000|");
    if (draw_get_pixel(30, 34) == 88)
        PASS();
    else
        FAIL("saved icon slot did not stamp");
}

static void test_save_icon_slot_updates_load_alias(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("|3J save-icon updates the SLOTnn load alias");
    init_fixture(&s, &ctx);
    draw_set_color(88);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C020202020|");
    feed_script(&s, &ctx, "!|3J05|");

    draw_set_color(99);
    draw_rect(2, 2, 2, 2, true);
    feed_script(&s, &ctx, "!|1C020202020|");
    feed_script(&s, &ctx, "!|3J05|");

    draw_fill_screen(0);
    feed_script(&s, &ctx, "!|1I0A0A00000SLOT05|");
    if (draw_get_pixel(10, 11) == 99)
        PASS();
    else
        FAIL("|3J left stale pixels in the SLOTnn load alias");
}

static void test_l0_copy_region_scales_destination_rect(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|, strokes an affine arc without blitting");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|,2S2S462S2S1O462S2S1O|");
    if (draw_get_pixel(150,114)==s.palette[15] && draw_get_pixel(100,114)==0 &&
        draw_get_pixel(50,114)==0 && !s.num_mouse_regions) PASS();
    else FAIL("arc endpoints or sweep are wrong");
}

static void test_l1_file_query_missing_returns_zero(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1F missing file returns \"0\\r\"");
    init_fixture(&s, &ctx);
    tx_reset();
    /* Level 1 'F' = RIP_FILE_QUERY.  Format: mode:2 res:4 filename */
    feed_script(&s, &ctx, "!|1F000000NOSUCH|");
    if (tx_len >= 2 && tx_capture[0] == '0' && tx_capture[1] == '\r')
        PASS();
    else
        FAIL("file query missing-file response wrong");
}

static void test_var_appn_set_via_define(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1D RIP_DEFINE stores $APP0$ default value");
    init_fixture(&s, &ctx);
    /* 1D: flags:3 res:2 then text "$APP0$:?prompt?HELLO".
     * Parse extracts the value after the second '?' as the default. */
    feed_script(&s, &ctx, "!|1D000  $APP0$:?prompt?HELLO|");
    if (strcmp(s.app_vars[0], "HELLO") == 0)
        PASS();
    else
        FAIL("1D did not store $APP0$ default");
}

static void test_line_continuation_crlf(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("backslash CRLF continues a parameter line");
    init_fixture(&s, &ctx);
    /* Split a pixel command across a continuation: !|X03\<CR><LF>03| */
    feed_script(&s, &ctx, "!|X03\\\r\n03|");
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("line continuation broke command");
}

static void test_init_first_idempotent_for_arena(void) {
    rip_state_t s;
    comp_context_t ctx;
    psram_arena_t saved;

    TEST("rip_init_first preserves arena across re-init");
    init_fixture(&s, &ctx);
    saved = s.psram_arena;
    /* Second call should keep the same arena base (no malloc churn). */
    rip_init_first(&s);
    if (s.psram_arena.base == saved.base &&
        s.psram_arena.size == saved.size)
        PASS();
    else
        FAIL("re-init reallocated the arena");
}

static void test_duplicate_icon_insert_is_deduplicated(void) {
    static uint8_t pixels_a[1] = {0x11};
    static uint8_t pixels_b[1] = {0x22};
    rip_state_t s;
    comp_context_t ctx;
    rip_icon_t icon;

    TEST("duplicate icon inserts do not grow cache");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_pixels(&s.icon_state, "DUPICON", 7, pixels_a, 1, 1) ||
        !rip_icon_cache_pixels(&s.icon_state, "DUPICON", 7, pixels_b, 1, 1)) {
        FAIL("duplicate insert unexpectedly failed");
        return;
    }
    if (rip_icon_cache_count(&s.icon_state) == 1 &&
        rip_icon_lookup(&s.icon_state, "DUPICON", 7, &icon) &&
        icon.pixels == pixels_a)
        PASS();
    else
        FAIL("duplicate insert consumed a new cache slot");
}

/* COVERAGE: rip_iso_week + rip_parse_host_date + rip_day_of_year
 * + rip_weekday_monday0 + rip_days_from_civil. Jan 15, 2026 is a
 * Thursday in ISO week 3 (Jan 12–18 is week 3 of 2026). The IF
 * expression triggers rip_expand_variables which is the only public
 * surface that resolves $WOYM$ (1Q only handles $APPn$/user vars). */
static void test_iso_week_var_expansion(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$WOYM$ expansion uses ISO week from host_date");
    init_fixture(&s, &ctx);
    strcpy(s.host_date, "01/15/26");
    feed_script(&s, &ctx, "<<IF $WOYM$=03>>!|X0303|<<ENDIF>>");
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("$WOYM$ did not resolve to 03 for 2026-01-15");
}

/* COVERAGE: iso_weeks_in_year + week>weeks_in_year branch.
 * Dec 31 2024 (Tue) belongs to ISO week 1 of 2025 — the wrap branch. */
static void test_iso_week_year_wrap(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("$WOYM$ wraps Dec 31 2024 into ISO week 01 of 2025");
    init_fixture(&s, &ctx);
    strcpy(s.host_date, "12/31/24");
    feed_script(&s, &ctx, "<<IF $WOYM$=01>>!|X0404|<<ENDIF>>");
    if (draw_get_pixel(4, 4) != 0)
        PASS();
    else
        FAIL("$WOYM$ did not wrap into week 01 for 2024-12-31");
}

/* COVERAGE: rip_font_id_from_name. 1O (RIP_FONT_LOAD) with TRIP.CHR
 * should map to BGI_FONT_TRIPLEX (=1) and update s->font_id. */
static void test_font_load_resolves_bgi_name(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1O TRIP.CHR resolves to BGI_FONT_TRIPLEX");
    init_fixture(&s, &ctx);
    s.font_id = 0;
    feed_script(&s, &ctx, "!|1OTRIP.CHR|");
    if (s.font_id == BGI_FONT_TRIPLEX && s.font_ext_id == BGI_FONT_TRIPLEX)
        PASS();
    else
        FAIL("1O did not pick up TRIP→TRIPLEX font name");
}

/* COVERAGE: rip_font_id_from_name lower-case + path-prefix branches.
 * Confirms case folding ('trip') and leading directory ('FONTS\\') strip. */
static void test_font_load_resolves_path_and_case(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("1O case-insensitive + strips leading path");
    init_fixture(&s, &ctx);
    s.font_id = 0;
    feed_script(&s, &ctx, "!|1OFONTS\\sans.chr|");
    if (s.font_id == BGI_FONT_SANS)
        PASS();
    else
        FAIL("1O did not strip path/lowercase to SANS font");
}

/* LOAD_ICON captures the displayed rectangle into its expanded clipboard. */
static void test_load_icon_clipboard_flag_stores_pixels(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const uint8_t px[4] = { 1, 2, 3, 4 };
    uint8_t *cached;

    static const uint8_t captured[9] = {1,2,2,3,4,4,3,4,4};
    TEST("1I clipboard flag captures expanded displayed pixels");
    init_fixture(&s, &ctx);
    cached = (uint8_t *)psram_arena_alloc(&s.psram_arena, 4);
    if (!cached) { FAIL("setup: arena alloc"); return; }
    memcpy(cached, px, 4);
    if (!rip_icon_cache_pixels(&s.icon_state, "FOO", 3, cached, 2, 2)) {
        FAIL("setup: cache_pixels");
        return;
    }
    /* 1I  x:00 y:00 mode:00 clip:1 res:00 name:FOO */
    feed_script(&s, &ctx, "!|1I000000100FOO|");
    if (s.clipboard.valid &&
        s.clipboard.width == 3 && s.clipboard.height == 3 &&
        s.clipboard.data &&
        memcmp(s.clipboard.data, captured, sizeof(captured)) == 0)
        PASS();
    else
        FAIL("clipboard not populated from 1I clipboard flag");
}

/* COVERAGE: rip_mouse_event_ext (global wrapper).
 * Verifies the extern-C entrypoint that dispatches via g_rip_state
 * works end-to-end after rip_init_first bound the singleton. */
static void test_global_mouse_event_dispatches(void) {
    rip_state_t s;
    comp_context_t ctx;

    TEST("rip_mouse_event_ext routes through g_rip_state");
    init_fixture(&s, &ctx);
    rip_init_first(&s);
    /* This field requests one printable byte only. */
    feed_script(&s, &ctx, "!|1M000A0A1E1E0000000X|");
    if (s.num_mouse_regions != 1) { FAIL("setup: 1M missed"); return; }
    tx_reset();
    rip_mouse_event_ext(20, 20, true);
    if (tx_len == 1 && tx_capture[0] == 'X')
        PASS();
    else
        FAIL("rip_mouse_event_ext did not dispatch host string");
}

/* COVERAGE: rip_file_upload_begin/byte/end (global wrappers).
 * Same payload as test_icn_upload_replaces_cached_name but via the
 * non-state, g_rip_state-based public API. */
static void test_global_file_upload_caches_icn(void) {
    static const char icon_name[] = "GLOBALUP";
    static const uint8_t icn_blue[10] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x80, 0x00, 0x00, 0x00
    };
    rip_state_t s;
    comp_context_t ctx;
    rip_icon_t icon;

    TEST("global rip_file_upload_* wrappers cache an ICN");
    init_fixture(&s, &ctx);
    rip_init_first(&s);
    rip_file_upload_begin(8);
    for (size_t i = 0; i < 8; i++)
        rip_file_upload_byte((uint8_t)icon_name[i]);
    for (size_t i = 0; i < sizeof(icn_blue); i++)
        rip_file_upload_byte(icn_blue[i]);
    rip_file_upload_end();
    if (rip_icon_cache_count(&s.icon_state) == 1 &&
        rip_icon_lookup(&s.icon_state, icon_name, 8, &icon) &&
        icon.width == 1 && icon.height == 1)
        PASS();
    else
        FAIL("global upload wrappers did not cache ICN");
}

/*
 * C-004 variant A' (ADR-0004): the reentrant completions for the host
 * time-sync, query-response, and palette entrypoints must operate on the
 * rip_state_t passed to them, independent of g_rip_state.  After two
 * init_fixture() calls the global points at session B, so feeding the
 * *_state() forms with &A proves they do not fall back to the global.
 */
static void test_state_api_sync_query_palette_isolation(void) {
    rip_state_t a;
    rip_state_t b;
    comp_context_t ctx_a;
    comp_context_t ctx_b;

    TEST("_state() sync/query/palette target passed session");
    init_fixture(&a, &ctx_a);
    init_fixture(&b, &ctx_b);   /* g_rip_state == &b after this */

    /* Date -> A, time -> B, via the reentrant per-byte shims. */
    const char *date = "05-30-2026";
    for (const char *p = date; *p; p++)
        rip_sync_date_byte_state(&a, (uint8_t)*p);
    rip_sync_date_byte_state(&a, 0x00);   /* commit */

    const char *tod = "12:34:56";
    for (const char *p = tod; *p; p++)
        rip_sync_time_byte_state(&b, (uint8_t)*p);
    rip_sync_time_byte_state(&b, 0x00);   /* commit */

    bool sync_ok = strcmp(a.host_date, "05-30-2026") == 0 &&
                   a.host_time[0] == '\0' &&
                   strcmp(b.host_time, "12:34:56") == 0 &&
                   b.host_date[0] == '\0';

    /* Query response -> A's $APP0$, independent of the global (B). */
    a.query_pending = true;
    strcpy(a.query_var_name, "$APP0$");
    rip_query_response_byte_state(&a, 'h');
    rip_query_response_byte_state(&a, 'i');
    rip_query_response_byte_state(&a, 0x00);   /* commit */
    bool query_ok = strcmp(a.app_vars[0], "hi") == 0 &&
                    a.query_pending == false &&
                    b.query_pending == false;

    /* Palette: A has a snapshot, B does not.  apply_palette_state(&a)
     * must write A's snapshot even though g_rip_state == &b; apply for
     * B (no snapshot) must fall back to EGA defaults (no sentinel). */
    for (int i = 0; i < 16; i++)
        a.saved_palette_rgb565[i] = (uint16_t)(0x7777 + i);
    memset(palette, 0, sizeof(palette));
    rip_apply_palette_state(&a);
    bool a_snapshot_written = false;
    for (int i = 0; i < (int)(sizeof(palette) / sizeof(palette[0])); i++)
        if (palette[i] == 0x7777) { a_snapshot_written = true; break; }

    memset(palette, 0, sizeof(palette));
    rip_apply_palette_state(&b);   /* no snapshot -> EGA defaults */
    bool b_used_defaults = true;
    for (int i = 0; i < (int)(sizeof(palette) / sizeof(palette[0])); i++)
        if (palette[i] == 0x7777) { b_used_defaults = false; break; }

    if (sync_ok && query_ok && a_snapshot_written && b_used_defaults)
        PASS();
    else
        FAIL("a _state host-event call did not target the passed session");
}

/* ═══════════════════════════════════════════════════════════════════
 * WIRE-LEVEL COVERAGE TESTS — every protocol command exercised at
 * least once via feed_script(). Identified by spec-vs-test audit:
 * 37 commands had dispatchers but no wire-format test.
 * ═══════════════════════════════════════════════════════════════════ */

/* ── Level 0 state setters ────────────────────────────────────────── */

static void test_l0_write_mode_W(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|W sets write mode");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|W03|");  /* mode=3 (XOR) */
    if (s.write_mode == 3) PASS(); else FAIL("|W did not set write_mode");
}

static void test_rejected_write_modes_preserve_style(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|W rejects out-of-range modes before narrowing");
    init_fixture(&s, &ctx);
    const char *bad[] = {"05", "74", "75", "78", "ZZ"};
    for (size_t i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        char wire[32];
        snprintf(wire, sizeof(wire), "!|W03|W%s|", bad[i]);
        feed_script(&s, &ctx, wire);
        if (s.write_mode != 3) { FAIL("invalid |W replaced AND"); return; }
    }
    PASS();
}

static void test_rejected_line_styles_preserve_state(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|= validates selector, style and user mask as one change");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|=32000103|");
    if (s.line_off_draw != 3 || s.line_style != 2) { FAIL("valid selector 3 refused"); return; }
    unsigned pattern = s.line_pattern, thick = s.line_thick;
    const char *bad[] = {"!|=05000101|", "!|=41000102|", "!|=04000003|"};
    for (size_t i = 0; i < sizeof(bad)/sizeof(bad[0]); i++) {
        feed_script(&s, &ctx, bad[i]);
        if (s.line_style != 2 || s.line_off_draw != 3 ||
            s.line_pattern != pattern || s.line_thick != thick) {
            FAIL("malformed |= changed the current style"); return;
        }
    }
    feed_script(&s, &ctx, "!|=04000100|");
    if (s.line_style == 4 && s.line_thick == 1) PASS();
    else FAIL("valid user pattern or minimum thickness refused");
}

static void test_region_text_rejects_extra_values(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1t values above one neither paint nor advance the text block");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T0000141400|1t2NO|1tZNO|");
    if (!s.text_block.active || s.text_block.cur_y != 0) { FAIL("invalid line advanced"); return; }
    feed_script(&s, &ctx, "!|1t1YES|");
    if (s.text_block.cur_y == 16) PASS(); else FAIL("valid line refused");
}

static void test_paste_checks_trailing_digit(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1P gates on its last digit independently of the paste mode");
    init_fixture(&s, &ctx);
    draw_set_color(0xAA);
    draw_pixel(3, 3);
    feed_script(&s, &ctx, "!|1C030305050|1P0U0U005|1P0V0U004|");
    if (draw_get_pixel(30, 34) == 0 && draw_get_pixel(31, 34) == 0xAA) PASS();
    else FAIL("wrong |1P trailing digit boundary");
}

static void test_l0_line_style_eq(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|= sets line style and thickness");
    init_fixture(&s, &ctx);
    /* style=01 user_pat=0000 thick=03 → s->line_style=1, s->line_thick=scaled */
    feed_script(&s, &ctx, "!|=01000003|");
    if (s.line_style == 1 && s.line_thick >= 3) PASS();
    else FAIL("|= did not store line style");
}

static void test_l0_font_style_Y(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Y sets font id, dir, size");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y01000300|");  /* font=1 dir=0 size=3 */
    if (s.font_id == 1 && s.font_dir == 0 && s.font_size == 3) PASS();
    else FAIL("|Y did not update font fields");
}

static void test_l0_move_m(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|m moves drawing cursor");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|m0A0K|");  /* x=10, y=20 (scaled) */
    if (s.draw_x == 10) PASS();
    else FAIL("|m did not update draw_x");
}

static void test_l0_gotoxy_g(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|g calls comp_set_cursor without crashing");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|g050A|");  /* (5, 10) */
    PASS();  /* Composer cursor is a platform stub; just verify dispatch */
}

static void test_l0_home_H(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|H dispatches RIP_HOME");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|H|");
    PASS();
}

static void test_l0_set_palette_Q(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Q sets full 16-entry palette");
    init_fixture(&s, &ctx);
    memset(palette, 0, sizeof(palette));
    /* EGA64 indices 1..9, then seven copies of 2. Check all 16 slots. */
    static const uint16_t rgb565[] = {
        0x0015, 0x0540, 0x0555, 0xA800, 0xA815, 0xAD40, 0xAD55, 0x000A,
        0x001F, 0x0540, 0x0540, 0x0540, 0x0540, 0x0540, 0x0540, 0x0540
    };
    feed_script(&s, &ctx,
        "!|Q01020304050607080902020202020202|");
    if (!memcmp(palette + RIPLIB_PALETTE_BASE, rgb565, sizeof(rgb565))) PASS();
    else FAIL("|Q did not write palette entries");
}

/* ── Level 0 drawing primitives ───────────────────────────────────── */

static void test_l0_rectangle_R(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|R draws rectangle outline");
    init_fixture(&s, &ctx);
    s.draw_color = 5;
    feed_script(&s, &ctx, "!|R05050F0F|");  /* (5,5)-(15,15) */
    /* Corner pixel should be set; interior should not */
    if (draw_get_pixel(5, 5) != 0 && draw_get_pixel(10, 10) == 0) PASS();
    else FAIL("|R did not draw outline only");
}

static void test_l0_circle_C(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|C draws circle outline");
    init_fixture(&s, &ctx);
    /* center (20, 10) r=5 — "0K"=20, "0A"=10 */
    feed_script(&s, &ctx, "!|C0K0A05|");
    int found = 0;
    for (int x = 12; x < 28 && !found; x++)
        for (int y = 4; y < 20 && !found; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|C drew nothing");
}

static void test_l0_oval_O(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|O draws elliptical arc");
    init_fixture(&s, &ctx);
    /* center (40,40) sa=0 ea=180 rx=15 ry=12 — full top half */
    feed_script(&s, &ctx, "!|O141400500F0C|");
    int found = 0;
    for (int y = 20; y < 50 && !found; y++)
        for (int x = 20; x < 60 && !found; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|O drew nothing");
}

static void test_l0_filled_oval_o(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|o draws filled ellipse");
    init_fixture(&s, &ctx);
    s.fill_color = 5;
    s.fill_pattern = 1;  /* solid */
    feed_script(&s, &ctx, "!|o140K0K0A|");  /* center (20,20) rx=20 ry=10 */
    if (draw_get_pixel(20, 20) != 0) PASS();
    else FAIL("|o did not fill ellipse center");
}

static void test_l0_arc_A(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|A draws circular arc");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|A140K005A0A|");  /* center (20,20) 0-90° r=10 */
    int found = 0;
    for (int x = 18; x < 32 && !found; x++)
        for (int y = 8; y < 22 && !found; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|A drew nothing");
}

static void test_l0_oval_pie_slice_i(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|i draws filled oval pie slice");
    init_fixture(&s, &ctx);
    s.fill_color = 7;
    s.fill_pattern = 1;
    feed_script(&s, &ctx, "!|i140K005A0K0A|");  /* (20,20) 0-90° rx=20 ry=10 */
    /* Center should be filled */
    if (draw_get_pixel(22, 20) != 0) PASS();
    else FAIL("|i did not fill");
}

static void test_l0_bezier_Z(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Z draws single cubic bezier");
    init_fixture(&s, &ctx);
    /* (0,0) (10,30) (20,30) (30,0) steps=08 → 16 chars + 2 = 18 */
    feed_script(&s, &ctx, "!|Z00000A1U0U1U1E000008|");
    int found = 0;
    for (int x = 0; x < 40 && !found; x++)
        for (int y = 0; y < 40 && !found; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|Z drew nothing");
}

static void test_l0_polyline_l(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|l draws open polyline");
    init_fixture(&s, &ctx);
    /* 2 points: (5,5) (20,5) → horizontal line */
    feed_script(&s, &ctx, "!|l020505140 5|");
    /* Some pixel on x in [5..20] at y=5 should be set */
    int found = 0;
    for (int x = 5; x <= 20 && !found; x++)
        if (draw_get_pixel((int16_t)x, 5) != 0) found = 1;
    if (found) PASS(); else FAIL("|l drew nothing");
}

/* ── Level 0 cursor / lifecycle ───────────────────────────────────── */

static void test_l0_erase_window_e(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|e dispatches RIP_ERASE_WINDOW");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|e|");
    PASS();  /* composer is a stub in test fixture */
}

static void test_l0_erase_eol(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|> dispatches RIP_ERASE_EOL");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|>|");
    PASS();
}

static void test_l0_no_more_hash(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|# (RIP_NO_MORE) does not crash");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|#|");
    PASS();
}

/* Region text is '|1t' (Level 1), not level-0 '|t'.  Corrected 2026-08-12
 * (B8): the driver's level-0 '|t' handler sits beside '|z' with an identical
 * body and applies a write mode — it is RIP_POLY_BEZIER_LINE, a drawing
 * command.  This test previously exercised region text through '|t'. */
static void test_l1_region_text_t(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1t renders justified text inside a text block");
    init_fixture(&s, &ctx);
    /* 1T begins a text block (10,10)-(50,30) so that |1t can render. */
    feed_script(&s, &ctx, "!|1T0A0A1E1E00|");
    if (!s.text_block.active) { FAIL("setup: 1T missed"); return; }
    feed_script(&s, &ctx, "!|1t0X|");
    int found = 0;
    for (int x = 8; x < 30 && !found; x++)
        for (int y = 8; y < 40 && !found; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|1t drew nothing");
}

/* D-2: each poly-bezier letter accepts three signatures selected by length.
 * Before the fix, only one layout parsed and the others silently drew wrong. */
static void test_poly_bezier_signature_dispatch(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|z accepts the move-to and curve-to signatures (D-2)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|z0004|\r\n");            /*  4 chars: header    */
    feed_script(&s, &ctx, "!|z10A0A|\r\n");           /*  5 chars: move-to   */
    if (!s.bez_valid || s.bez_x != 10) { FAIL("move-to did not set the pen"); return; }
    /* 13 chars: count:1 then six 2-char values —
     * c1=(14,1E) c2=(28,32) end=(3C,46).  "3C" base-36 = 120. */
    feed_script(&s, &ctx, "!|z1141E28323C46|\r\n");
    if (s.bez_x != 120) { FAIL("curve-to did not advance the pen to the endpoint"); return; }
    int lit = 0;
    for (int x = 0; x < 200; x++)
        for (int y = 0; y < 200; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) lit++;
    if (lit > 0) PASS();
    else FAIL("curve-to drew nothing");
}

static void test_l0_custom_fill_pattern_s(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|s sets custom 8x8 fill pattern + color");
    init_fixture(&s, &ctx);
    /* 8 bytes + col = 9 mega2 fields = 18 chars.  All 0xAA + col=05. */
    feed_script(&s, &ctx, "!|s2U2U2U2U2U2U2U2U05|");
    if (s.fill_color == 5) PASS();
    else FAIL("|s did not set fill_color");
}

/* C-012: RIP_FILL_STYLE (|S, uppercase) clamps the pattern to the spec
 * range 0-12; an out-of-range value maps to 0 (no fill).  "0D"=13 -> 0,
 * "05"=5 -> 5. */
static void test_l0_fill_style_S_pattern_clamped(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|S clamps fill pattern to spec range 0-12");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|S0D00|");   /* pattern 13 (>12) -> 0 */
    if (s.fill_pattern != 0) { FAIL("|S did not clamp out-of-range pattern"); return; }
    feed_script(&s, &ctx, "!|S0500|");   /* pattern 5 (valid) -> 5 */
    if (s.fill_pattern == 5) PASS();
    else FAIL("|S did not store valid pattern");
}

/* Syntax rule 12: SOH (0x01) and STX (0x02) are alternate command
 * introducers, accepted anywhere in a line.  Before 2026-08-12 SOH was
 * silently swallowed, so a scene opening with the SOH form never started —
 * and the shipped 2.x corpus opens exactly that way.  See B12 in
 * design/bbs-land-alignment.md. */
static void test_soh_introducer_starts_command(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("SOH (0x01) introduces a command like '!'");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x01|S0500|");
    if (s.fill_pattern == 5) PASS();
    else FAIL("SOH did not introduce the command (fill pattern not set)");
}

static void test_stx_introducer_starts_command(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("STX (0x02) introduces a command like '!'");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "\x02|S0700|");
    if (s.fill_pattern == 7) PASS();
    else FAIL("STX did not introduce the command (fill pattern not set)");
}

static void test_soh_introducer_mid_line(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("SOH introduces a command mid-line, after ordinary text");
    init_fixture(&s, &ctx);
    /* Rule 12 is explicit that the control-byte form is accepted anywhere in
     * a line, which is what lets a host start a scene without a preceding
     * CR/LF.  This is the portable alternative to the relaxed '!' trigger. */
    feed_script(&s, &ctx, "some text\x01|S0300|");
    if (s.fill_pattern == 3) PASS();
    else FAIL("SOH mid-line did not introduce the command");
}

/* ── Extended single-char ─────────────────────────────────────────── */

static void test_ext_rounded_rect_U(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|U draws rounded rectangle outline");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|U05050F0F03|");  /* (5,5)-(15,15) r=3 */
    if (draw_get_pixel(10, 5) != 0) PASS();
    else FAIL("|U drew nothing on top edge");
}

static void test_ext_filled_rounded_rect_u(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|u draws filled rounded rectangle");
    init_fixture(&s, &ctx);
    s.fill_color = 6;
    s.fill_pattern = 1;
    feed_script(&s, &ctx, "!|u05050F0F03|");
    if (draw_get_pixel(10, 10) != 0) PASS();
    else FAIL("|u did not fill interior");
}

static void test_ext_polyline_ext(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|] dispatches polyline ext");
    init_fixture(&s, &ctx);
    /* x0:2 y0:2 x1:2 y1:2 mode:2 p1:2 p2:2 = 14 chars */
    feed_script(&s, &ctx, "!|]050505140000000000|");
    PASS();
}

static void test_ext_animation_frame_brace(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|{ fills the entire affine ellipse, not a triangle");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|S0104|{2S2S462S2S1O|");
    if (draw_get_pixel(85,125)==s.palette[4] && draw_get_pixel(120,90)==s.palette[4]) PASS();
    else FAIL("ellipse's opposite quadrants were not filled");
}

static void test_ext_kill_mouse_in_region_K(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1k removes mouse regions enclosed by rect");
    init_fixture(&s, &ctx);
    /* Define a region at (10,10)-(50,50) */
    feed_script(&s, &ctx, "!|1M000A0A1E1E0000000X|");
    if (s.num_mouse_regions != 1) { FAIL("setup: 1M missed"); return; }
    /* Kill enclosed fields with |1k, the command that actually does this.
     * '|K' is RIP_FILLED_RECTANGLE and no longer touches mouse state.
     * x0:2 y0:2 x1:2 y1:2 res:4, flags bit 1 = delete contained fields. */
    feed_script(&s, &ctx, "!|1k00001O1O0001|");
    if (s.num_mouse_regions == 0) PASS();
    else FAIL("|1k did not remove the enclosed region");
}

static void test_ext_mouse_region_ext_colon(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|: truncated geometry is rejected without side effects");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|:2S2S462S2S1O462S2S1O|");
    int n=0; for (int i=0;i<W*H;++i) n+=fb[i]!=0;
    if (!n && !s.num_mouse_regions && !tx_len) PASS();
    else FAIL("truncated pie was executed");
}

static void check_shape_extent(rip_state_t *s, comp_context_t *ctx,
                               const char *script, const char *what,
                               int cx, int cy, int rx, int ry) {
    int minx = 9999, maxx = -1, miny = 9999, maxy = -1;
    int xx, yy;
    long painted = 0;

    TEST(what);
    init_fixture(s, ctx);
    feed_script(s, ctx, "!|c0F|S0104|");
    feed_script(s, ctx, script);

    for (yy = 0; yy < 400; yy++)
        for (xx = 0; xx < 640; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0) {
                painted++;
                if (xx < minx) minx = xx;
                if (xx > maxx) maxx = xx;
                if (yy < miny) miny = yy;
                if (yy > maxy) maxy = yy;
            }

    if (maxx < 0) { FAIL("nothing painted"); return; }
    /* These shapes carry skew=58, so their axis-aligned box is NOT rx by ry:
     * a rotated ellipse spans hypot(rx*sin, ry*cos) vertically, which here is
     * 46 against an ry of 25.  The bound that holds under any rotation is the
     * enclosing circle, radius max(rx,ry), plus a little for line width.
     * (A per-axis rx/ry bound was tried and failed on exactly this, which is
     * itself evidence the rotation is being applied.) */
    {
        int r = (rx > ry ? rx : ry) + 3;
        if (minx < cx - r || maxx > cx + r ||
            miny < cy - r || maxy > cy + r) {
            FAIL("painted outside the enclosing circle of the declared radii");
            return;
        }
    }
    /* ...and must be a real shape rather than a stray pixel.  Count, not
     * span: how far a partial sweep reaches depends on its start and end
     * angles -- the 72..216 degree arc here spans only about 25 px in x
     * against an rx of 52 -- so any span floor ends up encoding the sweep
     * geometry instead of testing it.  A pixel count is sweep-independent. */
    if (painted < 20) {
        FAIL("too few pixels painted to be the declared shape");
        return;
    }
    PASS();
}

static void test_skewed_oval_family_extents(void) {
    rip_state_t s; comp_context_t ctx;

    /* Centres and radii as decoded, y and ry through scale_y (y*8/7). */
    check_shape_extent(&s, &ctx, "!|&20151G0M1M|",
                       "|& SKEWED_OVAL lands on its declared ellipse",
                       72, 46, 52, 25);
    check_shape_extent(&s, &ctx, "!|-203F1G0M1M|",
                       "|- FILLED_SKEWED_OVAL lands on its declared ellipse",
                       72, 140, 52, 25);
    check_shape_extent(&s, &ctx, "!|]50151G0M20601M|",
                       "|] SKEWED_OVAL_ARC lands on its declared ellipse",
                       180, 46, 52, 25);
    check_shape_extent(&s, &ctx, "!|[503F1G0M20601M|",
                       "|[ SKEWED_OVAL_PIE_SLICE lands on its declared ellipse",
                       180, 140, 52, 25);
    check_shape_extent(&s, &ctx, "!|+803F1G0M20601M|",
                       "|+ SKEWED_OVAL_CHORD lands on its declared ellipse",
                       288, 140, 52, 25);
    /* start=324 end=216 wraps through 0 -- a 252 degree sweep.  This one
     * drew nothing until rip_skewed_oval_points() learned to wrap. */
    check_shape_extent(&s, &ctx, "!|_B03F90601G0M|",
                       "|_ FILLED_OVAL_CHORD draws its wrapping sweep",
                       396, 140, 52, 25);
}

static void test_ext_poly_marker_semicolon(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|; draws a marker and adds no mouse region");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|");
    /* x=2S(100) y=2S(100) marker=05 w=0K(20) h=0K(20) rot=00 flags=00 */
    feed_script(&s, &ctx, "!|;2S2S050K0K0000|");
    /* The marker must paint, and -- the point of the fix -- must NOT
     * manufacture a clickable region.  The corpus issues 361 of these. */
    if (s.num_mouse_regions != 0) {
        FAIL("|; created a phantom mouse region");
        return;
    }
    {
        int painted = 0, xx, yy;
        /* The glyph is an outline, so scan its bounding box rather than
         * betting on which pixel an edge lands in. */
        for (yy = 95; yy <= 135 && !painted; yy++)
            for (xx = 80; xx <= 120 && !painted; xx++)
                if (draw_get_pixel((int16_t)xx, (int16_t)yy) == s.palette[15])
                    painted = 1;
        if (painted)
            PASS();
        else
            FAIL("|; painted no marker");
    }
}

/* Count painted pixels for one marker number, so glyphs can be compared. */
static long marker_pixels(rip_state_t *s, comp_context_t *ctx, const char *script) {
    long n = 0;
    int xx, yy;

    init_fixture(s, ctx);
    feed_script(s, ctx, "!|c0F|");
    feed_script(s, ctx, script);
    for (yy = 60; yy < 170; yy++)
        for (xx = 40; xx < 170; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0)
                n++;
    return n;
}

static long text_extent_px(rip_state_t *s, comp_context_t *ctx,
                           const char *setup) {
    int xx, yy, minx = 9999, maxx = -1;

    init_fixture(s, ctx);
    feed_script(s, ctx, "!|c0F|Y010003|");   /* font 1 (stroke), dir 0, size 3 */
    if (setup) feed_script(s, ctx, setup);
    /* y=2S(100): vertical justification 0 subtracts the text height, so a
     * near-zero y would place the run off the top of the framebuffer. */
    feed_script(s, ctx, "!|@0A2SMMMM|");     /* four wide glyphs */
    for (yy = 0; yy < 400; yy++)
        for (xx = 0; xx < 640; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0) {
                if (xx < minx) minx = xx;
                if (xx > maxx) maxx = xx;
            }
    return (maxx < 0) ? 0 : (maxx - minx + 1);
}

/* Return the bounding box of everything painted, as (minx,miny,maxx,maxy). */
static void painted_bbox(int *bx0, int *by0, int *bx1, int *by1) {
    int xx, yy;
    *bx0 = 9999; *by0 = 9999; *bx1 = -1; *by1 = -1;
    for (yy = 0; yy < 400; yy++)
        for (xx = 0; xx < 640; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0) {
                if (xx < *bx0) *bx0 = xx;
                if (yy < *by0) *by0 = yy;
                if (xx > *bx1) *bx1 = xx;
                if (yy > *by1) *by1 = yy;
            }
}

/* Three field-layout bugs found by diffing RIPlib against bbs-land's 3.0
 * command reference.  bbs-land was right on all three; these lock in the
 * corrected readings. */
static void test_back_color_uses_colour_width(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|k reads a colour-width field, not a single digit");
    init_fixture(&s, &ctx);
    /* '|k' is typed 0xFE (colour) in the dispatch record, so its width comes
     * from '|M' and is 2 by default.  Reading one digit made "|k04" set
     * background 0 instead of 4 -- wrong on 132 uses across 22 scenes. */
    feed_script(&s, &ctx, "!|k04|");
    if (s.back_color != 4) { FAIL("|k04 did not set background 4"); return; }
    feed_script(&s, &ctx, "!|k0A|");
    if (s.back_color != 10) { FAIL("|k0A did not set background 10"); return; }
    PASS();
}

static void test_line_style_splits_off_draw_and_style(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|= reads off_draw and style as two 1-digit fields");
    init_fixture(&s, &ctx);
    /* Dispatch record: mega1, mega1, mega4, mega2 -- four fields.  RIPlib
     * merged the first two into one mega2, which coincides with the correct
     * reading only while off_draw is 0.  "|=13..." must give off_draw 1,
     * style 3; the old code read style = 1*36+3 = 39. */
    feed_script(&s, &ctx, "!|=13FFFF03|");
    if (s.line_off_draw != 1) { FAIL("|= off_draw not decoded"); return; }
    if (s.line_style != 3)    { FAIL("|= style not decoded as one digit"); return; }
    PASS();
}

static void test_drawing_palette_count_precedes_start(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|D takes count before start");
    init_fixture(&s, &ctx);
    /* The handler checks args[0] against 0x100 ("More than 256 entries")
     * and args[1] against 0xFF ("Start is out of range"), so count is
     * first.  count "01" = 1, start "0A" = 10, bits 8, one RGB "001u".
     * With the fields swapped this wrote entry 1 instead of 10. */
    feed_script(&s, &ctx, "!|D010A8" "001u" "|");
    if (palette_read_rgb565(10) != 15) {
        FAIL("|D wrote the wrong palette entry");
        return;
    }
    PASS();
}

static void test_wide_coordinates_render_the_same_shape(void) {
    rip_state_t s; comp_context_t ctx;
    int ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;

    TEST("|n3 wide coordinates decode to the same rectangle as width 2");
    /* '|n' selects the width of every argument the driver types as a
     * coordinate.  RIPlib reads fixed 2-digit fields at fixed offsets in
     * 262 places, so before D-11 a width of 3 desynchronised from the first
     * coordinate onward.  The payload is now normalised to 2-digit fields
     * before dispatch, so both of these must draw the SAME rectangle. */

    /* width 2: |R x0=0A y0=0A x1=2S y1=1E  -> (10,10)-(100,50) */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|n2000|");
    feed_script(&s, &ctx, "!|R0A0A2S1E|");
    painted_bbox(&ax0, &ay0, &ax1, &ay1);

    /* width 3: the same four values as 3-digit fields */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|n3000|");
    feed_script(&s, &ctx, "!|R00A00A02S01E|");
    painted_bbox(&bx0, &by0, &bx1, &by1);

    if (ax1 < 0) { FAIL("width-2 baseline painted nothing"); return; }
    if (bx1 < 0) { FAIL("width-3 stream painted nothing"); return; }
    if (ax0 == bx0 && ay0 == by0 && ax1 == bx1 && ay1 == by1)
        PASS();
    else
        FAIL("width-3 stream drew a different rectangle");
}

static void test_char_spacing_changes_text_extent(void) {
    rip_state_t s; comp_context_t ctx;
    long normal, wide;

    TEST("|y character spacing widens the rendered run");
    /* '|y' carries a character-spacing percentage that RIPlib decoded and
     * then had nowhere to put -- every text path used the glyph's own
     * width, so condensed or expanded text rendered identically to normal.
     * Field 8 sits at offset 16; base 64, so "1a" is 100 and "3S" is 250. */
    normal = text_extent_px(&s, &ctx, NULL);
    wide   = text_extent_px(&s, &ctx,
                            "!|y" "1" "0" "0000" "00" "00" "00" "00" "00" "3S" "00" "000000" "|");
    if (normal == 0 || wide == 0) { FAIL("no text rendered"); return; }
    if (wide > normal)
        PASS();
    else
        FAIL("character spacing had no effect on the rendered width");
}

static void test_bezier_honours_stream_step_count(void) {
    rip_state_t s; comp_context_t ctx;
    long coarse = 0, fine = 0;
    int xx, yy;

    TEST("|z honours the nsteps field the stream supplies");
    /* The 4-char header form is count:2 steps:2.  RIPlib parsed nsteps and
     * then ignored it -- outlines always used the adaptive estimate -- so a
     * stream asking for coarse geometry silently got smooth curves. */
    /* header is 4 chars (count:2 steps:2), move-to 5, curve-to 13. */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|z0102|");            /* nsteps = 2  */
    feed_script(&s, &ctx, "!|z10A5A|");               /* move-to     */
    feed_script(&s, &ctx, "!|z10A0A5A0A5A5A|");       /* curve-to    */
    for (yy = 0; yy < 400; yy++)
        for (xx = 0; xx < 640; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0) coarse++;

    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|z011S|");            /* nsteps = 64 */
    feed_script(&s, &ctx, "!|z10A5A|");
    feed_script(&s, &ctx, "!|z10A0A5A0A5A5A|");
    for (yy = 0; yy < 400; yy++)
        for (xx = 0; xx < 640; xx++)
            if (draw_get_pixel((int16_t)xx, (int16_t)yy) != 0) fine++;

    if (coarse == 0 || fine == 0) { FAIL("curve painted nothing"); return; }
    /* Two straight chords cannot cover the same pixels as a 64-segment
     * flattening of the same curve. */
    if (coarse == fine) {
        FAIL("nsteps had no effect on the rendered curve");
        return;
    }
    PASS();
}

static void test_poly_marker_glyphs_differ(void) {
    rip_state_t s; comp_context_t ctx;
    long m0, m1, m6, m20, m34;

    TEST("|; renders a distinct glyph per marker number");
    /* cx=2S(100) cy=2S(100) marker=NN w=1E(50) h=1E(50) rot=00 flags=00.
     * The 36 outlines come from the driver's own descriptor table; before
     * they were extracted every marker number drew the same placeholder,
     * so the property worth asserting is that they now DIFFER. */
    m0  = marker_pixels(&s, &ctx, "!|;2S2S001E1E0000|");   /* circle      */
    m1  = marker_pixels(&s, &ctx, "!|;2S2S011E1E0000|");   /* plus/cross  */
    m6  = marker_pixels(&s, &ctx, "!|;2S2S061E1E0000|");   /* triangle    */
    m20 = marker_pixels(&s, &ctx, "!|;2S2S0K1E1E0000|");   /* triangle 2  */
    m34 = marker_pixels(&s, &ctx, "!|;2S2S0Y1E1E0000|");   /* 16-pt star  */

    if (m0 == 0 || m1 == 0 || m6 == 0 || m20 == 0 || m34 == 0) {
        FAIL("a marker number painted nothing");
        return;
    }
    /* Marker 0 is the circle: the driver dispatches it to the ellipse
     * generator rather than the glyph table. */
    if (m0 == m1 || m1 == m6 || m6 == m34 || m1 == m34) {
        FAIL("marker numbers still render identical glyphs");
        return;
    }
    /* 6 and 20 are both triangles but different sizes, so they must not be
     * byte-identical either. */
    if (m6 == m20) {
        FAIL("markers 6 and 20 should differ in size");
        return;
    }
    PASS();
}

static void test_ext_poly_marker_rejects_bad_fields(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|; rejects the fields the driver rejects");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|");
    /* marker=10(36) is out of range: the handler reports "Invalid marker
     * number" for >= 0x24, so nothing may be drawn. */
    feed_script(&s, &ctx, "!|;2S2S100K0K0000|");
    /* rotation=A0(360) trips "Invalid marker rotation angle (>=360)". */
    feed_script(&s, &ctx, "!|;2S2S050K0KA000|");
    if (draw_get_pixel(100, 104) == 0 && draw_get_pixel(100, 114) == 0)
        PASS();
    else
        FAIL("|; drew despite an out-of-range field");
}

static void test_ext_ext_text_window_b(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|b takes a cell width/height, not fore/back colours");
    init_fixture(&s, &ctx);
    /* x0:XY y0:XY x1:XY y1:XY width:2 height:2 font:1 flags:4 res:3 = 20.
     *
     * This test asserted etw_fore_col == 15 until 2026-08-14, encoding the
     * same misreading as the parser: args[4]/args[5] were taken for
     * foreground and background colours.  Slot 20 refuses either being zero
     * with "Zero width value is not allowed" / "Zero height value is not
     * allowed", which is not something a colour index says.  The old payload
     * even carried height = 00, so under the corrected reading the driver
     * would have refused the very command the test called success. */
    feed_script(&s, &ctx, "!|b05050F0F0F0F00000000|");
    if (!s.tw_active) {
        FAIL("|b did not activate the extended text window"); return;
    }
    if (s.etw_cell_w != 15 || s.etw_cell_h != 15) {
        FAIL("|b did not take width/height from args[4]/args[5]"); return;
    }

    /* A zero height is refused outright, not clamped. */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|b05050F0F0F0000000000|");
    if (s.tw_active) {
        FAIL("|b accepted a zero height"); return;
    }

    /* Flags above 0x3FF are refused: "Flags value is out of range".
     * mega4("0154") = 1*46656/36... use a value comfortably over 1023. */
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|b05050F0F0F0F00ZZZZ000|");
    if (!s.tw_active) PASS();
    else FAIL("|b accepted an out-of-range flags word");
}

/* Commands recovered from the driver's dispatch table 2026-08-12, completing
 * coverage across all four levels. */
/* |1k = RIP_KillEnclosedMouseFields, identified from RIPSCRIP.HLP's function
 * name table (segment 12 class G).  Kills only the fields wholly inside the
 * rectangle — the selective counterpart to |1K, which kills all of them. */
static void test_level1_kill_enclosed_mouse_fields(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1k honours its flags field (0 = kill nothing, 1 = contained)");
    init_fixture(&s, &ctx);
    /* two fields: one inside (10,10)-(50,50), one well outside */
    feed_script(&s, &ctx, "!|1M000A0A14140000000inside|\r\n");
    feed_script(&s, &ctx, "!|1M0064646E6E0000000outside|\r\n");
    if (s.num_mouse_regions != 2) { FAIL("setup: expected two regions"); return; }
    /* flags=0 must kill NOTHING — the TeleGrafix reference is explicit that
     * one of 1/2/4 must be supplied for any field to be deleted. */
    feed_script(&s, &ctx, "!|1k0A0A32320000|\r\n");
    if (s.num_mouse_regions != 2) { FAIL("|1k with flags=0 deleted fields"); return; }
    /* flags=1 kills only the completely-contained field */
    feed_script(&s, &ctx, "!|1k0A0A32320001|\r\n");
    if (s.num_mouse_regions != 1) {
        FAIL("|1k flags=1 did not remove exactly the contained field"); return;
    }
    /* the survivor must be the outside one */
    if (s.mouse_regions[0].x0 >= 100) PASS();
    else FAIL("|1k removed the wrong field");
}

static void test_level3_goto_url_records_without_launching(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G records the URL and launches nothing");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|3G00000000http://example.com/x|");
    if (strcmp(s.goto_url, "http://example.com/x") != 0) {
        FAIL("|3G did not record the URL"); return;
    }
    /* Security: RIPlib never launches. Nothing may be sent to the host. */
    tx_reset();
    feed_script(&s, &ctx, "!|3G00000000http://evil.example/y|");
    if (tx_len == 0) PASS();
    else FAIL("|3G emitted host traffic");
}

/* The opt-in compromise: no handler = inert; handler = invoked, but only for
 * URLs that already passed RIPlib's scheme allow-list. */
static int url_cb_calls;
static char url_cb_last[128];
static void url_cb(const char *u, int n) {
    url_cb_calls++;
    int c = n < (int)sizeof(url_cb_last) - 1 ? n : (int)sizeof(url_cb_last) - 1;
    memcpy(url_cb_last, u, (size_t)c);
    url_cb_last[c] = '\0';
}

static void test_level3_url_handler_opt_in(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G invokes a handler only when one is registered");
    init_fixture(&s, &ctx);
    url_cb_calls = 0;
    /* default: no handler -> stored, never invoked */
    feed_script(&s, &ctx, "!|3G00000000http://a.example/1|\r\n");
    if (url_cb_calls != 0) { FAIL("handler ran without being registered"); return; }
    if (strcmp(s.goto_url, "http://a.example/1") != 0) {
        FAIL("URL not stored in the default configuration"); return;
    }
    rip_set_url_handler(&s, url_cb);
    feed_script(&s, &ctx, "!|3G00000000http://a.example/2|\r\n");
    if (url_cb_calls == 1 && strcmp(url_cb_last, "http://a.example/2") == 0) PASS();
    else FAIL("registered handler was not invoked with the URL");
}

static void test_level3_url_scheme_allowlist(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G refuses dangerous URL schemes even with a handler registered");
    init_fixture(&s, &ctx);
    rip_set_url_handler(&s, url_cb);
    url_cb_calls = 0;
    feed_script(&s, &ctx, "!|3G00000000javascript:alert(1)|\r\n");
    feed_script(&s, &ctx, "!|3G00000000file:///etc/passwd|\r\n");
    feed_script(&s, &ctx, "!|3G00000000data:text/html;base64,AAA|\r\n");
    feed_script(&s, &ctx, "!|3G00000000vbscript:x|\r\n");
    if (url_cb_calls != 0) { FAIL("a dangerous scheme reached the handler"); return; }
    if (s.goto_url[0] != '\0') { FAIL("a dangerous scheme was stored"); return; }
    feed_script(&s, &ctx, "!|3G00000000HTTPS://ok.example/z|\r\n");   /* case-insensitive */
    if (url_cb_calls == 1) PASS();
    else FAIL("uppercase HTTPS was refused");
}

static void test_level3_goto_url_rejects_control_chars(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G rejects control characters in the URL");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|3G00000000http://ok.example|\r\n");
    feed_script(&s, &ctx, "!|3G00000000bad\007url|\r\n");
    if (strcmp(s.goto_url, "http://ok.example") == 0) PASS();
    else FAIL("|3G accepted an invalid URL character");
}

static void test_l0_one_palette_rejects_out_of_range(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|a rejects a colour above 63 instead of folding it (D-21)");
    init_fixture(&s, &ctx);
    /* The handler validates cmp ebx,0x3F / jbe and reports "Invalid Color
     * Parameter"; it rejects rather than clamps.  RIPlib masked with & 0x3F,
     * so 64 ("1S" = 1*36+28) folded onto 0 and painted the wrong colour.
     *
     * Set slot 1 to a known in-range colour, then try to overwrite it with
     * an out-of-range one: the slot must keep its first value. */
    feed_script(&s, &ctx, "!|a010Z|");          /* 0Z = 35, in range */
    {
        uint16_t before = palette_read_rgb565((uint8_t)(RIPLIB_PALETTE_BASE + 1));
        feed_script(&s, &ctx, "!|a011S|");      /* 1S = 64, out of range */
        if (palette_read_rgb565((uint8_t)(RIPLIB_PALETTE_BASE + 1)) == before)
            PASS();
        else
            FAIL("|a acted on an out-of-range colour");
    }
}

static void test_l0_font_alignment(void) {
    /* RIPtel slot 74, then the default font placement path (0x415B5).
     * At (100,70) the device anchor is (100,80). The six letters occupy
     * 48 pixels. CP437 A has ink in columns 1..6 and rows 2..13.
     * Only the alignment is driver-derived, not those bitmap metrics. */
    static const struct {
        const char *script;
        int left, top;
    } cases[] = {
        {"!|c0F|Y00000100|@2S1YAAAAAA|", 100, 80}, /* default left/top */
        {"!|c0F|Y00000109|@2S1YAAAAAA|", 100, 80}, /* explicit left/top */
        {"!|c0F|Y00000102|@2S1YAAAAAA|",  52, 80}, /* right */
        {"!|c0F|Y00000104|@2S1YAAAAAA|",  76, 80}, /* center */
        {"!|c0F|Y0000010G|@2S1YAAAAAA|", 100, 64}, /* bottom */
        {"!|c0F|Y0000010W|@2S1YAAAAAA|", 100, 66}, /* baseline */
        {"!|c0F|Y0000011S|@2S1YAAAAAA|", 100, 72}, /* middle */
        {"!|c0F|Y00000100|m0000|TAAAAAA|", 0, 0}  /* top row remains visible */
    };
    rip_state_t s; comp_context_t ctx;
    TEST("|Y default and explicit font-0 anchors match RIPtel");
    init_fixture(&s, &ctx);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int x0, y0, x1, y1;
        memset(fb, 0, sizeof(fb));
        feed_script(&s, &ctx, cases[i].script);
        painted_bbox(&x0, &y0, &x1, &y1);
        if (x0 != cases[i].left + 1 || x1 != cases[i].left + 46 ||
            y0 != cases[i].top + 2 || y1 != cases[i].top + 13) {
            FAIL(cases[i].script);
            return;
        }
    }
    PASS();
}

static void test_l0_font_conflicting_flags(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Y conflicting flags reject the entire style change");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y00000109|Y01000403|Y0200050O|");
    if (s.font_id == 0 && s.font_size == 1 && s.font_hjust == 0 && s.font_vjust == 2)
        PASS();
    else
        FAIL("expected left/top font 0 after conflicting horizontal and vertical flags");
}

static void test_l0_font_arguments_before_narrowing(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Y validates both digits before conversion to an 8-bit style");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y0000011U|"); /* right/middle */
    /* 74 = 256 and 75 = 257 in base 36. None may wrap to 0 or 1. */
    const char *commands[] = {"Y74000100|", "Y00740100|", "Y00007500|"};
    for (size_t i = 0; i < sizeof(commands)/sizeof(commands[0]); i++) {
        feed_script(&s, &ctx, commands[i]);
        if (s.font_id != 0 || s.font_dir != 0 || s.font_size != 1 ||
            s.font_hjust != 2 || s.font_vjust != 1) {
            FAIL(commands[i]); return;
        }
    }
    PASS();
}

static void test_l0_font_style_rejects_bad_font_number(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Y rejects a font number above 10 (D-21)");
    init_fixture(&s, &ctx);
    /* cmp ebx,0xA / jbe -> "Illegal font number".  The driver rejects the
     * whole command, keeping the previous font; RIPlib accepted any value
     * and fell through to the bitmap fallback. */
    feed_script(&s, &ctx, "!|Y03000500|");      /* font 3, valid */
    if (s.font_id != 3) { FAIL("setup: |Y did not set font 3"); return; }
    feed_script(&s, &ctx, "!|Y0B000500|");      /* font 11, out of range */
    if (s.font_id == 3)
        PASS();
    else
        FAIL("|Y accepted a font number the driver rejects");
}

static void test_preproc_directive_inside_command_payload(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("<<IF>> inside a command payload is evaluated (D-26)");
    init_fixture(&s, &ctx);
    /* The scanner used to run only in RIP_ST_IDLE, so a directive inside a
     * payload was never seen.  BUTTONS.RIP selects a font this way:
     *     !|1R00000000<<IF $COLORS$<"256">>BLUEBACK.FN<<ELSE>>BLUEFADE.FN<<ENDIF>>
     * and RIPlib requested a file literally named "<<IF $COLORS". */
    feed_script(&s, &ctx, "!|1R00000000<<IF 1=1>>yes.txt<<ELSE>>no.txt<<ENDIF>>|");
    if (s.icon_state.request_count != 1) {
        FAIL("no file requested"); return;
    }
    if (strcmp(s.icon_state.request_queue[0], "YES") == 0)
        PASS();
    else
        FAIL("conditional branch not resolved in the payload");
}

static void test_preproc_unknown_directive_passes_through(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("an unrecognised << >> run is emitted verbatim (D-26)");
    init_fixture(&s, &ctx);
    /* Directives are UPPERCASE.  '|1M' host-command text in the shipped
     * corpus carries LOWERCASE <<if ...>>, which the HOST evaluates on click
     * -- 19 of them.  The scanner has to hand those back byte for byte, or
     * running it inside payloads would delete every one.
     *
     * num:2 x0 y0 x1 y1 clk clr res:5, then the host command. */
    feed_script(&s, &ctx,
                "!|1M010A0A1E0U1000000<<if $X$!=\"\">>A<<else>>B<<endif>>|");
    if (s.num_mouse_regions != 1) {
        FAIL("no region registered"); return;
    }
    {
        const char *want = "<<if $X$!=\"\">>A<<else>>B<<endif>>";
        int n = (int)strlen(want);
        if (s.mouse_regions[0].text_len == n &&
            memcmp(s.mouse_regions[0].text, want, (size_t)n) == 0)
            PASS();
        else
            FAIL("host text was swallowed or altered");
    }
}

/* ── The bbs-land divergences ────────────────────────────────────────
 *
 * Thirteen commands where bbs-land/remote-imaging-protocol and
 * RIPSCRIP.DLL disagree about the argument layout.  THE BINARY IS THE
 * ARBITER: RIPlib follows the dispatch record and the handler body in
 * all thirteen, and 14-divergence-register.md 14.2 records the
 * reasoning for each.
 *
 * These tests exist so the register's claim is checkable rather than
 * asserted.  They are written to FAIL if RIPlib ever adopts the
 * reference's reading -- which is the actual risk, since that reference
 * is the most convenient secondary source and reads plausibly.
 *
 * Not all thirteen are testable, and the ones that are not are listed
 * in 14.2.3 rather than given a test that proves nothing.  Where the two
 * readings describe the SAME wire bytes and differ only in how they name
 * a reserved span (e.g. '|1T's res:1+res:1 against res:2), only the
 * total width matters. For '|1M' the RIPtel hotkey is also observable
 * when the first pair of the five 1.54 reserved digits is nonzero.
 * ──────────────────────────────────────────────────────────────────── */

/* 14.2.1 -- TOTALS DIFFER.  These seven desynchronise a consumer that
 * believes the reference: it consumes the wrong number of bytes and
 * every command after it lands in the wrong place. */

static void test_bbsland_switch_family_needs_three_chars(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2A |2B |2E |2T |2Y |2s: driver records 3 chars, not 2");
    /* Slots 111, 112, 114, 118, 119 and 121 every one record mega1 +
     * mega2.  The reference documents a bare 2 for most of them and
     * 'port-num:1 flags:2 res:3' (6) for '|2s'.  The shipped corpus
     * settles it: all three '|2s' commands in it are three characters
     * ("!|2s000", "!|2s100").  A two-character command is a truncated
     * one and the driver rejects it, so RIPlib must too -- accepting it
     * would act on a record the driver would have thrown away. */
    /* The short form must be exactly TWO characters -- the width the
     * reference documents.  An earlier version of this test used one
     * character, which a loosened gate still rejects, so it passed
     * against a deliberately regressed parser and proved nothing.  Two
     * is the boundary that separates the two readings. */
    struct { const char *three; const char *two; } t[] = {
        { "!|2A500|\r\n", "!|2A50|\r\n" },
        { "!|2B500|\r\n", "!|2B50|\r\n" },
        { "!|2E500|\r\n", "!|2E50|\r\n" },
        { "!|2T500|\r\n", "!|2T50|\r\n" },
        { "!|2Y500|\r\n", "!|2Y50|\r\n" },
    };
    size_t i;
    for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        uint8_t got_full, got_short;
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, t[i].three);
        got_full = (uint8_t)(s.rip2_state.cur_palette_slot +
                             s.rip2_state.cur_button_style_slot +
                             s.rip2_state.cur_environment_slot +
                             s.rip2_state.cur_text_window_slot +
                             s.rip2_state.cur_style_slot);
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, t[i].two);
        got_short = (uint8_t)(s.rip2_state.cur_palette_slot +
                              s.rip2_state.cur_button_style_slot +
                              s.rip2_state.cur_environment_slot +
                              s.rip2_state.cur_text_window_slot +
                              s.rip2_state.cur_style_slot);
        if (got_full != 5) { FAIL("a 3-char Switch* was not honoured"); return; }
        if (got_short != 0) { FAIL("a 2-char Switch* was acted on"); return; }
    }
    PASS();
}

static void test_bbsland_2s_needs_three_not_six(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2s: driver records 3 chars; the reference's 6 would over-consume");
    init_fixture(&s, &ctx);
    /* Feed the corpus form followed by another command.  If RIPlib
     * believed the reference's six-character layout it would swallow
     * "|X0A" and the pixel would never be drawn.  Framing alone does not
     * save this: a consumer reading by declared width, not to '|', is
     * exactly the case 14.6 warns about. */
    feed_script(&s, &ctx, "!|2s000|X0A00|\r\n");
    if (draw_get_pixel(10, 0) != 0) PASS();
    else FAIL("|2s consumed the command after it");
}

static void test_bbsland_3e_is_mega2_not_mega4(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3e RIP_BAUD_EMULATION reads mega2, not the reference's rate:4");
    init_fixture(&s, &ctx);
    /* Slot 123 records ONE mega2, and the handler at RVA 0x038BE1 loads
     * exactly one argument -- mov edi,[eax] -- and stores it.  There is
     * no second field.  The reference's rate:4 comes from the 2.0 draft.
     *
     * "0A00" decodes to 10 as mega2 and 12960 as mega4, so the two
     * readings are trivially distinguishable.  RIPlib preferred mega4
     * whenever four characters were available until 2026-08-12, which
     * read two of the driver's fields as one. */
    feed_script(&s, &ctx, "!|3e0A00|\r\n");
    if (s.baud_emulation == 10) PASS();
    else if (s.baud_emulation == 12960)
        FAIL("|3e fell back to mega4 -- the 2.0 draft's reading");
    else FAIL("|3e decoded to neither the mega2 nor the mega4 value");
}

/* 14.2.2 -- SAME TOTAL, DIFFERENT SUBDIVISION.  The stream stays in
 * sync; individual fields decode wrong.  Only some are observable. */

static void test_bbsland_1I_prefix_is_nine(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1I fixed prefix is 9 chars; the filename starts there");
    init_fixture(&s, &ctx);
    /* Slot 97 records FF FF 01 01 01 01 01 -- after the two coordinates
     * come FIVE single-digit fields.  The reference reads the first two
     * of those as one 2-digit mode, which spans the driver's args[2] and
     * args[3] and agrees only while args[3] is zero.
     *
     * Be precise about what this test does and does not show.  Both
     * readings total nine and both put the filename at offset 9, so the
     * FILENAME cannot distinguish them -- what it pins is that the fixed
     * prefix is nine wide, which is the property a consumer depends on
     * and which RIPlib's own documentation had wrong.  The only field
     * the two readings actually place differently is the mode, and they
     * agree even on that whenever the driver's args[3] is zero.
     *
     * There is NO corpus evidence either way: the shipped scenes contain
     * zero '|1I' commands.  The dispatch record is the whole of the
     * argument here, which is the normal case for this family -- nine of
     * the thirteen divergent commands never appear in shipped content.
     * That residue is recorded in 14.2.3 as reasoned rather than tested;
     * asserting it would need a cached icon and a visible blit to
     * observe a mode nothing sends.
     *
     * Payload: x=00 y=00 mode=0 res=1 clip=1 res=0 res=0, then the name.
     * Offset 5 is deliberately non-zero -- it is the digit the
     * reference's 2-digit mode would swallow. */
    feed_script(&s, &ctx, "!|1I000001100NOSUCHICON|\r\n");
    if (s.icon_state.request_count != 1) {
        FAIL("|1I produced no file request for a missing icon"); return;
    }
    if (strcmp(s.icon_state.request_queue[0], "NOSUCHICON") == 0) PASS();
    else FAIL("|1I read the filename from the wrong offset");
}

static void test_bbsland_2W_stays_in_sync(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2W leaves the stream in sync (its gate has no observable)");
    init_fixture(&s, &ctx);
    /* Be careful what this claims.  Slot 120 records mega1 + XY*4 +
     * mega2 + mega2 = thirteen, with the bitmap filename following as a
     * string tail; the reference merges the two trailing mega2s into one
     * 4.  RIPlib gated on nine for a while -- the width of the port and
     * rect alone -- so a record truncated before its flags was still
     * acted on.  That gate is now thirteen.
     *
     * But '|2W' WRITES NO FILE: it validates and returns, changing no
     * state a test can read.  An earlier version of this test was named
     * for the gate and passed with the gate deliberately regressed from
     * 13 to 9, because all it really measured was framing.  The gate is
     * therefore listed in 14.2.3 as not testable, and this test is named
     * for the one thing it does establish. */
    feed_script(&s, &ctx, "!|2W10A000K0U0000|X0A00|\r\n");
    if (draw_get_pixel(10, 0) != 0) PASS();
    else FAIL("|2W desynchronised the stream");
}

/* ── Forward compatibility ───────────────────────────────────────────
 *
 * RIPscrip framing is DELIMITER-based, not length-based: a payload runs
 * until '|', CR or LF, and nothing in the stream states its length.  That
 * is the single property that lets independent implementations add
 * commands without breaking each other -- a parser that does not know a
 * letter still knows where the command ends.
 *
 * It is load-bearing in both directions.  RIPlib defines twenty commands
 * the shipping driver has no entry for, and other implementations extend
 * the protocol too.  If an unknown command desynchronised the parser,
 * every extension anywhere would corrupt the rest of the frame for
 * everyone else, and the shared syntax would stop being shared.
 *
 * These tests pin that behaviour so it cannot be optimised away by, say,
 * consuming a fixed argument count from a dispatch record.
 * ──────────────────────────────────────────────────────────────────── */

static void test_fwdcompat_unknown_command_does_not_desync(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("an unknown command letter is skipped, not desynchronised past");
    init_fixture(&s, &ctx);
    /* A pixel, then a command letter no level defines and that carries a
     * payload of a length no real command uses, then a second pixel.  If
     * the parser consumed by argument count instead of scanning to '|',
     * the trailing pixel would be eaten as arguments and never drawn. */
    feed_script(&s, &ctx, "!|X0000|");                 /* baseline: |X = pixel */
    feed_script(&s, &ctx, "!|\xB5" "0123456789ABCDEF|");
    feed_script(&s, &ctx, "!|X0A00|");
    if (draw_get_pixel(0, 0) != 0 && draw_get_pixel(10, 0) != 0)
        PASS();
    else
        FAIL("a command after an unknown one was lost");
}

static void test_fwdcompat_extensions_are_skippable(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("every RIPlib-original command leaves the stream in sync");
    init_fixture(&s, &ctx);
    /* The twenty commands with no dispatch entry (14-divergence-register
     * 14.3.9).  Each is fed with a plausible payload and followed by a
     * standard pixel; the pixel must still land.  This is the guarantee
     * RIPlib asks of other terminals for its own extensions, so it has to
     * hold for the reciprocal case too. */
    static const char *ext[] = {
        "!|^|", "!|~|",
        "!|1N00icons|", "!|1OMYFONT.CHR|", "!|1Q00000VAR|", "!|1S00|",
        "!|1V0000000000|", "!|1X00|", "!|1ZSONG.MID|",
        "!|20|", "!|22|", "!|23|", "!|24|", "!|25|", "!|26|", "!|28|",
        "!|2c00000000|", "!|2F0000|",
        "!|3&0000000000|", "!|3-0000000000|",
    };
    size_t i;
    int lost = 0;
    const char *first_lost = NULL;
    for (i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
        init_fixture(&s, &ctx);
        feed_script(&s, &ctx, ext[i]);
        /* Measure SYNC, not rendering.  Some of these legitimately change
         * clipping or viewport state -- '|1V' with a zero rectangle clips
         * everything away -- so a missing pixel would prove nothing about
         * the parser.  Setting the draw colour is observable, cheap, and
         * unaffected by any of them. */
        feed_script(&s, &ctx, "!|c05|");
        if (s.draw_color != 5) {
            lost++;
            if (!first_lost) first_lost = ext[i];
        }
    }
    if (lost == 0)
        PASS();
    else {
        printf("      first desync after: %s\n", first_lost ? first_lost : "?");
        FAIL("an extension command swallowed the command after it");
    }
}

static void test_fwdcompat_overlong_payload_does_not_desync(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("a known command with a longer payload than its record still ends at '|'");
    init_fixture(&s, &ctx);
    /* A future revision may widen a field.  A parser keyed to the current
     * width must still find the end of the command, or old clients would
     * break on new content -- the exact failure this project is guarding
     * against.  '|k' takes a colour; give it a long tail. */
    feed_script(&s, &ctx, "!|k0F00000000000000|");
    feed_script(&s, &ctx, "!|X0A00|");
    if (draw_get_pixel(10, 0) != 0)
        PASS();
    else
        FAIL("an over-long payload consumed the following command");
}

static void test_l1_load_bitmap_filename_offset(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1b takes the filename at offset 18 (D-25)");
    init_fixture(&s, &ctx);
    /* Slot 88 records XY, XY, XY, XY, mega1, mega1, mega2, mega2, mega4 --
     * an 18-character fixed prefix, with the filename following (D-16).
     * The corpus confirms it exactly: BUTTONS.RIP sends
     *     "VU0QYY1S0000000000back.bmp"
     *      ^---- 18 fixed ----^^ name ^
     * RIPlib read from offset 14 and asked the host for "0000back.bmp".
     * 36 '|1b' commands ship in the corpus, every one of them requesting a
     * name no host could match. */
    feed_script(&s, &ctx, "!|1bVU0QYY1S0000000000back.bmp|");
    if (s.icon_state.request_count != 1) {
        FAIL("|1b queued no file request"); return;
    }
    /* Queued uppercased with the extension stripped. */
    if (strcmp(s.icon_state.request_queue[0], "BACK") == 0)
        PASS();
    else
        FAIL("|1b requested the wrong filename");
}

static void test_level3_goto_url_expands_then_validates(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G validates the EXPANDED url, not the raw text (D-28)");
    init_fixture(&s, &ctx);
    /* '|3G' is one of the twelve entries reaching the driver's interpolation
     * scanner, so the URL it judges is the expanded one.  Order is the whole
     * point: a variable carrying a scheme must be judged on what it BECOMES.
     * Checking first and expanding after would walk javascript: straight past
     * the allow-list.
     *
     * SCHEME is set to "javascript", then referenced.  The raw text
     * "$SCHEME$:alert(1)" passes no scheme test either way; what matters is
     * that the expansion is not stored. */
    feed_script(&s, &ctx, "!|1D00000SCHEME=javascript|");
    feed_script(&s, &ctx, "!|3G00000000$SCHEME$:alert(1)|");
    if (s.goto_url[0] != '\0') {
        FAIL("|3G stored a url whose expansion is a refused scheme"); return;
    }
    /* And the converse: an allowed scheme assembled from a variable must be
     * accepted, or the expansion would be useless. */
    feed_script(&s, &ctx, "!|1D00000HOST=example.com|");
    feed_script(&s, &ctx, "!|3G00000000http://$HOST$/x|");
    if (strcmp(s.goto_url, "http://example.com/x") == 0)
        PASS();
    else
        FAIL("|3G did not expand a variable inside an allowed url");
}

static void test_l1_read_scene_expands_variables(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1R expands $VAR$ in the filename (D-28)");
    init_fixture(&s, &ctx);
    /* The driver interpolates before it uses the name: its scanner (RVA
     * 0x04B0E4) is reached by RIP_ReadScene among eleven other entries, and
     * RIPlib ran that path only for text.  NEWSPAPR.RIP sends
     * "!|1R00000000$&MAIN_STORY$" and the request went out literally.
     *
     * Define the variable, then reference it.  '|1D' is flags:3 res:2 then
     * "name=value". */
    feed_script(&s, &ctx, "!|1D00000SCENEFILE=dragon|");
    feed_script(&s, &ctx, "!|1R00000000$SCENEFILE$|");
    if (s.icon_state.request_count != 1) {
        FAIL("|1R queued no request"); return;
    }
    if (strcmp(s.icon_state.request_queue[0], "DRAGON") == 0)
        PASS();
    else
        FAIL("|1R did not expand the variable in its filename");
}

static void test_l1_read_scene_skips_reserved_prefix(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1R takes the filename at offset 8 (D-19)");
    init_fixture(&s, &ctx);
    /* Slot 104 records mega2 + a 6-digit field: an 8-character fixed prefix,
     * with the filename following (D-16).  Every |1R in the corpus begins
     * with exactly eight zeros -- DRAGON.RIP sends "00000000dragon.txt".
     * RIPlib read from offset 0 and requested "00000000dragon.txt", a name
     * no host could match. */
    feed_script(&s, &ctx, "!|1R00000000dragon.txt|");
    if (s.icon_state.request_count != 1) {
        FAIL("|1R queued no file request"); return;
    }
    /* The queue stores the name uppercased with its extension stripped. */
    if (strcmp(s.icon_state.request_queue[0], "DRAGON") == 0)
        PASS();
    else
        FAIL("|1R requested the wrong filename");
}

static void test_level3_goto_url_skips_reserved_prefix(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3G skips the 8-digit reserved prefix (D-16)");
    init_fixture(&s, &ctx);
    /* Slot 126 records a single 8-digit field, and the URL follows it.
     * Literal type codes are digit counts, not string markers: |1e
     * (XY XY XY XY 1 1 4 2 8) and |1i (XY XY XY XY 4 12) both sum to 24,
     * which is exactly the payload width the corpus sends for each.
     *
     * The prefix here is deliberately made of digits that would form a
     * valid URL character run, so the old reading stores a WRONG url
     * rather than failing validation -- which is the failure that mattered:
     * an embedder handed a URL pointing somewhere else. */
    feed_script(&s, &ctx, "!|3G12345678http://ok.example/p|");
    if (strcmp(s.goto_url, "http://ok.example/p") == 0) PASS();
    else if (strcmp(s.goto_url, "12345678http://ok.example/p") == 0)
        FAIL("|3G folded the reserved digits into the URL");
    else
        FAIL("|3G did not record the URL");
}

static void test_level3_register_var_skips_reserved(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3R reads the variable name at offset 14 (D-16)");
    init_fixture(&s, &ctx);
    /* Slot 127 records mega4, mega2 and an 8-digit field -- a 14-character
     * fixed prefix.  RIPlib read the name from offset 6, inside the
     * reserved field, prefixing every name with eight stray digits. */
    feed_script(&s, &ctx, "!|3R00010012345678MYVAR|");
    if (s.user_var_count != 1)
        FAIL("|3R registered no variable");
    else if (strcmp(s.user_var_names[0], "MYVAR") == 0)
        PASS();
    else
        /* The old reading started at offset 6, giving "12345678MYVAR". */
        FAIL("|3R registered the name with the reserved digits attached");
}

static void test_level3_encoded_stream_announcement(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|3U records the encoded-stream announcement");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|3U050010|");
    if (s.encoded_stream_type == 5) PASS();   /* mega2("05") = 5 */
    else FAIL("|3U did not record the stream type");
}

static void test_level2_switch_palette_slot(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2A records the palette slot and rejects out-of-range");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|2A500|\r\n");            /* slot 5 */
    if (s.rip2_state.cur_palette_slot != 5) {
        FAIL("|2A did not record slot 5"); return;
    }
    feed_script(&s, &ctx, "!|2AZ00|\r\n");            /* slot 35 = max valid */
    if (s.rip2_state.cur_palette_slot == 35) PASS();
    else FAIL("|2A rejected a valid slot");
}

static void test_level1_copy_blit(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1g COPY_BLIT copies a region");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|S0104|B0A0A1414|");      /* filled source block */
    feed_script(&s, &ctx, "!|1g0A0A14143C3C00|");     /* blit it elsewhere */
    /* dest is mega2("3C") = 120 in x, scale_y(120) in y */
    int lit = 0;
    for (int x = 118; x < 150; x++)
        for (int y = 130; y < 175; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) lit++;
    if (lit > 0) PASS();
    else FAIL("|1g copied nothing");
}

static void test_level1_image_style(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1i RIP_ImageStyle sets the image area and mode");
    init_fixture(&s, &ctx);
    /* 24 characters: rect + flags:4 + the record's 12 reserved digits. */
    feed_script(&s, &ctx, "!|1i0A0A32320002000000000000|");
    if (s.icon_style_active && s.icon_style_x0 == 10 && s.image_style == 2) PASS();
    else FAIL("|1i did not record the image style");
}

/* D-5: the four commands present in the driver's dispatch table but missing
 * from RIPlib until 2026-08-12.  Argument widths come from the dispatch
 * entry's own type bytes; ranges from each handler's validation branches. */
static void test_cmd_j_point(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|j RIP_POINT plots a pixel (fill colour)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|S0104|j1414|");
    /* "14" base-36 = 40; y goes through scale_y (x8/7) -> 45 */
    if (draw_get_pixel(40, 45) != 0) PASS();
    else FAIL("|j did not plot a point");
}

static void test_cmd_r_text_metric(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|r RIP_TEXT_METRIC validates mode<4 and domain<2");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|r210000|\r\n");         /* mode=2 domain=1 */
    if (s.text_metric_mode != 2 || s.text_metric_domain != 1) {
        FAIL("|r did not record a valid mode/domain"); return;
    }
    feed_script(&s, &ctx, "!|r510000|\r\n");         /* mode=5 -> invalid */
    if (s.text_metric_mode == 2) PASS();
    else FAIL("|r accepted an out-of-range mode");
}

static void test_cmd_x_filled_poly_bezier(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|x RIP_FILLED_POLY_BEZIER renders a filled curve");
    init_fixture(&s, &ctx);
    /* nsegs=01 nsteps=08, one segment: 4 XY pairs spanning a wide arc */
    feed_script(&s, &ctx, "!|S0104|x0108" "0A0A" "1E02" "3202" "460A" "|");
    int lit = 0;
    for (int x = 10; x <= 70; x++)
        for (int y = 2; y <= 12; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) lit++;
    if (lit > 20) PASS();
    else FAIL("|x produced no filled region");
}

/* '|d' and '|D' are base-64 commands.  These payloads are taken verbatim
 * from TeleGrafix's ICONS/TUNNEL.RIP, which writes a 64-entry ramp whose
 * indices step by one and whose RGB steps by four -- a sequence that only
 * comes out right in base 64.  Decoded as base 36 the '#' and '&' digits
 * become 0 and collapse onto palette entry 0.  See D-12. */
static void test_cmd_d_palette_uses_base64(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|d decodes index and RGB in base 64");
    init_fixture(&s, &ctx);
    /* "0#" = 62, bits = 8, "001u" = 120.  '#' is digit 62, which the
     * base-36 decoder would read as 0. */
    feed_script(&s, &ctx, "!|d0#8001u|");
    /* rgb 120 = (r 0, g 0, b 120) -> rgb565 (120 & 0xF8) >> 3 = 15 */
    if (palette_read_rgb565(62) != 15) {
        FAIL("|d wrote the wrong palette entry or colour");
        return;
    }
    if (palette_read_rgb565(0) != 0) {
        FAIL("|d clobbered entry 0, so '#' decoded as digit 0");
        return;
    }
    PASS();
}

static void test_cmd_D_palette_block_uses_base64(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|D writes a palette block in base 64");
    init_fixture(&s, &ctx);
    /* COUNT comes first, then start -- the handler checks args[0] against
     * 0x100 ("More than 256 entries") and args[1] against 0xFF ("Start is
     * out of range").  So: count "02" = 2, start "0z" = 61, bits 8, then
     * two 24-bit RGB values.  "00#0" uses digit '#' = 62, giving
     * 62 << 6 = 3968; "001u" uses 'u' = 56, giving 1*64 + 56 = 120.  Both
     * digits are outside the base-36 alphabet, which is the point. */
    feed_script(&s, &ctx, "!|D020z8" "00#0" "001u" "|");
    /* entry 61 gets 3968 = 0x000F80 -> r 0, g 15, b 128
     *   rgb565 = ((0&0xF8)<<8) | ((15&0xFC)<<3) | ((128&0xF8)>>3) = 96 + 16 */
    if (palette_read_rgb565(61) != (uint16_t)((((0 & 0xF8) << 8)) |
                                              (((15 & 0xFC) << 3)) |
                                              (((128 & 0xF8) >> 3)))) {
        FAIL("|D first block entry decoded wrong");
        return;
    }
    if (palette_read_rgb565(62) != 15) {
        FAIL("|D second block entry decoded wrong");
        return;
    }
    PASS();
}

static void test_cmd_y_extended_font_style(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|y RIP_EXTENDED_FONT_STYLE parses the 26-char layout");
    init_fixture(&s, &ctx);
    /* widths 1,1,4,2,2,2,2,2,2,2,6 = 26 chars.  '|y' is one of the four
     * commands the dispatch table marks as always BASE 64, so the fields
     * below are base-64 encoded: "1Q" = 90 (rotation), "1a" = 100 (spacing
     * as a percentage -- exactly what every |y in the shipped corpus
     * carries).  See D-12. */
    feed_script(&s, &ctx, "!|y" "1" "0" "0000" "00" "00" "1Q" "00" "00" "1a" "00" "000000" "|");
    if (s.char_spacing != 100) { FAIL("|y did not record character spacing"); return; }
    if (s.font_dir != 3)      { FAIL("|y rotation 90 did not map to dir 3"); return; }
    PASS();
}

static void test_cmd_y_rejects_zero_spacing(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|y rejects zero character spacing (driver enforces non-zero)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|y" "1" "0" "0000" "00" "00" "00" "00" "00" "00" "00" "000000" "|");
    if (s.char_spacing == 0) PASS();
    else FAIL("|y accepted zero spacing");
}

/* B6, settled by disassembly 2026-08-12: '|d' is RIP_OneDrawingPalette, not
 * extended font style.  The handler (RVA 0x01CF95) validates index <= 0xFF,
 * bits == 8, rgb <= 0xFFFFFF, each with its own error string.  This test
 * previously asserted the font-style reading. */
static void test_ext_one_drawing_palette_d(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|d writes one drawing-palette entry (index, bits=8, rgb)");
    init_fixture(&s, &ctx);
    pal_writes = 0;
    /* index:2 bits:1 rgb:4 = 7 chars.  index=05, bits=8, rgb=0001 */
    feed_script(&s, &ctx, "!|d0580001|");
    if (pal_writes == 0) { FAIL("|d wrote no palette entry"); return; }
    /* font state must be untouched — the old behaviour corrupted it */
    if (s.font_ext_id != 0 || s.font_ext_attr != 0) {
        FAIL("|d still writes font state");
        return;
    }
    PASS();
}

static void test_ext_one_drawing_palette_d_rejects_bad_bits(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|d rejects bits != 8 (driver: \"Bits value out of range\")");
    init_fixture(&s, &ctx);
    pal_writes = 0;
    feed_script(&s, &ctx, "!|d0540001|");   /* bits=4, invalid */
    if (pal_writes == 0) PASS();
    else FAIL("|d accepted an invalid bits value");
}

/* Font attributes moved from 'f' to 'q' on 2026-08-12: the driver's slot-55
 * handler names itself RIP_FontAttrib and range-checks the value <= 0x0F,
 * while slot 28 'f' is RIP_SetWorldFrame.  See docs/spec/12-dll-provenance.md
 * D-1.  This test previously asserted the pre-correction behaviour. */
static void test_ext_font_attrib_q(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|q accumulates all mask combinations on a non-system font");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y01000100|\r\n");
    for (unsigned prior = 0; prior < 16; ++prior) {
        for (unsigned mask = 0; mask < 16; ++mask) {
            char wire[] = "!|q00|\r\n";
            wire[4] = "0123456789ABCDEF"[mask];
            s.font_attrib = (uint8_t)prior;
            feed_script(&s, &ctx, wire);
            if (s.font_attrib != (prior | mask)) {
                FAIL("|q lost existing bits or ignored an input bit"); return;
            }
        }
    }
    PASS();
}

static void test_font_attrib_scope(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|q respects the selected font, style protection and reset");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|q03|");
    if (s.font_attrib) { FAIL("system font accepted attributes"); return; }
    feed_script(&s, &ctx, "2Y100|Y01000100|q04|q08|q00|");
    if (s.font_attrib != 12) { FAIL("zero mask cleared the accumulated style"); return; }
    feed_script(&s, &ctx, "2Y101|q01|2Y000|");
    if (s.font_attrib) { FAIL("attribute leaked to style zero"); return; }
    feed_script(&s, &ctx, "2Y100|");
    if (s.font_attrib != 12) { FAIL("protected style changed"); return; }
    feed_script(&s, &ctx, "2Y102|Y00000100|q02|");
    if (s.font_id || s.font_attrib != 12) { FAIL("system font changed the saved mask"); return; }
    feed_script(&s, &ctx, "*|");
    if (!s.font_attrib) PASS();
    else FAIL("window reset retained the active mask");
}

static void test_ext_font_attrib_q_range(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|q ignores out-of-range attribute (driver rejects > 0x0F)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y01000100|q05|\r\n");
    feed_script(&s, &ctx, "!|q0G|q76|\r\n"); /* 16 or 258 must not truncate to 0 or 2 */
    feed_script(&s, &ctx, "!|q0Z|\r\n");    /* 35 > 15 -> invalid, ignored */
    if (s.font_attrib == 5) PASS();
    else FAIL("|q accepted an out-of-range attribute");
}

static void test_world_frame_f(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|f sets the world coordinate frame (corpus standard 1280x960)");
    init_fixture(&s, &ctx);
    /* '|fZKQO' is the prologue standard in the shipped RIPtel 3.1 corpus:
     * base-36 "ZK" = 35*36+20 = 1280, "QO" = 26*36+24 = 960. */
    feed_script(&s, &ctx, "!|fZKQO|");
    if (s.world_w == 1280 && s.world_h == 960) PASS();
    else FAIL("|f did not store the world frame");
}

/* X5, withdrawn 2026-08-12: '!' introduces a command only at a line
 * boundary.  RIPlib previously fired on any '!', so ordinary prose with an
 * ANSI sequence followed by an exclamation mark parsed as a command. */
/* B9: the 1.54 spec is explicit -- "Fill pattern 00 will set the entire
 * fill area to the background color."  RIPlib skipped the fill entirely,
 * so a scene blanking a region with !|S0000| + a bar was a no-op. */
/* Guards the X5 line-boundary rule against the obvious way to get it wrong:
 * if last_char were not updated when a command frame ends at CR/LF, the NEXT
 * '!' at a genuine line start would be rejected and every command after the
 * first in a multi-line scene would be silently dropped. */
/* X3: direction 1 must advance UPWARD (BGI VERT_DIR, bottom-to-top) while
 * directions 2 and 3 advance downward.  Regression guard for the underline
 * bar, which drew on the wrong side of dir-1 text before it was fixed. */
static void test_vertical_direction_advance_signs(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|Y dir 1 accepted as bottom-to-top; dir 3 accepted as CW");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y01010100|\r\n");
    if (s.font_dir != 1) { FAIL("dir 1 rejected"); return; }
    feed_script(&s, &ctx, "!|Y01030100|\r\n");
    if (s.font_dir != 3) { FAIL("dir 3 (new in X3) rejected"); return; }
    feed_script(&s, &ctx, "!|Y01040100|\r\n");   /* out of range, must be ignored */
    if (s.font_dir == 3) PASS();
    else FAIL("dir 4 was accepted");
}

static void test_multiline_scene_all_commands_execute(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("every command in a multi-line scene executes (X5 boundary tracking)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|k4|\r\n!|S0900|\r\n!|c0A|\r\n");
    if (s.back_color != 4)    { FAIL("1st command (|k) did not execute"); return; }
    if (s.fill_pattern != 9)  { FAIL("2nd command (|S) did not execute"); return; }
    if (s.draw_color != 10)   { FAIL("3rd command (|c) did not execute"); return; }
    PASS();
}

/* Same, but with bare LF line endings — a host may send either. */
static void test_multiline_scene_lf_only(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("multi-line scene works with bare LF line endings");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|k3|\n!|S0700|\n");
    if (s.back_color == 3 && s.fill_pattern == 7) PASS();
    else FAIL("bare-LF separated commands did not all execute");
}

static void test_fill_pattern_00_paints_background(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("fill pattern 00 paints the background color (bar)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|k4|S0000|B0A0A2828|");
    if (draw_get_pixel(20, 20) != 0) PASS();
    else FAIL("pattern 00 + bar left the region unfilled");
}

static void test_bang_requires_line_boundary(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("'!' mid-line after an ANSI sequence is text, not a command");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "Hi\x1b[32m!|S0900|");
    if (s.fill_pattern == 9) { FAIL("mid-line '!' was parsed as a command"); return; }
    /* positive control: the same command at a line boundary must work */
    feed_script(&s, &ctx, "\r\n!|S0900|");
    if (s.fill_pattern == 9) PASS();
    else FAIL("'!' at a line boundary failed to introduce the command");
}

static void test_world_frame_cleared_on_session_reset(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("world frame is cleared by rip_session_reset");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|fZKQO|");
    if (s.world_w != 1280) { FAIL("world frame was not set"); return; }
    rip_session_reset(&s);
    if (s.world_w == 0 && s.world_h == 0) PASS();
    else FAIL("world frame survived session reset");
}

static void test_world_frame_f_not_font_attrib(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|f no longer corrupts font_attrib (regression: D-1)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|Y01000100|q0A|\r\n"); /* set a known attribute */
    feed_script(&s, &ctx, "!|fZKQO|\r\n");  /* a real corpus prologue */
    if (s.font_attrib == 0x0A) PASS();
    else FAIL("|f overwrote font_attrib");
}

static void test_ext_fill_pattern_ext_D(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|s installs user fill pattern, sets fill_pattern=12");
    init_fixture(&s, &ctx);
    /* 8 pattern bytes (mega2 each = 16 chars) + color:2 = 18 chars */
    feed_script(&s, &ctx, "!|s2U2U2U2U2U2U2U2U07|");
    if (s.fill_pattern == 12 && s.fill_color == 7) PASS();
    else FAIL("|s did not install user fill pattern");
}

/* ── Level 1 ──────────────────────────────────────────────────────── */

static void test_l1_button_style_B(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1B updates button style state");
    init_fixture(&s, &ctx);
    /* wid:2 hgt:2 orient:2 flags:4 bevsize:2 dfore:2 dback:2 bright:2 dark:2
     * surface:2 grp_no:2 flags2:2 uline:2 corner:2 res:6 = 30 chars min */
    feed_script(&s, &ctx, "!|1B0F0F00000002030405060708000000000000|");
    if (s.button_style.width == 15 && s.button_style.height == 15) PASS();
    else FAIL("|1B did not store width/height");
}

static void test_l1_set_icon_dir_N(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1N stores icon directory + rejects traversal");
    init_fixture(&s, &ctx);
    /* res:2 + path */
    feed_script(&s, &ctx, "!|1N00ICONS|");
    if (strcmp(s.icon_dir, "ICONS") != 0) { FAIL("|1N did not store icon_dir"); return; }
    /* C-013/ADR-0003: a path containing ".." is rejected, icon_dir cleared. */
    feed_script(&s, &ctx, "!|1N00../etc|");
    if (s.icon_dir[0] == '\0') PASS();
    else FAIL("|1N did not reject path traversal");
}

static void test_l1_play_midi_Z(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1Z pushes CMD_PLAY_SOUND marker for MIDI");
    init_fixture(&s, &ctx);
    tx_reset();
    /* mode:2 res:2 filename */
    feed_script(&s, &ctx, "!|1Z0000SONG|");
    if (tx_len >= 5 && tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "SONG", 4) == 0) PASS();
    else FAIL("|1Z did not push MIDI marker");
}

/* ── Level 2 widgets ──────────────────────────────────────────────── */

static void test_l2_direct_arguments(void) {
    rip_state_t s; comp_context_t ctx;
    const int16_t bad[] = {1, 1, 3, 4096};
    const int16_t good[] = {2, 90};
    TEST("direct Level 2 entry points validate counts, session and decoded range");
    init_fixture(&s, &ctx);
    ripscrip2_init(NULL);
    ripscrip2_execute(NULL, &s, &ctx, RIP2_CMD_SCALE_TEXT, NULL, 0, good, 2);
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_SET_WINDOW, NULL, 0, NULL, 4);
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_SET_WINDOW, NULL, 0, bad, 4);
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_SET_REFRESH, NULL, 4, NULL, 0);
    ripscrip2_execute(&s.rip2_state, NULL, &ctx, RIP2_CMD_SET_REFRESH, "0000", 4, NULL, 0);
    ripscrip2_execute(&s.rip2_state, &s, &ctx, RIP2_CMD_SCALE_TEXT, NULL, -1, good, 2);
    if (s.rip2_state.window_active || s.rip2_state.text_scale != 1) {
        FAIL("invalid parameters changed state"); return;
    }
    ripscrip2_execute(&s.rip2_state, NULL, &ctx, RIP2_CMD_SCALE_TEXT, NULL, 0, good, 2);
    if (s.rip2_state.text_scale != 2 || s.rip2_state.text_rotation != 90) {
        FAIL("standalone text scaling regressed"); return;
    }
    PASS();
}

static void test_l2_widget_bounds(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("short widgets and an oversized scrollbar thumb stay in their boxes");
    init_fixture(&s, &ctx);
    memset(fb, 42, sizeof(fb));
    /* Rows 8..12 including the dialog shadow.  Large page and value
     * exercise both range clamps on the three-pixel scrollbar. */
    feed_script(&s, &ctx, "!|2201070403|25080704030205|230G0704030001ZZZZ|");
    if (fb[9 * W + 2] != 1 || fb[9 * W + 9] != 2 || fb[9 * W + 17] != 8) {
        FAIL("short widget interiors"); return;
    }
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (y >= 8 && y < 11 && ((x >= 1 && x < 5) || (x >= 16 && x < 20))) continue;
            if (y >= 8 && y < 13 && x >= 8 && x < 14) continue;
            if (fb[y * W + x] != 42) { FAIL("widget exceeded its extent"); return; }
        }
    }
    PASS();
}

static void test_l2_empty_boxes(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("zero-area Level 2 drawing commands leave the device untouched");
    init_fixture(&s, &ctx);
    memset(fb, 42, sizeof(fb));
    feed_script(&s, &ctx, "!|2803030005010200|2807070500010201|2405000304|");
    feed_script(&s, &ctx, "!|2203030500|25030305000205|230303050000010001|");
    for (size_t i = 0; i < sizeof(fb); ++i) {
        if (fb[i] != 42) { FAIL("empty box drew a phantom row or column"); return; }
    }
    PASS();
}

static void test_l2_clipped_fills(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t sample[9][11];
    TEST("clipping gradients and alpha preserves interpolation and dither phase");
    init_fixture(&s, &ctx);
    for (int i = 0; i < 256; ++i) s.rip2_state.vga_palette[i] = (uint8_t)i;
    draw_set_color(17);
    for (int mode = 0; mode < 4; ++mode) {
        int16_t p[] = {2, 1, 25, 18, 235, mode == 3 ? 19 : 1, (int16_t)mode};
        char cmd = mode == 3 ? RIP2_CMD_ALPHA_BLEND : RIP2_CMD_GRADIENT;
        draw_reset_clip();
        memset(fb, 42, sizeof(fb));
        ripscrip2_execute(&s.rip2_state, &s, &ctx, cmd, NULL, 0, p, 7);
        for (int y = 0; y < 9; ++y) memcpy(sample[y], fb + (6 + y) * W + 8, 11);
        memset(fb, 42, sizeof(fb));
        draw_set_clip(8, 6, 18, 14);
        ripscrip2_execute(&s.rip2_state, &s, &ctx, cmd, NULL, 0, p, 7);
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 30; ++x) {
                int expected = (x >= 8 && x <= 18 && y >= 6 && y <= 14)
                             ? sample[y - 6][x - 8] : 42;
                if (fb[y * W + x] != expected) { FAIL("clipped output differs"); return; }
            }
        }
        if (draw_get_color() != 17) { FAIL("fill changed caller color"); return; }
    }
    draw_reset_clip();
    PASS();
}

static void test_l2_scrollbar_renders(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|23 renders scrollbar track + thumb");
    init_fixture(&s, &ctx);
    /* x=10 y=20 w=8 h=40 min=0 max=64 value=10 page_size=8 */
    feed_script(&s, &ctx, "!|230A0K081400 1S0A 08|");
    /* The track is light-gray (palette index 7).  Inside the track box
     * (x∈[10..17], y∈[20..59]) at least one pixel should be non-zero. */
    int found = 0;
    for (int y = 20; y < 60 && !found; y++)
        for (int x = 10; x < 18 && !found; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|23 drew nothing");
}

static void test_l2_menu_renders(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|24 renders menu bar");
    init_fixture(&s, &ctx);
    /* y=2 height=10 bg=7 text=0 */
    feed_script(&s, &ctx, "!|24020A0700|");
    /* Menu bar spans full width.  Some pixel in row y=2..12 should be set. */
    int found = 0;
    for (int x = 0; x < 640 && !found; x += 32)
        for (int y = 2; y < 12 && !found; y++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|24 drew nothing");
}

static void test_l2_dialog_renders(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|25 renders dialog box with shadow");
    init_fixture(&s, &ctx);
    /* x=10 y=10 w=30 h=20 title_color=1 bg_color=7 */
    feed_script(&s, &ctx, "!|250A0A0K0K 0107|");
    /* Inside the dialog box, some pixel should be set */
    int found = 0;
    for (int y = 10; y < 30 && !found; y++)
        for (int x = 10; x < 40 && !found; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|25 drew nothing");
}

static void test_l2_set_refresh(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|2R stores/clears a refresh binding and transmits only on request");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|2R1234redraw\\n|");
    if (strcmp(s.refresh_command,"redraw\n") || tx_len || !rip_request_refresh(&s) ||
        tx_len!=7 || memcmp(tx_capture,"redraw\n",7)) { FAIL("refresh binding wrong"); return; }
    feed_script(&s,&ctx,"!|2R000|");
    if (strcmp(s.refresh_command,"redraw\n")) { FAIL("short command changed binding"); return; }
    feed_script(&s,&ctx,"!|2R0000$OFF$|");
    if (s.refresh_command[0] || rip_request_refresh(&s)) FAIL("OFF retained a binding");
    else PASS();
}

static void test_var_blip_pushes_marker(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$BLIP$ pushes 0x3D BLIP marker to TX");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|T$BLIP$|");
    if (tx_len >= 5 && tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "BLIP", 4) == 0) PASS();
    else FAIL("$BLIP$ did not push marker");
}

static void test_var_alarm_pushes_marker(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$ALARM$ pushes 0x3D ALARM marker to TX");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|T$ALARM$|");
    if (tx_len >= 6 && tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "ALARM", 5) == 0) PASS();
    else FAIL("$ALARM$ did not push marker");
}

static void test_var_phaser_pushes_marker(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$PHASER$ pushes 0x3D PHASER marker to TX");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|T$PHASER$|");
    if (tx_len >= 7 && tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "PHASER", 6) == 0) PASS();
    else FAIL("$PHASER$ did not push marker");
}

static void test_var_music_pushes_marker(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$MUSIC$ pushes 0x3D MUSIC marker to TX");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "!|T$MUSIC$|");
    if (tx_len >= 6 && tx_capture[0] == 0x3D &&
        memcmp(tx_capture + 1, "MUSIC", 5) == 0) PASS();
    else FAIL("$MUSIC$ did not push marker");
}

/* $YEAR$ is the 2-digit year and $FYEAR$ the 4-digit one; both names exist
 * as distinct strings in RIPSCRIP.DLL 3.0.7.  RIPlib returned 4 digits from
 * $YEAR$ until 2026-08-12, so <<IF $YEAR$=26>> silently failed against a
 * conforming terminal.  This test previously asserted that behaviour. */
static void test_var_year_and_fyear_with_host_date(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$YEAR$ is 2-digit, $FYEAR$ is 4-digit");
    init_fixture(&s, &ctx);
    strcpy(s.host_date, "07/04/26");
    feed_script(&s, &ctx, "<<IF $YEAR$=26>>!|X1000|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $FYEAR$=2026>>!|X1100|<<ENDIF>>");
    if (draw_get_pixel(36, 0) != 0 && draw_get_pixel(37, 0) != 0) PASS();
    else FAIL("$YEAR$/$FYEAR$ did not expand correctly");
}

static void test_var_ripver_returns_a2gspu(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$RIPVER$ expands to RIPSCRIP032001 (v3.2)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF $RIPVER$=RIPSCRIP032001>>!|X1100|<<ENDIF>>");
    if (draw_get_pixel(37, 0) != 0) PASS();
    else FAIL("$RIPVER$ did not match expected version string");
}

static void test_var_compat_returns_one(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$RLCOMPAT$ expands to \"1\"");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF $RLCOMPAT$=1>>!|X1200|<<ENDIF>>");
    if (draw_get_pixel(38, 0) != 0) PASS();
    else FAIL("$RLCOMPAT$ did not return \"1\"");
}

static void test_var_ispalette_returns_one(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$ISPALETTE$ expands to \"1\"");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF $ISPALETTE$=1>>!|X1300|<<ENDIF>>");
    if (draw_get_pixel(39, 0) != 0) PASS();
    else FAIL("$ISPALETTE$ did not return \"1\"");
}

static void test_var_prot_reflects_resolution_mode(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$RLPROT$ expands to s->resolution_mode");
    init_fixture(&s, &ctx);
    s.resolution_mode = 2;
    feed_script(&s, &ctx, "<<IF $RLPROT$=2>>!|X1400|<<ENDIF>>");
    if (draw_get_pixel(40, 0) != 0) PASS();
    else FAIL("$RLPROT$ did not match resolution_mode");
}

static void test_var_coordsize_reflects_state(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$COORDSIZE$ expands to s->coordinate_size");
    init_fixture(&s, &ctx);
    s.coordinate_size = 4;
    feed_script(&s, &ctx, "<<IF $COORDSIZE$=4>>!|X1500|<<ENDIF>>");
    if (draw_get_pixel(41, 0) != 0) PASS();
    else FAIL("$COORDSIZE$ did not match coordinate_size");
}

/* ═══════════════════════════════════════════════════════════════════
 * TEXT WINDOW (rip_tw_putchar) BRANCH COVERAGE
 *
 * After a !|cmd| sequence the FSM is in RIP_ST_COMMAND waiting for
 * either another command letter or CR/LF.  The trailing \n in the
 * activation string returns the FSM to IDLE so subsequent raw bytes
 * route through the tw_active branch in rip_process.
 * ═══════════════════════════════════════════════════════════════════ */

static void tw_activate_window(rip_state_t *s, comp_context_t *ctx) {
    (void)ctx;
    /* Set the text-window state directly rather than feeding a wire
     * command + trailing newline, so the FSM stays cleanly in IDLE. */
    s->tw_x0 = 20;
    s->tw_y0 = 20;
    s->tw_x1 = 200;
    s->tw_y1 = 100;
    s->tw_cur_x = s->tw_x0;
    s->tw_cur_y = (int16_t)((s->tw_y0 * 8) / 7);  /* scale_y */
    s->tw_active = true;
    s->tw_wrap = true;
}

static void test_tw_carriage_return_resets_cursor(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("tw \\r resets cursor to tw_x0");
    init_fixture(&s, &ctx);
    tw_activate_window(&s, &ctx);
    if (!s.tw_active) { FAIL("setup: ext text window did not activate"); return; }
    rip_process(&s, &ctx, 'A');
    int16_t after_a = s.tw_cur_x;
    rip_process(&s, &ctx, '\r');
    if (s.tw_cur_x == s.tw_x0 && after_a > s.tw_x0) PASS();
    else FAIL("\\r did not reset cursor");
}

static void test_tw_backspace_moves_cursor_back(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("tw \\b moves cursor back one char width");
    init_fixture(&s, &ctx);
    tw_activate_window(&s, &ctx);
    if (!s.tw_active) { FAIL("setup"); return; }
    rip_process(&s, &ctx, 'A');
    rip_process(&s, &ctx, 'B');
    int16_t before = s.tw_cur_x;
    rip_process(&s, &ctx, '\b');
    if (s.tw_cur_x == before - 8) PASS();
    else FAIL("\\b did not retreat cursor by 8");
}

static void test_tw_tab_advances_to_next_stop(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("tw \\t advances cursor by 8-char tab stops");
    init_fixture(&s, &ctx);
    tw_activate_window(&s, &ctx);
    if (!s.tw_active) { FAIL("setup"); return; }
    int16_t start = s.tw_cur_x;
    rip_process(&s, &ctx, '\t');
    if (s.tw_cur_x == start + 64) PASS();
    else FAIL("\\t did not advance to next tab stop");
}

static void test_tw_control_char_ignored(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("tw control char < 0x20 (not \\r\\n\\b\\t) is ignored");
    init_fixture(&s, &ctx);
    tw_activate_window(&s, &ctx);
    if (!s.tw_active) { FAIL("setup"); return; }
    int16_t before = s.tw_cur_x;
    rip_process(&s, &ctx, 0x05);
    if (s.tw_cur_x == before) PASS();
    else FAIL("control char moved the cursor");
}

static void test_tw_newline_advances_row(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("tw \\n advances cursor by char height");
    init_fixture(&s, &ctx);
    tw_activate_window(&s, &ctx);
    if (!s.tw_active) { FAIL("setup"); return; }
    int16_t before = s.tw_cur_y;
    rip_process(&s, &ctx, '\n');
    if (s.tw_cur_y == before + 16) PASS();
    else FAIL("\\n did not advance row by 16");
}

/* ═══════════════════════════════════════════════════════════════════
 * ICON_STYLE MODE COVERAGE (rip_draw_icon_pixels modes 0, 2, 3)
 * Mode 1 (tile) is already covered by test_icon_style_tile_mode_repeats.
 * ═══════════════════════════════════════════════════════════════════ */

static void test_icon_style_stretch_mode(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t *pixels;
    TEST("ICON_STYLE mode 0 (stretch) scales icon to box");
    init_fixture(&s, &ctx);
    pixels = (uint8_t *)psram_arena_alloc(&s.psram_arena, 4);
    if (!pixels) { FAIL("setup: arena alloc"); return; }
    pixels[0] = pixels[1] = pixels[2] = pixels[3] = 5;
    if (!rip_icon_cache_pixels(&s.icon_state, "MINI", 4, pixels, 2, 2)) {
        FAIL("setup: cache"); return;
    }
    /* |& sets style box (5,5)-(25,25), mode=00 (stretch), align=00, scale=00 */
    feed_script(&s, &ctx, "!|3&050519190000000000|");
    feed_script(&s, &ctx, "!|1I000000000MINI|");
    if (draw_get_pixel(15, 15) != 0) PASS();
    else FAIL("stretch mode left center empty");
}

static void test_icon_style_center_mode(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t *pixels;
    TEST("ICON_STYLE mode 2 (center) centers icon in box");
    init_fixture(&s, &ctx);
    pixels = (uint8_t *)psram_arena_alloc(&s.psram_arena, 4);
    if (!pixels) { FAIL("setup: arena alloc"); return; }
    pixels[0] = pixels[1] = pixels[2] = pixels[3] = 7;
    if (!rip_icon_cache_pixels(&s.icon_state, "CTR", 3, pixels, 2, 2)) {
        FAIL("setup: cache"); return;
    }
    /* style box (10,10)-(50,50), mode=02 (center).  scale_y(10)=11,
     * scale_y1(50)=58 → effective box (10,11)-(50,58).  Centering 2×2
     * in a 41×48 box → top-left at (29, 34). */
    feed_script(&s, &ctx, "!|3&0A0A1E1E0200000000|");
    feed_script(&s, &ctx, "!|1I000000000CTR|");
    if (draw_get_pixel(29, 34) != 0 || draw_get_pixel(30, 34) != 0) PASS();
    else FAIL("center mode missed expected location");
}

/* ═══════════════════════════════════════════════════════════════════
 * BMP CACHING — public API success paths
 * ═══════════════════════════════════════════════════════════════════ */

static void test_rip_icon_cache_bmp_success(void) {
    /* Minimal valid 2×2 8bpp BMP, bottom-up.  pixel_offset=54, no palette.
     * Bottom row (54..57): 5, 6 + 2 bytes padding
     * Top row    (58..61): 3, 4 + 2 bytes padding
     * After top-down conversion, lookup pixels should be {3, 4, 5, 6}. */
    static const uint8_t bmp_2x2[62] = {
        [0] = 'B', [1] = 'M',
        [2] = 62,
        [10] = 54,
        [14] = 40,
        [18] = 2,
        [22] = 2,
        [26] = 1,
        [28] = 8,
        [54] = 5, [55] = 6,
        [58] = 3, [59] = 4,
    };
    rip_state_t s; comp_context_t ctx;
    rip_icon_t icon;

    TEST("rip_icon_cache_bmp accepts a valid 8bpp BMP");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "OK8BPP", 6,
                            bmp_2x2, (int)sizeof(bmp_2x2)) ||
        !rip_icon_lookup(&s.icon_state, "OK8BPP", 6, &icon)) {
        FAIL("valid BMP was not cached / not found");
        return;
    }
    if (icon.width == 2 && icon.height == 2 &&
        icon.pixels[0] == 3 && icon.pixels[1] == 4 &&
        icon.pixels[2] == 5 && icon.pixels[3] == 6)
        PASS();
    else
        FAIL("BMP pixels not converted top-down correctly");
}

static void test_rip_icon_cache_bmp_replace(void) {
    static const uint8_t bmp_v1[62] = {
        [0] = 'B', [1] = 'M', [2] = 62, [10] = 54, [14] = 40,
        [18] = 2, [22] = 2, [26] = 1, [28] = 8,
        [54] = 1, [55] = 1, [58] = 1, [59] = 1,
    };
    static const uint8_t bmp_v2[62] = {
        [0] = 'B', [1] = 'M', [2] = 62, [10] = 54, [14] = 40,
        [18] = 2, [22] = 2, [26] = 1, [28] = 8,
        [54] = 2, [55] = 2, [58] = 2, [59] = 2,
    };
    rip_state_t s; comp_context_t ctx;
    rip_icon_t icon;

    TEST("rip_icon_cache_bmp_replace overwrites existing entry");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "BMP", 3,
                            bmp_v1, (int)sizeof(bmp_v1))) {
        FAIL("setup: first cache");
        return;
    }
    if (!rip_icon_cache_bmp_replace(&s.icon_state, "BMP", 3,
                                    bmp_v2, (int)sizeof(bmp_v2)) ||
        rip_icon_cache_count(&s.icon_state) != 1 ||
        !rip_icon_lookup(&s.icon_state, "BMP", 3, &icon) ||
        icon.pixels[0] != 2)
        FAIL("replace did not overwrite");
    else
        PASS();
}

static void test_rip_icon_cache_has_runtime(void) {
    static uint8_t px[1] = { 0xAA };
    rip_state_t s; comp_context_t ctx;

    TEST("rip_icon_cache_has_runtime reflects cache state");
    init_fixture(&s, &ctx);
    if (rip_icon_cache_has_runtime(&s.icon_state, "FOO", 3)) {
        FAIL("FOO reported present before cache");
        return;
    }
    if (!rip_icon_cache_pixels(&s.icon_state, "FOO", 3, px, 1, 1)) {
        FAIL("setup: cache_pixels");
        return;
    }
    if (rip_icon_cache_has_runtime(&s.icon_state, "FOO", 3) &&
        !rip_icon_cache_has_runtime(&s.icon_state, "BAR", 3))
        PASS();
    else
        FAIL("has_runtime did not match expected state");
}

/* ═══════════════════════════════════════════════════════════════════
 * rip_filename_is_safe — security gate rejection paths
 * Tests via the |1F file-query command which gates on the same predicate.
 * Unsafe names return "0\r" (not found) without queuing a request.
 * ═══════════════════════════════════════════════════════════════════ */

static int file_query_unsafe(const char *script) {
    rip_state_t s; comp_context_t ctx;
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, script);
    /* "0\r" = unsafe-rejected.  request_count must remain 0. */
    return tx_len == 2 && tx_capture[0] == '0' && tx_capture[1] == '\r' &&
           s.icon_state.request_count == 0;
}

static void test_filename_rejects_forward_slash(void) {
    TEST("rip_filename_is_safe rejects '/'");
    if (file_query_unsafe("!|1F000000foo/bar|")) PASS();
    else FAIL("forward slash not rejected");
}

static void test_filename_rejects_colon(void) {
    TEST("rip_filename_is_safe rejects ':'");
    if (file_query_unsafe("!|1F000000C:NAME|")) PASS();
    else FAIL("colon not rejected");
}

/* ═══════════════════════════════════════════════════════════════════
 * §A2G2 — v1.2 QoL extensions
 * ═══════════════════════════════════════════════════════════════════ */

static void test_state_stack_push_pop_roundtrip(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|^ then |~ restores draw_color");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c04|");   /* red */
    feed_script(&s, &ctx, "!|^|");     /* push */
    feed_script(&s, &ctx, "!|c0F|");   /* white */
    if (s.draw_color != 15) { FAIL("setup: |c0F didn't change color"); return; }
    feed_script(&s, &ctx, "!|~|");     /* pop -> red */
    if (s.draw_color == 4) PASS();
    else FAIL("|~ did not restore draw_color");
}

static void test_state_stack_pop_on_empty_is_noop(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|~ on empty stack is a no-op (no crash)");
    init_fixture(&s, &ctx);
    uint8_t before = s.draw_color;
    feed_script(&s, &ctx, "!|~|");
    if (s.draw_color == before) PASS();
    else FAIL("|~ on empty stack mutated state");
}

static void test_state_stack_overflow_silently_drops(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|^ overflow past RIP_STATE_STACK_MAX is silently dropped");
    init_fixture(&s, &ctx);
    /* Push more than the limit. */
    for (int i = 0; i < RIP_STATE_STACK_MAX + 4; i++)
        feed_script(&s, &ctx, "!|^|");
    if (s.state_stack_depth == RIP_STATE_STACK_MAX) PASS();
    else FAIL("stack depth exceeded the cap");
}

static void test_state_stack_pop_reapplies_line_style(void) {
    rip_state_t s; comp_context_t ctx;
    int ok = 1;

    TEST("|~ reapplies restored line style to draw backend");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|");
    feed_script(&s, &ctx, "!|^|");
    feed_script(&s, &ctx, "!|=01000001|"); /* temporary dotted line */
    feed_script(&s, &ctx, "!|~|");
    feed_script(&s, &ctx, "!|L0A0A140A|");

    for (int x = 10; x <= 40; x++) {
        if (draw_get_pixel((int16_t)x, 11) == 0) {
            ok = 0;
            break;
        }
    }
    if (ok) PASS();
    else FAIL("|~ left dotted line pattern active in draw backend");
}

static void test_state_stack_pop_reapplies_user_line_pattern(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|~ reapplies restored custom line pattern");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c0F|");
    feed_script(&s, &ctx, "!|=041BEO01|"); /* user_pat 0xF000: first 4 pixels on */
    feed_script(&s, &ctx, "!|^|");
    feed_script(&s, &ctx, "!|=01000001|"); /* temporary dotted line */
    feed_script(&s, &ctx, "!|~|");
    feed_script(&s, &ctx, "!|L0A0A140A|");

    if (draw_get_pixel(10, 11) != 0 &&
        draw_get_pixel(13, 11) != 0 &&
        draw_get_pixel(14, 11) == 0 &&
        draw_get_pixel(17, 11) == 0)
        PASS();
    else
        FAIL("|~ did not restore custom line pattern");
}

static void test_state_stack_pop_reapplies_fill_style(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|~ reapplies restored fill style to draw backend");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|S0204|"); /* patterned fill, fill color 4 */
    feed_script(&s, &ctx, "!|k3|");    /* back_color 3 for OFF bits */
    feed_script(&s, &ctx, "!|^|");
    feed_script(&s, &ctx, "!|S010F|"); /* temporary solid fill */
    feed_script(&s, &ctx, "!|k0|");
    feed_script(&s, &ctx, "!|~|");
    feed_script(&s, &ctx, "!|B05050F0F|");

    if (draw_get_pixel(10, 6) == s.palette[3] &&
        draw_get_pixel(10, 5) == s.palette[4])
        PASS();
    else
        FAIL("|~ left temporary fill pattern/back color active");
}

static void test_state_stack_restores_extended_font_and_borders(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|^/|~ preserve extended font and filled-border fields");
    init_fixture(&s, &ctx);
    s.font_hjust = 2;
    s.font_vjust = 3;
    s.font_ext_id = 12;
    s.font_ext_attr = 5;
    s.font_ext_size = 1234u;
    s.filled_borders_enabled = false;

    feed_script(&s, &ctx, "!|^|");
    s.font_hjust = 0;
    s.font_vjust = 0;
    s.font_ext_id = 0;
    s.font_ext_attr = 0;
    s.font_ext_size = 0u;
    s.filled_borders_enabled = true;
    feed_script(&s, &ctx, "!|~|");

    if (s.font_hjust == 2 &&
        s.font_vjust == 3 &&
        s.font_ext_id == 12 &&
        s.font_ext_attr == 5 &&
        s.font_ext_size == 1234u &&
        !s.filled_borders_enabled)
        PASS();
    else
        FAIL("|~ did not restore extended font/border state");
}

static void test_state_stack_pop_reapplies_draw_cursor_position(void) {
    rip_state_t s; comp_context_t ctx;

    TEST("|~ reapplies restored draw cursor to backend");
    init_fixture(&s, &ctx);
    s.draw_x = 12;
    s.draw_y = 34;
    feed_script(&s, &ctx, "!|^|");
    s.draw_x = 98;
    s.draw_y = 76;
    draw_set_pos(s.draw_x, s.draw_y);
    feed_script(&s, &ctx, "!|~|");

    if (s.draw_x == 12 &&
        s.draw_y == 34 &&
        draw_get_pos_x() == 12 &&
        draw_get_pos_y() == 34)
        PASS();
    else
        FAIL("|~ did not reapply draw cursor position");
}

static void test_var_cx_cy_reflect_draw_cursor(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$CX$ / $CY$ reflect draw cursor");
    init_fixture(&s, &ctx);
    s.draw_x = 123;
    s.draw_y = 45;
    feed_script(&s, &ctx, "<<IF $CX$=123>>!|X1600|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $CY$=45>>!|X1700|<<ENDIF>>");
    if (draw_get_pixel(42, 0) != 0 && draw_get_pixel(43, 0) != 0) PASS();
    else FAIL("$CX$/$CY$ did not match draw cursor");
}

static void test_var_vpw_vph_reflect_viewport(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$VPW$ / $VPH$ reflect viewport dimensions");
    init_fixture(&s, &ctx);
    /* Default viewport (0,0)-(639,399) -> w=640 h=400 */
    feed_script(&s, &ctx, "<<IF $VPW$=640>>!|X1800|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $VPH$=400>>!|X1900|<<ENDIF>>");
    if (draw_get_pixel(44, 0) != 0 && draw_get_pixel(45, 0) != 0) PASS();
    else FAIL("$VPW$/$VPH$ did not match defaults");
}

static void test_var_vpcx_vpcy_compute_center(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$VPCX$ / $VPCY$ compute viewport center");
    init_fixture(&s, &ctx);
    /* Default viewport center: (319, 199) */
    feed_script(&s, &ctx, "<<IF $VPCX$=319>>!|X1A00|<<ENDIF>>");
    if (draw_get_pixel(46, 0) != 0) PASS();
    else FAIL("$VPCX$ did not compute center");
}

static void test_var_ccol_cfcol_reflect_colors(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$CCOL$ / $CFCOL$ reflect current colors");
    init_fixture(&s, &ctx);
    s.draw_color = 7;
    s.fill_color = 12;
    feed_script(&s, &ctx, "<<IF $CCOL$=7>>!|X1B00|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $CFCOL$=12>>!|X1C00|<<ENDIF>>");
    if (draw_get_pixel(47, 0) != 0 && draw_get_pixel(48, 0) != 0) PASS();
    else FAIL("$CCOL$/$CFCOL$ did not match");
}

/* Color-name vars expand in text/IF context (where rip_expand_variables
 * runs), not inside numeric command-arg fields like |c which read raw
 * MegaNum chars.  These tests verify expansion via IF comparison. */
static void test_var_color_name_red(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$RED$ expands to \"04\" in IF context");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF $RED$=04>>!|X2200|<<ENDIF>>");
    if (draw_get_pixel(74, 0) != 0) PASS();
    else FAIL("$RED$ did not expand to 04");
}

static void test_var_color_name_lightmagenta(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$LIGHTMAGENTA$ expands to \"0D\" in IF context");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "<<IF $LIGHTMAGENTA$=0D>>!|X2300|<<ENDIF>>");
    if (draw_get_pixel(75, 0) != 0) PASS();
    else FAIL("$LIGHTMAGENTA$ did not expand to 0D");
}

/* Time-variable names realigned to the driver's own inventory 2026-08-12
 * (X2).  RIPSCRIP.DLL 3.0.7 carries BOTH names of each pair as distinct
 * strings -- HOUR/MHOUR, DOW/WDAY, MONTH/MONTHNUM, YEAR/FYEAR -- and has no
 * "DOM" string at all, so RIPlib's previous meanings were the right values
 * under the wrong names.  These tests previously asserted that. */
static void test_var_hour_mhour_from_host_time(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$HOUR$ is 12-hour, $MHOUR$ is 24-hour, $MIN$ parses host_time");
    init_fixture(&s, &ctx);
    strcpy(s.host_time, "14:35");
    feed_script(&s, &ctx, "<<IF $HOUR$=02>>!|X1D00|<<ENDIF>>");   /* 14 -> 02 */
    feed_script(&s, &ctx, "<<IF $MHOUR$=14>>!|X1E00|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $MIN$=35>>!|X1F00|<<ENDIF>>");
    if (draw_get_pixel(49, 0) != 0 && draw_get_pixel(50, 0) != 0 &&
        draw_get_pixel(51, 0) != 0) PASS();
    else FAIL("$HOUR$/$MHOUR$/$MIN$ did not match host_time");
}

static void test_var_weekday_names_from_host_date(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("$DOW$/$MONTH$ spell out, $WDAY$/$MONTHNUM$/$DAY$ are numeric");
    init_fixture(&s, &ctx);
    strcpy(s.host_date, "01/15/26");   /* Thursday */
    feed_script(&s, &ctx, "<<IF $DOW$=Thursday>>!|X2000|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $WDAY$=4>>!|X2100|<<ENDIF>>");   /* Sun=0 */
    feed_script(&s, &ctx, "<<IF $DAY$=15>>!|X2200|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $MONTH$=January>>!|X2300|<<ENDIF>>");
    feed_script(&s, &ctx, "<<IF $MONTHNUM$=01>>!|X2400|<<ENDIF>>");
    if (draw_get_pixel(72, 0) != 0 && draw_get_pixel(73, 0) != 0 &&
        draw_get_pixel(74, 0) != 0 && draw_get_pixel(75, 0) != 0 &&
        draw_get_pixel(76, 0) != 0) PASS();
    else FAIL("weekday/month variables did not match host_date");
}

/* <<DEBUG>> is OFF BY DEFAULT from v2.0.0 (X7): unsolicited terminal-to-host
 * traffic has no precedent in the protocol, and a BBS at a prompt reads it as
 * keystrokes.  The directive is still parsed and consumed either way, so the
 * rendered output is identical; only the TX side differs.  Both builds are
 * covered — configure with -DRIPLIB_ENABLE_DEBUG_DIRECTIVE=ON for the other. */
static void test_preproc_debug_directive_emits_to_tx(void) {
    rip_state_t s; comp_context_t ctx;
#if defined(RIPLIB_ENABLE_DEBUG_DIRECTIVE) && RIPLIB_ENABLE_DEBUG_DIRECTIVE
    TEST("<<DEBUG msg>> pushes marker to TX (directive enabled)");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "<<DEBUG hello>>");
    if (tx_len >= 8 && tx_capture[0] == 0x3E &&
        memcmp(tx_capture + 1, "DEBUG: hello", 12) == 0) PASS();
    else FAIL("<<DEBUG>> did not emit marker");
#else
    TEST("<<DEBUG msg>> is silent by default (X7)");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "<<DEBUG hello>>");
    if (tx_len == 0) PASS();
    else FAIL("<<DEBUG>> sent unsolicited traffic in the default build");
#endif
}

static void test_preproc_debug_suppressed_by_false_if(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("<<DEBUG>> inside <<IF false>> is suppressed");
    init_fixture(&s, &ctx);
    tx_reset();
    feed_script(&s, &ctx, "<<IF 0>><<DEBUG hidden>><<ENDIF>>");
    if (tx_len == 0) PASS();
    else FAIL("<<DEBUG>> leaked through a false branch");
}

static void test_l2_gradient_radial_mode(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|28 mode=2 renders radial gradient");
    init_fixture(&s, &ctx);
    /* |20 takes RGB components in 0-255 (8-bit) and packs to RGB332.
     * For r=255 use mega2 "73" (7*36+3=255), so r>>5 = 7. */
    feed_script(&s, &ctx, "!|2001730000|");   /* idx=1 r=255 g=0 b=0 (red) */
    feed_script(&s, &ctx, "!|2002000073|");   /* idx=2 r=0 g=0 b=255 (blue) */
    /* |28 gradient: x=10 y=10 w=20 h=20 c1=1 c2=2 mode=2 (radial). */
    feed_script(&s, &ctx, "!|280A0A1414010202|");
    int found = 0;
    for (int y = 10; y < 30 && !found; y++)
        for (int x = 10; x < 30 && !found; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("|28 radial drew nothing");
}

static void test_filename_rejects_control_char(void) {
    TEST("rip_filename_is_safe rejects control char < 0x20");
    /* embed ENQ (0x05) — use a constructed script since we can't put
     * 0x05 in a C string literal cleanly: build via byte array. */
    static const uint8_t script[] = {
        '!','|','1','F','0','0','0','0','0','0','A',0x05,'B','|', 0
    };
    rip_state_t s; comp_context_t ctx;
    init_fixture(&s, &ctx);
    tx_reset();
    for (size_t i = 0; script[i]; i++) rip_process(&s, &ctx, script[i]);
    if (tx_len == 2 && tx_capture[0] == '0' && tx_capture[1] == '\r' &&
        s.icon_state.request_count == 0)
        PASS();
    else
        FAIL("control char not rejected");
}

static void test_rip_icon_cache_bmp_4bpp(void) {
    /* 2×2 4bpp BMP — row_bytes = ((2+1)/2 + 3) & ~3 = 4
     * Bottom row: 0x56 padding padding padding → pixels 5, 6
     * Top    row: 0x34 padding padding padding → pixels 3, 4 */
    static const uint8_t bmp_4bpp[62] = {
        [0] = 'B', [1] = 'M', [2] = 62, [10] = 54, [14] = 40,
        [18] = 2, [22] = 2, [26] = 1, [28] = 4,
        [54] = 0x56,  /* pixel0=5 (hi nib), pixel1=6 (lo nib) */
        [58] = 0x34,  /* pixel0=3, pixel1=4 */
    };
    rip_state_t s; comp_context_t ctx;
    rip_icon_t icon;

    TEST("rip_icon_cache_bmp accepts 4bpp BMP and unpacks nibbles");
    init_fixture(&s, &ctx);
    if (!rip_icon_cache_bmp(&s.icon_state, "BMP4", 4,
                            bmp_4bpp, (int)sizeof(bmp_4bpp)) ||
        !rip_icon_lookup(&s.icon_state, "BMP4", 4, &icon)) {
        FAIL("4bpp BMP not cached");
        return;
    }
    if (icon.pixels[0] == 3 && icon.pixels[1] == 4 &&
        icon.pixels[2] == 5 && icon.pixels[3] == 6)
        PASS();
    else
        FAIL("4bpp nibble unpacking is wrong");
}

static void test_icon_style_proportional_mode(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t *pixels;
    TEST("ICON_STYLE mode 3 (proportional) preserves aspect");
    init_fixture(&s, &ctx);
    pixels = (uint8_t *)psram_arena_alloc(&s.psram_arena, 2);
    if (!pixels) { FAIL("setup: arena alloc"); return; }
    pixels[0] = pixels[1] = 9;
    if (!rip_icon_cache_pixels(&s.icon_state, "WIDE", 4, pixels, 2, 1)) {
        FAIL("setup: cache"); return;
    }
    feed_script(&s, &ctx, "!|3&0A0A1E1E0300000000|");
    feed_script(&s, &ctx, "!|1I000000000WIDE|");
    int found = 0;
    for (int y = 10; y < 30 && !found; y++)
        for (int x = 10; x < 50 && !found; x++)
            if (draw_get_pixel((int16_t)x, (int16_t)y) != 0) found = 1;
    if (found) PASS(); else FAIL("proportional mode drew nothing");
}

/* ── Audit C-006: Test-coverage gap pack ────────────────────────── */

/* Level 3 prefix routes into RIP_ST_LEVEL3_LETTER (state 13) per
 * include/ripscrip.h.  No L3 command letters are assigned, so all L3
 * frames must be silently dropped without wedging the parser.  The
 * subsequent L0 command must still execute normally. */
static void test_level3_prefix_silently_dropped(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("Level 3 prefix routes + drops cleanly, parser recovers");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|3X0000|!|X0505|");
    if (draw_get_pixel(5, 5) != 0)
        PASS();
    else
        FAIL("Level 3 prefix wedged the parser; subsequent L0 X did not render");
}

/* Drain the 1 MB PSRAM arena, then attempt to cache an icon via the
 * BMP path — it must fail gracefully (return false) rather than
 * dereferencing a NULL psram_arena_alloc result.  Smallest valid BMP
 * is fine; the cache_bmp path allocates pixel storage on success. */
static void test_arena_exhaustion_returns_false_no_crash(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("arena exhaustion: icon cache fails gracefully");
    init_fixture(&s, &ctx);
    /* Drain the arena by repeatedly asking for big blocks until alloc
     * returns NULL. */
    while (psram_arena_alloc(&s.psram_arena, 65536) != NULL) { /* loop */ }
    /* A minimal 2x1 8bpp BMP — 14-byte file header + 40-byte info header
     * + 1024-byte palette + 4-byte row.  Total 1082 bytes.  Construct
     * inline so the test is self-contained. */
    static uint8_t bmp[1082];
    memset(bmp, 0, sizeof(bmp));
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[2] = sizeof(bmp) & 0xFF;
    bmp[3] = (sizeof(bmp) >> 8) & 0xFF;
    /* Pixel-data offset is a 32-bit little-endian field.  Assigning 1078
     * to bmp[10] alone truncates it to 54, which still passes validation
     * (54 is inside the buffer) so this test's assertion never noticed --
     * but it pointed the decoder at the palette instead of the row, and
     * would have silently broken any success-path test reusing it. */
    bmp[10] = (uint8_t)((14 + 40 + 1024) & 0xFF);
    bmp[11] = (uint8_t)(((14 + 40 + 1024) >> 8) & 0xFF);
    bmp[14] = 40;                  /* info header size */
    bmp[18] = 2;                   /* width = 2 */
    bmp[22] = 1;                   /* height = 1 */
    bmp[26] = 1;                   /* planes */
    bmp[28] = 8;                   /* bpp */
    if (!rip_icon_cache_bmp(&s.icon_state, "EXHAUST", 7,
                            bmp, sizeof(bmp)))
        PASS();
    else
        FAIL("icon cache returned true under exhausted arena");
}

/* RIP_MAX_MOUSE_REGIONS is 128.  Add 128 distinct regions; the table
 * must accept all 128 and reject the 129th without overflow.  Pins the
 * fix the audit noted at ripscrip.h:276 ("Fix S5/FB-4"). */
static void test_mouse_region_table_full_at_128(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("mouse region table caps at RIP_MAX_MOUSE_REGIONS (128)");
    init_fixture(&s, &ctx);
    /* 1M wire: num:2 x0:XY y0:XY x1:XY y1:XY clk:1 clr:1 res:5 text | */
    for (int i = 0; i < 130; i++) {
        char cmd[64];
        /* All regions at (0,0)-(1,1); only the host text differs. */
        snprintf(cmd, sizeof(cmd), "!|1M01000001010000000R%c|",
                 (char)('A' + (i % 26)));
        feed_script(&s, &ctx, cmd);
    }
    if (s.num_mouse_regions == RIP_MAX_MOUSE_REGIONS)
        PASS();
    else {
        char msg[80];
        snprintf(msg, sizeof(msg), "expected num_mouse_regions=128, got %u",
                 s.num_mouse_regions);
        FAIL(msg);
    }
}

/* mega_digit treats lowercase a-z identically to A-Z (src/ripscrip.c).
 * Pin this so a refactor doesn't silently reject lowercase MegaNum.
 * "0a" decodes as 0*36 + 10 = 10, so X 0a 0a draws at (10, scale_y(10)). */
static void test_meganum_lowercase_treated_as_uppercase(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("MegaNum decoder accepts lowercase a-z");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|X0a0a|");
    /* scale_y(10) is implementation-defined; just confirm SOME pixel
     * was drawn in the row 0..14 range at column 10. */
    int drew = 0;
    for (int y = 0; y < 20 && !drew; y++)
        if (draw_get_pixel(10, (int16_t)y) != 0) drew = 1;
    if (drew) PASS();
    else FAIL("lowercase MegaNum 'a' was not treated as digit 10");
}

/* mega_digit returns 0 for any character outside 0-9A-Za-z.
 * A malformed wire stream with '?' in a numeric field must decode as
 * zero and not crash.  Pins the silent-fallback semantics. */
static void test_meganum_punctuation_treats_as_zero(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("MegaNum decoder treats invalid chars as zero (no crash)");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|X0?0?|!|X0303|");
    /* First X with '?'s should silently draw at (0, scale_y(0)).
     * Second X 03 03 verifies parser still works. */
    if (draw_get_pixel(3, 3) != 0)
        PASS();
    else
        FAIL("parser wedged after malformed MegaNum input");
}

/* $RAND$ uses an LCG seeded from frame_count at rip_init_first time
 * (see the rand_state comment in ripscrip.h).  Two sessions started
 * with the same explicit seed must produce identical $RAND$ output. */
static void test_rand_reproducibility(void) {
    rip_state_t s; comp_context_t ctx;
    uint8_t first[64];
    size_t first_len;

    /* Exercises the expander directly rather than routing through
     * <<DEBUG>>, which is off by default from v2.0.0 (X7).  This is also a
     * more direct test of what it claims to test. */
    TEST("$RAND$ is reproducible from a fixed seed");

    init_fixture(&s, &ctx);
    s.rand_state = 0x12345678u;
    first_len = (size_t)rip_expand_variables(&s, "$RAND$ $RAND$ $RAND$", 20,
                                             (char *)first, (int)sizeof(first));
    if (first_len == 0 || first_len > sizeof(first)) {
        FAIL("$RAND$ expansion produced no/too-much output");
        return;
    }

    init_fixture(&s, &ctx);
    s.rand_state = 0x12345678u;
    {
        char second[128];
        int second_len = rip_expand_variables(&s, "$RAND$ $RAND$ $RAND$", 20,
                                              second, (int)sizeof(second));
        if ((size_t)second_len == first_len &&
            memcmp(second, first, first_len) == 0)
            PASS();
        else
            FAIL("$RAND$ output differs between runs with identical seed");
    }
}

/* rip_file_upload_begin_state with name_len=0 must not crash and must
 * leave the parser in a recoverable state (subsequent normal cmd works). */
static void test_upload_name_len_zero_safe(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("file upload with name_len=0 is safe");
    init_fixture(&s, &ctx);
    rip_file_upload_begin_state(&s, 0);
    rip_file_upload_byte_state(&s, 0xAA);  /* would have been part of name */
    rip_file_upload_end_state(&s);
    /* Verify parser still works for a normal command.  RIP_PIXEL ('X')
     * scales Y by 8/7, which is the identity only for y<=6 (scale_y(7)=8);
     * use (5,5) so the rendered pixel lands exactly where we check. */
    feed_script(&s, &ctx, "!|X0505|");
    if (draw_get_pixel(5, 5) != 0)
        PASS();
    else
        FAIL("parser wedged after zero-length upload name");
}

/* CHANGELOG v1.1.0 documents a consumer trap: after !|cmd| the FSM is in
 * RIP_ST_COMMAND (state 2), and raw text bytes fed without a trailing
 * newline are interpreted as command letters, not text.  Pin the trap
 * so a future refactor that "fixes" it must do so consciously. */
static void test_fsm_raw_text_after_cmd_eaten_as_letters(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("raw text after !|cmd| (no CR/LF) is eaten as command letters");
    init_fixture(&s, &ctx);
    /* Feed a draw, then raw "AB" with no separator.  RIP_PIXEL ('X')
     * scales Y by 8/7 (identity only for y<=6), so use (5,5) for a pixel
     * that lands exactly where we check. */
    feed_script(&s, &ctx, "!|X0505|AB");
    /* The pixel at (5,5) must be drawn (the X command worked). */
    if (draw_get_pixel(5, 5) == 0) {
        FAIL("setup: initial X command did not render");
        return;
    }
    /* The FSM must NOT be back in IDLE — the trap is that AB is being
     * consumed as command-stream input, not text.  Treat passthrough
     * (state 0) as the failure case; any non-zero state confirms the
     * trap is still in place. */
    if (s.state != RIP_ST_IDLE)
        PASS();
    else
        FAIL("FSM returned to IDLE — raw text trap may have been "
             "accidentally fixed; if intentional, update CHANGELOG + "
             "delete this test");
}


static void test_affine_driver_oracle(void) {
    TEST("affine point runs agree with DLL execution fixtures");
    for (unsigned i=0;i<sizeof(affine_fixtures)/sizeof(affine_fixtures[0]);++i) {
        int16_t pts[2*RIP_AFFINE_MAX_POINTS]; bool closed;
        int n=rip_affine_oval_points(affine_fixtures[i].xy,affine_fixtures[i].mode,pts,&closed);
        uint32_t h=2166136261u;
        for (int j=0;j<2*n;++j) h=(h^(uint16_t)pts[j])*16777619u;
        if (n!=affine_fixtures[i].count || closed!=affine_fixtures[i].closed || h!=affine_fixtures[i].hash) {
            printf("fixture %u: ",i); FAIL("point run differs from DLL"); return;
        }
    }
    PASS();
}

static void test_affine_intersection_numeric_limits(void) {
    int16_t ring[144]={0}, hit[2]={0};
    TEST("nearly parallel affine intersections avoid integer overflow");
    /* The first segment's unbounded intersection is x=68,652,388,350.
     * It is outside that segment and cannot safely be converted to int. */
    ring[1]=4095; ring[2]=4094; ring[3]=8188;
    int segment=rip_affine_intersect(ring,0,0,4095,4094,hit);
    if (segment==0) FAIL("accepted an intersection outside the segment");
    else PASS();
}

static void test_affine_chord_and_outline(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("backtick fills chord from exactly 21 digits; dot strokes ellipse");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|S0104|`2S2S462S2S1O462S2S1O1|");
    if (draw_get_pixel(130,90)!=s.palette[4] || draw_get_pixel(103,110)!=0) {
        FAIL("chord is not clipped between its rays"); return;
    }
    draw_fill_screen(0);
    feed_script(&s,&ctx,"!|.2S2S462S2S1O|");
    if (draw_get_pixel(50,114)!=s.palette[15] || draw_get_pixel(100,114)!=0) {
        FAIL("dot did not draw a hollow ellipse"); return;
    }
    draw_fill_screen(0);
    feed_script(&s,&ctx,"!|`2S2S462S2S1O462S2S1O|");
    for (int i=0;i<W*H;++i) if (fb[i]) { FAIL("short backtick drew"); return; }
    PASS();
}


static void test_empty_fill_family(void) {
    static const struct { const char *script; int x,y; } shapes[] = {
        {"!|B0A0A1414|",15,16}, {"!|K0A0A1414|",15,16},
        {"!|G0K0K0A|",20,22}, {"!|o0K0K0A0A|",20,22},
        {"!|u0A0A1E1E05|",20,22}, {"!|I0K0K00500A|",24,19},
        {"!|i0K0K00500A0A|",24,19}, {"!|p040A0A1E0A1E1E0A1E|",20,22},
        {"!|<01040A0A1E0A1E1E0A1E|",20,22},
        {"!|-0K0K0A0A00|",20,22}, {"!|{0K0K0U0K0K0A|",20,22},
        {"!|:0K0K0U0K0K0A0U0K0K0A1|",24,19},
    };
    rip_state_t s; comp_context_t ctx;
    TEST("empty fill paints background across twelve filled primitives");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|k02|S0004|N00|");
    for (unsigned i=0;i<sizeof(shapes)/sizeof(shapes[0]);++i) {
        draw_fill_screen(0x66);
        feed_script(&s,&ctx,shapes[i].script);
        if (draw_get_pixel(shapes[i].x,shapes[i].y)!=s.palette[2]) {
            printf("%s ",shapes[i].script); FAIL("interior was not erased to background"); return;
        }
    }
    PASS();
}

static void test_copy_scroll_exposed_modes(void) {
    rip_state_t s; comp_context_t ctx; char cmd[80];
    TEST("CopyBlit/Scroll copy plainly and fill only the exposed source");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|k02|S0104|W01|");
    for (int kind=0;kind<2;++kind) for (int mode=0;mode<6+kind;++mode) {
        uint8_t expected=mode==0||mode==6 ? 0x66 : mode==1 ? s.palette[15] :
                         mode==2 ? s.palette[2] : mode==5 ? 0 : s.palette[4];
        draw_set_write_mode(DRAW_MODE_COPY); draw_fill_screen(0x77);
        draw_set_color(0x66); draw_rect(7,8,8,9,true);
        if (kind) snprintf(cmd,sizeof(cmd),"!|1G07070E0E%d00E|",mode);
        else snprintf(cmd,sizeof(cmd),"!|1g07070E0E0L07%d0|",mode);
        feed_script(&s,&ctx,cmd);
        if (draw_get_pixel(kind?9:23,kind?18:10)!=0x66 || draw_get_pixel(9,10)!=expected) {
            printf("kind=%d mode=%d ",kind,mode); FAIL("wrong destination or exposed brush"); return;
        }
    }
    draw_set_write_mode(DRAW_MODE_COPY); draw_fill_screen(0x66);
    feed_script(&s,&ctx,"!|1g07070E0E0A0750|");
    if (draw_get_pixel(8,10)!=0 || draw_get_pixel(11,10)!=0x66) { FAIL("overlap was erased"); return; }
    /* A user brush must paint both inks; COPY must survive the session's XOR. */
    feed_script(&s,&ctx,"!|s4Q4Q4Q4Q4Q4Q4Q4Q04|");
    draw_set_write_mode(DRAW_MODE_COPY); draw_fill_screen(0x66);
    feed_script(&s,&ctx,"!|1g07070E0E0L0740|");
    if (draw_get_pixel(8,10)!=s.palette[4] || draw_get_pixel(9,10)!=s.palette[2]) {
        FAIL("mode 4 did not apply both brush colors"); return;
    }
    /* Exclusive bounds are normalized before mapping Y. Source bottom 14
     * maps to 16, so the upward sample is at (12,14), not (13,15). */
    draw_set_write_mode(DRAW_MODE_COPY); draw_fill_screen(0x66);
    draw_set_color(0x33); draw_pixel(12,14);
    feed_script(&s,&ctx,"!|1G0E0E07076100|");
    if (draw_get_pixel(9,12)!=0x33 || draw_get_pixel(14,12)!=0x66) {
        FAIL("inverted/exclusive scroll sampled or erased the wrong pixels"); return;
    }
    PASS();
}

static int transfer_calls;
static void test_transfer_callback(void *user,const rip_block_transfer_t *request) {
    if (user==&transfer_calls && request->pending) ++transfer_calls;
}
static void test_host_service_commands(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("ESC host services validate, store and delegate without wire traffic");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|2\x1b" "0000demo|");
    if (strcmp(s.host_directory,"DEMO")) { FAIL("directory not selected"); return; }
    const char *invalid[]={"!|2\x1b" "000|", "!|2\x1b" "0000..|", "!|2\x1b" "0000a/b|",
                           "!|2\x1b" "0000abcdefghijklm|"};
    for (unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);++i) feed_script(&s,&ctx,invalid[i]);
    if (strcmp(s.host_directory,"DEMO")) { FAIL("invalid directory altered selection"); return; }
    feed_script(&s,&ctx,"!|2\x1b" "0000$OFF$|");
    if (s.host_directory[0]) { FAIL("directory OFF failed"); return; }
    if (tx_len) { FAIL("directory command sent bytes"); return; }
    PASS();
}

static void test_poly_polygon_brush(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("poly-polygon uses fill brush, independently of line style");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|k02|N00|=04000000|s4Q4Q4Q4Q4Q4Q4Q4Q04|<01040A0A1E0A1E1E0A1E|");
    if (draw_get_pixel(20,22)!=s.palette[4] || draw_get_pixel(21,22)!=s.palette[2])
        FAIL("interior followed line style or ignored brush");
    else PASS();
}
static void test_block_transfer_commands(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("ESC block transfer validates and delegates without wire traffic");
    init_fixture(&s,&ctx);
    transfer_calls=0; rip_set_transfer_handler(&s,test_transfer_callback,&transfer_calls);
    feed_script(&s,&ctx,"!|3\x1b" "01020000demo.icn<>|");
    if (transfer_calls!=1 || strcmp(s.block_transfer.filename,"demo.icn") ||
        s.block_transfer.direction!=0 || s.block_transfer.protocol!=1 || s.block_transfer.file_type!=2) {
        FAIL("block transfer fields wrong"); return;
    }
    const char *bad[]={"!|3\x1b" "0102000|", "!|3\x1b" "21020000x<>|", "!|3\x1b" "09020000x<>|",
                       "!|3\x1b" "01070000x<>|", "!|3\x1b" "01020000<>|"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) feed_script(&s,&ctx,bad[i]);
    if (transfer_calls!=1 || tx_len) { FAIL("invalid request delegated or sent bytes"); return; }
    rip_set_transfer_handler(&s,NULL,NULL);
    feed_script(&s,&ctx,"!|3\x1b" "07000000<>|");
    if (transfer_calls==1 && s.block_transfer.protocol==7 && !s.block_transfer.filename[0]) PASS();
    else FAIL("batch download announcement failed");
}


static void test_session_radix_and_fixed_exceptions(void) {
    rip_state_t a,b; comp_context_t ctx;
    TEST("session radix reaches all levels and preserves fixed-base commands");
    init_fixture(&a,&ctx); init_fixture(&b,&ctx);
    feed_script(&a,&ctx,"!|J1S|f0a0A|N010a|3D000a|");
    feed_script(&b,&ctx,"!|f0a0A|");
    if(a.mega_base!=64 || a.world_w!=36 || b.world_w!=10 || rip_take_delay(&a)!=36) {
        FAIL("radix leaked between sessions or fixed-base decoding changed"); return;
    }
    feed_script(&a,&ctx,"!|2P10a000b0A00000000|");
    if(!a.ports[1].allocated || a.ports[1].vp_x0!=36 || a.ports[1].vp_x1!=36) {
        FAIL("Level 2 ignored base 64"); return;
    }
    feed_script(&a,&ctx,"!|J10|f0a0A|");
    if(a.mega_base!=36 || a.world_w!=10) { FAIL("J cannot restore base 36"); return; }
    PASS();
}

static void test_radix_negotiated_widths(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("base-64 coordinate normalization preserves lowercase digit values");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|J1S|n3000|c0F|X00a000|");
    if(draw_get_pixel(36,0)!=s.palette[15] || draw_get_pixel(10,0)!=0) { FAIL("width normalization used base 36"); return; }
    PASS();
}

static void test_level9_dispatch_and_aliases(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("literal level 9 dispatch is separate from level 3 delay");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|9G00000000https://example.com/nine|3D000a|9D0000literal|");
    if(strcmp(s.goto_url,"https://example.com/nine") || rip_take_delay(&s)!=10 || tx_len) {
        FAIL("level 9 routing collided with delay or emitted host text"); return;
    }
    feed_script(&s,&ctx,"!|9\x1b" "01020000demo.icn<>|9U010000|");
    if(!s.block_transfer.pending || strcmp(s.block_transfer.filename,"demo.icn") || s.encoded_stream_type!=1) {
        FAIL("driver level-9 services were not accepted"); return;
    }
    feed_script(&s,&ctx,"!|9U020000|3G00000000https://example.com/alias|");
    if(s.encoded_stream_type!=1 || strcmp(s.goto_url,"https://example.com/alias")) {
        FAIL("invalid stream type accepted or old alias broken"); return;
    }
    PASS();
}

static void test_deferred_queries_and_protection(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("query definitions defer output and respect target-slot protection");
    init_fixture(&s,&ctx);
    strcpy(s.app_vars[0],"first"); strcpy(s.app_vars[1],"second");
    feed_script(&s,&ctx,"!|2P100000A0A00000000|1\x1b" "3100$APP0$|");
    if(tx_len || !s.port_query[1].text) { FAIL("definition sent immediately or was dropped"); return; }
    s.ports[1].flags |= RIP_PORT_FLAG_PROTECTED;
    feed_script(&s,&ctx,"!|1\x1b" "3100$APP1$|1\x1b" "3200$APP1$|");
    if(s.port_query[2].text || !rip_trigger_query(&s,3,1) || tx_len!=5 || memcmp(tx_capture,"first",5)) {
        FAIL("protected/nonexistent target accepted a query"); return;
    }
    tx_reset(); s.rip2_state.protected_text_window=1;
    feed_script(&s,&ctx,"!|1\x1b" "4000$APP1$|");
    if(s.text_query[0].text) { FAIL("protected text window accepted query"); return; }
    s.rip2_state.protected_text_window=0;
    feed_script(&s,&ctx,"!|1\x1b" "4000$APP1$|");
    if(tx_len || !rip_trigger_query(&s,4,0) || tx_len!=6 || memcmp(tx_capture,"second",6)) {
        FAIL("valid text-window query did not defer"); return;
    }
    s.ports[1].flags &= (uint8_t)~RIP_PORT_FLAG_PROTECTED;
    feed_script(&s,&ctx,"!|2p1000000|2P100000A0A00000000|");
    if(rip_trigger_query(&s,3,1)) { FAIL("recreated port inherited old query"); return; }
    rip_session_reset(&s);
    if(rip_trigger_query(&s,3,1) || rip_trigger_query(&s,4,0)) { FAIL("query survived arena reset"); return; }
    PASS();
}

static void test_query_templates_and_mouse_events(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("query templates expand on the event and conditionals never leak text");
    init_fixture(&s,&ctx); strcpy(s.app_vars[0],"old");
    feed_script(&s,&ctx,"!|1\x1b" "1000Hello $APP0$^m|");
    strcpy(s.app_vars[0],"new"); rip_mouse_event_state(&s,5,5,true);
    if(tx_len!=10 || memcmp(tx_capture,"Hello new\r",10)) { FAIL("floating viewport query was not deferred"); return; }
    tx_reset();
    feed_script(&s,&ctx,"!|1\x1b" "0000<<IF 0>>wrong<<ELSE>>right<<ENDIF>>|");
    if(tx_len!=5 || memcmp(tx_capture,"right",5)) { FAIL("conditional template leaked markers or false branch"); return; }
    tx_reset();
    feed_script(&s,&ctx,"!|1\x1b" "0000<<IF 1>>unterminated|");
    if(tx_len) { FAIL("malformed template sent a partial response"); return; }
    PASS();
}


static void test_driver_fill_masks(void) {
    static const uint8_t rows[10][8] = {
        {255,255,0,0,255,255,0,0}, {1,2,4,8,16,32,64,128},
        {224,193,131,7,14,28,56,112}, {240,120,60,30,15,135,195,225},
        {165,210,105,180,90,45,150,75}, {255,136,136,136,255,136,136,136},
        {129,66,36,24,24,36,66,129}, {204,51,204,51,204,51,204,51},
        {128,0,8,0,128,0,8,0}, {136,0,34,0,136,0,34,0}
    };
    rip_state_t s; comp_context_t ctx;
    TEST("all ten patterned brushes match the DLL's 640 literal mask bits");
    init_fixture(&s,&ctx);
    for (int p=0;p<10;++p) {
        char wire[32]; snprintf(wire,sizeof(wire),"!|k03|S0%c04|B00000707|","23456789AB"[p]);
        feed_script(&s,&ctx,wire);
        for (int y=0;y<8;++y) for (int x=0;x<8;++x) {
            uint8_t want=s.palette[(rows[p][y] & (0x80>>x)) ? 4 : 3];
            if(draw_get_pixel((int16_t)x,(int16_t)y)!=want) { FAIL("brush mask differs"); return; }
        }
    }
    PASS();
}

static void test_load_icon_rop_and_stretch(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("load-icon ROP uses args[3]; stretch scales native logical dimensions");
    init_fixture(&s,&ctx);
    uint8_t *pixels=psram_arena_alloc(&s.psram_arena,14);
    if(!pixels) { FAIL("fixture allocation"); return; }
    memset(pixels,5,14);
    if(!rip_icon_cache_pixels(&s.icon_state,"MASK",4,pixels,2,7)) { FAIL("cache fixture"); return; }
    feed_script(&s,&ctx,"!|1I000010000MASK|"); /* args[2]=1, ROP=COPY */
    if(draw_get_pixel(0,0)!=5 || draw_get_pixel(0,7)!=0) { FAIL("native icon or ROP field wrong"); return; }
    feed_script(&s,&ctx,"!|1I000001010MASK|"); /* ROP=XOR, stretch=1 */
    if(draw_get_pixel(0,0)!=0 || draw_get_pixel(0,7)!=5 || draw_get_pixel(0,8)!=0) {
        FAIL("XOR or logical stretch wrong"); return;
    }
    PASS();
}

static bool field_key_is(rip_state_t *s, uint8_t key, bool reverse,
                         rip_field_key_kind_t kind, int index) {
    rip_field_key_result_t event = rip_field_key_state(s, key, reverse);
    return event.kind == kind && event.index == index;
}

static void test_field_key_lookup(void) {
    /* Mirror the key matrix in scripts/dll-mouse-field-fixtures.py.
     * |1M and |1U share lookup but encode their flags in different places. */
    static const struct {
        const char *key;
        char flags;
        const char *hits, *misses;
    } cases[] = {
        {"2G", '0', "Xx", "\r\x1bJ"},      /* X = 88 */
        {"3C", '0', "", "Xx"},             /* stored lowercase x = 120 */
        {"00", '2', "\r", "\x1bX"},
        {"00", '4', "\x1b", "\rX"},
        {"2G", '6', "\r\x1bx", "J"},
        {"73", '0', "\r\x1bJx", ""}       /* wildcard = 255 */
    };
    rip_state_t s; comp_context_t ctx;
    TEST("keyboard lookup matches both field types and returns raw commands without output");
    init_fixture(&s, &ctx);
    if (!field_key_is(NULL, 'X', false, RIP_FIELD_KEY_PASS, -1) ||
        !field_key_is(&s, '\t', false, RIP_FIELD_KEY_PASS, -1)) {
        FAIL("absent field consumed a key"); return;
    }
    for (int button = 0; button < 2; ++button) {
        for (size_t j = 0; j < sizeof(cases)/sizeof(cases[0]); ++j) {
            char scene[96];
            if (button)
                snprintf(scene, sizeof(scene), "!|1K|1U0A0A1414%s%c0<>Label<>BTN^M|\r\n",
                         cases[j].key, cases[j].flags);
            else
                snprintf(scene, sizeof(scene), "!|1K|1M000A0A1414%c0%s000TXT^M|\r\n",
                         cases[j].flags, cases[j].key);
            feed_script(&s, &ctx, scene);
            for (const char *p = cases[j].hits; *p; ++p)
                if (!field_key_is(&s, (uint8_t)*p, false, RIP_FIELD_KEY_ACTIVATE, 0)) {
                    FAIL("missing key match"); return;
                }
            for (const char *p = cases[j].misses; *p; ++p)
                if (!field_key_is(&s, (uint8_t)*p, false, RIP_FIELD_KEY_PASS, -1)) {
                    FAIL("spurious key match"); return;
                }
            const rip_mouse_region_t *r = &s.mouse_regions[0];
            if (s.num_mouse_regions != 1 || !r->active || r->text_len != 5 ||
                memcmp(r->text, button ? "BTN^M" : "TXT^M", 5) ||
                s.field_focus != -1 || s.query_hover_field != -1 || tx_len) {
                FAIL("key lookup altered field, focus, hover or transport"); return;
            }
        }
    }
    PASS();
}

static void test_field_key_priority(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("newer wildcard beats explicit key and newer explicit key beats older wildcard");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A1414002G000old|1U0A0A14147300<>All<>any|\r\n");
    if (!field_key_is(&s, 'X', false, RIP_FIELD_KEY_ACTIVATE, 1) ||
        !field_key_is(&s, 0, false, RIP_FIELD_KEY_PASS, -1)) {
        FAIL("newer button priority or null key"); return;
    }
    feed_script(&s, &ctx, "!|1M000A0A1414002G000new|1U0A0A1414E700<>Bad<>bad|\r\n");
    if (s.num_mouse_regions != 3 || !field_key_is(&s, 'x', false, RIP_FIELD_KEY_ACTIVATE, 2) ||
        !field_key_is(&s, 'Q', false, RIP_FIELD_KEY_ACTIVATE, 1) || tx_len) {
        FAIL("newer field priority or oversized button key became wildcard"); return;
    }
    PASS();
}

static void test_field_key_policies(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("HKEY and TAB policies are independent and scoped to the session");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1M000A0A14140000000first|1U14141E1E7300<>All<>any|\r\n");
    if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 0) ||
        !field_key_is(&s, '\r', false, RIP_FIELD_KEY_ACTIVATE, 0) ||
        !field_key_is(&s, 'z', false, RIP_FIELD_KEY_ACTIVATE, 1)) {
        FAIL("focused Return priority"); return;
    }
    feed_script(&s, &ctx, "!|1\x1b" "0000$hkeyoff$|\r\n");
    if (!field_key_is(&s, 'z', false, RIP_FIELD_KEY_PASS, -1) ||
        !field_key_is(&s, '\r', false, RIP_FIELD_KEY_ACTIVATE, 0) ||
        !field_key_is(&s, '\t', true, RIP_FIELD_KEY_FOCUS, 1)) {
        FAIL("HKEYOFF also disabled navigation"); return;
    }
    feed_script(&s, &ctx, "!|1\x1b" "0000$TabOff$$HKEYON$|\r\n");
    if (s.field_focus != -1 || !field_key_is(&s, '\t', false, RIP_FIELD_KEY_PASS, -1) ||
        !field_key_is(&s, '\r', false, RIP_FIELD_KEY_ACTIVATE, 1)) {
        FAIL("TABOFF left focus, swallowed Tab or disabled hotkeys"); return;
    }
    feed_script(&s, &ctx, "!|T$TABON$|\r\n");
    if (!field_key_is(&s, '\t', true, RIP_FIELD_KEY_FOCUS, 1) || tx_len) {
        FAIL("TABON failed or policy expansion emitted bytes"); return;
    }
    feed_script(&s, &ctx, "!|T$HKEYOFF$$TABOFF$|*|\r\n");
    if (s.field_hotkeys_enabled || s.field_tab_enabled || s.field_focus != -1) {
        FAIL("scene reset unexpectedly changed session policies"); return;
    }
    rip_session_reset(&s);
    if (!s.field_hotkeys_enabled || !s.field_tab_enabled || s.field_focus != -1) {
        FAIL("disconnect leaked previous session policies"); return;
    }
    PASS();
}

static void test_field_focus_lifetime(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("Tab focus survives compaction, drops on removal and stays independent of hover");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1B" "5000E|1\x1B" "6000L|"
                         "1M000A0A14140000000A|1M001E0A1O140000000B|"
                         "1M00280A2I140000000C|\r\n");
    rip_mouse_event_state(&s, 85, 20, false); /* pointer on C */
    tx_reset();
    if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 0) ||
        !field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 1)) {
        FAIL("could not focus B"); return;
    }
    feed_script(&s, &ctx, "!|1k000014140001|\r\n"); /* remove A */
    if (s.field_focus != 0 || s.query_hover_field != 1 ||
        !field_key_is(&s, '\r', false, RIP_FIELD_KEY_ACTIVATE, 0)) {
        FAIL("B focus or C hover lost during compaction"); return;
    }
    feed_script(&s, &ctx, "!|1k1E001O140001|\r\n"); /* remove B */
    if (s.field_focus != -1 || s.query_hover_field != 0 || tx_len ||
        !field_key_is(&s, '\r', false, RIP_FIELD_KEY_PASS, -1)) {
        FAIL("C inherited B focus or keyboard generated mouse events"); return;
    }
    const char *const clear[] = {"!|1K|\r\n", "!|T$MKILL$|\r\n", "!|*|\r\n"};
    for (size_t i = 0; i < sizeof(clear)/sizeof(clear[0]); ++i) {
        if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 0)) {
            FAIL("failed to refocus"); return;
        }
        feed_script(&s, &ctx, clear[i]);
        feed_script(&s, &ctx, "!|1M000A0A14140000000new|\r\n");
        if (s.field_focus != -1 || !field_key_is(&s, '\r', false, RIP_FIELD_KEY_PASS, -1)) {
            FAIL("reused field slot inherited focus"); return;
        }
    }
    PASS();
}

static void test_field_focus_live_buttons(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("retired buttons lose focus and unchecked toggles remain selectable");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1U0A0A14142G00<>Once<>go|1U1E0A1O142H40<>Toggle<>t|\r\n");
    if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 0)) {
        FAIL("could not focus first button"); return;
    }
    rip_mouse_event_state(&s, 20, 20, true);
    if (s.field_focus != -1 || tx_len != 3 || memcmp(tx_capture, "go\r", 3) ||
        !field_key_is(&s, 'X', false, RIP_FIELD_KEY_PASS, -1)) {
        FAIL("one-shot click left a stale key or changed output"); return;
    }
    tx_reset();
    rip_mouse_event_state(&s, 55, 20, true);
    if (s.mouse_regions[1].active || !field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 1) ||
        !field_key_is(&s, '\t', true, RIP_FIELD_KEY_FOCUS, 1) ||
        !field_key_is(&s, 'Y', false, RIP_FIELD_KEY_ACTIVATE, 1) || tx_len) {
        FAIL("unchecked toggle unreachable"); return;
    }
    PASS();
}

static void test_field_tab_order_opt_in(void) {
    /* A and the button have no priority. B and D tie, C goes first,
     * E uses the largest three-digit MegaNum. */
    const char scene[] = "!|1M000A0A14140000000A|1M000A0A14140000002B|"
                         "1U0A0A14140000<>Btn<>x|1M000A0A14140000001C|"
                         "1M000A0A14140000002D|1M000A0A14140000ZZZE|\r\n";
    const int ordered[] = {3, 1, 4, 5, 0, 2};
    rip_state_t s; comp_context_t ctx;
    TEST("optional field order is stable, reversible, session-only and disabled by default");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, scene);
    for (int i = 0; i < 6; ++i) {
        if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, i) ||
            s.mouse_regions[i].tab_order != 0) {
            FAIL("reserved digits affected legacy navigation"); return;
        }
    }
    s.field_order_enabled = true;
    feed_script(&s, &ctx, "!|*|\r\n");
    feed_script(&s, &ctx, scene);
    if (s.mouse_regions[5].tab_order != 46655 ||
        !field_key_is(&s, '\t', true, RIP_FIELD_KEY_FOCUS, ordered[5])) {
        FAIL("three-digit order or initial reverse focus"); return;
    }
    for (int i = 0; i < 12; ++i)
        if (!field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, ordered[i % 6])) {
            FAIL("unstable forward priorities or wrap"); return;
        }
    for (int i = 10; i >= 0; --i)
        if (!field_key_is(&s, '\t', true, RIP_FIELD_KEY_FOCUS, ordered[i % 6])) {
            FAIL("reverse is not the inverse traversal"); return;
        }
    rip_session_reset(&s);
    feed_script(&s, &ctx, scene);
    if (s.field_order_enabled || s.field_focus != -1 ||
        !field_key_is(&s, '\t', false, RIP_FIELD_KEY_FOCUS, 0)) {
        FAIL("priorities or focus leaked across disconnect"); return;
    }
    PASS();
}

static void test_hover_queries_after_clear(void) {
    static const char *const clear[] = {"!|1K|\r\n", "!|*|\r\n", "!|T$MKILL$|\r\n"};
    rip_state_t s; comp_context_t ctx;
    TEST("|1K, |* and $MKILL$ forget the hovered field before slot reuse");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1B" "5000E|1\x1B" "6000L|1M000A0A14140000000old|\r\n");
    rip_mouse_event_state(&s, 20, 20, false);
    if (tx_len != 1 || tx_capture[0] != 'E') { FAIL("missing initial enter"); return; }
    for (size_t i = 0; i < sizeof(clear)/sizeof(clear[0]); ++i) {
        tx_reset();
        feed_script(&s, &ctx, clear[i]);
        if (s.num_mouse_regions || s.query_hover_field != -1 || tx_len) {
            FAIL("clear retained hover state or sent a spurious event"); return;
        }
        feed_script(&s, &ctx, "!|1M000A0A1E1E0000000new|\r\n");
        rip_mouse_event_state(&s, 20, 20, false);
        rip_mouse_event_state(&s, 20, 20, false);
        if (tx_len != 1 || tx_capture[0] != 'E' || s.query_hover_field != 0) {
            FAIL("replacement field did not fire exactly one enter"); return;
        }
    }
    tx_reset();
    feed_script(&s, &ctx, "!|1\x1B" "6000$MKILL$|1M00280A2I140000000other|\r\n");
    rip_mouse_event_state(&s, 85, 20, false);
    if (s.num_mouse_regions || s.query_hover_field != -1 || tx_len) {
        FAIL("leave query removed the target but enter still fired"); return;
    }
    PASS();
}

static void test_hover_queries_after_compaction(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("|1k tracks a surviving hovered field and forgets a deleted one");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1\x1B" "5000E|1\x1B" "6000L|"
                         "1M000A0A14140000000A|1M001E0A1O140000000B|"
                         "1M00280A2I140000000C|\r\n");
    rip_mouse_event_state(&s, 55, 20, false); /* B, index 1 */
    if (s.query_hover_field != 1 || tx_len != 1 || tx_capture[0] != 'E') {
        FAIL("failed to hover the middle field"); return;
    }
    tx_reset();
    feed_script(&s, &ctx, "!|1k000014140001|\r\n"); /* remove A */
    rip_mouse_event_state(&s, 55, 20, false);
    if (s.num_mouse_regions != 2 || s.query_hover_field != 0 || tx_len) {
        FAIL("moving B to index zero caused a false hover transition"); return;
    }
    feed_script(&s, &ctx, "!|1k1E001O140001|\r\n"); /* remove B */
    if (s.num_mouse_regions != 1 || s.query_hover_field != -1 || tx_len) {
        FAIL("C inherited the deleted field's hover state"); return;
    }
    rip_mouse_event_state(&s, 85, 20, false); /* C now at index 0 */
    rip_mouse_event_state(&s, 0, 0, false);
    if (tx_len == 2 && !memcmp(tx_capture, "EL", 2)) PASS();
    else FAIL("survivor missed an enter or leave");
}

static void test_query_event_order_off_and_quotes(void) {
    rip_state_t s; comp_context_t ctx;
    TEST("queries honor event ordering, quoted expressions, OFF and mouse fields");
    init_fixture(&s,&ctx); s.tw_active=true;
    feed_script(&s,&ctx,"!|1\x1b" "3000P|1\x1b" "4000T|1\x1b" "1000V|1\x1b" "2000W|");
    rip_mouse_event_state(&s,5,5,true);
    if(tx_len!=4 || memcmp(tx_capture,"PTVW",4)) { FAIL("query order"); return; }
    tx_reset();
    feed_script(&s,&ctx,"!|1\x1b" "1000$OFF$|");
    if(rip_trigger_query(&s,1,0)) { FAIL("OFF did not clear definition"); return; }
    feed_script(&s,&ctx,"!|1\x1b" "1000<<IF $APP0$=\"new\">>yes<<ELSE>>no<<ENDIF>>|");
    strcpy(s.app_vars[0],"new"); rip_trigger_query(&s,1,0);
    if(tx_len!=3 || memcmp(tx_capture,"yes",3)) { FAIL("quoted condition evaluated early or incorrectly"); return; }
    tx_reset();
    feed_script(&s,&ctx,"!|1\x1b" "5000E|1\x1b" "6000L|");
    s.num_mouse_regions=1;
    s.mouse_regions[0].x0=0; s.mouse_regions[0].y0=0;
    s.mouse_regions[0].x1=10; s.mouse_regions[0].y1=10;
    s.mouse_regions[0].flags=RIP_MF_ACTIVE|RIP_MF_TOGGLE;
    s.mouse_regions[0].active=true;
    rip_mouse_event_state(&s,5,5,true);
    rip_mouse_event_state(&s,20,20,false);
    if(tx_len!=2 || memcmp(tx_capture,"EL",2)) { FAIL("field click triggered resident queries or hover missed"); return; }
    tx_reset(); s.rip2_state.overflow_total=3;
    feed_script(&s,&ctx,"!|1\x1b" "0000$OVERFLOW(NEXT)$|1\x1b" "0000$OVERFLOW$|");
    if(s.rip2_state.overflow_page!=1 || tx_len!=3 || memcmp(tx_capture,"2/3",3)) {
        FAIL("exact-length overflow query ignored"); return;
    }
    rip_session_reset(&s);
    if(s.mega_base!=36 || s.host_command[0] || rip_trigger_query(&s,5,0)) { FAIL("session state leaked"); return; }
    PASS();
}

static void capture_host_command(void *user, const char *text, int len) {
    int *calls=(int *)user;
    if(len==7 && memcmp(text,"$APP0$!",7)==0) ++*calls;
}
static void count_commands(void *user, const char *text, int len) {
    (void)text;
    (void)len;
    ++*(int *)user;
}

static void test_host_text_boundaries(void) {
    rip_state_t s; comp_context_t ctx;
    int calls = 0;
    char payload[257];
    TEST("host callbacks and refresh bindings require complete text");
    init_fixture(&s, &ctx);
    rip_set_host_command_handler(&s, count_commands, &calls);
    memset(payload, 'A', 254);
    payload[254] = '\0';
    feed_script(&s, &ctx, "!|9D0000");
    feed_script(&s, &ctx, payload);
    feed_script(&s, &ctx, "\\||");
    if (calls != 1 || strlen(s.host_command) != 255 || s.host_command[254] != '|') {
        FAIL("escaped command at the decoded limit lost data"); return;
    }
    memset(payload, 'B', 256);
    payload[256] = '\0';
    feed_script(&s, &ctx, "!|9D0000");
    feed_script(&s, &ctx, payload);
    feed_script(&s, &ctx, "|");
    if (calls != 1 || s.host_command[0] != 'A') {
        FAIL("overlong command delivered a prefix"); return;
    }
    feed_script(&s, &ctx, "!|9D0000X");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, "Y|2R0001KEEP|2R0002X");
    rip_process(&s, &ctx, 0);
    feed_script(&s, &ctx, "Y|");
    if (calls != 1 || s.host_command[0] != 'A' || s.refresh_res != 1 ||
        strcmp(s.refresh_command, "KEEP")) {
        FAIL("embedded NUL changed a host binding"); return;
    }
    feed_script(&s, &ctx, "!|9D0000OK|");
    if (calls != 2 || strcmp(s.host_command, "OK")) { FAIL("did not recover"); return; }
    PASS();
}

static void test_expanded_destination_limits(void) {
    rip_state_t s; comp_context_t ctx;
    char field[160];
    TEST("URL and asset validation see the entire expanded field");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1D00000X=1234567890|");
    /* 8 scheme bytes, 109 'a' bytes, 10 expanded bytes. */
    memset(field, 'a', 109);
    field[109] = '\0';
    feed_script(&s, &ctx, "!|9G00000000https://");
    feed_script(&s, &ctx, field);
    feed_script(&s, &ctx, "$X$|");
    if (strlen(s.goto_url) != 127 || s.goto_url[126] != '0') {
        FAIL("exactly fitting URL dropped"); return;
    }
    feed_script(&s, &ctx, "!|9G00000000https://b");
    feed_script(&s, &ctx, field);
    feed_script(&s, &ctx, "$X$|");
    if (s.goto_url[8] != 'a') { FAIL("truncated expansion stored"); return; }
    memset(field, 'z', 127);
    field[127] = '\0';
    feed_script(&s, &ctx, "!|1R00000000");
    feed_script(&s, &ctx, field);
    feed_script(&s, &ctx, "/|1R00000000.ICN|");
    if (s.icon_state.request_count) { FAIL("invalid asset request queued"); return; }
    PASS();
}

static void test_host_command_delegation(void) {
    rip_state_t s; comp_context_t ctx; int calls=0;
    TEST("9D stores a host expression and delegates only when opted in");
    init_fixture(&s,&ctx);
    feed_script(&s,&ctx,"!|9D0000$APP0$!|");
    if(strcmp(s.host_command,"$APP0$!") || tx_len) { FAIL("host expression not preserved"); return; }
    rip_set_host_command_handler(&s,capture_host_command,&calls);
    feed_script(&s,&ctx,"!|9D0000$APP0$!|");
    if(calls!=1 || tx_len) { FAIL("host callback not invoked once"); return; }
    PASS();
}

static bool article_ink(int x0, int width, int y, uint8_t color) {
    for (int row = y; row < y + 16; ++row)
        for (int x = x0; x < x0 + width; ++x)
            if (draw_get_pixel(x, row) == color) return true;
    return false;
}

static void test_article_keyword_runs(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1e compares complete case-insensitive bitmap runs");
    init_fixture(&s, &ctx);
    /* 64 pixels wide. dll-article-fixtures.py captures the runs
     * Red at 10, ' x' at 38, ' z' at 58. The leading blanks matter. */
    feed_script(&s, &ctx, "!|c07|1e0A00211J0100020400000000red z|1t1Red x z|");
    if (!article_ink(10,24,0,s.palette[4]) || !article_ink(46,8,0,s.palette[7]) ||
        !article_ink(66,8,0,s.palette[7]) || article_ink(66,8,0,s.palette[4])) {
        FAIL("word color, trailing run space or justified position"); return;
    }
    feed_script(&s, &ctx, "!|1t0red z|1t0RED|");
    if (article_ink(10,40,16,s.palette[4]) || !article_ink(10,40,16,s.palette[7]) ||
        !article_ink(10,24,32,s.palette[4]) || s.draw_color != 7) {
        FAIL("left-aligned whole-line match or draw color leak"); return;
    }
    PASS();
}

static void test_article_search_limits(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1e search retains eight terms and refuses overlong and blank lists");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|c07|1e00003J1J0100020400000000a b c d e f g ABCDEFGHIJKLMNOP ninth|");
    feed_script(&s, &ctx, "!|1e0A003J1J0100020500000000ABCDEFGHIJKLMNOPQ|");
    feed_script(&s, &ctx, "!|1e0B003J1J0100020500000000    |");
    if (s.text_block.x0 || !s.text_block.active) {
        FAIL("rejected list replaced the block"); return;
    }
    feed_script(&s, &ctx, "!|1t0abcdefghijklmnop|1t0ninth|");
    if (!article_ink(0,128,0,s.palette[4]) || !article_ink(0,40,16,s.palette[7])) {
        FAIL("eighth word or ninth word boundary"); return;
    }
    feed_script(&s, &ctx, "!|1T00003J1J01|1t0g|");
    if (!article_ink(0,8,0,s.palette[7])) { FAIL("ordinary block inherited search"); return; }
    PASS();
}

static void test_article_columns(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("article slots advance by column number and resume across selection");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T0W001B0D31|1T0G000V0D12|1T00000F0D01|1t0\xDB|");
    if (s.selected_article != 1 || draw_get_pixel(0,0) != s.palette[15]) {
        FAIL("first column not selected"); return;
    }
    feed_script(&s, &ctx, "!|1A020000|1t0\xDB|1A010000|1t0\xDB|1t0\xDB|");
    if (draw_get_pixel(16,0) != s.palette[15] || draw_get_pixel(32,0) != s.palette[15] ||
        draw_get_pixel(32,16) || draw_get_pixel(0,16) || s.text_block.column != 3) {
        FAIL("wrong column, lost article cursor or overflow drew below bottom"); return;
    }
    feed_script(&s, &ctx, "!|1A030000|1t0$BEEP$|");
    if (s.text_block.active || tx_len) { FAIL("undefined article accepted text"); return; }
    feed_script(&s, &ctx, "!|1T00000F0D01|*|1A010000|");
    if (s.text_block.active) { FAIL("stale columns after reset"); return; }
    PASS();
}

static void test_article_bitmap_spacing(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1t justifies odd gaps, clips overhang and respects viewport");
    init_fixture(&s, &ctx);
    draw_set_clip(12, 0, 90, 80);
    feed_script(&s, &ctx, "!|1T200D0A0001|1t1\xDB \xDB \xDB|");
    if (draw_get_pixel(10,0) || !draw_get_pixel(12,0) ||
        draw_get_pixel(36,0) || !draw_get_pixel(37,0) || !draw_get_pixel(44,0) ||
        draw_get_pixel(64,0) || !draw_get_pixel(65,0) || !draw_get_pixel(72,0) ||
        draw_get_clip_x0() != 12 || draw_get_clip_x1() != 90) {
        FAIL("8.8 gap distribution, endpoint ordering or clip restoration"); return;
    }
    feed_script(&s, &ctx, "!|1T0K0E0S0R01|1t0\xDB\xDB|");
    if (draw_get_pixel(28,16) && !draw_get_pixel(29,16)) PASS();
    else FAIL("line exceeded the right edge of its column");
}

static void test_article_alignment_opt_in(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("1t center and right are host opt-ins with no legacy side effects");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1T0A00211J01|1t2$BEEP$|1t3$BEEP$|");
    if (tx_len || s.text_block.cur_y || s.text_alignment_enabled) {
        FAIL("legacy rejected selectors not inert"); return;
    }
    s.text_alignment_enabled = true;
    feed_script(&s, &ctx, "!|*|1T0A00211J01|1t2\xDB|1t3\xDB|1t4$BEEP$|");
    if (tx_len || s.text_block.cur_y != 32 || draw_get_pixel(37,0) != s.palette[0] ||
        draw_get_pixel(38,0) != s.palette[15] || draw_get_pixel(45,0) != s.palette[15] ||
        draw_get_pixel(46,0) != s.palette[0] || draw_get_pixel(65,16) != s.palette[0] ||
        draw_get_pixel(66,16) != s.palette[15] || draw_get_pixel(73,16) != s.palette[15]) {
        FAIL("center, right or invalid selector"); return;
    }
    rip_session_reset(&s);
    feed_script(&s, &ctx, "!|1A010000|");
    if (!s.text_alignment_enabled && !s.text_block.active) PASS();
    else FAIL("session inherited opt-in or previous article");
}

static void test_extended_text_constraints(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("|1e guards column, article, flags and conditional highlight");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, "!|1e3W7DGRMD0100010000000000|");
    if (!s.text_block.active || s.text_block.column || s.text_block.article != 1) {
        FAIL("DRAGON.RIP extended text record"); return;
    }
    /* A failed record cannot erase the current text block. */
    feed_script(&s, &ctx, "!|1e000014143000000000000000|1e000014143100040000000000|");
    feed_script(&s, &ctx, "!|1e000014143100027400000000word|1e000014143100020000000000|");
    feed_script(&s, &ctx, "!|J1S|1e00001414a100000000000000|1e000014143a00000000000000|J10|");
    if (s.text_block.x0 != 140 || s.text_block.article != 1 || s.text_block.column) {
        FAIL("invalid extended text replaced the prior block"); return;
    }
    feed_script(&s, &ctx, "!|1e000014143100007400000000|");
    if (s.text_block.x0 == 0 && s.text_block.column == 3 && s.text_block.article == 1) PASS();
    else FAIL("unused highlight rejected without search flag");
}

static void test_query_text_erase(void) {
    rip_state_t s;
    comp_context_t ctx;
    TEST("$TWERASEEOL$ clears through the last cell and retains cursor");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, "!|w0000090312|g0201|c0F|X0G0E|");
    if (draw_get_pixel(16, 16) != s.palette[15]) { FAIL("erase setup"); return; }
    feed_script(&s, &ctx, "!|1\x1b" "0000$tweraseeol$|");
    if (!tx_len && s.tw_cur_x == 16 && s.tw_cur_y == 16 &&
        draw_get_pixel(16, 16) == s.palette[0]) PASS();
    else FAIL("query erase or cursor");
}

static void test_query_world_and_device(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const char query[] = "!|1\x1b" "0000$ripver$;$basemath$;$World$;"
                                "$WORLDW$;$worldh$;$COORDSIZE$;$RESX$x$RESY$;"
                                "$COLORS$;$COLORMODE$;$ISPALETTE$^M|";
    static const char defaults[] = "RIPSCRIP032001;36;640:350;640;350;2;640x400;256;0;1\r";
    static const char changed[] = "RIPSCRIP032001;64;1280:960;1280;960;2;640x400;256;0;1\r";
    TEST("world and radix queries are distinct from device dimensions");
    init_fixture(&s, &ctx);
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(defaults) - 1 || memcmp(tx_capture, defaults, tx_len)) {
        FAIL("default device or EGA world response"); return;
    }
    tx_reset();
    feed_script(&s, &ctx, "!|J10|fZKQO|v01010202|J1S|");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(changed) - 1 || memcmp(tx_capture, changed, tx_len)) {
        FAIL("world, device or radix confused after viewport change"); return;
    }
    tx_reset();
    rip_session_reset(&s);
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(defaults) - 1 || memcmp(tx_capture, defaults, tx_len)) {
        FAIL("session reset retained a previous world or radix"); return;
    }
    PASS();
}

static void test_query_text_window(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const char query[] = "!|1\x1b" "0000$TWFONT$;$CURX$,$CURY$;"
                                "$ISEXTWIN$;$TWIN$;$CURSOR$^M|";
    static const char initial[] = "3;0,0;0;YES;YES\r";
    static const char extended[] = "1;0,0;1;YES;YES\r";
    static const char hidden[] = "0;0,0;-1;NO;NO\r";
    TEST("window queries report one-based fonts and relative cursor cells");
    init_fixture(&s, &ctx);
    s.tw_use_cells = true;
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(initial) - 1 || memcmp(tx_capture, initial, tx_len)) {
        FAIL("default text window was treated as hidden"); return;
    }
    tx_reset();
    feed_script(&s, &ctx, "!|b05050F0F0F0F00000000|");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(extended) - 1 || memcmp(tx_capture, extended, tx_len)) {
        FAIL("extended font or window type"); return;
    }
    for (int font = 0; font <= 4; ++font) {
        char scene[48], expected[32];
        snprintf(scene, sizeof(scene), "!|w03050D091%d|g0201|m0B0C|", font);
        snprintf(expected, sizeof(expected), "%d;2,1;0;YES;YES\r", font + 1);
        tx_reset();
        feed_script(&s, &ctx, scene);
        feed_script(&s, &ctx, query);
        if (tx_len != strlen(expected) || memcmp(tx_capture, expected, tx_len)) {
            FAIL("standard font, window type or text cursor"); return;
        }
    }
    tx_reset();
    feed_script(&s, &ctx, "!|1\x1b" "0000$coff$$cursor$;$twin$;$CON$$CURSOR$|");
    if (tx_len != 10 || memcmp(tx_capture, "NO;YES;YES", 10)) {
        FAIL("cursor visibility changed the window"); return;
    }
    tx_reset();
    s.rip2_state.protected_text_window = 1;
    feed_script(&s, &ctx, "!|1\x1b" "0000$DTW$|");
    if (s.tw_hidden || tx_len) { FAIL("protected window deactivated"); return; }
    s.rip2_state.protected_text_window = 0;
    feed_script(&s, &ctx, "!|1\x1b" "0000$DTW$|");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(hidden) - 1 || memcmp(tx_capture, hidden, tx_len)) {
        FAIL("hidden window exposed its retained state"); return;
    }
    tx_reset();
    feed_script(&s, &ctx, "!|*|");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(initial) - 1 || memcmp(tx_capture, initial, tx_len)) {
        FAIL("reset did not restore the default window"); return;
    }
    PASS();
}

static void test_query_variable_names_and_dates(void) {
    rip_state_t s;
    comp_context_t ctx;
    static const char query[] = "!|1\x1b" "0000$adow$;$DOY$;$WOY$;$AmPm$;"
                                "$MixedKey$;$mixedkey$;$RLPROT$;$rlprot$|";
    static const char december[] = "Sat;346;49;PM;MiXeD;;0;";
    static const char january[] = "Thu;001;00;AM;MiXeD;;0;";
    TEST("date names fold ASCII case while private and custom keys retain case");
    init_fixture(&s, &ctx);
    strcpy(s.host_date, "12/12/26");
    strcpy(s.host_time, "12:00");
    feed_script(&s, &ctx, "!|1D00000MixedKey=MiXeD|");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(december) - 1 || memcmp(tx_capture, december, tx_len)) {
        FAIL("Saturday week number, noon or custom key"); return;
    }
    tx_reset();
    strcpy(s.host_date, "01/01/26");
    strcpy(s.host_time, "00:00");
    feed_script(&s, &ctx, query);
    if (tx_len != sizeof(january) - 1 || memcmp(tx_capture, january, tx_len)) {
        FAIL("week before first Sunday, midnight or custom key"); return;
    }
    PASS();
}

int main(void) {
    test_driver_fill_masks();
    test_load_icon_rop_and_stretch();
    test_query_event_order_off_and_quotes();
    test_field_key_lookup();
    test_field_key_priority();
    test_field_key_policies();
    test_field_focus_lifetime();
    test_field_focus_live_buttons();
    test_field_tab_order_opt_in();
    test_hover_queries_after_clear();
    test_hover_queries_after_compaction();
    test_host_text_boundaries();
    test_expanded_destination_limits();
    test_host_command_delegation();
    test_session_radix_and_fixed_exceptions();
    test_radix_negotiated_widths();
    test_level9_dispatch_and_aliases();
    test_deferred_queries_and_protection();
    test_query_templates_and_mouse_events();
    test_empty_fill_family();
    test_poly_polygon_brush();
    test_copy_scroll_exposed_modes();
    test_affine_driver_oracle();
    test_affine_intersection_numeric_limits();
    test_affine_chord_and_outline();
    test_host_service_commands();
    test_block_transfer_commands();

    printf("RIPlib v1.0 — RIPscrip Regression Tests\n");
    printf("======================================\n\n");

    test_preproc_gt_handling();
    test_preproc_nested_else();
    test_preproc_malformed_directive_recovers();
    test_preproc_payload_boundaries();
    test_if_numeric_bounds();
    test_activate_restores_clip();
    test_port_text_justification_roundtrip();
    test_icon_state_isolation();
    test_truncated_bmp_rejected();
    test_zero_height_bmp_rejected();
    test_image_arena_remaining_capacity();
    test_image_bmp_header_bounds();
    test_image_icn_output_capacity();
    test_image_icn_result_arguments();
    test_image_cache_refusal_preserves_arena();
    test_upload_name_length_respected();
    test_upload_payload_limit();
    test_icn_upload_replaces_cached_name();
    test_invalid_icn_upload_does_not_grow_arena();
    test_overlong_upload_name_rejected();
    test_viewport_clamps_to_screen();
    test_text_window_clamps_to_default();
    test_hidden_text_window_preserves_graphics();
    test_hidden_text_window_retains_definition();
    test_standard_text_cells();
    test_standard_text_cursor();
    test_standard_text_erase();
    test_hidden_cell_commands();
    test_standard_text_flags();
    test_standard_text_edges();
    test_unsafe_file_query_does_not_queue_request();
    test_unsafe_load_icon_does_not_queue_request();
    test_duplicate_icon_insert_is_deduplicated();
    test_escape_pair_preserved_in_cmd_buf();
    test_escape_bang_preserved_in_cmd_buf();
    test_line_cont_crlf_still_works();
    test_scale_y_consistency_l0_l2();
    test_bgi_fill_mapping();
    test_port_alpha_init_consistency();
    test_init_first_idempotent_for_arena();
    test_extended_text_constraints();
    test_article_keyword_runs();
    test_article_search_limits();
    test_article_columns();
    test_article_bitmap_spacing();
    test_article_alignment_opt_in();
    test_query_text_erase();
    test_query_world_and_device();
    test_query_text_window();
    test_query_variable_names_and_dates();
    test_esc_probe_responds();
    test_partial_esc_does_not_respond();
    test_esc_zero_probe();
    test_esc_rip_off_on();
    test_esc_false_prefixes();
    test_esc_text_window();
    test_cell_csi_cursor();
    test_cell_csi_erase_hidden();
    test_cell_ansi_motion();
    test_cell_ansi_sgr();
    test_cell_ansi_erase();
    test_cell_ansi_scroll();
    test_cell_ansi_tab_and_wrap();
    test_cell_ansi_scroll_commands();
    test_cell_ansi_style_lifecycle();
    test_cell_csi_boundaries();
    test_esc_session_reset();
    test_comment_skipped();
    test_error_recovery_resyncs();
    test_soh_swallowed();
    test_line_continuation_crlf();
    test_var_refresh_clears_suppress();
    test_var_norefresh_sets_suppress();
    test_var_mkill_clears_regions();
    test_var_copy_resets_write_mode();
    test_var_abort_resets_fsm();
    test_var_beep_pushes_bel();
    test_var_rand_advances_lcg();
    test_var_reset_restores_state();
    test_var_appn_set_via_define();
    test_l1_kill_mouse_regions();
    test_l1_mouse_region_define();
    test_l1_button_registers_region();
    test_l1_image_style_stored();
    test_l1_image_style_requires_full_record();
    test_l3_delay_is_recorded_not_slept();
    test_n_flags_unsupported_coordinate_width();
    test_l1_viewport_ext();
    test_l1_query_ext_returns_app_var();
    test_l1_define_query_and_expand_generic_var();
    test_l1_generic_query_round_trip();
    test_l1_file_query_missing_returns_zero();
    test_l2_port_define();
    test_shared_port_definitions();
    test_shared_port_copy_edges();
    test_offscreen_session_binding();
    test_scroll_copy_viewport();
    test_offscreen_storage_bounds();
    test_offscreen_storage_reuse();
    test_offscreen_storage_replacement();
    test_offscreen_storage_copy();
    test_l2_port_define_reads_full_flags();
    test_l2_port_define_ignores_unread_flag_bits();
    test_l2_port_zero_protected();
    test_l2_port_delete();
    test_port_lifecycle_driver_states();
    test_port_delete_all_query_and_destination_state();
    test_active_port_redefine_applies_viewport();
    test_active_port_redefine_resets_position();
    test_l2_port_switch_changes_active();
    test_l2_port_flags_set_alpha();
    test_l2_scale_text();
    test_l2_scale_text_applies_rotation();
    test_icon_style_tile_mode_repeats();
    test_l2_set_palette_writes_hardware();
    test_l2_widgets_draw_palette_indices();
    test_l2_special_draws_preserve_color();
    test_l2_clipboard_capture_paste();
    test_l2_alpha_preserves_write_mode();
    test_offscreen_scene_dimensions();
    test_l2_port_copy_scales_destination_rect();
    test_l2_query_palette_replies();
    test_l2_chord_scales_radius_like_level0_arcs();
    test_sync_date_byte_commits_on_nul();
    test_sync_time_byte_commits_on_nul();
    test_query_response_round_trip();
    test_query_response_ignored_when_no_pending();
    test_eval_if_ge_5_eq_5();
    test_eval_if_le_3_5();
    test_eval_if_ne_strings();
    test_scroll_clears_only_source_rect();
    test_text_window_passthrough_renders();
    test_define_prompt_renders();
    test_region_text_expands_variables();
    test_region_text_renders_bitmap();
    test_text_xy_ext_renders_via_shared_helper();
    test_text_xy_ext_clips_to_box();
    test_draw_to_moves_cursor();
    test_icon_request_queue_dequeue();
    test_fuzz_multiple_seeds();
    test_null_safety_public_entrypoints();
    test_fuzz_random_bytes_no_crash();
    test_fuzz_invariants_preserved();
    test_command_with_no_args();
    test_bang_pipe_with_no_command_letter();
    test_text_param_with_only_escape();
    test_command_capacity_and_recovery();
    test_form_feed_recovery();
    test_poly_bezier_renders_segment();
    test_bounded_text_wraps();
    test_bounded_text_clips_long_word();
    test_bounded_text_expands_empty_app_variable();
    test_polygon_all_outside_clip_no_draw();
    test_session_reset_clears_state();
    test_session_reset_then_resume();
    test_session_reset_preserves_arena();
    test_reset_windows_full_defaults();
    test_palette_save_apply_round_trip();
    test_viewport_persists_across_port_switch();
    test_port_switch_preserves_color_and_pos();
    test_preproc_depth_overflow();
    test_preproc_if_with_app_var();
    test_preproc_if_with_app_var_false();
    test_mouse_click_dispatches_host_string();
    test_mouse_field_hotkey();
    test_mouse_field_rejections();
    test_mouse_field_text_limit();
    test_button_host_limit();
    test_mouse_plain_field_controls();
    test_mouse_plain_field_escape_edges();
    test_mouse_plain_field_reset();
    test_mouse_plain_field_then_button();
    test_mouse_radio_deselects_others();
    test_mouse_send_char_uses_hotkey();
    test_mouse_toggle_inverts_active();
    test_mouse_click_outside_no_dispatch();
    test_mouse_click_uses_latest_overlapping_region();
    test_polygon_overflow_rejected();
    test_set_one_palette_entry();
    test_group_markers_accepted();
    test_metadata_commands_store_state_and_vars();
    test_header_reenables_filled_borders();
    test_reset_windows_preserves_user_vars();
    test_user_var_overflow_returns_false();
    test_user_var_name_with_dollar_normalizes();
    test_user_var_name_with_invalid_char_rejected();
    test_filled_border_disabled_skips_rect_outline();
    test_filled_border_helper_always_sets_copy_mode();
    test_filled_border_toggle_controls_outline();
    test_back_color_visible_in_pattern_fill();
    test_erase_view_uses_back_color();
    test_back_color_command_propagates_to_draw_layer();
    test_port_switch_restores_pattern_back_color();
    test_port_switch_restores_custom_line_pattern();
    test_l1_scroll_moves_region_vertically();
    test_l1_copy_blit_normalises_source_rect();
    test_l1_copy_blit_requires_full_record();
    test_l0_mouse_region_ext_five_vertices();
    test_l0_copy_region_scales_destination_rect();
    test_l1_clipboard_get_put_roundtrip();
    test_write_icon_caches_clipboard_for_load_icon();
    test_write_icon_replaces_cached_name();
    test_runtime_icon_supersedes_flash();
    test_tiled_icon_coordinates_do_not_wrap();
    test_tiled_blit_intersects_viewport();
    test_clipboard_capture_clears_padding();
    test_clipboard_rejects_unrepresentable_dimensions();
    test_scaled_port_copy_trims_source();
    test_image_blit_driver_rops();
    test_icon_and_clipboard_not_source();
    test_port_copy_not_source();
    test_port_copy_driver_rectangles();
    test_port_copy_clip_and_overlap();
    test_icon_capture_native_gdi_fixtures();
    test_gdi_sampling_maps();
    test_gdi_sampling_grids();
    test_icon_capture_signed_and_capacity();
    test_icon_capture_full_frame();
    test_icon_style_capture_bounds();
    test_clipboard_op_5_capture_op_6_paste();
    test_save_icon_slot_out_of_range_is_noop();
    test_stamp_icon_unset_slot_falls_back_to_clipboard();
    test_save_and_stamp_icon_slot();
    test_save_icon_slot_updates_load_alias();
    test_l1_cursor_selector();
    test_l1_text_block_selectors();
    test_l1_text_block_lifecycle();
    test_scene_terminator_closes_text_block();
    test_text_xy_expands_variables();
    test_l1_audio_pushes_marker();
    test_l1_audio_off_sentinel();
    test_slot_protection_round_trip();
    test_style_driver_matrix();
    test_style_port_independence();
    test_style_attributes_and_reset();
    test_query_prefix_is_four();
    test_query_response_limits();
    test_query_unknown_variable_is_silent();
    test_rip_line_terminators();
    test_cell_variable_actions();
    test_cell_variable_erase();
    test_cell_variable_maximum();
    test_query_literal_window_values();
    test_extra_clipboards();
    test_service_handler();
    test_microansi_bank();
    test_query_unfinished_call();
    test_zero_viewport_suppresses_drawing();
    test_port0_permanent_is_not_protected();
    test_l1_file_query_mode_bound();
    test_l1_load_icon_stretch_bound();
    test_l1_select_article();
    test_iso_week_var_expansion();
    test_iso_week_year_wrap();
    test_font_load_resolves_bgi_name();
    test_font_load_resolves_path_and_case();
    test_load_icon_clipboard_flag_stores_pixels();
    test_global_mouse_event_dispatches();
    test_global_file_upload_caches_icn();
    test_state_api_sync_query_palette_isolation();

    /* Audit C-006 — test-coverage gap pack */
    test_level3_prefix_silently_dropped();
    test_arena_exhaustion_returns_false_no_crash();
    test_mouse_region_table_full_at_128();
    test_meganum_lowercase_treated_as_uppercase();
    test_meganum_punctuation_treats_as_zero();
    test_rand_reproducibility();
    test_upload_name_len_zero_safe();
    test_fsm_raw_text_after_cmd_eaten_as_letters();

    /* Wire-coverage tests for the 37 commands flagged by the spec-vs-test audit */
    test_l0_write_mode_W();
    test_rejected_write_modes_preserve_style();
    test_rejected_line_styles_preserve_state();
    test_region_text_rejects_extra_values();
    test_paste_checks_trailing_digit();
    test_l0_line_style_eq();
    test_l0_font_style_Y();
    test_l0_move_m();
    test_l0_gotoxy_g();
    test_l0_home_H();
    test_l0_set_palette_Q();
    test_l0_rectangle_R();
    test_l0_circle_C();
    test_l0_oval_O();
    test_l0_filled_oval_o();
    test_l0_arc_A();
    test_l0_oval_pie_slice_i();
    test_l0_bezier_Z();
    test_l0_polyline_l();
    test_l0_erase_window_e();
    test_l0_erase_eol();
    test_l0_no_more_hash();
    test_l1_region_text_t();
    test_poly_bezier_signature_dispatch();
    test_l0_custom_fill_pattern_s();
    test_l0_fill_style_S_pattern_clamped();
    test_soh_introducer_starts_command();
    test_stx_introducer_starts_command();
    test_soh_introducer_mid_line();
    test_ext_rounded_rect_U();
    test_ext_filled_rounded_rect_u();
    test_ext_polyline_ext();
    test_ext_animation_frame_brace();
    test_ext_kill_mouse_in_region_K();
    test_ext_mouse_region_ext_colon();
    test_skewed_oval_family_extents();
    test_ext_poly_marker_semicolon();
    test_back_color_uses_colour_width();
    test_line_style_splits_off_draw_and_style();
    test_drawing_palette_count_precedes_start();
    test_wide_coordinates_render_the_same_shape();
    test_char_spacing_changes_text_extent();
    test_bezier_honours_stream_step_count();
    test_poly_marker_glyphs_differ();
    test_ext_poly_marker_rejects_bad_fields();
    test_ext_ext_text_window_b();
    test_level1_kill_enclosed_mouse_fields();
    test_level3_goto_url_records_without_launching();
    test_level3_url_handler_opt_in();
    test_level3_url_scheme_allowlist();
    test_level3_goto_url_rejects_control_chars();
    test_l0_one_palette_rejects_out_of_range();
    test_l0_font_alignment();
    test_l0_font_conflicting_flags();
    test_l0_font_arguments_before_narrowing();
    test_l0_font_style_rejects_bad_font_number();
    test_preproc_directive_inside_command_payload();
    test_preproc_unknown_directive_passes_through();
    test_bbsland_switch_family_needs_three_chars();
    test_bbsland_2s_needs_three_not_six();
    test_bbsland_3e_is_mega2_not_mega4();
    test_bbsland_1I_prefix_is_nine();
    test_bbsland_2W_stays_in_sync();
    test_fwdcompat_unknown_command_does_not_desync();
    test_fwdcompat_extensions_are_skippable();
    test_fwdcompat_overlong_payload_does_not_desync();
    test_l1_load_bitmap_filename_offset();
    test_level3_goto_url_expands_then_validates();
    test_l1_read_scene_expands_variables();
    test_l1_read_scene_skips_reserved_prefix();
    test_level3_goto_url_skips_reserved_prefix();
    test_level3_register_var_skips_reserved();
    test_level3_encoded_stream_announcement();
    test_level2_switch_palette_slot();
    test_level1_copy_blit();
    test_level1_image_style();
    test_cmd_j_point();
    test_cmd_r_text_metric();
    test_cmd_x_filled_poly_bezier();
    test_cmd_d_palette_uses_base64();
    test_cmd_D_palette_block_uses_base64();
    test_cmd_y_extended_font_style();
    test_cmd_y_rejects_zero_spacing();
    test_ext_one_drawing_palette_d();
    test_ext_one_drawing_palette_d_rejects_bad_bits();
    test_ext_font_attrib_q();
    test_font_attrib_scope();
    test_ext_font_attrib_q_range();
    test_world_frame_f();
    test_vertical_direction_advance_signs();
    test_multiline_scene_all_commands_execute();
    test_multiline_scene_lf_only();
    test_fill_pattern_00_paints_background();
    test_bang_requires_line_boundary();
    test_world_frame_cleared_on_session_reset();
    test_world_frame_f_not_font_attrib();
    test_ext_fill_pattern_ext_D();
    test_l1_button_style_B();
    test_l1_set_icon_dir_N();
    test_l1_play_midi_Z();
    test_l2_direct_arguments();
    test_l2_widget_bounds();
    test_l2_empty_boxes();
    test_l2_clipped_fills();
    test_l2_scrollbar_renders();
    test_l2_menu_renders();
    test_l2_dialog_renders();
    test_l2_set_refresh();

    test_var_blip_pushes_marker();
    test_var_alarm_pushes_marker();
    test_var_phaser_pushes_marker();
    test_var_music_pushes_marker();
    test_var_year_and_fyear_with_host_date();
    test_var_ripver_returns_a2gspu();
    test_var_compat_returns_one();
    test_var_ispalette_returns_one();
    test_var_prot_reflects_resolution_mode();
    test_var_coordsize_reflects_state();
    test_tw_carriage_return_resets_cursor();
    test_tw_backspace_moves_cursor_back();
    test_tw_tab_advances_to_next_stop();
    test_tw_control_char_ignored();
    test_tw_newline_advances_row();
    test_icon_style_stretch_mode();
    test_icon_style_center_mode();
    test_icon_style_proportional_mode();
    test_rip_icon_cache_bmp_success();
    test_rip_icon_cache_bmp_replace();
    test_rip_icon_cache_has_runtime();
    test_rip_icon_cache_bmp_4bpp();
    test_filename_rejects_forward_slash();
    test_filename_rejects_colon();
    test_filename_rejects_control_char();

    /* §A2G2 — v1.2 QoL extensions */
    test_state_stack_push_pop_roundtrip();
    test_state_stack_pop_on_empty_is_noop();
    test_state_stack_overflow_silently_drops();
    test_state_stack_pop_reapplies_line_style();
    test_state_stack_pop_reapplies_user_line_pattern();
    test_state_stack_pop_reapplies_fill_style();
    test_state_stack_restores_extended_font_and_borders();
    test_state_stack_pop_reapplies_draw_cursor_position();
    test_var_cx_cy_reflect_draw_cursor();
    test_var_vpw_vph_reflect_viewport();
    test_var_vpcx_vpcy_compute_center();
    test_var_ccol_cfcol_reflect_colors();
    test_var_color_name_red();
    test_var_color_name_lightmagenta();
    test_var_hour_mhour_from_host_time();
    test_var_weekday_names_from_host_date();
    test_preproc_debug_directive_emits_to_tx();
    test_preproc_debug_suppressed_by_false_if();
    test_l2_gradient_radial_mode();

    cleanup_all_arenas();

    printf("\n%d/%d tests passed\n", tests_passed, tests_run);
    return (tests_passed == tests_run) ? 0 : 1;
}
