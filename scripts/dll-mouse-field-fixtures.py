"""Check plain RIP mouse fields against a local, unmodified RIPtel driver.

Run with Python, pefile and unicorn. The driver is read as data. No native
code is loaded, and there is no window or network connection. This checks
the driver's field flags, click handling and message to the terminal, up
to the boundary where the terminal itself decides how to transmit bytes.
"""

import argparse
import hashlib
import struct
from pathlib import Path

import pefile
from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_EAX, UC_X86_REG_EBP, UC_X86_REG_EBX
from unicorn.x86_const import UC_X86_REG_EIP, UC_X86_REG_ESP


def check(driver):
    raw = driver.read_bytes()
    if hashlib.md5(raw).hexdigest() != "bade8b1f4e467ac7ad4edb2639738d4c":
        raise SystemExit("Expected the RIPtel 3.00.04 RIPSCRIP.DLL fixture")
    pe = pefile.PE(data=raw)
    base = pe.OPTIONAL_HEADER.ImageBase
    cpu = Uc(UC_ARCH_X86, UC_MODE_32)
    cpu.mem_map(base, 0x100000)
    cpu.mem_write(base, pe.get_memory_mapped_image())

    # Test instance with one 640x350 field and the pointer inside it.
    inst = 0x2000000
    cpu.mem_map(inst, 0x200000)
    fields, entry, command = inst + 0x1000, inst + 0x2000, inst + 0x3000
    stack, done = inst + 0x1FF000, inst + 0x1FF100
    events = []

    def put(addr, *values):
        cpu.mem_write(addr, struct.pack("<" + "I" * len(values), *values))

    def get(addr):
        return int.from_bytes(cpu.mem_read(addr, 4), "little")

    put(inst, 0x9DF3)
    put(inst + 0x1E, fields, inst + 0x6000, inst + 0x7000)
    put(inst + 0x2E, inst + 0x8000)
    put(fields, entry)
    put(fields + 0x16, 1)
    put(fields + 0x44, 250, 310)
    put(entry + 0x10, 190, 296, 309, 323)

    def hooks(uc, address, size, _):
        rva = address - base
        sp = uc.reg_read(UC_X86_REG_ESP)
        # Skip clock, cursor, empty scratch cleanup, local echo, redraw.
        if rva in (0x6F230, 0x68FF0, 0x69C90, 0x2814D, 0x65CBF, 0x7705, 0x13C69, 0x16220):
            if rva == 0x16220:
                events.append("reset")
            uc.reg_write(UC_X86_REG_EAX, 1)
            uc.reg_write(UC_X86_REG_ESP, sp + 4)
            uc.reg_write(UC_X86_REG_EIP, get(sp))
        elif rva in (0x2C40E, 0x6978):
            if rva == 0x2C40E:  # InvertRect
                events.append("invert")
                arg_bytes = 8
            else:  # SendMessageA
                if get(sp + 4) != 0x4C8:
                    raise AssertionError("unexpected terminal message")
                events.append(bytes(uc.mem_read(get(sp + 12), 128)).split(b"\0")[0])
                arg_bytes = 16
            uc.reg_write(UC_X86_REG_ESP, sp + arg_bytes)
            uc.reg_write(UC_X86_REG_EIP, address + size)

    cpu.hook_add(UC_HOOK_CODE, hooks)
    # Exercise the real nonempty-text and unsigned hotkey checks before
    # entering the assignment block. Stop before any allocator/UI calls.
    cpu.reg_write(UC_X86_REG_EBP, stack)
    put(stack - 8, command)
    for text, stop in [(b"\0", 0xD213), (b"A\0", 0xD01D)]:
        cpu.mem_write(command, text)
        cpu.emu_start(base + 0xD007, base + stop, count=5)
        if cpu.reg_read(UC_X86_REG_EIP) != base + stop:
            raise AssertionError("field text check failed")
    for key in (0, 1, 88, 255, 256, 1295):
        put(stack - 0x1C, key)
        stop = 0xD067 if key <= 255 else 0xD054
        cpu.emu_start(base + 0xD04B, base + stop, count=2)
        if cpu.reg_read(UC_X86_REG_EIP) != base + stop:
            raise AssertionError(f"hotkey range check failed for {key}")
    print("PASS empty/nonempty command and six hotkey boundaries")
    # Cover the three low click bits and a noncanonical nonzero clear
    # value. Observe ordinary clicks only, not hover or button drawing.
    cases = 0
    for clk, clr in [(0, 0), (1, 0), (0, 1), (1, 1), (2, 0), (4, 0), (7, 1), (0, 2)]:
        for text, payload in [(b"S", b"S"), (b"~S", b"~S"), (b"S^M", b"S\r"),
                              (b"GO^M^j^^M^?^", b"GO\r\n^M^?^"),
                              (b"`m`j``^@^^`", b"\r\n`^@^`"),
                              (b"`m`j``^@^^`^A^z^[^]^_^", b"\r\n`^@^\x1eA\x1a\x1b\x1d\x1f^"),
                              (b"^A^z^[^]^_^", b"\x01\x1a\x1b\x1d\x1f^")]:
            events.clear()
            cpu.mem_write(command, text + b"\0")
            # Use the actual flag assignment at the end of RIP_Mouse.
            key = (0, 88, 255)[cases % 3]
            cpu.mem_write(entry + 0x2B, b"\0")
            put(stack - 0x28, clr, command, clk, key)
            cpu.reg_write(UC_X86_REG_EBP, stack)
            cpu.reg_write(UC_X86_REG_EBX, entry)
            cpu.emu_start(base + 0xD19A, base + 0xD1D6, count=100)
            if cpu.reg_read(UC_X86_REG_EIP) != base + 0xD1D6:
                raise AssertionError("field setup incomplete")
            if cpu.mem_read(entry + 0x2B, 1)[0] != key:
                raise AssertionError("hotkey assignment failed")
            # A reset is observed at the call boundary. Only attempt a
            # second click on a scene whose fields should still be active.
            clicks = 1 if clr else 2
            for action in (1, 2) * clicks:
                put(stack, done, inst, entry, 0, action)
                cpu.reg_write(UC_X86_REG_ESP, stack)
                cpu.emu_start(base + 0x2C87C, done, count=250000)
                if cpu.reg_read(UC_X86_REG_EIP) != done:
                    raise AssertionError("click processing incomplete")
            expected = ["invert", "invert"] if clk & 1 else []
            expected.append(payload)
            if clr:
                expected.append("reset")
            if events != expected * clicks:
                raise AssertionError((clk, clr, text, events, expected * clicks))
            cases += 1
    print(f"PASS {cases} RIPtel field cases (flags, repeated clicks, exact payload, reset request)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dll", type=Path)
    check(parser.parse_args().dll)
