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
 * A stroke as polylines: the cases in which a DXF polyline states the stroke's region exactly.
 *
 * An LWPOLYLINE with widths is a chain of trapezoids with butt ends whose corners are mitered, with no limit stated by the
 * format.  The stroke's region (shape-geometry's SW10: trapezoids joined by the style's join) is the same set of points
 * when the style's join is a miter that no vertex exceeds, so that is what is written; a vertex the format's corner rule
 * would not reproduce exactly (a miter past the style's limit, a very sharp turn, an arc that does not meet its neighbor
 * tangentially) sends the stroke to the exact expansion instead.  Nothing is rounded to make a stroke fit.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "geom.h"
#include "internal.h"

#include <ghoti.io/math/math.h>
#include <ghoti.io/shape-scene/stroke.h>

#include <string.h>

#define TANGENT_TOLERANCE 0x1p-40

typedef struct Dir {
  double x, y;
} Dir;

static int unit_dir(double dx, double dy, Dir * out) {
  double l = gmath_hypot(dx, dy);
  if (!(l > 0.0)) {
    return 0;
  }
  out->x = dx / l;
  out->y = dy / l;
  return 1;
}

/** The unit tangent of a segment at its start (@p at_end 0) or its end (1); 0 if it has none. */
static int seg_tangent(const Gshdxf_Seg * s, int at_end, Dir * out) {
  if (s->kind == GSHDXF_SEG_LINE) {
    return unit_dir(s->b.x - s->a.x, s->b.y - s->a.y, out);
  }
  const GSHGEOM_Arc * a = &s->arc;
  double k = gshdxf_radians_per(a->unit);
  double t = a->t0 * k + (at_end ? a->sweep * k : 0.0);
  double c = gmath_cos(t);
  double sn = gmath_sin(t);
  double dx = -a->u.x * sn + a->v.x * c;
  double dy = -a->u.y * sn + a->v.y * c;
  if (a->sweep < 0.0) {
    dx = -dx;
    dy = -dy;
  }
  return unit_dir(dx, dy, out);
}

/** Whether the corner between the end of @p p and the start of @p n is one a polyline states exactly. */
static int corner_ok(const Gshdxf_Seg * p, const Gshdxf_Seg * n, double miter_limit) {
  Dir d1;
  Dir d2;
  if (!seg_tangent(p, 1, &d1) || !seg_tangent(n, 0, &d2)) {
    return 0;
  }
  double dot = d1.x * d2.x + d1.y * d2.y;
  double cross = d1.x * d2.y - d1.y * d2.x;
  if (p->kind == GSHDXF_SEG_ARC || n->kind == GSHDXF_SEG_ARC) {
    /* An arc meets its neighbor tangentially or the stroke is expanded. */
    return dot > 0.0 && (cross < 0 ? -cross : cross) <= TANGENT_TOLERANCE;
  }
  double limit = miter_limit < GSHDXF_NATIVE_MITER_RATIO_MAX ? miter_limit : GSHDXF_NATIVE_MITER_RATIO_MAX;
  /* ratio = sqrt(2 / (1 + dot)); ratio <= limit  <=>  1 + dot >= 2 / limit^2 */
  return 1.0 + dot >= 2.0 / (limit * limit);
}

static double hypot2(GSHGEOM_Point a, GSHGEOM_Point b) {
  return gmath_hypot(b.x - a.x, b.y - a.y);
}

/** The profile's factor at a position (SW2): linear between stops, constant outside. */
static double factor_at(const GSHGEOM_Width_Stop * stops, size_t n, double pos) {
  if (pos <= stops[0].position) {
    return stops[0].factor;
  }
  for (size_t i = 1; i < n; i++) {
    if (pos <= stops[i].position) {
      double p0 = stops[i - 1].position;
      double p1 = stops[i].position;
      if (p1 == p0) {
        return stops[i].factor;
      }
      return stops[i - 1].factor + (stops[i].factor - stops[i - 1].factor) * ((pos - p0) / (p1 - p0));
    }
  }
  return stops[n - 1].factor;
}

