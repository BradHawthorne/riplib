# RIPtel 3.1 software archaeology

[Help archive](README.md) · [Errata](ERRATA.md) · [Protocol crosswalk](../riptel-crosswalk.md) · [Parity checks](PARITY.md)

This inventory covers the PC Micro distribution of RIPtel. The executable, driver, help, resources and example streams answer different questions. A label shows a name. An import shows a dependency. A call site shows how the client invokes a function. The [parity checks](PARITY.md) distinguish those from behavior measured over a connection.

## Which release is this?

| Evidence | Value |
| --- | --- |
| Installer | PC Micro RIPtel 3.1.01, InstallShield summary dated June 12, 2016. ARPCOMMENTS identifies a build for BlackFlag BBS. |
| Client | About templates 2 and 490 identify 3.1. The executable timestamp is 1997-10-21 08:47:51 UTC. |
| Driver | [The image in §12](../spec/12-dll-provenance.md) reports 3.00.04. Its PE timestamp is 1997-10-16 05:07:58 UTC. The readme uses the label 3.0.7. |
| Protocol | A running client answers the identification probe with `RIPSCRIP030001`. |
| Resources | RIPSCRIP.RES still has a RIPterm v2.0 container label. The driver help is dated 1996. |

The reference ZIP contains a single MSI identical to the separately archived package. The MSI has 358 unique file names. Its embedded Data1.cab accounts for all 353 files under the application directory, with byte-for-byte matches at baseline. The other five entries are RIPscrip.ttf, RIPscrip.ini, winhlp32.exe, winhlp32.exe.mui and winhlpfix.cmd. No settings, phonebook, user-variable database or installation media are included here.

All 33 application files dated 2016 already have that year in the cabinet. The group comprises 11 overflow files, 8 WAV files, 7 JPEGs, 2 ICNs, the launcher, font configuration, a placeholder, terminal preferences and a phonebook. Some timestamp displays differ by an hour. File content is the reliable comparison. The package establishes provenance back to the 2016 distribution. It cannot authenticate the text or binaries against an original 1997 pressing.

**Two launch paths.** RIPtel launches the 32-bit client directly. The RIPtel64 shortcut points to a 32-bit helper, uac.exe. Its PE timestamp is 2016-05-31 18:00:07 UTC and the signature identifies PC Micro Systems Inc. Its manifest requests administrator access. It selects its own directory and starts RIPtel.exe through ShellExecuteExA at RVA 0x1061 with no host or port arguments. It adds no rendering or protocol implementation. The MSI also contains first-install actions named FixWinHelp and FixWinHelpCleanup. The archived HTML reader has no dependency on those actions or their system changes.

### Fingerprints

~~~text
SHA-256
04915952dcb04013a164eae1b6f6c5f5335798053d4d0e69b3f4da24f812dd2c  riptel.msi
648fc45524f9bdecb46499710d6e08fbc28958eabd6a36ec80110874699d08de  riptel.exe (206336 bytes)
953a4d08042e6ddef7d581341faefde0e1c868fe00dd57ad83be1557c2524d13  expanded PE (605696 bytes)
90c59ce6aab1ab785c8bc1218c5c46c0d45153032f3ef4c2289df5252ab5350f  uac.exe
~~~

## Inside the client

All addresses in this section are RVAs in the **expanded client** with image base 0x400000. The packaged executable is compressed. Its import directory shows only RIP_IsBusy from the driver. The expanded image imports 49 driver functions. Resource metadata gives two menus, 34 dialog templates and 33 accelerators. The two menus share 40 distinct command IDs. Do not apply these addresses to the DLL.

### Keyboard and menus

