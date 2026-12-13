/*
 * test_corpus.c — replay real TeleGrafix RIPscrip scenes through the parser.
 *
 * Every other test in this tree asserts behaviour RIPlib was written to have.
 * This one asserts nothing about meaning: it feeds authentic .RIP files from a
 * RIPterm/RIPtel installation byte-for-byte and checks the parser survives
 * them — no crash, no wedged FSM, no drawing outside the framebuffer, and no
 * silently-unhandled opcode.  It is the only test whose input RIPlib did not
 * author, which is exactly why it catches what the hand-written suite cannot.
 *
 * The scenes are third-party content and are NOT vendored into this repo.
 * Point the build at a local corpus to enable the test:
 *
 *     cmake -S . -B build -DRIPLIB_CORPUS_DIR=C:/RIPtel
 *
 * Without that the test reports SKIP and exits 0, so CI stays green on a
 * checkout that has no corpus.
 */

#include "drawing.h"
#include "ripscrip.h"
#include "corpus_path.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 640
#define H 400

/* Guard bands either side of the framebuffer.  draw_init() is handed only the
 * inner W*H window, so any write outside it lands in a canary and is caught. */
#define GUARD 4096
static uint8_t fb_backing[GUARD + W * H + GUARD];
static uint8_t *fb = fb_backing + GUARD;

#define PORT_BYTES 2000000
static uint8_t port_backing[GUARD + PORT_BYTES + GUARD];
static int enable_ports;

static uint16_t palette[256];
static int tests_run = 0;
static int tests_passed = 0;

void palette_write_rgb565(uint8_t i, uint16_t v) { palette[i] = v; }
uint16_t palette_read_rgb565(uint8_t i) { return palette[i]; }
/* Host traffic is COUNTED, not discarded.  The harness used to stub this to
 * nothing, which put every byte a scene sends back to the host outside the
 * measurement -- the same blind spot that hid the '|1U' and '|1M' interaction
 * defects until mouse regions were counted (D-24).  A scene that stops
 * answering a query, or starts answering one it should not, moves this. */
static const char makeport_reply[] =
    "    Save RIPscrip environment settings"
    "$SENV(POP$      Restore RIPscrip environment settings";
static char tx_capture[sizeof(makeport_reply)];
static long tx_bytes;
void riplib_host_tx(const char *buf, int len) {
    if (len <= 0) return;
    if (tx_bytes < (long)sizeof(tx_capture) &&
        (size_t)len <= sizeof(tx_capture) - (size_t)tx_bytes)
        memcpy(tx_capture + tx_bytes, buf, (size_t)len);
    tx_bytes += len;
}

#define TEST(name) do { tests_run++; printf("  %-46s ", name); } while (0)
#define PASS() do { tests_passed++; printf("PASS\n"); } while (0)
#define FAIL(msg) do { printf("FAIL: %s\n", msg); } while (0)

static int guards_intact(void) {
    size_t i;

    for (i = 0; i < GUARD; i++)
        if (fb_backing[i] != 0xA5 || fb_backing[GUARD + W * H + i] != 0xA5 ||
            (enable_ports && (port_backing[i] != 0xA5 ||
                              port_backing[GUARD + PORT_BYTES + i] != 0xA5)))
            return 0;
    return 1;
}

static void init_fixture(rip_state_t *s, comp_context_t *ctx) {
    memset(fb_backing, 0xA5, sizeof(fb_backing));
    memset(fb, 0, W * H);
    memset(palette, 0, sizeof(palette));
    memset(s, 0, sizeof(*s));
    memset(ctx, 0, sizeof(*ctx));
    ctx->target = fb;
    draw_init(fb, W, W, H);
    rip_init_first(s);
}

static int load_file(const char *path, unsigned char **out, size_t *n) {
    FILE *f;
    long sz;
    unsigned char *buf;

    *out = NULL;
    *n = 0;
#if defined(_MSC_VER)
    if (fopen_s(&f, path, "rb") != 0)
        f = NULL;
#else
    f = fopen(path, "rb");
#endif
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    sz = ftell(f);
    if (sz < 0) { fclose(f); return 0; }
    rewind(f);
    buf = (unsigned char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return 0; }
    *n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[*n] = 0;
    *out = buf;
    return 1;
}

