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
 * The oracle's fixtures: scenes rendered to DXF files in a directory, each with a `.expect.json` that states, from the
 * scene alone and not from the writer's output, what an independent reader must find (tools/oracle-ezdxf.py reads both).
 *
 * The expectation of a stroke is a set of probe points, each with whether the stroke covers it.  The answer comes from
 * shape-geometry's exact expansion of the same centerline and style (the definition of the region), tested by its own hit
 * test; a probe is kept only where the answer is the same at the point and at eight points a small distance around it, so
 * that the expansion's flattening cannot decide it.  The reader draws the file's polylines as faces, and every probe must
 * agree.
 *
 *   usage: oracle-fixtures DIR
 */

#include <ghoti.io/shape-dxf/shape-dxf.h>
#include <ghoti.io/shape-geometry/shape-geometry.h>
#include <ghoti.io/shape-scene/shape-scene.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCALE 16.0   /* DXF units to device pixels for the expansion: a lattice of 1/1024 unit */
#define PROBE_STEP 0.4
#define PROBE_NEAR 0.03

static GSHSCENE_Result file_write(void * ctx, const void * bytes, size_t count) {
  return fwrite(bytes, 1, count, (FILE *)ctx) == count ? GSHSCENE_OK : GSHSCENE_ERR_IO;
}

typedef struct Fixture {
  GSHSCENE_Store * store;
  GSHSCENE_List * list;
  const GSHSCENE_Resource * held[16];
  size_t held_count;
} Fixture;

static int fixture_begin(Fixture * f) {
  memset(f, 0, sizeof *f);
  return gshscene_store_create(NULL, NULL, &f->store) == GSHSCENE_OK &&
      gshscene_list_create(NULL, NULL, f->store, &f->list) == GSHSCENE_OK;
}

static void fixture_end(Fixture * f) {
  for (size_t i = 0; i < f->held_count; i++) {
    gshscene_resource_release(f->held[i]);
  }
  gshscene_list_destroy(f->list);
  gshscene_store_destroy(f->store);
}

static GSHGEOM_Point pt(double x, double y) {
  GSHGEOM_Point p = {x, y, 0.0};
  return p;
}

static const GSHSCENE_Resource * keep(Fixture * f, const GSHSCENE_Resource * r) {
  f->held[f->held_count++] = r;
  return r;
}

/** A polyline resource through the @p n points. */
static const GSHSCENE_Resource * polyline(Fixture * f, const double * xy, size_t n, int closed) {
  GSHGEOM_Path * p = NULL;
  const GSHSCENE_Resource * r = NULL;
  if (gshgeom_path_create(NULL, NULL, 2, &p) != GSHGEOM_OK) {
    return NULL;
  }
  gshgeom_path_move_to(p, pt(xy[0], xy[1]));
  for (size_t i = 1; i < n; i++) {
    gshgeom_path_line_to(p, pt(xy[2 * i], xy[2 * i + 1]));
  }
  if (closed) {
    gshgeom_path_close(p);
  }
  if (gshscene_store_intern_path(f->store, p, &r) != GSHSCENE_OK) {
    r = NULL;
  }
  gshgeom_path_destroy(p);
  return r ? keep(f, r) : NULL;
}

static const GSHSCENE_Resource * style(Fixture * f, double width, const GSHSCENE_Resource * profile) {
  GSHSCENE_Stroke_Style st;
  const GSHSCENE_Resource * r = NULL;
  gshscene_stroke_style_init(&st);
  st.width = width;
  st.width_profile = profile;
  return gshscene_store_intern_stroke_style(f->store, &st, &r) == GSHSCENE_OK ? keep(f, r) : NULL;
}

static const GSHSCENE_Resource * profile(Fixture * f, const GSHGEOM_Width_Stop * stops, size_t n) {
  const GSHSCENE_Resource * r = NULL;
  return gshscene_store_intern_width_profile(f->store, stops, n, &r) == GSHSCENE_OK ? keep(f, r) : NULL;
}

static int fill_item(Fixture * f, const GSHSCENE_Resource * shape, GSHGEOM_Fill_Rule rule) {
  GSHSCENE_Paint paint;
  memset(&paint, 0, sizeof paint);
  paint.kind = GSHSCENE_PAINT_SOLID;
  paint.rgba[0] = 0.2;
  paint.rgba[1] = 0.4;
  paint.rgba[2] = 0.6;
  paint.rgba[3] = 1.0;
  return shape && gshscene_list_fill(f->list, shape, NULL, rule, &paint, 0, 0.0) == GSHSCENE_OK;
}

static const GSHSCENE_Resource * path_resource(Fixture * f, GSHGEOM_Path * p) {
  const GSHSCENE_Resource * r = NULL;
  if (gshscene_store_intern_path(f->store, p, &r) != GSHSCENE_OK) {
    r = NULL;
  }
  gshgeom_path_destroy(p);
  return r ? keep(f, r) : NULL;
}

