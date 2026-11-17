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
 * A render to DXF driven by bytes: one entry point for libFuzzer and for the replay gate.
 *
 * Six header bytes choose the sink's configuration (color mode, a byte limit that may be tiny, a tolerance), the target's unit and
 * map, whether the render is strict, which write of the stream fails and which allocation fails.  The rest builds a list of up to
 * sixteen items: fills and strokes of paths with lines, quadratics, cubics, bulge arcs and closes, every join, cap and alignment,
 * dashes, a linetype of dashes, spaces, dots and text, a width profile, hatch fills, groups of every opacity and clips, under maps
 * that may reflect, turn, scale or be singular.  After the render the contract's invariants are checked, and a violation is an
 * `abort`:
 *
 * - the result is one a stream target may return, and only a failed write or a failed allocation leaves no complete document;
 * - what was written is a complete, well-formed document: an even number of lines, an integer code on every other line, sections
 *   opened and closed in order, the document ending in `EOF`, every entity handle unique, every entity inside a section;
 * - nothing is written for a render that was refused before it began, and a successful render writes something;
 * - the same render a second time writes the same bytes (S12), where nothing was made to fail;
 * - nothing leaks: the sink, the report and the list take every byte from a counting allocator and it says nothing is live.
 *
 * The replay fails if the corpus never reaches an outcome (a refusal, a limit, a failed write, a failed allocation, each entity
 * kind, a linetype with text): tools/gen-fuzz-corpus.py writes it.
 */

