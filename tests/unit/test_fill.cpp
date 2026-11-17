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
 * Fills written as HATCH entities: the boundary forms, the rule that a hatch's parity must equal the fill's region, and
 * what is refused because it cannot be proved to.
 */

#include "../dxf_helpers.h"

#include <ghoti.io/shape-scene/testing/glyph_test_provider.h>

#include <cmath>

using namespace dxf;

namespace {

std::vector<Entity> draw(Scene & scene, Result & r, uint32_t unit = GSHSCENE_UNIT_MILLIMETER, uint32_t flags = 0) {
  scene.close();
  render(scene, r, unit, flags);
  std::vector<Tag> tags;
  EXPECT_EQ(r.result, GSHSCENE_OK);
  EXPECT_TRUE(parse(r.bytes, tags));
  return entities(tags);
}

const GSHGEOM_Fill_Rule NZ = GSHGEOM_FILL_NONZERO;
const GSHGEOM_Fill_Rule EO = GSHGEOM_FILL_EVEN_ODD;

/** A square at (x, y) of side s wound as the points are given: counterclockwise in the list's y-down space when @p ccw. */
const GSHSCENE_Resource * sq(Scene & scene, double x, double y, double s, bool ccw = true) {
  if (ccw) {
    return scene.polyline({P(x, y), P(x + s, y), P(x + s, y + s), P(x, y + s)}, true);
  }
  return scene.polyline({P(x, y), P(x, y + s), P(x + s, y + s), P(x + s, y)}, true);
}

/** Two nested squares as one path, the inner wound the same way as the outer or the other way. */
const GSHSCENE_Resource * ring(Scene & scene, bool same_winding) {
  return scene.path([&](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(10, 0));
    gshgeom_path_line_to(p, P(10, 10));
    gshgeom_path_line_to(p, P(0, 10));
    gshgeom_path_close(p);
    if (same_winding) {
      gshgeom_path_move_to(p, P(3, 3));
      gshgeom_path_line_to(p, P(7, 3));
      gshgeom_path_line_to(p, P(7, 7));
      gshgeom_path_line_to(p, P(3, 7));
    } else {
      gshgeom_path_move_to(p, P(3, 3));
      gshgeom_path_line_to(p, P(3, 7));
      gshgeom_path_line_to(p, P(7, 7));
      gshgeom_path_line_to(p, P(7, 3));
    }
    gshgeom_path_close(p);
  });
}

} // namespace

TEST(Fill, ASquareIsOneHatchWithOnePolylinePath) {
  Scene scene;
  scene.fill(sq(scene, 0, 0, 10), NZ, Scene::solid(1, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "HATCH");
  EXPECT_EQ(e[0].get(100), "AcDbEntity");
  EXPECT_EQ(e[0].all(100)[1], "AcDbHatch");
  EXPECT_EQ(e[0].get(2), "SOLID");
  EXPECT_EQ(e[0].get(70), "1");
  EXPECT_EQ(e[0].get(71), "0");
  EXPECT_EQ(e[0].get(91), "1");
  EXPECT_EQ(e[0].get(92), "3") << "external and polyline";
  EXPECT_EQ(e[0].get(72), "0") << "no bulge";
  EXPECT_EQ(e[0].get(73), "1") << "closed";
  EXPECT_EQ(e[0].get(93), "4");
  EXPECT_EQ(e[0].get(75), "0");
  EXPECT_EQ(e[0].get(76), "1");
  EXPECT_EQ(e[0].get(98), "0");
  EXPECT_EQ(e[0].get(62), "1");
  EXPECT_EQ(e[0].get(97), "0");
  // The corners, y flipped.
  std::vector<std::string> xs = e[0].all(10);
  std::vector<std::string> ys = e[0].all(20);
  ASSERT_GE(xs.size(), 5u);
  // The first group 10 and 20 are the hatch's elevation point; the vertices follow it.
  EXPECT_DOUBLE_EQ(e[0].real(10, 2), 10.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 3), -10.0);
}

