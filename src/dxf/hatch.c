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
 * The HATCH entity: a solid fill whose boundary is a set of loops.
 *
 * A loop of lines and circular arcs is a polyline path (vertices and bulges); any other loop is an edge path whose edges
 * are the segments themselves: a line, a circular arc, an elliptical arc or a spline, each exactly as the path states it
 * and never flattened.  The format stores a clockwise arc or ellipse edge by the complementary angles (360 minus the end,
 * 360 minus the start) with its counterclockwise flag clear; that is what is written.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "geom.h"
#include "region.h"

#include <ghoti.io/math/math.h>
#include <ghoti.io/shape-scene/hatch.h>
#include <ghoti.io/shape-scene/stroke.h>

#include <string.h>

#define PI 3.14159265358979323846
#define DEG (180.0 / PI)

static double normalize_deg(double d) {
  while (d < 0.0) {
    d += 360.0;
  }
  while (d >= 360.0) {
    d -= 360.0;
  }
  return d;
}

void gshdxf_ent_hatch_begin(Gshdxf_Run * run, int32_t layer, const Gshdxf_Color * color, size_t path_count,
    const Gshdxf_Hatch_Def * def) {
  Gshdxf_Buf * b = &run->body;
  gshdxf_ent_common(run, "HATCH", layer, color, NULL);
  if (def && def->lineweight) {
    gshdxf_tag_int(b, 370, def->lineweight);
  }
  gshdxf_tag_str(b, 100, "AcDbHatch");
  gshdxf_tag_real(b, 10, 0.0);
  gshdxf_tag_real(b, 20, 0.0);
  gshdxf_tag_real(b, 30, 0.0);
  gshdxf_tag_real(b, 210, 0.0);
  gshdxf_tag_real(b, 220, 0.0);
  gshdxf_tag_real(b, 230, 1.0);
  gshdxf_tag_str(b, 2, def ? "GSHDXF" : "SOLID");
  gshdxf_tag_int(b, 70, def ? 0 : 1);
  gshdxf_tag_int(b, 71, 0);
  gshdxf_tag_int(b, 91, (long long)path_count);
}

void gshdxf_ent_hatch_end(Gshdxf_Run * run, const Gshdxf_Hatch_Def * def) {
  Gshdxf_Buf * b = &run->body;
  gshdxf_tag_int(b, 75, def ? def->style : 0); /* 0 normal: odd parity from the outside in; 1 outermost loops; 2 everything inside them */
  gshdxf_tag_int(b, 76, 1);                    /* predefined pattern type */
  if (def) {
    gshdxf_tag_real(b, 52, 0.0); /* the pattern's own angle and scale are identity: the lines carry the whole map */
    gshdxf_tag_real(b, 41, 1.0);
    gshdxf_tag_int(b, 77, 0);
    gshdxf_tag_int(b, 78, (long long)def->count);
    for (size_t i = 0; i < def->count; i++) {
      const Gshdxf_Pattern_Line * l = &def->lines[i];
      gshdxf_tag_real(b, 53, l->angle_deg);
      gshdxf_tag_real(b, 43, l->base_x);
      gshdxf_tag_real(b, 44, l->base_y);
      gshdxf_tag_real(b, 45, l->offset_x);
      gshdxf_tag_real(b, 46, l->offset_y);
      gshdxf_tag_int(b, 79, (long long)l->count);
      for (size_t k = 0; k < l->count; k++) {
        gshdxf_tag_real(b, 49, l->dashes[k]);
      }
    }
  }
  gshdxf_tag_int(b, 98, 0); /* no seed points */
}

/* --- a hatch fill's pattern ------------------------------------------------------------------ */

/** The lineweights a DXF file has, in hundredths of a millimetre (group 370). */
static int lineweight_exists(long w) {
  static const long ok[] = {0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90, 100, 106, 120, 140, 158, 200, 211};
  for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) {
    if (ok[i] == w) {
      return 1;
    }
  }
  return 0;
}

static double millimeters_per(uint32_t unit) {
  switch (unit) {
    case GSHSCENE_UNIT_INCH:
      return 25.4;
    case GSHSCENE_UNIT_POINT:
      return 25.4 / 72.0;
    case GSHSCENE_UNIT_PIXEL:
      return 25.4 / 96.0; /* a CSS pixel */
    default:
      return 1.0;
  }
}

