
=====================================================================
==       SEGMENT 3: LEVEL 1 INTERACTIVE COMMANDS                   ==
=====================================================================

Level 1 commands handle interactive elements: mouse regions,
buttons, clipboard operations, icons, text blocks, file queries,
and variable definitions. They are prefixed with '1' after the
'|' delimiter.

     Format: !|1<cmd><parameters>|


---------------------------------------------------------------------
3.1  RIP_KILL_MOUSE — Clear All Mouse Regions
---------------------------------------------------------------------

     Function:     Kill All Mouse Fields
     Command:      |1K
     Arguments:    (none)
     Format:       !|1K|

Clears all registered mouse regions and buttons. Typically sent
before drawing a new screen with fresh interactive elements.


---------------------------------------------------------------------
3.2  RIP_MOUSE — Define Mouse Region
---------------------------------------------------------------------

     Function:     Define Mouse Region
     Command:      |1M
     Arguments:    num:2 x0:XY y0:XY x1:XY y1:XY clk:1 clr:1 hotkey:2 res:3 text
     Format:       !|1M<num><x0><y0><x1><y1><clk><clr><hotkey><res><text>|
     Example:      !|1M000A0A1E0U1000000SELECT 1^M|

Defines a rectangular mouse-clickable region on screen.

Slot 101 records

     mega2, XY, XY, XY, XY, mega1, mega1, mega2, mega3

and the handler (RVA 0x00CEF8) loads those arguments separately.
RIPscrip 1.54 reserves the five digits after clk and clr. The RIPtel
3.x DLL reads the first two as an optional hotkey. Send five zeroes
for 1.54 compatibility. RIPtel and RIPlib reject an empty host
command or a hotkey above 255. RIPlib exposes the hotkey and provides
an optional selection API for the embedding application.
For example, !|1M000A0A1E0U102G000GO| stores X (2G, decimal 88)
and a mouse click sends GO. See §12 D-15.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     num         2       00        Obsolete region number
     x0,y0       XY      coords    Top-left corner
     x1,y1       XY      coords    Bottom-right corner
     clk         1       0-1       RIPscrip 1.54 inversion (3.x below)
     clr         1       0-1       Reset the scene after dispatch
     hotkey      2       0-255     Optional in RIPtel 3.x, 00 for 1.54
     res         3       0         Reserved
     text        var     ASCII     Nonempty host command at offset 17
                                   (RIPlib stores up to 127 bytes)

RIPlib rejects a |1M field or |1U button if its host command
exceeds 127 bytes or contains a raw NUL. This check precedes
drawing and registration. For buttons the limit applies to the
third segment. The automatic CR on a button click is separate.

