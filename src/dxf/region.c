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
 * Whether a fill can be a HATCH exactly.
 *
 * A HATCH is its boundary loops filled by odd parity (nested loops alternate), and its loops must be closed, simple and
 * must not cross or touch one another.  The scene's fill is by a winding rule over any loops.  The two are the same region
 * exactly when the loops are simple and apart and, under the nonzero rule, each loop wound opposite to the loop that
 * immediately contains it (then the winding number at a point is 0 or one sign of 1 and "nonzero" is "odd").  This module
 * decides that, and says no (the item is refused, `REGION`) whenever it cannot prove it:
 *
 * - each loop is flattened at a tolerance `tau` of 2^-14 of the path's diagonal (a parameter: an expansion's polygons use 2^-40) (lines are themselves; arcs by their angle;
 *   polynomial curves until their inner control points are within `tau` of the chord; rational curves at 128 uniform
 *   parameters, the one sampled case);
 * - two edges that are not neighbors in one loop must be farther apart than 4 `tau`.  Curves lie within `tau` of their
 *   chords, so curves whose chords are that far apart do not touch.  (A spike, an edge that folds back over its neighbor,
 *   puts a vertex on a non-neighbor edge and fails this test too.)
 * - containment is decided on a vertex of the inner loop (separated loops cannot cross, so one vertex decides) and the
 *   orientation by the shoelace sum.
 *
 * It is a sufficient test, not a necessary one: a fill whose loops pass it is exactly the HATCH; one that fails may still
 * be a valid region, and is refused rather than written approximately.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "region.h"

#include <ghoti.io/math/math.h>
#include <ghoti.io/shape-geometry/orient.h>

#include <string.h>

#define MAX_EDGES 4096
#define RATIONAL_SAMPLES 128
#define PI 3.14159265358979323846

typedef struct Pt {
  double x, y;
} Pt;

typedef struct Flat {
  Pt * pts;
  size_t count;
  size_t capacity;
  int failed;
} Flat;

static void flat_push(Flat * f, const GSHSCENE_Allocator * a, Pt p) {
  if (f->failed) {
    return;
  }
  if (f->count == f->capacity) {
    size_t cap = f->capacity ? f->capacity * 2 : 64;
    Pt * g = a->realloc_fn(a->ctx, f->pts, cap * sizeof *g);
    if (!g) {
      f->failed = 1;
      return;
    }
    f->pts = g;
    f->capacity = cap;
  }
  f->pts[f->count++] = p;
}

static double dist_point_segment(Pt p, Pt a, Pt b) {
  double dx = b.x - a.x;
  double dy = b.y - a.y;
  double l2 = dx * dx + dy * dy;
  double t = l2 > 0.0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2 : 0.0;
  if (t < 0.0) {
    t = 0.0;
  } else if (t > 1.0) {
    t = 1.0;
  }
  return gmath_hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}

static int orient(Pt a, Pt b, Pt c) {
  int s = 0;
  GSHGEOM_Point pa = {a.x, a.y, 0.0};
  GSHGEOM_Point pb = {b.x, b.y, 0.0};
  GSHGEOM_Point pc = {c.x, c.y, 0.0};
  gshgeom_orient2d(pa, pb, pc, &s);
  return s;
}

/** The least distance between two segments (0 when they cross or touch). */
static double dist_segments(Pt a, Pt b, Pt c, Pt d) {
  int o1 = orient(a, b, c);
  int o2 = orient(a, b, d);
  int o3 = orient(c, d, a);
  int o4 = orient(c, d, b);
  if (o1 * o2 < 0 && o3 * o4 < 0) {
    return 0.0;
  }
  double m = dist_point_segment(a, c, d);
  double t = dist_point_segment(b, c, d);
  if (t < m) {
    m = t;
  }
  t = dist_point_segment(c, a, b);
  if (t < m) {
    m = t;
  }
  t = dist_point_segment(d, a, b);
  return t < m ? t : m;
}

