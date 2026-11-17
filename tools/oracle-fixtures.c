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
 *   usage: oracle-fixtures DIR
 */

#include <ghoti.io/shape-dxf/shape-dxf.h>
#include <ghoti.io/shape-scene/shape-scene.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GSHSCENE_Result file_write(void * ctx, const void * bytes, size_t count) {
  return fwrite(bytes, 1, count, (FILE *)ctx) == count ? GSHSCENE_OK : GSHSCENE_ERR_IO;
}

typedef struct Fixture {
  GSHSCENE_Store * store;
  GSHSCENE_List * list;
} Fixture;

static int fixture_begin(Fixture * f) {
  return gshscene_store_create(NULL, NULL, &f->store) == GSHSCENE_OK &&
      gshscene_list_create(NULL, NULL, f->store, &f->list) == GSHSCENE_OK;
}

static void fixture_end(Fixture * f) {
  gshscene_list_destroy(f->list);
  gshscene_store_destroy(f->store);
}

/** Render @p f's closed list to DIR/NAME.dxf and write DIR/NAME.expect.json with @p expect. */
static int emit(const char * dir, const char * name, Fixture * f, uint32_t unit, const char * expect) {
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
  fputs(expect, out);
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
  {
    Fixture f;
    ok = fixture_begin(&f) &&
        emit(dir, "empty", &f, GSHSCENE_UNIT_MILLIMETER, "{\"insunits\": 4, \"entities\": []}\n");
    fixture_end(&f);
  }
  {
    Fixture f;
    ok = ok && fixture_begin(&f) &&
        emit(dir, "empty-inch", &f, GSHSCENE_UNIT_INCH, "{\"insunits\": 1, \"entities\": []}\n");
    fixture_end(&f);
  }
  if (!ok) {
    fprintf(stderr, "oracle-fixtures: a fixture failed\n");
    return 1;
  }
  return 0;
}
