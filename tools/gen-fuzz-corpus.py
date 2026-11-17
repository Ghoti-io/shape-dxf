#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Shape DXF.
#
# Ghoti.io Shape DXF is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
"""Write the seed corpus of the DXF render fuzzer, deterministically.

    python3 tools/gen-fuzz-corpus.py            # write tests/fuzz/corpus/dxf/
    python3 tools/gen-fuzz-corpus.py --check    # fail if the committed files differ

Every file is an input of tests/fuzz/fuzz_dxf.c: six header bytes (the sink's color mode, byte limit and tolerance, the unit,
the mode bits, and what fails), then the bytes the list is built from.  The header is chosen by the kind of file, so that the
corpus reaches the outcomes the replay gate names (a refusal under strict, a byte limit, a failed write, a failed allocation)
and not only the plain case; the body is seeded random bytes, which the target reads as valid input by construction.  The
replay fails if the files together miss an outcome: that is what keeps the corpus from measuring nothing.
"""
import os
import sys

DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests", "fuzz", "corpus", "dxf")
FILES = 160


class Rng:
    def __init__(self, seed):
        self.s = (seed * 0x9E3779B97F4A7C15 + 0x1234567) & (2**64 - 1)

    def next(self):
        s = self.s
        s ^= (s << 13) & (2**64 - 1)
        s ^= s >> 7
        s ^= (s << 17) & (2**64 - 1)
        self.s = s
        return s

    def byte(self):
        return (self.next() >> 24) & 0xFF

    def below(self, n):
        return (self.next() >> 20) % n


# (color, limit, tolerance, unit, mode, fail) bytes by kind.  The target reads limit % 8 (0: 300 bytes, 1: 3000, else none),
# mode bit 0 strict, bit 1 a target map, bit 2 its flip, fail % 8 == 1 a failed write (then a byte for which one) and fail bit 3 a
# failed allocation (then a byte, times four, for which).
def header(kind, rng):
    color = rng.below(2)
    tol = rng.below(4)
    unit = rng.below(5)
    if kind == "plain":
        return [color, 2 + rng.below(6), tol, unit, rng.below(8) & ~1, 0]
    if kind == "strict":
        return [color, 2 + rng.below(6), tol, unit, 1 | (rng.below(4) << 1), 0]
    if kind == "limit":
        return [color, rng.below(2), tol, unit, rng.below(8) & ~1, 0]
    if kind == "write":
        return [color, 2, tol, unit, 0, 1, rng.below(3)]
    if kind == "alloc":
        return [color, 2, tol, unit, 0, 8, rng.below(256)]
    raise SystemExit("unknown kind " + kind)


KINDS = ["plain", "plain", "plain", "strict", "limit", "write", "alloc"]


def files():
    out = {}
    for i in range(FILES):
        rng = Rng(i + 1)
        kind = KINDS[i % len(KINDS)]
        body = [rng.byte() for _ in range(40 + rng.below(360))]
        out["%s-%03d.bin" % (kind, i)] = bytes(header(kind, rng) + body)
    return out


def main():
    want = files()
    if "--check" in sys.argv:
        have = sorted(os.listdir(DIR)) if os.path.isdir(DIR) else []
        bad = 0
        if have != sorted(want):
            print("gen-fuzz-corpus: the committed corpus has different files than the generator writes")
            bad = 1
        else:
            for name, data in want.items():
                with open(os.path.join(DIR, name), "rb") as f:
                    if f.read() != data:
                        print("gen-fuzz-corpus: %s differs" % name)
                        bad = 1
        sys.exit(bad)
    os.makedirs(DIR, exist_ok=True)
    for old in os.listdir(DIR):
        os.remove(os.path.join(DIR, old))
    for name, data in want.items():
        with open(os.path.join(DIR, name), "wb") as f:
            f.write(data)
    print("gen-fuzz-corpus: wrote %d files to %s" % (len(want), os.path.normpath(DIR)))


if __name__ == "__main__":
    main()
