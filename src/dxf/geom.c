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
 * @file
 *
 * Reading a path under a map: the segments a DXF writer states.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "geom.h"

#include <ghoti.io/math/math.h>

#include <string.h>

#define PI 3.14159265358979323846

double gshdxf_radians_per(GSHGEOM_Angle_Unit unit) {
  switch (unit) {
    case GSHGEOM_ANGLE_DEGREES:
      return PI / 180.0;
    case GSHGEOM_ANGLE_GRADIANS:
      return PI / 200.0;
    case GSHGEOM_ANGLE_TURNS:
      return 2.0 * PI;
    default:
      return 1.0;
  }
}

int gshdxf_seg_circular(const Gshdxf_Seg * seg) {
  return seg->kind == GSHDXF_SEG_ARC && (seg->arc.flags & GSHGEOM_ARC_CIRCULAR) != 0;
}

void gshdxf_seg_circle(const Gshdxf_Seg * seg, GSHGEOM_Point * center, double * radius, double * sweep) {
  const GSHGEOM_Arc * arc = &seg->arc;
  *center = arc->center;
  *radius = gmath_hypot(arc->u.x, arc->u.y);
  double cross = arc->u.x * arc->v.y - arc->u.y * arc->v.x;
  double s = arc->sweep * gshdxf_radians_per(arc->unit);
  *sweep = cross < 0.0 ? -s : s;
}

double gshdxf_seg_bulge(const Gshdxf_Seg * seg) {
  GSHGEOM_Point c;
  double r;
  double sweep;
  gshdxf_seg_circle(seg, &c, &r, &sweep);
  return gmath_tan(sweep / 4.0);
}

static int grow_segs(Gshdxf_Geom * g) {
  if (g->seg_count < g->seg_capacity) {
    return 1;
  }
  size_t cap = g->seg_capacity ? g->seg_capacity * 2 : 16;
  Gshdxf_Seg * p = g->alloc->realloc_fn(g->alloc->ctx, g->segs, cap * sizeof *p);
  if (!p) {
    return 0;
  }
  g->segs = p;
  g->seg_capacity = cap;
  return 1;
}

static int grow_subs(Gshdxf_Geom * g) {
  if (g->sub_count < g->sub_capacity) {
    return 1;
  }
  size_t cap = g->sub_capacity ? g->sub_capacity * 2 : 4;
  Gshdxf_Sub * p = g->alloc->realloc_fn(g->alloc->ctx, g->subs, cap * sizeof *p);
  if (!p) {
    return 0;
  }
  g->subs = p;
  g->sub_capacity = cap;
  return 1;
}

static GSHSCENE_Result from_geom(GSHGEOM_Result r) {
  switch (r) {
    case GSHGEOM_OK:
      return GSHSCENE_OK;
    case GSHGEOM_ERR_OOM:
      return GSHSCENE_ERR_OOM;
    case GSHGEOM_ERR_UNSUPPORTED:
      return GSHSCENE_ERR_UNSUPPORTED;
    case GSHGEOM_ERR_LIMIT:
      return GSHSCENE_ERR_LIMIT;
    default:
      return GSHSCENE_ERR_INTERNAL;
  }
}

static int same_point(GSHGEOM_Point p, GSHGEOM_Point q) {
  return p.x == q.x && p.y == q.y;
}

static GSHSCENE_Result build_from(Gshdxf_Geom * g, const GSHSCENE_Allocator * alloc, const GSHGEOM_Path * path,
    const GSHGEOM_Map * map);

GSHSCENE_Result gshdxf_geom_build(Gshdxf_Geom * g, const GSHSCENE_Allocator * alloc, const GSHGEOM_Path * path,
    const GSHGEOM_Map * map) {
  /* A singular map flattens an arc to a segment, which an arc cannot state (shape-geometry's gshgeom_arc_map says INVALID); the
   * arc's pieces are curves, which a singular map takes like any other, so such a path is built from its lowered copy. */
  if ((map->kind & GSHGEOM_MAP_SINGULAR) && gshgeom_path_dimension(path) == 2) {
    int has_arc = 0;
    size_t n = gshgeom_path_element_count(path);
    for (size_t i = 0; i < n && !has_arc; i++) {
      GSHGEOM_Verb verb;
      has_arc = gshgeom_path_verb(path, i, &verb) == GSHGEOM_OK && verb == GSHGEOM_VERB_ARC;
    }
    if (has_arc) {
      GSHGEOM_Path * lowered = NULL;
      GSHSCENE_Result r = from_geom(gshgeom_path_lower_arcs(path, alloc, NULL, &lowered));
      if (r != GSHSCENE_OK) {
        memset(g, 0, sizeof *g);
        g->alloc = alloc;
        return r;
      }
      r = build_from(g, alloc, lowered, map);
      gshgeom_path_destroy(lowered);
      return r;
    }
  }
  return build_from(g, alloc, path, map);
}

