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
"""Read every fixture the writer made with an independent reader (ezdxf) and compare it with what the scene says.

usage: oracle-ezdxf.py DIR

For each DIR/NAME.dxf with a DIR/NAME.expect.json: the file must load with ezdxf.readfile (its own strict reader,
not ``recover``), ``Drawing.audit()`` must find no error, every handle must be unique, and the entities and header
must be what the expectation file states.  The expectation is written from the scene by oracle-fixtures.c, never from
the writer's output.  Exit 0 only when every fixture agrees; a disagreement is printed with the fixture's name.

Needs ezdxf (pip install ezdxf in a scratch venv).  ``GSHDXF_ORACLE_REQUIRED=1`` makes a missing ezdxf a failure;
without it the check reports itself skipped, never passed.
"""
import glob
import json
import math
import os
import sys

try:
    import ezdxf
    from ezdxf import path as ezpath
    from ezdxf.render.trace import TraceBuilder
except ImportError:
    if os.environ.get("GSHDXF_ORACLE_REQUIRED") == "1":
        sys.exit("oracle-ezdxf: ezdxf is not installed and GSHDXF_ORACLE_REQUIRED=1")
    print("oracle-ezdxf: SKIPPED (ezdxf is not installed; this check measured nothing)")
    sys.exit(0)


def inside_polygon(face, x, y):
    """Even-odd point in a polygon given as a sequence of (x, y)."""
    inside = False
    n = len(face)
    for i in range(n):
        x0, y0 = face[i]
        x1, y1 = face[(i + 1) % n]
        if (y0 > y) != (y1 > y) and x < x0 + (y - y0) * (x1 - x0) / (y1 - y0):
            inside = not inside
    return inside


def covered(faces, x, y):
    return any(inside_polygon(f, x, y) for f in faces)


def pattern_on(lines, x, y, eps=1e-6):
    """Whether (x, y) is on a dash of some pattern line (a DXF hatch's definition lines, angles in degrees)."""
    for ln in lines:
        th = math.radians(ln["angle"])
        ux, uy = math.cos(th), math.sin(th)
        nx, ny = -uy, ux
        qx, qy = x - ln["bx"], y - ln["by"]
        across = qx * nx + qy * ny
        dy = ln["dy"]
        if dy == 0:
            continue
        k = round(across / dy)
        if abs(across - k * dy) > eps:
            continue
        t = qx * ux + qy * uy - k * ln["dx"]
        dashes = ln["dashes"]
        if not dashes:
            return True
        period = sum(abs(d) for d in dashes)
        t = t % period
        for d in dashes:
            if t < abs(d):
                if d > 0:
                    return True
                break
            t -= abs(d)
    return False


def check_hatch_pieces(doc, pieces):
    problems = []
    hatches = [e for e in doc.modelspace() if e.dxftype() == "HATCH"]
    if len(hatches) != 1:
        return ["%d hatches, expected one" % len(hatches)]
    h = hatches[0]
    lines = []
    for pl in h.pattern.lines:
        lines.append({"angle": pl.angle, "bx": pl.base_point[0], "by": pl.base_point[1], "dx": pl.offset[0],
                      "dy": pl.offset[1], "dashes": list(pl.dash_length_items)})
    loops = [[(v.x, v.y) for v in p.flattening(0.0005)] for p in ezpath.from_hatch(h)]

    def in_region(x, y):
        return sum(1 for loop in loops if inside_polygon(loop, x, y)) % 2 == 1

    on_bad = 0
    for x0, y0, x1, y1 in pieces:
        mx, my = (x0 + x1) / 2, (y0 + y1) / 2
        if not (pattern_on(lines, mx, my) and in_region(mx, my)):
            on_bad += 1
    off_bad = 0
    for x0, y0, x1, y1 in pieces:
        d = math.hypot(x1 - x0, y1 - y0)
        if d == 0:
            continue
        for sx, sy, ex, ey in ((x0, y0, x0 - (x1 - x0) / d * 0.02, y0 - (y1 - y0) / d * 0.02),
                                (x1, y1, x1 + (x1 - x0) / d * 0.02, y1 + (y1 - y0) / d * 0.02)):
            if pattern_on(lines, ex, ey) and in_region(ex, ey):
                off_bad += 1
    if on_bad:
        problems.append("%d of %d pieces are not drawn by the file's pattern lines" % (on_bad, len(pieces)))
    if off_bad:
        problems.append("the drawing runs on past %d piece ends" % off_bad)
    return problems


