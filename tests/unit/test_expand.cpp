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
 * Strokes a polyline cannot state, written as their exact expansion: hatches a piece, the lattice scaled to the stroke,
 * the widths in the stroke's own space, and what is refused (translucency, alignment).
 */

#include "../dxf_helpers.h"

#include <cmath>

using namespace dxf;

namespace {

std::vector<Entity> draw(Scene & scene, Result & r, const GSHDXF_Config * c = nullptr, uint32_t unit = GSHSCENE_UNIT_MILLIMETER) {
  scene.close();
  render(scene, r, unit, 0, c);
  std::vector<Tag> tags;
  EXPECT_EQ(r.result, GSHSCENE_OK);
  EXPECT_TRUE(parse(r.bytes, tags));
  return entities(tags);
}

struct Box {
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
};

/** The box of every vertex of every hatch (groups 10 and 20 after the hatch's elevation point). */
Box hatch_box(const std::vector<Entity> & e) {
  Box b;
  for (const Entity & h : e) {
    std::vector<std::string> xs = h.all(10);
    std::vector<std::string> ys = h.all(20);
    for (size_t i = 1; i < xs.size() && i < ys.size(); i++) {
      double x = std::strtod(xs[i].c_str(), nullptr);
      double y = std::strtod(ys[i].c_str(), nullptr);
      b.x0 = std::min(b.x0, x);
      b.x1 = std::max(b.x1, x);
      b.y0 = std::min(b.y0, y);
      b.y1 = std::max(b.y1, y);
    }
  }
  return b;
}

const GSHSCENE_Resource * round_style(Scene & s, double width) {
  return s.style(width, [](GSHSCENE_Stroke_Style & st) {
    st.cap = GSHSCENE_STROKE_CAP_ROUND;
    st.join = GSHSCENE_STROKE_JOIN_ROUND;
  });
}

} // namespace

TEST(Expand, ARoundCappedLineIsHatchesWhoseBoxIsTheStrokesAndWhichAreAllOpaquePolylinePaths) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), round_style(scene, 2.0), Scene::solid(1, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_FALSE(e.empty());
  for (const Entity & h : e) {
    EXPECT_EQ(h.type, "HATCH");
    EXPECT_EQ(h.get(2), "SOLID");
    EXPECT_EQ(h.get(91), "1");
    EXPECT_EQ(h.get(92), "3");
    EXPECT_EQ(h.get(62), "1");
    EXPECT_EQ(h.get(440), "<none>");
  }
  Box b = hatch_box(e);
  EXPECT_NEAR(b.x0, -1.0, 2e-3);
  EXPECT_NEAR(b.x1, 11.0, 2e-3);
  EXPECT_NEAR(b.y0, -1.0, 2e-3);
  EXPECT_NEAR(b.y1, 1.0, 2e-3);
}

TEST(Expand, TheToleranceSetsHowFinelyACurveIsFlattened) {
  size_t counts[2];
  const double tol[2] = {0.05, 0.0005};
  for (int i = 0; i < 2; i++) {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), round_style(scene, 6.0), Scene::solid(0, 0, 0));
    GSHDXF_Config c;
    gshdxf_config_default(&c);
    c.tolerance = tol[i];
    Result r;
    std::vector<Entity> e = draw(scene, r, &c);
    counts[i] = 0;
    for (const Entity & h : e) {
      counts[i] += static_cast<size_t>(std::strtoul(h.get(93).c_str(), nullptr, 10));
    }
  }
  EXPECT_GT(counts[1], counts[0] * 2);
}

TEST(Expand, TheLatticeFollowsTheStrokesExtentSoAFarAwayStrokeKeepsItsPrecision) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(100000, 0)}), round_style(scene, 2.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  Box b = hatch_box(e);
  EXPECT_NEAR(b.x0, -1.0, 0.01);
  EXPECT_NEAR(b.x1, 100001.0, 0.01);
  EXPECT_NEAR(b.y1, 1.0, 0.01);
}

