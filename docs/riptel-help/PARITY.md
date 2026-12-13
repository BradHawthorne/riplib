# RIPtel versus RIPlib feature checks

[Help archive](README.md) · [Installed files and client internals](RESEARCH.md) · [Complete command inventory](../riptel-crosswalk.md) · [Divergence register](../spec/14-divergence-register.md)

The reference here is the RIPtel 3.1 client and its 3.00.04 driver in PC Micro’s 3.1.01 kit. RIPlib supplies an embeddable graphics parser with terminal callbacks. A host still provides networking, terminal UI and local services. The [command inventory](../riptel-crosswalk.md) accounts for 129 dispatch rows, 118 distinct driver keys and 11 continuation signatures. This page records how far the behavior has been checked.

## Live loopback

The [test server](../../scripts/riptel-loopback.py) sends 101 checks on a single local TCP connection. The measured client ran directly as a standard user. The launcher supplies no arguments. The checks require no external BBS, login, file transfer or UI automation. They inspect network replies, never the contents of the desktop.

To reproduce with a disposable Windows profile, run `python scripts/riptel-loopback.py`. Start the installed **RIPtel.exe** with the printed loopback host and port in a separate process. Use the kit defaults and a fresh connection. The server stops after one client or a 90-second connection timeout. It does not start or close the application. A copied program can still update the installed Riptel.ini, including recent destinations, and the per-user copy of RIPscrip.ini. Keep personal settings out of the test profile.

| Feature | Observed in RIPtel | RIPlib behavior and evidence |
| --- | --- | --- |
| Telnet and identification | Terminal type `vt100`. Both `ESC[!` and `ESC[0!` produced `RIPSCRIP030001`. A lone probe responded on the next byte. Two probes followed by CR produced two adjoining IDs with no newline. | The host owns Telnet. RIPlib recognizes both probes across buffer boundaries. It intentionally sends its 3.2 ID with LF immediately. [§1.7](../spec/01-wire-format.md) |
| Disable and enable | `ESC[1!` stopped probe responses and made a reset line ordinary text. `ESC[2!` restored processing. | Raw output via the ANSI callback. A session reset clears partial sequences and enables processing. |
| Standard windows | With explicit full-size windows and an oversized ANSI cursor move, fonts 0–4 returned 43;80, 43;91, 25;80, 25;91 and 25;40 in row/column order. | Set `tw_use_cells = true` after initialization. [§2.34](../spec/02-level0-drawing.md) records device metrics. Default pixel behavior remains available. |
| Cursor queries | In a 10×4 window, `\|g0201` reported ANSI 2;3 and variable coordinates 2,1. The first index is zero in the variable interface. Oversized moves clamp to 4;10. | Active cell windows track the same relative position. `\|H` and `\|e` home. `\|>` leaves the position intact. The latter two erase with the graphics background. |
| Wrap, Backspace and Tab | A full ten-character row reported 1;11. The next glyph gave 2;2 with wrapping enabled and stayed at 1;11 with wrapping off. Backspace moved one column. Tab from column 1 gave 9. | Deferred wrap and cursor movement are covered. One CRLF ending a RIP command consumes both bytes in cell mode. A second LF advances a row. Tab clamps at the right edge. The guide also describes host-configurable Backspace erase and transmission policies. |
| ANSI and literal text | `ESC[31mX` advanced by one glyph. A literal `!HELLO` advanced by six. ANSI home, explicit row/column, erase display and cursor reports worked. | Standalone cells implement movement, save/restore, status and position replies, erasure, scrolling and indexed ANSI colors. See [§1.7.1](../spec/01-wire-format.md) for the supported subset and pixel limits. Installing `rip_set_ansi_handler` delegates CSI sequences and avoids duplicate responses. |
| Visibility | A hidden window returned 0;0. `$DTW$` reported TWIN=NO, TWFONT=0, ISEXTWIN=-1 and CURSOR=NO. Reset restored 3,0,YES for font, extended flag and window visibility. | `$ATW$` restores a hidden definition and cursor. `$ETW$` clears and homes a visible standard grid. `$MTW$` requests a larger window with room for a status line. A standard window clears old extended metrics. The visible font ID is wire value plus one. `$COFF$` and `$CON$` separately change cursor visibility. |
| Extended windows | An explicit `\|b` with font 0 gave TWFONT=1 and ISEXTWIN=1. A following standard font 1 returned 2 and 0. | Extended geometry retains pixel semantics. No general equivalence of extended glyph rasterization is claimed. |
| World, radix and device | The default world was 640:350. `\|J1S` reported base 64. `\|J10|fZKQO` reported base 36, 1280:960 and coordinate width 2. Display dimensions differed from world dimensions. | [§7](../spec/07-variables.md) distinguishes world, device and cursor values. RIPlib reports its own indexed framebuffer. |
| Queries and commands | Client slot 85 accepts a literal ESC after level 1 with four prefix digits. Mixed-case world and version names expanded. Some names, including TWW and TWX0, returned the original token. | Ordinary built-ins fold ASCII case. RIPlib preserves the tested literal window and port names, including case. Unsupported client actions generally produce no text. [§3.20](../spec/03-level1-interactive.md) distinguishes the separate five-digit local query. |

