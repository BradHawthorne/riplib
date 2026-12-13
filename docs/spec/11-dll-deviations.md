
=====================================================================
==       SEGMENT 11: DLL DEVIATIONS, ERRATA & KNOWN BUGS           ==
=====================================================================

This segment documents deviations between the published v2.A4
specification and the production RIPSCRIP.DLL v3.0.7 (October
1997), specification errata discovered during binary analysis,
and known DLL bugs that implementers should avoid replicating.

This information was derived from systematic disassembly of
RIPSCRIP.DLL (592,896 bytes, 32-bit Windows PE, i386).


---------------------------------------------------------------------
11.1  DROPPED COMMANDS (v2.A4 → v3.0 DLL)
---------------------------------------------------------------------

The following commands were defined in the v2.A4 specification
but are NOT present in the production v3.0 DLL. Do not implement.

RIP_SCROLLER (v2.A1, §1.4.4):
     Intended as a standardized scrollbar widget. Completely absent
     from the DLL — no function string containing "scroller" found.
     The command "RIP_Scroll" (screen region scroll, |+) IS present
     but is a different command. Use RIP_BUTTON with graphics for
     scrollbar UI if needed.

RIP_FILLED_RECTANGLE (v2.A2, §3.4.1.20):
     Intended to add write mode support to filled rectangles (v1.54
     RIP_BAR did not support write modes). Not present as a named
     function in the DLL. The existing RIP_BAR command gained write
     mode support in practice, making this redundant.

RIP_WORLD_FRAME (v2.A0):
     World coordinate frame transformation system. References exist
     in the v2.A4 spec text but no implementation found in the DLL
     export table or function strings. The coordinate system remains
     the simple EGA 640×350 model with scale_y mapping.


---------------------------------------------------------------------
11.2  v2.A4 SPECIFICATION ERRATA
---------------------------------------------------------------------

Erratum 1 — Command letter 'b' collision:
     RIP_SET_BASE_MATH (§3.4.1.46, added v2.A0) and
     RIP_EXTENDED_TEXT_WINDOW (§3.4.1.12, added v2.A4) both use
     command letter 'b' at Level 0. The DLL disambiguates by
     argument length:
          RIP_SET_BASE_MATH: exactly 2 characters after 'b'
          RIP_EXTENDED_TEXT_WINDOW: 15+ characters after 'b'
     Implementations that parse by command letter alone will
     misinterpret one or both.

Erratum 2 — RIP_FILLED_POLY_BEZIER command letter:
     §3.4.1.19 header states "Command: x" but the Format line
     reads "!|z" (the unfilled RIP_POLY_BEZIER letter). Copy-paste
     error in the specification.
          Correct: RIP_POLY_BEZIER        = 'z' (unfilled)
                   RIP_FILLED_POLY_BEZIER = 'x' (filled)

Erratum 3 — RIP_DELETE_PORT command letter:
     §3.4.3.2 header states "Command: p" but the Format line reads
     "!|2s" (the RIP_SWITCH_PORT letter). The TOC lists these as
     separate commands.
          Correct: RIP_DELETE_PORT  = !|2p (Level 2, 'p')
                   RIP_SWITCH_PORT  = !|2s (Level 2, 's')


---------------------------------------------------------------------
11.3  v3.0 DLL KNOWN BUGS
---------------------------------------------------------------------

Implementers should be aware of these defects to avoid replicating
them. RIPlib v3.1 corrects all of these.

§BUG.1 — Memory allocator masks out-of-memory:
     ripHeapAllocPtr (86 call sites) unconditionally returns 1
     (success) even when allocation fails and the output pointer
     is NULL. Callers checking only the return value never detect
     OOM. The actual indicator is whether *ppOut is non-NULL.
     v3.1 FIX: Return NULL on failure, callers check pointer.

§BUG.2 — Buffer overflow discards entire input queue:
     When the RIP staging buffer exceeds RIP_BUF_MAX (5000 bytes),
     ALL pending input is discarded and the fill pointer reset to
     zero. Any partial command straddling the boundary is lost.
     v3.1 FIX: Discard only the current incomplete command.

§BUG.3 — Histogram counter overflow inversion:
     In RipDib_AccumHistogram (adaptive palette quantization), the
     16-bit histogram counter DECREMENTS on overflow instead of
     saturating at 0xFFFF. Extremely common colors wrap downward,
     potentially excluded from the quantized palette.
     v3.1 FIX: Saturate at max value, do not wrap.