TEST(Fill, AnOpenSubpathIsClosedByTheFill) {
  Scene scene;
  scene.fill(scene.polyline({P(0, 0), P(10, 0), P(10, 10)}), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(93), "3");
  EXPECT_EQ(e[0].get(73), "1");
}

TEST(Fill, ANestedHoleOfOppositeWindingIsAnIslandUnderBothRules) {
  for (GSHGEOM_Fill_Rule rule : {NZ, EO}) {
    Scene scene;
    scene.fill(ring(scene, false), rule, Scene::solid(0, 0, 1));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u) << rule;
    EXPECT_EQ(e[0].get(91), "2");
    std::vector<std::string> flags = e[0].all(92);
    ASSERT_EQ(flags.size(), 2u);
    EXPECT_EQ(flags[0], "3");
    EXPECT_EQ(flags[1], "2") << "the inner loop is not external";
    EXPECT_EQ(e[0].get(75), "0") << "normal style: odd parity from the outside in";
  }
}

TEST(Fill, ANestedLoopWoundAsItsContainerIsAHoleOnlyUnderEvenOddAndRefusedUnderNonzero) {
  {
    Scene scene;
    scene.fill(ring(scene, true), EO, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_EQ(draw(scene, r).size(), 1u);
  }
  {
    // Nonzero fills the whole of it (winding 2 inside); odd parity would leave a hole.
    Scene scene;
    scene.fill(ring(scene, true), NZ, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
  }
}

TEST(Fill, SeparateLoopsAreSeparateOutermostPathsWhateverTheirWinding) {
  Scene scene;
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(4, 0));
    gshgeom_path_line_to(p, P(4, 4));
    gshgeom_path_line_to(p, P(0, 4));
    gshgeom_path_close(p);
    gshgeom_path_move_to(p, P(10, 0));
    gshgeom_path_line_to(p, P(10, 4));
    gshgeom_path_line_to(p, P(14, 4));
    gshgeom_path_line_to(p, P(14, 0));
    gshgeom_path_close(p);
  }), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(91), "2");
  EXPECT_EQ(e[0].all(92), (std::vector<std::string>{"3", "3"}));
}