typedef struct Piece {
  Gshdxf_Vertex * v;
  size_t count;
  size_t capacity;
} Piece;

static int piece_push(Piece * p, const GSHSCENE_Allocator * a, Gshdxf_Vertex v) {
  if (p->count == p->capacity) {
    size_t cap = p->capacity ? p->capacity * 2 : 16;
    Gshdxf_Vertex * g = a->realloc_fn(a->ctx, p->v, cap * sizeof *g);
    if (!g) {
      return 0;
    }
    p->v = g;
    p->capacity = cap;
  }
  p->v[p->count++] = v;
  return 1;
}

/** The midpoint of an arc (the point at half its sweep). */
static GSHGEOM_Point arc_mid(const GSHGEOM_Arc * a) {
  double k = gshdxf_radians_per(a->unit);
  double t = a->t0 * k + a->sweep * k / 2.0;
  double c = gmath_cos(t);
  double s = gmath_sin(t);
  GSHGEOM_Point p = {a->center.x + a->u.x * c + a->v.x * s, a->center.y + a->u.y * c + a->v.y * s, 0.0};
  return p;
}

/**
 * One subpath: its vertices (@p ok 1), or 0 in @p ok when it cannot be a polyline exactly, or 2 when it is a point and draws nothing.  @p scale is the composed map's uniform
 * scale (DXF units per model unit).
 */