TEST(Expand, ADeviceWidthIsInCssPixelsOfTheTargetsUnit) {
  Scene scene;
  const GSHSCENE_Resource * st = scene.style(10.0, [](GSHSCENE_Stroke_Style & s) { s.width_space = GSHSCENE_STROKE_WIDTH_DEVICE; });
  scene.stroke(scene.polyline({P(0, 0), P(50, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_FALSE(e.empty());
  Box b = hatch_box(e);
  // 10 CSS pixels are 10 / 96 inch = 2.6458 mm: half of it each side.
  EXPECT_NEAR(b.y1, 10.0 * 25.4 / 96.0 / 2.0, 2e-3);
  EXPECT_NEAR(b.y0, -10.0 * 25.4 / 96.0 / 2.0, 2e-3);
}

TEST(Expand, DashesWithRoundCapsAreSeveralHatchesAndNoLinetype) {
  Scene scene;
  std::vector<double> d = {3.0, 2.0};
  const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) {
    s.cap = GSHSCENE_STROKE_CAP_ROUND;
    s.dash_count = d.size();
    s.dashes = d.data();
  });
  scene.stroke(scene.polyline({P(0, 0), P(20, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_FALSE(e.empty());
  Scene plain;
  plain.stroke(plain.polyline({P(0, 0), P(20, 0)}), round_style(plain, 1.0), Scene::solid(0, 0, 0));
  Result r2;
  std::vector<Entity> whole = draw(plain, r2);
  EXPECT_GT(e.size(), whole.size()) << "a dash is a piece or more of its own";
}

TEST(Expand, ACurveCenterlineIsFlattenedByTheExpansionAndNothingIsRefused) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_cubic_to(p, P(0, 10), P(10, 10), P(10, 0));
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_FALSE(e.empty());
  for (const Entity & h : e) {
    EXPECT_EQ(h.type, "HATCH");
  }
  EXPECT_EQ(gshscene_report_count(r.report), 0u);
}

TEST(Expand, ATranslucentStrokeAndAnAlignedOneAreRefusedAsARegion) {
  {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), round_style(scene, 2.0), Scene::solid(0, 0, 0, 0.5));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
  }
  {
    Scene scene;
    const GSHSCENE_Resource * st = scene.style(2.0, [](GSHSCENE_Stroke_Style & s) { s.alignment = GSHSCENE_STROKE_ALIGN_INSIDE; });
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true), st, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
  }
}

TEST(Expand, AnAnisotropicMapIsAnEllipticalPen) {
  Scene scene;
  GSHGEOM_Map m;
  gshgeom_map_scale(2, 4.0, 1.0, 1.0, &m);
  scene.stroke(scene.polyline({P(0, 0), P(0, 10)}), scene.style(2.0), Scene::solid(0, 0, 0), &m);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  Box b = hatch_box(e);
  // A vertical line of width 2 under x * 4: 8 wide, 10 long.
  EXPECT_NEAR(b.x1 - b.x0, 8.0, 2e-3);
  EXPECT_NEAR(b.y1 - b.y0, 10.0, 2e-3);
}

TEST(Expand, LayerColorAndTheByteLimitAreTheStrokes) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), round_style(scene, 2.0), Scene::solid(0, 0, 1), nullptr, 5);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_FALSE(e.empty());
  EXPECT_EQ(e[0].get(8), "L5");
  EXPECT_EQ(e[0].get(62), "5");
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  bool record = false;
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    record = record || (tags[i] == Tag(0, "LAYER") && tags[i + 5].second == "L5");
  }
  EXPECT_TRUE(record) << "the layer has its record";
  Scene lim;
  lim.stroke(lim.polyline({P(0, 0), P(10, 0)}), round_style(lim, 2.0), Scene::solid(0, 0, 1));
  GSHDXF_Config c;
  gshdxf_config_default(&c);
  c.max_bytes = 600;
  Result r2;
  EXPECT_TRUE(draw(lim, r2, &c).empty()) << "an expansion that does not fit leaves none of its pieces";
  EXPECT_EQ(count_entries(r2.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_RESOURCE_LIMIT), 1u);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