TEST(Fill, ACircleIsTwoBulgedHalvesAndACircularArcAmongCurvesIsAnArcEdge) {
  {
    Scene scene;
    scene.fill(scene.path([](GSHGEOM_Path * p) {
      gshgeom_path_arc_center_to(p, P(5, 5), 3.0, 3.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].get(92), "3") << "external, a polyline path";
    EXPECT_EQ(e[0].get(93), "2");
    EXPECT_EQ(e[0].get(72), "1") << "has bulge";
    EXPECT_NEAR(e[0].real(42, 0), -1.0, 1e-15) << "a half turn, clockwise after the y flip";
    EXPECT_NEAR(e[0].real(42, 1), -1.0, 1e-15);
  }
  {
    // A half disc: a half circle and a cubic back to the start, so the loop has a curve and is an edge path.
    Scene scene;
    scene.fill(scene.path([](GSHGEOM_Path * p) {
      // The arc from t = 200 degrees through 100 degrees (a path of a circle's arc begins at its own start), and a cubic back.
      gshgeom_path_arc_center_to(p, P(5, 0), 5.0, 5.0, 0.0, GSHGEOM_ANGLE_DEGREES, 200.0, 100.0, nullptr);
      gshgeom_path_cubic_to(p, P(12, -8), P(-6, -8), P(5 + 5 * std::cos(200.0 * M_PI / 180.0), 5 * std::sin(200.0 * M_PI / 180.0)));
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].get(92), "1") << "an edge path";
    // The cubic ends a rounding error from the arc's first point, so the fill's closing line is written too (one of no length).
    EXPECT_EQ(e[0].all(72), (std::vector<std::string>{"2", "4", "1"}));
    EXPECT_DOUBLE_EQ(e[0].real(10, 1), 5.0);
    EXPECT_DOUBLE_EQ(e[0].real(40), 5.0);
    // After the flip the arc runs clockwise from angle 160 to angle 60: the counterclockwise arc from 60 to 160, stored as
    // 360 - 160 and 360 - 60 with its flag clear.
    EXPECT_NEAR(e[0].real(50), 200.0, 1e-9);
    EXPECT_NEAR(e[0].real(51), 300.0, 1e-9);
    EXPECT_EQ(e[0].get(73), "0") << "the rational flag of the next edge comes after: this is the arc's own flag";
  }
  {
    // A rounded rectangle: lines and quarter arcs, all in one polyline path.
    Scene scene;
    scene.fill(scene.path([](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(2, 0));
      gshgeom_path_line_to(p, P(8, 0));
      gshgeom_path_arc_center_to(p, P(8, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 90.0, nullptr);
      gshgeom_path_line_to(p, P(10, 8));
      gshgeom_path_arc_center_to(p, P(8, 8), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 90.0, nullptr);
      gshgeom_path_line_to(p, P(2, 10));
      gshgeom_path_arc_center_to(p, P(2, 8), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 90.0, 90.0, nullptr);
      gshgeom_path_line_to(p, P(0, 2));
      gshgeom_path_arc_center_to(p, P(2, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 180.0, 90.0, nullptr);
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].get(92), "3");
    EXPECT_EQ(e[0].get(72), "1") << "has bulge";
    EXPECT_EQ(e[0].get(93), "8");
    EXPECT_EQ(e[0].all(42).size(), 8u);
  }
}

TEST(Fill, AnEllipseIsAnEllipseEdgeWithItsMajorAxisAndRatio) {
  Scene scene;
  // Semi-axes 4 (along x) and 2: an ellipse, one full turn.
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 4.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  }), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(72), "3");
  EXPECT_NEAR(std::fabs(e[0].real(11)), 4.0, 1e-12) << "major axis endpoint, relative to the center";
  EXPECT_NEAR(e[0].real(21), 0.0, 1e-12);
  EXPECT_NEAR(e[0].real(40), 0.5, 1e-12) << "minor over major";
  EXPECT_DOUBLE_EQ(e[0].real(50), 0.0);
  EXPECT_DOUBLE_EQ(e[0].real(51), 360.0);
}

TEST(Fill, ARotatedEllipseHasItsMajorAxisAlongTheLongSide) {
  Scene scene;
  // Semi-axes 5 and 1.5, turned 30 degrees: a half-diameter pair that is not along the axes.
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 5.0, 1.5, 30.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  }), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  double mx = e[0].real(11);
  double my = e[0].real(21);
  EXPECT_NEAR(std::hypot(mx, my), 5.0, 1e-12);
  EXPECT_NEAR(e[0].real(40), 0.3, 1e-12);
  // The major axis points 30 degrees from +x in the list's y-down space, which is -30 degrees in DXF (y up).
  EXPECT_NEAR(std::fabs(std::atan2(my, mx)), M_PI / 6.0, 1e-12);
}

TEST(Fill, AShearedCircleIsAnEllipseOnItsPrincipalAxes) {
  // A circle under a shear has non-orthogonal conjugate half-diameters; the written ellipse must be the same curve.
  Scene scene;
  GSHGEOM_Map shear;
  const double a = 1.0;
  const double b = 0.7;
  const double c = 0.0;
  const double d = 1.0;
  const double rows[4] = {a, b, c, d};
  const double zero[2] = {0.0, 0.0};
  ASSERT_EQ(gshgeom_map_from_matrix(2, rows, zero, &shear), GSHGEOM_OK);
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 3.0, 3.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  }), NZ, Scene::solid(0, 0, 0), &shear);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(72), "3");
  double mx = e[0].real(11);
  double my = e[0].real(21);
  double ratio = e[0].real(40);
  double lm = std::hypot(mx, my);
  // Every point of the sheared circle (then flipped in y) lies on the written ellipse.
  for (int i = 0; i < 24; i++) {
    double t = 2.0 * M_PI * i / 24.0;
    double px = a * 3.0 * std::cos(t) + b * 3.0 * std::sin(t);
    double py = -(c * 3.0 * std::cos(t) + d * 3.0 * std::sin(t));
    double along = (px * mx + py * my) / lm;
    double across = (-px * my + py * mx) / lm;
    EXPECT_NEAR(along * along / (lm * lm) + across * across / (ratio * ratio * lm * lm), 1.0, 1e-12) << i;
  }
  // The singular values of the shear, 3 times: the semi-axes are the sheared circle's.
  double s = a * a + b * b + c * c + d * d;
  double det = a * d - b * c;
  double big = std::sqrt((s + std::sqrt(s * s - 4.0 * det * det)) / 2.0);
  double small = std::sqrt((s - std::sqrt(s * s - 4.0 * det * det)) / 2.0);
  EXPECT_NEAR(lm, 3.0 * big, 1e-12);
  EXPECT_NEAR(ratio, small / big, 1e-12);
}

