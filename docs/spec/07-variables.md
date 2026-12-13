
=====================================================================
==       SEGMENT 7: VARIABLE EXPANSION                             ==
=====================================================================

RIPscrip text commands (|T, |@, |-) support inline variable
expansion. Text strings containing $VARNAME$ tokens are expanded
to their values before rendering. The expansion occurs after
backslash unescaping and before the text is passed to the font
renderer.

This section describes RIPlib's inline expansion. RIPtel also offers
a host macro language. Its Help topic 138 separates data variables
from commands with side effects. Topic 144 says the terminal folds
user-defined names to uppercase. It limits names to 20 characters,
questions or defaults to 100 and text fields to 255. Those limits
apply to that interface. See ../riptel-help/RESEARCH.md before
mapping a macro, driver helper or UI operation to a wire command.

Surround names with '$' characters. RIPlib recognizes ASCII case
variants of RIPtel built-ins such as $world$, $World$ and $WORLD$.
Custom keys, $APP0$ through $APP9$, RIPlib's private RL names,
layout extensions and color aliases retain their exact spelling.
Expansion preserves the case of values.

In displayed text, an unknown name stays literal, including its
delimiters. In a mode-zero query, RIPlib normally omits unrecognized
tokens. An unresolved call with an opening parenthesis and no final
closing parenthesis stays literal. RIPtel returned $SENV(POP$ and
$WORLD($ exactly, including the delimiters. Text following a variable
within the query is response data, even when it looks like a comment.
RIPlib does not write environment snapshots for $SENV(PUSH)$.
When unresolved, the following names retain their original spelling
and delimiters as measured in the client. They are literal replies.

     $TWW$  $TWH$  $TWX0$  $TWX1$  $TWY0$  $TWY1$  $TWHOME$
     $PORTW$  $PORTH$  $PORTX0$  $PORTX1$  $PORTY0$  $PORTY1$


---------------------------------------------------------------------
7.1  EXPANSION SYNTAX
---------------------------------------------------------------------

     Input:    "Hello $USER$, today is $DATE$"
     Output:   "Hello , today is 03/21/26"

     Input:    "RIP version: $RIPVER$"
     Output:   "RIP version: RIPSCRIP032001"

     Input:    "Unknown: $FOOBAR$"
     Output:   "Unknown: $FOOBAR$"    (unrecognized, left as-is)

Processing order:
     1. Backslash unescape (\\, \|, \^, \n)
     2. Scan for $...$ delimiters
     3. Check built-in names, then the application variable table
     4. If found, substitute value string
     5. If not found, leave $...$ intact
     6. Pass result to font renderer


---------------------------------------------------------------------
7.2  BUILT-IN VARIABLES — Date and Time
---------------------------------------------------------------------

$DATE$
     Format:   MM/DD/YY
     Example:  "03/21/26"
     Source:    Host-synchronized time or local RTC fallback.
     DLL RVA:  Part of ripTextVarEngine (0x026218)

$TIME$
     Format:   HH:MM
     Example:  "15:30"
     Source:    Host-synchronized time or RTC.
     RIPtel's local query included seconds (HH:MM:SS). RIPlib
     keeps the two-field format of its host time interface.

$YEAR$
     Format:   YY
     Example:  "26"

$FYEAR$
     Format:   YYYY
     Example:  "2026"
     Source:    Synced years use 2000 + YY. Local dates use the RTC.

$AMPM$    AM before noon and PM from noon onward.
$ADOW$    First three letters of the English weekday, e.g. Sat.
$DOY$     Day of year, zero-padded to three digits (001 to 366).
$WOY$     Week number, 00 to 53. Week 01 starts on the first Sunday.

$WOYM$
     Format:   WW (2-digit, zero-padded)
     Example:  "12"
     Description: ISO week-of-year (Monday start). Computed using
                  the standard ISO 8601 week numbering algorithm.
     RIPtel Help allows 00 for its Monday-based week. The local
     RIPtel query returned 49 for 2026-12-12. RIPlib's existing
     ISO calculation returns 50 for that date.


---------------------------------------------------------------------
7.3  BUILT-IN VARIABLES — Protocol, device and identity
---------------------------------------------------------------------

$RIPVER$
     Format:   RIPSCRIP<major><minor><sub>
     RIPtel:   "RIPSCRIP030001" in the local query
     RIPlib:   "RIPSCRIP032001"
     RIPlib's ESC[! auto-detect response adds LF (see §1.7).

$BASEMATH$
     Decimal radix of subsequent MegaNum fields. |J10 selects
     36 (default) and |J1S selects 64. The response stays decimal.

$WORLD$, $WORLDW$, $WORLDH$
     Logical frame as width:height or the individual dimensions.
     The default is 640:350. After |J10|fZKQO the values are
     1280:960, 1280 and 960. Reporting the frame does not change
     the renderer's scaling.

$RESX$, $RESY$, $COLORS$
     Device dimensions and color capacity. RIPlib reports its
     standard 640 by 400 indexed target with 256 color slots.
     RIPtel's values depend on the actual client area and device.
     Viewport clipping and |f do not change these replies.

     Example mode-zero query, with <ESC> standing for byte 0x1B
          !|1<ESC>0000V=$RIPVER$ B=$BASEMATH$ W=$WORLD$^M|
     RIPlib response on a new session, with <CR> standing for 0x0D
          V=RIPSCRIP032001 B=36 W=640:350<CR>

$RLPROT$
     Format:   Single digit (ASCII)
     Example:  "0"
     Description: RIPlib's private resolution mode index.

$RLCOMPAT$
     Format:   Single digit
     Value:    "1"
     Description: RIPlib's private compatibility indicator.

The RL prefix keeps these names and $RLCOPY$ separate from
RIPtel's $PROT(...)$, $COMPAT$ and $COPY(...)$ actions.

$COLORMODE$
     Format:   Decimal digit
     Value:    "0" in palette-mapping mode; "1".."8" in direct-RGB
               mode to indicate bits per RGB component.
     Description: Mirrors RIP_SET_COLOR_MODE (|M). RIPlib records
                  the negotiated mode while rendering to its indexed
                  framebuffer.

$COORDSIZE$
     Format:   Decimal digit
     Value:    "2".."5"
     Description: Current variable-width coordinate byte size from
                  RIP_SET_COORDINATE_SIZE (|n). Default is "2".

$ISPALETTE$
     Format:   Single digit
     Value:    "1"
     Description: Reports that the target has an indexed palette.

$USER$
     Format:   String (may be empty)
     Value:    "" (empty on embedded — no login context)
     Description: Current user name. The original driver returned
                  the client's login identity; RIPlib has no login
                  context and always returns empty.


---------------------------------------------------------------------
7.4  BUILT-IN VARIABLES — Random Number
---------------------------------------------------------------------

$RAND$
     Format:   Unsigned integer (ASCII decimal)
     Example:  "12345"
     Range:    0-32767

     Algorithm: 32-bit linear congruential generator (LCG).
     Exact agreement with the original driver is unverified.

          state = state * 1103515245 + 12345
          output = (state >> 16) & 0x7FFF

     The LCG state is seeded from the local RTC timestamp at
     session init (rip_init_first). Each expansion advances the
     state. With seed zero the first state is 12345 and the first
     output is 0. Output values may repeat.


---------------------------------------------------------------------
7.5  BUILT-IN VARIABLES — Sound Tokens
---------------------------------------------------------------------

These variables produce no visible text output. An optional
rip_set_service_handler callback receives RIP_SERVICE_TONE with
the uppercase name and its length. The entries below describe the
default TX behavior when the host has installed no handler.

The same callback can receive RIP_SERVICE_PROMPT for an input
request. Read the supplied byte count. The text is borrowed and may
lack a NUL terminator. Respond after the parser returns by feeding
rip_query_response_byte_state and a terminating zero. To dismiss
without saving or sending a partial answer, call rip_cancel_prompt.
The callback remains registered across sessions. Passing NULL to
rip_set_service_handler restores the legacy byte markers.

$BEEP$
     Action:   Send BEL (0x07) via TX queue.
     RIPlib:   Pushes BEL (0x07) into the TX FIFO.  The host
               is expected to ring an audible bell on receipt.
     Expands to: "" (empty string)

$BLIP$
     Action:   Send short blip sound token via TX queue.
     Expands to: "" (empty string)

$ALARM$
     Action:   Send alarm sound token via TX queue.
     Expands to: "" (empty string)

$PHASER$
     Action:   Send phaser sound token via TX queue.
     Expands to: "" (empty string)

$MUSIC$
     Action:   Send music trigger via TX queue.
     Expands to: "" (empty string)

     On the original DLL, these called a host callback function
     for sound playback. The host application supplies synthesis
     or playback when embedding RIPlib.


---------------------------------------------------------------------
7.6  BUILT-IN VARIABLES — Session Control
---------------------------------------------------------------------

$REFRESH$
     Action:   Clears the refresh_suppress flag. Marks the
               framebuffer dirty for immediate DMA refresh.
     Expands to: "" (empty string)
     Description: Used by BBSes to resume screen updates after
                  a batch of drawing commands sent with
                  $NOREFRESH$ active.

$NOREFRESH$
     Action:   Sets the refresh_suppress flag. Suppresses
               framebuffer refresh until $REFRESH$ is expanded.
     Expands to: "" (empty string)
     Description: Optimization for complex scenes — suppresses
                  intermediate refresh during batch drawing.

$RESET$
     Action:   Triggers a state reset (equivalent to |*).
     Expands to: "" (empty string)
     DLL: Part of ripTextVarEngine.

$ABORT$
     Action:   Resets the RIPscrip FSM to IDLE state. Any
               partially parsed command is discarded.
     Expands to: "" (empty string)
     v3.1 extension.

$MKILL$
     Action:   Clears all mouse regions (equivalent to |1K
               but triggered inline during text expansion).
     Expands to: "" (empty string)
     v3.1 extension.

$RLCOPY$
     Action:   Sets write mode to COPY (mode 0).
     Expands to: "" (empty string)
     v3.1 extension.

$TWERASEEOL$
     Erases the remainder of the current row in a standard cell
     window. The cursor stays put. The host draws other windows.
     In the measured query path $TWHOME$ came back literally.
     Use the |H command to home a text window.

$COFF$, $CON$
     Change the logical text cursor visibility reported by $CURSOR$.
     RIPlib does not draw a hardware cursor. Both expand to "".

$ATW$
     Re-enable a hidden window without moving its cursor. A prior
     $COFF$ remains in effect. A protected slot refuses the change.

$ETW$
     Clear a visible standard cell window and home the cursor.
     A hidden window retains its previous position.

$MTW$
     Maximize a visible standard cell window and home the cursor.
     The stock RIPtel status-line layout reports 42, 42, 24, 24
     and 39 rows for fonts 0 to 4. RIPlib caps the last at 25 rows
     to fit its framebuffer. Hidden and protected slots stay intact.

$CLS$
     Clear the framebuffer to the graphics background without
     resetting the viewport, text cursor or drawing state.

$NULL$
     Expand to an empty string.

$DTW$
     Deactivate the text window, retaining its definition and
     position. As with |w0000000000, a protected slot refuses this
     change. Expands to "".


---------------------------------------------------------------------
7.7  BUILT-IN VARIABLES — Text Data
---------------------------------------------------------------------

The default window is visible even when the host handles text.
The following mode-zero replies were checked on RIPtel over loopback.

     Name        Initial    |w03050D0911|g0201    After $DTW$
     ---------   -------    ------------------    -----------
     $TWFONT$    3          2                     0
     $CURX$      0          2                     0
     $CURY$      0          1                     0
     $ISEXTWIN$  0          0                    -1
     $TWIN$      YES        YES                   NO
     $CURSOR$    YES        YES                   NO

Use RIPlib's standard-cell option (tw_use_cells) to interpret |w
coordinates as character cells. $CURX$ and $CURY$ count cells from
the text window origin. They track RIPlib's own text cursor. Cursor
movement performed independently by a host terminal is outside this
state. $CX$ and $CY$ read the separate graphics cursor.

The visible font number is one plus the wire font ID. A visible
extended window (|b) returns 1 for $ISEXTWIN$ and uses its own font
ID. |* restores the initial window. $COFF$ changes $CURSOR$ to NO
while $TWIN$ stays YES. $CON$ restores visibility.

$TEXTDATA$
     Format:   String (may be empty)
     Value:    "" (empty on embedded)
     Description: Returns the contents of the bounded text buffer.
                  On the DLL, this held text from the most recent
                  text block.  In RIPlib, text is rendered
                  immediately and not buffered, so this always
                  returns empty.


---------------------------------------------------------------------
7.8  APPLICATION-DEFINED VARIABLES
---------------------------------------------------------------------

BBSes can define custom variables using the RIP_DEFINE command
(|1D). These are stored in the application variable table and
expanded in subsequent text commands.

$APP0$ through $APP9$
     Format:   String (user-defined)
     Set via:  !|1D00000APP0=my value|
     Access:   $APP0$ in any text command

Indexed access (APP0-APP9) provides 10 named slots. Variables
defined with other names (via |1D) are also expanded but use
a linear search of the variable table.

     Example:
          BBS sends:  !|1D00000APP0=Welcome|
          BBS sends:  !|T$APP0$ to the system!|
          Renders:    "Welcome to the system!"


---------------------------------------------------------------------
7.9  VARIABLE TABLE SUMMARY
---------------------------------------------------------------------

     The RIPtel rows identify names checked in local queries. They
     do not assign a protocol introduction version.

     Variable        Type       Version   Description
     -------------   --------   -------   -------------------------
     $DATE$          date       v1.54     MM/DD/YY
     $TIME$          time       v1.54     HH:MM
     $YEAR$          date       v1.54     YY (2-digit)
     $FYEAR$         date       v1.54     YYYY (4-digit)
     $ADOW$          date       RIPtel    Abbreviated weekday
     $DOY$           date       RIPtel    Day of year (001-366)
     $WOY$           date       RIPtel    Sunday week (00-53)
     $WOYM$          date       v3.0      Week of year (ISO)
     $AMPM$          time       RIPtel    AM or PM
     $HOUR$          time       v3.2      HH, 12-hour (01-12)
     $MHOUR$         time       v3.2      HH, 24-hour (00-23)
     $MIN$           time       v3.2      MM from host_time or RTC
     $SEC$           time       v3.2      SS from RTC
     $WDAY$          date       v3.2      Day of week digit, Sun=0
     $DOW$           date       v3.2      Day of week name ("Friday")
     $DAY$           date       v3.2      Day of month (DD)
     $MONTHNUM$      date       v3.2      Month of year (MM)
     $MONTH$         date       v3.2      Month name ("January")

     NAMES CORRECTED 2026-08-12.  RIPSCRIP.DLL 3.0.7 carries both
     names of each pair as distinct strings (HOUR/MHOUR, DOW/WDAY,
     MONTH/MONTHNUM, YEAR/FYEAR) and has no "DOM" string at all.
     RIPlib previously returned the right values under the wrong
     names — $YEAR$ gave four digits, $HOUR$ gave 00-23, $DOW$ gave
     a Monday=0 digit, $MONTH$ gave MM, and day-of-month was $DOM$.
     Each was silently wrong against a conforming terminal rather
     than an error.  $DOM$ is removed; use $DAY$.
     $RIPVER$        protocol   v1.54     Version string
     $BASEMATH$      protocol   RIPtel    Current radix
     $WORLD$         protocol   RIPtel    Logical width:height
     $WORLDW$        protocol   RIPtel    Logical width
     $WORLDH$        protocol   RIPtel    Logical height
     $RESX$ / $RESY$ device     RIPtel    Device dimensions
     $COLORS$        device     RIPtel    Device color capacity
     $RLPROT$        protocol   RIPlib    Resolution mode
     $RLCOMPAT$      protocol   RIPlib    Compatibility level
     $COLORMODE$     protocol   v2.0      Palette/RGB mode
     $COORDSIZE$     protocol   v2.0      Coordinate byte size
     $ISPALETTE$     protocol   v2.0      Palette availability
     $USER$          identity   v1.54     User name (empty)
     $RAND$          numeric    v1.54     LCG random 0-32767
     $CX$ / $CY$     layout     v3.2      Current draw cursor
     $VPW$ / $VPH$   layout     v3.2      Viewport size
     $VPCX$ / $VPCY$ layout     v3.2      Viewport center
     $CCOL$          layout     v3.2      Current draw color
     $CFCOL$         layout     v3.2      Current fill color
     $CBCOL$         layout     v3.2      Current back color
     $BLACK$..$WHITE$ color     v3.2      EGA color-name aliases
     $BEEP$          sound      v1.54     System bell
     $BLIP$          sound      v1.54     Short blip
     $ALARM$         sound      v1.54     Alarm tone
     $PHASER$        sound      v1.54     Phaser effect
     $MUSIC$         sound      v1.54     Music trigger
     $REFRESH$       session    v3.0      Resume refresh
     $NOREFRESH$     session    v3.0      Suppress refresh
     $RESET$         session    v3.0      State reset
     $ABORT$         session    v3.1      FSM reset
     $MKILL$         session    v3.1      Clear mouse regions
     $RLCOPY$        session    RIPlib    Set COPY write mode
     $COFF$ / $CON$  session    RIPtel    Disable or enable cursor
     $ATW$           session    RIPtel    Reactivate text window
     $ETW$           session    RIPtel    Erase visible cell window
     $MTW$           session    RIPtel    Maximize visible cell window
     $CLS$           session    RIPtel    Clear without resetting
     $NULL$          text       RIPtel    Empty string
     $DTW$           session    RIPtel    Deactivate text window
     $TWIN$          text       RIPtel    Window visible (YES/NO)
     $CURSOR$        text       RIPtel    Cursor visible (YES/NO)
     $TWFONT$        text       RIPtel    One-based font or 0
     $ISEXTWIN$      text       RIPtel    Window type or -1
     $CURX$ / $CURY$ text       RIPtel    Zero-based column and row
     $TEXTDATA$      text       v3.0      Text buffer (empty)
     $APP0-9$        user       v2.0      Application variables


=====================================================================
==                    END OF SEGMENT 7                              ==
==           Variable Expansion                                     ==
=====================================================================

Next: Segment 8 — Font Specification
