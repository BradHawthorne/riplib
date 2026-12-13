"""Compare RIPtel's font-0 anchors and standard text windows with rip2ppm.

Requires pefile and unicorn. Supply the installed RIPSCRIP.DLL. No native
DLL entry points run. Unicorn executes only the selected graphics handlers
with synthetic state. UI callbacks are skipped. This checks the alignment
math, not the original DEFAULT EX rasterizer or the RIPtel GUI.
"""

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EBX, UC_X86_REG_EIP,
    UC_X86_REG_ESI, UC_X86_REG_ESP,
)


# Offsets below are specific to this driver. The hash identifies its layout.
DRIVER_MD5 = "bade8b1f4e467ac7ad4edb2639738d4c"
STACK, STOP = 0x1F0000, 0x1F8000
SESSION, STYLE, WINDOW, BGI, ARGS, FONT = (
    0x110000, 0x120000, 0x125000, 0x130000, 0x140000, 0x150000,
)
# Match RIPlib's 8x16 CP437 cell for comparison. These metrics are
# injected after font selection. They are not measurements of DEFAULT EX.
ASCENT, DESCENT, ADVANCE = 14, 2, 48


class TextFixture:
    def __init__(self, dll):
        data = dll.read_bytes()
        if hashlib.md5(data).hexdigest() != DRIVER_MD5:
            raise SystemExit("Unexpected RIPtel build. Refusing to use mismatched graphics offsets.")
        pe = pefile.PE(data=data)
        self.base = pe.OPTIONAL_HEADER.ImageBase
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_32)
        self.cpu.mem_map(self.base, 0x100000)
        self.cpu.mem_write(self.base, bytes(pe.get_memory_mapped_image()))
        self.cpu.mem_map(0x100000, 0x100000)
        self.cpu.hook_add(UC_HOOK_CODE, self._skip_callbacks)

        # Single current style and text window, identity scale, no UI.
        self.write(SESSION + 0x0A, STYLE - 0x100, 0x132000, WINDOW - 0x1000)
        self.write(STYLE - 0x100, STYLE)
        self.write(WINDOW - 0x1000, WINDOW)
        self.write(0x132000, 0x133000)
        self.write(0x132000 + 0x24, 640, 350, 640, 350)
        self.write(SESSION + 0x22, 0x134000)
        self.write(SESSION + 0x46, 0x137000)
        self.write(SESSION + 0x36, 0x135000)
        self.write(SESSION + 0x4E, FONT, BGI)
        self.write(SESSION + 0x5E, 0x136000)
        self.cpu.mem_write(ARGS + 0x100, b"AAAAAA\0")

        # Standard text windows at RIPlib's fixed device size. Use the
        # DLL's EGA dimensions table and scale heights to whole rows.
        # The original Windows font file has no 640x400 entry.
        self.write(0x134000 + 0x3A, 640, 400)
        for i in range(5):
            width = self.read(self.base + 0x760B8 + i * 2, 1)
            height = self.read(self.base + 0x760B9 + i * 2, 1)
            self.word(WINDOW - 0x1000 + 0x4C + 2 * i, width)
            self.word(WINDOW - 0x1000 + 0x56 + 2 * i, height * 8 // 7)

    def write(self, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + "i" * len(values), *values))

    def word(self, address, value):
        self.cpu.mem_write(address, struct.pack("<H", value))

    def read(self, address, size=4):
        return int.from_bytes(self.cpu.mem_read(address, size), "little")

    def _skip_callbacks(self, cpu, address, size, user_data):
        rva = address - self.base
        if rva in (0x20C6D, 0x834D, 0x8384):
            # Win32 SetRect, DestroyCaret, CreateCaret. Supply the RECT,
            # skip actual UI calls and pop their stdcall arguments.
            sp = cpu.reg_read(UC_X86_REG_ESP)
            if rva == 0x20C6D:
                cpu.mem_write(self.read(sp), bytes(cpu.mem_read(sp + 4, 16)))
            cpu.reg_write(UC_X86_REG_ESP, sp + {0x20C6D: 20, 0x834D: 0, 0x8384: 16}[rva])
            cpu.reg_write(UC_X86_REG_EIP, address + size)
            return
        # Session bookkeeping, cursor/UI updates, font-name copy and
        # display setup. Retain the real validation and visibility tests.
        if rva in {
            0x45038, 0x3988F, 0x398EE, 0x3C37E, 0x65431, 0x3D488,
            0x18CF6, 0x18BF7, 0x3FB30, 0x38E47, 0x35577,
        }:
            sp = cpu.reg_read(UC_X86_REG_ESP)
            cpu.reg_write(UC_X86_REG_EIP, self.read(sp))
            cpu.reg_write(UC_X86_REG_ESP, sp + 4)

    def run(self, offset, *args, until=STOP):
        self.write(STACK, STOP, *args)
        self.cpu.reg_write(UC_X86_REG_ESP, STACK)
        self.cpu.emu_start(self.base + offset, until, count=5000)
        if self.cpu.reg_read(UC_X86_REG_EIP) != until:
            raise RuntimeError("Graphics handler did not finish")
        return self.cpu.reg_read(UC_X86_REG_EAX) & 0xFFFF

    def check_window(self, font):
        # |w slot 69. Start with an enabled window and wrapping set.
        self.word(WINDOW + 0x26, 0x8009)
        self.write(ARGS, 0, 0, 0, 0, 0, font)
        self.run(0x209CF, SESSION, 0, ARGS)
        enabled = self.run(0x2C075, SESSION, -1)
        if enabled or self.read(WINDOW + 0x26, 2) != 0x8008:
            raise AssertionError(f"|w failed to hide font {font}")

    def define_window(self, wire):
        font = int(wire[9], 36)
        self.word(0x137000 + 0x35, font)  # selected font already loaded
        self.write(ARGS, *(int(wire[i:i+2], 36) for i in range(0, 8, 2)),
                   int(wire[8], 36), font)
        self.run(0x209CF, SESSION, 0, ARGS)

    def window_sequence(self):
        # One saved window spanning cells (10,10)..(50,30), font 0.
        # Reuse the existing window to avoid stubbing window creation.
        geometry = bytes((10, 10, 41, 21))
        self.cpu.mem_write(WINDOW + 0x22, geometry)
        self.word(WINDOW + 0x26, 0x8009)
        for wire, visible, wrap in [
            ("0000000005", True, True),    # bad font
            ("0000000002", False, True),   # hide
            ("0A0A1E0U80", False, True),   # bad flags
            ("0A0A1E0U20", True, False),   # restore, no wrap
            ("0A0A1E0U50", True, True),
        ]:
            self.define_window(wire)
            if (self.cpu.mem_read(WINDOW + 0x22, 4) != geometry or
                    bool(self.run(0x2C075, SESSION, -1)) != visible or
                    bool(self.read(WINDOW + 0x26, 2) & 8) != wrap):
                raise AssertionError(f"Unexpected RIPtel window transition for |w{wire}")
            yield wire, visible

    def cell_cases(self):
        # Read the driver's end-exclusive device rectangle. Fill four
        # cells per test with CP437 full blocks to isolate the bounds
        # from differences between Windows and RIPlib glyph shapes.
        for font in range(5):
            cols = self.run(0xE3B1, 0, font)
            rows = self.run(0xE3EC, 0, font)
            for coords in ("04080307", "ZZZZ" + pair(cols - 2) + pair(rows - 2)):
                wire = coords + "1" + str(font)
                self.define_window(wire)
                if self.read(WINDOW + 0x24, 2) != 0x0202 or not self.run(0x2C075, SESSION, -1):
                    raise AssertionError(f"Unexpected cell geometry for |w{wire}")
                rect = struct.unpack("<4I", self.cpu.mem_read(WINDOW + 0x12, 16))
                yield wire, rect

    def flag_cases(self):
        for flags in range(8):
            # Change the position between cases to take the new-window
            # path. Repeat verbatim to exercise the in-place update.
            wire = "03" + pair(7 + flags) + "04" + pair(8 + flags) + str(flags) + "2"
            for repeat in (False, True):
                self.define_window(wire)
                bits = self.read(WINDOW + 0x26)
                wrap = bool(bits & 8)
                upper = (4 if bits & 0x20000 else 0) | (2 if bits & 0x40000 else 0)
                expected = flags if repeat else int(bool(flags))
                if upper | int(wrap) != expected:
                    raise AssertionError(f"Unexpected RIPtel flags for |w{wire}, repeat={repeat}")
                yield wire, repeat, wrap

    def anchor(self, flags, invalid=None):
        # |Y slot 74, followed by the same font drawing path as |@.
        self.write(ARGS, 0, 0, 1, flags)
        self.run(0x1C87E, SESSION, 0, ARGS)
        if invalid is not None:
            before = self.cpu.mem_read(STYLE, 0x100)
            self.write(ARGS, *(int(invalid[i:i+2], 36) for i in range(0, 8, 2)))
            self.run(0x1C87E, SESSION, 0, ARGS)
            if self.cpu.mem_read(STYLE, 0x100) != before:
                raise AssertionError(f"RIPtel changed style on |Y{invalid}")
        self.run(0x21A0, SESSION, 1, 100, 80, ARGS + 0x100, until=self.base + 0x40ED0)

        # Bypass GDI font loading and inject the test metrics at the
        # first horizontal glyph. Keep the actual alignment arguments.
        sp = self.cpu.reg_read(UC_X86_REG_ESP)
        self.word(FONT + 0x84, 0)
        self.word(FONT + 0xC8, ASCENT)
        self.word(FONT + 0xCC, DESCENT)
        self.word(sp - 0x5C + 0x1A, ADVANCE)
        self.cpu.reg_write(UC_X86_REG_ESI, self.read(sp + 8))
        self.cpu.reg_write(UC_X86_REG_EBX, self.read(sp + 12))
        self.cpu.reg_write(UC_X86_REG_EBP, FONT)
        self.cpu.reg_write(UC_X86_REG_ESP, sp - 0x5C)
        self.cpu.emu_start(self.base + 0x415B5, self.base + 0x41E79, count=200)
        if self.cpu.reg_read(UC_X86_REG_EIP) != self.base + 0x41E79:
            raise RuntimeError("Font placement did not finish")
        # The DLL positions a baseline. Convert to the cell's top left.
        return self.cpu.reg_read(UC_X86_REG_ESI), self.cpu.reg_read(UC_X86_REG_EBX) - ASCENT


