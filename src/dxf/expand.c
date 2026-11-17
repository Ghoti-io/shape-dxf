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
 * A stroke a polyline cannot state, written as its exact expansion.
 *
 * shape-geometry expands a stroke (every join, cap, dash, width space and alignment) into the pieces whose union is its
 * region, on a 26.6 lattice.  The lattice is made fine by scaling the composed map by a power of two chosen from the
 * stroke's extent (so the lattice step is at most 2^-6 of a unit over 2^22 of them), and each piece is written as a
 * HATCH of one polygonal loop, scaled back.  The pieces overlap, and a HATCH cannot say a union (odd parity would hollow the
 * overlaps), but separate opaque hatches of one color do: so an opaque stroke whose every piece is a simple loop is written
 * as one HATCH a piece, and anything else (a translucent stroke, where overlaps would darken; an inside or outside
 * alignment, which needs a clip; a piece that is not provably simple) is refused, `REGION`.  Curves are flattened here, at the
 * sink's tolerance: that is the one place the writer approximates a curve, and the expansion defines it that way.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "geom.h"
#include "region.h"

#include <ghoti.io/math/math.h>
#include <ghoti.io/shape-geometry/flatten.h>
#include <ghoti.io/shape-geometry/stroke.h>
#include <ghoti.io/shape-scene/stroke.h>

#include <string.h>

#define LATTICE_EXTENT 4194304.0 /* 2^22 target units at the scaled lattice's unit */
#define MAX_SCALE 1048576.0

