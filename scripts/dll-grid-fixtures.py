"""Check the dormant alternate text grid in the RIPtel 3.00.04 driver.

Run: python -B scripts/dll-grid-fixtures.py PATH/TO/RIPSCRIP.DLL

Requires pefile and Unicorn, as in dll-text-window-fixtures.py. No DLL
is loaded natively. All measurements are in the emulated graphics code.
For comparison only, pass a synthetic mode to the grid helpers and to
the font-selection branch of |b. No driver code or files are changed.
"""

import argparse
import importlib.util
from pathlib import Path
import struct

from unicorn import UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EIP, UC_X86_REG_ESP


# TextFixture checks the input file against the MD5 below before using
# any offsets. Load its shared Win32 and graphics setup by sibling path.
spec = importlib.util.spec_from_file_location(
    "text_windows", Path(__file__).with_name("dll-text-window-fixtures.py")
)
windows = importlib.util.module_from_spec(spec)
spec.loader.exec_module(windows)
if windows.DRIVER_MD5 != "bade8b1f4e467ac7ad4edb2639738d4c":
    raise SystemExit("The grid offsets require the RIPtel 3.00.04 fixture")

MODE, COLUMNS, ROWS = 0x3DC6E, 0xE3B1, 0xE3EC
EXTENDED, AFTER_MODE, DEFINE_EXTENDED = 0x1B075, 0x1B2A7, 0x7988
GRIDS = ((80, 43), (91, 43), (80, 25), (91, 25), (40, 25))


class GridFixture(windows.TextFixture):
    def __init__(self, dll):
        super().__init__(dll)
        self.arguments = []
        self.synthetic = False
        self.cpu.hook_add(UC_HOOK_CODE, self.observe)

    def observe(self, cpu, address, size, _):
        rva = address - self.base
        if rva in (COLUMNS, ROWS):
            sp = cpu.reg_read(UC_X86_REG_ESP)
            self.arguments.append((rva, self.read(sp + 4, 2), self.read(sp + 8, 2)))
        elif rva == AFTER_MODE:
            # |b returned from the same zero-valued helper used by |w.
            if cpu.reg_read(UC_X86_REG_EAX) & 0xFFFF:
                raise AssertionError("|b received a nonzero mode from the driver")
            if self.synthetic:
                # Only the comparison run supplies an alternate input to
                # the next branch. Stop before the window is constructed.
                cpu.reg_write(UC_X86_REG_EAX, 1)
        elif rva in (0x1B1DB, 0x1B1E5):
            # Supply the two Win32 rectangle operations in |b.
            sp = cpu.reg_read(UC_X86_REG_ESP)
            rect = self.read(sp)
            if rva == 0x1B1DB:  # SetRect
                cpu.mem_write(rect, bytes(cpu.mem_read(sp + 4, 16)))
                result, consumed = 1, 20
            else:  # IsRectEmpty
                x0, y0, x1, y1 = struct.unpack("<4i", cpu.mem_read(rect, 16))
                result, consumed = int(x0 >= x1 or y0 >= y1), 4
            cpu.reg_write(UC_X86_REG_EAX, result)
            cpu.reg_write(UC_X86_REG_ESP, sp + consumed)
            cpu.reg_write(UC_X86_REG_EIP, address + size)

    def dimensions(self, mode, font):
        return self.run(COLUMNS, mode, font), self.run(ROWS, mode, font)

    def standard(self, font):
        self.arguments.clear()
        self.define_window(f"0000ZZZZ0{font}")  # clamp to last legal cell
        if self.arguments != [(COLUMNS, 0, font), (ROWS, 0, font)]:
            raise AssertionError(f"Unexpected |w helper arguments {self.arguments}")
        return tuple(self.cpu.mem_read(windows.WINDOW + 0x24, 2))

    def extended(self, font, synthetic):
        self.synthetic = synthetic
        self.write(windows.ARGS, 5, 6, 450, 320, 8, 14, font, 0, 0)
        self.run(EXTENDED, windows.SESSION, 0, windows.ARGS,
                 until=self.base + DEFINE_EXTENDED)
        # Inspect mode and selected font at the window creation boundary.
        sp = self.cpu.reg_read(UC_X86_REG_ESP)
        self.synthetic = False
        return self.read(sp + 0x14, 2), self.read(sp + 0x18, 2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    fixture = GridFixture(parser.parse_args().dll)
    if fixture.run(MODE, windows.SESSION) != 0:
        raise AssertionError("Expected a zero mode from RVA 0x3DC6E")
    for font, expected in enumerate(GRIDS):
        window = fixture.standard(font)
        ordinary = fixture.dimensions(0, font)
        alternate = fixture.dimensions(1, font)
        if window != expected or ordinary != expected or alternate != (80, 30):
            raise AssertionError((font, window, ordinary, alternate))
        normal = fixture.extended(font, False)
        comparison = fixture.extended(font, True)
        if normal != (0, font) or comparison != (1, 0):
            raise AssertionError((font, normal, comparison))
        print(f"font {font}: |w {window}, |b font {normal[1]}, "
              f"synthetic mode 1 helpers {alternate}, |b font {comparison[1]}")
    print("PASS |w and |b used mode 0. Only synthetic inputs selected the alternate paths.")


if __name__ == "__main__":
    main()
