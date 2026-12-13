
=====================================================================
==       SEGMENT 8: FONT SPECIFICATION                             ==
=====================================================================

RIPscrip supports two classes of fonts: bitmap fonts (fixed-width
raster glyphs) and BGI stroke fonts (scalable vector glyphs stored
in Borland CHR binary format). This segment documents both.


---------------------------------------------------------------------
8.1  BITMAP FONTS
---------------------------------------------------------------------

Font ID 0 selects the bitmap font. Two bitmap glyph tables exist in
the CP437 source data:

     Font         Size    Encoding     Characters
     ----------   -----   ----------   ----------
     CP437 8×8    8×8     1 bit/pixel  256 (0x00-0xFF)
     CP437 8×16   8×16    1 bit/pixel  256 (0x00-0xFF)

For graphics text (|T and |@), RIPlib uses `cp437_8x16` for font 0.
The |Y size field scales BGI stroke fonts. Bitmap graphics text retains
its 8-pixel advance and horizontal glyph orientation.

Standard text windows (|w) have their own font selector. In the opt-in
cell mode, RIPlib scales `cp437_8x8` into the device cells for window
fonts 0 and 1 and `cp437_8x16` for fonts 2 through 4. Legacy pixel
windows use 8×16 glyphs. See §2.34 for all five grid sizes.

CP437 is the IBM PC code page 437 character set, which includes
ASCII printable characters (0x20-0x7E), accented letters
(0x80-0xA5), box-drawing characters (0xB0-0xDF), and Greek/math
symbols (0xE0-0xFE).

Glyph data layout:

     8×8 font:   ch * 8 + row  → 1 byte per row, 8 rows per glyph
                 Total: 256 × 8 = 2,048 bytes

     8×16 font:  ch * 16 + row → 1 byte per row, 16 rows per glyph
                 Total: 256 × 16 = 4,096 bytes

Both bundled CP437 tables use bit 7 for the leftmost pixel. The
cell renderer reads the bits in this order. The direct draw_text()
API interprets heights up to 8 as LSB-first character ROM data.
Callers passing 8×8 CP437 to that API must reverse each row's bits.

Rendering:

     draw_text(x, y, str, len, font_data, font_height, fg, bg)

     fg:  Foreground color (palette index for "on" pixels)
     bg:  Background color (palette index for "off" pixels)
          0xFF = transparent background (skip "off" pixels)

     Character advance: 8 pixels per character (fixed-width)


---------------------------------------------------------------------
8.2  BGI STROKE FONTS — OVERVIEW
---------------------------------------------------------------------

Font IDs 1-10 select BGI stroke fonts. These are scalable vector
fonts stored in Borland CHR binary format, originally shipped with
Turbo C/C++ and Turbo Pascal (1987-1994).

     ID   Name              File        Characters   Top
     --   ---------------   ---------   ----------   ---
     1    Triplex           TRIP.CHR    223          24
     2    Small             LITT.CHR    223          7
     3    Sans-Serif        SANS.CHR    254          25
     4    Gothic            GOTH.CHR    223          25
     5    Script            SCRI.CHR    223          25
     6    Simplex           SIMP.CHR    223          28
     7    Triplex Script    TSCR.CHR    223          24
     8    Complex           LCOM.CHR    223          28
     9    European          EURO.CHR    223          45
     10   Bold              BOLD.CHR    224          53

Character ranges:
     Most fonts: 223 characters, first_char=0x20 (space) to 0xFE
     SANS.CHR:   254 characters, first_char=0x01 to 0xFE
     BOLD.CHR:   224 characters, first_char=0x20 to 0xFF

The "Top" metric is the distance from the baseline to the top of
capital letters, in unscaled font units. Multiply by the scale
factor (1-10) for the rendered height in pixels.


---------------------------------------------------------------------
8.3  CHR BINARY FORMAT
---------------------------------------------------------------------

The CHR file format consists of a text header (copyright notice)
followed by binary font data. The bgi2c.py tool strips the text
header and outputs the binary section as a C array.

Original CHR file layout:

     Offset   Content
     ------   -------
     0x00     Text header: "PK\x08\x08BGI Stroked Font..."
              Copyright text ending with 0x1A (Ctrl-Z)
     var      0x80 byte (binary section marker)
     var+1    Binary prefix: font name, version, metadata
     0x80     '+' marker (0x2B) — start of font data
     0x81+    Font data section (see §8.4)

After bgi2c.py processing (text header stripped):

     Offset   Content
     ------   -------
     0x00     Binary prefix metadata
     ~0x26    '+' marker (0x2B)
     ~0x27+   Font data section

The '+' marker position varies slightly between fonts (typically
byte 37-39 in the stripped data). The parser must SCAN for 0x2B
rather than assuming a fixed offset.


---------------------------------------------------------------------
8.4  FONT DATA SECTION (after '+' marker)
---------------------------------------------------------------------

