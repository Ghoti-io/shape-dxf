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
 * Entities: the records of the ENTITIES section.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64_t gshdxf_run_handle(Gshdxf_Run * run) {
  return run->next_handle++;
}

GSHSCENE_Result gshdxf_run_layer(Gshdxf_Run * run, int32_t layer) {
  if (layer == 0) {
    return GSHSCENE_OK;
  }
  for (size_t i = 0; i < run->layer_count; i++) {
    if (run->layers[i] == layer) {
      return GSHSCENE_OK;
    }
  }
  if (run->layer_count == run->layer_capacity) {
    size_t cap = run->layer_capacity ? run->layer_capacity * 2 : 8;
    const GSHSCENE_Allocator * a = &run->sink->alloc;
    int32_t * grown = a->realloc_fn(a->ctx, run->layers, cap * sizeof *grown);
    if (!grown) {
      return GSHSCENE_ERR_OOM;
    }
    run->layers = grown;
    run->layer_capacity = cap;
  }
  run->layers[run->layer_count++] = layer;
  return GSHSCENE_OK;
}

/** Fold a 64-bit value into an FNV key as eight bytes, least significant first: the key, and the name made from it, must not depend on
 *  the byte order of the host (S12), which hashing the object's own bytes would. */
static uint64_t fnv_u64(uint64_t key, uint64_t v) {
  unsigned char b[8];
  for (int i = 0; i < 8; i++) {
    b[i] = (unsigned char)(v >> (8 * i));
  }
  return gshdxf_fnv(key, b, sizeof b);
}

static uint64_t fnv_double(uint64_t key, double d) {
  uint64_t bits;
  memcpy(&bits, &d, sizeof bits);
  return fnv_u64(key, bits);
}

GSHSCENE_Result gshdxf_run_pattern(Gshdxf_Run * run, const double * elements, size_t count, const char ** name) {
  uint64_t key = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < count; i++) {
    key = fnv_double(key, elements[i]);
  }
  for (size_t i = 0; i < run->pattern_count; i++) {
    if (run->patterns[i].key == key && run->patterns[i].count == count &&
        memcmp(run->patterns[i].elements, elements, count * sizeof *elements) == 0) {
      *name = run->patterns[i].name;
      return GSHSCENE_OK;
    }
  }
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  if (run->pattern_count == run->pattern_capacity) {
    size_t cap = run->pattern_capacity ? run->pattern_capacity * 2 : 4;
    Gshdxf_Pattern * grown = a->realloc_fn(a->ctx, run->patterns, cap * sizeof *grown);
    if (!grown) {
      return GSHSCENE_ERR_OOM;
    }
    run->patterns = grown;
    run->pattern_capacity = cap;
  }
  double * copy = a->malloc_fn(a->ctx, count * sizeof *copy);
  if (!copy) {
    return GSHSCENE_ERR_OOM;
  }
  memcpy(copy, elements, count * sizeof *copy);
  Gshdxf_Pattern * p = &run->patterns[run->pattern_count++];
  memset(p, 0, sizeof *p);
  p->key = key;
  p->elements = copy;
  p->count = count;
  snprintf(p->name, sizeof p->name, "D%016llX", (unsigned long long)key);
  *name = p->name;
  return GSHSCENE_OK;
}

void gshdxf_run_pattern_free(const GSHSCENE_Allocator * a, Gshdxf_Pattern * p) {
  a->free_fn(a->ctx, p->elements);
  a->free_fn(a->ctx, p->parts);
}

void gshdxf_run_pattern_truncate(Gshdxf_Run * run, size_t mark) {
  while (run->pattern_count > mark) {
    gshdxf_run_pattern_free(&run->sink->alloc, &run->patterns[--run->pattern_count]);
  }
}

void gshdxf_run_style_truncate(Gshdxf_Run * run, size_t mark) {
  if (run->style_count > mark) {
    run->style_count = mark;
  }
}

