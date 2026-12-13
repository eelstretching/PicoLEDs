#!/usr/bin/env python3
"""
subset_bdf.py

Keep only some character codes from a BDF font, so the generated header
stays small. By default keeps printable ASCII (32-126) and Latin-1
(160-255), which covers the degree sign and accented names.

Usage:
    python3 subset_bdf.py input.bdf output.bdf [--ranges 32-126,160-255]

Everything outside the STARTCHAR/ENDCHAR blocks (header, properties,
copyright) is copied unchanged; the CHARS count is rewritten.
"""

import argparse


def parse_ranges(text):
    keep = set()
    for part in text.split(","):
        lo, _, hi = part.partition("-")
        keep.update(range(int(lo), int(hi or lo) + 1))
    return keep


def main():
    parser = argparse.ArgumentParser(description="Subset a BDF font by character code.")
    parser.add_argument("input")
    parser.add_argument("output")
    parser.add_argument("--ranges", default="32-126,160-255")
    args = parser.parse_args()
    keep = parse_ranges(args.ranges)

    with open(args.input, encoding="latin-1") as f:
        lines = f.read().splitlines()

    header, glyphs, footer = [], [], []
    current = None
    for line in lines:
        word = line.split(" ", 1)[0]
        if word == "STARTCHAR":
            current = [line]
        elif current is not None:
            current.append(line)
            if word == "ENDCHAR":
                glyphs.append(current)
                current = None
        elif glyphs or word == "ENDFONT":
            footer.append(line)
        else:
            header.append(line)

    def encoding(glyph):
        for line in glyph:
            if line.startswith("ENCODING "):
                return int(line.split()[1])
        return -1

    kept = [g for g in glyphs if encoding(g) in keep]
    header = [f"CHARS {len(kept)}" if l.startswith("CHARS ") else l for l in header]

    with open(args.output, "w", encoding="latin-1") as f:
        for line in header + [l for g in kept for l in g] + footer:
            f.write(line + "\n")
    print(f"{args.output}: kept {len(kept)} of {len(glyphs)} glyphs")


if __name__ == "__main__":
    main()
