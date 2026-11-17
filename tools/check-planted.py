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
"""Show that the tests fail on planted defects.

A test that has never been seen to fail may measure nothing.  For each plant in
tools/planted.json this builds the library's sources with one literal
replacement applied (the text must match exactly once and the replacement must
change it), links the tests that are meant to catch it against the result, and
requires one of them to fail.  The unplanted build is the control: every test
must pass on it, which is what makes a failure mean the defect and not the
build.

A plant is {"id", "file", "find", "replace", "tests"}: ``file`` is under src/,
``tests`` the test programs (by name, e.g. testDocument) that must fail.  A plant whose change cannot be seen from outside
has an ``equivalent`` field saying why; it is built and must pass (it is stale, and fails, if a test now catches it).  Ids by
file prefix:

  txt-   src/dxf/text.c   the number spelling, the tags, the buffer
  doc-   src/dxf/doc.c    the skeleton: units, handles, owners, tables
  snk-   src/dxf/sink.c   the walk, the refusals, the caps, the output hash

The environment (set by ``make check-planted``): PLANT_CC, PLANT_CFLAGS,
PLANT_CXX (the tests are linked with it from the objects ``make`` built), PLANT_LDFLAGS, PLANT_TESTS, PLANT_APP_DIR, PLANT_OBJ_DIR,
PLANT_LD_PATH, PLANT_WORK, PLANT_JOBS.
"""
import concurrent.futures
import json
import os
import re
import shlex
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def env(name):
    value = os.environ.get(name)
    if value is None:
        sys.exit("check-planted: %s is not set; run it through `make check-planted`" % name)
    return value


CC = shlex.split(env("PLANT_CC"))
CXX = shlex.split(env("PLANT_CXX"))
CFLAGS = shlex.split(env("PLANT_CFLAGS"))
LDFLAGS = env("PLANT_LDFLAGS")
TESTS = env("PLANT_TESTS").split()
APP_DIR = env("PLANT_APP_DIR")
OBJ_DIR = env("PLANT_OBJ_DIR")
LD_PATH = env("PLANT_LD_PATH")
WORK = env("PLANT_WORK")
JOBS = int(os.environ.get("PLANT_JOBS", "4"))


def test_object(name):
    """testCoreLimits -> tests/test_core_limits.o in the object directory."""
    snake = re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()
    # testDocument -> test_document (the first capital starts the module word)
    path = os.path.join(OBJ_DIR, "tests", snake + ".o")
    if not os.path.exists(path):
        sys.exit("check-planted: no object for test %s (looked for %s)" % (name, path))
    return path


def run(cmd, **kw):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)


def library_objects(replace):
    """Every library object, with the ones in ``replace`` (src path -> object) swapped."""
    objs = []
    for dirpath, _, files in os.walk(os.path.join(OBJ_DIR)):
        rel = os.path.relpath(dirpath, OBJ_DIR)
        if rel.startswith("tests"):
            continue
        for f in sorted(files):
            if f.endswith(".o"):
                objs.append(os.path.join(dirpath, f))
    objs.sort()
    out = []
    for o in objs:
        rel = os.path.relpath(o, OBJ_DIR)[:-2] + ".c"
        out.append(replace.get(rel, o))
    return out


def link_and_run(tests, objs, tag):
    results = {}
    for t in tests:
        exe = os.path.join(WORK, "%s-%s" % (tag, t))
        # PLANT_LDFLAGS holds a backquoted pkg-config call (the tests' gtest flags): it needs a shell.
        link = " ".join(shlex.quote(x) for x in CXX[:1] + [test_object(t)] + objs) + " " + LDFLAGS + " -o " + shlex.quote(exe)
        r = run(link, shell=True)
        if r.returncode != 0:
            results[t] = ("link-error", r.stdout)
            continue
        e = dict(os.environ, LD_LIBRARY_PATH=LD_PATH)
        r = run([exe, "--gtest_brief=1"], env=e, cwd=ROOT)
        results[t] = ("pass" if r.returncode == 0 else "fail", r.stdout)
    return results


def plant_one(plant):
    pid = plant["id"]
    src_path = os.path.join(ROOT, "src", plant["file"])
    with open(src_path) as f:
        text = f.read()
    n = text.count(plant["find"])
    if n != 1:
        return pid, "bad-plant", "the text matches %d times in %s (it must match once)" % (n, plant["file"])
    if plant["find"] == plant["replace"]:
        return pid, "bad-plant", "the replacement does not change the text"
    planted = text.replace(plant["find"], plant["replace"])
    d = os.path.join(WORK, pid)
    os.makedirs(d, exist_ok=True)
    src = os.path.join(d, os.path.basename(plant["file"]))
    # The planted file includes its siblings by quoted name: put it back in its own directory's include path.
    with open(src, "w") as f:
        f.write(planted)
    obj = os.path.join(d, os.path.basename(plant["file"])[:-2] + ".o")
    # A plant may leave a variable or a parameter unused: that is a warning to the plant, not a reason it is not built.
    cc = CC + CFLAGS + ["-Wno-error", "-I", os.path.dirname(src_path), "-c", src, "-o", obj]
    r = run(cc)
    if r.returncode != 0:
        return pid, "no-compile", r.stdout[-600:]
    objs = library_objects({"dxf/" + os.path.basename(plant["file"]) if "/" not in plant["file"] else plant["file"]: obj})
    # the key of library_objects is the path relative to the object dir with .c: "dxf/text.c"
    res = link_and_run(plant["tests"], objs, pid)
    failed = [t for t, (s, _) in res.items() if s == "fail"]
    broken = [t for t, (s, _) in res.items() if s == "link-error"]
    if broken:
        return pid, "link-error", res[broken[0]][1][-600:]
    if failed and plant.get("equivalent"):
        return pid, "STALE-EQUIVALENT", "listed as equivalent (%s) but %s failed" % (plant["equivalent"], ",".join(failed))
    if failed:
        return pid, "caught", ",".join(failed)
    if plant.get("equivalent"):
        return pid, "equivalent", plant["equivalent"]
    return pid, "SURVIVED", "no test of %s failed on the planted build" % ",".join(plant["tests"])


def main():
    os.makedirs(WORK, exist_ok=True)
    with open(os.path.join(HERE, "planted.json")) as f:
        plants = json.load(f)
    ids = [p["id"] for p in plants]
    if len(ids) != len(set(ids)):
        sys.exit("check-planted: a plant id is used twice")
    # The control: every test passes on the unplanted objects.
    control = link_and_run(TESTS, library_objects({}), "control")
    bad = [t for t, (s, out) in control.items() if s != "pass"]
    if bad:
        print("check-planted: the control failed (%s); a failure on a plant would mean nothing" % ",".join(bad))
        for t in bad:
            print(control[t][1][-800:])
        return 1
    print("check-planted: control: %d test programs pass on the unplanted build" % len(TESTS))
    status = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as ex:
        for pid, verdict, detail in ex.map(plant_one, plants):
            if verdict == "caught":
                print("  caught   %-40s by %s" % (pid, detail))
            elif verdict == "equivalent":
                print("  equivalent %-38s %s" % (pid, detail))
            else:
                status = 1
                print("  %-8s %-40s %s" % (verdict.upper(), pid, detail))
    if status == 0:
        print("check-planted: all %d planted defects were caught; the control passed" % len(plants))
    return status


if __name__ == "__main__":
    sys.exit(main())