static void flatten_curve(Flat * f, const GSHSCENE_Allocator * a, const GSHGEOM_Curve * c, double tau, int depth) {
  int n = gshgeom_curve_point_count(c->kind);
  int rational = c->kind == GSHGEOM_CURVE_RATIONAL_QUADRATIC || c->kind == GSHGEOM_CURVE_RATIONAL_CUBIC;
  if (rational) {
    for (int i = 1; i <= RATIONAL_SAMPLES; i++) {
      double t = (double)i / RATIONAL_SAMPLES;
      double num[2] = {0.0, 0.0};
      double den = 0.0;
      double mt = 1.0 - t;
      double b[4];
      if (n == 3) {
        b[0] = mt * mt;
        b[1] = 2.0 * mt * t;
        b[2] = t * t;
      } else {
        b[0] = mt * mt * mt;
        b[1] = 3.0 * mt * mt * t;
        b[2] = 3.0 * mt * t * t;
        b[3] = t * t * t;
      }
      for (int k = 0; k < n; k++) {
        num[0] += b[k] * c->w[k] * c->p[k].x;
        num[1] += b[k] * c->w[k] * c->p[k].y;
        den += b[k] * c->w[k];
      }
      Pt p = {num[0] / den, num[1] / den};
      flat_push(f, a, p);
    }
    return;
  }
  /* A polynomial curve: flat when its inner control points are within tau of the chord. */
  Pt p0 = {c->p[0].x, c->p[0].y};
  Pt pe = {c->p[n - 1].x, c->p[n - 1].y};
  double worst = 0.0;
  for (int k = 1; k < n - 1; k++) {
    Pt q = {c->p[k].x, c->p[k].y};
    double d = dist_point_segment(q, p0, pe);
    if (d > worst) {
      worst = d;
    }
  }
  if (worst <= tau || depth >= 20) {
    flat_push(f, a, pe);
    return;
  }
  /* de Casteljau at 1/2 */
  GSHGEOM_Point left[4];
  GSHGEOM_Point right[4];
  GSHGEOM_Point w[4][4];
  for (int k = 0; k < n; k++) {
    w[0][k] = c->p[k];
  }
  for (int r = 1; r < n; r++) {
    for (int k = 0; k < n - r; k++) {
      w[r][k].x = 0.5 * (w[r - 1][k].x + w[r - 1][k + 1].x);
      w[r][k].y = 0.5 * (w[r - 1][k].y + w[r - 1][k + 1].y);
      w[r][k].z = 0.0;
    }
  }
  for (int k = 0; k < n; k++) {
    left[k] = w[k][0];
    right[k] = w[n - 1 - k][k];
  }
  GSHGEOM_Curve l = *c;
  GSHGEOM_Curve r = *c;
  for (int k = 0; k < n; k++) {
    l.p[k] = left[k];
    r.p[k] = right[k];
  }
  flatten_curve(f, a, &l, tau, depth + 1);
  flatten_curve(f, a, &r, tau, depth + 1);
}

static void flatten_arc(Flat * f, const GSHSCENE_Allocator * a, const GSHGEOM_Arc * arc, double tau) {
  double k = gshdxf_radians_per(arc->unit);
  double sweep = arc->sweep * k;
  double t0 = arc->t0 * k;
  double ru = gmath_hypot(arc->u.x, arc->u.y);
  double rv = gmath_hypot(arc->v.x, arc->v.y);
  double r = ru > rv ? ru : rv;
  double step = r > 0.0 ? gmath_sqrt(8.0 * tau / r) : 1.0;
  if (!(step > 0.0) || step > PI / 4.0) {
    step = PI / 4.0;
  }
  double mag = sweep < 0.0 ? -sweep : sweep;
  double nd = mag / step;
  int n = nd > 4096.0 ? 4096 : (int)nd + 1;
  if (n < 8) {
    n = 8;
  }
  for (int i = 1; i <= n; i++) {
    double t = t0 + sweep * ((double)i / n);
    Pt p = {arc->center.x + arc->u.x * gmath_cos(t) + arc->v.x * gmath_sin(t),
        arc->center.y + arc->u.y * gmath_cos(t) + arc->v.y * gmath_sin(t)};
    if (i == n) {
      p.x = arc->end.x;
      p.y = arc->end.y;
    }
    flat_push(f, a, p);
  }
}

static double shoelace(const Pt * p, size_t n) {
  double s = 0.0;
  for (size_t i = 0; i < n; i++) {
    const Pt * a = &p[i];
    const Pt * b = &p[(i + 1) % n];
    s += a->x * b->y - b->x * a->y;
  }
  return s / 2.0;
}

static int inside(Pt q, const Pt * p, size_t n) {
  int in = 0;
  for (size_t i = 0; i < n; i++) {
    Pt a = p[i];
    Pt b = p[(i + 1) % n];
    if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) * (b.x - a.x) / (b.y - a.y)) {
      in = !in;
    }
  }
  return in;
}

void gshdxf_region_free(Gshdxf_Region * r) {
  if (r->alloc) {
    r->alloc->free_fn(r->alloc->ctx, r->loops);
  }
  r->loops = NULL;
  r->count = 0;
}

