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
 * @file geom.h
 *
 * A path in DXF space: its subpaths as lists of segments, each a line, a circular arc, an elliptical arc or a Bezier
 * curve, with the map already applied (curves stay curves, arcs stay arcs).  Never installed.
 */

#ifndef GHOTI_IO_GSHDXF_GEOM_H
#define GHOTI_IO_GSHDXF_GEOM_H

#include <ghoti.io/shape-dxf/macros.h>

#include "internal.h"

#include <ghoti.io/shape-geometry/arc.h>
#include <ghoti.io/shape-geometry/curve.h>
#include <ghoti.io/shape-geometry/map.h>
#include <ghoti.io/shape-geometry/path.h>

typedef enum Gshdxf_Seg_Kind {
  GSHDXF_SEG_LINE = 0,
  GSHDXF_SEG_ARC = 1,    ///< An elliptical arc; ::gshdxf_seg_circular says whether it is a circular one.
  GSHDXF_SEG_CURVE = 2   ///< A Bezier curve (quadratic or cubic, rational or not).
} Gshdxf_Seg_Kind;

typedef struct Gshdxf_Seg {
  Gshdxf_Seg_Kind kind;
  GSHGEOM_Point a;   ///< The start.
  GSHGEOM_Point b;   ///< The end.
  GSHGEOM_Arc arc;   ///< ARC: the mapped arc (its ends are `a` and `b`).
  GSHGEOM_Curve curve; ///< CURVE: the mapped curve.
} Gshdxf_Seg;

typedef struct Gshdxf_Sub {
  GSHGEOM_Point start;
  size_t first;      ///< Index of the subpath's first segment in `segs`.
  size_t count;      ///< Its segments, a closing line included.
  int closed;        ///< The subpath was closed.
} Gshdxf_Sub;

typedef struct Gshdxf_Geom {
  const GSHSCENE_Allocator * alloc;
  Gshdxf_Seg * segs;
  size_t seg_count;
  size_t seg_capacity;
  Gshdxf_Sub * subs;
  size_t sub_count;
  size_t sub_capacity;
} Gshdxf_Geom;

/**
 * Read @p path under @p map (a 2D map to DXF space) into @p geom.
 * @return ::GSHSCENE_OK; ::GSHSCENE_ERR_OOM; ::GSHSCENE_ERR_LIMIT (a mapped value past the coordinate limit, a singular map's arc);
 *   ::GSHSCENE_ERR_UNSUPPORTED (a 3D path).
 */
GSHSCENE_Result gshdxf_geom_build(Gshdxf_Geom * geom, const GSHSCENE_Allocator * alloc, const GSHGEOM_Path * path,
    const GSHGEOM_Map * map);
void gshdxf_geom_free(Gshdxf_Geom * geom);

/** Radians per unit of an angle unit. */
double gshdxf_radians_per(GSHGEOM_Angle_Unit unit);

/** Nonzero for a circular arc segment (the flag survived the map). */
int gshdxf_seg_circular(const Gshdxf_Seg * seg);

/**
 * A circular arc segment as DXF states it: its centre, its radius and its signed sweep in radians, positive
 * counterclockwise in DXF space (y up).
 */
void gshdxf_seg_circle(const Gshdxf_Seg * seg, GSHGEOM_Point * center, double * radius, double * sweep);

/** The bulge of a circular arc segment: `tan(sweep / 4)`, signed as the sweep is. */
double gshdxf_seg_bulge(const Gshdxf_Seg * seg);

#endif // GHOTI_IO_GSHDXF_GEOM_H