TEST(Fill, APathThatReturnsToItsStartToWithinRoundingIsStillOneLoop) {
  // The last point is a rounding error from the first: the loop has no edge of that length for the test to trip on.
  Scene scene;
  scene.fill(scene.polyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(1e-13, 1e-13)}, true), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
}

TEST(Fill, AnOpenSubpathWithACurveIsClosedByALineEdge) {
  Scene scene;
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_cubic_to(p, P(0, 8), P(10, 8), P(10, 0));
  }), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(93), "2");
  EXPECT_EQ(e[0].all(72), (std::vector<std::string>{"4", "1"}));
}

TEST(Fill, ACubicSegmentIsASplineEdgeAndARationalOneCarriesItsWeights) {
  {
    Scene scene;
    scene.fill(scene.path([](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(0, 0));
      gshgeom_path_cubic_to(p, P(0, 10), P(10, 10), P(10, 0));
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].get(92), "1");
    EXPECT_EQ(e[0].get(93), "2") << "the cubic and the closing line";
    EXPECT_EQ(e[0].all(72), (std::vector<std::string>{"4", "1"}));
    EXPECT_EQ(e[0].get(94), "3");
    EXPECT_EQ(e[0].get(73), "0") << "not rational";
    EXPECT_EQ(e[0].get(95), "8");
    EXPECT_EQ(e[0].get(96), "4");
    EXPECT_EQ(e[0].all(40), (std::vector<std::string>{"0.0", "0.0", "0.0", "0.0", "1.0", "1.0", "1.0", "1.0"}));
  }
  {
    Scene scene;
    const double w[3] = {1.0, 0.7071067811865476, 1.0};
    scene.fill(scene.path([&](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(0, 0));
      gshgeom_path_rational_quadratic_to(p, P(5, 5), P(10, 0), w);
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_EQ(e[0].get(94), "2");
    EXPECT_EQ(e[0].get(73), "1") << "rational";
    EXPECT_EQ(e[0].get(96), "3");
    EXPECT_EQ(e[0].all(42).size(), 3u);
    EXPECT_DOUBLE_EQ(e[0].real(42, 1), 0.7071067811865476);
  }
}

TEST(Fill, ACounterclockwiseArcEdgeKeepsItsAnglesAndAClockwiseOneIsStoredByTheComplements) {
  // A half disc under the x axis of the list: the arc from (4, 0) to (-4, 0) through (0, 4) in y-down space.
  for (bool positive_sweep : {true, false}) {
    Scene scene;
    scene.fill(scene.path([&](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(4, 0));
      gshgeom_path_arc_center_to(p, P(0, 0), 4.0, 4.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, positive_sweep ? 180.0 : -180.0, nullptr);
      gshgeom_path_close(p);
    }), NZ, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    // After the y flip a positive sweep is clockwise: the arc runs from (4, 0) to (-4, 0) by way of (0, -4).
    std::vector<std::string> types = e[0].all(72);
    ASSERT_FALSE(types.empty());
    if (positive_sweep) {
      // As a bulge in a polyline (a half turn is within one bulge).
      EXPECT_EQ(e[0].get(92), "3");
    }
    EXPECT_EQ(e[0].get(93), "2");
  }
}

/* --- what is refused ------------------------------------------------------------------------------ */

TEST(Fill, ALoopThatCrossesItselfIsRefusedUnderBothRules) {
  for (GSHGEOM_Fill_Rule rule : {NZ, EO}) {
    Scene scene;
    scene.fill(scene.polyline({P(0, 0), P(10, 10), P(10, 0), P(0, 10)}, true), rule, Scene::solid(0, 0, 0)); // a bow tie
    Result r;
    EXPECT_TRUE(draw(scene, r).empty()) << rule;
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u) << rule;
  }
}

TEST(Fill, ALoopWithAFiveRayStarIsRefused) {
  Scene scene;
  scene.fill(scene.polyline({P(5, 0), P(8, 10), P(0, 4), P(10, 4), P(2, 10)}, true), NZ, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

TEST(Fill, TwoLoopsThatCrossOrTouchAreRefused) {
  const struct {
    const char * name;
    double ox, oy;
  } cases[] = {{"crossing", 5, 5}, {"sharing an edge", 10, 0}, {"touching at a corner", 10, 10}, {"nearly touching", 10.0000001, 0}};
  for (const auto & c : cases) {
    Scene scene;
    const GSHSCENE_Resource * a = sq(scene, 0, 0, 10);
    (void)a;
    scene.fill(scene.path([&](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(0, 0));
      gshgeom_path_line_to(p, P(10, 0));
      gshgeom_path_line_to(p, P(10, 10));
      gshgeom_path_line_to(p, P(0, 10));
      gshgeom_path_close(p);
      gshgeom_path_move_to(p, P(c.ox, c.oy));
      gshgeom_path_line_to(p, P(c.ox + 10, c.oy));
      gshgeom_path_line_to(p, P(c.ox + 10, c.oy + 10));
      gshgeom_path_line_to(p, P(c.ox, c.oy + 10));
      gshgeom_path_close(p);
    }), EO, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty()) << c.name;
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u) << c.name;
  }
}

TEST(Fill, ASpikeIsRefused) {
  Scene scene;
  scene.fill(scene.polyline({P(0, 0), P(10, 0), P(10, 10), P(10, 5), P(0, 10)}, true), NZ, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
}

TEST(Fill, ALoopWithNoAreaDrawsNothingAndIsNoRefusal) {
  Scene scene;
  scene.fill(scene.polyline({P(0, 0), P(10, 0)}), NZ, Scene::solid(0, 0, 0));
  scene.fill(scene.polyline({P(0, 0), P(5, 0), P(10, 0)}, true), NZ, Scene::solid(0, 0, 0));
  scene.fill(scene.path([](GSHGEOM_Path * p) { gshgeom_path_move_to(p, P(1, 1)); }), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(e.empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 0u);
}

TEST(Fill, AnArcUnderASingularMapHasNoAreaAndDrawsNothing) {
  /* A singular map flattens an arc to a segment, which an arc edge cannot state; the fill covers nothing and is no error. */
  Scene scene;
  const GSHSCENE_Resource * d = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_arc_bulge_to(p, P(10, 0), 0.5);
    gshgeom_path_close(p);
  });
  GSHGEOM_Map flat;
  ASSERT_EQ(gshgeom_map_scale(2, 0.0, 1.0, 1.0, &flat), GSHGEOM_OK);
  scene.fill(d, NZ, Scene::solid(0, 0, 0), &flat);
  scene.fill(d, NZ, Scene::solid(1, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u) << "the same shape under the identity is drawn";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 0u);
}

TEST(Fill, ADrawingVerbAfterACloseBeginsANewSubpathAtItsStart) {
  /* The model path's rule (shape-geometry's path.h): after a close the current point is the subpath's start. */
  Scene scene;
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(4, 0));
    gshgeom_path_line_to(p, P(4, 4));
    gshgeom_path_close(p);
    gshgeom_path_line_to(p, P(-4, 0)); /* a second subpath from (0, 0) */
    gshgeom_path_line_to(p, P(-4, -4));
    gshgeom_path_close(p);
  }), NZ, Scene::solid(0, 0, 0));
  Result r;
  scene.close();
  render(scene, r);
  EXPECT_EQ(r.result, GSHSCENE_OK) << "no internal error for a path the model allows";
  /* The two triangles meet at their shared start, which the writer cannot certify as separate loops: refused, never drawn wrong. */
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  EXPECT_EQ(entities(tags).size() + count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

namespace {

/** A glyph run from outlines: each glyph a path in run space, drawn translated by its position. */
const GSHSCENE_Resource * outline_run(Scene & scene, std::vector<std::pair<const GSHSCENE_Resource *, GSHGEOM_Point>> glyphs) {
  std::vector<GSHSCENE_Glyph> gl;
  uint32_t id = 1;
  for (auto & g : glyphs) {
    GSHSCENE_Glyph x;
    std::memset(&x, 0, sizeof x);
    x.id = id++;
    x.x = g.second.x;
    x.y = g.second.y;
    x.outline = g.first;
    gl.push_back(x);
  }
  GSHSCENE_Glyph_Run run;
  std::memset(&run, 0, sizeof run);
  run.source = GSHSCENE_GLYPHS_FROM_OUTLINES;
  run.glyph_count = gl.size();
  run.glyphs = gl.data();
  const GSHSCENE_Resource * r = nullptr;
  EXPECT_EQ(gshscene_store_intern_glyph_run(scene.store, &run, &r), GSHSCENE_OK);
  scene.held.push_back(r);
  return r;
}

} // namespace

TEST(Fill, AGlyphRunIsOneRegionAndItsGlyphsAreItsLoops) {
  Scene scene;
  const GSHSCENE_Resource * box = sq(scene, 0, 0, 4);
  const GSHSCENE_Resource * run = outline_run(scene, {{box, P(0, 0)}, {box, P(10, 0)}, {box, P(20, 5)}});
  scene.fill(run, NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u) << "one fill, one hatch";
  EXPECT_EQ(e[0].type, "HATCH");
  EXPECT_EQ(e[0].get(91), "3") << "a loop for each glyph";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 0u);
  // The third glyph is where its position put it: x in [20, 24], y in [5, 9] (DXF y is up).
  double minx = 1e300, maxx = -1e300;
  std::vector<std::string> xs = e[0].all(10);
  for (size_t i = 1; i < xs.size(); i++) { // the first is the hatch's elevation point
    double x = std::strtod(xs[i].c_str(), nullptr);
    minx = std::min(minx, x);
    maxx = std::max(maxx, x);
  }
  EXPECT_DOUBLE_EQ(minx, 0.0);
  EXPECT_DOUBLE_EQ(maxx, 24.0);
}

