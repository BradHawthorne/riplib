#!/usr/bin/env python3
"""corpus-scan.py -- command-frequency census over a directory of .RIP files.

Walks every !| frame, splits on '|', records the opcode (with level prefix
where present).  Reports a frequency table so implementation effort can be
aimed at what real TeleGrafix content actually uses.

Usage: python scripts/corpus-scan.py [--all-streams] <dir-of-rip-files>

The default counts !| lines in .RIP files, preserving the historical
baseline. --all-streams also counts SOH| and STX| lines, including
RIPtel menu and function streams. This remains a lexical census.
"""
import argparse
import collections
import glob
import os

STREAM_SUFFIXES = (".RIP", ".FN", ".DEF", ".RET", ".MSE", ".ENT", ".EXT", ".MNU", ".COL")
STREAM_PREFIXES = (b"!|", b"\x01|", b"\x02|")


def scan(path, all_streams=False):
    hits = collections.Counter()
    with open(path, "rb") as stream:
        if all_streams:
            # Some auxiliary extensions also name unrelated binary files.
            if stream.read(2) not in STREAM_PREFIXES:
                return None
            stream.seek(0)
        data = stream.read()
    prefixes = tuple(p.decode("ascii") for p in STREAM_PREFIXES) if all_streams else ("!|",)
    for line in data.decode("latin-1").splitlines():
        if not line.startswith(prefixes):
            continue
        for chunk in line[2:].split("|"):
            if not chunk:
                continue
            c = chunk[0]
            if c in "123" and len(chunk) > 1:      # level prefix
                hits[c + chunk[1]] += 1
            else:
                hits[c] += 1
    return hits

def main():
    parser = argparse.ArgumentParser(description="Count RIPscrip commands by opcode.")
    parser.add_argument("root", nargs="?", default=".", help="local corpus directory")
    parser.add_argument("--all-streams", action="store_true",
                        help="include RIPtel helper streams and SOH/STX command lines")
    args = parser.parse_args()
    seen, files = set(), []
    patterns = ("*.*",) if args.all_streams else ("*.RIP", "*.rip")
    for pat in patterns:
        for f in glob.glob(os.path.join(args.root, "**", pat), recursive=True):
            if args.all_streams and not f.upper().endswith(STREAM_SUFFIXES):
                continue
            if not os.path.isfile(f):
                continue
            k = os.path.normcase(os.path.abspath(f))
            if k not in seen:               # both patterns; dedupe by real path
                seen.add(k); files.append(f)
    files.sort()
    total, per_file = collections.Counter(), {}
    for f in files:
        h = scan(f, args.all_streams)
        if h is None:
            continue
        per_file[f] = h
        total.update(h)

    print(f"{len(per_file)} files, {sum(total.values())} command instances, "
          f"{len(total)} distinct opcodes\n")
    print(f"{'op':<5}{'count':>7}  {'files':>5}  bar")
    for op, n in total.most_common():
        nf = sum(1 for h in per_file.values() if op in h)
        print(f"{op:<5}{n:>7}  {nf:>5}  {'#' * min(40, n // 4 + 1)}")
    return total, per_file

if __name__ == "__main__":
    main()
