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
 * Builders shared by the writer's tests: a store and a list, a writer that collects bytes, one call that renders a list
 * to DXF text, and a reader of the text as tag pairs.
 */

#ifndef GHOTI_IO_GSHDXF_TEST_DXF_HELPERS_H
#define GHOTI_IO_GSHDXF_TEST_DXF_HELPERS_H

#include "test_helpers.h"

#include <ghoti.io/shape-geometry/shape-geometry.h>
#include <ghoti.io/shape-scene/shape-scene.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace dxf {

/** Where a stream target's bytes go in a test. */
struct Collector {
  std::string bytes;
  int calls = 0;
  int fail_on = -1; ///< The call (0 based) that fails with ERR_IO; -1: none.
  static GSHSCENE_Result write(void * ctx, const void * data, size_t count) {
    Collector * c = static_cast<Collector *>(ctx);
    if (c->calls++ == c->fail_on) {
      return GSHSCENE_ERR_IO;
    }
    c->bytes.append(static_cast<const char *>(data), count);
    return GSHSCENE_OK;
  }
};

inline GSHGEOM_Point P(double x, double y) {
  return GSHGEOM_Point{x, y, 0.0};
}

/** A store and a list: the scene a test records into. */
class Scene {
public:
  Scene() {
    EXPECT_EQ(gshscene_store_create(nullptr, nullptr, &store), GSHSCENE_OK);
    EXPECT_EQ(gshscene_list_create(nullptr, nullptr, store, &list), GSHSCENE_OK);
  }
  ~Scene() {
    for (const GSHSCENE_Resource * r : held) {
      gshscene_resource_release(r);
    }
    gshscene_list_destroy(list);
    gshscene_store_destroy(store);
  }
  Scene(const Scene &) = delete;
  Scene & operator=(const Scene &) = delete;

  /** Intern @p path (and keep the handle until the scene is gone). */
  const GSHSCENE_Resource * intern(GSHGEOM_Path * path) {
    const GSHSCENE_Resource * r = nullptr;
    EXPECT_EQ(gshscene_store_intern_path(store, path, &r), GSHSCENE_OK);
    held.push_back(r);
    return r;
  }
  /** The closed square `[x, x + s] x [y, y + s]`. */
  const GSHSCENE_Resource * square(double x, double y, double s) {
    GSHGEOM_Path * p = nullptr;
    EXPECT_EQ(gshgeom_path_create(nullptr, nullptr, 2, &p), GSHGEOM_OK);
    gshgeom_path_move_to(p, P(x, y));
    gshgeom_path_line_to(p, P(x + s, y));
    gshgeom_path_line_to(p, P(x + s, y + s));
    gshgeom_path_line_to(p, P(x, y + s));
    gshgeom_path_close(p);
    const GSHSCENE_Resource * r = intern(p);
    gshgeom_path_destroy(p);
    return r;
  }
  void close() {
    EXPECT_EQ(gshscene_list_close(list), GSHSCENE_OK);
  }

  GSHSCENE_Store * store = nullptr;
  GSHSCENE_List * list = nullptr;
  std::vector<const GSHSCENE_Resource *> held;
};

/** What a render gave. */
struct Result {
  GSHSCENE_Result result = GSHSCENE_OK;
  std::string bytes;
  int writes = 0;
  uint64_t hash = 0;
  int hash_ok = 0;
    GSHSCENE_Report * report = nullptr;
  ~Result() {
    gshscene_report_destroy(report);
  }
};

/** Render @p scene's list to DXF with the sink @p config on a stream of @p unit; @p flags are the request's. */
inline void render(Scene & scene, Result & out, uint32_t unit = GSHSCENE_UNIT_MILLIMETER, uint32_t flags = 0,
    const GSHDXF_Config * config = nullptr, int fail_on = -1) {
  GSHSCENE_Sink * sink = nullptr;
  ASSERT_EQ(gshdxf_sink_create(nullptr, nullptr, config, &sink), GSHDXF_OK);
  Collector collector;
  collector.fail_on = fail_on;
  GSHSCENE_Writer writer = {Collector::write, &collector};
  GSHSCENE_Target target;
  std::memset(&target, 0, sizeof target);
  target.kind = GSHSCENE_TARGET_STREAM;
  target.surface = &writer;
  target.unit = unit;
  ASSERT_EQ(gshscene_report_create(nullptr, nullptr, &out.report), GSHSCENE_OK);
  GSHSCENE_Render_Request request;
  std::memset(&request, 0, sizeof request);
  request.list = scene.list;
  request.target = &target;
  request.report = out.report;
  request.flags = flags;
  GSHSCENE_Job job;
  std::memset(&job, 0, sizeof job);
  out.result = gshscene_sink_begin(sink, &request, &job);
  if (out.result == GSHSCENE_OK) {
    out.result = gshscene_sink_wait(sink, &job);
  }
  out.bytes = collector.bytes;
  out.writes = collector.calls;
  out.hash_ok = gshdxf_sink_output_hash(&job, &out.hash) == GSHDXF_OK;
  gshscene_sink_destroy(sink);
}

using Tag = std::pair<int, std::string>;

/** The tag pairs of DXF text; the number of lines must be even and every code an integer. */
inline bool parse(const std::string & text, std::vector<Tag> & tags) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) {
      return false; // no final newline
    }
    lines.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  if (lines.size() % 2) {
    return false;
  }
  for (size_t i = 0; i < lines.size(); i += 2) {
    char * e = nullptr;
    long code = std::strtol(lines[i].c_str(), &e, 10);
    if (*e || lines[i].empty()) {
      return false;
    }
    tags.emplace_back(static_cast<int>(code), lines[i + 1]);
  }
  return true;
}

/** The names of the entities of the ENTITIES section, in order. */
inline std::vector<std::string> entity_names(const std::vector<Tag> & tags) {
  std::vector<std::string> out;
  bool in = false;
  for (size_t i = 0; i < tags.size(); i++) {
    if (tags[i].first == 2 && i > 0 && tags[i - 1].first == 0 && tags[i - 1].second == "SECTION") {
      in = tags[i].second == "ENTITIES";
    } else if (in && tags[i].first == 0) {
      if (tags[i].second == "ENDSEC") {
        in = false;
      } else {
        out.push_back(tags[i].second);
      }
    }
  }
  return out;
}

/** The values of the report's entries of a class and reason, counted. */
inline size_t count_entries(const GSHSCENE_Report * report, GSHSCENE_Entry_Class cls, GSHSCENE_Reason reason) {
  size_t n = 0;
  size_t total = gshscene_report_count(report);
  for (size_t i = 0; i < total; i++) {
    GSHSCENE_Report_Entry e;
    if (gshscene_report_entry(report, i, &e) == GSHSCENE_OK && e.entry_class == cls && e.reason == reason) {
      n++;
    }
  }
  return n;
}

} // namespace dxf

#endif /* GHOTI_IO_GSHDXF_TEST_DXF_HELPERS_H */
