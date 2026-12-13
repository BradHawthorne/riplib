
             ------------------------------------------
              RIPscrip Graphics Protocol Specification
                    "Remote Imaging Protocol"

             Reference through RIPscrip 3.2

                    Copyright (c) 1993-1997
                TeleGrafix Communications, Inc.

                    v3.1 / v3.2 Extensions (c) 2026
                    SimVU (Brad Hawthorne)

                     Protocol ID:   RIPSCRIP032001
                     Library:       RIPlib v3.0.0

                     December 2026
             ------------------------------------------


=====================================================================
==           SEGMENT 1: WIRE FORMAT & ENCODING                     ==
=====================================================================

This segment documents the byte-level wire format of the RIPscrip
protocol: how commands are framed, how parameters are encoded, and
how the client detects and enters RIPscrip mode.


---------------------------------------------------------------------
1.1  PROTOCOL OVERVIEW
---------------------------------------------------------------------

RIPscrip (Remote Imaging Protocol script) is a terminal graphics
protocol designed for BBS (Bulletin Board System) communication.
A remote BBS host sends RIPscrip commands embedded in the terminal
data stream. The client parses these commands and renders vector
graphics, text, and interactive UI elements locally.

The protocol operates as an in-band signaling layer on top of any
byte-oriented serial or TCP connection. RIPscrip commands coexist
with ANSI/VT100 text — the client switches between text rendering
and RIPscrip command parsing based on trigger sequences.

Protocol versions:

     Version   Year   Protocol ID         Notes
     -------   ----   ------------------  --------------------------
     v1.54     1993   RIPSCRIP015400      Original specification
     v2.0      1995   RIPSCRIP020000      Drawing Ports, extended cmds
     v3.0      1997   RIPSCRIP030001      DLL-based, never published
     v3.1      2026   RIPSCRIP031001      §A2G.1-7 (RIPlib)
     v3.2      2026   RIPSCRIP032001      §A2G.8-13 (QoL refinements)


---------------------------------------------------------------------
1.2  COMMAND FRAME FORMAT
---------------------------------------------------------------------

Every RIPscrip command begins with a trigger byte and ends with a
frame terminator. The general format is:

     !|<level><cmd><parameters>|

Where:
     !       Command trigger (0x21, ASCII exclamation mark)
     |       Frame delimiter (0x7C, ASCII pipe)
     level   Routing prefix (see §1.3)
     cmd     Single ASCII character identifying the command
     params  Zero or more MegaNum-encoded values (see §1.5)
     |       Frame terminator (0x7C)

Example — draw a line from (100,50) to (200,150):

     Wire:     !  |  L  2  S  1  E  5  K  4  6  |
     Hex:      21 7C 4C 32 53 31 45 35 4B 34 36 7C
     Decoded:  !  |  L  x0=100  y0=50  x1=200  y1=150  |

The leading '!' must appear at a line boundary (after CR, LF, FF,
or at the start of the data stream). This prevents false triggers
from '!' characters in normal text.

Multiple commands may be chained within a single frame:

     !|cmd1|cmd2|cmd3|

The parser processes each '|'-terminated segment as a separate
command. The leading '!' applies to the entire chain.


---------------------------------------------------------------------
1.3  LEVEL ROUTING
---------------------------------------------------------------------

Commands are organized into levels. The first character(s) after
'|' determine the routing:

     Prefix    Level   Description
     ------    -----   -----------
     (none)    0       Core drawing commands (v1.54)
     1         1       Interactive commands (v1.54)
     2         2       Drawing Port system (v2.0+)
     3         3       Delay (|3D) and |3e
     9         9       Host services (|9ESC, |9D, |9G, |9R, |9U)

The prefix is a literal byte in the dispatch table. In particular,
|3D and |9D perform different operations. RIPlib retains four legacy
level-3 aliases for service commands besides its local extensions.
Use level 9 for the shipping service keys. See §13 slots 122–128.

Level 0 commands have NO prefix — the command letter immediately
follows the '|' delimiter:

     !|L2S1E5K46|          Level 0: RIP_LINE

Level 1 commands are prefixed with '1':

     !|1B0200....|         Level 1: RIP_BUTTON_STYLE

Level 2 commands are prefixed with '2':

     !|2P10A000K0U|        Level 2: RIP_DEFINE_PORT


---------------------------------------------------------------------
1.4  COMMAND LETTERS
---------------------------------------------------------------------

Each command is identified by a single ASCII character. The same
letter may have different meanings at different levels:

     Level 0 'C' = RIP_CIRCLE
     Level 1 'C' = RIP_GET_IMAGE (clipboard copy)
     Level 2 'C' = RIP_PORT_COPY