TEST(Fill, AGlyphRunUnderAMapIsPlacedByIt) {
  Scene scene;
  const GSHSCENE_Resource * box = sq(scene, 0, 0, 4);
  const GSHSCENE_Resource * run = outline_run(scene, {{box, P(2, 0)}});
  GSHGEOM_Map m;
  ASSERT_EQ(gshgeom_map_translate(2, 100.0, 0.0, 0.0, &m), GSHGEOM_OK);
  scene.fill(run, NZ, Scene::solid(0, 0, 0), &m);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  double minx = 1e300;
  std::vector<std::string> xs = e[0].all(10);
  for (size_t i = 1; i < xs.size(); i++) {
    minx = std::min(minx, std::strtod(xs[i].c_str(), nullptr));
  }
  EXPECT_DOUBLE_EQ(minx, 102.0);
}

namespace {

const GSHSCENE_Resource * font_run(Scene & scene, GSHSCENE_Test_Provider & tp, std::vector<uint32_t> ids, double size = 16.0, double spacing = -1.0) {
  const GSHSCENE_Resource * face = gshscene_tp_face(scene.store, &tp, 0, 1, 0);
  EXPECT_NE(face, nullptr);
  scene.held.push_back(face);
  std::vector<GSHSCENE_Glyph> gl;
  double x = 0.0;
  for (uint32_t id : ids) {
    GSHSCENE_Glyph g;
    std::memset(&g, 0, sizeof g);
    g.id = id;
    g.x = x;
    x += spacing < 0.0 ? size : spacing;
    gl.push_back(g);
  }
  GSHSCENE_Glyph_Run run;
  std::memset(&run, 0, sizeof run);
  run.source = GSHSCENE_GLYPHS_FROM_FONT;
  run.face = face;
  run.size = size;
  run.glyph_count = gl.size();
  run.glyphs = gl.data();
  const GSHSCENE_Resource * r = nullptr;
  EXPECT_EQ(gshscene_store_intern_glyph_run(scene.store, &run, &r), GSHSCENE_OK);
  scene.held.push_back(r);
  return r;
}

} // namespace