/* Replay one scene.  Returns 1 on success, 0 with `why` set on failure.
 *
 * `*painted` counts FOREGROUND pixels -- everything that is not the single
 * most common colour -- and `*colours` the number of distinct colours used.
 *
 * Counting non-zero pixels instead would be nearly useless: almost every
 * scene opens with '|*', which fills the framebuffer, so a scene that drew
 * its background and then nothing else would report a full 640x400 and look
 * perfectly healthy.  The same mistake made a centroid check pass seven
 * shapes it was not actually measuring; the fix in both places is to
 * discount the background before believing the number. */
static int replay(const char *path, const char **why,
                  long *painted, int *colours, int *requests, int *regions,
                  long *tx, char *names, size_t names_cap) {
    rip_state_t s;
    comp_context_t ctx;
    unsigned char *data;
    size_t n, i;

    *painted = 0;
    *colours = 0;
    *requests = 0;
    *regions = 0;
    *tx = 0;
    tx_bytes = 0;
    if (!load_file(path, &data, &n)) {
        *why = "could not read file";
        return 0;
    }

    init_fixture(&s, &ctx);
    if (enable_ports) {
        memset(port_backing, 0xA5, GUARD);
        memset(port_backing + GUARD + PORT_BYTES, 0xA5, GUARD);
        if (!rip_set_port_storage(&s, port_backing + GUARD, PORT_BYTES)) {
            psram_arena_destroy(&s.psram_arena);
            free(data);
            *why = "could not bind port storage";
            return 0;
        }
    }
    for (i = 0; i < n; i++)
        rip_process(&s, &ctx, data[i]);

    {
        static long hist[256];
        long best = 0;
        int v;

        memset(hist, 0, sizeof(hist));
        for (i = 0; i < (size_t)(W * H); i++)
            hist[fb[i]]++;
        for (v = 0; v < 256; v++) {
            if (hist[v] > best)
                best = hist[v];
            if (hist[v] != 0)
                (*colours)++;
        }
        *painted = (long)(W * H) - best;   /* everything but the background */
    }

    /* Several shipped scenes draw almost nothing on their own because their
     * visuals live in external files -- DRAGON.RIP pulls in five .BMPs plus
     * dragon.txt, SHADMOVE.RIP defers to shadowdo.fn.  The harness supplies
     * none of them, so low foreground there is expected.  What is NOT
     * expected is silence: RIPlib must still ASK the host for those assets,
     * and a scene that neither draws nor requests anything has quietly
     * dropped its content rather than deferring it. */
    *requests = s.icon_state.request_count;

    /* Mouse regions are counted for the same reason as asset requests: they
     * are behaviour the pixel metrics cannot see.  Every '|1U' button in the
     * corpus carries an EMPTY host command ("<>Clear<>"), and registration
     * used to be gated on that command being non-empty -- so not one of the
     * 39 buttons in shipped content became clickable, and no pixel count
     * moved when that was fixed.  '|1M' has the same blind spot: its flags
     * were read from a reserved column and were always zero.  A scene that
     * silently stops registering its interactive areas now shows up here. */
    *regions = s.num_mouse_regions;
    *tx = tx_bytes;

    /* The NAMES, not just how many.  Counting requests catches a scene that
     * stops asking for its assets; it cannot catch one that asks for the wrong
     * thing, and that is the defect this corpus actually had -- '|1b' read its
     * filename four characters early and asked the host for "0000back.bmp" in
     * all 36 of its appearances, while this harness reported 35/35 clean with
     * identical counts.  Re-injecting that offset today still passes every
     * count; only the printed names move.
     *
     * Reported rather than asserted, which is the same register as the pixel
     * and colour metrics: a name change is a metric moving, not an invariant
     * breaking, so it belongs in the diff.  An assertion was considered and
     * rejected -- the obvious one, "no requested name begins with a run of
     * digits", false-positives on 256COLOR, which is a real asset in this
     * corpus. */
    {
        int k;
        size_t used = 0;

        names[0] = '\0';
        for (k = 0; k < s.icon_state.request_count && k < 8; k++) {
            const char *nm = s.icon_state.request_queue[k];
            size_t need = strlen(nm) + 1;

            if (used + need + 1 >= names_cap)
                break;
            if (used)
                names[used++] = ',';
            memcpy(names + used, nm, need - 1);
            used += need - 1;
            names[used] = '\0';
        }
    }

    /* A well-formed scene must leave the FSM back at idle.  Anything else
     * means a command swallowed the rest of the stream. */
    if (s.state != RIP_ST_IDLE) {
        free(data);
        *why = "parser did not return to idle";
        return 0;
    }
    if (!guards_intact()) {
        free(data);
        *why = "drawing escaped the framebuffer";
        return 0;
    }
    /* All 35 shipped .RIP files and 80 helpers are silent. The remaining
     * helper issues two explicit mode-zero queries with trailing prose.
     * Compare the full live RIPtel reply only for the pinned helper. */
    if (strcmp(path, riplib_makeport_path) == 0) {
        if (tx_bytes != (long)sizeof(makeport_reply)-1 ||
            memcmp(tx_capture, makeport_reply, sizeof(makeport_reply)-1) != 0) {
            free(data);
            *why = "unexpected MAKEPORT query response";
            return 0;
        }
    } else if (tx_bytes != 0) {
        free(data);
        *why = "scene sent data to the host during passive replay";
        return 0;
    }

    if (enable_ports) rip_session_reset(&s);
    if (s.psram_arena.base)
        psram_arena_destroy(&s.psram_arena);
    free(data);
    return 1;
}