typedef struct DashList {
  double iv[64][2];
  size_t n;
} DashList;

static GSHGEOM_Result dash_collect(void * ctx, double start, double end) {
  DashList * d = ctx;
  if (d->n >= 64) {
    return GSHGEOM_ERR_LIMIT;
  }
  d->iv[d->n][0] = start;
  d->iv[d->n][1] = end;
  d->n++;
  return GSHGEOM_OK;
}

/* A hatch fill's expectation: the pieces shape-geometry's own definition of the hatch draws over the fill's region, in DXF space. */
static const GSHSCENE_Resource * hatch_expect = NULL;
static GSHGEOM_Fill_Rule hatch_expect_rule = GSHGEOM_FILL_NONZERO;

static const double * dash_expect_dashes = NULL;
static size_t dash_expect_count = 0;
static double dash_expect_offset = 0.0;
static double dash_expect_length = 0.0;
static const char * ltype_expect_text = NULL;  /* a complex linetype: the text its element must carry */
static const char * ltype_expect_style = NULL; /* and the text style it names */

static int stroke(Fixture * f, const GSHSCENE_Resource * line, const GSHSCENE_Resource * st) {
  GSHSCENE_Paint paint;
  memset(&paint, 0, sizeof paint);
  paint.kind = GSHSCENE_PAINT_SOLID;
  paint.rgba[3] = 1.0;
  return line && st && gshscene_list_stroke(f->list, line, st, NULL, &paint, 0, 0.0) == GSHSCENE_OK;
}

static GSHGEOM_Fill_Rule probe_rule = GSHGEOM_FILL_NONZERO;
static int expect_only_hatch = 0; /* an expansion: any number of hatches, nothing else */

/** Where the exact expansion says the stroke covers (1), does not (0), or is on a boundary (2), at a point of DXF space. */
static int covers(const GSHGEOM_Flat_Path * body, double x, double y) {
  GSHGEOM_Device_Point p;
  p.x = (int32_t)(x * SCALE * 64.0 + (x < 0 ? -0.5 : 0.5));
  p.y = (int32_t)(y * SCALE * 64.0 + (y < 0 ? -0.5 : 0.5));
  GSHGEOM_Hit hit;
  if (gshgeom_flat_path_hit(body, p, probe_rule, &hit) != GSHGEOM_OK) {
    return 2;
  }
  return hit == GSHGEOM_HIT_INSIDE ? 1 : (hit == GSHGEOM_HIT_OUTSIDE ? 0 : 2);
}

/** The probes of @p body over the box of DXF space [x0,x1] x [y0,y1], written to @p out as a JSON array. */
static int write_probe_grid(FILE * out, const GSHGEOM_Flat_Path * body, double x0, double y0, double x1, double y1) {
  size_t inside = 0;
  size_t outside = 0;
  fputs("[", out);
  int first = 1;
  for (double y = y0; y <= y1; y += PROBE_STEP) {
    for (double x = x0; x <= x1; x += PROBE_STEP) {
      int c = covers(body, x, y);
      if (c == 2) {
        continue;
      }
      static const double dx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
      static const double dy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
      int stable = 1;
      for (int k = 0; k < 8; k++) {
        if (covers(body, x + dx[k] * PROBE_NEAR, y + dy[k] * PROBE_NEAR) != c) {
          stable = 0;
        }
      }
      if (!stable) {
        continue;
      }
      fprintf(out, "%s[%.17g, %.17g, %d]", first ? "" : ", ", x, y, c);
      first = 0;
      if (c) {
        inside++;
      } else {
        outside++;
      }
    }
  }
  fputs("]", out);
  return inside > 0 && outside > 0; /* a probe set that is all one answer measures nothing */
}

/** The probes of the stroke of @p line with @p st, from shape-geometry's exact expansion. */
static int write_probes(FILE * out, const GSHSCENE_Resource * line, const GSHSCENE_Resource * st, double x0, double y0,
    double x1, double y1) {
  GSHGEOM_Stroke gs;
  GSHGEOM_Map flip;
  GSHGEOM_Map scale;
  GSHGEOM_Map m;
  GSHGEOM_Stroke_Outline * outline = NULL;
  if (gshscene_resource_stroke_geometry(st, &gs) != GSHSCENE_OK || gshgeom_map_flip_y(2, &flip) != GSHGEOM_OK ||
      gshgeom_map_scale(2, SCALE, SCALE, 1.0, &scale) != GSHGEOM_OK || gshgeom_map_compose(&scale, &flip, &m) != GSHGEOM_OK) {
    return 0;
  }
  if (gs.width_space == GSHGEOM_STROKE_WIDTH_DEVICE) {
    /* A device width is in CSS pixels of the target (millimetres here): in this fixture's lattice that is pixel * SCALE. */
    gs.width *= gshscene_stroke_pixel_size(GSHSCENE_UNIT_MILLIMETER) * SCALE;
  }
  if (gshgeom_stroke_expand(gshscene_resource_path(line), &gs, &m, NULL, NULL, &outline) != GSHGEOM_OK) {
    return 0;
  }
  probe_rule = GSHGEOM_FILL_NONZERO;
  int ok = write_probe_grid(out, gshgeom_stroke_outline_body(outline), x0, y0, x1, y1);
  gshgeom_stroke_outline_destroy(outline);
  return ok;
}

