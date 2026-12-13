"""Compare rip2ppm cell pixels to a local RIPterm MicroANSI bank.

No RIPtel files are copied to the source tree. Run with Python 3.9+.
"""

import argparse
from pathlib import Path
import struct
import subprocess


def check(renderer, path):
    data = path.read_bytes()
    count, directory = struct.unpack_from("<HI", data, 40)
    keys = [struct.unpack_from("<HH5I", data, directory + i * 60) for i in range(count)]
    faces = next(key[2:] for key in keys if key[:2] == (640, 480))
    # Include wide and narrow letters, descenders, high CP437 and solid
    # blocks. The parser reserves DEL, backslash and exclamation in places.
    chars = bytes(ch for ch in range(32, 256) if ch not in (33, 60, 92, 127))
    for font, (offset, width, height) in enumerate(
        zip(faces, (8, 7, 8, 7, 16), (9, 9, 16, 16, 16))
    ):
        sw, sh, glyphs, stride = struct.unpack_from("<HH30xHH", data, offset)
        pitch = (sw + 7) // 8
        if (glyphs, stride) != (255, pitch * sh):
            raise ValueError("inconsistent MicroANSI dimensions")
        cols = 640 // width
        stream = b"!|*|w0000ZZZZ1" + str(font).encode() + b"|#\r\n" + chars
        result = subprocess.run([str(renderer), "--maf", str(path), "-"],
                                input=stream, stdout=subprocess.PIPE, check=True)
        magic, dims, scale, rgb = result.stdout.split(b"\n", 3)
        if (magic, dims, scale, len(rgb)) != (b"P6", b"640 400", b"255", 640*400*3):
            raise ValueError("invalid PPM from renderer")
        for i, ch in enumerate(chars):
            top = i // cols * height
            left = i % cols * width
            start = offset + 50 + (ch - 1) * stride
            for y in range(height):
                pos = start + (y * sh // height) * pitch
                bits = int.from_bytes(data[pos:pos+pitch], "big")
                for x in range(width):
                    on = (bits >> (pitch * 8 - 1 - x * sw // width)) & 1
                    pixel = ((top+y)*640 + left+x)*3
                    expected = b"\xf8\xfc\xf8" if on else b"\0\0\0"
                    if rgb[pixel:pixel+3] != expected:
                        raise ValueError(f"font {font} byte {ch} mismatch at {x},{y}")
        print(f"PASS MicroANSI face {font}, {sw}x{sh} to {width}x{height}, {len(chars)} glyphs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rip2ppm", type=Path)
    parser.add_argument("maf", type=Path)
    args = parser.parse_args()
    check(args.rip2ppm.resolve(), args.maf)
