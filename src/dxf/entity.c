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

GSHSCENE_Result gshdxf_run_pattern(Gshdxf_Run * run, const double * elements, size_t count, const char ** name) {
  uint64_t key = 0xcbf29ce484222325ull;
  for (size_t i = 0; i < count; i++) {
    key = gshdxf_fnv(key, &elements[i], sizeof elements[i]);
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
  p->key = key;
  p->elements = copy;
  p->count = count;
  snprintf(p->name, sizeof p->name, "D%016llX", (unsigned long long)key);
  *name = p->name;
  return GSHSCENE_OK;
}

void gshdxf_run_pattern_truncate(Gshdxf_Run * run, size_t mark) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  while (run->pattern_count > mark) {
    a->free_fn(a->ctx, run->patterns[--run->pattern_count].elements);
  }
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