All offsets below are relative to the '+' marker position.

     Offset   Size    Field
     ------   -----   ---------------------------
     +1       2       num_chars (LE word)
     +3       1       undefined (0x00)
     +4       1       first_char (ASCII code)
     +5       2       stroke_data_offset from '+' (LE word)
     +7       1       scan_flag (normally 0)
     +8       1       org_to_top (signed byte)
     +9       1       org_to_baseline (signed byte)
     +10      1       org_to_bottom (signed byte)
     +11      5       reserved (zeros)

     +16      nc×2    Stroke offset table (LE words)
     +16+nc×2 nc×1    Width table (unsigned bytes)
     +stroke_data_offset  Stroke data

TABLE ORDER IS CRITICAL: The stroke offset table comes FIRST,
then the width table. Many implementations (including early
versions of this library) had these reversed, producing garbled
glyph rendering.

The stroke_data_offset field gives the byte offset from '+' to
the start of the stroke data. It equals 16 + 3×num_chars
(header + offsets table + width table).

'+' marker validation:
     When scanning for 0x2B, validate that:
     - num_chars is in range 32-255
     - first_char is <= 0x20
     - stroke_data_offset is > 0 and < data_size
     This prevents false matches on 0x2B bytes in the metadata.


---------------------------------------------------------------------
8.5  STROKE OFFSET TABLE
---------------------------------------------------------------------

     Location: '+' + 16
     Size:     num_chars × 2 bytes
     Format:   Little-endian 16-bit unsigned integers

Each entry gives the byte offset within the stroke data section
where that character's stroke commands begin. Offsets are relative
to the start of the stroke data (NOT relative to '+').

     character_strokes = stroke_data + offsets[char - first_char]

Characters with offset 0 typically have no visible strokes
(e.g., the space character).


---------------------------------------------------------------------
8.6  WIDTH TABLE
---------------------------------------------------------------------

     Location: '+' + 16 + num_chars × 2
     Size:     num_chars × 1 byte
     Format:   Unsigned 8-bit integers

Each entry gives the advance width of the character in unscaled
font units. Multiply by the scale factor for pixel advance.

     pixel_advance = widths[char - first_char] × scale

The width determines character spacing — it is the distance
the cursor advances after drawing the character, regardless of
the actual glyph bounding box.


---------------------------------------------------------------------
8.7  STROKE DATA ENCODING
---------------------------------------------------------------------

     Location: '+' + stroke_data_offset
     Format:   2 bytes per stroke point

Each stroke point is encoded as two bytes:

     Byte 0:  bit 7 = opcode_hi
              bits 6-0 = X coordinate (7-bit signed, -64 to +63)

     Byte 1:  bit 7 = opcode_lo
              bits 6-0 = Y coordinate (7-bit signed, -64 to +63)

Opcode (2 bits, combining bit 7 of both bytes):

     opcode_hi  opcode_lo  Value  Meaning
     ---------  ---------  -----  -------
     0          0          0      End of character
     0          1          1      (unused)
     1          0          2      Move to (pen up)
     1          1          3      Line to (pen down)

Signed 7-bit extraction:

     int16_t sign7(uint8_t v) {
         return (v & 0x40) ? (int16_t)(v | 0xFF80) : (int16_t)v;
     }

     x = sign7(byte0 & 0x7F)
     y = sign7(byte1 & 0x7F)

Coordinate system:
     X: positive = right, negative = left
     Y: positive = UP (BGI convention, inverted from screen)
     Origin: character baseline, left edge

Rendering a character:

     1. Look up stroke offset: offsets[ch - first_char]
     2. Set pen to character origin (ox, oy)
     3. Read 2-byte stroke points until opcode == 0:
          a. Extract opcode, x, y
          b. Scale: dx = x × scale, dy = y × scale
          c. If opcode == 2 (move): update pen position
          d. If opcode == 3 (line): draw_line from prev to new
     4. Return widths[ch - first_char] × scale as advance

Direction transforms (applied to scaled dx, dy):

     Direction 0 (horizontal):
          screen_x = ox + dx
          screen_y = oy - dy        (Y inverted)

     Directions 1 and 2 (counterclockwise):
          screen_x = ox - dy
          screen_y = oy - dx

     Direction 3 (clockwise):
          screen_x = ox + dy
          screen_y = oy + dx

Within a stroke string, direction 1 advances upward, as specified in
RIPscrip 1.54. RIPlib directions 2 and 3 advance downward. See §A2G.2.


---------------------------------------------------------------------
8.8  FONT METRICS
---------------------------------------------------------------------

Each parsed font provides three vertical metrics:

     Metric      Sign     Description
     ---------   ------   ----------------------------------
     top         positive Distance from origin to cap height
     baseline    zero     Origin line (reference point)
     bottom      negative Distance from origin to descender

These are in unscaled font units. Multiply by scale for pixels.

     Total glyph height = (top - bottom) × scale
     Cap height = top × scale
     Descender depth = (-bottom) × scale