def pair(number):
    digits = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    return digits[number // 36] + digits[number % 36]


def check_streams(renderer):
    # SUB (0x1a) and CRLF must reach the parser intact, including on Windows.
    # Include a version probe to detect reply bytes leaking into PPM output.
    wire = b"\x1b[!\r!|*|w00000A0A10|\rA\x1aB\r\nC"
    cmd = [str(renderer), "--text-cells"]
    with tempfile.TemporaryDirectory() as work:
        source, dest = Path(work) / "stream.rip", Path(work) / "stream.ppm"
        source.write_bytes(wire)
        subprocess.run([*cmd, source, dest], check=True)
        piped = subprocess.run([*cmd, "-"], input=wire, capture_output=True, check=True)
        if piped.stdout != dest.read_bytes():
            raise AssertionError("rip2ppm pipes and files returned different bytes")


def ink(renderer, script, *, cells=False):
    cmd = [str(renderer)] + (["--text-cells"] if cells else []) + ["-"]
    output = subprocess.run(cmd, input=script.encode("latin-1"),
                            capture_output=True, check=True).stdout
    magic, dimensions, maximum, data = output.split(b"\n", 3)
    if (magic.strip(), dimensions.strip(), maximum.strip()) != (b"P6", b"640 400", b"255"):
        raise ValueError("Expected rip2ppm's 640x400 P6 output")
    if len(data) != 640 * 400 * 3:
        raise ValueError("Incorrect PPM pixel count")
    return [i for i, red in enumerate(data[::3]) if red]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    parser.add_argument("--rip2ppm", type=Path, help="Also test a local RIPlib build")
    args = parser.parse_args()
    fixture = TextFixture(args.dll)
    if args.rip2ppm:
        check_streams(args.rip2ppm)
    for font in range(5):
        fixture.check_window(font)
        if args.rip2ppm and ink(args.rip2ppm, f"!|*|w000000000{font}|#\r\nABCDE\r\n"):
            raise AssertionError(f"RIPlib showed hidden text for font {font}")
    print("|w all five text-window font sizes hidden")
    scene = "!|*|w0A0A1E0U10|"
    for wire, visible in fixture.window_sequence():
        scene += f"w{wire}|"
        if args.rip2ppm and bool(ink(args.rip2ppm, scene + "\rA")) != visible:
            raise AssertionError(f"Window visibility mismatch after |w{wire}")
    print("|w visible, hidden, invalid and restored windows matched")

    for wire, (x0, y0, x1, y1) in fixture.cell_cases():
        if args.rip2ppm:
            pixels = ink(args.rip2ppm, f"!|*|w{wire}|\r" + "\xdb" * 4, cells=True)
            expect = [y * 640 + x for y in range(y0, y1) for x in range(x0, x1)]
            if pixels != expect:
                raise AssertionError(f"|w{wire} expected exact ink rectangle {(x0, y0, x1, y1)}")
    for wire, repeat, wrap in fixture.flag_cases():
        if args.rip2ppm:
            script = "!|*" + f"|w{wire}" * (1 + repeat) + "|\r" + "\xdb" * 3
            pixels = ink(args.rip2ppm, script, cells=True)
            if len(pixels) != (3 if wrap else 2) * 8 * 16:
                raise AssertionError(f"|w{wire} wrap mismatch, repeat={repeat}")
    print("|w 10 reversed/clamped cell rectangles and 16 initial/repeated flag cases")

    # RIPtel sees device coordinates (100,80). RIPlib scales logical
    # (100,70) to (100,80). 2S and 1Y are the corresponding MegaNums.
    cases = [(h | v, None) for h in (0, 1, 2, 4) for v in (0, 8, 16, 32, 64)]
    # Horizontal and vertical conflicts. Two-digit numbers that become
    # 0 or 1 when truncated to a byte. Seed a distinct right/middle style.
    cases.extend((66, invalid) for invalid in
                 ("00000103", "0000010O", "74000100", "00740100", "00007500"))
    for flags, invalid in cases:
        wire = pair(flags)
        anchor = fixture.anchor(flags, invalid)
        style = f"|Y000001{wire}" + (f"|Y{invalid}" if invalid else "")
        if args.rip2ppm:
            pixels = ink(args.rip2ppm, f"!|*|c0F{style}|@2S1YAAAAAA|#\r\n")
            # Ink of cp437_8x16 A begins one column and two rows into a cell.
            actual = min(p % 640 for p in pixels) - 1, min(pixels) // 640 - 2
            if anchor != actual:
                raise AssertionError(f"{style}: RIPtel {anchor}, RIPlib {actual}")
        print(f"{style}  top left {anchor}")


if __name__ == "__main__":
    main()
