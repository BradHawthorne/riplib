# Reading notes and errata for RIPtel 3.1

[Archive](README.md) · [Offline reader](RIPtel-Help.html) · [Research notes](RESEARCH.md)

The archived text retains the source wording. The observations below apply to the [identified files](README.md#reproducing-the-edition). Numbers in the first column match the visible topic numbers. HTML anchors count from zero. Proposed readings are editorial notes.

## Errors and contradictions in the help

| Location | What to watch for | Evidence and suggested reading |
| --- | --- | --- |
| [066 · Screen Display Mode](RIPtel-Help.html#topic-65) | One sentence assigns Alt+E to the Help popup. | [100](RIPtel-Help.html#topic-99) and [102](RIPtel-Help.html#topic-101) give Alt+E for Edit and Alt+F10 for Help. The expanded client’s full-screen handler agrees. [Keyboard evidence](RESEARCH.md#keyboard-and-menus) also explains the Local echo binding. |
| [028 · Keyboard Guide](RIPtel-Help.html#topic-27) | Omits four accelerator entries. | Alt+V is Paste, Alt+J is the DOS prompt and Ctrl+Alt+R/S are receive/send alternatives. PgDn and PgUp still have separate handlers. |
| [101 · Options Popup Menu](RIPtel-Help.html#topic-100) | Omits the RIPscrip graphics toggle. | Both menu templates include command 40006 and the handler toggles a live client flag. |
| [138 · Text Variables](RIPtel-Help.html#topic-137) | The range 0–7 beside `$ADOW$` suggests a numeric result. | The live client returned `Sat` for Saturday. `$WDAY$` returned 6 in the same session. |
| [097 · Sending Your Password](RIPtel-Help.html#topic-96) | The final instruction refers to the login User-ID in the password field. | [096](RIPtel-Help.html#topic-95) already assigns the ID to the username field. The text in 097 describes the password. |
| [129 · Text to Send for Macro](RIPtel-Help.html#topic-128) | The game-menu playback example lacks the closing dollar sign. | [133](RIPtel-Help.html#topic-132) consistently encloses the command in dollar signs. The corresponding form is `$>GAMEMENU.RIP$`. This is a syntax comparison, with no assumption about recovery at end of input. |
| [129 · Text to Send for Macro](RIPtel-Help.html#topic-128) | The overview says both bitmap and photo files must be in ICONS. | The [bitmap](RIPtel-Help.html#topic-134) and [photo](RIPtel-Help.html#topic-135) topics both check the current host directory first. [146](RIPtel-Help.html#topic-145) also describes the configured search path. Actual fallback order may depend on the operation. |
| [141 · Accessing Text Variables](RIPtel-Help.html#topic-140) | The address example claims six variables. It names five and omits the dollar sign after ZIP. | The names are FULL_NAME, ST_ADDR, CITY, STATE and ZIP. The suggested last field is `$ZIP$^m`. See [142](RIPtel-Help.html#topic-141) for the delimiter convention. |
| [068 · End of Line](RIPtel-Help.html#topic-67) | The blanket assertion that all Internet data is ASCII is false. | Even this guide discusses binary images and audio. Line-ending advice here applies to terminal text. Do not apply text conversion to arbitrary binary data. |
| [151 · State and province list](RIPtel-Help.html#topic-150) | The DC entry ends in “Columbi”. | The missing final letter gives “District of Columbia”. Historical postal conventions elsewhere in the list are left as printed. |
| [Driver string 1199](RIPtel-Help.html#ripscrip-1199) | `jpegCteateColorMap` looks like a spelling error. | Compare [1203](RIPtel-Help.html#ripscrip-1203). Preserve the exact spelling in string searches. A resource label alone cannot establish a compiled function’s name. |

## Limits and unresolved questions

- **[001 · Opening topic](RIPtel-Help.html#topic-0)** contains a detached `oning.` after 79 padding bytes. The reader retains the fragment in a source note. Registration and freeware wording varies between topics. The installed copy alone cannot establish when or by whom this text was edited.
- **[137 · Popup Lists](RIPtel-Help.html#topic-136)** explains shortcut highlighting and then explicitly flags the feature as unfinished. The release note qualifies that example. Mouse fields and buttons have a separate working keyboard path. See [§11 DEAD.10](../spec/11-dll-deviations.md).
- **[131 · Control Characters](RIPtel-Help.html#topic-130)** describes `^@` as NUL for macros. The instrumented plain mouse-field path retained the two characters at its callback boundary. Treat these as distinct contexts until the terminal’s downstream processing is measured.
- **Version labels** differ among the installation readme, the driver’s product-version function and the resource container. [Research notes](RESEARCH.md) record each independently.
