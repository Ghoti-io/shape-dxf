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
 * Hatch paints as HATCH entities with pattern lines: the families carried through the maps, the pen as a lineweight, the
 * nesting styles, and what a DXF hatch cannot draw.
 */

#include "../dxf_helpers.h"

#include <cmath>

using namespace dxf;

namespace {

const GSHGEOM_Fill_Rule NZ = GSHGEOM_FILL_NONZERO;
const GSHGEOM_Fill_Rule EO = GSHGEOM_FILL_EVEN_ODD;

std::vector<Entity> draw(Scene & scene, Result & r, uint32_t unit = GSHSCENE_UNIT_MILLIMETER) {
  scene.close();
  render(scene, r, unit);
  std::vector<Tag> tags;
  EXPECT_EQ(r.result, GSHSCENE_OK);
  EXPECT_TRUE(parse(r.bytes, tags));
  return entities(tags);
}

GSHSCENE_Hatch_Family family(double angle, double ox, double oy, double along, double across, std::vector<double> * dashes = nullptr) {
  GSHSCENE_Hatch_Family f;
  f.angle = angle;
  f.origin_x = ox;
  f.origin_y = oy;
  f.offset_along = along;
  f.offset_across = across;
  f.dash_count = dashes ? dashes->size() : 0;
  f.dashes = dashes && !dashes->empty() ? dashes->data() : nullptr;
  return f;
}

const GSHSCENE_Resource * sq(Scene & s, double x, double y, double side) {
  return s.polyline({P(x, y), P(x + side, y), P(x + side, y + side), P(x, y + side)}, true);
}

} // namespace

TEST(Hatch, AFamilyIsAPatternLineInDxfSpace) {
  Scene scene;
  // 45 degrees, a line through (1, 2), 3 apart and 0.5 along: the pattern definition line of ANSI31-style hatching.
  const GSHSCENE_Resource * h = scene.hatch({family(45.0, 1.0, 2.0, 0.5, 3.0)}, scene.style(0.25));
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "HATCH");
  EXPECT_EQ(e[0].get(70), "0") << "a pattern, not a solid fill";
  EXPECT_EQ(e[0].get(2), "GSHDXF");
  EXPECT_DOUBLE_EQ(e[0].real(52), 0.0);
  EXPECT_DOUBLE_EQ(e[0].real(41), 1.0);
  EXPECT_EQ(e[0].get(77), "0");
  EXPECT_EQ(e[0].get(78), "1");
  EXPECT_EQ(e[0].get(79), "0") << "solid: no dashes";
  EXPECT_EQ(e[0].get(370), "25") << "the pen, 0.25 mm";
  // The list's y is down and the file's up: the line's direction (cos 45, sin 45) becomes (cos 45, -sin 45).
  EXPECT_NEAR(e[0].real(53), -45.0, 1e-12);
  EXPECT_NEAR(e[0].real(43), 1.0, 1e-12);
  EXPECT_NEAR(e[0].real(44), -2.0, 1e-12);
  // The step to the next line: along 0.5 and across 3 in the line's frame; the flip mirrors, so across is negative.
  EXPECT_NEAR(e[0].real(45), 0.5, 1e-12);
  EXPECT_NEAR(e[0].real(46), -3.0, 1e-12);
  EXPECT_EQ(e[0].get(75), "0");
}

TEST(Hatch, TheHatchMapAndTheItemsMapCarryTheLines) {
  Scene scene;
  std::vector<double> dashes = {4.0, -2.0};
  GSHGEOM_Map hatch_map;
  gshgeom_map_scale(2, 2.0, 2.0, 1.0, &hatch_map);
  const GSHSCENE_Resource * h = scene.hatch({family(0.0, 0.0, 0.0, 1.0, 5.0, &dashes)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, &hatch_map);
  GSHGEOM_Map item_map;
  gshgeom_map_translate(2, 100.0, 50.0, 0.0, &item_map);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h, 1.0, &item_map);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  // Hatch space scaled by 2 (spacing 10, along 2, dashes 8 and 4), then moved to (100, 50) which the file has at (100, -50).
  EXPECT_NEAR(e[0].real(53), 0.0, 1e-12);
  EXPECT_NEAR(e[0].real(43), 100.0, 1e-12);
  EXPECT_NEAR(e[0].real(44), -50.0, 1e-12);
  EXPECT_NEAR(e[0].real(45), 2.0, 1e-12);
  EXPECT_NEAR(e[0].real(46), -10.0, 1e-12);
  EXPECT_EQ(e[0].get(79), "2");
  EXPECT_EQ(e[0].all(49), (std::vector<std::string>{"8.0", "-4.0"}));
}