static GSHSCENE_Result build_from(Gshdxf_Geom * g, const GSHSCENE_Allocator * alloc, const GSHGEOM_Path * path,
    const GSHGEOM_Map * map) {
  memset(g, 0, sizeof *g);
  g->alloc = alloc;
  if (gshgeom_path_dimension(path) != 2) {
    return GSHSCENE_ERR_UNSUPPORTED;
  }
  size_t n = gshgeom_path_element_count(path);
  GSHGEOM_Point current = {0, 0, 0};
  int open = 0; /* a subpath is under way */
  for (size_t i = 0; i < n; i++) {
    GSHGEOM_Verb verb;
    if (gshgeom_path_verb(path, i, &verb) != GSHGEOM_OK) {
      gshdxf_geom_free(g);
      return GSHSCENE_ERR_INTERNAL;
    }
    GSHSCENE_Result r = GSHSCENE_OK;
    if (verb == GSHGEOM_VERB_MOVE) {
      GSHGEOM_Element e;
      GSHGEOM_Point p;
      if (gshgeom_path_element(path, i, &e) != GSHGEOM_OK ||
          (r = from_geom(gshgeom_map_apply_point(map, e.curve.p[0], &p))) != GSHSCENE_OK || !grow_subs(g)) {
        gshdxf_geom_free(g);
        return r != GSHSCENE_OK ? r : GSHSCENE_ERR_OOM;
      }
      Gshdxf_Sub * sub = &g->subs[g->sub_count++];
      memset(sub, 0, sizeof *sub);
      sub->start = p;
      sub->first = g->seg_count;
      current = p;
      open = 1;
      continue;
    }
    if (!open) {
      /* A drawing verb after a close begins a new subpath at the closed one's start (shape-geometry's path.h), which is where the
       * current point is. */
      if (g->sub_count == 0) {
        gshdxf_geom_free(g);
        return GSHSCENE_ERR_INTERNAL; /* a path begins with a move */
      }
      if (!grow_subs(g)) {
        gshdxf_geom_free(g);
        return GSHSCENE_ERR_OOM;
      }
      Gshdxf_Sub * fresh = &g->subs[g->sub_count++];
      memset(fresh, 0, sizeof *fresh);
      fresh->start = current;
      fresh->first = g->seg_count;
      open = 1;
    }
    if (!grow_segs(g)) {
      gshdxf_geom_free(g);
      return GSHSCENE_ERR_OOM;
    }
    Gshdxf_Sub * sub = &g->subs[g->sub_count - 1];
    Gshdxf_Seg * seg = &g->segs[g->seg_count];
    memset(seg, 0, sizeof *seg);
    seg->a = current;
    if (verb == GSHGEOM_VERB_CLOSE) {
      sub->closed = 1;
      open = 0;
      if (same_point(current, sub->start)) {
        continue; /* the closing line has no length: the flag says it all */
      }
      seg->kind = GSHDXF_SEG_LINE;
      seg->b = sub->start;
    } else if (verb == GSHGEOM_VERB_ARC) {
      GSHGEOM_Arc arc;
      if (gshgeom_path_arc(path, i, &arc) != GSHGEOM_OK ||
          (r = from_geom(gshgeom_arc_map(map, &arc, &seg->arc))) != GSHSCENE_OK) {
        gshdxf_geom_free(g);
        return r != GSHSCENE_OK ? r : GSHSCENE_ERR_INTERNAL;
      }
      seg->kind = GSHDXF_SEG_ARC;
      seg->a = seg->arc.start;
      seg->b = seg->arc.end;
    } else {
      GSHGEOM_Element e;
      GSHGEOM_Curve mapped;
      if (gshgeom_path_element(path, i, &e) != GSHGEOM_OK ||
          (r = from_geom(gshgeom_map_apply_curve(map, &e.curve, &mapped))) != GSHSCENE_OK) {
        gshdxf_geom_free(g);
        return r != GSHSCENE_OK ? r : GSHSCENE_ERR_INTERNAL;
      }
      int pts = (int)gshgeom_curve_point_count(mapped.kind);
      seg->a = mapped.p[0];
      seg->b = mapped.p[pts - 1];
      if (verb == GSHGEOM_VERB_LINE) {
        seg->kind = GSHDXF_SEG_LINE;
      } else {
        seg->kind = GSHDXF_SEG_CURVE;
        seg->curve = mapped;
      }
    }
    current = seg->b;
    g->seg_count++;
    sub->count++;
  }
  return GSHSCENE_OK;
}

void gshdxf_geom_free(Gshdxf_Geom * g) {
  if (g->alloc) {
    g->alloc->free_fn(g->alloc->ctx, g->segs);
    g->alloc->free_fn(g->alloc->ctx, g->subs);
  }
  g->segs = NULL;
  g->subs = NULL;
  g->seg_count = g->seg_capacity = g->sub_count = g->sub_capacity = 0;
}