static int same_name(const char * a, const char * b) {
  for (; *a && *b; a++, b++) {
    unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
    if ((x >= 'a' && x <= 'z' ? x - 32 : x) != (y >= 'a' && y <= 'z' ? y - 32 : y)) {
      return 0;
    }
  }
  return *a == *b;
}

/** A name a table can hold: the characters DXF forbids in one become '_'. */
static void safe_name(char * out, size_t size, const char * name) {
  size_t n = 0;
  for (const unsigned char * s = (const unsigned char *)name; *s && n + 1 < size; s++) {
    out[n++] = strchr("<>/\\\":;?*|,=`", *s) ? '_' : (char)*s;
  }
  out[n] = '\0';
}

/** The index of the text style @p name in the document's, registering it; SIZE_MAX for "Standard". */
static GSHSCENE_Result style_index(Gshdxf_Run * run, const char * name, size_t * out) {
  if (same_name(name, "Standard")) {
    *out = SIZE_MAX;
    return GSHSCENE_OK;
  }
  for (size_t i = 0; i < run->style_count; i++) {
    if (same_name(run->styles[i], name)) {
      *out = i;
      return GSHSCENE_OK;
    }
  }
  if (run->style_count == run->style_capacity) {
    size_t cap = run->style_capacity ? run->style_capacity * 2 : 4;
    const char ** grown = run->sink->alloc.realloc_fn(run->sink->alloc.ctx, (void *)run->styles, cap * sizeof *grown);
    if (!grown) {
      return GSHSCENE_ERR_OOM;
    }
    run->styles = grown;
    run->style_capacity = cap;
  }
  run->styles[run->style_count] = name;
  *out = run->style_count++;
  return GSHSCENE_OK;
}

static int name_taken(const Gshdxf_Run * run, const char * name) {
  if (same_name(name, "ByBlock") || same_name(name, "ByLayer") || same_name(name, "Continuous")) {
    return 1;
  }
  if (name[0] == 'D' && strlen(name) == 17 && strspn(name + 1, "0123456789ABCDEFabcdef") == 16) {
    return 1; /* the shape a simple pattern's name has */
  }
  for (size_t i = 0; i < run->pattern_count; i++) {
    if (same_name(run->patterns[i].name, name)) {
      return 1;
    }
  }
  return 0;
}

GSHSCENE_Result gshdxf_run_complex_pattern(Gshdxf_Run * run, const char * name, const char * description,
    const Gshdxf_Part * parts, const char * const * style_names, size_t count, const char ** out_name) {
  uint64_t key = 0xcbf29ce484222325ull;
  key = gshdxf_fnv(key, name, strlen(name) + 1);
  for (size_t i = 0; i < count; i++) {
    const Gshdxf_Part * p = &parts[i];
    key = fnv_u64(key, (uint64_t)(int64_t)p->text);
    key = fnv_double(key, p->length);
    key = fnv_u64(key, (uint64_t)(int64_t)p->absolute);
    key = fnv_double(key, p->scale);
    key = fnv_double(key, p->rotation);
    key = fnv_double(key, p->x);
    key = fnv_double(key, p->y);
    if (p->text) {
      key = gshdxf_fnv(key, p->string, strlen(p->string) + 1);
      key = gshdxf_fnv(key, style_names[i], strlen(style_names[i]) + 1);
    }
  }
  for (size_t i = 0; i < run->pattern_count; i++) {
    const Gshdxf_Pattern * q = &run->patterns[i];
    if (q->parts && q->key == key && q->part_count == count) {
      *out_name = q->name;
      return GSHSCENE_OK;
    }
  }
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  if (run->pattern_count == run->pattern_capacity) {
    size_t cap = run->pattern_capacity ? run->pattern_capacity * 2 : 4;
    Gshdxf_Pattern * grown = a->realloc_fn(a->ctx, run->patterns, cap * sizeof *grown);
    if (!grown) {
      return GSHSCENE_ERR_OOM;
    }
    run->patterns = grown;
    run->pattern_capacity = cap;
  }
  Gshdxf_Part * copy = a->malloc_fn(a->ctx, count * sizeof *copy);
  if (!copy) {
    return GSHSCENE_ERR_OOM;
  }
  memcpy(copy, parts, count * sizeof *copy);
  size_t style_mark = run->style_count;
  for (size_t i = 0; i < count; i++) {
    if (copy[i].text) {
      GSHSCENE_Result r = style_index(run, style_names[i], &copy[i].style);
      if (r != GSHSCENE_OK) {
        gshdxf_run_style_truncate(run, style_mark);
        a->free_fn(a->ctx, copy);
        return r;
      }
    }
  }
  Gshdxf_Pattern * p = &run->patterns[run->pattern_count];
  memset(p, 0, sizeof *p);
  char base[sizeof p->name - 8];
  safe_name(base, sizeof base, name);
  snprintf(p->name, sizeof p->name, "%s", base);
  for (unsigned n = 2; name_taken(run, p->name); n++) {
    snprintf(p->name, sizeof p->name, "%s_%u", base, n);
  }
  p->key = key;
  p->parts = copy;
  p->part_count = count;
  p->description = description;
  run->pattern_count++;
  *out_name = p->name;
  return GSHSCENE_OK;
}

