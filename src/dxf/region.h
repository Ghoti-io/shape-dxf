/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Shape DXF.
 *
 * Ghoti.io Shape DXF is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Shape DXF is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file region.h
 *
 * Whether a fill is a HATCH exactly (region.c), and what its loops are.  Never installed.
 */

#ifndef GHOTI_IO_GSHDXF_REGION_H
#define GHOTI_IO_GSHDXF_REGION_H

#include <ghoti.io/shape-dxf/macros.h>

#include "geom.h"

#include <ghoti.io/shape-geometry/fill.h>

typedef enum Gshdxf_Verdict {
  GSHDXF_REGION_EXACT = 0,     ///< The loops are a HATCH's boundary exactly.
  GSHDXF_REGION_NOT_EXACT = 1, ///< They are not provably so: the fill is refused (`REGION`).
  GSHDXF_REGION_TOO_LARGE = 2, ///< More edges than the test certifies: refused as a resource limit.
  GSHDXF_REGION_OOM = 3
} Gshdxf_Verdict;

typedef struct Gshdxf_Loop {
  size_t sub;    ///< The subpath in the geometry.
  size_t first;  ///< Internal: its first flattened point.
  size_t count;  ///< Internal: its flattened points.
  double area;   ///< The signed area of the flattened loop (positive counterclockwise in DXF space).
  int depth;     ///< How many loops contain it: 0 for an outermost loop.
  int skip;      ///< The loop covers nothing (one or two points) and is not written.
} Gshdxf_Loop;

typedef struct Gshdxf_Region {
  const GSHSCENE_Allocator * alloc;
  Gshdxf_Loop * loops;
  size_t count;
} Gshdxf_Region;

/**
 * Decide whether the loops of @p g, filled by @p rule, are exactly a HATCH's boundary; fills @p out with them (depth and
 * orientation) when they are.  Free @p out with ::gshdxf_region_free either way.
 */
Gshdxf_Verdict gshdxf_region_analyze(Gshdxf_Region * out, const GSHSCENE_Allocator * alloc, const Gshdxf_Geom * g,
    GSHGEOM_Fill_Rule rule);
void gshdxf_region_free(Gshdxf_Region * r);

/** The HATCH entity: begin (the common tags and the pattern fields), one boundary path, end (the style and seed points). */
void gshdxf_ent_hatch_begin(Gshdxf_Run * run, int32_t layer, const Gshdxf_Color * color, size_t path_count);
void gshdxf_ent_hatch_path(Gshdxf_Run * run, const Gshdxf_Geom * g, const Gshdxf_Sub * sub, int external);
void gshdxf_ent_hatch_end(Gshdxf_Run * run);

#endif // GHOTI_IO_GSHDXF_REGION_H