#include <ghoti.io/shape-dxf/shape-dxf.h>
#include <ghoti.io/shape-geometry/shape-geometry.h>
#include <ghoti.io/shape-scene/shape-scene.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond) \
  do { \
    if (!(cond)) { \
      fprintf(stderr, "fuzz_dxf: invariant failed: %s (line %d)\n", #cond, __LINE__); \
      abort(); \
    } \
  } while (0)

/* --- the outcomes the corpus must reach ----------------------------------------------------------- */

enum {
  OUT_OK = 0, OUT_STRICT_REFUSED, OUT_WRITE_FAILED, OUT_OOM, OUT_LIMIT, OUT_LWPOLYLINE, OUT_HATCH, OUT_LTYPE_TEXT,
  OUT_ENTRY_REFUSED, OUT_REPEATED, OUT_EMPTY_DOCUMENT, OUT_SCENE_REFUSED, OUT_COUNT
};

static const char * const outcome_names[OUT_COUNT] = {"ok", "strict, refused", "a failed write", "a failed allocation",
    "the byte limit", "an LWPOLYLINE written", "a HATCH written", "a linetype with text written", "an entry in the report",
    "a second render with the same bytes", "a document with no entity", "a record the store or the list refused"};

static unsigned long outcomes[OUT_COUNT];

int gshdxf_fuzz_unreached(void);

int gshdxf_fuzz_unreached(void) {
  int missing = 0;
  for (int i = 0; i < OUT_COUNT; i++) {
    if (outcomes[i] == 0) {
      fprintf(stderr, "fuzz_dxf: the corpus never reached: %s\n", outcome_names[i]);
      missing++;
    }
  }
  return missing;
}

/* --- a counting allocator that can fail one call -------------------------------------------------- */

typedef struct Counter {
  long live;
  long calls;
  long fail_at; /* -1 never */
  int failed;
} Counter;

static int fails(Counter * c) {
  if (c->fail_at >= 0 && c->calls++ == c->fail_at) {
    c->failed = 1;
    return 1;
  }
  return 0;
}

static void * c_malloc(void * ctx, size_t n) {
  Counter * c = ctx;
  if (fails(c)) {
    return NULL;
  }
  void * p = malloc(n ? n : 1);
  if (p) {
    c->live++;
  }
  return p;
}

static void * c_calloc(void * ctx, size_t k, size_t n) {
  Counter * c = ctx;
  if (fails(c)) {
    return NULL;
  }
  void * p = calloc(k ? k : 1, n ? n : 1);
  if (p) {
    c->live++;
  }
  return p;
}

static void * c_realloc(void * ctx, void * old, size_t n) {
  Counter * c = ctx;
  if (fails(c)) {
    return NULL;
  }
  void * p = realloc(old, n ? n : 1);
  if (p && !old) {
    c->live++;
  }
  return p;
}

static void c_free(void * ctx, void * p) {
  if (p) {
    ((Counter *)ctx)->live--;
  }
  free(p);
}

/* --- the input ---------------------------------------------------------------------------------------- */

typedef struct Input {
  const uint8_t * data;
  size_t size;
  size_t pos;
} Input;

static unsigned next(Input * in) {
  return in->pos < in->size ? in->data[in->pos++] : 0u;
}

/** A coordinate in `[-16, 16)` in steps of 1/8, with now and then a value on a boundary. */
static double coord(Input * in) {
  return ((int)next(in) - 128) / 8.0;
}

/* --- what the document is checked for ----------------------------------------------------------------- */

typedef struct Sink_Bytes {
  char * data;
  size_t size;
  size_t capacity;
  int calls;
  int fail_on;
} Sink_Bytes;

static GSHSCENE_Result sink_write(void * ctx, const void * data, size_t count) {
  Sink_Bytes * s = ctx;
  if (s->calls++ == s->fail_on) {
    return GSHSCENE_ERR_IO;
  }
  if (s->size + count > s->capacity) {
    size_t cap = s->capacity ? s->capacity : 4096;
    while (cap < s->size + count) {
      cap *= 2;
    }
    char * grown = realloc(s->data, cap);
    CHECK(grown);
    s->data = grown;
    s->capacity = cap;
  }
  memcpy(s->data + s->size, data, count);
  s->size += count;
  return GSHSCENE_OK;
}

/** A complete, well-formed document; counts the entities it holds by kind in @p seen. */
static void check_document(const char * text, size_t size, unsigned seen[3], int * ltype_text) {
  CHECK(size > 0 && text[size - 1] == '\n');
  size_t line = 0;
  size_t depth = 0; /* 0 outside a section, 1 inside */
  int in_entities = 0;
  int last_was_eof = 0;
  int code = -1;
  unsigned handle_count = 0;
  unsigned long * handles = NULL;
  size_t handles_cap = 0;
  int ltype_has_340 = 0;
  int in_ltype = 0;
  const char * p = text;
  const char * end = text + size;
  while (p < end) {
    const char * nl = memchr(p, '\n', (size_t)(end - p));
    CHECK(nl);
    size_t len = (size_t)(nl - p);
    CHECK(!(len && p[len - 1] == '\r'));
    if (line % 2 == 0) {
      CHECK(len > 0);
      char * e = NULL;
      char buf[32];
      CHECK(len < sizeof buf);
      memcpy(buf, p, len);
      buf[len] = 0;
      long v = strtol(buf, &e, 10);
      CHECK(*e == 0 && v >= 0 && v < 100000);
      code = (int)v;
    } else {
      CHECK(!last_was_eof);
      if (code == 0) {
        if (len == 7 && !memcmp(p, "SECTION", 7)) {
          CHECK(depth == 0);
          depth = 1;
        } else if (len == 6 && !memcmp(p, "ENDSEC", 6)) {
          CHECK(depth == 1);
          depth = 0;
          in_entities = 0;
        } else if (len == 3 && !memcmp(p, "EOF", 3)) {
          CHECK(depth == 0);
          last_was_eof = 1;
        } else if (in_entities) {
          if (len == 10 && !memcmp(p, "LWPOLYLINE", 10)) {
            seen[0]++;
          } else if (len == 5 && !memcmp(p, "HATCH", 5)) {
            seen[1]++;
          } else {
            seen[2]++;
          }
        }
        if (in_ltype && ltype_has_340) {
          *ltype_text = 1;
        }
        in_ltype = len == 5 && !memcmp(p, "LTYPE", 5);
        ltype_has_340 = 0;
      } else if (code == 2 && depth == 1 && len == 8 && !memcmp(p, "ENTITIES", 8)) {
        in_entities = 1;
      } else if (code == 340 && in_ltype) {
        ltype_has_340 = 1;
      } else if (code == 5) {
        /* a handle: unique across the document */
        char buf[32];
        CHECK(len > 0 && len < sizeof buf);
        memcpy(buf, p, len);
        buf[len] = 0;
        char * e = NULL;
        unsigned long h = strtoul(buf, &e, 16);
        CHECK(*e == 0);
        for (unsigned i = 0; i < handle_count; i++) {
          CHECK(handles[i] != h);
        }
        if (handle_count == handles_cap) {
          handles_cap = handles_cap ? handles_cap * 2 : 64;
          unsigned long * g = realloc(handles, handles_cap * sizeof *g);
          CHECK(g);
          handles = g;
        }
        handles[handle_count++] = h;
      }
    }
    line++;
    p = nl + 1;
  }
  if (in_ltype && ltype_has_340) {
    *ltype_text = 1;
  }
  CHECK(line % 2 == 0);
  CHECK(depth == 0);
  CHECK(last_was_eof);
  free(handles);
}

/* --- building the list ---------------------------------------------------------------------------------- */

typedef struct Build {
  GSHSCENE_Store * store;
  GSHSCENE_List * list;
  const GSHSCENE_Resource * held[64];
  size_t held_count;
  int stack[8]; /* 1 a group, 2 a clip, innermost last */
  int depth;
  int refused;
} Build;

static void hold(Build * b, const GSHSCENE_Resource * r) {
  if (r && b->held_count < sizeof b->held / sizeof b->held[0]) {
    b->held[b->held_count++] = r;
  } else if (r) {
    gshscene_resource_release(r);
  }
}

static void note(Build * b, GSHSCENE_Result r) {
  if (r != GSHSCENE_OK) {
    b->refused++;
  }
}

static GSHGEOM_Point pt(Input * in) {
  GSHGEOM_Point p = {coord(in), coord(in), 0.0};
  return p;
}

static const GSHSCENE_Resource * make_path(Build * b, Input * in, int plain) {
  GSHGEOM_Path * path = NULL;
  if (gshgeom_path_create(NULL, NULL, 2, &path) != GSHGEOM_OK) {
    return NULL;
  }
  unsigned n = 1 + next(in) % 8;
  gshgeom_path_move_to(path, pt(in));
  for (unsigned i = 0; i < n; i++) {
    switch (plain ? 0u : next(in) % 12) { /* plain: one subpath of lines, which a polyline states */
    case 0:
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
      gshgeom_path_line_to(path, pt(in));
      break;
    case 6:
      gshgeom_path_quadratic_to(path, pt(in), pt(in));
      break;
    case 7:
      gshgeom_path_cubic_to(path, pt(in), pt(in), pt(in));
      break;
    case 8:
    case 9: {
      GSHGEOM_Point q = pt(in);
      gshgeom_path_arc_bulge_to(path, q, ((int)next(in) - 128) / 32.0);
      break;
    }
    case 10:
      gshgeom_path_close(path);
      if (next(in) & 1) {
        gshgeom_path_move_to(path, pt(in));
      }
      break;
    default:
      gshgeom_path_move_to(path, pt(in));
      break;
    }
  }
  const GSHSCENE_Resource * r = NULL;
  if (gshscene_store_intern_path(b->store, path, &r) != GSHSCENE_OK) {
    r = NULL;
    b->refused++;
  }
  gshgeom_path_destroy(path);
  hold(b, r);
  return r;
}

/** A glyph run of one to three glyphs, each the outline @p outline at a position. */
static const GSHSCENE_Resource * make_run(Build * b, Input * in, const GSHSCENE_Resource * outline) {
  GSHSCENE_Glyph glyphs[3];
  memset(glyphs, 0, sizeof glyphs);
  unsigned n = 1 + next(in) % 3;
  for (unsigned i = 0; i < n; i++) {
    glyphs[i].id = i + 1;
    glyphs[i].x = coord(in);
    glyphs[i].y = coord(in);
    glyphs[i].outline = outline;
  }
  GSHSCENE_Glyph_Run run;
  memset(&run, 0, sizeof run);
  run.source = GSHSCENE_GLYPHS_FROM_OUTLINES;
  run.glyph_count = n;
  run.glyphs = glyphs;
  const GSHSCENE_Resource * r = NULL;
  if (gshscene_store_intern_glyph_run(b->store, &run, &r) != GSHSCENE_OK) {
    b->refused++;
    return outline;
  }
  hold(b, r);
  return r;
}

static GSHGEOM_Map make_map(Input * in) {
  GSHGEOM_Map m;
  gshgeom_map_identity(2, &m);
  switch (next(in) % 8) {
  case 1:
    gshgeom_map_translate(2, coord(in), coord(in), 0.0, &m);
    break;
  case 2:
    gshgeom_map_scale(2, 1.0 + ((int)next(in) - 128) / 64.0, 1.0 + ((int)next(in) - 128) / 64.0, 1.0, &m);
    break;
  case 3:
    gshgeom_map_rotate(GSHGEOM_ANGLE_DEGREES, (double)next(in) * 1.5, &m);
    break;
  case 4:
    gshgeom_map_scale(2, -1.0, 1.0, 1.0, &m);
    break;
  case 5:
    gshgeom_map_scale(2, 0.0, 1.0, 1.0, &m); /* singular */
    break;
  case 6:
    gshgeom_map_rotate(GSHGEOM_ANGLE_DEGREES, 90.0 * (next(in) % 4), &m);
    break;
  default:
    break;
  }
  return m;
}

static GSHSCENE_Paint make_paint(Input * in) {
  GSHSCENE_Paint p;
  memset(&p, 0, sizeof p);
  p.kind = GSHSCENE_PAINT_SOLID;
  p.rgba[0] = next(in) / 255.0;
  p.rgba[1] = next(in) / 255.0;
  p.rgba[2] = next(in) / 255.0;
  unsigned a = next(in) % 8;
  p.rgba[3] = a == 0 ? 0.0 : a == 1 ? 0.5 : 1.0;
  return p;
}

static const GSHSCENE_Resource * make_linetype(Build * b, Input * in) {
  static const char * const names[] = {"Dash", "a/b\\c", "DASHED", "x:y*", "D0123456789ABCDEF", "Continuous", "\xc3\xa9t\xc3\xa9"};
  static const char * const texts[] = {"A", "GAS", "\xe2\x82\xac", "\xf0\x9f\x99\x82", "a\xff" "b", "x y"};
  static const char * const styles[] = {"Standard", "Mono", "a/b", "ARIAL"};
  GSHSCENE_Linetype_Element els[6];
  memset(els, 0, sizeof els);
  unsigned n = 1 + next(in) % 5;
  els[0].kind = GSHSCENE_LINETYPE_DASH;
  els[0].length = 0.25 + next(in) / 16.0;
  for (unsigned i = 1; i < n; i++) {
    unsigned k = next(in) % 6;
    GSHSCENE_Linetype_Element * e = &els[i];
    if (k == 0) {
      e->kind = GSHSCENE_LINETYPE_DASH;
      e->length = 0.25 + next(in) / 16.0;
    } else if (k == 1) {
      e->kind = GSHSCENE_LINETYPE_SPACE;
      e->length = 0.25 + next(in) / 16.0;
    } else if (k == 2) {
      e->kind = GSHSCENE_LINETYPE_DOT;
    } else if (k == 5) {
      e->kind = GSHSCENE_LINETYPE_SHAPE;
      e->text = "SHP";
      e->style = "shapes.shx";
      e->scale = 1.0;
    } else {
      e->kind = GSHSCENE_LINETYPE_TEXT;
      e->text = texts[next(in) % 6];
      e->style = styles[next(in) % 4];
      e->scale = 0.25 + next(in) / 64.0;
      e->rotation = ((int)next(in) - 128) / 2.0;
      e->rotation_mode = next(in) % 3;
      e->offset_x = coord(in) / 8.0;
      e->offset_y = coord(in) / 8.0;
    }
  }
  GSHSCENE_Linetype lt;
  lt.name = names[next(in) % 7];
  lt.description = (next(in) & 1) ? "description" : NULL;
  lt.element_count = n;
  lt.elements = els;
  const GSHSCENE_Resource * r = NULL;
  if (gshscene_store_intern_linetype(b->store, &lt, &r) != GSHSCENE_OK) {
    b->refused++;
    return NULL;
  }
  hold(b, r);
  return r;
}

static const GSHSCENE_Resource * make_style(Build * b, Input * in) {
  GSHSCENE_Stroke_Style st;
  gshscene_stroke_style_init(&st);
  static const double dash_sets[][4] = {{0.5, 0.25, 0, 0}, {1, 1, 0.25, 1}, {0.125, 0.125, 0, 0}};
  static const double widths[] = {0.0, 0.05, 0.25, 1.0, 3.0};
  st.width = widths[next(in) % 5];
  st.join = next(in) % 3 ? 0 : next(in) % GSHSCENE_STROKE_JOIN_COUNT;
  st.cap = next(in) % 3 ? 0 : next(in) % 3;
  st.miter_limit = 1.0 + next(in) / 32.0;
  unsigned k = next(in) % 6;
  if (k == 1) {
    unsigned s = next(in) % 3;
    st.dash_count = s == 1 ? 4 : 2;
    st.dashes = dash_sets[s];
    st.dash_offset = next(in) % 4 ? 0.0 : next(in) / 16.0;
  } else if (k == 2 || k == 3) {
    st.linetype = make_linetype(b, in);
    if (next(in) % 4) {
      st.join = GSHSCENE_STROKE_JOIN_MITER; /* what a polyline states: a complex linetype is only written as one */
      st.cap = GSHSCENE_STROKE_CAP_BUTT;
    }
  } else if (k == 4) {
    st.alignment = 1 + next(in) % 2;
  } else if (k == 5) {
    GSHSCENE_Width_Stop stops[2] = {{0.0, 1.0}, {8.0, 0.25 + next(in) / 64.0}};
    const GSHSCENE_Resource * prof = NULL;
    if (gshscene_store_intern_width_profile(b->store, stops, 2, &prof) == GSHSCENE_OK) {
      hold(b, prof);
      st.width_profile = prof;
    }
  }
  if (next(in) % 5 == 0 && !st.linetype) {
    st.width_space = GSHSCENE_STROKE_WIDTH_DEVICE;
  }
  if (next(in) % 16 == 0) {
    st.width = -1.0; /* refused at intern */
  }
  const GSHSCENE_Resource * r = NULL;
  if (gshscene_store_intern_stroke_style(b->store, &st, &r) != GSHSCENE_OK) {
    b->refused++;
    return NULL;
  }
  hold(b, r);
  return r;
}

static void make_hatch_fill(Build * b, Input * in, const GSHSCENE_Resource * shape, const GSHGEOM_Map * map, int32_t layer) {
  const GSHSCENE_Resource * pen = NULL;
  GSHSCENE_Stroke_Style st;
  gshscene_stroke_style_init(&st);
  st.width = 0.05;
  if (gshscene_store_intern_stroke_style(b->store, &st, &pen) != GSHSCENE_OK) {
    b->refused++;
    return;
  }
  hold(b, pen);
  static const double dashes[3] = {0.5, -0.25, 0.0};
  GSHSCENE_Hatch_Family fam[2];
  memset(fam, 0, sizeof fam);
  unsigned families = 1 + next(in) % 2;
  for (unsigned i = 0; i < families; i++) {
    fam[i].angle = next(in) % 4 * 45.0;
    fam[i].origin_x = coord(in) / 4.0;
    fam[i].origin_y = coord(in) / 4.0;
    fam[i].offset_along = next(in) % 2 ? 0.0 : 0.1;
    fam[i].offset_across = 0.25 + next(in) / 64.0;
    if (next(in) % 2) {
      fam[i].dash_count = 3;
      fam[i].dashes = dashes;
    }
  }
  GSHSCENE_Hatch h;
  gshscene_hatch_init(&h);
  h.angle_unit = GSHGEOM_ANGLE_DEGREES;
  h.style = pen;
  h.nesting = next(in) % GSHSCENE_HATCH_NESTING_COUNT;
  h.family_count = families;
  h.families = fam;
  const GSHSCENE_Resource * hr = NULL;
  if (gshscene_store_intern_hatch(b->store, &h, &hr) != GSHSCENE_OK) {
    b->refused++;
    return;
  }
  hold(b, hr);
  GSHSCENE_Paint p;
  memset(&p, 0, sizeof p);
  p.kind = GSHSCENE_PAINT_HATCH;
  p.resource = hr;
  p.rgba[3] = 1.0;
  note(b, gshscene_list_fill(b->list, shape, map, next(in) & 1 ? GSHGEOM_FILL_EVEN_ODD : GSHGEOM_FILL_NONZERO, &p, layer, 0.0));
}

static void build(Build * b, Input * in) {
  unsigned items = next(in) % 17;
  for (unsigned i = 0; i < items; i++) {
    int32_t layer = (int32_t)(next(in) % 3);
    unsigned r = next(in);
    if (b->depth > 0 && r % 4 == 0) {
      note(b, b->stack[b->depth - 1] == 1 ? gshscene_list_group_pop(b->list) : gshscene_list_clip_pop(b->list));
      b->depth--;
      continue;
    }
    if (r % 11 == 0 && b->depth < 3) {
      if (next(in) % 3) {
        GSHSCENE_Group g;
        memset(&g, 0, sizeof g);
        unsigned o = next(in) % 4;
        g.opacity = o == 0 ? 0.0 : o == 1 ? 0.5 : 1.0;
        if (gshscene_list_group_push(b->list, &g, layer, 0.0) == GSHSCENE_OK) {
          b->stack[b->depth++] = 1;
        } else {
          b->refused++;
        }
      } else {
        const GSHSCENE_Resource * s = make_path(b, in, 0);
        GSHGEOM_Map m = make_map(in);
        if (s && gshscene_list_clip_push(b->list, s, &m, GSHGEOM_FILL_NONZERO, layer, 0.0) == GSHSCENE_OK) {
          b->stack[b->depth++] = 2;
        }
      }
      continue;
    }
    switch (r % 8) {
    case 0:
    case 1: {
      const GSHSCENE_Resource * s = make_path(b, in, 0);
      if (s && next(in) % 4 == 0) {
        s = make_run(b, in, s); /* the same shape as a glyph run: some glyphs at positions */
      }
      GSHGEOM_Map m = make_map(in);
      GSHSCENE_Paint p = make_paint(in);
      if (s) {
        note(b, gshscene_list_fill(b->list, s, &m, next(in) & 1 ? GSHGEOM_FILL_EVEN_ODD : GSHGEOM_FILL_NONZERO, &p, layer, 0.0));
      }
      break;
    }
    case 6: {
      const GSHSCENE_Resource * s = make_path(b, in, 0);
      GSHGEOM_Map m = make_map(in);
      if (s) {
        make_hatch_fill(b, in, s, &m, layer);
      }
      break;
    }
    default: {
      const GSHSCENE_Resource * s = make_path(b, in, next(in) % 2);
      const GSHSCENE_Resource * st = make_style(b, in);
      GSHGEOM_Map m = make_map(in);
      GSHSCENE_Paint p = make_paint(in);
      if (s && st) {
        note(b, gshscene_list_stroke(b->list, s, st, &m, &p, layer, 0.0));
      }
      break;
    }
    }
  }
  while (b->depth > 0) {
    note(b, b->stack[b->depth - 1] == 1 ? gshscene_list_group_pop(b->list) : gshscene_list_clip_pop(b->list));
    b->depth--;
  }
}

/* --- one render ------------------------------------------------------------------------------------------ */

typedef struct Config_Bytes {
  GSHDXF_Config config;
  uint32_t unit;
  uint32_t flags;
  int fail_write;
  long fail_alloc;
  int use_map;
  GSHGEOM_Map target_map;
} Config_Bytes;

static unsigned long limit_entries; /* entries of the last render that name the sink's own byte limit */

static int render_once(GSHSCENE_List * list, const Config_Bytes * cb, GSHSCENE_Allocator * alloc, Sink_Bytes * out,
    GSHSCENE_Result * result, size_t * entries) {
  GSHSCENE_Sink * sink = NULL;
  GSHDXF_Result cr = gshdxf_sink_create(alloc, NULL, &cb->config, &sink);
  if (cr != GSHDXF_OK) {
    CHECK(cr == GSHDXF_ERR_OOM);
    *result = GSHSCENE_ERR_OOM;
    return 0;
  }
  GSHSCENE_Writer writer = {sink_write, out};
  GSHSCENE_Target target;
  memset(&target, 0, sizeof target);
  target.kind = GSHSCENE_TARGET_STREAM;
  target.surface = &writer;
  target.unit = cb->unit;
  if (cb->use_map) {
    target.map = cb->target_map;
  }
  GSHSCENE_Report * report = NULL;
  if (gshscene_report_create(alloc, NULL, &report) != GSHSCENE_OK) {
    gshscene_sink_destroy(sink);
    *result = GSHSCENE_ERR_OOM;
    return 0;
  }
  GSHSCENE_Render_Request request;
  memset(&request, 0, sizeof request);
  request.list = list;
  request.target = &target;
  request.report = report;
  request.flags = cb->flags;
  GSHSCENE_Job job;
  memset(&job, 0, sizeof job);
  GSHSCENE_Result r = gshscene_sink_begin(sink, &request, &job);
  if (r == GSHSCENE_OK) {
    r = gshscene_sink_wait(sink, &job);
  }
  *result = r;
  *entries = gshscene_report_count(report);
  limit_entries = 0;
  for (size_t i = 0; i < *entries; i++) {
    GSHSCENE_Report_Entry e;
    if (gshscene_report_entry(report, i, &e) == GSHSCENE_OK && e.reason == GSHSCENE_REASON_RESOURCE_LIMIT) {
      limit_entries++;
    }
  }
  if (getenv("GSHDXF_FUZZ_TRACE")) {
    for (size_t i = 0; i < *entries; i++) {
      GSHSCENE_Report_Entry e;
      if (gshscene_report_entry(report, i, &e) == GSHSCENE_OK) {
        fprintf(stderr, "  entry class %d reason %d\n", (int)e.entry_class, (int)e.reason);
      }
    }
  }
  gshscene_report_destroy(report);
  gshscene_sink_destroy(sink);
  return 1;
}

int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  Input in = {data, size, 0};
  Counter counter = {0, 0, -1, 0};
  GSHSCENE_Allocator alloc;
  memset(&alloc, 0, sizeof alloc);
  alloc.ctx = &counter;
  alloc.malloc_fn = c_malloc;
  alloc.calloc_fn = c_calloc;
  alloc.realloc_fn = c_realloc;
  alloc.free_fn = c_free;

  Config_Bytes cb;
  memset(&cb, 0, sizeof cb);
  gshdxf_config_default(&cb.config);
  cb.config.color_mode = next(&in) % GSHDXF_COLOR_MODE_COUNT;
  unsigned lim = next(&in) % 8;
  cb.config.max_bytes = lim == 0 ? 300 : lim == 1 ? 3000 : 0;
  unsigned tol = next(&in) % 4;
  cb.config.tolerance = tol == 0 ? 0.0 : tol == 1 ? 0.5 : tol == 2 ? 0.0009765625 : 0.01;
  unsigned unit_byte = next(&in) % 5;
  static const uint32_t units[5] = {GSHSCENE_UNIT_MILLIMETER, GSHSCENE_UNIT_INCH, GSHSCENE_UNIT_POINT, GSHSCENE_UNIT_PIXEL,
      GSHSCENE_UNIT_MILLIMETER};
  cb.unit = units[unit_byte];
  unsigned mode = next(&in);
  cb.flags = (mode & 1) ? GSHSCENE_RENDER_STRICT : 0;
  cb.use_map = (mode & 2) != 0;
  if (cb.use_map) {
    gshgeom_map_scale(2, 1.0, (mode & 4) ? -1.0 : 1.0, 1.0, &cb.target_map);
  }
  unsigned fail = next(&in);
  cb.fail_write = (fail & 7) == 1 ? (int)(next(&in) % 3) : -1;
  cb.fail_alloc = (fail & 8) ? (long)next(&in) * 4 : -1;

  GSHSCENE_Store * store = NULL;
  GSHSCENE_List * list = NULL;
  Build b;
  memset(&b, 0, sizeof b);
  /* The scene is built with a working allocator; only the render is made to fail. */
  GSHSCENE_Allocator plain = alloc;
  Counter scene_counter = {0, 0, -1, 0};
  plain.ctx = &scene_counter;
  CHECK(gshscene_store_create(&plain, NULL, &store) == GSHSCENE_OK);
  CHECK(gshscene_list_create(&plain, NULL, store, &list) == GSHSCENE_OK);
  b.store = store;
  b.list = list;
  build(&b, &in);
  if (b.refused) {
    outcomes[OUT_SCENE_REFUSED]++;
  }
  if (gshscene_list_close(list) != GSHSCENE_OK) {
    /* An unbalanced list is the build's, not the sink's. */
    goto done;
  }

  {
    Sink_Bytes first = {NULL, 0, 0, 0, cb.fail_write};
    counter.fail_at = cb.fail_alloc;
    GSHSCENE_Result result = GSHSCENE_OK;
    size_t entries = 0;
    int ran = render_once(list, &cb, &alloc, &first, &result, &entries);
    CHECK(counter.live == 0);
    if (getenv("GSHDXF_FUZZ_TRACE")) {
      fprintf(stderr, "result %d, %zu bytes, %zu report entries, %zu items\n", (int)result, first.size, entries,
          gshscene_list_count(list));
    }
    CHECK(result == GSHSCENE_OK || result == GSHSCENE_ERR_REFUSED || result == GSHSCENE_ERR_IO || result == GSHSCENE_ERR_OOM ||
        result == GSHSCENE_ERR_LIMIT || result == GSHSCENE_ERR_UNSUPPORTED);
    if (getenv("GSHDXF_FUZZ_DUMP") && first.size) {
      fwrite(first.data, 1, first.size, stdout);
    }
    int disturbed = (cb.fail_write >= 0 && first.calls > cb.fail_write) || counter.failed;
    if (counter.failed) {
      outcomes[OUT_OOM]++;
    }
    if (cb.fail_write >= 0 && first.calls > cb.fail_write) {
      CHECK(result == GSHSCENE_ERR_IO || counter.failed); /* a failed allocation in the walk is the result that stands */
      if (result == GSHSCENE_ERR_IO) {
        outcomes[OUT_WRITE_FAILED]++;
      }
    }
    if (result == GSHSCENE_ERR_REFUSED) {
      outcomes[OUT_STRICT_REFUSED]++;
    }
    if (result == GSHSCENE_ERR_LIMIT || (ran && limit_entries)) {
      outcomes[OUT_LIMIT]++;
    }
    if (ran && !disturbed && result != GSHSCENE_ERR_UNSUPPORTED) {
      if (entries) {
        outcomes[OUT_ENTRY_REFUSED]++;
      }
      if (result == GSHSCENE_OK || result == GSHSCENE_ERR_LIMIT) {
        CHECK(first.size > 0);
        unsigned seen[3] = {0, 0, 0};
        int ltype_text = 0;
        check_document(first.data, first.size, seen, &ltype_text);
        if (seen[0]) {
          outcomes[OUT_LWPOLYLINE]++;
        }
        if (seen[1]) {
          outcomes[OUT_HATCH]++;
        }
        CHECK(seen[2] == 0); /* the sink writes polylines and hatches and nothing else */
        if (!seen[0] && !seen[1] && !seen[2]) {
          outcomes[OUT_EMPTY_DOCUMENT]++;
        }
        if (ltype_text) {
          outcomes[OUT_LTYPE_TEXT]++;
        }
        /* The same render again writes the same bytes (S12). */
        Sink_Bytes second = {NULL, 0, 0, 0, -1};
        Counter second_counter = {0, 0, -1, 0};
        GSHSCENE_Allocator alloc2 = alloc;
        alloc2.ctx = &second_counter;
        GSHSCENE_Result result2 = GSHSCENE_OK;
        size_t entries2 = 0;
        CHECK(render_once(list, &cb, &alloc2, &second, &result2, &entries2));
        CHECK(second_counter.live == 0);
        CHECK(result2 == result);
        CHECK(entries2 == entries);
        CHECK(second.size == first.size && (first.size == 0 || !memcmp(second.data, first.data, first.size)));
        outcomes[OUT_REPEATED]++;
        free(second.data);
      } else {
        /* A strict render refused by the plan or by what it found writes a prefix or nothing, never a malformed document. */
        if (first.size > 0) {
          unsigned seen[3] = {0, 0, 0};
          int ltype_text = 0;
          check_document(first.data, first.size, seen, &ltype_text);
        }
      }
    }
    free(first.data);
    if (result == GSHSCENE_OK) {
      outcomes[OUT_OK]++;
    }
  }

done:
  for (size_t i = 0; i < b.held_count; i++) {
    gshscene_resource_release(b.held[i]);
  }
  gshscene_list_destroy(list);
  gshscene_store_destroy(store);
  CHECK(scene_counter.live == 0);
  return 0;
}
