# Upgrading RIPlib from 2.0.1 to 3.0.0

The same 12 digits after `|.` can now produce a different drawing. Check stored RIP screens as well as the programs that generate them. The library reports version `3.0.0`. The RIPscrip probe and `$RIPVER$` still identify RIPlib's protocol as `RIPSCRIP032001`, so the probe cannot distinguish these two library releases.

## Rebuild your application

1. Install the headers and library together, then rebuild all callers. Regenerate foreign-language bindings and discard persisted copies of raw session structures. The layout of `rip_state_t`, `rip_port_t`, `rip_mouse_region_t` and `rip_text_block_t` changed.
2. Update a versioned CMake dependency to `find_package(riplib 3.0 CONFIG REQUIRED)`. Link `riplib::riplib` as before. If you list source files yourself, include `src/rip_maf.c` alongside the other [library sources](../CMakeLists.txt).
3. Zero-initialize the session before the first `rip_init_first`. Keep the indexed framebuffer alive and serialize access to the shared drawing device. See [the complete C example](../README.md#minimal-parser-example).

Use `RIPLIB_VERSION_INT >= 30000` for compile-time checks. Compare `riplib_version_string()` with `RIPLIB_VERSION_STRING` at startup if you need to detect mismatched binaries.

Code that reads structures directly should check these fields in [ripscrip.h](../include/ripscrip.h).

- Extended windows use `etw_cell_w`, `etw_cell_h` and `etw_flags`. The old `etw_fore_col` and `etw_back_col` fields incorrectly described dimensions as colors.
- Port ends `vp_x1` and `vp_y1` are signed 32-bit inclusive coordinates. They can exceed the visible screen. Use the active drawing clip for physical writes.
- The text block stores `column` and `article`. Use the field's stored text length for mouse commands.
- `RIP_CLIPBOARD_MAX` is now `641 * 401` bytes to allow the driver's extra row and column on icon capture. Use the macro when sizing buffers.

## Check your command streams

The examples use the standard two-digit coordinates and base 36 unless the command fixes its own radix. Preserve character case. In the table, `ESC` means one byte with value `0x1B`.

| Existing use | What to send or check in 3.0.0 |
| --- | --- |
| RIPlib icon stamp | Replace only a stamp's `\|.` prefix with `\|3.` and keep the payload. For example, `!\|3.030K0K000000\|` stamps slot 3 at logical (20, 20). `\|3J` saves a slot. Plain `\|.` draws an affine oval. |
| Image load or paste | After x and y, `\|1I` takes five digits in order — reserved, mode, capture, stretch, reserved. `!\|1I0A0F01000MYICON\|` uses XOR. For `\|1P`, include both mode digits and the trailing selector, normally zero. |
| Sound or article selection | Use `!\|1w0000bell.wav\|` to request audio. `!\|1A010000\|` selects article 1. The tail of `\|1T` selects column then article. |
| Mouse fields | Plain `\|1M` clicks send the decoded field text. Include `^M` if the server expects Return. Supply the hotkey and reserved digits even with no hotkey. Buttons use `\|1U` and retain separate handling. |
| Queries | `\|1ESC` has four prefix digits. The RIPlib `\|1Q` form retains five. Event queries can be silent until the corresponding event occurs. |
| Host services | Prefer `\|9ESC`, `\|9G`, `\|9U` and `\|9R`. Their older level-3 aliases remain accepted. `\|9D` delivers a host command. `\|3D` remains a four-digit delay in 1/60-second ticks. The baud hint `\|3e` takes two digits. |
| Numeric fields | `\|J1S` switches ordinary fields to case-sensitive base 64. `\|J10` restores base 36. `\|J` and `\|N` always use base 36. `\|D`, `\|d`, `\|h` and `\|y` always use base 64. |
| Font style | `!\|Y00000100\|` anchors horizontal bitmap text at the upper left. Use `!\|Y0000010W\|` for baseline positioning. `\|q` accumulates bits on eligible nonzero fonts. Zero preserves existing bits. Scope changes with `\|^` and `\|~` or switch styles with `\|2Y`. |

For example, a click on this plain field sends `SELECT 1` followed by a carriage return.

```text
!|1M000A0A1E0U1000000SELECT 1^M|
```

See [interactive commands](spec/03-level1-interactive.md), [extended shapes and colors](spec/04-extended-commands.md) and the [command index](spec/10-appendices.md) for full payloads, including scroll and copy layouts.

## Check ports and graphics styles

- `|2s` changes the drawing port, cursor and clip. Use `|2Y` to select a graphics style. Save colors, fonts and line settings in a style if you previously counted on switching ports to restore them.
- `|2P` uses four flag digits when flags are supplied. Shared far edges are exclusive. Both Y endpoints round down after scaling. Equal endpoints yield an empty dimension. Always send ordered corners.
- `|2C` uses port-relative rectangles with exclusive ends. An all-zero destination scales to the entire destination port. For a native-size copy at the origin, send explicit destination bounds matching the source dimensions.
- Port zero remains the master. `|2p` includes a destination selector and two reserved digits. Source zero deletes all unprotected secondary ports. The destination becomes active even when a protected source survives.

Shared rendering remains the default. To honor independent bitmap requests, attach a caller-owned buffer with `rip_set_port_storage` after initialization and again after each disconnect reset. A failed replacement can discard the old bitmap. The [port guide](spec/05-level2-ports.md) explains budgeting, buffer lifetime and copy limits.

## Check terminal integration

- `|2R` now stores a refresh command. Call `rip_request_refresh` when the user requests a refresh. The host controls repainting.
- For RIPtel-style standard windows, enable `tw_use_cells`. Pixel coordinates remain the default. `|w0000000000` hides the text window. Test visibility and cursor reports if you previously relied on output through a hidden window.
- Install `rip_set_service_handler` to separate audio and prompt requests from transmitted bytes. Review host commands, URL actions and transfer requests in your own callbacks. The host owns Telnet negotiation, file access and pacing.
- On disconnect call `rip_session_reset`. Reapply port storage and opt-in field ordering, numbered clipboards and extra text alignment. Cell mode, callbacks and an attached MicroANSI bank persist.

## Before deploying

Render a saved scene with both builds. Check clicks byte for byte, including carriage returns. Exercise port switches and a reconnect. For hosts using private bitmaps, test once with a smaller buffer than a requested surface. Run the [test and corpus commands](../README.md#validation) and review the [known differences from RIPtel](riptel-help/PARITY.md) before treating a pixel or reply difference as a regression.