Command letters are case-sensitive:

     Level 0 'O' = RIP_OVAL (elliptical arc)
     Level 0 'o' = RIP_FILLED_OVAL

The full command letter tables are in Segments 2-5.


---------------------------------------------------------------------
1.5  MEGANUM ENCODING
---------------------------------------------------------------------

RIPscrip encodes numeric parameters using "MegaNum" digits.  The
default radix is 36; a second radix of 64 exists and is mandatory for
four commands — see §1.5.1, which a decoder must read before assuming
base 36 everywhere.

In base 36 each digit is a single ASCII character, and the letters are
case-INSENSITIVE ('a' and 'A' are both 10):

     Character   Value       Character   Value
     ---------   -----       ---------   -----
     0           0           I           18
     1           1           J           19
     2           2           K           20
     3           3           L           21
     4           4           M           22
     5           5           N           23
     6           6           O           24
     7           7           P           25
     8           8           Q           26
     9           9           R           27
     A           10          S           28
     B           11          T           29
     C           12          U           30
     D           13          V           31
     E           14          W           32
     F           15          X           33
     G           16          Y           34
     H           17          Z           35

Parameters are encoded as fixed-width MegaNum fields. The width
(1, 2, 3, or 4 digits) is defined per-parameter in the command
specification. Widths are always fixed — there are no variable-
length MegaNum fields within a single parameter.

Decoding a multi-digit MegaNum (big-endian, most significant first):

     mega1(p)     = value(p[0])
     mega2(p)     = value(p[0]) * 36 + value(p[1])
     mega3(p)     = value(p[0]) * 1296 + value(p[1]) * 36 + value(p[2])
     mega4(p)     = value(p[0]) * 46656 + ... + value(p[3])

Value ranges:

     Width   Min   Max     Typical Use
     -----   ---   -----   --------------------------
     1       0     35      Color index, flags
     2       0     1295    Coordinates, sizes, counts
     3       0     46655   Large values, extended IDs
     4       0     1679615 Flags with bit fields

Examples:

     "00"   = 0           (2-digit)
     "0F"   = 15          (2-digit, EGA white)
     "2S"   = 100         (2-digit, x=100)
     "1E"   = 50          (2-digit, y=50)
     "5K"   = 200         (2-digit, x=200)


---------------------------------------------------------------------
1.5.1  THE SECOND RADIX — BASE 64
---------------------------------------------------------------------

Base 36 is not the whole story.  RIPscrip has a SECOND radix, and a
handful of commands always use it regardless of any global setting.
A decoder that assumes base 36 everywhere will mis-read them.

THE ALPHABET.  Base 64 extends the base-36 set with lowercase letters
and two punctuation symbols.  It is CASE-SENSITIVE, unlike base 36:

     Character   Value       Character   Value
     ---------   -----       ---------   -----
     0 .. 9      0 .. 9      a .. z      36 .. 61
     A .. Z      10 .. 35    #           62
                             &           63

     mega2_64(p) = value(p[0]) * 64 + value(p[1])
     mega4_64(p) = value(p[0]) * 262144 + ... + value(p[3])

     Width   Min   Max        Note
     -----   ---   --------   -------------------------------------
     2       0     4095
     4       0     16777215   exactly 0xFFFFFF — a 24-bit RGB value

