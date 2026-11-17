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

/** pi: M_PI is not defined by every C library under a strict -std (mingw's is not). */
constexpr double kPi = 3.14159265358979323846264338327950288;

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
  /** A path from a callback that records its elements. */
  template <class F> const GSHSCENE_Resource * path(F && build) {
    GSHGEOM_Path * p = nullptr;
    EXPECT_EQ(gshgeom_path_create(nullptr, nullptr, 2, &p), GSHGEOM_OK);
    build(p);
    const GSHSCENE_Resource * r = intern(p);
    gshgeom_path_destroy(p);
    return r;
  }
  /** A polyline through @p pts, closed or not. */
  const GSHSCENE_Resource * polyline(std::vector<GSHGEOM_Point> pts, bool closed = false) {
    return path([&](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, pts[0]);
      for (size_t i = 1; i < pts.size(); i++) {
        gshgeom_path_line_to(p, pts[i]);
      }
      if (closed) {
        gshgeom_path_close(p);
      }
    });
  }
  /** A stroke style of @p width with the default (miter, butt, centered) unless @p edit changes it. */
  template <class F> const GSHSCENE_Resource * style(double width, F && edit) {
    GSHSCENE_Stroke_Style st;
    gshscene_stroke_style_init(&st);
    st.width = width;
    edit(st);
    const GSHSCENE_Resource * r = nullptr;
    EXPECT_EQ(gshscene_store_intern_stroke_style(store, &st, &r), GSHSCENE_OK);
    held.push_back(r);
    return r;
  }
  const GSHSCENE_Resource * style(double width) {
    return style(width, [](GSHSCENE_Stroke_Style &) {});
  }
  /** A width profile of stops {position, factor}. */
  const GSHSCENE_Resource * profile(std::vector<GSHSCENE_Width_Stop> stops) {
    const GSHSCENE_Resource * r = nullptr;
    EXPECT_EQ(gshscene_store_intern_width_profile(store, stops.data(), stops.size(), &r), GSHSCENE_OK);
    held.push_back(r);
    return r;
  }
  static GSHSCENE_Paint solid(double r, double g, double b, double a = 1.0) {
    GSHSCENE_Paint p;
    std::memset(&p, 0, sizeof p);
    p.kind = GSHSCENE_PAINT_SOLID;
    p.rgba[0] = r;
    p.rgba[1] = g;
    p.rgba[2] = b;
    p.rgba[3] = a;
    return p;
  }
  void stroke(const GSHSCENE_Resource * line, const GSHSCENE_Resource * st, const GSHSCENE_Paint & paint,
      const GSHGEOM_Map * map = nullptr, int32_t layer = 0, double depth = 0.0) {
    EXPECT_EQ(gshscene_list_stroke(list, line, st, map, &paint, layer, depth), GSHSCENE_OK);
  }
  /** A hatch of @p families with the pen @p pen (a stroke style) and @p ink, nesting and map as given. */
  const GSHSCENE_Resource * hatch(const std::vector<GSHSCENE_Hatch_Family> & families, const GSHSCENE_Resource * pen,
      uint32_t nesting = GSHSCENE_HATCH_NESTING_RULE, const GSHGEOM_Map * map = nullptr,
      const GSHSCENE_Paint * ink = nullptr) {
    GSHSCENE_Hatch h;
    gshscene_hatch_init(&h);
    h.style = pen;
    h.nesting = nesting;
    if (map) {
      h.map = *map;
    }
    if (ink) {
      h.ink = *ink;
    }
    h.family_count = families.size();
    h.families = families.data();
    const GSHSCENE_Resource * r = nullptr;
    EXPECT_EQ(gshscene_store_intern_hatch(store, &h, &r), GSHSCENE_OK);
    held.push_back(r);
    return r;
  }
  /** A fill painted with the hatch @p h (its alpha multiplier @p alpha). */
  void fill_hatched(const GSHSCENE_Resource * shape, GSHGEOM_Fill_Rule rule, const GSHSCENE_Resource * h,
      double alpha = 1.0, const GSHGEOM_Map * map = nullptr, int32_t layer = 0) {
    GSHSCENE_Paint p;
    std::memset(&p, 0, sizeof p);
    p.kind = GSHSCENE_PAINT_HATCH;
    p.resource = h;
    p.rgba[3] = alpha;
    EXPECT_EQ(gshscene_list_fill(list, shape, map, rule, &p, layer, 0.0), GSHSCENE_OK);
  }
  void fill(const GSHSCENE_Resource * shape, GSHGEOM_Fill_Rule rule, const GSHSCENE_Paint & paint,
      const GSHGEOM_Map * map = nullptr, int32_t layer = 0, double depth = 0.0) {
    EXPECT_EQ(gshscene_list_fill(list, shape, map, rule, &paint, layer, depth), GSHSCENE_OK);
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
    const GSHDXF_Config * config = nullptr, int fail_on = -1, const GSHGEOM_Map * target_map = nullptr) {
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
  if (target_map) {
    target.map = *target_map;
  }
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

/** One entity of the ENTITIES section: its type and its tags after the type. */
struct Entity {
  std::string type;
  std::vector<Tag> tags;
  /** The first value of @p code, or "<none>". */
  std::string get(int code) const {
    for (const Tag & t : tags) {
      if (t.first == code) {
        return t.second;
      }
    }
    return "<none>";
  }
  /** Every value of @p code, in order. */
  std::vector<std::string> all(int code) const {
    std::vector<std::string> out;
    for (const Tag & t : tags) {
      if (t.first == code) {
        out.push_back(t.second);
      }
    }
    return out;
  }
  double real(int code, size_t nth = 0) const {
    std::vector<std::string> v = all(code);
    return nth < v.size() ? std::strtod(v[nth].c_str(), nullptr) : -1e300;
  }
};

/** The entities of the ENTITIES section, in order. */
inline std::vector<Entity> entities(const std::vector<Tag> & tags) {
  std::vector<Entity> out;
  bool in = false;
  for (size_t i = 0; i < tags.size(); i++) {
    if (tags[i].first == 2 && i > 0 && tags[i - 1] == Tag(0, "SECTION")) {
      in = tags[i].second == "ENTITIES";
    } else if (in && tags[i].first == 0) {
      if (tags[i].second == "ENDSEC") {
        in = false;
      } else {
        out.push_back(Entity{tags[i].second, {}});
      }
    } else if (in && !out.empty()) {
      out.back().tags.push_back(tags[i]);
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