### Replaying the same requests without RIPtel

Build the tests and run `python scripts/riptel-loopback.py --library build/tests/terminal_replies`. CTest runs this automatically when Python is available. The comparison sends each request to the C parser in a single persistent session and requires the complete reply, including intentional silence. It uses no socket. The native Telnet terminal-type exchange belongs to the host and is excluded.

Of the 100 remaining requests, 90 replies match after converting the client’s Telnet CRLF to a raw CR for query replies. The other ten have explicit expectations.

| Requests | Difference checked |
| --- | --- |
| Two probes, enable, mixed-case version | Three checks expect RIPlib’s own 3.2 ID. Only identification probes append LF. |
| Disabled mode, two resets, extended window, base 64 and world change | Six position requests outside a standalone grid are delegated. The test host sends no bytes. |
| Maximized font 4 | RIPtel returned 39 rows of 40 characters. RIPlib caps the grid at 25 rows, which fit its 400-line target. |

The stock client reported 42, 42, 24, 24 and 39 rows after `$MTW$` for fonts 0 through 4. These counts differ from an explicit large `|w`. In a separate 10×4-window probe, `ESC[999B` yielded a negative RIPtel row. RIPlib clamps large moves to the visible grid. The automated 99-row case clamps correctly on both.

A separate replay of the installed MAKEPORT.FN returned 91 bytes, including the unfinished `$SENV(POP$` call. The [sample notes](RESEARCH.md#palette-fonts-and-installed-scenes) explain the response. The ordinary loopback suite uses synthetic unfinished calls so it need not save environment snapshots.

Separate exploratory probes also observed a default window reaching 24;80 before explicitly setting font 2, an abbreviated weekday for ADOW, and a pending or silent response to an unrecognized variable. Those observations do not establish a sixth font, a universal date format, or what a user would see in a prompt. A generated game title screen hid text as expected and the client continued to identify itself afterward. The test did not compare visible pixels.

## Feature families beyond the connection test

| Area | Comparison and verification boundary |
| --- | --- |
| Framing and routing | [Wire format](../spec/01-wire-format.md) and the [driver table](../spec/13-dll-command-table.md) separate ordinary, SOH and STX triggers, command-specific radices and service levels. Level 3 delay and level 9 host commands have different prefixes. |
| Drawing and fonts | Emulated checks cover cell grids, font anchors, blits, brush masks, affine shapes, write modes, line styles and masks 4 and 8. Font masks produce lines in the measured DLL paths. The optional [MicroANSI adapter](../spec/08-font-specification.md) matches the source masks of 220 characters on each of five faces after resampling. This does not measure Windows graphics text. RIPlib’s extra font effects and flood fill are deliberate local behavior. See [§11](../spec/11-dll-deviations.md). |
| Mouse, buttons and keys | The field fixtures cover click payloads, repeatability, reset and keyboard selection to the driver’s command boundary. Click text needs explicit Return. RIPlib invalidates hover state on removal and follows a surviving field through compaction. `rip_field_key_state` returns focus and activation decisions for Tab, Shift+Tab, Return and driver-style hotkeys. The host chooses whether to execute them. See [input policies](RESEARCH.md#optional-host-extensions). |
| Text articles and images | [§3](../spec/03-level1-interactive.md) covers article and column validation, extended text, clipboard selectors, cursors, audio and image styles. The bitmap renderer now walks article columns, highlights matched runs and distributes word spacing. The offline article fixture checks five layouts. Document paging, proportional metrics and the shortened helper records in the [corpus notes](RESEARCH.md) remain open. |
| Styles, ports and headers | Lifecycle, redefinition and style fixtures compare state with the driver. [Drawing ports](../spec/05-level2-ports.md) documents shared bounds and optional independent storage. The counted header has ten selector destinations. RIPlib reads compact metadata only. [§12 D-48](../spec/12-dll-provenance.md) records what is known about traversal. |
| Variables and macros | [§7](../spec/07-variables.md) lists built-ins. Host-side text variables, popup dialogs, data-entry validation, persistent values and every internal helper do not follow automatically from their names. See [errata](ERRATA.md). |
| Client-managed services | The host decides how to service files, icons, sound, refresh requests, transfer, tools and links. The optional `rip_set_service_handler` separates sound, MIDI, tone and prompt events from actual replies. The host can cancel a pending prompt without transmitting partial input. Nine client transfer cases stop at a formatted description. Do not infer support from their names. [Client evidence](RESEARCH.md#incomplete-transfer-choices) |
| Application features | Connection profiles, bookmarks, setup, scrollback, printing, capture, menus, web integration, installation and licensing belong to RIPtel itself. The [archived guide](RIPTEL.txt) documents the UI. No claim of end-to-end validation of those facilities is made. |

## Rechecking the library

Run `python scripts/dll-conformance.py <DLL> --corpus <installation>` for the current key inventory. Use the [README](../../README.md) for fixture commands and the optional expanded CTest corpus. The native loopback test checks the client. The C tests compare RIPlib state, callback bytes and framebuffer contents. Emulated fixtures use the pinned DLL and synthetic inputs, which cannot prove Windows font rendering or complete client behavior.
