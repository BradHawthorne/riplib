
=====================================================================
==       SEGMENT 10: APPENDICES                                    ==
=====================================================================


---------------------------------------------------------------------
A.1  COMMAND QUICK-REFERENCE TABLE
---------------------------------------------------------------------

All commands sorted by level and command letter.

     AUTHORITY NOTE (2026-08-12).  Where this table disagrees with
     docs/spec/13-dll-command-table.md, THAT table wins: it is the
     shipping driver's own dispatch table read out of the binary,
     with each command's real arity and argument types.  Several
     rows below were corrected against it; rows still marked
     "(unverified)" have not been reconciled and should not be
     relied on for interoperability.

LEVEL 0 — Core Drawing (no prefix):

     Cmd  Name                   Args  Format
     ---  --------------------   ----  ---------------------------
     c    COLOR                  2     !|c<color>|
     k    BACK_COLOR             1     !|k<color>|
     W    WRITE_MODE             2     !|W<mode>|
     S    FILL_STYLE             4     !|S<pat><color>|
     s    FILL_PATTERN           18    !|s<p0>..<p7><color>|
     =    LINE_STYLE             8     !|=<off_draw><style><upat><thick>|
     Y    FONT_STYLE             8     !|Y<font><dir><size><flags>|
     m    MOVE                   4     !|m<x><y>|
     g    GOTOXY                 4     !|g<col><row>|
     H    HOME                   0     !|H|
     *    RESET_WINDOWS          0     !|*|
     e    ERASE_WINDOW           0     !|e|
     E    ERASE_VIEW             0     !|E|
     >    ERASE_EOL              0     !|>|
     v    VIEWPORT               8     !|v<x0><y0><x1><y1>|
     w    TEXT_WINDOW            10    !|w<x0><y0><x1><y1><flags><fs>|
     Q    SET_PALETTE             32    !|Q<c0>..<c15>|
     a    ONE_PALETTE             4     !|a<idx><color>|
     L    LINE                   8     !|L<x0><y0><x1><y1>|
     R    RECTANGLE              8     !|R<x0><y0><x1><y1>|
     B    BAR                    8     !|B<x0><y0><x1><y1>|
     C    CIRCLE                 6     !|C<cx><cy><r>|
     O    OVAL                   12    !|O<cx><cy><sa><ea><rx><ry>|
     o    FILLED_OVAL            8     !|o<cx><cy><rx><ry>|
     A    ARC                    10    !|A<cx><cy><sa><ea><r>|
     V    OVAL_ARC               12    !|V<cx><cy><sa><ea><rx><ry>|
     I    PIE_SLICE              10    !|I<cx><cy><sa><ea><r>|
     i    OVAL_PIE_SLICE         12    !|i<cx><cy><sa><ea><rx><ry>|
     Z    BEZIER                 18    !|Z<x0><y0>..<x3><y3><steps>|
     P    POLYGON                var   !|P<n><x0><y0>..|
     p    FILL_POLYGON           var   !|p<n><x0><y0>..|
     l    POLYLINE               var   !|l<n><x0><y0>..|
     F    FLOOD_FILL             6     !|F<x><y><border>|
     T    TEXT                   var   !|T<text>|
     @    TEXT_XY                var   !|@<x><y><text>|
     X    PIXEL                  4     !|X<x><y>|
     #    NO_MORE                0     !|#|