static GSHSCENE_Result subpath(Gshdxf_Run * run, const Gshdxf_Geom * g, const Gshdxf_Sub * sub,
    const GSHSCENE_Stroke_Style * st, const GSHGEOM_Width_Stop * stops, size_t nstops, double scale, Piece * out,
    int * ok, double * max_width) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  size_t n = sub->count;
  *ok = 0;
  out->count = 0;
  if (n == 0) {
    return GSHSCENE_OK; /* a lone move has no segments, and g->segs may be NULL: no offset is taken from it */
  }
  const Gshdxf_Seg * segs = g->segs + sub->first;
  int profile = nstops > 0;
  /* A subpath whose every segment has no length is a point, and a butt cap draws nothing of a point (SVG 2). */
  int point = 1;
  for (size_t i = 0; i < n; i++) {
    if (segs[i].kind != GSHDXF_SEG_LINE || segs[i].a.x != segs[i].b.x || segs[i].a.y != segs[i].b.y) {
      point = 0;
    }
  }
  if (point) {
    *ok = 2;
    return GSHSCENE_OK;
  }
  /* Which segments there are, and whether each can be a polyline segment.  (A zero-length segment beside a real one has no
   * tangent, so the corner test below refuses it.) */
  int has_arc = 0;
  for (size_t i = 0; i < n; i++) {
    if (segs[i].kind == GSHDXF_SEG_CURVE || (segs[i].kind == GSHDXF_SEG_ARC && !gshdxf_seg_circular(&segs[i]))) {
      return GSHSCENE_OK;
    }
    if (segs[i].kind == GSHDXF_SEG_ARC) {
      has_arc = 1;
      double sweep = segs[i].arc.sweep * gshdxf_radians_per(segs[i].arc.unit);
      if (!sub->closed && (sweep >= 2.0 * 3.14159265358979323846 || -sweep >= 2.0 * 3.14159265358979323846)) {
        return GSHSCENE_OK; /* an open full turn has two butt ends where a closed polyline has a join */
      }
    }
  }
  if (profile && has_arc) {
    return GSHSCENE_OK; /* a width that varies along an arc: the format's width along it is not stated */
  }
  /* The corners. */
  for (size_t i = 0; i + 1 < n; i++) {
    if (!corner_ok(&segs[i], &segs[i + 1], st->miter_limit)) {
      return GSHSCENE_OK;
    }
  }
  if (sub->closed && n >= 1 && !corner_ok(&segs[n - 1], &segs[0], st->miter_limit)) {
    return GSHSCENE_OK;
  }
  /* The vertices.  Positions are model arc lengths (SW3). */
  double pos = 0.0;
  double total = 0.0;
  if (profile) {
    for (size_t i = 0; i < n; i++) {
      total += hypot2(segs[i].a, segs[i].b);
    }
    total /= scale;
    if (sub->closed && factor_at(stops, nstops, 0.0) != factor_at(stops, nstops, total)) {
      return GSHSCENE_OK; /* a jump at the join of a closed subpath */
    }
    for (size_t i = 1; i < nstops; i++) {
      if (stops[i].position == stops[i - 1].position && stops[i].factor != stops[i - 1].factor) {
        return GSHSCENE_OK; /* a jump: a join between two widths is not the format's */
      }
    }
  }
  double base = st->width * scale;
  for (size_t i = 0; i < n; i++) {
    const Gshdxf_Seg * s = &segs[i];
    double len = profile ? hypot2(s->a, s->b) / scale : 0.0;
    double p0 = pos;
    double p1 = pos + len;
    Gshdxf_Vertex v;
    memset(&v, 0, sizeof v);
    if (s->kind == GSHDXF_SEG_ARC) {
      double sweep_signed;
      GSHGEOM_Point c;
      double r;
      gshdxf_seg_circle(s, &c, &r, &sweep_signed);
      int split = sweep_signed > 3.14159265358979323846 || sweep_signed < -3.14159265358979323846;
      v.x = s->a.x;
      v.y = s->a.y;
      v.bulge = gmath_tan((split ? sweep_signed / 2.0 : sweep_signed) / 4.0);
      if (!piece_push(out, a, v)) {
        return GSHSCENE_ERR_OOM;
      }
      if (split) {
        GSHGEOM_Point m = arc_mid(&s->arc);
        v.x = m.x;
        v.y = m.y;
        if (!piece_push(out, a, v)) {
          return GSHSCENE_ERR_OOM;
        }
      }
    } else {
      v.x = s->a.x;
      v.y = s->a.y;
      if (profile) {
        v.start_width = base * factor_at(stops, nstops, p0);
        v.end_width = base * factor_at(stops, nstops, p1);
        if (!piece_push(out, a, v)) {
          return GSHSCENE_ERR_OOM;
        }
        /* The stops strictly inside the segment: a vertex at each, where the width is the profile's. */
        for (size_t k = 0; k < nstops; k++) {
          double sp = stops[k].position;
          if (sp > p0 && sp < p1 && (k == 0 || stops[k - 1].position != sp)) {
            double t = (sp - p0) / len;
            Gshdxf_Vertex w;
            memset(&w, 0, sizeof w);
            w.x = s->a.x + (s->b.x - s->a.x) * t;
            w.y = s->a.y + (s->b.y - s->a.y) * t;
            /* The piece before ends at the stop's width, the piece after starts at it. */
            out->v[out->count - 1].end_width = base * factor_at(stops, nstops, sp);
            w.start_width = base * factor_at(stops, nstops, sp);
            w.end_width = base * factor_at(stops, nstops, p1);
            if (!piece_push(out, a, w)) {
              return GSHSCENE_ERR_OOM;
            }
            v = w;
          }
        }
      } else if (!piece_push(out, a, v)) {
        return GSHSCENE_ERR_OOM;
      }
    }
    pos = p1;
  }
  if (!sub->closed) {
    Gshdxf_Vertex last;
    memset(&last, 0, sizeof last);
    last.x = segs[n - 1].b.x;
    last.y = segs[n - 1].b.y;
    if (!piece_push(out, a, last)) {
      return GSHSCENE_ERR_OOM;
    }
  }
  /* A piece of zero width on both ends draws nothing in the stroke and a hairline in a polyline. */
  *max_width = base;
  if (profile) {
    double m = 0.0;
    for (size_t i = 0; i + 1 < out->count + (sub->closed ? 1u : 0u); i++) {
      const Gshdxf_Vertex * v = &out->v[i];
      if (!(v->start_width > 0.0) && !(v->end_width > 0.0)) {
        return GSHSCENE_OK;
      }
      if (v->start_width > m) {
        m = v->start_width;
      }
      if (v->end_width > m) {
        m = v->end_width;
      }
    }
    *max_width = m;
  }
  if (out->count < 2) {
    return GSHSCENE_OK;
  }
  *ok = 1;
  return GSHSCENE_OK;
}