/** The probes of a fill of @p path under @p rule: the path flattened and hit-tested by shape-geometry. */
static int write_fill_probes(FILE * out, const GSHGEOM_Path * path, GSHGEOM_Fill_Rule rule, double x0, double y0, double x1,
    double y1) {
  GSHGEOM_Map flip;
  GSHGEOM_Map scale;
  GSHGEOM_Map m;
  GSHGEOM_Flat_Path * flat = NULL;
  if (gshgeom_map_flip_y(2, &flip) != GSHGEOM_OK || gshgeom_map_scale(2, SCALE, SCALE, 1.0, &scale) != GSHGEOM_OK ||
      gshgeom_map_compose(&scale, &flip, &m) != GSHGEOM_OK || gshgeom_path_flatten(path, &m, NULL, NULL, &flat) != GSHGEOM_OK) {
    return 0;
  }
  probe_rule = rule;
  int ok = write_probe_grid(out, flat, x0, y0, x1, y1);
  gshgeom_flat_path_destroy(flat);
  return ok;
}

/** Render @p f's list to DIR/NAME.dxf, and write DIR/NAME.expect.json with the probes of its one stroke. */
static int emit_kind(const char * dir, const char * name, Fixture * f, const GSHSCENE_Resource * line,
    const GSHSCENE_Resource * st, uint32_t unit, int insunits, double x0, double y0, double x1, double y1,
    const double * vertices, size_t vertex_count, int fill, GSHGEOM_Fill_Rule rule);

static int emit(const char * dir, const char * name, Fixture * f, const GSHSCENE_Resource * line,
    const GSHSCENE_Resource * st, uint32_t unit, int insunits, double x0, double y0, double x1, double y1,
    const double * vertices, size_t vertex_count) {
  return emit_kind(dir, name, f, line, st, unit, insunits, x0, y0, x1, y1, vertices, vertex_count, 0, GSHGEOM_FILL_NONZERO);
}