LEVEL 0 — Extended Commands (v2.0+):

     Cmd  Name                   Args  Format
     ---  --------------------   ----  ---------------------------
     G    FILLED_CIRCLE          6     !|G<cx><cy><r>|
     U    ROUNDED_RECT           10    !|U<x0><y0><x1><y1><r>|
     u    FILLED_ROUNDED_RECT    10    !|u<x0><y0><x1><y1><r>|
     +    SKEWED_OVAL_CHORD      14    !|+<cx><cy><rx><ry><st><end><skew>|  (was SCROLL)
     ,    AFFINE_ARC             20    !|,<cx><cy><ax><ay><bx><by><sx><sy><ex><ey>|
     -    FILLED_SKEWED_OVAL     10    !|-<cx><cy><rx><ry><skew>|  (was TEXT_XY_EXT)
     x    FILLED_POLY_BEZIER     var   !|x<nsegs><nsteps><pts..>|
     z    POLY_BEZIER            var   !|z<nsegs><nsteps><pts..>|
     "    BOUNDED_TEXT           var   !|"<x0><y0><x1><y1><fl><text>|
     [    SKEWED_OVAL_PIE_SLICE  14    !|[<cx><cy><rx><ry><st><end><skew>|
     ]    SKEWED_OVAL_ARC        14    !|]<cx><cy><rx><ry><st><end><skew>|
     _    FILLED_OVAL_CHORD      12    !|_<cx><cy><st><end><rx><ry>|  (was DRAW_TO)
     {    FILLED_AFFINE_OVAL     12    !|{<cx><cy><ax><ay><bx><by>|
     K    FILLED_RECTANGLE       8     !|K<x0><y0><x1><y1>|  (was KILL_MOUSE_EXT)
     :    AFFINE_PIE             21    !|:<cx><cy><ax><ay><bx><by><sx><sy><ex><ey><fill>|
     ;    POLY_MARKER            14    !|;<x><y><num><x2><y2><rot><fl>|  (was BUTTON_EXT)
     b    EXT_TEXT_WINDOW        var   !|b<x0><y0>..<flags>|
     d    ONE_DRAWING_PALETTE    7     !|d<index><bits><rgb>|  (BASE 64; was EXT_FONT_STYLE)
     f    SET_WORLD_FRAME        4     !|f<x_dim><y_dim>|
     j    POINT                  4     !|j<x><y>|
     r    TEXT_METRIC            6     !|r<mode><domain><res>|
     y    EXT_FONT_STYLE         26    !|y<26 chars>|          (BASE 64)
     h    HEADER                 8     !|h<revision><flags><count>|  (BASE 64, fixed prefix)
     q    FONT_ATTRIB            2     !|q<attrib>|
     n    SET_COORD_SIZE         4     !|n<byte_size><res>|
     M    SET_COLOR_MODE         2     !|M<mode><depth>|
     N    SET_BORDER             2     !|N<borders>|
     &    SKEWED_OVAL            10    !|&<cx><cy><rx><ry><skew>|  (was ICON_STYLE)
     .    AFFINE_OVAL            12    !|.<cx><cy><ax><ay><bx><by>|
     J    SET_BASE_MATH          2     !|J<base>|      (was SAVE_ICON)
     D    SET_DRAWING_PALETTE    var   !|D<count><start><bits><rgb..>|  (BASE 64; was FILL_PATTERN_EXT)
     <    POLY_POLYGON         var     (variable-length; was GET_IMAGE_EXT)
     t    POLY_BEZIER_LINE       var   !|t<nsegs><nsteps><pts..>|  (was REGION_TEXT, B8)
     `    AFFINE_CHORD           21    !|`<cx><cy><ax><ay><bx><by><sx><sy><ex><ey><fill>|
     !    COMMENT                var   !|!<text>|   (consumed, no output)
     ( )  GROUP_BEGIN / _END     0     !|(|  !|)|  (no-op markers)

     (Affine names are descriptive RIPlib names recovered from the
      shipping 3.00.04 driver's geometry, D-31. C is the center, A/B
      are conjugate-radius endpoints, S/E are ray points. These are
      not rectangles or polygon vertices. Use |3. for RIPlib stamp slots.)

     |Y requires the last pair even for 1.54 streams, which send 00.
     RIPtel 3.x uses the pair for alignment (§2.7). Standard |w uses
     inclusive cell coordinates. Set tw_use_cells for this behavior in
     RIPlib. The default retains legacy pixel coordinates (§2.34).

LEVEL 1 — Interactive (prefix '1'):

     Cmd  Name                   Args  Format
     ---  --------------------   ----  ---------------------------
     K    KILL_MOUSE             0     !|1K|
     M    MOUSE_REGION           var   !|1M<num><x0><y0><x1><y1><clk><clr><hotkey><res><text>|
     B    BUTTON_STYLE           36    !|1B<wid><hgt>..<res><res>|
     U    BUTTON                 var   !|1U<x0><y0><x1><y1><hotkey><flags><res><text>|
     C    GET_IMAGE              9     !|1C<x0><y0><x1><y1><r>|
     P    PUT_IMAGE              7     !|1P<x><y><mode><res>|
     T    BEGIN_TEXT             10    !|1T<x0><y0><x1><y1><column><article>|
     t    REGION_TEXT            var   !|1t<justify><text>|
     E    END_TEXT               0     !|1E|
     G    SCROLL                 12    !|1G<x0><y0><x1><y1><md><ex><dy>|  (was COPY_REGION)
     I    LOAD_ICON              var   !|1I<x><y><res><mode><clip><stretch><res><filename>|
     W    WRITE_ICON             var   !|1W<res><filename>|
     A    SELECT_ARTICLE         6     !|1A<article><res>|
     w    PLAY_AUDIO             var   !|1w<mode><res><filename>|
     Z    PLAY_MIDI              var   !|1Z<mode><res><filename>|
     i    IMAGE_STYLE            24    !|1i<x0><y0><x1><y1><flags><res>|  (flags:4 res:12)
     c    SET_MOUSE_CURSOR       6     !|1c<cursor><res>|
     g    COPY_BLIT              14    !|1g<sx0><sy0><sx1><sy1><dx><dy><md><r>|
     N    SET_ICON_DIR           var   !|1N<res><path>|
     F    FILE_QUERY             var   !|1F<mode><res><filename>|
     D    DEFINE_VARIABLE        var   !|1D<flags><res><name>=<value>|
     O    FONT_LOAD              var   !|1O<filename>|
     ESC  QUERY                  var   !|1<ESC><mode><target><res><text>|
     Q    QUERY_EXT              var   !|1Q<flags><res><varname>|  (local)
     e    BEGIN_EXTENDED_TEXT    var   !|1e<rect><column><article><flags><highlight><res><words>|
     V    SET_VIEWPORT_EXT       9     !|1V<x0><y0><x1><y1><scale>|
     X    CLIPBOARD_OP           var   !|1X<op>[<params>]|
     R    READ_SCENE             var   !|1R<res><res><filename>|

     |1M has a 17-character prefix at the default coordinate width.
     Send 00 for num, one digit each for clk and clr, then five zeros
     for RIPscrip 1.54. RIPtel 3.x and RIPlib read the first two of
     those five digits as an optional hotkey (0–255). Supply nonempty
     host text. Plain clicks send the decoded text without adding CR.
     Use ^M for an explicit CR. See §3.2 for fields and §3.4 for buttons.

     RIPlib also supports |1N, |1O, |1Q, |1V, |1X and |1Z locally.
     They have no entry in this DLL. |1R is a driver scene request.

LEVEL 2 — Drawing Ports (prefix '2'):

     Cmd  Name                   Args  Format
     ---  --------------------   ----  ---------------------------
     P    DEFINE_PORT            var   !|2P<port><x0><y0>..[<fl>]|
     p    DELETE_PORT            4     !|2p<port><dest><res:2>|
     A    SWITCH_PALETTE         3     !|2A<slot><flags>|
     B    SWITCH_BUTTON_STYLE    3     !|2B<slot><flags>|
     E    SWITCH_ENVIRONMENT     3     !|2E<slot><flags>|
     s    SWITCH_PORT            3     !|2s<port><flags>|
     T    SWITCH_TEXT_WINDOW     3     !|2T<slot><flags>|
     W    PORT_WRITE             13    !|2W<slot><rect><mode><res>|
     Y    SWITCH_STYLE           3     !|2Y<slot><flags>|
     C    PORT_COPY              var   !|2C<src><sx0>..<wm>|
     F    PORT_FLAGS             var   !|2F<port>[<a>][<cm>][<z>]|
     0    SET_VGA_PALETTE        8     !|20<idx><r><g><b>|
     8    GRADIENT_FILL          14    !|28<x><y><w><h><c1><c2><v>|
     6    SCALABLE_TEXT          var   !|26...|
     2    SET_WINDOW             8     !|22<x><y><w><h>|
     3    SCROLLBAR              16    !|23<x><y>..<page>|
     4    MENU                   var   !|24<y><h><bg>...|
     5    DIALOG                 12    !|25<x><y><w><h><tc><bg>|
     R    REFRESH                var   !|2R<res:4><command>|
     ESC  SWITCH_DIRECTORY       var   !|2<ESC><res:4><directory>|
     c    CHORD                  var   !|2c...|

LEVELS 3 AND 9 — Driver entries, default widths

     3D   DELAY                  4     !|3D<delay>|
     3e   Slot 123               2     !|3e<value>|
     9ESC ENTER_BLOCK_MODE       var   !|9<ESC><prefix:8><filename>|
     9D   HOST_COMMAND           var   !|9D<res:4><text>|
     9G   GOTO_URL               var   !|9G<res:8><url>|
     9R   REGISTER_VARIABLE      var   !|9R<prefix:14><name>|
     9U   BEGIN_ENCODED_STREAM   6     !|9U<type:2><size:4>|


---------------------------------------------------------------------
A.2  EGA 16-COLOR DEFAULT PALETTE
---------------------------------------------------------------------

     Index   Name            R      G      B      RGB565
     -----   -----------     ----   ----   ----   ------
     0       Black           0x00   0x00   0x00   0x0000
     1       Blue            0x00   0x00   0xAA   0x0015
     2       Green           0x00   0xAA   0x00   0x0540
     3       Cyan            0x00   0xAA   0xAA   0x0555
     4       Red             0xAA   0x00   0x00   0xA800
     5       Magenta         0xAA   0x00   0xAA   0xA815
     6       Brown           0xAA   0xAA   0x00   0xAAA0
     7       Light Gray      0xAA   0xAA   0xAA   0xAD55
     8       Dark Gray       0x55   0x55   0x55   0x52AA
     9       Light Blue      0x55   0x55   0xFF   0x52BF
     10      Light Green     0x55   0xFF   0x55   0x57EA
     11      Light Cyan      0x55   0xFF   0xFF   0x57FF
     12      Light Red       0xFF   0x55   0x55   0xFAAA
     13      Light Magenta   0xFF   0x55   0xFF   0xFABF
     14      Yellow          0xFF   0xFF   0x55   0xFFEA
     15      White           0xFF   0xFF   0xFF   0xFFFF

Hardware palette mapping (v3.1):
     EGA index N → framebuffer value 240 + N
     Hardware palette[240+N] = RGB565 value from table above


---------------------------------------------------------------------
A.3  EGA 64-COLOR PALETTE ENCODING
---------------------------------------------------------------------

The RIP_SET_PALETTE command uses EGA 64-color indices (0-63).
Each index encodes a 6-bit color with 2 bits per channel:

     Bit layout: r'g'b'RGB
          Bit 5: Red secondary    (2/3 intensity)
          Bit 4: Green secondary
          Bit 3: Blue secondary
          Bit 2: Red primary      (full intensity)
          Bit 1: Green primary
          Bit 0: Blue primary

     Channel = (primary_bit << 1) | secondary_bit
     4 levels: 0x00, 0x55, 0xAA, 0xFF

Conversion to RGB565:

     uint16_t ega64_to_rgb565(uint8_t ega) {
          uint8_t R = ((ega >> 2) & 1) << 1 | ((ega >> 5) & 1);
          uint8_t G = ((ega >> 1) & 1) << 1 | ((ega >> 4) & 1);
          uint8_t B = ((ega >> 0) & 1) << 1 | ((ega >> 3) & 1);
          static const uint8_t lut[4] = {0x00, 0x55, 0xAA, 0xFF};
          uint8_t r8 = lut[R], g8 = lut[G], b8 = lut[B];
          return ((uint16_t)(r8 >> 3) << 11) |
                 ((uint16_t)(g8 >> 2) << 5)  |
                 ((uint16_t)(b8 >> 3));
     }


---------------------------------------------------------------------
A.4  COORDINATE SCALING REFERENCE
---------------------------------------------------------------------

RIPscrip protocol coordinates use the EGA pixel grid (640×350).
The implementation framebuffer may have a different height.

Standard mapping for 640×400 framebuffer:

     scale_y(y)  = (y * 8) / 7           floor (top edges)
     scale_y1(y) = (y * 8 + 6) / 7       ceiling (bottom edges)

The ceiling variant (scale_y1) ensures adjacent rectangles
touch without gaps at their shared edges.

     EGA Y    Card Y (floor)   Card Y (ceil)
     -----    --------------   -------------
     0        0                0
     50       57               58
     100      114              115
     175      200              200
     200      228              229
     250      285              286
     300      342              343
     349      398              399

X coordinates are NOT scaled (640/640 = identity transform).

Radius scaling:
     Circle, arc, and pie radii are Y-scaled using scale_y().
     Ellipse Y-radius is Y-scaled; X-radius is NOT scaled.
     This matches DLL behavior (ripScaleCoordY applied to radii).


---------------------------------------------------------------------
A.5  SESSION LIFECYCLE
---------------------------------------------------------------------

RIPscrip sessions have three lifecycle states:

     rip_init_first() — Boot-time initialization
          Called once at firmware startup.
          Allocates PSRAM arena.
          Parses all 10 BGI stroke fonts from flash.
          Sets EGA default palette at indices 240-255.
          Initializes port 0 (full-screen, permanent and unprotected).
          Seeds $RAND$ LCG from RTC timestamp.

     rip_activate() — Protocol switch-in
          Called when switching TO the RIPscrip protocol
          from another protocol (e.g., VT100).
          Restores saved EGA palette (rip_apply_palette).
          Restores drawing state from rip_state_t.
          Does NOT re-parse fonts (already loaded).

     rip_session_reset() — Disconnect cleanup
          Called when the BBS connection ends.
          Saves current palette (rip_save_palette).
          Clears mouse regions.
          Resets PSRAM arena (frees all cached icons).
          Clears icon file request queue.
          Resets all drawing state to defaults.
          Does NOT free or re-parse fonts.

State diagram:

     BOOT ──→ rip_init_first() ──→ IDLE
                                      │
                    ┌─────────────────┘
                    ↓
     BBS connects → rip_activate() ──→ ACTIVE
                                         │
                    ┌────────────────────┘
                    ↓
     BBS disconnects → rip_session_reset() ──→ IDLE
                                                 │
                    ┌───────────────────────────┘
                    ↓
     New BBS connects → rip_activate() ──→ ACTIVE ...


---------------------------------------------------------------------
A.6  WRITE MODE REFERENCE
---------------------------------------------------------------------

     Mode   Name   Operation         Pixel Result
     ----   ----   ---------         --------------------------------
     0      COPY   dst = src         Source replaces destination
     1      OR     dst = dst | src   Bits are added (brightens)
     2      AND    dst = dst & src   Only common bits kept (masks)
     3      XOR    dst = dst ^ src   Bits toggled (invertible)
     4      NOT    dst = ~dst        Destination inverted (src ignored)

     XOR and NOT are self-inverse:
          XOR twice = original
          NOT twice = original


---------------------------------------------------------------------
A.7  FILL PATTERN REFERENCE
---------------------------------------------------------------------

     ID   Name              Hex Rows (8×8 bitmap, MSB=left)
     --   ---------------   --------------------------------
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
     11   USER_PATTERN      (custom, set via |s command)
     12   EMPTY_FILL        (no fill — background only)

Pattern bit interpretation:
     1 = foreground pixel (draw color)
     0 = background pixel (back color)

Pattern tiling: pattern row = y & 7, pattern bit = 0x80 >> (x & 7)


---------------------------------------------------------------------
A.8  VERSION HISTORY
---------------------------------------------------------------------

     Version   Date          Author
     -------   -----------   ---------
     v1.54     July 1993     TeleGrafix Communications
     v2.0      ~1995-1996    TeleGrafix Communications
     v3.0      Oct 1997      TeleGrafix Communications (DLL only)
     v3.1      March 2026    SimVU (Brad Hawthorne) / RIPlib
     v3.2      May 2026      SimVU (Brad Hawthorne) / RIPlib

v1.54: Original specification. 35 Level 0 + 17 Level 1 commands.
       MegaNum encoding, EGA 640×350, 16-color palette, BGI fonts.

v2.0:  Drawing Ports (36 slots), extended commands (rounded rect,
       scroll, poly-bezier, bounded text, widgets), VGA 256-color
       palette, extended text windows and font styles.

v3.0:  DLL-based implementation (RIPSCRIP.DLL, 592KB PE32).
       Added font justification, gradient fill, scalable text,
       menu/dialog/scrollbar widgets, host refresh, chord drawing.
       Never formally published as a specification.

v3.1:  RIPlib extensions and renderer changes. Directions 2 and 3
       advance downward with counterclockwise and clockwise stroke
       glyphs respectively. Direction 1 retains the 1.54 bottom-to-top
       convention. RIPtel rejects directions 2 and 3. See §A2G.2.
       Renderer changes include font attributes, fill patterns, FPU
       curves/trig, scanline pie fill, patterned flood fill, palette
       index correction (240-255) and port alpha/compositing/zorder.

v3.2:  Drawing state push/pop, layout and time variables, color
       aliases, an optional debug directive and radial gradients.
       The wire ID RIPSCRIP032001 is independent of the library
       version. See §A2G.8–13 in 06a-v32-extensions.md.


=====================================================================
==                    END OF SEGMENT 10                             ==
==                       Appendices                                 ==
=====================================================================


=====================================================================
==                                                                  ==
==     RIPscrip Graphics Protocol Reference through v3.2            ==
==     See segments 11–14 for driver evidence and deviations        ==
==                                                                  ==
==     (c) 1993-1997 TeleGrafix Communications, Inc.                ==
==     (c) 2026 SimVU (Brad Hawthorne) — v3.1 / v3.2 Extensions     ==
==                                                                  ==
==     RIPlib: https://github.com/BradHawthorne/riplib              ==
==                                                                  ==
=====================================================================