| Action | Binding | Evidence |
| --- | --- | --- |
| DOS prompt | Alt+J | Accelerator ID 20, omitted from the keyboard table. No shell was launched during testing. |
| Paste | Alt+V | ID 18, omitted from the table. |
| Receive and send | Ctrl+Alt+R and Ctrl+Alt+S | IDs 10 and 9. The documented PgDn and PgUp keys also have guarded paths at 0x7706 and 0x7730. |
| Show mouse fields | Ctrl+Alt+M | Only accelerator without a corresponding menu entry, ID 223. Calls RIP_ShowMouseFields at 0x7DA1. The [guide](RIPtel-Help.html#topic-28) describes field type, index, ID and response text. |
| Toggle Tab navigation | Alt+F8 | ID 40008 calls ripTabStatus at 0x8092 or 0x80B6. With navigation off the guide describes sending a literal Tab. |
| Host redraw | Alt+F5 | ID 40002 starts disabled. RIP_RefreshAvailable at 0x56F8 governs availability. RIP_RefreshSend at 0x7FEE requests a redraw from the host. |
| System menu | Alt+F12 | ID 40004 reaches a local `$>menu.fn$` query at 0x14AD9. The handler at 0x14AAE first checks whether graphics are enabled. |
| RIPscrip graphics | Options menu | ID 40006 toggles the enabled flag at 0x803B. The client initially enables it at 0x93A1. Local playback checks it at 0x6129. The guide’s Options list omits it. |

Full-screen handling at 0x788D and 0x78CB–0x7A13 maps F, E, C, O, T and F10 to File, Edit, Connect, Options, Tools and Help. The accelerator table also assigns Alt+F10 to Local echo. The two paths explain the double listing. Which event wins in every display mode remains a UI test.

### Incomplete transfer choices

[§11 DEAD.11](../spec/11-dll-deviations.md) concerns **reachable placeholders**, a different finding from an unreferenced function. At 0x847E the client reads RIP_GetBlockModeTransferType. A range check precedes the 11-way table at 0x8AB4.

| Type | Target RVA | Evidence in this path |
| --- | --- | --- |
| 0, 1, 2, 3 | 8499, 84C3, 84ED, 8517 | Xmodem, Xmodem_CRC, Xmodem_1K, Xmodem_1KG |
| 4, 5, 6 | 8541, 856B, 8595 | Kermit, Ymodem_Batch, Ymodem_G |
| 7, 8 | 85BF, 8725 | Both invoke the worker at 0x203E0 via 0x867B or 0x87E7 |
| 9, 10 | 8897, 88C1 | Super_Kermit, Binary_Encoding |

Each of the nine named cases gets the filename through 0x1C060, formats a description at 0x2BDE0 into local storage and jumps straight to the return at 0x7548. There is no transfer or dialog call after formatting. The labels cannot justify advertising those protocols. Driver reachability of every value and successful transfer through 7 and 8 remain untested.

### Other client behavior

- The transfer worker checks archives at 0x20589 and calls RIP_DecompressArchive at 0x205C5. Other paths display images using the current style, test .ICN, .HIC and .MSK before RIP_ConvertIconToBmp at 0x206CF, replay local RIP files at 0x206E3 and conditionally register temporary files at 0x206FE. These are client integration points. An embedding library need not automatically act on remote filenames.
- Two terminal-type reply paths use the literals VT100 at 0x4BFE8 and vt100 at 0x4C048. The local test observed lowercase. A terminal-type reply is independent of the RIP version string and the guide's ANSI and VT-102 emulation names.
- RIP_TestHeap has an actual caller at 0x6020 near shutdown. RIP_ProcessReplacements has one at 0x1AE78 in tool command processing. Neither is evidence of an extra wire opcode.

## Help containers and macro language

RIPTEL.HLP has an uncompressed WinHelp `|TOPIC` stream. The reader follows 1,260 linked records across 4,096-byte blocks with 12-byte block headers. Logical offsets advance by 0x4000 per block. Of 156 topic headers the last is empty. Two pairs of repeated topic titles remain distinct in the index.

RIPSCRIP.HLP and MESSAGES.HLP are indexed strings. A little-endian 16-bit count at offset 34 precedes a little-endian 32-bit offset array at 100. The last offset is the end sentinel. The arrays have 1,210 and 179 entries respectively. Repeated offsets explain why the driver has fewer stored strings than indexes. Its 93 `RIP_` names and 146 `tvarProc` names include internal helpers. [Indexes 214–230](RIPtel-Help.html#ripscrip-214) identify header record families for §12 D-48. [155–156](RIPtel-Help.html#ripscrip-155) identify the two text selectors.

The [variable tables](RIPtel-Help.html#topic-137) have 62 value rows and 57 operation rows. They distinguish substitution from changing state. The table names `$HKEYOFF$` and `$HKEYON$` separately from `$TABOFF$` and `$TABON$`. Driver strings 1128–1129 and 1133–1134 corroborate that separation. Treat these as distinct input policies. The guide’s 20-character user-variable names, 100-character prompt/default strings and 255-character fields describe the macro interface. A resource name alone establishes neither public syntax nor permission to access local data.

The [macro guide](RIPtel-Help.html#topic-129) describes explicit `^M` for Return, caret and backquote escapes, and separate playback forms for local RIP/text, WAV, BMP and JPEG. Popup lists have a documented limit of 64 entries. The release explicitly excludes list hotkeys. Highlight markers belong in descriptions. The guide says they are literal in response strings. See the [errata](ERRATA.md) for the popup shortcut release note and examples with missing delimiters.

## Palette, fonts and installed scenes

- **RIPSCRIP.RES** has six directory entries. A 256-entry RGB palette starts at 0xD6, immediately after 100 bytes and six 19-byte entries. The 768 bytes have a maximum channel value of 63 and 244 distinct triples. The DLL opens the resource at 0x5B47–0x5B5A and requests PALETTE into engine+0x216 at 0x5BA9–0x5BB8. The copy loop at 0x43EBE–0x43EEB uses 36 slots with stride 0x302. Palette storage alone cannot establish simultaneous display colors. A 24×24 4-bpp BMP follows at 0x3D6. The remaining resources concern variable and request dialogs.
- **FONTS/RIPscrip.maf** has six screen entries from byte 60 with little-endian layout `HH5I36s`. Each points to five font records. All 30 lengths are exactly 50 header bytes plus `255 × ceil(width / 8) × height`. At 640×480 the cells are 8×11, 7×11, 8×19, 7×19 and 16×19. Other screen keys are 800×600, 1024×768, 639×479, 799×599 and 1023×767. No 640×400 record occurs here.
- **Other fonts** include ten CHR tables and eight RFF files. FONTSTOR.TXT describes both strikethrough and drop shadow. That text cannot assign a bit to either effect. See §12 D-49 for actual line geometry.
- **ICONS** contains 321 files including 132 BMPs, 28 ICNs and five BMHs. The 11 OVR files are byte-exact suffixes of DRAGON.TXT (nine) and STORY02.TXT (two). Several samples use `$OVERFLOW(...)$`. These are useful pagination evidence even though the files arrived with the installer.
- **Stream census** starts with 35 RIP scenes. Another 81 streams comprise 48 FN, 7 DEF, 6 RET, 5 MSE, four each ENT, EXT and MNU, and 3 COL. DBACK.FN starts with SOH followed by a bar. The lexical count rises from 12,328 tokens and 70 keys to 24,604 and 73. Added keys are `|D`, `|1c` and `|1g`. A delimiter census cannot establish successful execution of a command.
- **MAKEPORT.FN** contains two immediate queries with explanatory text inside the query itself. The first expands `$SENV(PUSH)$` to nothing and transmits four spaces plus the description. The second returns the unfinished `$SENV(POP$` literally followed by six spaces and the description. The combined reply is 91 bytes without a line break. The world remains 1280×960. The guide names RENV for restoration. A live PUSH also created a 582-byte session file, so run real save operations only in a disposable profile. RIPlib performs no environment file I/O. CTest pins the sample by SHA-256 and requires the exact reply. Every other stream must remain silent.
- **Concrete cases** include NEWS.RIP selecting article 1 followed by columns 0–3. Seven of 22 Béziers use 100 steps, four in SEABYME1.RIP and three in SEANITE.RIP. FXSHWIMG.FN uses two short cursor forms, `|1c06` and `|1c00`. Of 88 `|1g` records, 24 have 13 characters. These short forms remain outside the fixed parser gates pending native effect tests.

~~~powershell
python scripts/corpus-scan.py C:\RIPtel
python scripts/corpus-scan.py --all-streams C:\RIPtel
~~~

## Optional host extensions

The library offers three independent experiments. No RIPtel command advertises or enables them. Both peers must agree on the semantics outside RIPscrip before a host enables the corresponding session flag. All start off. A scene reset clears content and preserves these choices. A session reset returns to the defaults.

| Host setting | Behavior when enabled | Legacy fallback |
| --- | --- | --- |
| `field_order_enabled` | The last three digits of `\|1M` give positive Tab priorities. Equal priorities follow registration order. 000 and ordinary buttons follow them. | Keep 000. The host can still use Tab in registration order. |
| `text_alignment_enabled` | `\|1t` selectors 2 and 3 place bitmap lines at the center and right of the column. | Use positioned text. RIPtel rejects those two selectors. |
| `clipboard_slots_enabled` | The trailing digit on both `\|1C` and `\|1P` selects 0–4. Slot 0 remains the ordinary clipboard. | Use 0 on both commands and redraw or recapture as needed. |

The separate `rip_field_key_state` API returns a decision for host input. It never sends a command on its own. Native accelerator order outside the tested driver paths remains desktop policy. The alternate 80×30 grid remains unreachable from confirmed commands. The third argument of header selector 9 retains its original meaning.