§BUG.4 — Zmodem ZRPOS handler is a stub:
     During Zmodem file send, the ZRPOS response handler (receiver
     requesting retransmission from offset) is unimplemented:
          if (ret == ZRPOS) { /* TODO: handle re-seek */ }
     Bad blocks are not retransmitted, potentially delivering
     corrupted files.
     v3.1 FIX: Implement ZRPOS seek + retransmit.

§BUG.5 — VGA DAC precision loss:
     The palette pipeline converts all RGB values from 8-bit to
     6-bit (VGA DAC format) via right-shift by 2 before passing to
     GDI. This loses the bottom 2 bits of every color channel,
     even when the display supports 8-bit precision.
     v3.1 FIX: Use full 8-bit RGB → RGB565 conversion directly.

§BUG.6 — Pie fill leak through pixel gaps:
     draw_pie used flood fill on the arc+radii boundary. Sub-pixel
     gaps between the arc and radial line endpoints caused the fill
     to leak out and flood the entire screen.
     v3.1 FIX: Scanline-based per-pixel angle+distance test using
     FPU atan2f. Zero leak potential.

§BUG.7 — WITHDRAWN 2026-08-12. NOT A DLL BUG.
     This entry claimed the DLL's internal constants (0=COPY,
     1=XOR, 2=OR) differed from "the protocol wire values ...
     0=COPY, 1=OR, 3=XOR", and RIPlib renumbered its write modes
     accordingly.  The claim carried no citation, skipped value 2,
     and is disproved by the code.

     Disassembly (see §12.10) shows the '|W' handler at RVA
     0x02102C stores the wire byte UNMODIFIED, and the apply path
     feeds that same byte to a five-way translation at RVA
     0x00E6B3 which calls GDI SetROP2:

          wire 0 -> R2_COPYPEN   COPY
          wire 1 -> R2_XORPEN    XOR
          wire 2 -> R2_MERGEPEN  OR
          wire 3 -> R2_MASKPEN   AND
          wire 4 -> R2_NOT       NOT

     There is no internal-vs-wire distinction.  The correct wire
     ordering is 0=COPY, 1=XOR, 2=OR, 3=AND, 4=NOT, which agrees
     with the 1.54 specification, the 2.00a4 table, Borland BGI,
     and §DEAD.3's own reading.

     ACTION REQUIRED: include/drawing.h defines DRAW_MODE_OR=1,
     DRAW_MODE_AND=2, DRAW_MODE_XOR=3 and the handler passes the
     wire byte straight through, so RIPlib currently renders XOR
     where the protocol means OR and vice versa.  Correct the four
     constants; the compositing switch is symbolic and follows.

§BUG.8 — Bottom-to-top vertical text:
     BGI VERT_DIR rendered text bottom-to-top, producing backwards-
     reading text on screen. See §A2G.2 for the correction.

§BUG.9 — BGI font parser assumed '+' at byte 0:
     The CHR parser only checked byte 0 for the '+' marker. In
     bgi2c-generated headers, '+' is at ~byte 38. All 10 BGI
     stroke fonts silently failed to load, falling back to bitmap.
     v3.1 FIX: Scan for '+' with validation (see §8.4).


---------------------------------------------------------------------
11.4  REDESIGNED COMMANDS
---------------------------------------------------------------------

The following commands exist in both the v2.A4 spec and the v3.0
DLL but with different parameter formats or behavior:

RIP_BUTTON (Level 1, 'U'):
     v2.A4 spec describes separate RIP_MOUSE_REGION and RIP_BUTTON
     commands. In the DLL, the internal function ripCmd_MouseRegion
     handles both — the command letter 'U' creates the button
     visuals AND registers the mouse region in one call.

Drawing Port coordinate system:
     v2.A4 describes world-frame coordinates with origin offsets.
     The DLL uses simple viewport rectangles with EGA→card scaling.
     No world-frame transformation is implemented.

Palette slot switching:
     v2.A4 describes 36 palette slots with save/restore flags.
     The DLL implements this but with slightly different flag
     semantics (flag 0x01 = save primary, 0x02 = restore primary,
     0x04 = save alternate, 0x08 = restore alternate).


---------------------------------------------------------------------
11.5  RESURRECTED DEAD CODE (v3.1)
---------------------------------------------------------------------