/**
 * The dash cycle of @p st as a linetype: its lengths times @p scale, alternately a dash and a space, rotated so that
 * the pattern's start is the style's offset into it (the pattern at distance `s` along a subpath is the cycle at
 * `offset + s`).  The first element is a dash or, when the offset falls in a space, the rest of that space.
 *
 * @return 0 when it is not a pattern a linetype states exactly (a length that is not positive, a cycle with no length).
 */
static int dash_pattern(const GSHSCENE_Stroke_Style * st, double scale, double * out, size_t * count) {
  size_t n = st->dash_count;
  double period = 0.0;
  for (size_t i = 0; i < n; i++) {
    if (!(st->dashes[i] > 0.0)) {
      return 0;
    }
    period += st->dashes[i];
  }
  if (!(period > 0.0) || (n & 1u)) {
    return 0;
  }
  /* The offset into the cycle, in [0, period). */
  double offset = st->dash_offset - period * gmath_floor(st->dash_offset / period);
  if (!(offset >= 0.0) || offset >= period) {
    offset = 0.0;
  }
  size_t k = 0;
  double at = 0.0;
  while (k < n && at + st->dashes[k] <= offset) {
    at += st->dashes[k];
    k++;
  }
  size_t m = 0;
  double into = offset - at; /* how far into element k the cycle starts */
  if (k < n && into > 0.0) {
    out[m++] = ((k & 1u) ? -1.0 : 1.0) * (st->dashes[k] - into) * scale;
    for (size_t j = 1; j < n; j++) {
      size_t e = (k + j) % n;
      out[m++] = ((e & 1u) ? -1.0 : 1.0) * st->dashes[e] * scale;
    }
    out[m++] = ((k & 1u) ? -1.0 : 1.0) * into * scale;
  } else {
    for (size_t j = 0; j < n; j++) {
      size_t e = (k + j) % n;
      out[m++] = ((e & 1u) ? -1.0 : 1.0) * st->dashes[e] * scale;
    }
  }
  *count = m;
  return 1;
}

int gshdxf_style_complex(const GSHSCENE_Resource * style) {
  GSHSCENE_Stroke_Style st;
  GSHSCENE_Linetype lt;
  if (gshscene_resource_stroke_style(style, &st) != GSHSCENE_OK || !st.linetype ||
      gshscene_resource_linetype(st.linetype, &lt) != GSHSCENE_OK) {
    return 0;
  }
  for (size_t i = 0; i < lt.element_count; i++) {
    if (lt.elements[i].kind == GSHSCENE_LINETYPE_TEXT || lt.elements[i].kind == GSHSCENE_LINETYPE_SHAPE) {
      return 1;
    }
  }
  return 0;
}

/**
 * The complex linetype @p lt in DXF units, registered.  @p ok is 0 when the file cannot state it: a shape (its number is in a font
 * file the sink does not read), an upright text, or a number the scale takes out of range.
 */
