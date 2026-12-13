# RIPlib

[![Build and test](https://github.com/BradHawthorne/riplib/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/BradHawthorne/riplib/actions/workflows/build.yml)
[![MIT license](https://img.shields.io/badge/license-MIT-green.svg)](LICENSE)

RIPlib is a C99 library for displaying RIPscrip bulletin board graphics. Feed it a byte stream to draw into an indexed framebuffer, handle text windows and create interactive fields. You can also use the drawing and font APIs directly.

**[Render a scene](#render-a-scene) · [Embed the library](#embed-the-library) · [Protocol guide](docs/spec/01-wire-format.md) · [RIPtel comparison](docs/riptel-help/PARITY.md) · [Historical help](docs/riptel-help/README.md)**

RIPlib supplies the parser, drawing primitives, CP437 bitmap text, ten BGI stroke fonts, icons, clipboards, variables and input helpers. Your application supplies the display, palette, byte transport and user interface. A Telnet client also handles negotiation, escaping and connection management.

**RIPlib 3.1.0** · [Release notes](CHANGELOG.md) · [Upgrading from 2.x](docs/migrating-to-3.0.md)

The [library version](include/riplib_version.h) and the RIPscrip protocol version are independent. This release continues to advertise `RIPSCRIP032001`.

## Render a scene

From the repository root, use a C99 compiler and CMake. The project requires CMake 3.13 or later. The commands below use CMake 3.21 or newer. Python 3 enables additional tests.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DRIPLIB_BUILD_EXAMPLES=ON -DRIPLIB_BUILD_TESTS=ON -DBUILD_TESTING=ON
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

With a single-configuration generator such as Ninja, render a bundled sample to a 640×400 binary PPM image.

```sh
./build/examples/rip2ppm tests/fixtures/compat/v32_qol_demo.rip scene.ppm
```

With Visual Studio and the Release configuration, use the configuration subdirectory.

```powershell
.\build\examples\Release\rip2ppm.exe tests\fixtures\compat\v32_qol_demo.rip scene.ppm
```

The renderer accepts the following arguments in order.

```text
rip2ppm [--text-cells] [--ports] [--maf FILE] INFILE [OUTFILE]
```

| Option | Effect |
| --- | --- |
| `--text-cells` | Interpret standard text windows in inclusive RIPtel cell coordinates. The default uses pixels. |
| `--ports` | Reserve 2,000,000 bytes for independent offscreen drawing ports. |
| `--maf FILE` | Load a local MicroANSI 640×480 font bank and enable text cells. |
| `-` as input | Read raw RIPscrip bytes from standard input. |
| Omit `OUTFILE` | Write only the PPM image to standard output. The renderer discards terminal replies. |

The example renders one stream. Scenes that depend on a BBS sending additional files may show placeholders. For a drawing-only example, [riplib_demo](examples/demo.c) writes a grayscale PGM image to standard output.

## Embed the library

The default build produces a static library. Install the library, headers and CMake package from the build above.

```sh
cmake --install build --config Release --prefix "$PWD/riplib-install"
```

Set `CMAKE_PREFIX_PATH` to the absolute install prefix when configuring your project. RIPlib 3.1.0 satisfies both `3.0` and `3.1` minimums. Use `3.1` if your code calls `rip_icn_parse_sized`. An `EXACT` request still requires the specified version. In the consuming `CMakeLists.txt`, link your application target to the exported target.

```cmake
find_package(riplib 3.1 CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE riplib::riplib)
```

For a source checkout inside your application, use `add_subdirectory(path/to/riplib)` in place of `find_package`. The same target works both ways. Set `RIPLIB_INSTALL=OFF` to omit the library's install rules when vendoring. The [consumer test](tests/consumer/CMakeLists.txt) exercises both approaches from C++ with C platform hooks.

**Upgrading from 2.x?** Rebuild your application and bindings with the 3.1.0 headers and library. Review old streams that stamp icons, switch drawing ports or send mouse commands. The [migration guide](docs/migrating-to-3.0.md) includes replacement commands and a test checklist.

### Minimal parser example

The following C program draws a white pixel at the top left. Link it with `riplib::riplib` and [platform_stubs.c](examples/platform_stubs.c). Replace the stubs when integrating with a terminal.

```c
#include "drawing.h"
#include "ripscrip.h"

static uint8_t frame[640 * 400];
static rip_state_t session;

int main(void) {
    comp_context_t ctx = {0};
    ctx.target = frame;
    draw_init(frame, 640, 640, 400);
    rip_init_first(&session);

    const uint8_t scene[] = "!|*|c0F|X0000|\r\n";
    for (size_t i = 0; i < sizeof(scene) - 1; ++i)
        rip_process(&session, &ctx, scene[i]);

    int ok = frame[0] == session.palette[15];
    rip_session_reset(&session);
    psram_arena_destroy(&session.psram_arena);
    return ok ? 0 : 1;
}
```

Zero-initialize the session before its first use. Keep it alive across reads and pass every byte to `rip_process` in order, including line endings. Use the actual byte count for binary input. The [file renderer](examples/rip2ppm.c) shows the full input and image output loop.

### Platform hooks

Provide these three functions in your application. The [platform header](include/riplib_platform.h) defines the palette and memory conventions.

```c
void palette_write_rgb565(uint8_t index, uint16_t rgb565);
uint16_t palette_read_rgb565(uint8_t index);
void riplib_host_tx(const char *buf, int len);
```

The framebuffer stores one palette index per pixel. Display it using the current 256-entry RGB565 palette. The 16 EGA colors occupy slots 240–255 by default. To relocate them, define `RIPLIB_PALETTE_BASE` from 0 through 240 when compiling the library. `draw_set_dirty_callback` reports changed master scanline ranges. Palette changes may require a repaint even when the indices stay the same.

Treat `riplib_host_tx` as a counted byte stream. Install `rip_set_service_handler` to receive sound, tone, MIDI and prompt events separately. Without it, legacy service markers can reach the transmit hook. The host decides how to handle transfers, files, links and commands. See the [public API](include/ripscrip.h) for callbacks and event lifetimes.

### Session and memory

| Resource | What to budget |
| --- | --- |
| Display | The standard 640×350 logical grid maps to a 640×400 device. At pitch 640 the master framebuffer takes 256,000 bytes. |
| Parser | Reserve `sizeof(rip_state_t)` plus a default 1 MiB heap-backed arena for per-session data. Use static or heap storage on small stacks. |
| Drawing | Allow temporary memory for fills, polygons and image copies. Flood marks alone use 32,000 bytes at pitch 640 and height 400. |
| Optional ports | `rip_set_port_storage(&session, buffer, bytes)` enables independent bitmaps. The host owns the contiguous buffer and must keep it separate from the session and framebuffer. |

The 36 drawing ports share the master by default. With storage attached, a port requesting an independent bitmap uses one byte per pixel. FONTS.RIP needs 371,200 bytes and SPECLEFX.RIP needs 1,201,824 bytes across two ports. See [drawing ports](docs/spec/05-level2-ports.md) for bounds, deletion, failed replacements and copy limits.

- **Pause and resume** — save the palette with `rip_save_palette` before switching away. Restore the host display binding and call `rip_activate` on return. The host schedules repainting.
- **Disconnect** — `rip_session_reset` clears the session's working data, rewinds the arena and detaches port storage. Reapply optional field order, additional text alignments and numbered clipboard slots for the next connection. The cell-window preference, host callbacks and attached font bank persist.
- **Teardown** — after disconnect, release caller-owned storage and destroy the arena with `psram_arena_destroy`. Keep borrowed font data alive while attached.
- **Multiple sessions** — serialize drawing and parser access. The framebuffer, drawing state and active session are shared. Explicit `*_state` event functions select a session but do not isolate the renderer across threads.

### Input limits

RIPlib 3.1 discards oversized commands and uploads without acting on a partial command or file. A command can hold 1,023 argument bytes. The host-command callback accepts up to 255 decoded bytes and a mouse or button action can store 127 bytes. A file upload can carry 128 KiB of data. See [framing and recovery](docs/spec/01-wire-format.md) and [icon decoding](docs/spec/09-icon-pipeline.md) for details.

Use `rip_icn_parse_sized` from [rip_icn.h](include/rip_icn.h) with the destination capacity in bytes when decoding icons directly. A short buffer leaves the pixels and output dimensions untouched. For code that also builds against 3.0, guard this call with `#if RIPLIB_VERSION_INT >= 30100` from [riplib_version.h](include/riplib_version.h). The older `rip_icn_parse` depends on the caller allocating the full measured image. The host remains responsible for the size and lifetime of its framebuffer and for authorizing file transfers, URLs and other external actions.

### Terminal interaction

- Set `session.tw_use_cells = true` after initialization for standard RIPtel text windows. The built-in [ANSI subset](docs/spec/01-wire-format.md) supports cursor movement, erasure, scrolling, indexed colors and status replies. Use `rip_set_ansi_handler` to delegate ANSI handling to the host.
- Send pointer events to `rip_mouse_event_state` and offer local keys to `rip_field_key_state`. The keyboard helper returns a focus or activation decision. The host draws focus and processes the selected command. Encode Return explicitly as `^M` on plain mouse fields when needed.
- Poll `rip_take_delay` for requested pauses in 1/60-second ticks. Keep pacing in the host event loop.
- See [optional host extensions](docs/riptel-help/RESEARCH.md#optional-host-extensions) for the opt-in controls and [font handling](docs/spec/08-font-specification.md) for MicroANSI banks and BGI effects.

## Protocol compatibility

RIPlib implements RIPscrip 1.54 drawing and interaction, 2.x extensions and drawing ports, and commands recovered from the 3.00.04 driver shipped with RIPtel 3.1. The project also defines [3.1 renderer extensions](docs/spec/06-v31-extensions.md) and [3.2 additions](docs/spec/06a-v32-extensions.md), including drawing-state push/pop and radial gradients. Check support before sending these additions to a historical client.

RIPlib answers `ESC[!` and `ESC[0!` immediately with `RIPSCRIP032001` followed by LF. Its `$RIPVER$` value is `RIPSCRIP032001`. The measured RIPtel client sent `RIPSCRIP030001` on the next byte, with no newline. A server that waits for a line terminator can miss that reply.

The [driver table](docs/spec/13-dll-command-table.md) has 129 records representing 118 distinct command keys and 11 continuations. The [three-way crosswalk](docs/riptel-crosswalk.md) preserves a pinned comparison with a separate reference. Follow the [audit history](docs/crosswalk-audit.md) for subsequent corrections and the [divergence register](docs/spec/14-divergence-register.md) for remaining differences.

| Task | Start here |
| --- | --- |
| Encode commands | [Wire framing, levels and MegaNum](docs/spec/01-wire-format.md) · [Command index](docs/spec/10-appendices.md) |
| Draw a screen | [Level 0](docs/spec/02-level0-drawing.md) · [Extended commands](docs/spec/04-extended-commands.md) · [Drawing ports](docs/spec/05-level2-ports.md) |
| Add interaction | [Level 1 fields and images](docs/spec/03-level1-interactive.md) · [Variables](docs/spec/07-variables.md) · [Icon pipeline](docs/spec/09-icon-pipeline.md) |
| Check historical behavior | [Driver evidence](docs/spec/12-dll-provenance.md) · [Deviations](docs/spec/11-dll-deviations.md) · [Live feature comparison](docs/riptel-help/PARITY.md) |
| Read the original manuals | [Searchable offline help and transcripts](docs/riptel-help/README.md) · [Separate errata](docs/riptel-help/ERRATA.md) |

The native comparison covers 101 client exchanges. One belongs to Telnet negotiation. Of the 100 replayed through the C library, 90 match after line-ending normalization and ten have documented differences. Command coverage and reply tests leave questions about original font metrics, exact GDI pixels, some shared-port icon captures and complete document paging. The renderer uses indexed color. Host services and full terminal behavior depend on the embedding application.

## Validation

The standard suite covers drawing, parser behavior, [frame and reply fixtures](tests/fixtures/compat/README.md) and 20,000 seeded mutations. Python enables the terminal replay and audit-tool tests. CI runs Debug and Release on Linux, macOS and Windows, with additional sanitizer, coverage, static-analysis, embedded-build and documentation checks. For local toolchain availability run `bash scripts/ci-local.sh --list`.

The original driver and sample streams are supplied separately. Without a corpus the replay test skips. To run both shared and independent port configurations, point CMake at a local installation.

```sh
cmake -S . -B build -DRIPLIB_BUILD_TESTS=ON -DBUILD_TESTING=ON -DRIPLIB_CORPUS_DIR=/path/to/RIPtel -DRIPLIB_CORPUS_ALL_STREAMS=ON
cmake --build build --config Release
ctest --test-dir build -C Release -R corpus --output-on-failure
```

The reference installation contains 35 `.RIP` scenes. The all-streams option includes 81 additional helper streams. These tests check parser completion, buffer guards and expected host traffic. They also report foreground pixels, colors and asset requests.

For optional driver checks, use your own matching `RIPSCRIP.DLL` with Python, `pefile`, `capstone` and `unicorn`. The following examples use single-configuration build paths.

```sh
python scripts/dll-conformance.py /path/to/RIPSCRIP.DLL --corpus /path/to/RIPtel
python scripts/dll-validate-claims.py /path/to/RIPSCRIP.DLL
python scripts/dll-port-lifecycle-fixtures.py /path/to/RIPSCRIP.DLL --check
python scripts/dll-font-effects-fixtures.py /path/to/RIPSCRIP.DLL
python scripts/check-maf.py build/examples/rip2ppm /path/to/RIPscrip.maf
python scripts/riptel-loopback.py --library build/tests/terminal_replies
```

See [reproduction notes](docs/crosswalk-audit.md#reproduction-and-validation) for the pinned inputs and [client research](docs/riptel-help/RESEARCH.md) for the boundary between driver logic and terminal services.

## Embedded build

With `arm-none-eabi-gcc` and its C library headers installed, cross-compile the static archive for the RP2350 Cortex-M33.

```sh
cmake -S . -B build-pico2 -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake
cmake --build build-pico2
```

The result is `build-pico2/libriplib.a`. Firmware supplies startup code, display output, storage and platform hooks. Plan for framebuffer and arena memory before selecting a board.

## Origins

<a id="reference-target-a2gspu-firmware"></a>

RIPlib grew out of the A2GSPU firmware for an RP2350-based Apple IIgs graphics coprocessor. [Watch the 31-page diagnostic harness on DVI hardware](https://youtu.be/IAHWylT1gd8).

## License

The library is distributed under the [MIT license](LICENSE). Copyright © 2026 SimVU (Brad Hawthorne). TeleGrafix retains the rights to the [archived help text](docs/riptel-help/README.md).