Gshdxf_Verdict gshdxf_region_analyze(Gshdxf_Region * out, const GSHSCENE_Allocator * alloc, const Gshdxf_Geom * g,
    GSHGEOM_Fill_Rule rule, double tau_ratio) {
  memset(out, 0, sizeof *out);
  out->alloc = alloc;
  if (g->sub_count == 0) {
    return GSHDXF_REGION_EXACT;
  }
  /* The path's extent: tau is a ratio of its diagonal. */
  double lo[2] = {1e300, 1e300};
  double hi[2] = {-1e300, -1e300};
  for (size_t i = 0; i < g->sub_count; i++) {
    const Gshdxf_Sub * s = &g->subs[i];
    double xs[1] = {s->start.x};
    double ys[1] = {s->start.y};
    if (xs[0] < lo[0]) lo[0] = xs[0];
    if (xs[0] > hi[0]) hi[0] = xs[0];
    if (ys[0] < lo[1]) lo[1] = ys[0];
    if (ys[0] > hi[1]) hi[1] = ys[0];
    for (size_t k = 0; k < s->count; k++) {
      const Gshdxf_Seg * seg = &g->segs[s->first + k];
      Pt pts[5];
      size_t np = 0;
      pts[np++] = (Pt){seg->b.x, seg->b.y};
      if (seg->kind == GSHDXF_SEG_CURVE) {
        for (int c = 0; c < gshgeom_curve_point_count(seg->curve.kind); c++) {
          pts[np++] = (Pt){seg->curve.p[c].x, seg->curve.p[c].y};
        }
      } else if (seg->kind == GSHDXF_SEG_ARC) {
        double ru = gmath_hypot(seg->arc.u.x, seg->arc.u.y);
        double rv = gmath_hypot(seg->arc.v.x, seg->arc.v.y);
        double r = ru > rv ? ru : rv;
        pts[np++] = (Pt){seg->arc.center.x - r, seg->arc.center.y - r};
        pts[np++] = (Pt){seg->arc.center.x + r, seg->arc.center.y + r};
      }
      for (size_t q = 0; q < np; q++) {
        if (pts[q].x < lo[0]) lo[0] = pts[q].x;
        if (pts[q].x > hi[0]) hi[0] = pts[q].x;
        if (pts[q].y < lo[1]) lo[1] = pts[q].y;
        if (pts[q].y > hi[1]) hi[1] = pts[q].y;
      }
    }
  }
  double diag = gmath_hypot(hi[0] - lo[0], hi[1] - lo[1]);
  if (!(diag > 0.0)) {
    return GSHDXF_REGION_EXACT; /* a point: nothing is covered */
  }
  double tau = diag * tau_ratio;
  double margin = 4.0 * tau;

  /* Every loop, flattened (closed implicitly, as a fill closes it). */
  Flat flat;
  memset(&flat, 0, sizeof flat);
  Gshdxf_Loop * loops = alloc->calloc_fn(alloc->ctx, g->sub_count, sizeof *loops);
  if (!loops) {
    return GSHDXF_REGION_OOM;
  }
  out->loops = loops;
  size_t n = 0;
  size_t edges = 0;
  for (size_t i = 0; i < g->sub_count; i++) {
    const Gshdxf_Sub * s = &g->subs[i];
    Gshdxf_Loop * l = &loops[n]; /* a lone move is a loop of one point, which covers nothing and is skipped below */
    l->sub = i;
    l->first = flat.count;
    flat_push(&flat, alloc, (Pt){s->start.x, s->start.y});
    for (size_t k = 0; k < s->count; k++) {
      const Gshdxf_Seg * seg = &g->segs[s->first + k];
      if (seg->kind == GSHDXF_SEG_LINE) {
        flat_push(&flat, alloc, (Pt){seg->b.x, seg->b.y});
      } else if (seg->kind == GSHDXF_SEG_ARC) {
        flatten_arc(&flat, alloc, &seg->arc, tau);
      } else {
        flatten_curve(&flat, alloc, &seg->curve, tau, 0);
      }
    }
    if (flat.failed) {
      alloc->free_fn(alloc->ctx, flat.pts);
      return GSHDXF_REGION_OOM;
    }
    /* Points closer than a sixteenth of a tolerance are one point for this test (a path that comes back to its start to within
     * rounding would otherwise have a loop edge of no length between two edges that touch it); a loop that returns to its start
     * does not repeat the point.  Only the test's copy is changed: what is written is the path as it is. */
    {
      double eps = tau / 16.0;
      size_t w = l->first;
      for (size_t k = l->first; k < flat.count; k++) {
        if (w > l->first && gmath_hypot(flat.pts[k].x - flat.pts[w - 1].x, flat.pts[k].y - flat.pts[w - 1].y) <= eps) {
          continue;
        }
        flat.pts[w++] = flat.pts[k];
      }
      flat.count = w;
      while (flat.count - l->first > 1 &&
          gmath_hypot(flat.pts[flat.count - 1].x - flat.pts[l->first].x, flat.pts[flat.count - 1].y - flat.pts[l->first].y) <= eps) {
        flat.count--;
      }
    }
    l->count = flat.count - l->first;
    edges += l->count;
    if (edges > MAX_EDGES) {
      alloc->free_fn(alloc->ctx, flat.pts);
      return GSHDXF_REGION_TOO_LARGE;
    }
    n++;
  }
  out->count = n;
  Gshdxf_Verdict verdict = GSHDXF_REGION_EXACT;
  /* Areas, and the loops that cover nothing. */
  for (size_t i = 0; i < n; i++) {
    Gshdxf_Loop * l = &loops[i];
    l->area = l->count >= 3 ? shoelace(flat.pts + l->first, l->count) : 0.0;
    /* A loop whose points are all on one line (decided exactly) covers nothing, whatever its shoelace sum says. */
    if (l->count >= 3) {
      const Pt * p = flat.pts + l->first;
      size_t second = 1;
      while (second < l->count && p[second].x == p[0].x && p[second].y == p[0].y) {
        second++;
      }
      int flat_line = 1;
      for (size_t k = second + 1; second < l->count && k < l->count; k++) {
        if (orient(p[0], p[second], p[k]) != 0) {
          flat_line = 0;
          break;
        }
      }
      if (flat_line) {
        l->skip = 1;
        l->area = 0.0;
      }
    } else {
      l->skip = 1;
    }
  }
  /* Simple and apart. */
  for (size_t i = 0; i < n && verdict == GSHDXF_REGION_EXACT; i++) {
    const Pt * pi = flat.pts + loops[i].first;
    size_t ci = loops[i].count;
    if (loops[i].skip) {
      continue; /* a loop that covers nothing is not written, and is not tested */
    }
    for (size_t e = 0; e < ci && verdict == GSHDXF_REGION_EXACT; e++) {
      Pt a = pi[e];
      Pt b = pi[(e + 1) % ci];
      for (size_t j = i; j < n && verdict == GSHDXF_REGION_EXACT; j++) {
        const Pt * pj = flat.pts + loops[j].first;
        size_t cj = loops[j].count;
        if (loops[j].skip) {
          continue;
        }
        for (size_t f = (j == i ? e + 1 : 0); f < cj; f++) {
          if (j == i) {
            /* Not neighbors: not the same edge, and neither adjacent (including around the closing edge). */
            if (f == e || (f + 1) % ci == e || (e + 1) % ci == f) {
              continue;
            }
          }
          Pt c2 = pj[f];
          Pt d2 = pj[(f + 1) % cj];
          if (dist_segments(a, b, c2, d2) <= margin) {
            verdict = GSHDXF_REGION_NOT_EXACT;
            break;
          }
        }
      }
    }
  }
  if (verdict == GSHDXF_REGION_EXACT) {
    /* Containment (one vertex decides), depth and the orientation rule. */
    for (size_t i = 0; i < n; i++) {
      if (loops[i].skip) {
        continue;
      }
      Pt q = flat.pts[loops[i].first];
      int depth = 0;
      long parent = -1;
      int parent_depth = -1;
      for (size_t j = 0; j < n; j++) {
        if (j == i || loops[j].skip) {
          continue;
        }
        if (inside(q, flat.pts + loops[j].first, loops[j].count)) {
          depth++;
        }
      }
      loops[i].depth = depth;
      for (size_t j = 0; j < n; j++) {
        if (j == i || loops[j].skip || !inside(q, flat.pts + loops[j].first, loops[j].count)) {
          continue;
        }
        /* The container with the most containers of its own is the innermost. */
        int dj = 0;
        Pt qj = flat.pts[loops[j].first];
        for (size_t k = 0; k < n; k++) {
          if (k != j && !loops[k].skip && inside(qj, flat.pts + loops[k].first, loops[k].count)) {
            dj++;
          }
        }
        if (dj > parent_depth) {
          parent_depth = dj;
          parent = (long)j;
        }
      }
      if (parent >= 0 && rule == GSHGEOM_FILL_NONZERO && (loops[i].area > 0.0) == (loops[(size_t)parent].area > 0.0)) {
        verdict = GSHDXF_REGION_NOT_EXACT; /* a loop wound as the loop around it: winding 2, a hole by odd parity */
      }
    }
  }
  alloc->free_fn(alloc->ctx, flat.pts);
  return verdict;
}