void gshdxf_hatch_def_free(const GSHSCENE_Allocator * alloc, Gshdxf_Hatch_Def * def) {
  for (size_t i = 0; i < def->count; i++) {
    alloc->free_fn(alloc->ctx, def->lines[i].dashes);
  }
  alloc->free_fn(alloc->ctx, def->lines);
  def->lines = NULL;
  def->count = 0;
}

GSHSCENE_Result gshdxf_hatch_define(Gshdxf_Run * run, const GSHSCENE_Item * item, const GSHGEOM_Map * composed,
    Gshdxf_Hatch_Def * def, Gshdxf_Color * color, GSHSCENE_Reason * refused) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  memset(def, 0, sizeof *def);
  *refused = 0;
  GSHSCENE_Hatch hatch;
  GSHSCENE_Stroke_Style st;
  if (gshscene_resource_hatch(item->paint.resource, &hatch) != GSHSCENE_OK ||
      gshscene_resource_stroke_style(hatch.style, &st) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  /* The pen.  A DXF hatch has no geometric width: its lines are drawn with the entity's lineweight. */
  GSHGEOM_Map c;
  if (gshgeom_map_compose(composed, &hatch.map, &c) != GSHGEOM_OK) {
    *refused = GSHSCENE_REASON_RESOURCE_LIMIT;
    return GSHSCENE_OK;
  }
  double scale = gmath_hypot(composed->m[0][0], composed->m[1][0]); /* the item's map is a similarity when the plan let a local width through */
  double mm = st.width * scale * millimeters_per(run->job->target.unit);
  double hundredths = mm * 100.0;
  long w = (long)(hundredths + 0.5);
  if (st.dash_count != 0 || st.width_profile || st.alignment != GSHSCENE_STROKE_ALIGN_CENTER ||
      st.cap != GSHSCENE_STROKE_CAP_BUTT || st.width_space != GSHSCENE_STROKE_WIDTH_LOCAL ||
      !lineweight_exists(w) || gmath_hypot(hundredths - (double)w, 0.0) > 1e-9 * (hundredths > 1.0 ? hundredths : 1.0)) {
    *refused = GSHSCENE_REASON_STROKE_STYLE;
    return GSHSCENE_OK;
  }
  def->lineweight = (int)w;
  def->style = (int)hatch.nesting;
  /* The ink, with the fill's alpha multiplier (hatch.h: the paint's alpha). */
  GSHSCENE_Paint ink = hatch.ink;
  ink.rgba[3] *= item->paint.rgba[3];
  GSHSCENE_Result r = gshdxf_color_resolve(&ink, run->job->request.list, &run->job->target_space, run->opacity,
      run->sink->config.color_mode, color);
  if (r != GSHSCENE_OK) {
    if (r == GSHSCENE_ERR_OOM) {
      return r;
    }
    *refused = GSHSCENE_REASON_PALETTE_ENTRY;
    return GSHSCENE_OK;
  }
  /* The families, carried through the map `c` of hatch space to DXF space.  A family whose spacing is 0 draws nothing (HX9). */
  def->lines = a->calloc_fn(a->ctx, hatch.family_count, sizeof *def->lines);
  if (!def->lines) {
    return GSHSCENE_ERR_OOM;
  }
  double k = gshdxf_radians_per((GSHGEOM_Angle_Unit)hatch.angle_unit);
  for (size_t f = 0; f < hatch.family_count; f++) {
    const GSHSCENE_Hatch_Family * fam = &hatch.families[f];
    if (fam->offset_across == 0.0) {
      continue;
    }
    for (size_t d = 0; d < fam->dash_count; d++) {
      if (fam->dashes[d] == 0.0) {
        *refused = GSHSCENE_REASON_STROKE_STYLE; /* a dot: a butt-capped line draws nothing of it, a pattern draws a point */
        gshdxf_hatch_def_free(a, def);
        return GSHSCENE_OK;
      }
    }
    double th = fam->angle * k;
    GSHGEOM_Point u = {gmath_cos(th), gmath_sin(th), 0.0};
    GSHGEOM_Point v = {fam->offset_along * u.x - fam->offset_across * u.y, fam->offset_along * u.y + fam->offset_across * u.x, 0.0};
    GSHGEOM_Point o = {fam->origin_x, fam->origin_y, 0.0};
    GSHGEOM_Point u2;
    GSHGEOM_Point v2;
    GSHGEOM_Point o2;
    if (gshgeom_map_apply_vector(&c, u, &u2) != GSHGEOM_OK || gshgeom_map_apply_vector(&c, v, &v2) != GSHGEOM_OK ||
        gshgeom_map_apply_point(&c, o, &o2) != GSHGEOM_OK) {
      *refused = GSHSCENE_REASON_RESOURCE_LIMIT;
      gshdxf_hatch_def_free(a, def);
      return GSHSCENE_OK;
    }
    double lu = gmath_hypot(u2.x, u2.y);
    Gshdxf_Pattern_Line * l = &def->lines[def->count];
    l->angle_deg = gmath_atan2(u2.y, u2.x) * DEG;
    l->base_x = o2.x;
    l->base_y = o2.y;
    l->offset_x = (v2.x * u2.x + v2.y * u2.y) / lu;
    l->offset_y = (-v2.x * u2.y + v2.y * u2.x) / lu;
    l->count = fam->dash_count;
    if (fam->dash_count) {
      l->dashes = a->malloc_fn(a->ctx, fam->dash_count * sizeof *l->dashes);
      if (!l->dashes) {
        def->count++;
        gshdxf_hatch_def_free(a, def);
        return GSHSCENE_ERR_OOM;
      }
      for (size_t d = 0; d < fam->dash_count; d++) {
        l->dashes[d] = fam->dashes[d] * lu;
      }
    }
    def->count++;
  }
  return GSHSCENE_OK;
}