GSHSCENE_Result gshdxf_stroke_expand(Gshdxf_Run * run, const GSHSCENE_Item * item, const GSHGEOM_Map * composed,
    const Gshdxf_Color * color, Gshdxf_Expand * verdict) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  *verdict = GSHDXF_EXPAND_DRAWN;
  const GSHGEOM_Path * path = gshscene_resource_path(item->resource);
  if (!path) {
    *verdict = GSHDXF_EXPAND_REGION; /* a glyph run: its region is a union of glyphs */
    return GSHSCENE_OK;
  }
  if (color->alpha != 255) {
    *verdict = GSHDXF_EXPAND_REGION;
    return GSHSCENE_OK;
  }
  GSHGEOM_Stroke gs;
  if (gshscene_resource_stroke_geometry(item->style, &gs) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  double pixel = gshscene_stroke_pixel_size(run->job->target.unit);
  /* The lattice: the stroke's box in DXF units, widened by the widest the stroke reaches, sets the power of two. */
  GSHGEOM_Bounds b;
  if (gshgeom_path_bounds(path, &b) != GSHGEOM_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  double extent = 1.0;
  if (!b.empty) {
    double scale = gmath_hypot(composed->m[0][0], composed->m[1][0]) + gmath_hypot(composed->m[0][1], composed->m[1][1]);
    double reach = gs.width * (gs.width_space == GSHGEOM_STROKE_WIDTH_DEVICE ? pixel : scale) *
        (gs.miter_limit > 1.5 ? gs.miter_limit : 1.5) * 2.0;
    for (int i = 0; i < 4; i++) {
      GSHGEOM_Point c = {(i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, 0.0};
      GSHGEOM_Point m;
      if (gshgeom_map_apply_point(composed, c, &m) != GSHGEOM_OK) {
        *verdict = GSHDXF_EXPAND_LIMIT;
        return GSHSCENE_OK;
      }
      double e = gmath_hypot(m.x, m.y) + reach;
      if (e > extent) {
        extent = e;
      }
    }
  }
  double lattice = 1.0;
  while (lattice * 2.0 * extent < LATTICE_EXTENT && lattice < MAX_SCALE) {
    lattice *= 2.0;
  }
  while (lattice * extent > LATTICE_EXTENT && lattice > 1e-12) {
    lattice /= 2.0;
  }
  GSHGEOM_Map up;
  GSHGEOM_Map m;
  if (gshgeom_map_scale(2, lattice, lattice, 1.0, &up) != GSHGEOM_OK || gshgeom_map_compose(&up, composed, &m) != GSHGEOM_OK) {
    *verdict = GSHDXF_EXPAND_LIMIT;
    return GSHSCENE_OK;
  }
  /* A device width and its dashes are in CSS pixels of the target: in lattice units they are scaled by the pixel and the lattice. */
  double * dashes = NULL;
  if (gs.width_space == GSHGEOM_STROKE_WIDTH_DEVICE) {
    double k = pixel * lattice;
    gs.width *= k;
    gs.dash_offset *= k;
    if (gs.dash_count) {
      dashes = a->malloc_fn(a->ctx, gs.dash_count * sizeof *dashes);
      if (!dashes) {
        return GSHSCENE_ERR_OOM;
      }
      for (size_t i = 0; i < gs.dash_count; i++) {
        dashes[i] = gs.dashes[i] * k;
      }
      gs.dashes = dashes;
    }
  }
  double tol_units = run->sink->config.tolerance > 0.0 ? run->sink->config.tolerance : GSHDXF_DEFAULT_TOLERANCE;
  double tol64 = tol_units * lattice * 64.0;
  int32_t tolerance = tol64 < (double)GSHGEOM_FLATTEN_MIN_TOLERANCE ? GSHGEOM_FLATTEN_MIN_TOLERANCE
      : tol64 > 16777216.0 ? 16777216 : (int32_t)tol64;
  GSHGEOM_Stroke_Outline * outline = NULL;
  GSHGEOM_Result gr = gshgeom_stroke_expand_with_tolerance(path, &gs, &m, tolerance, a, NULL, &outline);
  a->free_fn(a->ctx, dashes);
  if (gr == GSHGEOM_ERR_OOM) {
    return GSHSCENE_ERR_OOM;
  }
  if (gr != GSHGEOM_OK) {
    *verdict = GSHDXF_EXPAND_LIMIT;
    return GSHSCENE_OK;
  }
  if (gshgeom_stroke_outline_status(outline) != GSHGEOM_STROKE_DRAWN) {
    gshgeom_stroke_outline_destroy(outline);
    return GSHSCENE_OK; /* width 0 or a singular map: nothing is covered (the plan's notice) */
  }
  if (gshgeom_stroke_outline_aligned(outline) || gshgeom_stroke_outline_clip(outline)) {
    gshgeom_stroke_outline_destroy(outline);
    *verdict = GSHDXF_EXPAND_REGION;
    return GSHSCENE_OK;
  }
  const GSHGEOM_Flat_Path * body = gshgeom_stroke_outline_body(outline);
  const GSHGEOM_Device_Point * pts = gshgeom_flat_path_points(body);
  size_t subs = gshgeom_flat_path_subpath_count(body);
  GSHSCENE_Result r = GSHSCENE_OK; /* the layer's record was made by the caller */
  size_t mark = run->body.len;
  uint64_t handle_mark = run->next_handle;
  Gshdxf_Seg * segs = NULL;
  size_t seg_cap = 0;
  for (size_t i = 0; r == GSHSCENE_OK && i < subs; i++) {
    GSHGEOM_Flat_Subpath sp;
    if (gshgeom_flat_path_subpath(body, i, &sp) != GSHGEOM_OK) {
      r = GSHSCENE_ERR_INTERNAL;
      break;
    }
    if (sp.count < 3) {
      continue;
    }
    if (sp.count > seg_cap) {
      Gshdxf_Seg * grown = a->realloc_fn(a->ctx, segs, sp.count * sizeof *grown);
      if (!grown) {
        r = GSHSCENE_ERR_OOM;
        break;
      }
      segs = grown;
      seg_cap = sp.count;
    }
    /* The loop as line segments in DXF units. */
    for (size_t k = 0; k < sp.count; k++) {
      const GSHGEOM_Device_Point * p = &pts[sp.first + k];
      const GSHGEOM_Device_Point * q = &pts[sp.first + (k + 1) % sp.count];
      memset(&segs[k], 0, sizeof segs[k]);
      segs[k].kind = GSHDXF_SEG_LINE;
      segs[k].a.x = (double)p->x / 64.0 / lattice;
      segs[k].a.y = (double)p->y / 64.0 / lattice;
      segs[k].b.x = (double)q->x / 64.0 / lattice;
      segs[k].b.y = (double)q->y / 64.0 / lattice;
    }
    Gshdxf_Geom g;
    Gshdxf_Sub sub;
    memset(&g, 0, sizeof g);
    memset(&sub, 0, sizeof sub);
    sub.start = segs[0].a;
    sub.first = 0;
    sub.count = sp.count;
    sub.closed = 1;
    g.alloc = a;
    g.segs = segs;
    g.seg_count = sp.count;
    g.subs = &sub;
    g.sub_count = 1;
    Gshdxf_Region region;
    Gshdxf_Verdict v = gshdxf_region_analyze(&region, a, &g, GSHGEOM_FILL_EVEN_ODD, GSHDXF_TAU_POLYGON);
    int skip = region.count == 0 || region.loops[0].skip;
    gshdxf_region_free(&region);
    if (v == GSHDXF_REGION_OOM) {
      r = GSHSCENE_ERR_OOM;
    } else if (v == GSHDXF_REGION_TOO_LARGE) {
      *verdict = GSHDXF_EXPAND_LIMIT;
      break;
    } else if (v != GSHDXF_REGION_EXACT) {
      *verdict = GSHDXF_EXPAND_REGION;
      break;
    } else if (!skip) {
      gshdxf_ent_hatch_begin(run, item->layer, color, 1, NULL);
      gshdxf_ent_hatch_path(run, &g, &sub, 1);
      gshdxf_ent_hatch_end(run, NULL);
    }
  }
  a->free_fn(a->ctx, segs);
  gshgeom_stroke_outline_destroy(outline);
  if (*verdict != GSHDXF_EXPAND_DRAWN || r != GSHSCENE_OK || run->body.failed) {
    int failed = run->body.failed;
    gshdxf_buf_truncate(&run->body, mark);
    run->next_handle = handle_mark;
    if (r != GSHSCENE_OK) {
      return r;
    }
    if (failed == GSHDXF_ERR_OOM) {
      return GSHSCENE_ERR_OOM;
    }
    if (failed) {
      *verdict = GSHDXF_EXPAND_LIMIT;
    }
  }
  return GSHSCENE_OK;
}