static GSHSCENE_Result complex_pattern(Gshdxf_Run * run, const GSHSCENE_Linetype * lt, const GSHGEOM_Map * composed,
    double scale, const char ** name, int * ok) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  *ok = 0;
  double sign = composed->m[0][0] * composed->m[1][1] - composed->m[0][1] * composed->m[1][0] < 0.0 ? -1.0 : 1.0;
  double theta = gmath_atan2(composed->m[1][0], composed->m[0][0]) * (180.0 / 3.14159265358979323846);
  Gshdxf_Part * parts = a->malloc_fn(a->ctx, lt->element_count * sizeof *parts);
  const char ** styles = a->malloc_fn(a->ctx, lt->element_count * sizeof *styles);
  if (!parts || !styles) {
    a->free_fn(a->ctx, parts);
    a->free_fn(a->ctx, styles);
    return GSHSCENE_ERR_OOM;
  }
  int good = 1;
  for (size_t i = 0; i < lt->element_count && good; i++) {
    const GSHSCENE_Linetype_Element * e = &lt->elements[i];
    Gshdxf_Part * p = &parts[i];
    memset(p, 0, sizeof *p);
    styles[i] = NULL;
    switch (e->kind) {
      case GSHSCENE_LINETYPE_DASH:
        p->length = e->length * scale;
        break;
      case GSHSCENE_LINETYPE_SPACE:
        p->length = -e->length * scale;
        break;
      case GSHSCENE_LINETYPE_DOT:
        break;
      case GSHSCENE_LINETYPE_TEXT:
        if (e->rotation_mode == GSHSCENE_LINETYPE_ROTATE_UPRIGHT) {
          good = 0;
          break;
        }
        p->text = 1;
        p->string = e->text;
        styles[i] = e->style;
        p->absolute = e->rotation_mode == GSHSCENE_LINETYPE_ROTATE_ABSOLUTE;
        p->scale = e->scale * scale;
        p->rotation = (p->absolute ? theta : 0.0) + sign * e->rotation;
        p->x = e->offset_x * scale;
        p->y = sign * e->offset_y * scale;
        break;
      default:
        good = 0; /* a shape */
        break;
    }
    if (good && !(p->length - p->length == 0.0 && p->scale - p->scale == 0.0 && p->rotation - p->rotation == 0.0 &&
            p->x - p->x == 0.0 && p->y - p->y == 0.0)) {
      good = 0; /* a number the scale took out of range */
    }
  }
  GSHSCENE_Result r = GSHSCENE_OK;
  if (good) {
    r = gshdxf_run_complex_pattern(run, lt->name, lt->description, parts, styles, lt->element_count, name);
    *ok = r == GSHSCENE_OK;
  }
  a->free_fn(a->ctx, parts);
  a->free_fn(a->ctx, styles);
  return r;
}