def check(path, expect):
    problems = []
    doc = ezdxf.readfile(path)
    if doc.dxfversion != "AC1015":
        problems.append("version %s, not AC1015" % doc.dxfversion)
    auditor = doc.audit()
    for err in auditor.errors:
        problems.append("audit error: %s" % err.message)
    handles = [e.dxf.handle for e in doc.modelspace()]
    if len(handles) != len(set(handles)):
        problems.append("duplicate entity handles")
    if "insunits" in expect and doc.header.get("$INSUNITS") != expect["insunits"]:
        problems.append("$INSUNITS %r, expected %r" % (doc.header.get("$INSUNITS"), expect["insunits"]))
    # The region the polylines draw, by the reader's own construction of their faces (miters, per-vertex widths, bulges),
    # against the probes the exact expansion of the scene's stroke gave.
    probes = expect.get("probes", [])
    if probes:
        faces = []
        for e in doc.modelspace():
            if e.dxftype() == "LWPOLYLINE":
                for face in TraceBuilder.from_polyline(e, segments=128).faces():
                    faces.append([(v.x, v.y) for v in face])
        # A HATCH in normal style is its boundary paths filled by odd parity, each flattened finely by the reader.
        hatches = []
        for e in doc.modelspace():
            if e.dxftype() == "HATCH":
                hatches.append([[(v.x, v.y) for v in p.flattening(0.0005)] for p in ezpath.from_hatch(e)])

        def drawn(x, y):
            if covered(faces, x, y):
                return True
            # Each hatch is its own odd-parity fill; the drawing is the union of the hatches (opaque, one color).
            return any(sum(1 for loop in h if inside_polygon(loop, x, y)) % 2 == 1 for h in hatches)

        bad = [(x, y, want) for x, y, want in probes if drawn(x, y) != bool(want)]
        if bad:
            problems.append("%d of %d probes disagree with the reader's drawing, e.g. %s" % (len(bad), len(probes), bad[:3]))
        inside = sum(1 for _, _, w in probes if w)
        if inside == 0 or inside == len(probes):
            problems.append("the probes are all one answer: they measure nothing")
    # A dash pattern: the linetype the polyline names, walked along the centerline, must be on where the scene's dashes are.
    if "dash_intervals" in expect:
        pl = [e for e in doc.modelspace() if e.dxftype() == "LWPOLYLINE"][0]
        name = pl.dxf.linetype
        if not pl.dxf.flags & 128:
            problems.append("a dashed polyline without PLINEGEN: the pattern would restart at each vertex")
        lt = doc.linetypes.get(name)
        if lt is None:
            problems.append("linetype %r is not in the table" % name)
        else:
            elements = [t.value for t in lt.pattern_tags.tags if t.code == 49]
            if "ltype_text" in expect:
                # A complex linetype: the reader knows it as one, carries the text, and its style handle is a style of that name.
                tags = lt.pattern_tags.tags
                if not lt.pattern_tags.is_complex_type():
                    problems.append("the linetype is not complex in the reader")
                texts = [t.value for t in tags if t.code == 9]
                if texts != [expect["ltype_text"]]:
                    problems.append("the linetype's texts are %r, expected %r" % (texts, expect["ltype_text"]))
                flags = [t.value for t in tags if t.code == 74 and t.value]
                if flags != [2]:
                    problems.append("the text element's flags are %r, expected [2]" % (flags,))
                handles = [t.value for t in tags if t.code == 340]
                style = [st for st in doc.styles if st.dxf.handle == (handles[0] if handles else None)]
                if len(style) != 1 or style[0].dxf.name != expect["ltype_style"]:
                    problems.append("the text's style handle %r does not name style %r" % (handles, expect["ltype_style"]))
            # the model units to DXF units of this fixture are 1 (identity map)
            length = expect["dash_length"]
            on = []
            pos = 0.0
            while pos < length:
                for e_ in elements:
                    a, b = pos, pos + abs(e_)
                    if e_ > 0 and a < length:
                        on.append([a, min(b, length)])
                    pos = b
                    if pos >= length:
                        break
            merged = []
            for a, b in on:
                if merged and abs(merged[-1][1] - a) < 1e-9:
                    merged[-1][1] = b
                else:
                    merged.append([a, b])
            want = expect["dash_intervals"]
            if len(merged) != len(want) or any(abs(x - y) > 1e-9 for m, w in zip(merged, want) for x, y in zip(m, w)):
                problems.append("the linetype draws %s, the scene's dashes are %s" % (merged, want))
    # A hatch fill: the pieces shape-geometry says the scene's hatch draws (the pattern lines trimmed to the region, dashed) must
    # be drawn by the file's pattern definition lines, and the ends of each piece must be where the drawing stops.
    if "hatch_pieces" in expect:
        problems.extend(check_hatch_pieces(doc, expect["hatch_pieces"]))
    kinds = sorted(e.dxftype() for e in doc.modelspace())
    want = sorted(x["type"] for x in expect.get("entities", []))
    if "only_types" in expect:
        if not kinds or set(kinds) != set(expect["only_types"]):
            problems.append("entities %r, expected only %r" % (sorted(set(kinds)), expect["only_types"]))
    elif kinds != want:
        problems.append("entities %r, expected %r" % (kinds, want))
    return problems


def main():
    directory = sys.argv[1]
    names = sorted(glob.glob(os.path.join(directory, "*.dxf")))
    if not names:
        sys.exit("oracle-ezdxf: no fixture in %s; this measures nothing" % directory)
    bad = 0
    for path in names:
        with open(path[:-4] + ".expect.json") as f:
            expect = json.load(f)
        problems = check(path, expect)
        for p in problems:
            print("  DISAGREE %s: %s" % (os.path.basename(path), p))
        bad += bool(problems)
        if not problems:
            print("  agree    %s" % os.path.basename(path))
    print("oracle-ezdxf: ezdxf %s read %d fixtures; %d disagree" % (ezdxf.__version__, len(names), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