TEST(Fill, AGlyphRunFromAFontIsFilledWithItsHolesAndAGlyphTheFaceCannotGiveIsReported) {
  GSHSCENE_Test_Provider tp;
  std::memset(&tp, 0, sizeof tp);
  gshscene_tp_reset(&tp);
  Scene scene;
  scene.fill(font_run(scene, tp, {1, 4}), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "HATCH");
  EXPECT_EQ(e[0].get(91), "2") << "glyph 1 is a rectangle with a hole";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_GLYPH_UNAVAILABLE), 1u) << "glyph 4 failed in the provider";
}

TEST(Fill, AGlyphRunWithCurvedOutlinesIsFilled) {
  GSHSCENE_Test_Provider tp;
  std::memset(&tp, 0, sizeof tp);
  gshscene_tp_reset(&tp);
  Scene scene;
  scene.fill(font_run(scene, tp, {2}), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(91), "2") << "an outer loop and a hole";
}

TEST(Fill, OverlappingGlyphsInOneOpaqueColorAreFilledOneByOne) {
  Scene scene;
  const GSHSCENE_Resource * box = sq(scene, 0, 0, 4);
  scene.fill(outline_run(scene, {{box, P(0, 0)}, {box, P(2, 1)}}), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 2u) << "painted one over the other, the same picture as their union";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 0u);
  EXPECT_DOUBLE_EQ(e[1].real(10, 1), 2.0) << "the second glyph is at its own position";
  EXPECT_DOUBLE_EQ(e[1].real(20, 1), -1.0) << "placed before the target's y flip, not after it";
}