GSHSCENE_Result gshdxf_stroke_native(Gshdxf_Run * run, const GSHSCENE_Item * item, const GSHGEOM_Map * composed,
    const Gshdxf_Color * color, Gshdxf_Native * native) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  GSHSCENE_Stroke_Style st;
  *native = GSHDXF_NATIVE_IMPOSSIBLE;
  if (gshscene_resource_stroke_style(item->style, &st) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  if (st.join != GSHSCENE_STROKE_JOIN_MITER || st.cap != GSHSCENE_STROKE_CAP_BUTT ||
      st.width_space != GSHSCENE_STROKE_WIDTH_LOCAL || st.alignment != GSHSCENE_STROKE_ALIGN_CENTER ||
      (st.dash_count != 0 && st.dash_scope != GSHSCENE_STROKE_DASH_PER_SUBPATH)) {
    return GSHSCENE_OK;
  }
  const GSHGEOM_Path * path = gshscene_resource_path(item->resource);
  if (!path) {
    return GSHSCENE_OK;
  }
  const GSHGEOM_Width_Stop * stops = NULL;
  size_t nstops = 0;
  if (st.width_profile && gshscene_resource_width_profile(st.width_profile, &stops, &nstops) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  /* The composed map is a similarity (the caps' feature test); its scale is the length of a column. */
  double scale = gmath_hypot(composed->m[0][0], composed->m[1][0]);
  if (!(scale > 0.0)) {
    return GSHSCENE_OK;
  }
  /* A dash pattern becomes a linetype: lengths in DXF units, the offset a rotation of the cycle.  Pen-down lengths and
   * spaces must all be positive: a zero length is a dot, which a butt-capped wide stroke does not draw and a polyline's
   * linetype does. */
  const char * linetype = NULL;
  GSHSCENE_Result r;
  size_t pattern_mark = run->pattern_count;
  size_t style_mark = run->style_count;
  GSHSCENE_Linetype lt;
  if (gshdxf_style_complex(item->style) && gshscene_resource_linetype(st.linetype, &lt) == GSHSCENE_OK) {
    /* A linetype that carries text: written as the resource states it, not as the lowered dashes. */
    int ok;
    r = complex_pattern(run, &lt, composed, scale, &linetype, &ok);
    if (r != GSHSCENE_OK || !ok) {
      gshdxf_run_pattern_truncate(run, pattern_mark);
      gshdxf_run_style_truncate(run, style_mark);
      return r;
    }
  } else if (st.dash_count != 0) {
    double * elements = a->malloc_fn(a->ctx, (st.dash_count + 1) * sizeof *elements);
    if (!elements) {
      return GSHSCENE_ERR_OOM;
    }
    size_t n = 0;
    if (!dash_pattern(&st, scale, elements, &n)) {
      a->free_fn(a->ctx, elements);
      return GSHSCENE_OK;
    }
    r = gshdxf_run_pattern(run, elements, n, &linetype);
    a->free_fn(a->ctx, elements);
    if (r != GSHSCENE_OK) {
      return r;
    }
  }
  Gshdxf_Geom g;
  r = gshdxf_geom_build(&g, a, path, composed);
  if (r != GSHSCENE_OK) {
    gshdxf_run_pattern_truncate(run, pattern_mark);
    gshdxf_run_style_truncate(run, style_mark);
    return r == GSHSCENE_ERR_LIMIT ? GSHSCENE_OK : r;
  }
  /* Decide every subpath before anything is written: the stroke is native as a whole or not at all. */
  size_t mark = run->body.len;
  uint64_t handle_mark = run->next_handle;
  Piece piece;
  memset(&piece, 0, sizeof piece);
  size_t written = 0;
  int all_ok = 1;
  for (size_t si = 0; si < g.sub_count && all_ok; si++) {
    int ok;
    double wmax = 0.0;
    r = subpath(run, &g, &g.subs[si], &st, stops, nstops, scale, &piece, &ok, &wmax);
    if (r != GSHSCENE_OK) {
      break;
    }
    if (ok == 2 || g.subs[si].count == 0) {
      continue; /* a point: a butt cap draws nothing of it (SVG 2) */
    }
    if (!ok) {
      all_ok = 0;
      break;
    }
    int per_vertex = nstops > 0;
    if (per_vertex) {
      /* All widths equal: a constant width says it in one tag. */
      int same = 1;
      size_t segments = g.subs[si].closed ? piece.count : piece.count - 1; /* the last vertex of an open polyline has no segment */
      for (size_t i = 0; i < segments; i++) {
        if (piece.v[i].start_width != piece.v[0].start_width || piece.v[i].end_width != piece.v[0].start_width) {
          same = 0;
        }
      }
      if (same) {
        per_vertex = 0;
        wmax = piece.v[0].start_width;
      }
    }
    double constant = per_vertex ? 0.0 : (nstops > 0 ? piece.v[0].start_width : st.width * scale);
    gshdxf_ent_lwpolyline(run, item->layer, color, piece.v, piece.count, g.subs[si].closed, per_vertex, constant, linetype);
    /* The extents include the widths and the miters a polyline's corners reach. */
    double reach = wmax / 2.0 * GSHDXF_NATIVE_MITER_RATIO_MAX;
    for (size_t i = 0; i < piece.count; i++) {
      gshdxf_run_extend(run, piece.v[i].x - reach, piece.v[i].y - reach);
      gshdxf_run_extend(run, piece.v[i].x + reach, piece.v[i].y + reach);
    }
    written++;
  }
  a->free_fn(a->ctx, piece.v);
  gshdxf_geom_free(&g);
  if (r != GSHSCENE_OK || !all_ok || run->body.failed) {
    int failed = run->body.failed;
    gshdxf_buf_truncate(&run->body, mark); /* nothing of an item that is not written whole stays */
    run->next_handle = handle_mark;
    gshdxf_run_pattern_truncate(run, pattern_mark);
    gshdxf_run_style_truncate(run, style_mark);
    if (r != GSHSCENE_OK) {
      return r;
    }
    if (failed == GSHDXF_ERR_OOM) {
      return GSHSCENE_ERR_OOM;
    }
    return failed ? GSHSCENE_ERR_LIMIT : GSHSCENE_OK;
  }
  if (written == 0) {
    gshdxf_run_pattern_truncate(run, pattern_mark); /* a stroke of points writes nothing, and no linetype */
    gshdxf_run_style_truncate(run, style_mark);
  }
  *native = GSHDXF_NATIVE_DRAWN;
  return GSHSCENE_OK;
}
