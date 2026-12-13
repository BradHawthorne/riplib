"""Check RIPtel's value gates and counted scene header after argument decoding.

Requires Python, pefile and unicorn. Uses the same pinned DLL and synthetic
graphics state as dll-text-window-fixtures.py. Only selected routines run in
the emulator. No native DLL loading, file operations by the driver or GUI.
"""
import argparse
from pathlib import Path
import runpy

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.x86_const import (UC_X86_REG_EBP, UC_X86_REG_EBX, UC_X86_REG_EDI, UC_X86_REG_EIP,
                               UC_X86_REG_ESI, UC_X86_REG_ESP)

graphics = runpy.run_path(str(Path(__file__).with_name("dll-text-window-fixtures.py")))
ARGS, SESSION, STACK, STYLE = (graphics[k] for k in ("ARGS", "SESSION", "STACK", "STYLE"))
TARGETS = (0x16BF4, 0x16D58, 0x16EC1, 0x170C8, 0x172C5,
           0x173F5, 0x17658, 0x176DD, 0x176EF, 0x17B7A)
WIDTHS = (3, 3, 3, 3, 3, 5, 2, 2, 2, 3)


def check(dll):
    f = graphics["TextFixture"](dll)
    cpu, base = f.cpu, f.base
    calls, reads = [], []

    def intercept(uc, address, size, _):
        rva = address - base
        # Keep the selector-9 store. Intercept the other effects at entry.
        if rva in TARGETS:
            calls.append(TARGETS.index(rva))
        if rva in TARGETS[:-1] or rva in (0x16B51, 0xE6E9):
            sp = uc.reg_read(UC_X86_REG_ESP)
            uc.reg_write(UC_X86_REG_EIP, f.read(sp))
            uc.reg_write(UC_X86_REG_ESP, sp + 4)

    cpu.hook_add(UC_HOOK_CODE, intercept)

    def record_read(uc, access, address, size, value, _):
        reads.extend(range(address - ARGS, address - ARGS + size))

    cpu.hook_add(UC_HOOK_MEM_READ, record_read, begin=ARGS, end=ARGS + 255)

    def branch(start, end):
        cpu.emu_start(base + start, base + end, count=2)
        if cpu.reg_read(UC_X86_REG_EIP) != base + end:
            raise AssertionError(f"Unexpected branch at {start:X}")

    for value in range(36):
        # Inputs prepared at the two selector tests. These cases isolate
        # the comparisons from the actual clipboard and text rasterizer.
        cpu.reg_write(UC_X86_REG_EBX, value)
        branch(0xD374, 0xD379 if value <= 4 else 0xD3D3)
        cpu.reg_write(UC_X86_REG_ESP, STACK)
        f.write(STACK + 0x20, value)
        branch(0x3C033, 0x3C03F if value <= 1 else 0x3C1C7)
    print("PASS |1P trailing digit and |1t alignment, 36 values each")

    for value in range(64):
        cpu.reg_write(UC_X86_REG_EDI, value)
        branch(0xDCDF, 0xDCE4 if value < 10 else 0xDCEE)
        cpu.reg_write(UC_X86_REG_EBX, value)
        branch(0xA56D, 0xA589 if value < 36 else 0xA572)
        cpu.reg_write(UC_X86_REG_ESI, value)
        branch(0xA589, 0xA5A5 if value < 36 else 0xA58E)
    print("PASS |1c cursor and |1T column/article, 64 values each")

    # Slot 93 differs from |1T. Article zero is invalid here. The
    # highlight range matters only on the search-enabled branch.
    cpu.reg_write(UC_X86_REG_EBP, STACK + 0x100)
    for value in range(64):
        cpu.reg_write(UC_X86_REG_EDI, value)
        branch(0xA660, 0xA66F if value < 36 else 0xA665)
        f.write(STACK + 0xF0, value)
        branch(0xA66F, 0xA679 if value else 0xA936)
        branch(0xA679, 0xA683 if value < 36 else 0xA936)
        f.write(STACK + 0xEC, value)
        branch(0xA683, 0xA693 if value <= 3 else 0xA689)
    for value in (0, 1, 255, 256, 1295):
        f.write(STACK + 0xE4, value)
        cpu.emu_start(base + 0xA6FD, base + 0xA71D, count=3)
        if cpu.reg_read(UC_X86_REG_EIP) != base + (0xA71D if value <= 255 else 0xA709):
            raise AssertionError(f"Unexpected |1e highlight branch for {value}")
    print("PASS |1e column, article, flags and highlight comparisons")

    for mode in (*range(6), 256, 257, 260, 1295):
        f.write(ARGS, mode)
        cpu.mem_write(STYLE + 4, b"\x03")
        f.run(0x2102C, SESSION, 0, ARGS)
        if f.read(STYLE + 4, 1) != (mode if mode <= 4 else 3):
            raise AssertionError(f"Unexpected write mode for {mode}")
    print("PASS |W ten write-mode cases including byte aliases")

    for off, kind, pattern, thickness, accept in (
        (0, 0, 0, 0, True), (1, 3, 0, 3, True), (3, 2, 1, 3, True),
        (0, 4, 1, 0, True), (0, 4, 0, 3, False),
        (0, 5, 1, 1, False), (4, 1, 1, 2, False),
    ):
        # Stop at the start of the style update or the refusal epilogue.
        f.write(ARGS, off, kind, pattern, thickness)
        f.run(0x1CD15, SESSION, 0, ARGS, until=base + (0x1CDE1 if accept else 0x1CEE9))
    print("PASS |= seven line-style validation paths")

    if tuple(cpu.mem_read(base + 0x761B0, 10)) != WIDTHS:
        raise AssertionError("Header record table mismatch")
    for selector, width in enumerate(WIDTHS):
        words = [1, 0, 1, selector, 1] + [0] * (width - 2)
        f.write(ARGS, *words)
        if f.run(0x1774F, SESSION, len(words), ARGS) != 1:
            raise AssertionError(f"Header record {selector} refused")
        if f.run(0x1774F, SESSION, len(words) - 1, ARGS) != 0:
            raise AssertionError(f"Short record {selector} accepted")
        calls.clear()
        f.run(0x1CAE1, SESSION, len(words), ARGS)
        if calls != [selector]:
            raise AssertionError(f"Header record {selector} called {calls}")
    print("PASS |h all ten selector destinations and ten short-record refusals")

    # The last word of selector 9 is counted for traversal. Test it in
    # the middle of a list so ignoring it cannot hide a stride error.
    for padding in (0, 1, 63):
        words = [1, 0, 2, 9, 1, padding, 7, 0]
        f.write(ARGS, *words)
        state = f.read(SESSION + 0x0E)
        cpu.mem_write(state + 0x10, b"\0")
        calls.clear()
        reads.clear()
        f.run(0x1CAE1, SESSION, len(words), ARGS)
        if (calls != [9, 7] or f.read(state + 0x10, 1) != 1
                or set(range(20, 24)).intersection(reads)):
            raise AssertionError("Unexpected selector-9 data use or record boundary")
    print("PASS |h record 9 counts the third argument without reading its value")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    check(parser.parse_args().dll)
