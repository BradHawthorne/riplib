"""Offline checks for RIPtel's article runs in a synthetic 8x16 text device.

Uses the pinned image and Unicorn harness from dll-text-window-fixtures.
Captures text, position and color at the drawing callback. No native APIs.
"""
import argparse
from pathlib import Path
import runpy

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EBX,
                               UC_X86_REG_EIP, UC_X86_REG_ESP)


graphics = runpy.run_path(str(Path(__file__).with_name("dll-text-window-fixtures.py")))
SESSION, STYLE, ARGS = (graphics[k] for k in ("SESSION", "STYLE", "ARGS"))
TABLE = 0x160000


def check(dll):
    f = graphics["TextFixture"](dll)
    f.write(SESSION + 0x2A, TABLE - 0x100)
    f.write(TABLE - 0x100 + 0x16, TABLE)
    f.word(STYLE, 7)
    f.word(TABLE, 1)
    f.word(TABLE + 0x18 + 0x0F, 0)
    f.word(TABLE + 0x18 + 0x10, 16)
    f.word(TABLE + 0x383, 10)
    f.word(TABLE + 0x371, 64)
    f.word(TABLE + 0x393, 2)
    f.cpu.mem_write(TABLE + 0x395, b"\x03\x04red\0")
    f.cpu.mem_write(TABLE + 0x397 + 17, b"blue\0")
    f.cpu.mem_write(TABLE + 0x397 + 34, b"z\0")
    runs = []

    def cstr(addr):
        return bytes(f.cpu.mem_read(addr, 128)).split(b"\0")[0]

    def intercept(cpu, address, size, _):
        rva = address - f.base
        sp = cpu.reg_read(UC_X86_REG_ESP)
        if rva == 0x38C0C:  # Draw at X/Y
            runs.append((f.read(sp + 8, 2), f.read(sp + 12, 2),
                         f.read(sp + 16, 2), cstr(f.read(sp + 20))))
        elif rva == 0x3FCD0:  # Width on the synthetic bitmap device
            cpu.reg_write(UC_X86_REG_EAX, len(cstr(f.read(sp + 8))) * 8)
        elif rva not in (0x3BB7E, 0x3DC6C, 0x3DC6D):
            return
        cpu.reg_write(UC_X86_REG_EIP, f.read(sp))
        cpu.reg_write(UC_X86_REG_ESP, sp + 4)

    f.cpu.hook_add(UC_HOOK_CODE, intercept)
    for justify, text, expected in [
        (0, b"Red", [(10, 16, 4, b"Red")]),
        (0, b"red z", [(10, 16, 7, b"red z")]),
        (1, b"red z", [(10, 16, 4, b"red"), (58, 16, 7, b" z")]),
        (1, b"red x z", [(10, 16, 4, b"red"), (38, 16, 7, b" x"), (58, 16, 7, b" z")]),
        (1, b" red z", [(10, 16, 7, b" red z")]),
    ]:
        runs.clear()
        f.cpu.mem_write(ARGS, text + b"\0")
        f.run(0x3B471, SESSION, justify, ARGS)
        if runs != expected:
            raise AssertionError((text, runs, expected))
    print("PASS bitmap runs, justified gaps, search matching and leading blanks")

    # Advance the current article (1). Slots 0 and 2 belong to a different
    # article. The two matching slots have different device-space tops.
    f.cpu.mem_write(TABLE + 9, b"\x04\x00\x01")
    for slot, article in enumerate([2, 1, 2, 1]):
        f.cpu.mem_write(TABLE + 0x36D + slot * 0xB2, bytes([1, article]))
        f.write(TABLE + 0x387 + slot * 0xB2, 10 * slot)
    for current, expected in [(0xff, 1), (1, 3), (3, 36)]:
        f.cpu.mem_write(TABLE + 0x18 + 0x0F, bytes([current]))
        result = f.run(0x3BA81, SESSION)
        if result != expected or (result < 36 and f.read(TABLE + 0x28, 2) != 10 * result):
            raise AssertionError((current, result, expected))
    print("PASS column order, skipped articles, next Y and end sentinel")

    # Exercise the search loop after the driver's input trim. Stop before
    # committing a column or calling any diagnostic or allocation routines.
    frame = graphics["STACK"] + 0x400
    for text, end, count in [
        (b"", 0xA8D6, 0),
        (b"one  two\tthree", 0xA7F5, 3),
        (b"A" * 16, 0xA7F5, 1),
        (b"A" * 17, 0xA8C3, 0),
        (b"a b c d e f g h i", 0xA7F5, 8),
    ]:
        f.cpu.mem_write(ARGS, text + b"\0")
        f.write(frame - 8, 0, ARGS)
        f.write(frame - 0x18, ARGS)
        f.cpu.reg_write(UC_X86_REG_EBX, 0)
        f.cpu.reg_write(UC_X86_REG_EBP, frame)
        f.run(0xA71D, until=f.base + end)
        if f.read(frame - 8) != count:
            raise AssertionError((text, f.read(frame - 8), count))
    print("PASS whitespace, word length and search count limits")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    check(parser.parse_args().dll)