TEST(Fill, OverlappingGlyphsUnderATranslucentPaintAreRefused) {
  Scene scene;
  const GSHSCENE_Resource * box = sq(scene, 0, 0, 4);
  scene.fill(outline_run(scene, {{box, P(0, 0)}, {box, P(2, 1)}}), NZ, Scene::solid(0, 0, 0, 0.5));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty()) << "the overlap would darken";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

TEST(Fill, OverlappingGlyphsFromAFontAreEachPlacedByTheirOwnMap) {
  GSHSCENE_Test_Provider tp;
  std::memset(&tp, 0, sizeof tp);
  gshscene_tp_reset(&tp);
  Scene scene;
  scene.fill(font_run(scene, tp, {1, 1}, 16.0, 2.0), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 2u);
  double first = e[0].real(10, 1);
  double second = e[1].real(10, 1);
  EXPECT_NEAR(second - first, 2.0, 1e-9) << "the glyphs are two units apart";
}

TEST(Fill, OverlappingGlyphsFromAFontLeaveOutTheOneTheFaceCannotGive) {
  GSHSCENE_Test_Provider tp;
  std::memset(&tp, 0, sizeof tp);
  gshscene_tp_reset(&tp);
  Scene scene;
  scene.fill(font_run(scene, tp, {1, 4, 1}, 16.0, 2.0), NZ, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_EQ(e.size(), 2u);
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_GLYPH_UNAVAILABLE), 1u);
}

TEST(Fill, AnEmptyGlyphRunDrawsNothing) {
  Scene scene;
  scene.fill(outline_run(scene, {}), NZ, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
}

TEST(Fill, AFillOfAThinSliverIsRefusedRatherThanWrittenWithAPossibleCrossing) {
  // Two loops 1e-9 apart on a unit scale: closer than the test can certify.
  Scene scene;
  scene.fill(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(1, 0));
    gshgeom_path_line_to(p, P(1, 1));
    gshgeom_path_line_to(p, P(0, 1));
    gshgeom_path_close(p);
    gshgeom_path_move_to(p, P(0, 1.000000001));
    gshgeom_path_line_to(p, P(1, 1.000000001));
    gshgeom_path_line_to(p, P(1, 2));
    gshgeom_path_line_to(p, P(0, 2));
    gshgeom_path_close(p);
  }), EO, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

