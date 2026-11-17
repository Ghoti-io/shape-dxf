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
"""A second reader: LibreOffice draws each fixture, and its centerline must be the scene's.

usage: oracle-libreoffice.py DIR

LibreOffice's DXF import places a drawing on a page and scales it to fit, and it does not draw the widths of a polyline's
segments (it strokes the centerline), so what it can say about a fixture is the *centerline*: its path's points, up to a
uniform scale and a translation (and the flip of y its page makes).  Each fixture's expectation names the centerline's box
and vertices in DXF space; the check normalizes both to the unit square and requires every expected vertex to be a point of
the path LibreOffice drew, within 2e-3 of the box, and the path's own box to be the expected one's shape.  What
LibreOffice cannot read (widths, miters) is the first reader's to check (tools/oracle-ezdxf.py), and the disagreement is a
fact about LibreOffice recorded in documentation/design.md, not a finding here.

Needs ``soffice``; without it the check says it was skipped, never passed.
"""
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

TOLERANCE = 2e-3


def path_points(svg):
    """Every coordinate pair of every stroked path of the page group, in order."""
    page = svg[svg.index('class="Page"'):]
    pts = []
    for d in re.findall(r'<path[^>]*stroke="rgb\([^"]*\)"[^>]*\sd="([^"]*)"', page):
        nums = [float(x) for x in re.findall(r"-?\d+(?:\.\d+)?", d)]
        pts.extend(zip(nums[0::2], nums[1::2]))
    for m in re.finditer(r'<line[^>]*x1="(-?[\d.]+)" y1="(-?[\d.]+)" x2="(-?[\d.]+)" y2="(-?[\d.]+)"', page):
        a, b, c, e = map(float, m.groups())
        pts.extend([(a, b), (c, e)])
    return pts


def main():
    soffice = shutil.which("soffice")
    if not soffice:
        print("oracle-libreoffice: SKIPPED (no soffice; this check measured nothing)")
        return 0
    directory = sys.argv[1]
    files = []
    for f in sorted(glob.glob(os.path.join(directory, "*.dxf"))):
        expect = json.load(open(f[:-4] + ".expect.json"))
        if "vertices" not in expect:
            continue
        if "libreoffice_skip" in expect:
            print("  skipped  %s: %s" % (os.path.basename(f)[:-4], expect["libreoffice_skip"]))
            continue
        files.append(f)
    if not files:
        sys.exit("oracle-libreoffice: no fixture has a centerline; this measures nothing")
    bad = 0
    with tempfile.TemporaryDirectory() as tmp:
        for f in files:
            name = os.path.basename(f)[:-4]
            subprocess.run([soffice, "--headless", "--convert-to", "svg", "--outdir", tmp, f], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=180)
            pts = path_points(open(os.path.join(tmp, name + ".svg")).read())
            expect = json.load(open(f[:-4] + ".expect.json"))
            x0, y0, x1, y1 = expect["bounds"]
            problems = []
            if not pts:
                problems.append("LibreOffice drew no path")
            else:
                lx0, lx1 = min(p[0] for p in pts), max(p[0] for p in pts)
                ly0, ly1 = min(p[1] for p in pts), max(p[1] for p in pts)
                w, h = lx1 - lx0, ly1 - ly0
                # LibreOffice's y is down; the expectation's is up.
                norm = [((p[0] - lx0) / w if w else 0.0, 1.0 - (p[1] - ly0) / h if h else 0.0) for p in pts]
                ew, eh = x1 - x0, y1 - y0
                # A centerline with no height (or width) has only the other dimension to compare.
                if (w > 0) != (ew > 0) or (h > 0) != (eh > 0):
                    problems.append("the centerline's box is %.1f by %.1f, expected a box of %.4f by %.4f" % (w, h, ew, eh))
                elif w > 0 and h > 0 and abs(w / h - ew / eh) > TOLERANCE * max(1.0, ew / eh):
                    problems.append("the centerline's box is %.4f wide for its height, expected %.4f" % (w / h, ew / eh))
                for vx, vy in expect["vertices"]:
                    nx, ny = (vx - x0) / ew if ew else 0.0, (vy - y0) / eh if eh else 0.0
                    if not any(abs(nx - a) <= TOLERANCE and abs(ny - b) <= TOLERANCE for a, b in norm):
                        problems.append("the vertex (%g, %g) is not on the path LibreOffice drew" % (vx, vy))
            for pr in problems:
                print("  DISAGREE %s: %s" % (name, pr))
            bad += bool(problems)
            if not problems:
                print("  agree    %s (centerline)" % name)
    print("oracle-libreoffice: %d fixtures read by LibreOffice; %d disagree" % (len(files), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