static int polyline_form(const Gshdxf_Geom * g, const Gshdxf_Sub * sub) {
  for (size_t k = 0; k < sub->count; k++) {
    const Gshdxf_Seg * s = &g->segs[sub->first + k];
    if (s->kind == GSHDXF_SEG_CURVE || (s->kind == GSHDXF_SEG_ARC && !gshdxf_seg_circular(s))) {
      return 0;
    }
  }
  return 1;
}

static void polyline_path(Gshdxf_Run * run, const Gshdxf_Geom * g, const Gshdxf_Sub * sub, int external) {
  Gshdxf_Buf * b = &run->body;
  /* The vertices, each with its bulge; an arc past a half turn is two. */
  size_t count = 0;
  int any_bulge = 0;
  /* A loop whose last segment does not end where it began gets one more vertex, so that the closing line starts at that end. */
  const Gshdxf_Seg * tail = &g->segs[sub->first + sub->count - 1];
  int open_end = tail->b.x != sub->start.x || tail->b.y != sub->start.y;
  for (size_t k = 0; k < sub->count; k++) {
    const Gshdxf_Seg * s = &g->segs[sub->first + k];
    if (s->kind == GSHDXF_SEG_ARC) {
      GSHGEOM_Point c;
      double r;
      double sweep;
      gshdxf_seg_circle(s, &c, &r, &sweep);
      count += (sweep > PI || sweep < -PI) ? 2 : 1;
      any_bulge = 1;
    } else {
      count++;
    }
  }
  count += open_end ? 1 : 0;
  gshdxf_tag_int(b, 92, (external ? 1 : 0) | 2);
  gshdxf_tag_int(b, 72, any_bulge);
  gshdxf_tag_int(b, 73, 1);
  gshdxf_tag_int(b, 93, (long long)count);
  for (size_t k = 0; k < sub->count; k++) {
    const Gshdxf_Seg * s = &g->segs[sub->first + k];
    double bulge = 0.0;
    int split = 0;
    GSHGEOM_Point mid = {0, 0, 0};
    if (s->kind == GSHDXF_SEG_ARC) {
      GSHGEOM_Point c;
      double r;
      double sweep;
      gshdxf_seg_circle(s, &c, &r, &sweep);
      split = sweep > PI || sweep < -PI;
      bulge = gmath_tan((split ? sweep / 2.0 : sweep) / 4.0);
      if (split) {
        double kk = gshdxf_radians_per(s->arc.unit);
        double t = s->arc.t0 * kk + s->arc.sweep * kk / 2.0;
        mid.x = s->arc.center.x + s->arc.u.x * gmath_cos(t) + s->arc.v.x * gmath_sin(t);
        mid.y = s->arc.center.y + s->arc.u.y * gmath_cos(t) + s->arc.v.y * gmath_sin(t);
      }
    }
    gshdxf_tag_real(b, 10, s->a.x);
    gshdxf_tag_real(b, 20, s->a.y);
    gshdxf_run_extend(run, s->a.x, s->a.y);
    if (any_bulge) {
      gshdxf_tag_real(b, 42, bulge);
    }
    if (split) {
      gshdxf_tag_real(b, 10, mid.x);
      gshdxf_tag_real(b, 20, mid.y);
      gshdxf_tag_real(b, 42, bulge);
      gshdxf_run_extend(run, mid.x, mid.y);
    }
  }
  if (open_end) {
    gshdxf_tag_real(b, 10, tail->b.x);
    gshdxf_tag_real(b, 20, tail->b.y);
    gshdxf_run_extend(run, tail->b.x, tail->b.y);
    if (any_bulge) {
      gshdxf_tag_real(b, 42, 0.0);
    }
  }
  gshdxf_tag_int(b, 97, 0);
}