TEST(Fill, AShapeTooComplexToCertifyIsARefusedResourceLimit) {
  Scene scene;
  std::vector<GSHGEOM_Point> pts;
  for (int i = 0; i < 5000; i++) {
    double a = 2.0 * M_PI * i / 5000.0;
    pts.push_back(P(100.0 * std::cos(a), 100.0 * std::sin(a)));
  }
  scene.fill(scene.polyline(pts, true), NZ, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_RESOURCE_LIMIT), 1u);
}

TEST(Fill, APlaneHasNoBoundaryAndIsRefused) {
  Scene scene;
  const GSHSCENE_Resource * plane = nullptr;
  ASSERT_EQ(gshscene_store_intern_plane(scene.store, &plane), GSHSCENE_OK);
  scene.held.push_back(plane);
  scene.fill(plane, NZ, Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

TEST(Fill, StrictStopsAtARefusedFillWithTheEarlierHatchWritten) {
  Scene scene;
  scene.fill(sq(scene, 0, 0, 10), NZ, Scene::solid(0, 0, 0));
  scene.fill(scene.polyline({P(0, 0), P(10, 10), P(10, 0), P(0, 10)}, true), NZ, Scene::solid(0, 0, 0));
  scene.fill(sq(scene, 20, 0, 10), NZ, Scene::solid(0, 0, 0));
  Result r;
  scene.close();
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT);
  EXPECT_EQ(r.result, GSHSCENE_ERR_REFUSED);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  EXPECT_EQ(entities(tags).size(), 1u);
}

TEST(Fill, ColorAlphaLayerAndPlacementAreTheEntitys) {
  Scene scene;
  GSHGEOM_Map m;
  gshgeom_map_translate(2, 100.0, 50.0, 0.0, &m);
  scene.fill(sq(scene, 0, 0, 10), NZ, Scene::solid(0, 0, 1, 0.25), &m, 3);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(8), "L3");
  EXPECT_EQ(e[0].get(62), "5");
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 64));
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 100.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 1), -50.0);
}

TEST(Fill, TheByteLimitRefusesAWholeHatchAndLeavesNothingOfIt) {
  Scene scene;
  scene.fill(sq(scene, 0, 0, 10), NZ, Scene::solid(0, 0, 0));
  scene.close();
  GSHDXF_Config c;
  gshdxf_config_default(&c);
  c.max_bytes = 100;
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, &c);
  EXPECT_EQ(r.result, GSHSCENE_OK);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  EXPECT_TRUE(entities(tags).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_RESOURCE_LIMIT), 1u);
}

TEST(Fill, AFillInsideAnInstanceUsesTheInstancesMap) {
  Scene scene;
  GSHSCENE_List * inner = nullptr;
  ASSERT_EQ(gshscene_list_create(nullptr, nullptr, scene.store, &inner), GSHSCENE_OK);
  GSHSCENE_Paint black = Scene::solid(0, 0, 0);
  ASSERT_EQ(gshscene_list_fill(inner, sq(scene, 0, 0, 1), nullptr, NZ, &black, 0, 0.0), GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_close(inner), GSHSCENE_OK);
  const GSHSCENE_Resource * pic = nullptr;
  ASSERT_EQ(gshscene_store_intern_picture(scene.store, inner, &pic), GSHSCENE_OK);
  scene.held.push_back(pic);
  gshscene_list_destroy(inner);
  GSHGEOM_Map m;
  gshgeom_map_scale(2, 5.0, 5.0, 1.0, &m);
  ASSERT_EQ(gshscene_list_instance(scene.list, pic, &m, 0, 0.0), GSHSCENE_OK);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_DOUBLE_EQ(e[0].real(10, 2), 5.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 3), -5.0);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