RIPlib scans the newest field first. Plain fields stay active across
clicks. The terminal returns the host text exactly, with no automatic
carriage return. For example, S sends one byte and S^M sends two.
Caret and grave-accent prefixes encode control letters and the ASCII
range [ through _. Repeating a prefix escapes it. Each activation
decodes the original text afresh. This is the control-character subset
of the DLL's host-command language.

RIPtel's ordinary field handler (RVA 0x02C87C) calls InvertRect on
press and release when the low bit of clk selects inversion. RIPlib's
completed-click API exposes that bit as RIP_MF_INVERT for the client
to draw while pressed. A nonzero clr requests the environment reset
after dispatch (DLL RVAs 0x02C3DF and 0x016220). RIPlib applies its
graphics and window reset without moving an external console cursor.

RIPtel 3.x keyboard handling (|1M and |1U)

With hotkeys enabled, the driver searches the shared region table
newest first (RVAs 0x50DF → 0x50F5 → 0x556F). It uppercases incoming
ASCII letters and compares the result with the byte stored at +0x2B.
Store X to match X or x. A stored lowercase x matches neither.
A stored 255 matches any key (0x55C6), so a newer wildcard can win
over an older explicit match.

For |1M clk and |1U flags alike, wire mask 2 also matches Enter and
mask 4 matches Escape. The driver tests internal masks 0x20 and 0x40
at 0x55CB–0x55DF. These aliases can coexist with an explicit hotkey.
For example, |1M clk=3 selects inversion and Enter.

The path through 0x5116 → 0x2C424 passes the field's text or the
button's third segment to the command processor at 0x4AB3E. The tests
in scripts/dll-mouse-field-fixtures.py stop at that boundary. They
do not establish what bytes reach the network.

RIPlib keyboard selection

The host opts in by calling rip_field_key_state(s, key, reverse_tab)
for a local key after handling its own shortcuts. The result contains
a kind and an index into s->mouse_regions. Read the entry before a
parser or input event can change the table.

     RIP_FIELD_KEY_PASS       Process the key normally (index -1).
     RIP_FIELD_KEY_FOCUS      Highlight the indicated field locally.
     RIP_FIELD_KEY_ACTIVATE   Inspect text and text_len for that field.

ACTIVATE identifies the entry containing the raw field command or
third button segment, which may be empty. Respect text_len because
the bytes need no terminating NUL. For example, GO^M still includes
the caret and M. The host decides how to interpret them. Selection
does not transmit, invoke callbacks, draw, fire pointer queries, or
perform click actions. A zero input byte passes through. Valid keys
use the driver's lookup above. The keyboard aliases are stored in
key_aliases separately from the local button flags.

RIPscrip 2.A4 §§5.8.8–9 and §§5.8.16–17 document independent
$HKEYOFF$ / $HKEYON$ and $TABOFF$ / $TABON$ controls. Both start
enabled for a new RIPlib session. $TABOFF$ clears s->field_focus
and passes Tab through even with a wildcard. $HKEYOFF$ leaves Tab
and focused Return usable. These operations produce no text.

RIPlib cycles live fields in registration order, wrapping in both
directions. Offer Tab (9) with reverse_tab true for Shift+Tab.
Return (13) prefers a focused field over hotkeys. These ordering
and priority choices are local policy. A removed or retired field
loses focus. Surviving fields keep focus through |1k compaction.
|* clears focus while retaining session policies. A disconnect via
rip_session_reset restores their defaults.

Optional Tab order experiment

Leave s->field_order_enabled false for normal RIPscrip and send 000
in the final three reserved digits of |1M. Only after independent
agreement with the sender may a host enable this flag before parsing
fields. Positive three-digit priorities then sort lowest first.
Registration order breaks ties and orders the trailing group of
000 fields and |1U buttons. Reverse Tab traverses the same sequence
backward. This experiment adds no handshake and claims no RIPtel
support. No stream command enables it. rip_session_reset disables it.

RIPlib button behavior (|1U):
     1. If MF_TOGGLE: XOR-invert region visually, toggle active
     2. If MF_SEND_CHAR and hotkey != 0: send hotkey + CR
     3. Default: send text string + CR to BBS
     4. First matching region wins (newest first)
     5. One-shot: region deactivates after click (unless toggle)

RIPlib maps the following |1U wire bits into its own flag byte.
RADIO and TOGGLE are local button behaviors. Do not infer the
RIPtel keyboard behavior from RIPlib's internal flag names.

     RIPlib interpretation of RIP_BUTTON flags (§3.4):

     Bit   Selects
     ---   ---------------------------------------
     0     MF_SEND_CHAR — send hotkey char, not text
     1     MF_RADIO     — radio-button group behaviour
     2     MF_TOGGLE    — toggle state on each click

     rip_mouse_region_t.flags (internal byte):

     Value   Name            Set by
     -----   -----------     ---------------------------
     0x01    MF_INVERT       |1M clk bit 0
     0x02    MF_HAS_LABEL    label present
     0x04    MF_ACTIVE       always set on registration
     0x08    MF_SEND_CHAR    |1U flags bit 0
     0x10    MF_RESET        |1M clr
     0x20    MF_RADIO        |1U flags bit 1
     0x40    MF_TOGGLE       |1U flags bit 2
     0x80    MF_PLAIN        |1M field (RIPlib only)


---------------------------------------------------------------------
3.3  RIP_BUTTON_STYLE — Define Button Style
---------------------------------------------------------------------

     Function:     Define Button Style
     Command:      |1B
     Arguments:    wid:XY hgt:XY orient:2 flags:4 bevsize:2
                   dfore:2 dback:2 bright:2 dark:2 surface:2
                   grp_no:2 flags2:2 uline:2 corner:2 res:1 res:5
     Format:       !|1B<36 chars of params>|

Defines the visual style for subsequent RIP_BUTTON commands.

The payload is THIRTY-SIX characters, not thirty: thirty carry
meaning and a further six are reserved.  Dispatch slot 87 records
sixteen fields totalling 36, and RIPlib gates on `len >= 36`.  The
reserved tail is two fields in the record - mega1 then mega5 - which
this table previously merged into a single res:6.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     wid         2       1-639     Button width
     hgt         2       1-349     Button height
     orient      2       0-4       Orientation (0=horizontal)
     flags       4       0-65535   Style flags (16-bit)
     bevsize     2       0-10      Bevel depth in pixels
     dfore       2       0-15      Label foreground color
     dback       2       0-15      Label background color
     bright      2       0-15      Highlight color (top/left)
     dark        2       0-15      Shadow color (bottom/right)
     surface     2       0-15      Surface fill color
     grp_no      2       0-35      Radio button group number
     flags2      2       0-1295    Extended flags
     uline       2       0-15      Underline color
     corner      2       0-15      Corner color
     res         1       0         Reserved (record field 15)
     res         5       0         Reserved (record field 16)

Style flags (in flags parameter):

     Bit    Value    Name                 Description
     ---    ------   ----------------     ---------------------------
     0      0x0001   BSF_CLIPBOARD_PORT   Uses clipboard port
     7      0x0080   BSF_ICON_BUTTON      Button displays icon
     8      0x0100   BSF_PLAIN_BUTTON     Plain rectangular style
     10     0x0400   BSF_OFFSCREEN_OK     Allowed in offscreen ports
     14     0x4000   BSF_PROTECTED        Style slot is locked


---------------------------------------------------------------------
3.4  RIP_BUTTON — Create Button Instance
---------------------------------------------------------------------

     Function:     Create Button (draw + register mouse region)
     Command:      |1U
     Arguments:    x0:XY y0:XY x1:XY y1:XY hotkey:2 flags:1 res:1 text
     Format:       !|1U<x0><y0><x1><y1><hotkey><flags><res><text>|

Creates a visual button at the specified position using the
current button style, and registers a mouse region for click
handling.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x0,y0       XY      coords    Top-left corner (y0 scale_y)
     x1,y1       XY      coords    Bottom-right (y1 scale_y1)
     hotkey      2       0-255     ASCII key equivalent
     flags       1       0-15      Region flags (see §3.2)
     res         1       0         Reserved
     text        var     ASCII     icon<>label<>host_command

Slot 107 records XY, XY, XY, XY, mega2, mega1, mega1. RIPlib rejects
a hotkey above 255 before drawing to avoid an accidental wildcard.
MF_SEND_CHAR can substitute the button hotkey for its click payload.
MF_SEND_CHAR, MF_RADIO and MF_TOGGLE apply only to RIPlib buttons.
See §3.2 for the shared RIPtel 3.x keyboard path and the different
interpretations of flags 2 and 4. See also §12 D-15.

Text segmentation: a lone segment with no '<>' is the LABEL only and
does not become the host command.  A button whose host command is empty
still registers a clickable region — every |1U in the shipped corpus is
of that shape ("<>Clear<>") — and simply sends nothing when clicked.

Button rendering:
     1. Parse the segments and validate the hotkey and host command
     2. Fill surface with button style surface color
     3. Draw highlight bevel (top + left edges)
     4. Draw shadow bevel (bottom + right edges)
     5. Draw icon if found (centered, or top-half if label present)
     6. Draw label centered on button face
     7. Register mouse region with host command

Text format (3 segments separated by '<>'):

     icon_name<>display_label<>host_command

     If 2 segments: icon<>label (no host command)
     If 1 segment:  label only (no host command)


---------------------------------------------------------------------
3.5  RIP_GET_IMAGE — Copy Screen Region to Clipboard
---------------------------------------------------------------------

     Function:     Copy Screen Region to Clipboard
     Command:      |1C
     Arguments:    x0:2 y0:2 x1:2 y1:2 res:1
     Format:       !|1C<x0><y0><x1><y1><res>|

Copies pixels from the screen rectangle to the internal clipboard
buffer. The clipboard stores raw 8bpp pixel data in PSRAM.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x0,y0       2,2     coords    Top-left (y0 scale_y)
     x1,y1       2,2     coords    Bottom-right (y1 scale_y1)
     res         1       0         Reserved


---------------------------------------------------------------------
3.6  RIP_PUT_IMAGE — Paste Clipboard to Screen
---------------------------------------------------------------------

     Function:     Paste Clipboard to Screen
     Command:      |1P
     Arguments:    x:XY y:XY mode:2 res:1
     Format:       !|1P<x><y><mode><res>|

Pastes the clipboard buffer to screen position (x,y).

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x,y         XY,XY   coords    Destination position
     mode        2       0-4       Write mode for paste
     res         1       0-4       Trailing selector, normally 0

     Slot 102 checks the trailing digit independently at 0xD374.
     It passes mode to the blitter at 0xD3B7. RIPlib requires all
     seven characters and skips the paste if the last digit exceeds
     4, even for a valid mode. The separate lowercase |1p (slot 103)
     takes one mega4.


---------------------------------------------------------------------
3.6.1  Optional RIPlib clipboard slots

For ordinary streams use selector 0 for both capture and paste.
When the host and sender agree beforehand, the host may set
s->clipboard_slots_enabled = true. The trailing digit then selects
the same slot on |1C and |1P. Slot 0 is the normal clipboard. Slots
1 through 4 are independent of the normal clipboard and of |3J.
Larger selectors are refused in this mode. Empty slots draw nothing.
Additional captures grow on demand in the session arena, retaining
the old image on allocation failure. |* clears images and keeps the
backing storage. rip_session_reset reclaims it and disables the mode.

---------------------------------------------------------------------

3.7  RIP_BEGIN_TEXT — Begin Text Block Region
---------------------------------------------------------------------

     Function:     Begin Text Block
     Command:      |1T
     Arguments:    x0:XY y0:XY x1:XY y1:XY column:1 article:1
     Format:       !|1T<x0><y0><x1><y1><column><article>|

Defines a rectangular region for flowing text. Subsequent
RIP_REGION_TEXT commands (|1t) render text lines within this
region, advancing the cursor downward after each line.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x0,y0       XY,XY   coords    Top-left of text region
     x1,y1       XY,XY   coords    Bottom-right
     column      1       0-35      Column index
     article     1       0-35      Article index

Slot 105 records two separate one-digit indices. The driver checks
column at 0xA56D and article at 0xA589, each against 36. NEWS.RIP
selects article 1 with |1A010000 and then uses |1T tails 01, 11, 21
and 31 for columns 0 through 3 of that article.

RIPlib requires the ten-character prefix at the default coordinate
width and exposes both indices as text_block.column and
text_block.article. Both |1T and |1e order the corners, define a
column and select its article (RIPtel 0xA5A5, 0xA7F5, 0x3BE44).
There are 36 column slots shared by all articles. Redefining a
slot replaces its rectangle and owner. A definition restarts its
article at the lowest matching column number. Lines advance to
the next matching slot in ascending order (0x3BA81) when a full
16-pixel row no longer fits. Unrelated slots are skipped. No line
is drawn after the last matching slot fills.

RIPlib allocates one column table from the session arena on the
first valid definition. If allocation fails the definition is
ignored. |* clears definitions and reuses the allocation. Session
reset releases it with the rest of the arena.


---------------------------------------------------------------------
3.8  RIP_REGION_TEXT — Text Line in Block
---------------------------------------------------------------------

     Function:     Render One Line of Text in Block
     Command:      |1t     (lowercase, Level 1 context)
     Arguments:    justify:1 text
     Format:       !|1t<justify><text>|

Renders a line of text within the active text block region.
Advances the Y cursor by one line height (16px for bitmap font).

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     justify     1       0-1       0=left, 1=request justification
     text        var     ASCII     Text to render

RIPtel tests the selector at 0x3C033. Both modes accept pre-wrapped
input. RIPlib trims trailing whitespace, uses its 8 by 16 bitmap
font and clips to the intersection of the column and the viewport.
Selector 1 distributes the difference between inclusive column
width and text width across groups of spaces. RIPtel uses cumulative
8.8 fixed-point offsets (0x3B668 and 0x3B9B5). A leading space or
fewer than two words leaves the line left-aligned.

RIPtel and RIPlib's default profile reject selectors above 1
without expanding the line or advancing the cursor. After agreement
with the sender, an RIPlib host can set text_alignment_enabled to
true on this session. This enables experimental selector 2 (center)
and 3 (right). An overwide line starts at the left edge. |* preserves
the opt-in and rip_session_reset disables it. The library does not
advertise or negotiate this feature. Use positioned text on legacy
clients.


---------------------------------------------------------------------
3.9  RIP_END_TEXT — End Text Block
---------------------------------------------------------------------

     Function:     End Text Block
     Command:      |1E
     Arguments:    (none)
     Format:       !|1E|

Deactivates the current text block region.


---------------------------------------------------------------------
3.10  RIP_Scroll — Scroll a Region Vertically
---------------------------------------------------------------------

     Function:     Move a Screen Region Vertically
     Command:      |1G
     Arguments:    x0:XY y0:XY x1:XY y1:XY mode:1 excl:1 dest_y:XY
     Format:       !|1G<x0><y0><x1><y1><mode><excl><dest_y>|

CORRECTED from RIP_COPY_REGION. The former assignment of that name to
comma was also wrong: '|,' is an affine elliptical arc (§4.5, D-31).

The handler (RVA 0x00D7E0) names itself RIP_Scroll in its own
diagnostics, and the export table already listed RIP_Scroll as
present and distinct from RIP_CopyBlit.  Its move is

     OffsetRect(&rect, 0, dest_y - y0)

with dx a hardcoded zero: the region moves vertically only, and
there is no destination X field.  That is why the record carries
one trailing coordinate rather than two, and why the twelve
characters here are not the fourteen previously documented.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x0,y0       XY      coords    Region top-left
     x1,y1       XY      coords    Region bottom-right
     mode        1       0-6       0 = plain move; 1-6 additionally
                                   run a post-scroll effect
     excl        1       0-1       0 = edges inclusive, non-zero =
                                   exclusive
     dest_y      XY      coords    Destination Y (scale_y)

The copy order flips on dest_y >= y0 so overlapping moves do not
smear.  A dest_y equal to y0 is a no-op ("Nothing to do"), and a
mode above 6 is rejected ("Invalid mode parameter").

RIPlib clips the |1G and |1g destinations to the active graphics
viewport, advancing the source by the same amount. An empty port
cannot paint through either command.

D-33 implements the exposed-source fills. The move always uses COPY,
independently of the current drawing write mode. Mode 0 leaves the source;
1 fills the exposed area with foreground, 2 background, 3 fill color,
4 current fill brush, 5 black, and 6 a source-edge sample taken before
the move. Overlap with the destination is excluded. CopyBlit |1g uses
the same rules for modes 0..5; its mode digit is not a raster operation.


---------------------------------------------------------------------
3.11  RIP_LOAD_ICON — Load and Display Icon
---------------------------------------------------------------------

     Function:     Load Icon from Cache/Flash
     Command:      |1I
     Arguments:    x:XY y:XY res:1 mode:1 clipboard:1 stretch:1 res:1 filename
     Format:       !|1I<x><y><res><mode><clip><stretch><res><filename>|
     Example:      !|1I0A0F01000MYICON|

Looks up an icon by filename and displays it at (x,y).

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     x,y         XY,XY   coords    Display position
     res         1       0         Set to zero for direct lookup
     mode        1       0-4       Image write mode (1 = XOR above)
     clipboard   1       0-1       Capture after drawing
     stretch     1       0-1       Scale to device resolution
     res         1       0         Unused by this handler
     filename    var     ASCII     Icon name, optionally with extension

Dispatch slot 97 uses two coordinates followed by five single digits.
At the default coordinate width the filename begins at offset 9.
The driver uses args[2] on a macro-return path. RIPlib looks up the
asset directly. The mode is args[3] at offset 5. The former two-digit
interpretation matched only when the preceding digit was zero.
Stretch above 1 cancels the operation. See §12 D-35 and D-40.

Lookup checks the runtime cache before the embedded BMP and ICN tables.
A miss requests the asset and draws a placeholder. See §9.2 and §9.9.


---------------------------------------------------------------------
3.12  RIP_WRITE_ICON — Write Icon to Storage
---------------------------------------------------------------------

     Function:     Write Icon to Runtime Cache
     Command:      |1W
     Arguments:    res:1 filename
     Format:       !|1W<res><filename>|

Stores the current image clipboard in RIPlib's runtime icon
cache under the given filename. Subsequent RIP_LOAD_ICON (|1I)
commands resolve the cached icon before requesting a host-side
file transfer. On embedded targets this is an in-memory cache,
not a persistent filesystem write.

     Note: dispatch slot 108 records a single mega1, so the fixed
     prefix is ONE character and the name starts at offset 1 - it is
     not an optional two-digit field.  RIPlib used to take the whole
     payload as the name and strip a leading "00" if it saw one, a
     heuristic that strips two where the record says one and strips
     nothing when the reserved digit is not '0'.  No corpus scene
     sends '|1W'.  See D-25.


---------------------------------------------------------------------
3.13  RIP_SELECT_ARTICLE — Select Article
---------------------------------------------------------------------

     Function:     Select Article
     Command:      |1A
     Arguments:    article:2 res:4
     Format:       !|1A<article><res>|
     Example:      !|1A010000|      article=1

Selects the current article. Slot 86 (RVA 0xDC58) reads the first
argument and reports "Invalid article number" for indices above 35.
The record requires six characters, including four reserved digits.
NEWS.RIP selects article 1 before defining its columns with |1T (§3.7).

RIPlib records a valid index in selected_article and resumes that
article's current column and line. A selection with no available
column disables region text until a usable selection or definition.
No selection sends a reply. Audio requests use |1w (§3.21).
RIPlib does not buffer whole documents or replay overflow pages.


---------------------------------------------------------------------
3.14  RIP_PLAY_MIDI — Play MIDI File
---------------------------------------------------------------------

     Function:     Play MIDI
     Command:      |1Z
     Arguments:    mode:2 res:2 filename
     Format:       !|1Z<mode><res><filename>|

Requests MIDI playback. A registered service handler receives
RIP_SERVICE_MIDI. Without one, the legacy TX FIFO carries the
sound marker. The host supplies playback.


---------------------------------------------------------------------
3.15  RIP_IMAGE_STYLE — Set Icon Display Mode
---------------------------------------------------------------------

     Function:     Set Icon/Image Display Mode
     Command:      |1i     (lowercase)
     Arguments:    x0:XY y0:XY x1:XY y1:XY flags:4 res:12
     Format:       !|1i<x0><y0><x1><y1><flags><res>|

Sets the image presentation rectangle and flags. Slot 98 (RVA
0xC39A) records 24 characters at the default coordinate width.
RIPlib requires the entire record, stores the rectangle and low
byte of flags, and ignores the twelve reserved digits. See §12 D-16.


---------------------------------------------------------------------
3.16  RIP_SET_ICON_DIR — Set Icon Search Directory
---------------------------------------------------------------------

     Function:     Set Icon Directory
     Command:      |1N
     Arguments:    res:2 path
     Format:       !|1N<res><path>|

Sets the search directory for icon file lookups. Stored as a
prefix for filename resolution.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     res         2       0         Reserved
     path        var     ASCII     Directory path (max 63 chars)

     Note: '|1N' has NO dispatch entry - it is RIPlib-original.  The
     driver's only 'N' is at slot 48, which is LEVEL 0 '|N'
     RIP_SetBorder (see 04-extended-commands.md 4.22); it takes one
     mega2 and has nothing to do with icon paths.  The res:2 prefix
     documented above is RIPlib's own convention, not a record being
     conformed to.  See 14-divergence-register.md 14.3.9.

     RIPlib filters the wire-supplied path before storing it -
     directories are allowed, but '..', control characters, '\' and
     ':' are rejected.  A consumer that opens the path must still
     treat it as untrusted.  See C-013 / ADR-0003.


---------------------------------------------------------------------
3.17  RIP_FILE_QUERY — Query File Existence
---------------------------------------------------------------------

     Function:     Query File on Client
     Command:      |1F
     Arguments:    mode:2 res:4 filename
     Format:       !|1F<mode><res><filename>|
     Example:      !|1F000000MYFONT.CHR|

Queries whether a file exists on the client. The client responds
via the TX queue with the result.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     mode        2       0-3       Query type
     res         4       0         Reserved
     filename    var     ASCII     File to check

Mode values:
     0: Check if file exists
     1: Check if file exists and return size
     2: Request file transfer (initiates Zmodem)


---------------------------------------------------------------------
3.18  RIP_DEFINE — Define Text Variable
---------------------------------------------------------------------

     Function:     Define Application Variable
     Command:      |1D
     Arguments:    flags:3 res:2 text
     Format:       !|1D<flags><res><name>=<value>|
     Example:      !|1D00000MYVAR=Hello World|

Defines a text variable that can be expanded in subsequent
text commands via $MYVAR$ syntax. Stored in the application
variable table (APP0-APP9 for indexed access).

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     flags       3       0-46655   Definition flags
     res         2       0         Reserved
     text        var     ASCII     name[,width]:?prompt?[default]

     Note: dispatch slot 96 records mega3 + mega2, so FIVE fixed
     characters precede the text and the variable name starts at
     offset 5.  The record types only the numeric array; the trailing
     string is passed out of band, which is why the record's fixed
     total is exactly the string's offset.


---------------------------------------------------------------------
3.19  RIP_FONT_LOAD — Load Font File
---------------------------------------------------------------------

     Function:     Load Font
     Command:      |1O
     Arguments:    filename (free-form text)
     Format:       !|1O<filename>|
     Example:      !|1OMYFONT.CHR|

Requests loading of a BGI CHR or RFF font file. If the filename
matches one of RIPlib's built-in BGI fonts, that font becomes the
current font. Otherwise the filename is queued as a host-side file
request so an embedding application can provide a custom font.

     Note: '|1O' has NO dispatch entry in RIPSCRIP.DLL - the driver's
     26 Level 1 slots do not include the letter 'O'.  There is
     therefore no record to conform to and no reserved prefix; RIPlib
     reads the whole payload as the filename, tolerating a leading
     "00" if one is present.  See 14-divergence-register.md 14.3.9.


---------------------------------------------------------------------
3.20  RIP_QUERY_EXT — Extended Query
---------------------------------------------------------------------

     Function:     Extended Query Command
     Command:      |1Q
     Arguments:    flags:3 res:2 varname
     Format:       !|1Q<flags><res><varname>|

This is a RIPlib compatibility extension for application and user
variables. The five-character prefix is skipped. There is no |1Q
entry in the pinned DLL. For the native four-character query use
the following opcode.

3.20.1  RIP_QUERY — Driver query and resident requests

     Command:      |1<ESC>   (ESC is the single byte 1B hex)
     Arguments:    mode:1 target:1 res:2 text

Mode zero expands the text now. A loopback example with the 1B byte
represented symbolically is !|1<ESC>0000$WORLD$^M|. The default
world is 640:350. A trailing ^M requests Return. Telnet framing can
encode the resulting CR differently from the raw parser callback.
Modes 1 and 2 store deferred requests. Modes 3 and 4 select port and
text-window slots. Modes 5 and 6 track field entry and exit. $OFF$
clears a stored request. Deletion and renumbering of mouse fields
invalidate or remap the hover index so a new field can receive an
entry event at a reused slot. See §7 for lookup and host boundaries.

---------------------------------------------------------------------

3.21  RIP_PlayAudio — Play an Audio File
---------------------------------------------------------------------

     Function:     Play Audio
     Command:      |1w     (lowercase)
     Arguments:    mode:1 res:3 filename
     Format:       !|1w<mode><res><filename>|
     Example:      !|1w0000CHIME.WAV|

Requests playback of an audio file. A registered service handler
receives RIP_SERVICE_AUDIO and a borrowed byte span up to 64 bytes.
Without a handler, the TX FIFO carries CMD_PLAY_SOUND and a
NUL-terminated name. The host is responsible for playback and for
checking any filename before use.

     Parameter   Width   Range     Description
     ---------   -----   -------   -----------
     mode        1       0-35      Playback mode
     res         3       0         Reserved
     filename    var     ASCII     File to play, or the literal $OFF$

     The literal string `$OFF$` in place of a filename STOPS playback
     rather than naming a file.  Slot 109's handler (RVA `0x00D24E`)
     compares the string tail against `$OFF$` before doing anything
     else with it.  RIPlib forwards that as an empty name, which is
     this library's spelling of "stop".

     This section did not exist until 2026-08-14, and the command was
     a bare `break` in the parser, because the audio path had been
     attached to `|1A` — which is article selection (§3.13).  The two
     were swapped.  Slot 109 is the one that pushes the name string
     `RIP_PlayAudio` on its error path, and this driver imports
     `sndPlaySoundA` and `PlaySoundA` from WINMM.  No corpus scene
     sends `|1w`.  See 14-divergence-register.md §14.5.


---------------------------------------------------------------------
3.22  RIP_SET_MOUSE_CURSOR — Select Mouse Cursor
---------------------------------------------------------------------

     Function:     Set Mouse Cursor
     Command:      |1c     (lowercase)
     Arguments:    cursor:2 res:4
     Format:       !|1c<cursor><res>|
     Example:      !|1c090000|

The fixed record is six characters. RIPtel checks the full cursor
number at 0xDCDF. RIPlib rejects truncated records, cursor numbers
outside 0–9 and changes to protected environments. It stores a
valid selection in mouse_cursor_id for the embedding application
to draw.

---------------------------------------------------------------------
3.23  RIP_BeginExtendedText — Extended text block
---------------------------------------------------------------------

     Command:      |1e
     Arguments:    x0:XY y0:XY x1:XY y1:XY column:1 article:1
                   flags:4 highlight:2 res:8 search_words
     Example:      !|1e3W7DGRMD0100010000000000|

The 24-character default prefix occurs in DRAGON.RIP. Slot 93
checks column 0..35, article 1..35 and flags 0..3 at DLL RVAs
0xA660 through 0xA687. Mask 2 enables search highlighting. Only
then does 0xA6FD require a highlight color no greater than 255.
With mask 2, supply one to eight whitespace-separated search terms.
RIPtel 0xA71D..0xA8D6 retains the first eight terms and rejects
a retained term over 16 bytes. An empty list is invalid. RIPlib
keeps the previous definition on rejection and maps highlight
colors through the same low four palette bits as bitmap text.
Mask 1 is accepted without implementing article paging.

Matching uses a complete drawing run, ignoring ASCII case. A
left-aligned line is a single run. With justification the first
word is a run and each later run includes the preceding spaces.
For example, the search terms red and z highlight Red in the
justified line "Red x z". The final run " z" contains a leading
space, so it does not match z. This behavior was checked at the
driver drawing callback (0x3AD73, 0x3B471). Reproduce the synthetic
8 by 16 measurements, column walk and search-list checks with

     python scripts/dll-article-fixtures.py <path-to-Ripscrip.dll>

This fixture uses pefile and Unicorn. It checks the driver's run
positions and color decisions, not the original font rasterizer.

=====================================================================
==                    END OF SEGMENT 3                              ==
==           Level 1 Interactive Commands                           ==
=====================================================================

Next: Segment 4 — Extended Commands (v2.0+)
