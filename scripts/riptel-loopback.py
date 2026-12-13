"""Check RIPtel 3.1 replies from an interactive client on this computer only.

This passive test server does not start RIPtel. Use a disposable profile. The
client updates its recent connections and session count even on loopback.
"""

import argparse
import socket
import time


def digit2(n):
    alphabet = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    return bytes([alphabet[n // 36], alphabet[n % 36]])


def run(conn):
    count = 0

    def check(name, request, expected):
        nonlocal count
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
    conn.sendall(reset)
    print(f"PASS {count} RIPtel loopback checks")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    with socket.socket() as server:
        server.bind(("127.0.0.1", args.port))
        server.listen(1)
        server.settimeout(90)
        print(
            f"Connect with RIPtel.exe 127.0.0.1 {server.getsockname()[1]}", flush=True
        )
        with server.accept()[0] as client:
            run(client)
