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

void gshdxf_ent_hatch_begin(Gshdxf_Run * run, int32_t layer, const Gshdxf_Color * color, size_t path_count) {
  Gshdxf_Buf * b = &run->body;
  gshdxf_ent_common(run, "HATCH", layer, color, NULL);
  gshdxf_tag_str(b, 100, "AcDbHatch");
  gshdxf_tag_real(b, 10, 0.0);
  gshdxf_tag_real(b, 20, 0.0);
  gshdxf_tag_real(b, 30, 0.0);
  gshdxf_tag_real(b, 210, 0.0);
  gshdxf_tag_real(b, 220, 0.0);
  gshdxf_tag_real(b, 230, 1.0);
  gshdxf_tag_str(b, 2, "SOLID");
  gshdxf_tag_int(b, 70, 1);
  gshdxf_tag_int(b, 71, 0);
  gshdxf_tag_int(b, 91, (long long)path_count);
}

void gshdxf_ent_hatch_end(Gshdxf_Run * run) {
  Gshdxf_Buf * b = &run->body;
  gshdxf_tag_int(b, 75, 0); /* normal style: odd parity from the outside in */
  gshdxf_tag_int(b, 76, 1); /* predefined pattern type */
  gshdxf_tag_int(b, 98, 0); /* no seed points */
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