That last row is not a coincidence.  The driver's palette handler
rejects an RGB argument above 0xFFFFFF ("RGB Color value is out of
range!"), and a 4-digit field only reaches 24 bits in this radix; in
base 36 it caps at 1679615 and the check could never fire.

WHICH COMMANDS.  The radix is selected PER COMMAND, not globally.
The driver's dispatch record carries a two-bit field that is consulted
before any global setting:

     always base 36    |J  |N
     always base 64    |D  |d  |h  |y
     global default    every other command (base 36 unless changed)

'|J' RIP_SET_BASE_MATH sets the global radix and accepts only 36 or 64,
forcing 36 for anything else.  It is itself permanently base 36 — the
command that SETS the radix must decode unambiguously.  A consequence
worth knowing: '|J10' means 36 in base 36 and 64 in base 64, so it
always restores base 36; '|J1S' selects 64.  Every '|J' in
TeleGrafix's shipped content is '|J10'.

A single file may mix both.  TUNNEL.RIP carries base-64 '|d' palette
payloads and '|fZKQO', which is 1280x960 only in base 36.

RIPlib now honors the session radix across levels 0/1/2/3/9, including
negotiated-width normalization. Fixed flags still override it. D-34
supersedes the historical D-12 limitation.


---------------------------------------------------------------------
1.6  TEXT PARAMETERS
---------------------------------------------------------------------

Some commands include free-form text after the numeric parameters.
Text extends from the last numeric parameter to the frame
terminator '|'. Text may contain any character except '|' and the
null byte (0x00).

Escape sequences within text:

     Sequence   Meaning
     --------   -------
     \\         Literal backslash
     \|         Literal pipe character
     \^         Literal caret
     \n         Newline (line break within text)

The '<>' separator is used in button text to delimit fields:

     icon_name<>display_label<>host_command

Example — button with icon, label, and host command:

     !|1U0A0F0U160100MYICON<>Click Here<>SELECTION 1^M|


---------------------------------------------------------------------
1.7  ESC[! AUTO-DETECTION
---------------------------------------------------------------------

Four ANSI controls are documented in RIPSCRIP_v154.DOC and
RIPSCRIP_v2A4.PRN and were verified with RIPtel 3.1 over loopback.

     Bytes           Spelling   Effect
     1B 5B 21        ESC[!      Request protocol identification
     1B 5B 30 21     ESC[0!     Same request
     1B 5B 31 21     ESC[1!     Disable RIP processing, send raw text to ANSI
     1B 5B 32 21     ESC[2!     Resume RIP processing

An enabled RIPtel client sent the 14 bytes RIPSCRIP030001 without
a line ending. With a bare ESC[! it waited through a 1.35-second
observation interval and replied after the next space. A following
CR, LF or ESC also worked. End a standalone probe with CR and
accept the 14-byte ID without waiting for a newline. Two adjacent
probes produced two consecutive IDs. No reply was observed while
processing was disabled. The re-enable control remains recognized.

RIPlib retains its immediate response RIPSCRIP032001\n, 15 bytes
including LF. This identifies the RIPlib 3.2 extensions. Bytes 0–7
are RIPSCRIP, bytes 8–9 the major, 10–11 the minor, and 12–13 the
vendor/sub digits. Compare RIPSCRIP015400, RIPSCRIP030001 and
RIPSCRIP031001. The executable version, DLL product version and
Telnet terminal type are separate identifiers.

In the idle parser RIPlib holds ESC, then '[' and at most one of
'0', '1' and '2' across receive boundaries until it can distinguish
these controls from unrelated ANSI sequences. rip_set_ansi_handler
provides a per-session byte callback. Disabling RIP also prevents
display commands, SOH/STX frames and conditional expansion from
consuming raw terminal text. A session reset re-enables RIP and
clears partial probes. See ../riptel-help/PARITY.md.

1.7.1  STANDALONE ANSI IN A STANDARD TEXT WINDOW

Set tw_use_cells after rip_init_first and define a standard |w
window (§2.34). In the absence of an ANSI callback, the cell
renderer handles the following subset. Installing a handler
delegates CSI sequences and replies to the host. Legacy pixel
windows and extended |b windows retain their existing behavior.

     Sequence                     Effect
     ESC[row;colH or f            One-based position within the window
     ESC[nA, B, C, D              Up, down, right or left by n cells
     ESC[s and ESC[u              Save and restore the cursor
     ESC 7 and ESC 8              Same saved position, including wrap
     ESC[nJ or K                  Erase display or line within |w
     ESC[nS or T                  Scroll the grid up or down by n rows
     ESC[5n                       Reply ESC[0n
     ESC[6n                       Reply ESC[row;colR, hidden ESC[0;0R
     ESC[...m                     Set the text attributes below

In cell mode a CR ending a RIP command also consumes one optional LF,
even across reads. A second LF belongs to ordinary text. CR or LF
alone also end the command. Outside RIP commands, ordinary CRLF still
returns to the first column and advances one row.

RIPtel 3.1 loopback probes in a 10 by 4 grid showed that omitted
coordinates and zero coordinates select the first row or column.
Relative motion uses a default of one, but explicit zero leaves the
cursor in place. TAB goes to the next eight-column stop or the last
column. Writing the final character leaves a pending wrap. At that
point ESC[6n can report column 11. The next character wraps if the
window allows it. RIPlib clamps movement before narrowing to cell
coordinates, including large downward moves.

For J and K, mode 0 erases from the cursor through the end, mode 1
erases from the start through the cursor, and mode 2 erases all.
Only 2J also homes the cursor. LF at the bottom scrolls one row.
RIPlib applies S and T to the whole grid without moving the cursor.
RIPtel position reports establish cursor behavior. The exact pixel
effects of scrolling and text colors remain local approximations.

Until an explicit supported SGR, glyphs use the RIP pen with a
transparent background. ANSI erasure uses the graphics background.
SGR enables opaque text, defaulting to light gray on black. The
renderer supports reset (0), intensity (1/22), reverse (7/27),
conceal (8/28), foreground (30–37 or 90–97, default 39) and
background (40–47 or 100–107, default 49). ANSI colors map to
the active EGA palette. ANSI erasure and exposed rows use the
effective text background. RIP |e and |> keep using |k.

The parser accepts up to 16 decimal parameters of at most 32767.
Private, overflowing and extended-color sequences have no effect
on the standalone renderer. A new grid or a session reset clears
attributes and the saved position. Hiding and restoring the same
window preserves both. Use a host terminal for other ANSI features,
including scroll margins and full color.

---------------------------------------------------------------------

1.8  COMMAND TRIGGER RULES
---------------------------------------------------------------------

The '!' trigger character is recognized as a RIPscrip command
initiator ONLY when it appears at a "line boundary":

     1. At the very start of the data stream (first byte)
     2. After a carriage return (0x0D)
     3. After a line feed (0x0A)
     4. After a form feed (0x0C)

A '!' character appearing mid-line (after printable characters
without an intervening line break) is passed through to the
text renderer as a literal exclamation mark.

A completed ANSI escape sequence does not by itself authorize a
mid-line '!'. For example, in a running line of text an SGR color
change followed by !|H is ordinary text. Use a newline or use SOH
(01 hex) or STX (02 hex) followed by '|' for a mid-line command.
A literal '!' without the following bar is preserved.

---------------------------------------------------------------------

1.9  FRAME TERMINATION
---------------------------------------------------------------------

A bar (7C) dispatches the preceding command and permits another
command in the same chain. CR or LF dispatches the pending command
and returns RIPlib to idle, except when escaped for continuation.
A form feed (FF) permits a new line trigger while idle and ends
error recovery. It does not dispatch a valid pending command.
End of a receive buffer is never a terminator. Handlers apply their
own minimum-length rules. A stream ending inside an unterminated
command cannot assume implicit zero padding.

RIPlib implementation limits (main after 3.0.0)

     Argument buffer     1,023 bytes including retained escape pairs
     Inline directive       31 bytes inside << and >>
     IF expression         127 bytes after expansion
     Deferred reply      1,024 bytes after expansion
     |9D host command      255 bytes after escape decoding
     |9G URL               127 bytes both before and after expansion

On argument overflow the parser drops the entire command. It skips
to the next unescaped bar or line boundary. Escaped bars and line
continuations cannot turn a discarded suffix into a command. A
malformed or oversized inline directive in the argument also
invalidates that command. Deferred query templates have their own
parser. A reply that exceeds the limit sends no bytes.

Numeric IF comparisons require complete decimal operands in the
signed 32-bit range. An invalid numeric comparison evaluates false.
A raw NUL invalidates stored command strings such as |9D, |2R
and deferred query templates. Use the protocol's control notation
where supported. The host decides which actions to authorize.

---------------------------------------------------------------------

1.10  MULTI-COMMAND CHAINING
---------------------------------------------------------------------

Multiple commands may be chained within a single '!' trigger:

     !|cmd1|cmd2|cmd3|

This is equivalent to:

     !|cmd1|
     !|cmd2|
     !|cmd3|

The BBS uses chaining to reduce overhead — one '!' trigger for
an entire screen of drawing commands. The parser processes each
'|'-delimited segment independently.

Example — draw a red filled rectangle then a white text label:

     !|S0104|c0F|B0A0F0U16|@0C11Hello|

     S0104      → select solid red fill
     c0F        → set draw colour to index 15 (EGA white)
     B0A0F0U16  → filled bar from (10,15) to (30,42)
     @0C11Hello → text at (12,37): "Hello"

     Every field above is a 2-digit MegaNum, which is BASE 36 -- so
     '0U' is 30 and '16' is 42.  Reading these as hexadecimal is a
     standing trap: '0A' and '0F' happen to mean the same in both
     bases, which makes a hex misreading look right for exactly as
     long as the values stay below 16.


---------------------------------------------------------------------
1.11  SPECIAL COMMANDS
---------------------------------------------------------------------

RIP_NO_MORE (Level 0, '#'):

     !|#|

Marks the end of a RIPscrip scene. The client should stop
expecting additional RIPscrip commands until a new '!' trigger.
Used by BBSes to signal "this screen is complete."

RIP_RESET_WINDOWS (Level 0, '*'):

     !|*|

Full state reset: clears the screen, resets all drawing parameters
(color, fill, line style, font, viewport, palette) to defaults,
clears mouse regions, and resets the text window. This is the
"start fresh" command sent by BBSes before drawing a new screen.


=====================================================================
==                    END OF SEGMENT 1                              ==
==               Wire Format & Encoding                             ==
=====================================================================

Next: Segment 2 — Level 0 Drawing Commands