TEST(Hatch, ARotatingMapTurnsTheLinesAndKeepsTheirSpacing) {
  Scene scene;
  GSHGEOM_Map rot;
  gshgeom_map_rotate(GSHGEOM_ANGLE_DEGREES, 90.0, &rot);
  const GSHSCENE_Resource * h = scene.hatch({family(0.0, 0.0, 0.0, 0.0, 4.0)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, &rot);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  // Hatch +x turns to local +y (down in the list), which is -y in the file: -90 degrees; the spacing stays 4.
  EXPECT_NEAR(e[0].real(53), -90.0, 1e-12);
  EXPECT_NEAR(std::fabs(e[0].real(46)), 4.0, 1e-12);
  EXPECT_NEAR(e[0].real(45), 0.0, 1e-12);
}

TEST(Hatch, AShearingMapGivesTheLinesTheirOwnAnglesAndLengths) {
  Scene scene;
  std::vector<double> dashes = {3.0, -1.0};
  GSHGEOM_Map shear;
  const double rows[4] = {1.0, 1.0, 0.0, 1.0}; // x' = x + y, y' = y
  const double zero[2] = {0.0, 0.0};
  ASSERT_EQ(gshgeom_map_from_matrix(2, rows, zero, &shear), GSHGEOM_OK);
  // A line along hatch (0, 1) (angle 90) becomes along (1, 1): longer by sqrt 2, at 45 degrees (in the list; -45 in the file).
  const GSHSCENE_Resource * h = scene.hatch({family(90.0, 0.0, 0.0, 0.0, 2.0, &dashes)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, &shear);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_NEAR(e[0].real(53), -45.0, 1e-12);
  std::vector<std::string> d = e[0].all(49);
  ASSERT_EQ(d.size(), 2u);
  EXPECT_NEAR(std::strtod(d[0].c_str(), nullptr), 3.0 * std::sqrt(2.0), 1e-12);
  EXPECT_NEAR(std::strtod(d[1].c_str(), nullptr), -1.0 * std::sqrt(2.0), 1e-12);
}

TEST(Hatch, SeveralFamiliesAreSeveralLinesAndAZeroSpacingOneIsLeftOut) {
  Scene scene;
  const GSHSCENE_Resource * h = scene.hatch({family(45.0, 0, 0, 0, 3.0), family(0.0, 0, 0, 0, 0.0), family(135.0, 0, 0, 0, 3.0)},
      scene.style(0.25));
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(78), "2");
  EXPECT_EQ(e[0].all(53).size(), 2u);
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_NOTICE, GSHSCENE_REASON_HATCH_DEGENERATE), 1u) << "the plan's notice";
}

TEST(Hatch, AHatchWhoseEveryFamilyIsDegenerateWritesNothing) {
  Scene scene;
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, scene.hatch({family(0.0, 0, 0, 0, 0.0)}, scene.style(0.25)));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
}

TEST(Hatch, ThePensWidthIsALineweightOrTheHatchIsRefused) {
  struct Case {
    double width;
    uint32_t unit;
    const char * weight; // "" for refused
  };
  const Case cases[] = {
      {0.25, GSHSCENE_UNIT_MILLIMETER, "25"},
      {0.18, GSHSCENE_UNIT_MILLIMETER, "18"},
      {2.11, GSHSCENE_UNIT_MILLIMETER, "211"},
      {0.0, GSHSCENE_UNIT_MILLIMETER, ""},      // a zero width draws nothing (a notice), not a weight 0
      {0.27, GSHSCENE_UNIT_MILLIMETER, ""},     // not a lineweight of the format
      {0.01, GSHSCENE_UNIT_INCH, ""},           // 0.254 mm
      {0.0098425196850393704, GSHSCENE_UNIT_INCH, "25"}, // 0.25 mm in inches (25 / 2540)
  };
  for (const Case & c : cases) {
    Scene scene;
    scene.fill_hatched(sq(scene, 0, 0, 20), NZ, scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(c.width)));
    Result r;
    std::vector<Entity> e = draw(scene, r, c.unit);
    if (c.width == 0.0) {
      EXPECT_TRUE(e.empty()) << c.width;
      EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_NOTICE, GSHSCENE_REASON_STROKE_ZERO_WIDTH), 1u);
    } else if (std::string(c.weight).empty()) {
      EXPECT_TRUE(e.empty()) << c.width;
      EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u) << c.width;
    } else {
      ASSERT_EQ(e.size(), 1u) << c.width;
      EXPECT_EQ(e[0].get(370), c.weight) << c.width;
    }
  }
}