static int emit_kind(const char * dir, const char * name, Fixture * f, const GSHSCENE_Resource * line,
    const GSHSCENE_Resource * st, uint32_t unit, int insunits, double x0, double y0, double x1, double y1,
    const double * vertices, size_t vertex_count, int fill, GSHGEOM_Fill_Rule rule) {
  char path[1024];
  snprintf(path, sizeof path, "%s/%s.dxf", dir, name);
  FILE * out = fopen(path, "wb");
  if (!out) {
    return 0;
  }
  GSHSCENE_Sink * sink = NULL;
  GSHSCENE_Report * report = NULL;
  int ok = gshscene_list_close(f->list) == GSHSCENE_OK && gshdxf_sink_create(NULL, NULL, NULL, &sink) == GSHDXF_OK &&
      gshscene_report_create(NULL, NULL, &report) == GSHSCENE_OK;
  if (ok) {
    GSHSCENE_Writer writer = {file_write, out};
    GSHSCENE_Target target;
    memset(&target, 0, sizeof target);
    target.kind = GSHSCENE_TARGET_STREAM;
    target.surface = &writer;
    target.unit = unit;
    GSHSCENE_Render_Request request;
    memset(&request, 0, sizeof request);
    request.list = f->list;
    request.target = &target;
    request.report = report;
    ok = gshscene_sink_render(sink, &request) == GSHSCENE_OK;
  }
  gshscene_sink_destroy(sink);
  gshscene_report_destroy(report);
  fclose(out);
  snprintf(path, sizeof path, "%s/%s.expect.json", dir, name);
  out = fopen(path, "wb");
  if (!out) {
    return 0;
  }
  fprintf(out, "{\"insunits\": %d, \"entities\": [", insunits);
  if (line && !expect_only_hatch) {
    fputs(fill ? "{\"type\": \"HATCH\"}" : "{\"type\": \"LWPOLYLINE\"}", out);
  }
  fputs("], ", out);
  if (expect_only_hatch) {
    fputs("\"only_types\": [\"HATCH\"], ", out);
  }
  if (line && !fill && !expect_only_hatch) {
    /* What a reader that ignores widths must still find: the centerline's vertices and box, in DXF space (y up). */
    GSHGEOM_Bounds b;
    gshgeom_path_bounds(gshscene_resource_path(line), &b);
    if (strcmp(name, "bulge") == 0) {
      /* Observed: LibreOffice's import draws the chords of a wide polyline's bulge segments (the arc's far side is not on its
       * path), where ezdxf's strict reader draws the arcs and the probes agree.  A fact about that import, recorded here. */
      fputs("\"libreoffice_skip\": \"LibreOffice draws the chords of a wide polyline's bulge segments, not their arcs\", ", out);
    }
    fprintf(out, "\"bounds\": [%.17g, %.17g, %.17g, %.17g], \"vertices\": [", b.min.x, -b.max.y, b.max.x, -b.min.y);
    for (size_t i = 0; i < vertex_count; i++) {
      fprintf(out, "%s[%.17g, %.17g]", i ? ", " : "", vertices[2 * i], -vertices[2 * i + 1]);
    }
    fputs("], ", out);
  }
  if (hatch_expect && line) {
    GSHSCENE_Hatch sh;
    GSHGEOM_Hatch gh;
    GSHGEOM_Hatch_Family fam[8];
    GSHGEOM_Map flip;
    GSHGEOM_Map scale;
    GSHGEOM_Map chain;
    GSHGEOM_Hatch_Pieces * pieces = NULL;
    if (gshscene_resource_hatch(hatch_expect, &sh) != GSHSCENE_OK || sh.family_count > 8 ||
        gshgeom_map_flip_y(2, &flip) != GSHGEOM_OK || gshgeom_map_scale(2, SCALE, SCALE, 1.0, &scale) != GSHGEOM_OK ||
        gshgeom_map_compose(&scale, &flip, &chain) != GSHGEOM_OK) {
      ok = 0;
    } else {
      for (size_t i = 0; i < sh.family_count; i++) {
        fam[i].angle = sh.families[i].angle;
        fam[i].origin_x = sh.families[i].origin_x;
        fam[i].origin_y = sh.families[i].origin_y;
        fam[i].offset_along = sh.families[i].offset_along;
        fam[i].offset_across = sh.families[i].offset_across;
        fam[i].dash_count = sh.families[i].dash_count;
        fam[i].dashes = sh.families[i].dashes;
      }
      gh.angle_unit = sh.angle_unit;
      gh.nesting = sh.nesting;
      gh.map = sh.map;
      gh.family_count = sh.family_count;
      gh.families = fam;
      if (gshgeom_hatch_pieces(gshscene_resource_path(line), hatch_expect_rule, &gh, &chain, 0, NULL, NULL, &pieces) !=
          GSHGEOM_OK) {
        ok = 0;
      } else {
        fputs("\"hatch_pieces\": [", out);
        size_t n = gshgeom_hatch_pieces_count(pieces);
        for (size_t i = 0; i < n; i++) {
          double xy[4];
          int dot = 0;
          gshgeom_hatch_pieces_get(pieces, i, xy, &dot);
          fprintf(out, "%s[%.17g, %.17g, %.17g, %.17g]", i ? ", " : "", xy[0], -xy[1], xy[2], -xy[3]);
        }
        fputs("], ", out);
        gshgeom_hatch_pieces_destroy(pieces);
        ok = n > 0 && ok;
      }
    }
  }
  if (dash_expect_dashes) {
    /* The dashes the scene means, by shape-geometry's own definition of a dash pattern (SG21): where the stroke is drawn, as
     * distances along the subpath in model units. */
    DashList d;
    d.n = 0;
    if (gshgeom_stroke_dash_each(dash_expect_dashes, dash_expect_count, dash_expect_offset, dash_expect_length, GSHGEOM_STROKE_DASH_STEPS_DEFAULT, dash_collect,
            &d) != GSHGEOM_OK) {
      ok = 0;
    }
    fprintf(out, "\"dash_length\": %.17g, \"dash_intervals\": [", dash_expect_length);
    for (size_t i = 0; i < d.n; i++) {
      fprintf(out, "%s[%.17g, %.17g]", i ? ", " : "", d.iv[i][0], d.iv[i][1]);
    }
    fputs("], ", out);
    if (ltype_expect_text) {
      fprintf(out, "\"ltype_text\": \"%s\", \"ltype_style\": \"%s\", ", ltype_expect_text, ltype_expect_style);
    }
  }
  fputs("\"probes\": ", out);
  if (line && fill && hatch_expect) {
    fputs("[]", out); /* the hatch's expectation is its pieces, above */
  } else if (line && fill) {
    ok = write_fill_probes(out, gshscene_resource_path(line), rule, x0, y0, x1, y1) && ok;
  } else if (line) {
    ok = write_probes(out, line, st, x0, y0, x1, y1) && ok;
  } else {
    fputs("[]", out);
  }
  fputs("}\n", out);
  fclose(out);
  return ok;
}

