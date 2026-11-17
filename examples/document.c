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
 * The smallest render: one wide line written to a DXF document in memory, and the document checked.
 *
 * A DXF sink is made once; a render is one request with a closed list, a stream target whose unit is stated and a
 * report.  The bytes arrive through the target's writer.  The stroke leaves as one LWPOLYLINE with its width, because a
 * miter-joined, butt-capped stroke of a straight line is something a DXF polyline states exactly.  The program exits
 * non-zero if the document is not what a reader expects of a drawing: a HEADER first, one polyline, the end marker last.
 */

#include <ghoti.io/shape-dxf/shape-dxf.h>
#include <ghoti.io/shape-geometry/shape-geometry.h>
#include <ghoti.io/shape-scene/shape-scene.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Memory {
  char * data;
  size_t size;
} Memory;

static GSHSCENE_Result memory_write(void * ctx, const void * bytes, size_t count) {
  Memory * m = ctx;
  char * grown = realloc(m->data, m->size + count);
  if (!grown) {
    return GSHSCENE_ERR_IO;
  }
  memcpy(grown + m->size, bytes, count);
  m->data = grown;
  m->size += count;
  return GSHSCENE_OK;
}

int main(void) {
  GSHSCENE_Store * store = NULL;
  GSHSCENE_List * list = NULL;
  GSHSCENE_Report * report = NULL;
  GSHSCENE_Sink * sink = NULL;
  const GSHSCENE_Resource * line = NULL;
  const GSHSCENE_Resource * style = NULL;
  GSHGEOM_Path * path = NULL;
  GSHSCENE_Stroke_Style st;
  GSHSCENE_Paint red;
  memset(&red, 0, sizeof red);
  red.kind = GSHSCENE_PAINT_SOLID;
  red.rgba[0] = 1.0;
  red.rgba[3] = 1.0;
  gshscene_stroke_style_init(&st);
  st.width = 2.0;
  GSHGEOM_Point a = {0.0, 0.0, 0.0};
  GSHGEOM_Point b = {40.0, 10.0, 0.0};
  if (gshscene_store_create(NULL, NULL, &store) != GSHSCENE_OK || gshscene_list_create(NULL, NULL, store, &list) != GSHSCENE_OK ||
      gshgeom_path_create(NULL, NULL, 2, &path) != GSHGEOM_OK || gshgeom_path_move_to(path, a) != GSHGEOM_OK ||
      gshgeom_path_line_to(path, b) != GSHGEOM_OK || gshscene_store_intern_path(store, path, &line) != GSHSCENE_OK ||
      gshscene_store_intern_stroke_style(store, &st, &style) != GSHSCENE_OK ||
      gshscene_list_stroke(list, line, style, NULL, &red, 0, 0.0) != GSHSCENE_OK ||
      gshscene_list_close(list) != GSHSCENE_OK || gshscene_report_create(NULL, NULL, &report) != GSHSCENE_OK ||
      gshdxf_sink_create(NULL, NULL, NULL, &sink) != GSHDXF_OK) {
    fprintf(stderr, "setup failed\n");
    return 1;
  }
  Memory memory = {NULL, 0};
  GSHSCENE_Writer writer = {memory_write, &memory};
  GSHSCENE_Target target;
  memset(&target, 0, sizeof target);
  target.kind = GSHSCENE_TARGET_STREAM;
  target.surface = &writer;
  target.unit = GSHSCENE_UNIT_MILLIMETER;
  GSHSCENE_Render_Request request;
  memset(&request, 0, sizeof request);
  request.list = list;
  request.target = &target;
  request.report = report;
  int ok = gshscene_sink_render(sink, &request) == GSHSCENE_OK && memory.size > 16 &&
      memcmp(memory.data, "  0\nSECTION\n  2\nHEADER\n", 22) == 0 && memcmp(memory.data + memory.size - 8, "  0\nEOF\n", 8) == 0;
  size_t polylines = 0;
  for (size_t i = 0; ok && i + 10 < memory.size; i++) {
    if (memcmp(memory.data + i, "\nLWPOLYLINE\n", 12) == 0) {
      polylines++;
    }
  }
  ok = ok && polylines == 1;
  printf("wrote %zu bytes of DXF with %zu polyline %s\n", memory.size, polylines, ok ? "(ok)" : "(BAD)");
  free(memory.data);
  gshgeom_path_destroy(path);
  gshscene_resource_release(line);
  gshscene_resource_release(style);
  gshscene_sink_destroy(sink);
  gshscene_report_destroy(report);
  gshscene_list_destroy(list);
  gshscene_store_destroy(store);
  return ok ? 0 : 1;
}