This historical inventory includes dormant branches, later corrections
and RIPlib rendering choices. The entry number is stable even when a
fresh trace shows the driver used a feature. The pinned driver reports
3.00.04. All addresses below are relative to its image base (§12.1).

§DEAD.1 — Font attribute rendering (|q command, corrected):
     CORRECTED 2026-10-11 (D-46). The original inventory used |f
     for this command. The |q handler stores masks 1, 2, 4 and 8
     at style byte +0x53. Readers at RVAs 0x01A329, 0x02068F
     and 0x03AE4D test masks 4 and 8 and pass the masked word
     to 0x040ED0. The original "never read" claim is refuted
     for those two masks. Masks 1 and 2 have no reader at those
     sites, and none of the four masks is named by the instructions.

     FOLLOW-UP 2026-12-12 (D-49). RIPtel uses masks 4 and 8
     for two line decorations. Mask 4 uses a font metric. Mask 8
     draws through horizontal text, consistent with strikeout.
     RIPlib matches the |q update rules and retains four local
     BGI effects. These include an offset shadow for mask 8.
     See §8.9 for rendering details and §12 for the evidence.

§DEAD.2 — BGI stroke font loading:
     The DLL loaded CHR font files into memory and parsed their
     headers. However, the CHR binary parser had bugs in table
     ordering (width table and stroke offset table were often
     reversed in third-party implementations) and '+' marker
     detection (assumed byte 0, but bgi2c-generated data has
     '+' at ~byte 38). In practice, fonts silently failed to
     load and all text fell back to the bitmap font.
     v3.1: Complete parser rewrite — scans for '+' with
     validation, correct 16-byte header, offsets-before-widths
     table order. All 10 BGI fonts load and render correctly.

§DEAD.3 — CORRECTED 2026-08-12. AND AND NOT WERE NOT DEAD.
     This entry claimed the DLL "only implemented COPY (0), XOR
     (1), and OR (2) internally", with AND and NOT parsed but
     never rendered.  Disassembly disproves it: the translation at
     RVA 0x00E6B3 maps all five wire values to GDI raster ops,
     including 3 -> R2_MASKPEN (AND) and 4 -> R2_NOT (NOT).  Both
     were live in the shipping driver.

     The one part of this entry that stands is its ordering —
     COPY 0, XOR 1, OR 2 — which is confirmed and is the basis for
     withdrawing §BUG.7 above.

     CONSEQUENCE: §A2G.1 presents AND and NOT as v3.1 additions
     that "activate" dead code.  They were neither new to the
     language nor dead in the implementation.  §A2G.1 should be
     restated as what it actually is — a completeness fix for
     RIPlib's own renderer — and dropped as a protocol extension.

§DEAD.4 — Vertical text direction (corrected, see §14.3.5):
     RIPtel accepts directions 0 and 1. Direction 1 follows the 1.54
     bottom-to-top convention. RIPlib retains that meaning and adds
     directions 2 and 3 for top-to-bottom runs with counter-clockwise
     and clockwise glyphs respectively. Use 0 or 1 for RIPtel.

§DEAD.5 — Drawing Port alpha and compositing flags:
     The DLL's port structure had fields for opacity, compositing
     mode, and z-order, but these were never read by the rendering
     pipeline. Ports were always rendered at full opacity with
     simple overwrite compositing.
     v3.1: Port flags command (|2F) sets alpha, comp_mode, and
     zorder per-port. These feed into the windowed compositor
     for layered desktop rendering.

§DEAD.6 — Fill patterns 9-11 (INTERLEAVE, WIDE_DOT, CLOSE_DOT):
     The BGI specification defines 13 fill patterns (0-12), but
     most implementations only provided 8 built-in patterns.
     Patterns 9-11 were mapped to approximate alternatives
     (checker, light diagonal) rather than their correct bitmaps.
     v3.1: All three patterns implemented with their correct
     8×8 bitmaps per the Borland BGI specification.

§DEAD.7 — Flood fill stub (corrected):
     The pinned DLL maps |F to a single RET at RVA 0x1B2FD. The old
     description of a partially working ExtFloodFill path cannot be
     reproduced through that slot. See §12 D-9. RIPlib implements
     the border fill and pattern pass locally.

§DEAD.8 — Text justification rendering (corrected):
     RIPtel uses the alignment in the font-0 path. Slot 74 validates
     the axes, RVA 0x39808 translates the flags, and the placement
     code at 0x415B5 applies the anchor. Horizontal font 0 defaults
     to left/top. RIPlib follows those anchors with its own metrics.
     See §2.7 for the flag values and measurement limits.