void gshdxf_run_extend(Gshdxf_Run * run, double x, double y) {
  if (run->extents_empty) {
    run->min[0] = run->max[0] = x;
    run->min[1] = run->max[1] = y;
    run->extents_empty = 0;
    return;
  }
  if (x < run->min[0]) {
    run->min[0] = x;
  }
  if (x > run->max[0]) {
    run->max[0] = x;
  }
  if (y < run->min[1]) {
    run->min[1] = y;
  }
  if (y > run->max[1]) {
    run->max[1] = y;
  }
}

/** The tags every entity starts with, up to and including its color and transparency. */
void gshdxf_ent_common(Gshdxf_Run * run, const char * type, int32_t layer, const Gshdxf_Color * color, const char * linetype) {
  Gshdxf_Buf * b = &run->body;
  char name[16];
  gshdxf_tag_begin(b, type);
  gshdxf_tag_hex(b, 5, gshdxf_run_handle(run));
  gshdxf_tag_hex(b, 330, GSHDXF_H_BLOCK_RECORD_MODEL);
  gshdxf_tag_str(b, 100, "AcDbEntity");
  gshdxf_layer_name(name, layer);
  gshdxf_tag_str(b, 8, name);
  if (linetype) {
    gshdxf_tag_str(b, 6, linetype);
  }
  if (color->aci) {
    gshdxf_tag_int(b, 62, color->aci);
  } else {
    gshdxf_tag_int(b, 420, ((long long)color->r << 16) | ((long long)color->g << 8) | color->b);
  }
  if (color->alpha != 255) {
    gshdxf_tag_int(b, 440, 0x02000000LL | color->alpha);
  }
}

void gshdxf_ent_lwpolyline(Gshdxf_Run * run, int32_t layer, const Gshdxf_Color * color, const Gshdxf_Vertex * v,
    size_t count, int closed, int per_vertex_widths, double const_width, const char * linetype) {
  Gshdxf_Buf * b = &run->body;
  gshdxf_ent_common(run, "LWPOLYLINE", layer, color, linetype);
  gshdxf_tag_str(b, 100, "AcDbPolyline");
  gshdxf_tag_int(b, 90, (long long)count);
  gshdxf_tag_int(b, 70, (closed ? 1 : 0) | (linetype ? 128 : 0));
  if (!per_vertex_widths && const_width != 0.0) {
    gshdxf_tag_real(b, 43, const_width);
  }
  for (size_t i = 0; i < count; i++) {
    gshdxf_tag_real(b, 10, v[i].x);
    gshdxf_tag_real(b, 20, v[i].y);
    if (per_vertex_widths) {
      gshdxf_tag_real(b, 40, v[i].start_width);
      gshdxf_tag_real(b, 41, v[i].end_width);
    }
    if (v[i].bulge != 0.0) {
      gshdxf_tag_real(b, 42, v[i].bulge);
    }
    gshdxf_run_extend(run, v[i].x, v[i].y);
  }
}
