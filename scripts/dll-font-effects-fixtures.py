#!/usr/bin/env python3
"""Measure RIPtel |q line effects in the pinned DLL with synthetic font metrics.

Execute the decoded attribute handler and two slices of the text renderer.
The font loader, glyph rasterizer, locking, palette and GDI are outside this
fixture. Record GDI arguments, never load the DLL into the host process.
"""
import argparse
import hashlib
from pathlib import Path
import runpy
import struct

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32
from unicorn.x86_const import (
    UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EBX, UC_X86_REG_EIP,
    UC_X86_REG_ESI, UC_X86_REG_ESP,
)


SHA256 = "83d71b358492b15bcfd3773c30a52784881a3a49a5b6e9029d986b3cba1fd5e8"
SESSION, STYLE, FONT, ARGS = 0x110000, 0x120000, 0x130000, 0x140000
STACK, STOP = 0x1F0000, 0x1F8000
X, Y = 100, 120
GDI = {"CreatePen": 3, "SelectObject": 2, "DeleteObject": 1, "MoveToEx": 4, "LineTo": 3}


def check(actual, expected, label):
    if actual != expected:
        raise ValueError(f"{label}: expected {expected!r}, got {actual!r}")


class Effects:
    def __init__(self, path):
        data = path.read_bytes()
        check(hashlib.sha256(data).hexdigest(), SHA256, "RIPtel DLL SHA-256")
        pe = pefile.PE(data=data)
        self.base = pe.OPTIONAL_HEADER.ImageBase
        self.cpu = Uc(UC_ARCH_X86, UC_MODE_32)
        self.cpu.mem_map(self.base, 0x100000)
        self.cpu.mem_write(self.base, bytes(pe.get_memory_mapped_image()))
        self.cpu.mem_map(0x100000, 0x100000)
        self.calls = {}
        for group in pe.DIRECTORY_ENTRY_IMPORT:
            for entry in group.imports:
                name = (entry.name or b"").decode("ascii")
                if name in GDI:
                    target = STOP + 16 * (1 + len(self.calls))
                    self.calls[target] = name
                    self.write(entry.address, target)
        check(set(self.calls.values()), set(GDI), "graphics imports")
        self.cpu.hook_add(UC_HOOK_CODE, self.intercept)
        self.write(SESSION + 0x0A, STYLE - 0x100, STYLE - 0x200)
        self.write(STYLE - 0x100, STYLE)
        self.write(STYLE - 0x200, STYLE - 0x300)
        self.write(SESSION + 0x4E, FONT)
        self.write(STYLE + 0x24, 1)  # non-system font
        self.write(FONT + 4, 100)    # normal spacing
        self.write(FONT + 0x72, 72)
        self.write(FONT + 0x1D28, 13)  # identity palette index

    def write(self, address, *values):
        self.cpu.mem_write(address, struct.pack("<" + "I" * len(values), *values))

    def read(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def intercept(self, cpu, address, size, userdata):
        sp = cpu.reg_read(UC_X86_REG_ESP)
        rva = address - self.base
        result = pop = 0
        if address in self.calls:
            name = self.calls[address]
            pop = 4 * GDI[name]
            args = struct.unpack("<" + "i" * GDI[name], cpu.mem_read(sp + 4, pop))
            if name in ("MoveToEx", "LineTo"):
                self.events.append((name, *args[1:3]))
            if name == "CreatePen":
                self.events.append((name, *args))
            result = 1
        elif rva == 0x3DCE0:
            result = self.read(sp + 8)  # palette lookup
        elif rva not in (0x45038, 0x3988F, 0x398EE, 0x3935B, 0xE6E9, 0x3FB30, 0x13C69):
            return  # execute the native instructions
        cpu.reg_write(UC_X86_REG_EAX, result)
        cpu.reg_write(UC_X86_REG_ESP, sp + 4 + pop)
        cpu.reg_write(UC_X86_REG_EIP, self.read(sp))

    def run(self, start, end, sp):
        self.cpu.reg_write(UC_X86_REG_ESP, STACK)
        self.cpu.emu_start(self.base + start, end, count=5000)
        check(self.cpu.reg_read(UC_X86_REG_EIP), end, f"stop from {start:X}")
        check(self.cpu.reg_read(UC_X86_REG_ESP), sp, f"stack from {start:X}")

    def select(self, mask, prior=0):
        self.write(STYLE + 0x53, prior)
        self.write(ARGS, mask)
        self.write(STACK, STOP, SESSION, 0, ARGS, 0)
        self.run(0x1C799, STOP, STACK + 4)
        check(self.read(STYLE + 0x53), prior | mask, "stored |q mask")

        # Run the style reader up to the call of ripPlaceVectorFontStringExtended.
        self.cpu.reg_write(UC_X86_REG_ESI, SESSION)
        self.cpu.reg_write(UC_X86_REG_EBP, STACK + 0x400)
        self.run(0x1A317, self.base + 0x1A409, STACK - 0x68)
        effects = self.read(STACK - 0x68 + 0x30) & 0xffff
        check(effects, (prior | mask) & 12, "argument 13")
        return effects

    def draw(self, effects, direction, width, height, offset, thickness):
        # Resume just after the glyph draw. The saved argument is at +0x90
        # after the return address and the renderer's 0x5C-byte stack frame.
        self.events = []
        self.cpu.mem_write(FONT + 0xBC, struct.pack("<hh", thickness, offset))
        self.write(STACK + 0x14, height, width)
        self.cpu.mem_write(STACK + 0x28, struct.pack("<f", 1.0))
        self.write(STACK + 0x60, SESSION)
        self.write(STACK + 0x90, effects)
        self.write(STACK + 0xA4, direction)
        self.cpu.reg_write(UC_X86_REG_ESI, X)
        self.cpu.reg_write(UC_X86_REG_EBX, Y)
        self.run(0x421EB, self.base + 0x42231, STACK)
        return self.events


def expected(mask, direction, width, height, offset, thickness):
    # Chosen offsets avoid integral boundaries in the driver's x87 conversion.
    d = 72 * offset / 1440
    half = height // 2
    advance = width + 1
    lines = []
    if mask & 4:
        lines.append([
            (X, int(Y - d), X + advance, int(Y - d)),
            (int(X - d), Y, int(X - d), Y - advance),
            (X, int(Y + d), X - advance, int(Y + d)),
            (int(X + d), Y, int(X + d), Y + advance),
        ][direction])
    if mask & 8:
        lines.append([
            (X, Y - half, X + advance, Y - half),
            (X, Y, X, Y - half - 1),
            (X, Y, X - advance, Y),
            (X, Y, X, Y + advance),
        ][direction])
    events = []
    for x0, y0, x1, y1 in lines:
        events.extend([("CreatePen", 0, max(1, int(72 * thickness / 1440)), 13),
                       ("MoveToEx", x0, y0), ("LineTo", x1, y1)])
    return events


def check_attribute_updates(path):
    # The line renderer fixture stubs style protection. Use the text window
    # fixture here to execute the protection check and skip UI diagnostics.
    text = runpy.run_path(str(Path(__file__).with_name("dll-text-window-fixtures.py")))
    oracle = text["TextFixture"](path)
    session, style, args = (text[k] for k in ("SESSION", "STYLE", "ARGS"))
    count = 0
    for font in (0, 1, 10):
        oracle.cpu.mem_write(style + 0x24, bytes([font]))
        for protected in (0, 1):
            oracle.cpu.mem_write(style + 0x21, bytes([protected]))
            for prior in range(16):
                for mask in (*range(16), 16, 257, 1295, 4095):
                    oracle.cpu.mem_write(style + 0x53, bytes([prior]))
                    oracle.write(args, mask)
                    oracle.run(0x1C799, session, 0, args)
                    expect = prior if protected or not font or mask > 15 else prior | mask
                    check(oracle.read(style + 0x53, 1), expect,
                          f"font {font}, protected {protected}, prior {prior}, mask {mask}")
                    count += 1
    # Selecting the system font leaves the earlier bits intact. No external
    # font is loaded in this fixture, so only this switch is tested.
    oracle.cpu.mem_write(style + 0x21, b"\0")
    oracle.cpu.mem_write(style + 0x53, b"\x0c")
    oracle.write(args, 0, 0, 1, 0)
    oracle.run(0x1C87E, session, 0, args)
    check(oracle.read(style + 0x24, 1), 0, "selected system font")
    check(oracle.read(style + 0x53, 1), 12, "saved mask after |Y")
    print(f"PASS {count} |q style updates and one switch to the system font")


def main(path):
    oracle = Effects(path)
    check_attribute_updates(path)
    # The command sets bits on the previous style. A zero mask does not clear it.
    oracle.select(8, prior=4)
    oracle.select(0, prior=12)
    count = 0
    for mask in range(16):
        effects = oracle.select(mask)
        for direction in range(4):
            for metrics in [(9, 15, -47, 10), (16, 20, 65, 65)]:
                events = oracle.draw(effects, direction, *metrics)
                check(events, expected(mask, direction, *metrics),
                      f"mask {mask}, direction {direction}, metrics {metrics}")
                if mask in (4, 8) and metrics[0] == 9:
                    print(f"mask {mask}, direction {direction}: {events}")
                count += 1
    print(f"PASS {count} font-effect cases, 16 masks, 4 internal directions, 2 synthetic metrics")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", nargs="?", type=Path, default=Path(r"C:\RIPtel\Ripscrip.dll"))
    main(parser.parse_args().dll)
