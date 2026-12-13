"""Check RIPtel 3.1 replies from an interactive client on this computer only.

This passive test server does not start RIPtel. Use a disposable profile. The
client updates its recent connections and session count even on loopback.
"""

import argparse
import socket
import subprocess
import time


def digit2(n):
    alphabet = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    return bytes([alphabet[n // 36], alphabet[n % 36]])


def run(conn=None, library=None):
    cases = []
    count = 0

    def check(name, request, expected):
        nonlocal count
        if library:
            if name == "terminal type":
                return  # the host owns Telnet
            cases.append((name, request, expected))
            return
        conn.sendall(request)
        result = bytearray()
        deadline = time.monotonic() + 3
        while len(result) < len(expected):
            conn.settimeout(max(0.01, deadline - time.monotonic()))
            try:
                block = conn.recv(2048)
            except TimeoutError:
                break
            if not block:
                break
            result.extend(block)
            if not expected.startswith(result):
                break
        if result != expected:
            raise ValueError(f"{name}: expected {expected!r}, got {bytes(result)!r}")
        count += 1

    def position(name, request, row, col):
        check(name, request + b"\x1b[6n", f"\x1b[{row};{col}R".encode())

    def query(name, text, expected):
        check(name, b"\x01|1\x1b0000" + text + b"^M|#\r\n", expected + b"\r\n")

    version = b"RIPSCRIP030001"
    reset = b"\r\n!|*|#\r\n"
    check(
        "terminal type",
        b"\xff\xfd\x18\xff\xfa\x18\x01\xff\xf0",
        b"\xff\xfb\x18\xff\xfa\x18\x00vt100\xff\xf0",
    )
    # A pair of probes also catches an unexpected LF after the first reply.
    check("both probes", b"\x1b[!\x1b[0!\r\n", version * 2)
    position(
        "disable suppresses probe and reset",
        b"\x1b[1!\r\n\x1b[!\r\n\x1b[5;9H" + reset,
        7,
        1,
    )
    check("enable", b"\x1b[2!\r\n\x1b[0!\r\n", version)
    position("visible reset", reset, 1, 1)
    for font, (cols, rows) in enumerate(
        ((80, 43), (91, 43), (80, 25), (91, 25), (40, 25))
    ):
        window = (
            b"\x01|w0000"
            + digit2(cols - 1)
            + digit2(rows - 1)
            + b"1"
            + str(font).encode()
        )
        position(f"font {font} limits", window + b"|#\r\n\x1b[999;999H", rows, cols)
        position(f"font {font} relative move", b"\x01|g0201|#\r\n", 2, 3)
        query(
            f"font {font} variables",
            b"$TWFONT$,$CURX$,$CURY$,$ISEXTWIN$,$TWIN$",
            f"{font + 1},2,1,0,YES".encode(),
        )

    position("window", b"\x01|w0000090312|#\r\nABC", 1, 4)
    position("home", b"\x01|H|#\r\n", 1, 1)
    position("last column", b"1234567890", 1, 11)
    position("delayed wrap", b"X", 2, 2)
    position("clamp", b"\x01|g0A04|#\r\n", 4, 10)
    position("erase to end", b"\x01|>|#\r\n", 4, 10)
    position("erase window", b"\x01|e|#\r\n", 1, 1)
    position("SGR and one glyph", b"\x1b[31mX", 1, 2)
    position("literal exclamation", b"\r!HELLO", 1, 7)
    position("STX", b"\x02|g0402|#\r\n", 3, 5)
    position("ANSI erase", b"\x1b[2J", 1, 1)
    for op, row, col in (
        (b"A", 1, 5), (b"B", 3, 5), (b"C", 2, 6), (b"D", 2, 4),
        (b"0A", 2, 5), (b"0C", 2, 5), (b"99A", 1, 5), (b"99B", 4, 5),
        (b"99C", 2, 10), (b"99D", 2, 1), (b"2H", 2, 1), (b"3;H", 3, 1),
        (b";3H", 1, 3), (b"0;0H", 1, 1), (b"4;8f", 4, 8),
        (b"s\x1b[4;8H\x1b[u", 2, 5), (b"31;1mZ", 2, 6),
        (b"1K", 2, 5), (b"2K", 2, 5), (b"1J", 2, 5),
        (b"4;10HXY", 4, 2), (b"4;6H\n", 4, 6),
        (b"1;8H\t", 1, 9), (b"1;9H\t", 1, 10), (b"1;10H\t", 1, 10),
    ):
        position(f"CSI {op!r}", b"\x1b[2;5H\x1b[" + op, row, col)
    position("saved cursor", b"\x1b[2;5H\x1b7\x1b[4;8H\x1b8", 2, 5)
    check("status", b"\x1b[5n", b"\x1b[0n")
    for ending in (b"|#\r\n", b"|\r\n", b"\r\n", b"|#\r", b"|#\n", b"|!\r\n"):
        position(f"RIP line {ending!r}", b"\x01|g0301" + ending, 2, 4)
    position("second LF belongs to text", b"\x01|g0301|#\r\n\n", 3, 4)
    position("restore small window", b"\x1b[2;4H", 2, 4)
    query("reactivate", b"$COFF$$DTW$$ATW$$CURX$,$CURY$,$CURSOR$", b"3,1,NO")
    query("erase window", b"$CON$$ETW$$CURX$,$CURY$,$CURSOR$", b"0,0,YES")
    literal = b"$TWW$,$TWH$,$TWX0$,$TWY0$,$TWX1$,$TWY1$,$PORTW$,$PORTH$,$TWHOME$"
    query("literal names", literal, literal)
    for font, (rows, cols) in enumerate(((42, 80), (42, 91), (24, 80), (24, 91), (39, 40))):
        window = b"\x01|w000009031" + str(font).encode() + b"|#\r\n"
        position(f"small font {font}", reset + window + b"\x1b[2;4H", 2, 4)
        query(f"maximize {font}", b"$MTW$$CURX$,$CURY$", b"0,0")
        position(f"maximum {font}", b"\x1b[99;99H", rows, cols)
    position("extended window", b"\x01|b05050F0F0F0F00000000|#\r\n", 1, 1)
    query("extended", b"$TWFONT$,$ISEXTWIN$", b"1,1")
    position("standard window", b"\x01|w03050D0911|#\r\n", 1, 1)
    query("standard", b"$TWFONT$,$ISEXTWIN$", b"2,0")
    query("cursor off", b"$COFF$$CURSOR$", b"NO")
    query("cursor on", b"$CON$$CURSOR$", b"YES")
    query("unfinished call", b"A$SENV(POP$B", b"A$SENV(POP$B")
    query("unfinished value", b"A$WORLD($B", b"A$WORLD($B")
    query(
        "case",
        b"$world$,$World$,$WORLD$,$ripver$",
        b"640:350,640:350,640:350," + version,
    )
    query("deactivate", b"$DTW$$TWIN$,$TWFONT$,$ISEXTWIN$,$CURSOR$", b"NO,0,-1,NO")
    position("hidden", b"\x01|w0000000000|#\r\n", 0, 0)
    position("restored", reset, 1, 1)
    query("restored font", b"$TWFONT$,$ISEXTWIN$,$TWIN$", b"3,0,YES")
    position("base 64", b"\x01|J1S|#\r\n\x1b[H", 1, 1)
    query("math", b"$BASEMATH$", b"64")
    position("world change", b"\x01|J10|fZKQO|#\r\n\x1b[H", 1, 1)
    query(
        "world",
        b"$BASEMATH$,$WORLD$,$WORLDW$,$WORLDH$,$COORDSIZE$",
        b"36,1280:960,1280,960,2",
    )
    if library:
        compare_library(library, cases)
    else:
        conn.sendall(reset)
        print(f"PASS {count} RIPtel loopback checks")


def compare_library(exe, cases):
    """Keep each intentional host boundary or device difference explicit."""
    data = "".join(command.hex() + "\n" for _, command, _ in cases)
    replies = subprocess.run(
        [exe], input=data, stdout=subprocess.PIPE, text=True, check=True, timeout=30
    ).stdout.splitlines()
    if len(replies) != len(cases):
        raise ValueError(f"{len(replies)} reply records for {len(cases)} requests")
    # The standalone parser delegates ANSI outside explicit standard cells.
    host = {"disable suppresses probe and reset", "visible reset", "extended window",
            "restored", "base 64", "world change"}
    exceptions = {
        "both probes": b"RIPSCRIP032001\n" * 2,
        "enable": b"RIPSCRIP032001\n",
        "case": b"640:350,640:350,640:350,RIPSCRIP032001\r",
        "maximum 4": b"\x1b[25;40R",  # capped to a 400-line device
    }
    same = 0
    for (name, _, wire), line in zip(cases, replies):
        raw = wire[:-1] if wire.endswith(b"\r\n") else wire
        want = b"" if name in host else exceptions.get(name, raw)
        got = bytes.fromhex(line)
        if got != want:
            raise ValueError(f"{name}: expected {want!r}, got {got!r}")
        same += (got == raw)
    print(f"PASS {len(cases)} RIPlib replies, {same} match RIPtel after Telnet CR handling")



if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=0)
    parser.add_argument("--library", metavar="TERMINAL_REPLIES",
                        help="replay into the test executable instead of opening a socket")
    args = parser.parse_args()
    if args.library:
        run(library=args.library)
        raise SystemExit(0)
    with socket.socket() as server:
        server.bind(("127.0.0.1", args.port))
        server.listen(1)
        server.settimeout(90)
        print(
            f"Connect with RIPtel.exe 127.0.0.1 {server.getsockname()[1]}", flush=True
        )
        with server.accept()[0] as client:
            run(client)