§DEAD.9 — Dormant 80×30 text grid (confirmed 2026-12-12):
     The shipping |w handler asks for a mode at RVAs 0x20AA1 and
     0x20AB8. The routine at 0x3DC6E always returns zero in AX.
     The normal mode selects grid dimensions from the font number.

     Font         Shipping |w        Alternate helper input
     ----         -----------        ----------------------
       0             80×43                  80×30
       1             91×43                  80×30
       2             80×25                  80×30
       3             91×25                  80×30
       4             40×25                  80×30

     A nonzero mode makes the column and row helpers at 0xE3B1 and
     0xE3EC return constants. The extended window handler |b calls
     the same zero-return routine at 0x1B2A2. A nonzero result would
     force font 0 at 0x1B2AF.

     Status: dormant in both shipping paths. No wire value or display
     resolution is established for this mode. RIPlib retains the five
     ordinary grids in §2.34. See §12 D-47 and reproduce with
     python scripts/dll-grid-fixtures.py /path/to/RIPSCRIP.DLL

§DEAD.10 — Unfinished popup-list shortcuts (documentary evidence):
     RIPTEL.HLP topic 137, Popup Lists, describes tilde or underscore
     markers around a key in the description. A release note in that
     same topic says selection by these keys is unfinished. In the
     response, the characters are literal. No unreachable routine has
     been identified for this feature. Do not generalize it to the
     working mouse-field and button hotkeys in §3.
     See ../riptel-help/ERRATA.md and §12 D-50.

§DEAD.11 — Nine block-transfer placeholders in the client EXE:
     These addresses belong to the expanded RIPtel.exe image in
     ../riptel-help/RESEARCH.md. The client reads the driver's
     transfer type at RVA 0x847E and indexes eleven destinations.
     Types 0..6, 9 and 10 request the filename, format a message in
     a stack buffer and return via 0x7548. No UI or transfer call
     consumes that result. Only 7 and 8 reach the shared worker
     at 0x203E0 here. These branches are reachable in the switch.
     Whether the driver can select every one is a separate question.
     Do not advertise extra protocols based on these labels.

---------------------------------------------------------------------
11.6  RIPlib DELIBERATE DEVIATIONS (2026-05-30 re-audit, C-012)
---------------------------------------------------------------------

This section records places where RIPlib's behaviour DELIBERATELY
differs from the published spec text, with the rationale.  Per the
charter of this document, every entry here is a *decision*: either the
deviation improves the library and is kept, or the spec text is the
incomplete side and has been corrected to match the code.  Items that
were merely unfinished code were FIXED rather than enshrined here, and
items that were genuinely open questions were moved to
`design/knowledge.md` (they are not "deviations" until a decision is
made).  The 2026-05-30 re-audit disposition of each candidate finding:

  FIXED IN CODE (were bugs, not deviations — not listed below):
    • text escapes `\^` / `\n` added to `unescape_text` (spec §1.6/§7.1)
    • RIP_FILL_STYLE ('S') pattern clamped to spec range 0-12
    • the misleading BGI font-table-order comment in `bgi_font.c`
    • '1U' single-segment button now reuses the label as host command
    • '26' SCALABLE_TEXT scale: was bit-masked `& 0x07` (which silently
      corrupted valid scales — e.g. 10 became 2); now clamped to the
      renderer's true 1-10 range, matching the '|Y' size field.  See
      §DEV.3.

  CORRECTED IN THE SPEC (code was right, spec text was incomplete —
  the spec files were edited, so they no longer disagree; recorded
  here only as a pointer):
    • icon lookup order — see §DEV.2 (spec §9.2 updated)
    • undocumented commands 1V/1X/1R + backtick/comment/group — see
      §DEV.4 (spec §A.1 command tables updated)
    • '26' scale arguments and range — spec §5.9 updated

  UPDATE to the original open questions in design/knowledge.md:
    • U-024 resolved. Slot 101 has a 17-character fixed prefix
      followed by a nonempty string. See §3.2 and §12 D-15.
    • The separate '1D' DEFINE argument grammar is tracked as U-025.

The genuine, decided deviations follow.

