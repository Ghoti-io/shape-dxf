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
"""Compare two readers' ACI palettes and show which indices they draw alike.

usage: check-aci-readers.py [--require-agreed]

Writes a DXF with one line for each ACI index 1 to 255, has LibreOffice (``soffice``) draw it to SVG and compares each line's
stroke color with ezdxf's table.  Prints the indices on which they agree.  With ``--require-agreed`` it exits non-zero unless
the agreed set is exactly the one tools/gen-aci.py writes, which is the evidence that an index outside it may not be
written as an index.  Needs ezdxf and soffice; without them it says it was skipped.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

import importlib.util

_spec = importlib.util.spec_from_file_location("gen_aci", os.path.join(os.path.dirname(os.path.abspath(__file__)), "gen-aci.py"))

try:
    import ezdxf
    from ezdxf.colors import DXF_DEFAULT_COLORS
except ImportError:
    print("check-aci-readers: SKIPPED (no ezdxf)")
    sys.exit(0)
soffice = shutil.which("soffice")
if not soffice:
    print("check-aci-readers: SKIPPED (no soffice)")
    sys.exit(0)

with tempfile.TemporaryDirectory() as tmp:
    doc = ezdxf.new("R2000")
    msp = doc.modelspace()
    for i in range(1, 256):
        msp.add_line((0, i * 2), (10, i * 2), dxfattribs={"color": i, "lineweight": 100})
    path = os.path.join(tmp, "aci.dxf")
    doc.saveas(path)
    subprocess.run([soffice, "--headless", "--convert-to", "svg", "--outdir", tmp, path], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=180)
    svg = open(os.path.join(tmp, "aci.svg")).read()
    lo = [tuple(map(int, m)) for m in re.findall(r'<line[^>]*stroke="rgb\((\d+),(\d+),(\d+)\)"', svg)]
    if len(lo) != 255:
        sys.exit("check-aci-readers: LibreOffice drew %d lines, expected 255" % len(lo))
    agree = set()
    for i in range(1, 256):
        e = DXF_DEFAULT_COLORS[i]
        if (e >> 16, (e >> 8) & 255, e & 255) == lo[i - 1]:
            agree.add(i)
    print("check-aci-readers: ezdxf and LibreOffice draw %d of 255 indices alike" % len(agree))
    # Index 7 is drawn dark by LibreOffice on its white page whatever the table says, so it is never among them.
    if "--require-agreed" in sys.argv:
        gen = importlib.util.module_from_spec(_spec)
        _spec.loader.exec_module(gen)
        if agree != set(gen.AGREED):
            sys.exit("check-aci-readers: the readers agree on %s, but tools/gen-aci.py writes %s" % (sorted(agree), sorted(gen.AGREED)))
    print("check-aci-readers: agreed indices: %s" % sorted(agree))