int main(int argc, char **argv) {
    size_t i;
    enable_ports = argc == 2 && strcmp(argv[1], "--ports") == 0;
    if (argc != 1 && !enable_ports) return 2;

    printf("RIPlib corpus replay\n");

    if (riplib_corpus_scenes[0] == 0) {
        printf("  SKIP: no corpus configured "
               "(-DRIPLIB_CORPUS_DIR=<dir> to enable)\n");
        return 0;
    }

    for (i = 0; riplib_corpus_scenes[i] != 0; i++) {
        const char *why = "";
        const char *base = strrchr(riplib_corpus_scenes[i], '/');
        long painted = 0;
        int colours = 0, requests = 0, regions = 0;
        long tx = 0;
        char names[160];

        base = base ? base + 1 : riplib_corpus_scenes[i];
        TEST(base);
        if (!replay(riplib_corpus_scenes[i], &why, &painted, &colours,
                    &requests, &regions, &tx,
                    names, sizeof(names))) {
            FAIL(why);
        } else {
            /* Zero output is not a failure: some shipped scenes are
             * conditional templates that resolve to $NULL$ when their
             * driving text variable is unset (WIPE.RIP is one).  Both
             * numbers are reported so a scene that quietly stops drawing
             * after a parser change shows up in the diff -- foreground
             * pixels catch a scene reduced to its background, and the
             * colour count catches one reduced to a single flat fill. */
            tests_passed++;
            if (tx)
                printf("PASS  %7ld fg  %ld query response bytes verified\n", painted, tx);
            else if (painted == 0 && requests == 0 && regions == 0)
                printf("PASS        0 fg  (background only, nothing asked for)\n");
            else if (painted == 0)
                printf("PASS        0 fg  (%d asset request(s), %d region(s))\n",
                       requests, regions);
            else
                /* "fg" is everything that is not the single most common
                 * colour, so it FLIPS once drawing covers more than half the
                 * screen: the drawn colour becomes the majority and fg then
                 * counts the background instead.  CURVES.RIP does exactly
                 * that -- widening cmd_buf let it draw 41 bezier segments
                 * instead of 15, painting 188186 pixels, and fg fell from
                 * 98008 to 67814 while the scene got MORE complete.  The
                 * dominant share is printed so that flip is visible rather
                 * than looking like a regression. */
                printf("PASS  %7ld fg  %2d colours  %2d%% dom  %d req  %2d rgn%s%s\n",
                       painted, colours,
                       (int)(100 - (painted * 100 / (long)(W * H))),
                       requests, regions,
                       names[0] ? "  " : "", names);
        }
    }

    printf("\n%d/%d scenes replayed cleanly\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