/** The angle of @p p about @p c, in degrees counterclockwise from +x, in [0, 360). */
static double angle_deg(GSHGEOM_Point c, GSHGEOM_Point p) {
  return normalize_deg(gmath_atan2(p.y - c.y, p.x - c.x) * DEG);
}

static void arc_edge(Gshdxf_Run * run, const Gshdxf_Seg * s) {
  Gshdxf_Buf * b = &run->body;
  GSHGEOM_Point c;
  double r;
  double sweep;
  gshdxf_seg_circle(s, &c, &r, &sweep);
  int ccw = sweep >= 0.0;
  double mag = (ccw ? sweep : -sweep);
  /* The counterclockwise arc the edge covers: from its start for a counterclockwise edge, from its end for a clockwise one.
   * (A full turn is a loop of its own, a polyline path, and never reaches here: with another segment the loop would touch
   * itself and the fill would be refused.) */
  double start_ccw = angle_deg(c, ccw ? s->a : s->b);
  double end_ccw = start_ccw + mag * DEG;
  double written_start = normalize_deg(ccw ? start_ccw : 360.0 - end_ccw);
  double written_end = normalize_deg(ccw ? end_ccw : 360.0 - start_ccw);
  gshdxf_tag_int(b, 72, 2);
  gshdxf_tag_real(b, 10, c.x);
  gshdxf_tag_real(b, 20, c.y);
  gshdxf_tag_real(b, 40, r);
  gshdxf_tag_real(b, 50, written_start);
  gshdxf_tag_real(b, 51, written_end);
  gshdxf_tag_int(b, 73, ccw ? 1 : 0);
  gshdxf_run_extend(run, c.x - r, c.y - r);
  gshdxf_run_extend(run, c.x + r, c.y + r);
}

static void ellipse_edge(Gshdxf_Run * run, const Gshdxf_Seg * s) {
  Gshdxf_Buf * b = &run->body;
  const GSHGEOM_Arc * a = &s->arc;
  double uu = a->u.x * a->u.x + a->u.y * a->u.y;
  double vv = a->v.x * a->v.x + a->v.y * a->v.y;
  double uv = a->u.x * a->v.x + a->u.y * a->v.y;
  double phi = 0.5 * gmath_atan2(2.0 * uv, uu - vv);
  double cp = gmath_cos(phi);
  double sp = gmath_sin(phi);
  GSHGEOM_Point m = {a->u.x * cp + a->v.x * sp, a->u.y * cp + a->v.y * sp, 0.0};
  GSHGEOM_Point n = {-a->u.x * sp + a->v.x * cp, -a->u.y * sp + a->v.y * cp, 0.0};
  /* 2 phi is the direction of (|u|^2 - |v|^2, 2 u.v), which is where |P(t)|^2 is greatest: m is the major semi-axis. */
  double lm = gmath_hypot(m.x, m.y);
  double ln = gmath_hypot(n.x, n.y);
  double ratio = ln / lm;
  int mirrored = (m.x * n.y - m.y * n.x) < 0.0;
  double k = gshdxf_radians_per(a->unit);
  double t0 = a->t0 * k;
  double t1 = t0 + a->sweep * k;
  double ta = t0 < t1 ? t0 : t1;
  double tb = t0 < t1 ? t1 : t0;
  double sa = mirrored ? phi - tb : ta - phi;
  double span = tb - ta;
  int forward = (a->sweep >= 0.0) != mirrored; /* the traversal runs the way the parameter grows */
  double start_ccw;
  double end_ccw;
  if (span >= 2.0 * PI) {
    start_ccw = 0.0;
    end_ccw = 360.0;
  } else {
    start_ccw = normalize_deg(sa * DEG);
    end_ccw = start_ccw + span * DEG;
  }
  double written_start = forward ? start_ccw : 360.0 - end_ccw;
  double written_end = forward ? end_ccw : 360.0 - start_ccw;
  if (span < 2.0 * PI) {
    written_start = normalize_deg(written_start);
    written_end = normalize_deg(written_end);
  }
  gshdxf_tag_int(b, 72, 3);
  gshdxf_tag_real(b, 10, a->center.x);
  gshdxf_tag_real(b, 20, a->center.y);
  gshdxf_tag_real(b, 11, m.x);
  gshdxf_tag_real(b, 21, m.y);
  gshdxf_tag_real(b, 40, ratio);
  gshdxf_tag_real(b, 50, written_start);
  gshdxf_tag_real(b, 51, written_end);
  gshdxf_tag_int(b, 73, forward ? 1 : 0);
  gshdxf_run_extend(run, a->center.x - lm, a->center.y - lm);
  gshdxf_run_extend(run, a->center.x + lm, a->center.y + lm);
}