Example (Triplex font, scale 2):
     top = 24, baseline = 0, bottom = -7
     Cap height = 24 × 2 = 48 pixels
     Descender = 7 × 2 = 14 pixels
     Total height = 31 × 2 = 62 pixels


---------------------------------------------------------------------
8.9  FONT ATTRIBUTES (v3.1)
---------------------------------------------------------------------

RIP_FONT_ATTRIB (|q) takes a two-digit mask from 0 through 15.
RIPtel and RIPlib combine it with the current style by bitwise OR.
They leave the mask unchanged on a protected style, on system font
0, or for an out-of-range argument. Selecting font 0 with |Y keeps
the previous mask, though bitmap graphics text ignores it.

     !|Y01000100|q04|q08|q00|

Starting with a fresh style, this selects font 1, sets masks 4
and 8, and leaves 12 active. The final zero adds no bits. To scope
an effect in RIPlib, save and restore the style with its |^ and |~
extension, or switch to a separate graphics style with |2Y.

RIPlib's bgi_font_draw_string_ex() applies these local effects
when the selected BGI stroke font is available.

     BOLD (0x01)       Additional copy one pixel to the right
     ITALIC (0x02)     Add scaled Y divided by 4 to each stroke X,
                       using integer division before rotation
     UNDERLINE (0x04)  Line at origin Y + 2 for horizontal text
                       or origin X - 2 for vertical text
     SHADOW (0x08)     Dimmed copy at (+1,+1) for horizontal text
                       or (0,+1) for vertical text

RIPtel 3.00.04 uses masks 4 and 8 for separate line decorations.
Mask 4 uses a font metric. For horizontal text, mask 8 draws through
the text, consistent with strikeout. The traced line helper receives
neither mask 1 nor 2. This leaves their other possible uses open.
See §12 D-46 and D-49. The offline test in
scripts/dll-font-effects-fixtures.py checks updates to the style
byte and line coordinates using synthetic metrics. It does not
compare the original glyph rasters with RIPlib's BGI fonts.


---------------------------------------------------------------------
8.10  FONT JUSTIFICATION
---------------------------------------------------------------------

RIP_FONT_STYLE (|Y) uses its last two digits for justification in
RIPtel 3.x. RIPscrip 1.54 reserves this pair as 00. The driver and
RIPlib reject a style with conflicting flags on either axis. The
defaults below apply when processing |Y. Font 0 in direction 1
defaults to right alignment. See §2.7 for the complete flag table.

For horizontal graphics text with font 0, RIPlib positions the
upper-left corner of its 8×16 bitmap cells as follows. X and Y are
the device coordinates of the anchor and W is the string width.

     Horizontal    Wire bit      Left edge
     Left          0x01          X           (default)
     Right         0x02          X - W
     Center        0x04          X - W/2

     Vertical      Wire bit      Top edge
     Top           0x08          Y           (default)
     Bottom        0x10          Y - 16
     Baseline      0x20          Y - 14
     Center        0x40          Y - 8

For example, !|Y00000100| and !|Y00000109| both select left/top.
!|Y0000010W| selects baseline alignment. The 14-pixel ascent comes
from RIPlib's CP437 cell. Native Windows font metrics may differ.
Stroke text uses bgi_font_string_width() and the selected font's
scaled top metric, with strokes drawn relative to their baseline.


---------------------------------------------------------------------
8.11  OPTIONAL MICROANSI CELL FONTS
---------------------------------------------------------------------

For standard |w windows set tw_use_cells after rip_init_first.
rip_set_maf(s, bytes, length, 640, 480) selects all five faces of a
local RIPscrip.maf bank by its exact screen key. The host owns the
immutable bytes until replacement or rip_set_maf(s, NULL, 0, 0, 0).
A session reset keeps the host font selection. Invalid input or a
missing key leaves the previous bank intact. The default uses the
bundled CP437 fonts. This selection does not change |T, |@ or BGI.

The installed MicroANSI v2.0 file carries a little-endian count at
40 and directory offset at 42. A 60-byte entry begins with width,
height and five 32-bit face offsets. Each face has a 50-byte header
with 16-bit width, height, glyph count and bytes per glyph at 0, 2,
34 and 36. Characters 1 through 255 occupy successive MSB-first rows.
Seven-pixel rows have an unused low bit that can be nonzero. The
640 by 480 bank has 11- and 19-row glyphs. RIPlib resamples these to
9 and 16 rows for its existing 640 by 400 grid. The file does not
contain a native 640 by 400 entry.

     rip2ppm --maf RIPscrip.maf input.rip image.ppm
     python scripts/check-maf.py <rip2ppm> <RIPscrip.maf>

The second command independently checks 220 printable and extended
bytes per face. It compares the rendered PPM with the source masks
after scaling. It does not establish the output of Windows GDI.

=====================================================================
==                    END OF SEGMENT 8                              ==
==           Font Specification                                     ==
=====================================================================

Next: Segment 9 — Icon & File Pipeline