TEST(Hatch, ThePensWidthIsScaledByTheItemsMapBeforeItIsAWeight) {
  Scene scene;
  GSHGEOM_Map m;
  gshgeom_map_scale(2, 2.0, 2.0, 1.0, &m);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.125)), 1.0, &m);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(370), "25");
}

TEST(Hatch, ACapOtherThanButtAndADotAreRefused) {
  {
    Scene scene;
    const GSHSCENE_Resource * pen = scene.style(0.25, [](GSHSCENE_Stroke_Style & s) { s.cap = GSHSCENE_STROKE_CAP_ROUND; });
    scene.fill_hatched(sq(scene, 0, 0, 20), NZ, scene.hatch({family(45.0, 0, 0, 0, 3.0)}, pen));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u);
  }
  {
    Scene scene;
    std::vector<double> dashes = {3.0, -1.0, 0.0, -1.0};
    scene.fill_hatched(sq(scene, 0, 0, 20), NZ, scene.hatch({family(45.0, 0, 0, 0, 3.0, &dashes)}, scene.style(0.25)));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u);
  }
}

TEST(Hatch, NestingIsTheStyleAndOuterAndIgnoreNeedNoOrientation) {
  auto ring_same_winding = [](Scene & s) {
    return s.path([](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(0, 0));
      gshgeom_path_line_to(p, P(10, 0));
      gshgeom_path_line_to(p, P(10, 10));
      gshgeom_path_line_to(p, P(0, 10));
      gshgeom_path_close(p);
      gshgeom_path_move_to(p, P(3, 3));
      gshgeom_path_line_to(p, P(7, 3));
      gshgeom_path_line_to(p, P(7, 7));
      gshgeom_path_line_to(p, P(3, 7));
      gshgeom_path_close(p);
    });
  };
  for (uint32_t nesting : {GSHSCENE_HATCH_NESTING_OUTER, GSHSCENE_HATCH_NESTING_IGNORE}) {
    Scene scene;
    const GSHSCENE_Resource * h = scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.25), nesting);
    scene.fill_hatched(ring_same_winding(scene), NZ, h);
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u) << nesting;
    EXPECT_EQ(e[0].get(75), std::to_string(nesting));
    EXPECT_EQ(e[0].get(91), "2");
  }
  {
    // By the rule, nonzero over loops wound alike is a region odd parity cannot state: refused.
    Scene scene;
    const GSHSCENE_Resource * h = scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE);
    scene.fill_hatched(ring_same_winding(scene), NZ, h);
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
  }
}

TEST(Hatch, AHatchMapThatIsNotInvertibleDrawsNothingAndTheFillsNoticeIsThePlans) {
  Scene scene;
  GSHGEOM_Map flat;
  gshgeom_map_scale(2, 0.0, 1.0, 1.0, &flat);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ,
      scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, &flat));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_NOTICE, GSHSCENE_REASON_MAP_NOT_INVERTIBLE), 1u);
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 0u);
}

TEST(Hatch, TheInkIsTheEntitysColorAndTheAlphaMultipliesIt) {
  Scene scene;
  GSHSCENE_Paint ink = Scene::solid(0, 0, 1, 0.5);
  const GSHSCENE_Resource * h = scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.25), GSHSCENE_HATCH_NESTING_RULE, nullptr, &ink);
  scene.fill_hatched(sq(scene, 0, 0, 20), NZ, h, 0.5, nullptr, 2);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(62), "5");
  EXPECT_EQ(e[0].get(8), "L2");
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 64)) << "0.5 * 0.5 of 255";
}

TEST(Hatch, TheRegionIsTheFillsAndTheBoundaryIsTheHatchEntitys) {
  Scene scene;
  const GSHSCENE_Resource * h = scene.hatch({family(45.0, 0, 0, 0, 3.0)}, scene.style(0.25));
  scene.fill_hatched(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(5, 5), 4.0, 4.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  }), EO, h);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(91), "1");
  EXPECT_EQ(e[0].get(92), "3");
  EXPECT_EQ(e[0].get(93), "2");
  // A boundary the hatch cannot be written for is refused, as a solid fill's is.
  Scene bad;
  bad.fill_hatched(bad.polyline({P(0, 0), P(10, 10), P(10, 0), P(0, 10)}, true), EO,
      bad.hatch({family(45.0, 0, 0, 0, 3.0)}, bad.style(0.25)));
  Result r2;
  EXPECT_TRUE(draw(bad, r2).empty());
  EXPECT_EQ(count_entries(r2.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
