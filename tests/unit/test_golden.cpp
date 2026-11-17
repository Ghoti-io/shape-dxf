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
 * The determinism golden (S12): one scene of every native shape, rendered, and the hash of its bytes pinned.  The bytes
 * depend on the list, the target and the request only: not on the allocator, the thread or the locale.  A change to the
 * text this sink writes is a change to this number, made on purpose, with the new document read by an independent reader
 * (make check-oracle) before the number moves.
 */

#include "../dxf_helpers.h"

#include <thread>

using namespace dxf;

namespace {

/** The scene (seven polyline strokes, one expanded stroke, a hatch and two fills): a line, an elbow with a layer and a color, a closed rectangle, a taper, a swell, a tangent arc, a translucent stroke. */
void build(Scene & scene) {
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), scene.style(2.0), Scene::solid(1, 0, 0));
  scene.stroke(scene.polyline({P(0, 3), P(10, 3), P(10, 13)}), scene.style(1.5), Scene::solid(0.2, 0.4, 0.6), nullptr, 4);
  scene.stroke(scene.polyline({P(0, 20), P(12, 20), P(12, 26), P(0, 26)}, true), scene.style(1.0), Scene::solid(0, 0, 0));
  const GSHSCENE_Resource * taper = scene.profile({{0.0, 1.0}, {10.0, 0.4}, {17.0, 1.6}});
  scene.stroke(scene.polyline({P(0, 30), P(10, 30), P(17, 37)}),
      scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = taper; }), Scene::solid(0, 0.5, 0), nullptr, 4);
  const GSHSCENE_Resource * swell = scene.profile({{0.0, 0.5}, {4.0, 2.0}, {12.0, 2.0}, {16.0, 0.5}});
  scene.stroke(scene.polyline({P(0, 40), P(8, 40), P(8, 48)}),
      scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = swell; }), Scene::solid(0, 0, 1, 0.5));
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 55));
    gshgeom_path_line_to(p, P(6, 55));
    gshgeom_path_arc_center_to(p, P(6, 58), 3.0, 3.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 180.0, nullptr);
    gshgeom_path_line_to(p, P(0, 61));
  }), scene.style(1.2), Scene::solid(1, 1, 0));
  // A dashed stroke: a linetype of a rotated cycle.
  static const double dashes[4] = {3.0, 1.0, 1.0, 1.0};
  scene.stroke(scene.polyline({P(20, 0), P(30, 0), P(30, 8)}),
      scene.style(0.8, [&](GSHSCENE_Stroke_Style & s) {
        s.dash_count = 4;
        s.dashes = dashes;
        s.dash_offset = 3.5;
      }), Scene::solid(0, 0, 1));
  // Two fills: a square with a hole (opposite winding, nonzero) and a sector of a turned ellipse (an edge path with an ellipse edge).
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(30, 0));
    gshgeom_path_line_to(p, P(40, 0));
    gshgeom_path_line_to(p, P(40, 10));
    gshgeom_path_line_to(p, P(30, 10));
    gshgeom_path_close(p);
    gshgeom_path_move_to(p, P(33, 3));
    gshgeom_path_line_to(p, P(33, 7));
    gshgeom_path_line_to(p, P(37, 7));
    gshgeom_path_line_to(p, P(37, 3));
    gshgeom_path_close(p);
  }), GSHGEOM_FILL_NONZERO, Scene::solid(0.5, 0.5, 0.5), nullptr, 2);
  // A stroke no polyline states (round join and cap): its expansion, hatches a piece.
  scene.stroke(scene.polyline({P(60, 0), P(70, 0), P(70, 6)}),
      scene.style(1.6, [](GSHSCENE_Stroke_Style & s) {
        s.cap = GSHSCENE_STROKE_CAP_ROUND;
        s.join = GSHSCENE_STROKE_JOIN_ROUND;
      }), Scene::solid(0, 0.5, 0));
  // A hatch fill: two families (one dashed) over a circle, the pen a lineweight of 0.25 mm.
  static const double hatch_dashes[2] = {3.0, -1.0};
  GSHSCENE_Hatch_Family families[2];
  std::memset(families, 0, sizeof families);
  families[0].angle = 45.0;
  families[0].offset_across = 2.0;
  families[1].angle = 135.0;
  families[1].origin_x = 0.5;
  families[1].offset_along = 0.5;
  families[1].offset_across = 3.0;
  families[1].dash_count = 2;
  families[1].dashes = hatch_dashes;
  GSHSCENE_Paint ink = Scene::solid(0.2, 0.4, 0.6);
  const GSHSCENE_Resource * hatch = scene.hatch({families[0], families[1]}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, nullptr, &ink);
  scene.fill_hatched(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(50, 20), 6.0, 6.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  }), GSHGEOM_FILL_NONZERO, hatch, 1.0, nullptr, 1);
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(36, 26));
    gshgeom_path_line_to(p, P(36 + 5.0 * 0.8660254037844387, 26 + 2.5));
    gshgeom_path_arc_center_to(p, P(36, 26), 5.0, 2.5, 30.0, GSHGEOM_ANGLE_DEGREES, 0.0, 100.0, nullptr);
    gshgeom_path_close(p);
  }), GSHGEOM_FILL_EVEN_ODD, Scene::solid(1, 0, 0, 0.5));
}

} // namespace

TEST(Golden, TheSceneIsWrittenTheSameWhateverTheRunAndTheThread) {
  Scene scene;
  build(scene);
  scene.close();
  Result a;
  render(scene, a);
  ASSERT_EQ(a.result, GSHSCENE_OK);
  ASSERT_TRUE(a.hash_ok);
  Result b;
  render(scene, b);
  EXPECT_EQ(a.bytes, b.bytes);
  Result c;
  std::thread t([&] { render(scene, c); });
  t.join();
  EXPECT_EQ(a.bytes, c.bytes);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(a.bytes, tags));
  EXPECT_GT(entities(tags).size(), 10u);
  // `make check-oracle` reads this very document with the independent readers.
  if (const char * dir = std::getenv("GSHDXF_GOLDEN_DIR")) {
    std::string base = std::string(dir) + "/golden";
    FILE * f = std::fopen((base + ".dxf").c_str(), "wb");
    ASSERT_NE(f, nullptr);
    std::fwrite(a.bytes.data(), 1, a.bytes.size(), f);
    std::fclose(f);
    f = std::fopen((base + ".expect.json").c_str(), "wb");
    ASSERT_NE(f, nullptr);
    std::fputs("{\"insunits\": 4, \"entities\": [", f);
    for (int i = 0; i < 7; i++) {
      std::fputs(i ? ", {\"type\": \"LWPOLYLINE\"}" : "{\"type\": \"LWPOLYLINE\"}", f);
    }
    // The expansion's hatches follow the strokes in the file's order, then the hatch paint and the fills.
    std::vector<Entity> ents = entities(tags);
    for (size_t i = 7; i < ents.size(); i++) {
      std::fputs(", {\"type\": \"HATCH\"}", f);
    }
    std::fputs("]}\n", f);
    std::fclose(f);
  }
  // The pinned hash: FNV-1a 64 of the document.
  EXPECT_EQ(a.hash, UINT64_C(0x948f18aa26b38b7a)) << "hash " << std::hex << a.hash;
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
