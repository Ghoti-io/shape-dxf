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
import os
import sys

try:
    import ezdxf
except ImportError:
    if os.environ.get("GSHDXF_ORACLE_REQUIRED") == "1":
        sys.exit("oracle-ezdxf: ezdxf is not installed and GSHDXF_ORACLE_REQUIRED=1")
    print("oracle-ezdxf: SKIPPED (ezdxf is not installed; this check measured nothing)")
    sys.exit(0)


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
    kinds = sorted(e.dxftype() for e in doc.modelspace())
    want = sorted(x["type"] for x in expect.get("entities", []))
    if kinds != want:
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