static void spline_edge(Gshdxf_Run * run, const Gshdxf_Seg * s) {
  Gshdxf_Buf * b = &run->body;
  const GSHGEOM_Curve * c = &s->curve;
  int n = gshgeom_curve_point_count(c->kind);
  int rational = c->kind == GSHGEOM_CURVE_RATIONAL_QUADRATIC || c->kind == GSHGEOM_CURVE_RATIONAL_CUBIC;
  int degree = n - 1;
  gshdxf_tag_int(b, 72, 4);
  gshdxf_tag_int(b, 94, degree);
  gshdxf_tag_int(b, 73, rational);
  gshdxf_tag_int(b, 74, 0);
  gshdxf_tag_int(b, 95, 2 * n);
  gshdxf_tag_int(b, 96, n);
  for (int i = 0; i < n; i++) {
    gshdxf_tag_real(b, 40, 0.0);
  }
  for (int i = 0; i < n; i++) {
    gshdxf_tag_real(b, 40, 1.0);
  }
  for (int i = 0; i < n; i++) {
    gshdxf_tag_real(b, 10, c->p[i].x);
    gshdxf_tag_real(b, 20, c->p[i].y);
    if (rational) {
      gshdxf_tag_real(b, 42, c->w[i]);
    }
    gshdxf_run_extend(run, c->p[i].x, c->p[i].y);
  }
  gshdxf_tag_int(b, 97, 0);
}

static void edge_path(Gshdxf_Run * run, const Gshdxf_Geom * g, const Gshdxf_Sub * sub, int external) {
  Gshdxf_Buf * b = &run->body;
  /* The segments, and the closing line a fill closes the loop with when the path does not. */
  const Gshdxf_Seg * last = &g->segs[sub->first + sub->count - 1];
  int closing = last->b.x != sub->start.x || last->b.y != sub->start.y;
  gshdxf_tag_int(b, 92, external ? 1 : 0);
  gshdxf_tag_int(b, 93, (long long)(sub->count + (closing ? 1 : 0)));
  for (size_t k = 0; k < sub->count; k++) {
    const Gshdxf_Seg * s = &g->segs[sub->first + k];
    if (s->kind == GSHDXF_SEG_LINE) {
      gshdxf_tag_int(b, 72, 1);
      gshdxf_tag_real(b, 10, s->a.x);
      gshdxf_tag_real(b, 20, s->a.y);
      gshdxf_tag_real(b, 11, s->b.x);
      gshdxf_tag_real(b, 21, s->b.y);
      gshdxf_run_extend(run, s->a.x, s->a.y);
      gshdxf_run_extend(run, s->b.x, s->b.y);
    } else if (s->kind == GSHDXF_SEG_ARC && gshdxf_seg_circular(s)) {
      arc_edge(run, s);
    } else if (s->kind == GSHDXF_SEG_ARC) {
      ellipse_edge(run, s);
    } else {
      spline_edge(run, s);
    }
  }
  if (closing) {
    gshdxf_tag_int(b, 72, 1);
    gshdxf_tag_real(b, 10, last->b.x);
    gshdxf_tag_real(b, 20, last->b.y);
    gshdxf_tag_real(b, 11, sub->start.x);
    gshdxf_tag_real(b, 21, sub->start.y);
  }
  gshdxf_tag_int(b, 97, 0);
}

void gshdxf_ent_hatch_path(Gshdxf_Run * run, const Gshdxf_Geom * g, const Gshdxf_Sub * sub, int external) {
  if (polyline_form(g, sub)) {
    polyline_path(run, g, sub, external);
  } else {
    edge_path(run, g, sub, external);
  }
}
