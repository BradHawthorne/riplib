
=====================================================================
==       SEGMENT 6: v3.1 EXTENSIONS (§A2G.1 - §A2G.7)              ==
=====================================================================

The §A2G sections cover RIPlib extensions and renderer changes.
The TeleGrafix driver identified in §12.1 reports 3.00.04. Check the
individual command before sending an extension to an older client.
For example, the driver rejects an entire |Y style change if the
direction is 2 or 3.

Protocol versioning:

     RIPSCRIP031001    v3.1 — §A2G.1 through §A2G.7
                              (AND/NOT, vertical text, font attrs,
                               native fills, FPU, palette offset, CCW)

v3.2 additions (§A2G.8 - §A2G.13) are documented in the companion
file `06a-v32-extensions.md`.  A client advertises its supported
revision via $RIPVER$ and via the ESC[! probe response (see §1.7).
The wire ID encodes the major, minor, and sub-version each as a
2-digit field.

All extensions are documented with a §A2G section number for
cross-referencing.


---------------------------------------------------------------------
§A2G.1  EXTENDED WRITE MODES — AND and NOT
---------------------------------------------------------------------

WITHDRAWN AS A PROTOCOL EXTENSION — 2026-08-12.

This section claimed AND and NOT as v3.1 additions, on a write-mode
ordering that has since been disproved.  Both claims fail:

  ORDERING.  The wire values are 0=COPY, 1=XOR, 2=OR, 3=AND, 4=NOT,
  established by disassembly (docs/spec/12-dll-provenance.md §12.10).
  There is no "DLL internal vs wire" distinction — the '|W' handler
  stores the wire byte unmodified and the apply path translates it
  straight to a GDI raster op.  The note that previously appeared
  here asserted the opposite with no citation; it came from §BUG.7,
  which is now withdrawn.

  NOVELTY.  AND and NOT are not new.  Both have been documented
  modes since v2.00 Alpha 1, and the driver's translation maps
  wire 3 -> R2_MASKPEN and wire 4 -> R2_NOT, so the shipping
  implementation rendered them.  They were never dead code.

What §A2G.1 actually contributed is a completeness fix to RIPlib's
own renderer — implementing all five modes in every pixel-write
path.  That is a library-level improvement, not a language
extension, and it is no longer counted as one.

The five modes, for reference:

     Mode 0: COPY   (dst = src)
     Mode 1: XOR    (dst = dst ^ src)
     Mode 2: OR     (dst = dst | src)
     Mode 3: AND    (dst = dst & src)
     Mode 4: NOT    (dst = ~dst)

AND mode performs a bitwise AND between the source color and
the existing destination pixel. This is useful for masking
operations — AND with a color that has only certain channel
bits set will preserve only those channels.

     Example: White pixel (0xFF) AND Red (0xE0) = Red (0xE0)
              Keeps only the red channel bits.

NOT mode performs a bitwise inversion of the destination pixel,
ignoring the source color entirely. The draw color parameter
is accepted but not used — the destination is simply inverted.

     Example: NOT on white (0xFF) = black (0x00)
              NOT on red (0xE0) = cyan-ish (0x1F)
              NOT twice = original (self-inverse)

These modes apply to all drawing operations: lines, rectangles,
circles, fills, text, copy operations, etc.

     Wire format: !|W02|    (set AND mode)
                  !|W04|    (set NOT mode)


---------------------------------------------------------------------
§A2G.2  VERTICAL TEXT DIRECTION CORRECTION
---------------------------------------------------------------------

RIPscrip 1.54 defines direction 1 as bottom to top (BGI VERT_DIR).
An earlier RIPlib implementation used clockwise glyphs advancing
downward for direction 1. Revision X3 on 2026-08-12 restored the
documented meaning and moved the previous behavior to direction 3.

RIPlib's stroke renderer uses these advances within a string.

     Direction     Glyph rotation     Advance         Availability
         0         Horizontal         Right           RIPscrip 1.54
         1         Counterclockwise   Up              RIPscrip 1.54
         2         Counterclockwise   Down            RIPlib
         3         Clockwise          Down            RIPlib

See §8.7 for the stroke coordinate transforms. RIPlib's bitmap
graphics text renderer draws horizontally even when a vertical
direction is stored. For |26 SCALABLE_TEXT, RIPlib maps a 90-degree
rotation to direction 3 and a 270-degree rotation to direction 2.


---------------------------------------------------------------------
§A2G.3  FONT ATTRIBUTE RENDERING
---------------------------------------------------------------------

RIP_FONT_ATTRIB (|q) controls font attributes. The shipping RIPtel
3.00.04 driver reads masks 4 and 8 after glyph processing. Its helper
at RVA 0x40A90 constructs two distinct line decorations. For horizontal
text, mask 8 places a line through the text, consistent with strikeout.
Mask 4 uses a separate font metric. The observed path does not establish
a visual effect for masks 1 and 2. See §12 D-49 and
scripts/dll-font-effects-fixtures.py for the geometry tests.

RIPlib v3.1 implements the following local effects for BGI stroke fonts:

     Bit 0 (0x01) — BOLD:
          Each stroke segment is drawn twice: once at the normal
          position, once offset 1 pixel to the right. This
          thickens the glyph without changing its metrics.

     Bit 1 (0x02) — ITALIC:
          The X coordinate of each stroke point is sheared by
          a factor proportional to the Y position:

               shear = font.top * scale / 5

          The entire glyph origin is offset by this shear amount,
          creating a rightward lean at the top of the character.
          Uses FPU for the shear calculation.

     Bit 2 (0x04) — UNDERLINE:
          After the string is rendered, a horizontal line is drawn
          at baseline + 2 pixels, spanning the full string width.
          For vertical text, a vertical underline bar is drawn
          2 pixels left of the string origin.

     Bit 3 (0x08) — SHADOW (RIPlib only):
          The entire string is rendered twice: first in a dimmed
          shadow color offset (1, 1) pixels from the origin, then
          in the normal color at the origin. The shadow color is
          computed by halving each RGB332 channel:

               shadow_color = (color >> 1) & 0x6D

RIPlib allows combinations such as bold, italic and underline on
BGI stroke fonts (IDs 1–10). The bitmap font (ID 0) ignores them.
RIPtel's handler at 0x1C799 ORs the supplied bits into the active
style. In that driver a zero mask leaves earlier bits set (§12 D-46).

     Wire format: !|q03|      (bold + italic)
                  !|q07|      (bold + italic + underline)


---------------------------------------------------------------------
§A2G.4  NATIVE FILL PATTERNS
---------------------------------------------------------------------

The original BGI defined 13 fill patterns (0-12), but most
implementations only provided 8 built-in patterns and
approximated patterns 9-11 using the closest available match.

QUALIFIED 2026-08-12.  This section previously claimed v3.1
"provides all 13 patterns natively".  That overstates what the
implementation does, on two counts:

  COUNT.  src/drawing.c declares eleven 8x8 bitmaps plus one
  user-defined slot, not thirteen.

  COLLAPSE.  The wire-to-bitmap mapping in rip_bgi_fill_to_card()
  still resolves four BGI styles to approximations, and two of
  them collapse onto a single bitmap:

       BGI 3  LTSLASH    -> light diagonal   (approximation)
       BGI 5  BKSLASH    -> diagonal back  \
       BGI 6  LTBKSLASH  -> diagonal back  /  same bitmap
       BGI 8  XHATCH     -> 50% checker      (approximation)

  So the 9/10/11 approximations §DEAD.6 set out to remove were
  fixed, but the 5/6 collapse was relocated into the mapping layer
  rather than eliminated.

Separately, "correct per Borland BGI" is not the same standard as
"correct per RIPscrip": the RIPscrip specification prints eight
byte values per pattern and RIPterm implemented those, including
the well-known wrong Light Backslash bytes A5 D2 69 B4 5A 2D 96 4B.
Byte-exact fidelity matters when a fill tiles against era artwork.
RIPlib's independently chosen bitmaps are a defensible choice, but
they are a CHOICE and are recorded as one here.

The eleven built-in patterns:

     ID   Name              Pattern (8×8 hex)
     --   ---------------   ---------------------------------
     0    SOLID             FF FF FF FF FF FF FF FF
     1    CHECKER           AA 55 AA 55 AA 55 AA 55
     2    DIAGONAL_BACK     88 44 22 11 88 44 22 11
     3    DIAGONAL_FWD      11 22 44 88 11 22 44 88
     4    HORIZONTAL        FF 00 FF 00 FF 00 FF 00
     5    VERTICAL          AA AA AA AA AA AA AA AA
     6    CROSS_HATCH       FF AA FF AA FF AA FF AA
     7    LIGHT_DIAGONAL    80 40 20 10 08 04 02 01
     8    INTERLEAVE        CC 33 CC 33 CC 33 CC 33
     9    WIDE_DOT          80 00 08 00 80 00 08 00
     10   CLOSE_DOT         AA 00 AA 00 AA 00 AA 00
     11   USER_PATTERN      (set via |s command)

Previous implementations mapped:
     Pattern 9 → checker (approximate)
     Pattern 10 → light diagonal (approximate)
     Pattern 11 → checker (approximate)

v3.1 provides the correct patterns for all three, matching
the Borland BGI specification exactly.


---------------------------------------------------------------------
§A2G.5  FPU-ACCELERATED RENDERING
---------------------------------------------------------------------

v3.1 uses single-precision floating-point hardware (FPU) for
operations where integer arithmetic introduces visible errors:

BEZIER CURVES (draw_bezier):
     Replaced: Recursive integer De Casteljau subdivision with
               >>1 shift rounding at each of 8 recursion levels.
     With:     FPU parametric cubic evaluation:
                    B(t) = (1-t)³P₀ + 3(1-t)²tP₁ + 3(1-t)t²P₂ + t³P₃
               Adaptive step count based on control polygon length
               (4-64 steps). No rounding accumulation.

TRIGONOMETRY (arcs, pies, elliptical arcs):
     Replaced: 91-entry integer sine lookup table with
               linear interpolation (±1° accuracy).
     With:     sinf(), cosf(), atan2f(), sqrtf()
               (<0.01° accuracy, 1-2 cycle per call on Cortex-M33).

PIE FILL (draw_pie, draw_elliptical_pie):
     Replaced: Flood fill on arc+radii boundary (leaked through
               pixel gaps between arc and radial line endpoints).
     With:     Per-pixel angle+distance test using atan2f:
               For each pixel in the bounding box, compute angle
               from center and check if within the sector range
               AND within the radius. Eliminates all fill leaks.

COORDINATE SCALING:
     The scale_y function (y * 8 / 7) uses integer arithmetic
     which is exact for this specific ratio. FPU is not needed
     here — the integer result matches the float result exactly.

These improvements are transparent to the protocol — the same
wire commands produce smoother, more accurate output.


---------------------------------------------------------------------
§A2G.6  PALETTE INDEX CORRECTION
---------------------------------------------------------------------

The RIP_SET_PALETTE (|Q) and RIP_ONE_PALETTE (|a) commands in
early implementations wrote to hardware palette indices 0-15.
This conflicted with the xterm-256 color palette used by the
VT100/ANSI text renderer, which occupies indices 0-239.

v3.1 maps EGA colors to palette indices 240-255:

     EGA color 0  → framebuffer value 240
     EGA color 1  → framebuffer value 241
     ...
     EGA color 15 → framebuffer value 255

Drawing commands use s->palette[color] to convert EGA indices
to framebuffer values. The hardware palette at indices 240-255
stores the RGB565 color values.

This enables RIPscrip and VT100 to coexist on the same
framebuffer without palette conflicts:

     Indices 0-239:   xterm-256 colors (VT100/ANSI text)
     Indices 240-255: EGA 16-color palette (RIPscrip graphics)

Palette save/restore functions (rip_save_palette,
rip_apply_palette) snapshot and restore indices 240-255 when
switching between protocols.


---------------------------------------------------------------------
§A2G.7  EXTENDED TEXT DIRECTIONS
---------------------------------------------------------------------

RIP_FONT_STYLE (|Y) takes four two-digit fields. The last pair is
reserved as 00 in 1.54 and carries alignment flags in RIPtel 3.x
(§2.7). These examples select Triplex, size 1.

     !|Y01010100|    Bottom to top, counterclockwise glyphs
     !|Y01020100|    Top to bottom, counterclockwise glyphs (RIPlib)
     !|Y01030100|    Top to bottom, clockwise glyphs (RIPlib)

RIPtel slot 74 accepts directions 0 and 1. RIPlib accepts 0 through
3. An out-of-range direction leaves the entire previous style intact.
See §A2G.2 for the direction history and §14.3.5 for the driver check.


=====================================================================
==                    END OF SEGMENT 6                              ==
==              v3.1 Extensions (§A2G.1 - §A2G.7)                   ==
=====================================================================

Next: Segment 6A — v3.2 Extensions (`06a-v32-extensions.md`)
