#!/bin/sh
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Shape DXF.
#
# Ghoti.io Shape DXF is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
#
# Show that the oracle can fail: tools/oracle-ezdxf.py must reject three files made from a fixture it accepts (a changed
# version, a duplicated handle, a truncated file) and must accept the unchanged copy.  A reader that has never been seen
# to disagree may agree with everything.
#
#   usage: check-oracle-fails.sh PYTHON FIXTURE_DIR
set -eu
py="$1"
dir="$2"
if ! "$py" -c 'import ezdxf' >/dev/null 2>&1; then
  if [ "${GSHDXF_ORACLE_REQUIRED:-}" = 1 ]; then
    echo "check-oracle-fails: ezdxf is missing and GSHDXF_ORACLE_REQUIRED=1" >&2
    exit 1
  fi
  echo "check-oracle-fails: SKIPPED (no ezdxf)"
  exit 0
fi
work="$dir/controls"
rm -rf "$work"
mkdir -p "$work/ok" "$work/version" "$work/handle" "$work/truncated" "$work/width" "$work/miter" "$work/dash" "$work/plinegen" "$work/hatchstep" "$work/hatchdash" "$work/expandmove" "$work/ltypetext" "$work/ltypestyle"
src="$dir/empty.dxf"
expect="$dir/empty.expect.json"
for d in ok version handle truncated; do cp "$expect" "$work/$d/empty.expect.json"; done
# A drawing that is not what the scene says: the same file with a wider line, and an elbow whose corner is cut off.
awk '/^ 43$/ {print; getline; print "3.5"; next} {print}' "$dir/line.dxf" > "$work/width/line.dxf"
cp "$dir/line.expect.json" "$work/width/line.expect.json"
awk '/AcDbPolyline/ {in_pl=1} in_pl && /^ 10$/ {c++; if (c==2) {print; getline; print "9.0"; next}} {print}' "$dir/elbow.dxf" > "$work/miter/elbow.dxf"
cp "$dir/elbow.expect.json" "$work/miter/elbow.expect.json"
# A dashed polyline whose first dash is the wrong length, and one that lost PLINEGEN (flag 128).
awk '/^ 49$/ && !done {print; getline; print "2.5"; done=1; next} {print}' "$dir/dashed.dxf" > "$work/dash/dashed.dxf"
cp "$dir/dashed.expect.json" "$work/dash/dashed.expect.json"
awk '/AcDbPolyline/ {in_pl=1} in_pl && /^ 70$/ && !done {print; getline; print "0"; done=1; next} {print}' "$dir/dashed.dxf" > "$work/plinegen/dashed.dxf"
cp "$dir/dashed.expect.json" "$work/plinegen/dashed.expect.json"
# A hatch whose lines are spaced differently (group 46 of the first pattern line), and one whose first dash is longer (its 49).
awk '/^ 78$/ {in_pat=1} in_pat && /^ 46$/ && !done {print; getline; print "7.5"; done=1; next} {print}' "$dir/hatch-dashed-turned.dxf" > "$work/hatchstep/hatch-dashed-turned.dxf"
cp "$dir/hatch-dashed-turned.expect.json" "$work/hatchstep/hatch-dashed-turned.expect.json"
awk '/^ 78$/ {in_pat=1} in_pat && /^ 49$/ && !done {print; getline; print "9.0"; done=1; next} {print}' "$dir/hatch-dashed-turned.dxf" > "$work/hatchdash/hatch-dashed-turned.dxf"
cp "$dir/hatch-dashed-turned.expect.json" "$work/hatchdash/hatch-dashed-turned.expect.json"
# An expanded stroke with a piece's vertex moved far off.
awk '/AcDbHatch/ {in_h=1} in_h && /^ 10$/ {c++; if (c==2 && !done) {print; getline; print "40.0"; done=1; next}} {print}' "$dir/expand-round.dxf" > "$work/expandmove/expand-round.dxf"
cp "$dir/expand-round.expect.json" "$work/expandmove/expand-round.expect.json"
# A complex linetype whose text is another, and one whose text style handle names Standard's record instead of its own.
sed 's/^AB$/XY/' "$dir/complex-linetype.dxf" > "$work/ltypetext/complex-linetype.dxf"
cp "$dir/complex-linetype.expect.json" "$work/ltypetext/complex-linetype.expect.json"
awk '/^340$/ && !done {print; getline; print "14"; done=1; next} {print}' "$dir/complex-linetype.dxf" > "$work/ltypestyle/complex-linetype.dxf"
cp "$dir/complex-linetype.expect.json" "$work/ltypestyle/complex-linetype.expect.json"
cp "$src" "$work/ok/empty.dxf"
sed 's/^AC1015$/AC1009/' "$src" > "$work/version/empty.dxf"
# the model-space block record's handle, 17, becomes the paper-space's, 18, so two records share one
awk 'BEGIN{n=0} /^17$/ && !done {print "18"; done=1; next} {print}' "$src" > "$work/handle/empty.dxf"
head -n 120 "$src" > "$work/truncated/empty.dxf"
"$py" "$(dirname "$0")/oracle-ezdxf.py" "$work/ok" >/dev/null || { echo "check-oracle-fails: the control was rejected" >&2; exit 1; }
for d in version handle truncated width miter dash plinegen hatchstep hatchdash expandmove ltypetext ltypestyle; do
  if "$py" "$(dirname "$0")/oracle-ezdxf.py" "$work/$d" >/dev/null 2>&1; then
    echo "check-oracle-fails: the oracle accepted the $d fixture" >&2
    exit 1
  fi
done
if command -v soffice >/dev/null 2>&1; then
  if "$py" "$(dirname "$0")/oracle-libreoffice.py" "$work/miter" >/dev/null 2>&1; then
    echo "check-oracle-fails: the LibreOffice oracle accepted the moved corner" >&2
    exit 1
  fi
  echo "check-oracle-fails: the LibreOffice oracle rejects a moved corner"
else
  echo "check-oracle-fails: SKIPPED the LibreOffice control (no soffice)"
fi
echo "check-oracle-fails: the oracle accepts the control and rejects a changed version, a duplicate handle, a truncated file, a line of another width, a moved corner, a wrong dash, a lost PLINEGEN, a hatch with the wrong spacing a hatch with a wrong dash, an expanded stroke with a moved piece, a linetype with another text and one with another style"