int main(int argc, char ** argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: oracle-fixtures DIR\n");
    return 2;
  }
  const char * dir = argv[1];
  int ok = 1;
  Fixture f;
  /* An empty scene in millimetres and in inches. */
  ok = fixture_begin(&f) && emit(dir, "empty", &f, NULL, NULL, GSHSCENE_UNIT_MILLIMETER, 4, 0, 0, 0, 0, NULL, 0);
  fixture_end(&f);
  ok = fixture_begin(&f) && ok && emit(dir, "empty-inch", &f, NULL, NULL, GSHSCENE_UNIT_INCH, 1, 0, 0, 0, 0, NULL, 0);
  fixture_end(&f);
  /* A horizontal line of width 2. */
  {
    const double xy[] = {0, 0, 10, 0};
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * line = polyline(&f, xy, 2, 0);
    const GSHSCENE_Resource * st = style(&f, 2.0, NULL);
    ok = ok && stroke(&f, line, st) && emit(dir, "line", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -4, 13, 4, xy, 2);
    fixture_end(&f);
  }
  /* An L with a right-angle miter. */
  {
    const double xy[] = {0, 0, 10, 0, 10, 10};
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * line = polyline(&f, xy, 3, 0);
    const GSHSCENE_Resource * st = style(&f, 1.5, NULL);
    ok = ok && stroke(&f, line, st) && emit(dir, "elbow", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -13, 13, 3, xy, 3);
    fixture_end(&f);
  }
  /* A closed rectangle: the join at its first vertex. */
  {
    const double xy[] = {0, 0, 12, 0, 12, 6, 0, 6};
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * line = polyline(&f, xy, 4, 1);
    const GSHSCENE_Resource * st = style(&f, 1.0, NULL);
    ok = ok && stroke(&f, line, st) && emit(dir, "rectangle", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -9, 15, 3, xy, 4);
    fixture_end(&f);
  }
  /* A taper along one line, then a corner of 135 degrees with a swell. */
  {
    const double xy[] = {0, 0, 10, 0, 17, 7};
    const GSHGEOM_Width_Stop stops[] = {{0.0, 1.0}, {10.0, 0.4}, {17.0, 1.6}};
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * prof = profile(&f, stops, 3);
    const GSHSCENE_Resource * line = polyline(&f, xy, 3, 0);
    const GSHSCENE_Resource * st = style(&f, 2.0, prof);
    ok = ok && stroke(&f, line, st) && emit(dir, "taper", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -11, 21, 3, xy, 3);
    fixture_end(&f);
  }
  /* A profile with a stop inside a segment and the corner of a quarter turn. */
  {
    const double xy[] = {0, 0, 8, 0, 8, 8};
    const GSHGEOM_Width_Stop stops[] = {{0.0, 0.5}, {4.0, 2.0}, {12.0, 2.0}, {16.0, 0.5}};
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * prof = profile(&f, stops, 4);
    const GSHSCENE_Resource * line = polyline(&f, xy, 3, 0);
    const GSHSCENE_Resource * st = style(&f, 1.0, prof);
    ok = ok && stroke(&f, line, st) && emit(dir, "swell", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -11, 12, 3, xy, 3);
    fixture_end(&f);
  }
  /* A line, a tangent circular arc and a line: bulges. */
  {
    ok = fixture_begin(&f) && ok;
    GSHGEOM_Path * p = NULL;
    const GSHSCENE_Resource * line = NULL;
    ok = ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_move_to(p, pt(0, 0));
      gshgeom_path_line_to(p, pt(6, 0));
      /* A semicircle of radius 3 about (6, 3), leaving (6, 0) heading +x and arriving at (6, 6) heading -x. */
      gshgeom_path_arc_center_to(p, pt(6, 3), 3.0, 3.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 180.0, NULL);
      gshgeom_path_line_to(p, pt(0, 6));
      ok = gshscene_store_intern_path(f.store, p, &line) == GSHSCENE_OK;
      gshgeom_path_destroy(p);
    }
    const GSHSCENE_Resource * st = ok ? style(&f, 1.2, NULL) : NULL;
    if (ok) {
      keep(&f, line);
    }
    static const double corners[] = {0, 0, 6, 0, 6, 6, 0, 6};
    ok = ok && stroke(&f, line, st) && emit(dir, "bulge", &f, line, st, GSHSCENE_UNIT_MILLIMETER, 4, -3, -10, 13, 3, corners, 4);
    fixture_end(&f);
  }
  /* A dashed polyline with an offset: the linetype must draw where the geometry's dashes are. */
  {
    static const double xy[] = {0, 0, 30, 0, 30, 12};
    static const double dashes[4] = {4.0, 2.0, 1.0, 2.0};
    GSHSCENE_Stroke_Style st;
    const GSHSCENE_Resource * style_resource = NULL;
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * line = polyline(&f, xy, 3, 0);
    gshscene_stroke_style_init(&st);
    st.width = 1.0;
    st.dash_count = 4;
    st.dashes = dashes;
    st.dash_offset = 3.0;
    ok = ok && gshscene_store_intern_stroke_style(f.store, &st, &style_resource) == GSHSCENE_OK;
    if (ok) {
      keep(&f, style_resource);
      dash_expect_dashes = dashes;
      dash_expect_count = 4;
      dash_expect_offset = 3.0;
      dash_expect_length = 42.0;
      /* The probes are of the undashed stroke of the same width (the reader has no linetypes to draw); the dash intervals are
       * checked against the linetype separately. */
      const GSHSCENE_Resource * plain = style(&f, 1.0, NULL);
      ok = stroke(&f, line, style_resource) &&
          emit(dir, "dashed", &f, line, plain, GSHSCENE_UNIT_MILLIMETER, 4, -3, -15, 33, 3, xy, 3);
      dash_expect_dashes = NULL;
    }
    fixture_end(&f);
  }
  /* A linetype that carries a text: the file's complex linetype must read back in the reader with its text and its style, and
   * draw where the lowered dashes (the same linetype's pen-down lengths) are. */
  {
    static const double xy[] = {0, 0, 30, 0, 30, 12};
    GSHSCENE_Linetype_Element els[5];
    memset(els, 0, sizeof els);
    els[0].kind = GSHSCENE_LINETYPE_DASH;
    els[0].length = 4.0;
    els[1].kind = GSHSCENE_LINETYPE_SPACE;
    els[1].length = 2.0;
    els[2].kind = GSHSCENE_LINETYPE_TEXT;
    els[2].text = "AB";
    els[2].style = "Stamp";
    els[2].scale = 0.8;
    els[2].offset_x = -0.4;
    els[2].offset_y = -0.3;
    els[3].kind = GSHSCENE_LINETYPE_DASH;
    els[3].length = 1.0;
    els[4].kind = GSHSCENE_LINETYPE_SPACE;
    els[4].length = 2.0;
    GSHSCENE_Linetype lt;
    lt.name = "MARKED";
    lt.description = "dashes with a stamp";
    lt.element_count = 5;
    lt.elements = els;
    const GSHSCENE_Resource * lt_resource = NULL;
    ok = fixture_begin(&f) && ok;
    const GSHSCENE_Resource * line = polyline(&f, xy, 3, 0);
    GSHSCENE_Stroke_Style st;
    gshscene_stroke_style_init(&st);
    st.width = 1.0;
    const GSHSCENE_Resource * style_resource = NULL;
    ok = ok && gshscene_store_intern_linetype(f.store, &lt, &lt_resource) == GSHSCENE_OK;
    st.linetype = lt_resource;
    ok = ok && gshscene_store_intern_stroke_style(f.store, &st, &style_resource) == GSHSCENE_OK;
    if (ok) {
      keep(&f, lt_resource);
      keep(&f, style_resource);
      GSHSCENE_Stroke_Style lowered;
      ok = gshscene_resource_stroke_style(style_resource, &lowered) == GSHSCENE_OK;
      dash_expect_dashes = lowered.dashes;
      dash_expect_count = lowered.dash_count;
      dash_expect_offset = lowered.dash_offset;
      dash_expect_length = 42.0;
      ltype_expect_text = "AB";
      ltype_expect_style = "Stamp";
      const GSHSCENE_Resource * plain = style(&f, 1.0, NULL);
      ok = ok && stroke(&f, line, style_resource) &&
          emit(dir, "complex-linetype", &f, line, plain, GSHSCENE_UNIT_MILLIMETER, 4, -3, -15, 33, 3, xy, 3);
      dash_expect_dashes = NULL;
      ltype_expect_text = NULL;
    }
    fixture_end(&f);
  }
  /* Fills: nested squares of opposite winding, a rounded rectangle, a circle, a turned ellipse, a cubic blob, two shapes. */
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_move_to(p, pt(0, 0));
      gshgeom_path_line_to(p, pt(10, 0));
      gshgeom_path_line_to(p, pt(10, 10));
      gshgeom_path_line_to(p, pt(0, 10));
      gshgeom_path_close(p);
      gshgeom_path_move_to(p, pt(3, 3));
      gshgeom_path_line_to(p, pt(3, 7));
      gshgeom_path_line_to(p, pt(7, 7));
      gshgeom_path_line_to(p, pt(7, 3));
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-hole", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -2, -12, 12, 2, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_move_to(p, pt(2, 0));
      gshgeom_path_line_to(p, pt(8, 0));
      gshgeom_path_arc_center_to(p, pt(8, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 90.0, NULL);
      gshgeom_path_line_to(p, pt(10, 8));
      gshgeom_path_arc_center_to(p, pt(8, 8), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 90.0, NULL);
      gshgeom_path_line_to(p, pt(2, 10));
      gshgeom_path_arc_center_to(p, pt(2, 8), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 90.0, 90.0, NULL);
      gshgeom_path_line_to(p, pt(0, 2));
      gshgeom_path_arc_center_to(p, pt(2, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 180.0, 90.0, NULL);
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-rounded", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -2, -12, 12, 2, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_arc_center_to(p, pt(5, 5), 4.0, 4.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, NULL);
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-circle", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -1, -11, 11, 1, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_arc_center_to(p, pt(6, 6), 5.0, 1.5, 30.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, NULL);
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-ellipse", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -1, -12, 12, 1, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      const double w[3] = {1.0, 0.7071067811865476, 1.0};
      gshgeom_path_move_to(p, pt(0, 0));
      gshgeom_path_cubic_to(p, pt(0, 8), pt(10, 8), pt(10, 0));
      gshgeom_path_rational_quadratic_to(p, pt(5, -6), pt(0, 0), w);
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-curves", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -2, -8, 12, 5, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  {
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      gshgeom_path_move_to(p, pt(0, 0));
      gshgeom_path_line_to(p, pt(4, 0));
      gshgeom_path_line_to(p, pt(4, 4));
      gshgeom_path_line_to(p, pt(0, 4));
      gshgeom_path_close(p);
      gshgeom_path_move_to(p, pt(10, 0));
      gshgeom_path_line_to(p, pt(10, 4));
      gshgeom_path_line_to(p, pt(14, 4));
      gshgeom_path_line_to(p, pt(14, 0));
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, "fill-two", &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -2, -6, 16, 2, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  /* Partial arcs in edge paths, in each sense: half discs closed by a cubic, and elliptical sectors. */
  for (int variant = 0; variant < 4; variant++) {
    static const char * names[4] = {"fill-halfdisc-cw", "fill-halfdisc-ccw", "fill-sector-cw", "fill-sector-ccw"};
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      if (variant < 2) {
        double sign = variant == 0 ? 1.0 : -1.0;
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_arc_center_to(p, pt(5, 0), 5.0, 5.0, 0.0, GSHGEOM_ANGLE_DEGREES, 180.0, sign * 180.0, NULL);
        gshgeom_path_cubic_to(p, pt(10, sign * 6), pt(0, sign * 6), pt(0, 0));
      } else {
        /* An elliptical sector: from the center out to an arc of a turned ellipse, along it, and back. */
        double sweep = variant == 2 ? 100.0 : -100.0;
        gshgeom_path_move_to(p, pt(6, 6));
        gshgeom_path_line_to(p, pt(6 + 5.0 * 0.8660254037844387 - 0.0, 6 + 5.0 * 0.5));
        gshgeom_path_arc_center_to(p, pt(6, 6), 5.0, 2.5, 30.0, GSHGEOM_ANGLE_DEGREES, 0.0, sweep, NULL);
      }
      gshgeom_path_close(p);
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      ok = fill_item(&f, shape, GSHGEOM_FILL_NONZERO) &&
          emit_kind(dir, names[variant], &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -3, -14, 13, 6, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
    }
    fixture_end(&f);
  }
  /* Strokes no polyline states, written as their expansion: round joins and caps, a curve, dashes with round caps, a device width. */
  for (int variant = 0; variant < 4; variant++) {
    static const char * names[4] = {"expand-round", "expand-curve", "expand-dashed-round", "expand-device"};
    static const double dd[2] = {3.0, 2.0};
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      GSHSCENE_Stroke_Style st;
      gshscene_stroke_style_init(&st);
      st.width = 2.0;
      if (variant == 0) {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_line_to(p, pt(10, 0));
        gshgeom_path_line_to(p, pt(10, 8));
        st.cap = GSHSCENE_STROKE_CAP_ROUND;
        st.join = GSHSCENE_STROKE_JOIN_ROUND;
      } else if (variant == 1) {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_cubic_to(p, pt(0, 10), pt(12, 10), pt(12, 0));
        st.width = 1.5;
      } else if (variant == 2) {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_line_to(p, pt(24, 0));
        st.width = 1.2;
        st.cap = GSHSCENE_STROKE_CAP_ROUND;
        st.dash_count = 2;
        st.dashes = dd;
      } else {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_line_to(p, pt(10, 0));
        gshgeom_path_line_to(p, pt(10, 8));
        st.width = 10.0; /* CSS pixels: 2.6458 mm */
        st.width_space = GSHSCENE_STROKE_WIDTH_DEVICE;
      }
      const GSHSCENE_Resource * line = path_resource(&f, p);
      const GSHSCENE_Resource * sr = NULL;
      ok = line && gshscene_store_intern_stroke_style(f.store, &st, &sr) == GSHSCENE_OK;
      if (ok) {
        keep(&f, sr);
        expect_only_hatch = 1;
        ok = stroke(&f, line, sr) &&
            emit(dir, names[variant], &f, line, sr, GSHSCENE_UNIT_MILLIMETER, 4, -4, -14, 28, 6, NULL, 0);
        expect_only_hatch = 0;
      }
    }
    fixture_end(&f);
  }
  /* Hatch fills: the pattern lines carried through the hatch map must draw where shape-geometry's pieces are. */
  for (int variant = 0; variant < 3; variant++) {
    static const char * names[3] = {"hatch-diagonal", "hatch-dashed-turned", "hatch-ring"};
    static const double dash_pattern[2] = {4.0, -2.0};
    GSHGEOM_Path * p = NULL;
    ok = fixture_begin(&f) && ok && gshgeom_path_create(NULL, NULL, 2, &p) == GSHGEOM_OK;
    if (ok) {
      GSHSCENE_Hatch h;
      GSHSCENE_Hatch_Family fam[2];
      GSHGEOM_Map hmap;
      gshscene_hatch_init(&h);
      memset(fam, 0, sizeof fam);
      const GSHSCENE_Resource * pen = style(&f, 0.25, NULL);
      if (variant == 0) {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_line_to(p, pt(20, 0));
        gshgeom_path_line_to(p, pt(20, 12));
        gshgeom_path_line_to(p, pt(0, 12));
        gshgeom_path_close(p);
        fam[0].angle = 45.0;
        fam[0].offset_across = 3.0;
        h.family_count = 1;
      } else if (variant == 1) {
        gshgeom_path_arc_center_to(p, pt(10, 8), 8.0, 8.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, NULL);
        gshgeom_path_close(p);
        gshgeom_map_rotate(GSHGEOM_ANGLE_DEGREES, 20.0, &hmap);
        GSHGEOM_Map hs;
        gshgeom_map_scale(2, 1.5, 1.5, 1.0, &hs);
        gshgeom_map_compose(&hmap, &hs, &h.map);
        fam[0].angle = 0.0;
        fam[0].origin_x = 1.0;
        fam[0].origin_y = 0.5;
        fam[0].offset_along = 1.0;
        fam[0].offset_across = 3.0;
        fam[0].dash_count = 2;
        fam[0].dashes = dash_pattern;
        fam[1].angle = 90.0;
        fam[1].offset_across = 5.0;
        h.family_count = 2;
      } else {
        gshgeom_path_move_to(p, pt(0, 0));
        gshgeom_path_line_to(p, pt(20, 0));
        gshgeom_path_line_to(p, pt(20, 14));
        gshgeom_path_line_to(p, pt(0, 14));
        gshgeom_path_close(p);
        gshgeom_path_move_to(p, pt(6, 4));
        gshgeom_path_line_to(p, pt(6, 10));
        gshgeom_path_line_to(p, pt(14, 10));
        gshgeom_path_line_to(p, pt(14, 4));
        gshgeom_path_close(p);
        fam[0].angle = 135.0;
        fam[0].offset_across = 2.5;
        h.family_count = 1;
      }
      h.style = pen;
      h.families = fam;
      const GSHSCENE_Resource * hr = NULL;
      const GSHSCENE_Resource * shape = path_resource(&f, p);
      GSHSCENE_Paint paint;
      memset(&paint, 0, sizeof paint);
      paint.kind = GSHSCENE_PAINT_HATCH;
      paint.rgba[3] = 1.0;
      ok = gshscene_store_intern_hatch(f.store, &h, &hr) == GSHSCENE_OK;
      if (ok) {
        keep(&f, hr);
        paint.resource = hr;
        hatch_expect = hr;
        hatch_expect_rule = GSHGEOM_FILL_NONZERO;
        ok = shape && gshscene_list_fill(f.list, shape, NULL, GSHGEOM_FILL_NONZERO, &paint, 0, 0.0) == GSHSCENE_OK &&
            emit_kind(dir, names[variant], &f, shape, NULL, GSHSCENE_UNIT_MILLIMETER, 4, -3, -18, 24, 3, NULL, 0, 1, GSHGEOM_FILL_NONZERO);
        hatch_expect = NULL;
      }
    }
    fixture_end(&f);
  }
  if (!ok) {
    fprintf(stderr, "oracle-fixtures: a fixture failed\n");
    return 1;
  }
  return 0;
}