§DEV.1 — Text escape set is a strict superset of the spec:
     Spec §1.6 / §7.1 define escapes `\\ \| \^ \n`.  RIPlib's
     `unescape_text` implements all four AND additionally accepts
     `\!` as a literal '!'.  Rationale: '!' is the command-frame
     lead-in, so a literal '!' in text would otherwise be ambiguous;
     `\!` lets a stream emit one unambiguously.  This is a deliberate,
     backward-compatible extension (a strict superset — every
     spec-conformant stream still behaves identically).  KEPT.

§DEV.2 — Icon lookup checks the runtime cache first:
     The implementation resolves an icon name in the order
     cache → flash-BMP → flash-ICN, so a runtime-cached or
     clipboard-written icon supersedes a same-named bundled flash
     asset for the session.  Rationale: lets a stream override a
     built-in icon without a name collision; the cache is per-session
     and cleared on reset, so flash defaults always return for a new
     session.  This is a deliberate capability improvement.  KEPT.
     Spec §9.2 has been updated to document this order (it previously
     listed flash-first), so spec and code now agree.

§DEV.3 — Text scale range:
     RIPlib clamps the '26' SCALABLE_TEXT scale to the renderer's
     1–10 range. For '|Y' RIP_FONT_STYLE the driver rejects a size
     outside that range and leaves the entire previous style intact.
     RIPlib checks the full two-digit values before storing any byte.
     See §2.7 and §5.9.

§DEV.4 — CORRECTED 2026-08-12.  Most of these are NOT RIPlib-original.
     This entry listed six commands as "RIPlib extensions beyond the
     published TeleGrafix tables".  The DLL dispatch table (segment 13)
     settles the open provenance question U-026, and four of the six
     are present in the shipping driver:

        |1R  PRESENT  handler RVA 0x00D64D, 2 args.  The handler
                      names itself RIP_ReadScene.  A documented
                      command since 1.54, not an extension.
        |!   PRESENT  handler RVA 0x01AD36, 0 args (RIP_COMMENT).
        |(   PRESENT  handler RVA 0x01CA84, 0 args (group begin).
        |)   PRESENT  handler RVA 0x01CA85, 0 args (group end).
        |`   PRESENT  handler RVA 0x01D963, 11 args.  The inherited
                      composite-icon name is unsupported: the handler
                      draws an affine elliptical chord (D-31).

     Only two survive as genuine RIPlib originals — neither letter
     appears anywhere in the Level 1 dispatch band:

        |1V  ABSENT   SET_VIEWPORT_EXT — RIPlib-original.
        |1X  ABSENT   CLIPBOARD_OP     — RIPlib-original.

     U-026 is therefore CLOSED.  The deviation register loses four
     entries from the extension list. The earlier claim that behavior
     matched was wrong for backtick; its rendering is corrected by D-31.  §A.1 should describe the
     four as documented commands rather than RIPlib extensions.

     CURRENT INVENTORY (D-30/D-31): 24 source handlers are absent from
     this driver; see 14.3.9 and ../riptel-crosswalk.md. Stamp slots use
     |3. now that period has its driver-backed ellipse interpretation.

§DEV.5 — RIP_SET_WINDOW ('22') draws fixed window chrome:
     Spec §5.10 defines '22' arguments as `x:2 y:2 w:2 h:2` with no
     visual specification.  RIPlib paints a 1-pixel light-gray (palette
     7) outline plus a 14-pixel blue (palette 1) title bar inside it.
     Rationale: the command is named "Define Window Region" and a
     visible frame+titlebar is the useful default for a windowing
     widget on a single-framebuffer target; the spec leaves the
     appearance implementation-defined, so this is a concrete choice
     within the spec's latitude rather than a contradiction of it.
     KEPT (deliberate default chrome).

§DEV.6 — RIP_TEXT_WINDOW ('w') coordinate convention:
     RIPtel uses inclusive text cells. Set tw_use_cells after
     rip_init_first to select that convention. Full grids stay active
     in the local renderer. RIPlib keeps pixel coordinates by default
     for existing applications. Only a full-screen pixel rectangle
     (0,0,639,349) passes text to the host ANSI compositor, which is a
     no-op in a standalone build. In either mode, all-zero corners and
     zero flags hide the window, suppressing both local and host text
     while preserving the cursor and window definition. See §2.34
     for the five font grids, wrap rules and rendering limits.

=====================================================================
==                    END OF SEGMENT 11                             ==
==           DLL Deviations, Errata & Known Bugs                   ==
=====================================================================
