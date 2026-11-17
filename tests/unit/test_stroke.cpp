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
 * Strokes written as polylines: where a polyline states the stroke exactly, and what the sink declines otherwise.
 */

#include "../dxf_helpers.h"

#include <cmath>

using namespace dxf;

namespace {

/** Render, require success and parse; returns the entities. */
std::vector<Entity> draw(Scene & scene, Result & r, uint32_t unit = GSHSCENE_UNIT_MILLIMETER, uint32_t flags = 0) {
  scene.close();
  render(scene, r, unit, flags);
  std::vector<Tag> tags;
  EXPECT_EQ(r.result, GSHSCENE_OK);
  EXPECT_TRUE(parse(r.bytes, tags));
  return entities(tags);
}

GSHGEOM_Map map_scale_translate(double s, double tx, double ty) {
  GSHGEOM_Map a;
  GSHGEOM_Map b;
  GSHGEOM_Map m;
  gshgeom_map_scale(2, s, s, 1.0, &a);
  gshgeom_map_translate(2, tx, ty, 0.0, &b);
  gshgeom_map_compose(&b, &a, &m);
  return m;
}

const double EPS = 1e-12;

/** Expanded: something was written and every entity is a hatch (a stroke no polyline states, drawn as its outline). */
bool all_hatches(const std::vector<Entity> & e) {
  if (e.empty()) {
    return false;
  }
  for (const Entity & x : e) {
    if (x.type != "HATCH") {
      return false;
    }
  }
  return true;
}

} // namespace

TEST(Stroke, ALineIsOnePolylineWithAConstantWidthAndFlippedY) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 5)}), scene.style(2.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "LWPOLYLINE");
  EXPECT_EQ(e[0].get(90), "2");
  EXPECT_EQ(e[0].get(70), "0");
  EXPECT_DOUBLE_EQ(e[0].real(43), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 0), 0.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 0), 0.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 10.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 1), -5.0) << "DXF is y up: the target's y down flips";
  EXPECT_EQ(e[0].get(420), "0") << "black is no ACI color: true color";
  EXPECT_EQ(e[0].get(62), "<none>");
  EXPECT_EQ(e[0].get(440), "<none>");
  EXPECT_EQ(e[0].get(8), "0");
  EXPECT_EQ(e[0].get(330), "17");
  EXPECT_TRUE(e[0].all(40).empty()) << "a constant width is one tag, not widths at each vertex";
}

TEST(Stroke, AnExactAciColorIsAnIndexAndAnyOtherIsTrueColor) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(1, 0, 0));
  scene.stroke(scene.polyline({P(0, 1), P(1, 1)}), scene.style(1.0), Scene::solid(0.2, 0.4, 0.6));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 2u);
  EXPECT_EQ(e[0].get(62), "1");
  EXPECT_EQ(e[0].get(420), "<none>");
  EXPECT_EQ(e[1].get(62), "<none>");
  // 0.2, 0.4, 0.6 in sRGB bytes: 51, 102, 153.
  EXPECT_EQ(e[1].get(420), std::to_string((51 << 16) | (102 << 8) | 153));
}

TEST(Stroke, TrueColorModeNeverWritesAnIndex) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(1, 0, 0));
  scene.close();
  GSHDXF_Config c;
  gshdxf_config_default(&c);
  c.color_mode = GSHDXF_COLOR_TRUE;
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, &c);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  std::vector<Entity> e = entities(tags);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(62), "<none>");
  EXPECT_EQ(e[0].get(420), std::to_string(255 << 16));
}

TEST(Stroke, AlphaIsTheEntitysTransparency) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 1, 0.5));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 128));
}

TEST(Stroke, TheMapScalesTheCoordinatesAndTheWidth) {
  Scene scene;
  GSHGEOM_Map m = map_scale_translate(3.0, 5.0, 7.0);
  scene.stroke(scene.polyline({P(0, 0), P(2, 0)}), scene.style(1.0), Scene::solid(0, 0, 0), &m);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_DOUBLE_EQ(e[0].real(43), 3.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 0), 5.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 0), -7.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 11.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 1), -7.0);
}

TEST(Stroke, AClosedSubpathIsAClosedPolylineAndAnOpenOneIsNot) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4)}, false), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 2u);
  EXPECT_EQ(e[0].get(70), "1");
  EXPECT_EQ(e[0].get(90), "4");
  EXPECT_EQ(e[1].get(70), "0");
  EXPECT_EQ(e[1].get(90), "3");
}

TEST(Stroke, SeveralSubpathsAreSeveralPolylines) {
  Scene scene;
  const GSHSCENE_Resource * two = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(1, 0));
    gshgeom_path_move_to(p, P(0, 5));
    gshgeom_path_line_to(p, P(1, 5));
  });
  scene.stroke(two, scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_EQ(e.size(), 2u);
}

TEST(Stroke, ALoneMoveDrawsNothingUnderAButtCap) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) { gshgeom_path_move_to(p, P(1, 1)); }), scene.style(1.0),
      Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(e.empty());
}

TEST(Stroke, ACircularArcIsABulge) {
  Scene scene;
  // A quarter turn from (1, 0) about the origin: in the list's y down space the sweep from +x toward +y is positive.
  const GSHSCENE_Resource * arc = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 1.0, 1.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 90.0, nullptr);
  });
  scene.stroke(arc, scene.style(0.1), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(90), "2");
  EXPECT_NEAR(e[0].real(10, 0), 1.0, EPS);
  EXPECT_NEAR(e[0].real(20, 0), 0.0, EPS);
  EXPECT_NEAR(e[0].real(10, 1), 0.0, EPS);
  EXPECT_NEAR(e[0].real(20, 1), -1.0, EPS);
  // tan(90 degrees / 4), negative: the y flip turns a counterclockwise sweep clockwise.
  EXPECT_NEAR(e[0].real(42, 0), -std::tan(M_PI / 8.0), 1e-15);
}

TEST(Stroke, AnArcOfMoreThanAHalfTurnIsSplitAtItsMiddle) {
  Scene scene;
  const GSHSCENE_Resource * arc = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 1.0, 1.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 270.0, nullptr);
  });
  scene.stroke(arc, scene.style(0.1), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(90), "3");
  EXPECT_NEAR(e[0].real(42, 0), -std::tan(M_PI * 135.0 / 180.0 / 4.0), 1e-15);
  EXPECT_NEAR(e[0].real(42, 1), -std::tan(M_PI * 135.0 / 180.0 / 4.0), 1e-15);
  // The middle vertex lies on the circle at 135 degrees (y flipped).
  EXPECT_NEAR(e[0].real(10, 1), std::cos(M_PI * 0.75), 1e-15);
  EXPECT_NEAR(e[0].real(20, 1), -std::sin(M_PI * 0.75), 1e-15);
}

TEST(Stroke, AFullCircleClosedIsTwoHalves) {
  Scene scene;
  const GSHSCENE_Resource * ring = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
    gshgeom_path_close(p);
  });
  scene.stroke(ring, scene.style(0.5), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(70), "1");
  EXPECT_EQ(e[0].get(90), "2");
}

TEST(Stroke, AnOpenFullTurnIsRefusedBecauseItsEndsAreButtCapsNotAJoin) {
  Scene scene;
  const GSHSCENE_Resource * ring = scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 360.0, nullptr);
  });
  scene.stroke(ring, scene.style(0.5), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(all_hatches(e));
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
}

TEST(Stroke, TheWidthProfileIsTheWidthsAtTheVertices) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {10.0, 3.0}});
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(43), "<none>");
  ASSERT_EQ(e[0].all(40).size(), 2u);
  EXPECT_DOUBLE_EQ(e[0].real(40, 0), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 0), 6.0);
}

TEST(Stroke, AStopInsideASegmentIsAVertex) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {5.0, 2.0}, {10.0, 1.0}});
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(90), "3");
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 5.0);
  EXPECT_DOUBLE_EQ(e[0].real(40, 0), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 0), 4.0);
  EXPECT_DOUBLE_EQ(e[0].real(40, 1), 4.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 1), 2.0);
}

TEST(Stroke, TheProfilePositionIsInModelUnitsWhateverTheMapScales) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {5.0, 2.0}, {10.0, 1.0}});
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  GSHGEOM_Map m = map_scale_translate(4.0, 0.0, 0.0);
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0), &m);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(90), "3");
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 20.0) << "the stop at model position 5 is at DXF x 20";
  EXPECT_DOUBLE_EQ(e[0].real(41, 0), 16.0) << "width 2 * factor 2 * scale 4";
}

TEST(Stroke, ALayerIsANamedLayerWithARecord) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 0), nullptr, 7);
  scene.stroke(scene.polyline({P(0, 1), P(1, 1)}), scene.style(1.0), Scene::solid(0, 0, 0), nullptr, -2);
  Result r;
  scene.close();
  render(scene, r);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  std::vector<Entity> e = entities(tags);
  ASSERT_EQ(e.size(), 2u);
  EXPECT_EQ(e[0].get(8), "L7");
  EXPECT_EQ(e[1].get(8), "L-2");
  std::set<std::string> layers;
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    if (tags[i] == Tag(0, "LAYER")) {
      for (size_t j = i; j < tags.size() && tags[j].first != 70; j++) {
        if (tags[j].first == 2) {
          layers.insert(tags[j].second);
        }
      }
    }
  }
  EXPECT_EQ(layers, (std::set<std::string>{"0", "L-2", "L7"}));
}

TEST(Stroke, ExtentsIncludeTheWidth) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), scene.style(4.0), Scene::solid(0, 0, 0));
  Result r;
  scene.close();
  render(scene, r);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  double lo = 1e300;
  double hi = -1e300;
  for (size_t i = 0; i + 2 < tags.size(); i++) {
    if (tags[i] == Tag(9, "$EXTMIN") && tags[i + 2].first == 20) {
      lo = std::strtod(tags[i + 2].second.c_str(), nullptr);
    }
    if (tags[i] == Tag(9, "$EXTMAX") && tags[i + 2].first == 20) {
      hi = std::strtod(tags[i + 2].second.c_str(), nullptr);
    }
  }
  EXPECT_LE(lo, -2.0);
  EXPECT_GE(hi, 2.0);
}

TEST(Stroke, TheStrokeInAnInstanceIsPlacedByTheInstancesMap) {
  Scene scene;
  GSHSCENE_List * inner = nullptr;
  ASSERT_EQ(gshscene_list_create(nullptr, nullptr, scene.store, &inner), GSHSCENE_OK);
  GSHSCENE_Paint black = Scene::solid(0, 0, 0);
  EXPECT_EQ(gshscene_list_stroke(inner, scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), nullptr, &black, 0, 0.0),
      GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_close(inner), GSHSCENE_OK);
  const GSHSCENE_Resource * pic = nullptr;
  ASSERT_EQ(gshscene_store_intern_picture(scene.store, inner, &pic), GSHSCENE_OK);
  scene.held.push_back(pic);
  gshscene_list_destroy(inner);
  GSHGEOM_Map m = map_scale_translate(2.0, 10.0, 20.0);
  ASSERT_EQ(gshscene_list_instance(scene.list, pic, &m, 0, 0.0), GSHSCENE_OK);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_DOUBLE_EQ(e[0].real(10, 0), 10.0);
  EXPECT_DOUBLE_EQ(e[0].real(20, 0), -20.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 12.0);
  EXPECT_DOUBLE_EQ(e[0].real(43), 2.0);
}

TEST(Stroke, ANoticeDrawsNothing) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(0.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(e.empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_NOTICE, GSHSCENE_REASON_STROKE_ZERO_WIDTH), 1u);
}

/* --- what a polyline does not state exactly --------------------------------------------------- */

TEST(Stroke, EveryFeatureOtherThanTheNativeOnesIsRefusedWithoutExpansion) {
  const struct {
    const char * name;
    void (*edit)(GSHSCENE_Stroke_Style &);
  } cases[] = {
      {"round join", [](GSHSCENE_Stroke_Style & s) { s.join = GSHSCENE_STROKE_JOIN_ROUND; }},
      {"bevel join", [](GSHSCENE_Stroke_Style & s) { s.join = GSHSCENE_STROKE_JOIN_BEVEL; }},
      {"round cap", [](GSHSCENE_Stroke_Style & s) { s.cap = GSHSCENE_STROKE_CAP_ROUND; }},
      {"square cap", [](GSHSCENE_Stroke_Style & s) { s.cap = GSHSCENE_STROKE_CAP_SQUARE; }},
      {"inside alignment", [](GSHSCENE_Stroke_Style & s) { s.alignment = GSHSCENE_STROKE_ALIGN_INSIDE; }},
      {"device width", [](GSHSCENE_Stroke_Style & s) { s.width_space = GSHSCENE_STROKE_WIDTH_DEVICE; }},
      {"dashes across subpaths",
          [](GSHSCENE_Stroke_Style & s) {
            static const double d[2] = {1.0, 1.0};
            s.dash_count = 2;
            s.dashes = d;
            s.dash_scope = GSHSCENE_STROKE_DASH_PATH;
          }},
  };
  for (const auto & c : cases) {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4)}), scene.style(1.0, c.edit), Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    EXPECT_TRUE(all_hatches(e)) << c.name;
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u) << c.name;
  }
}

TEST(Stroke, ASharpCornerPastTheLimitIsRefusedByTheSink) {
  Scene scene;
  // A 20 degree interior angle: miter ratio 1 / sin(10 degrees) = 5.76, past the style's 4.
  scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(0, 1.7632698070846498)}), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(all_hatches(e));
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
}

TEST(Stroke, TheCornerBoundIsTheStylesLimitAndAMiterRatioOf2Point613) {
  {
    // A right angle's ratio, 1.414, is past a limit of 1.2.
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(10, 10)}),
        scene.style(1.0, [](GSHSCENE_Stroke_Style & s) { s.miter_limit = 1.2; }), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
  {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(10, 10)}), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_EQ(draw(scene, r).size(), 1u);
  }
  {
    // An interior angle of 40 degrees has ratio 1 / sin(20 degrees) = 2.92: past the native bound though within a limit of 4.
    Scene scene;
    double t = std::tan(M_PI * 40.0 / 180.0);
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(0, 10 * t)}), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
  {
    // 50 degrees: ratio 2.37, within both.
    Scene scene;
    double t = std::tan(M_PI * 50.0 / 180.0);
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(0, 10 * t)}), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_EQ(draw(scene, r).size(), 1u);
  }
}

TEST(Stroke, AHairpinIsRefused) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(0, 0.0001)}), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(all_hatches(draw(scene, r)));
}

TEST(Stroke, AnExactReversalIsRefusedAndSoIsAZeroLengthSegment) {
  {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(0, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
  {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(5, 0), P(5, 0), P(10, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r))) << "what a polyline does with a zero-length segment is not the stroke's rule";
  }
}

TEST(Stroke, AnArcOffTheTangentByAMicroradianIsRefusedAndOneOnItIsWritten) {
  // A line along +x to (5, 0), then a circle arc about (5, 2) starting at angle 270 degrees + delta: its tangent is off +x by delta.
  for (double delta : {1e-6, 0.0}) {
    Scene scene;
    scene.stroke(scene.path([&](GSHGEOM_Path * p) {
      gshgeom_path_move_to(p, P(0, 0));
      gshgeom_path_line_to(p, P(5.0 + 2.0 * std::sin(delta * M_PI / 180.0), 2.0 - 2.0 * std::cos(delta * M_PI / 180.0)));
      gshgeom_path_arc_center_to(p, P(5, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0 + delta, 90.0, nullptr);
    }), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    // The line ends at the arc's start, so the join is a corner of ~delta degrees between a line and an arc.
    if (delta == 0.0) {
      EXPECT_EQ(e.size(), 1u);
    } else {
      EXPECT_TRUE(all_hatches(e)) << "a tangent off by " << delta << " degrees is not a tangent join";
    }
  }
}

TEST(Stroke, ACurveCenterlineIsRefusedNotFlattened) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_quadratic_to(p, P(5, 5), P(10, 0));
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  EXPECT_TRUE(all_hatches(e));
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
}

TEST(Stroke, AnEllipticalArcIsRefused) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_arc_center_to(p, P(0, 0), 3.0, 1.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 90.0, nullptr);
  }), scene.style(0.2), Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(all_hatches(draw(scene, r)));
}

TEST(Stroke, AnArcThatDoesNotMeetItsNeighborTangentiallyIsRefused) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(5, 0));
    gshgeom_path_arc_bulge_to(p, P(5, 5), -1.0); // a line along +x, then a semicircle leaving along -x: a hairpin
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(all_hatches(draw(scene, r)));
}

TEST(Stroke, AnArcThatMeetsItsNeighborTangentiallyIsWritten) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(5, 0));
    // A quarter circle of radius 2 about (5, 2): leaves (5, 0) heading +x, arrives (7, 2).
    gshgeom_path_arc_center_to(p, P(5, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 90.0, nullptr);
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(90), "3");
}

TEST(Stroke, AProfileBeginningLateIsConstantBeforeItsFirstStopAndLinearBetweenStops) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{2.0, 1.0}, {8.0, 3.0}});
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(90), "4");
  // Vertices at x = 0, 2, 8, 10: widths 2 (constant), 2 to 6 (linear), 6 (constant after).
  EXPECT_DOUBLE_EQ(e[0].real(10, 1), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(10, 2), 8.0);
  EXPECT_DOUBLE_EQ(e[0].real(40, 0), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 0), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(40, 1), 2.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 1), 6.0);
  EXPECT_DOUBLE_EQ(e[0].real(40, 2), 6.0);
  EXPECT_DOUBLE_EQ(e[0].real(41, 2), 6.0);
}

TEST(Stroke, AClosedProfileMustMeetItselfAtTheJoinInModelUnits) {
  // A square of model side 4 (length 16) at scale 4: the profile's end is at position 16 in model units, so f(16) = f(0) = 1.
  GSHGEOM_Map m = map_scale_translate(4.0, 0.0, 0.0);
  {
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {16.0, 1.0}, {20.0, 2.0}});
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true), st, Scene::solid(0, 0, 0), &m);
    Result r;
    EXPECT_EQ(draw(scene, r).size(), 1u);
  }
  {
    // Here f(16) = 2 and f(0) = 1: a jump where the closed stroke joins itself.
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {16.0, 2.0}});
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true), st, Scene::solid(0, 0, 0), &m);
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
}

TEST(Stroke, AProfileJumpAndAProfileOnAnArcAreRefused) {
  {
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {5.0, 1.0}, {5.0, 2.0}, {10.0, 2.0}});
    const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
  {
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {3.0, 2.0}});
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.path([](GSHGEOM_Path * p) {
      gshgeom_path_arc_center_to(p, P(0, 0), 1.0, 1.0, 0.0, GSHGEOM_ANGLE_DEGREES, 0.0, 90.0, nullptr);
    }), st, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(all_hatches(draw(scene, r)));
  }
}

TEST(Stroke, AProfileThatTapersToZeroIsWrittenAndOneThatIsZeroOnASegmentIsRefused) {
  {
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {10.0, 0.0}});
    const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    ASSERT_EQ(e.size(), 1u);
    EXPECT_DOUBLE_EQ(e[0].real(41, 0), 0.0);
  }
  {
    Scene scene;
    const GSHSCENE_Resource * prof = scene.profile({{0.0, 0.0}});
    const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
    Result r;
    EXPECT_TRUE(draw(scene, r).empty()) << "a width of zero is a hairline in a polyline and nothing in the stroke";
  }
}

TEST(Stroke, AnAnisotropicMapIsRefusedByThePlan) {
  Scene scene;
  GSHGEOM_Map m;
  gshgeom_map_scale(2, 2.0, 1.0, 1.0, &m);
  scene.stroke(scene.polyline({P(0, 0), P(4, 0)}), scene.style(1.0), Scene::solid(0, 0, 0), &m);
  Result r;
  EXPECT_TRUE(all_hatches(draw(scene, r)));
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
}

TEST(Stroke, StrictStopsAtTheRefusalTheSinkFindsAndWritesThePrefix) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  // A translucent stroke no polyline states: its expansion's pieces overlap, which a hatch cannot say under transparency.
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_quadratic_to(p, P(5, 5), P(10, 0));
  }), scene.style(1.0), Scene::solid(0, 0, 0, 0.5));
  scene.stroke(scene.polyline({P(0, 3), P(1, 3)}), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  scene.close();
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT);
  EXPECT_EQ(r.result, GSHSCENE_ERR_REFUSED);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  EXPECT_EQ(entities(tags).size(), 1u) << "the stroke before the refusal is in the document, the one after is not";
  Result best;
  render(scene, best);
  EXPECT_EQ(best.result, GSHSCENE_OK);
  EXPECT_EQ(count_entries(best.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_REGION), 1u);
}

TEST(Stroke, AGroupOfOpacityOneIsTransparentAndItsStrokesAreWritten) {
  Scene scene;
  GSHSCENE_Group g;
  std::memset(&g, 0, sizeof g);
  g.opacity = 1.0;
  ASSERT_EQ(gshscene_list_group_push(scene.list, &g, 0, 0.0), GSHSCENE_OK);
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  Result r;
  EXPECT_EQ(draw(scene, r).size(), 1u);
}

TEST(Stroke, AMissingPaletteEntryIsRefusedByThePlan) {
  Scene scene;
  GSHSCENE_Paint p;
  std::memset(&p, 0, sizeof p);
  p.kind = GSHSCENE_PAINT_PALETTE;
  p.rgba[3] = 1.0;
  p.entry = 3;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), p);
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_PALETTE_ENTRY), 1u);
}

TEST(Stroke, TheForegroundIsTheListsAndAColorInAnotherSpaceIsConverted) {
  Scene scene;
  GSHSCENE_Color fg;
  gshscene_color_init(&fg);
  fg.rgba[0] = 1.0;
  fg.rgba[1] = 0.0;
  fg.rgba[2] = 0.0;
  ASSERT_EQ(gshscene_list_set_foreground(scene.list, &fg), GSHSCENE_OK);
  GSHSCENE_Paint f;
  std::memset(&f, 0, sizeof f);
  f.kind = GSHSCENE_PAINT_FOREGROUND;
  f.rgba[3] = 1.0;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), f);
  // Linear-light 0.5 is sRGB 0.7354: 188 of 255.
  GSHSCENE_Paint lin = Scene::solid(0.5, 0.5, 0.5);
  lin.space.primaries = GCOL_PRIMARIES_SRGB;
  lin.space.transfer = GCOL_TRANSFER_LINEAR;
  scene.stroke(scene.polyline({P(0, 1), P(1, 1)}), scene.style(1.0), lin);
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 2u);
  EXPECT_EQ(e[0].get(62), "1");
  EXPECT_EQ(e[1].get(420), std::to_string((188 << 16) | (188 << 8) | 188));
}


TEST(Stroke, AnArcFollowedByALineIsCheckedAtItsEndTangent) {
  // A quarter circle of radius 2 about (0, 2) from (0, 0) heading +x to (2, 2) heading +y, then a line.
  for (bool tangent : {true, false}) {
    Scene scene;
    scene.stroke(scene.path([&](GSHGEOM_Path * p) {
      gshgeom_path_arc_center_to(p, P(0, 2), 2.0, 2.0, 0.0, GSHGEOM_ANGLE_DEGREES, 270.0, 90.0, nullptr);
      // The arc ends at (2, 2) heading +y (in the list's y down space: toward larger y).
      gshgeom_path_line_to(p, tangent ? P(2, 6) : P(6, 2));
    }), scene.style(1.0), Scene::solid(0, 0, 0));
    Result r;
    std::vector<Entity> e = draw(scene, r);
    EXPECT_EQ(e.size() == 1u && e[0].type == "LWPOLYLINE", tangent) << (tangent ? "a line along the arc's end tangent" : "a line at a right angle to it");
  }
}

TEST(Stroke, APointDrawsNothingAndDoesNotRefuseTheRestOfTheStroke) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(1, 1));
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_line_to(p, P(5, 0));
    gshgeom_path_move_to(p, P(2, 2));
    gshgeom_path_line_to(p, P(2, 2));
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "LWPOLYLINE") << "a point beside a line is no reason to expand the line";
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
}

TEST(Stroke, AVertexInTheMiddleOfARampHasTheRampsWidth) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {10.0, 3.0}});
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  ASSERT_EQ(e[0].get(90), "3");
  EXPECT_DOUBLE_EQ(e[0].real(41, 0), 2.0 * (1.0 + 2.0 * 0.4)) << "f(4) = 1 + 2 * 4 / 10";
  EXPECT_DOUBLE_EQ(e[0].real(40, 1), 2.0 * (1.0 + 2.0 * 0.4));
  EXPECT_DOUBLE_EQ(e[0].real(41, 1), 6.0);
}

TEST(Stroke, AProfileWhoseFactorsAreAllEqualIsAConstantWidth) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 2.0}});
  const GSHSCENE_Resource * st = scene.style(1.5, [&](GSHSCENE_Stroke_Style & s) { s.width_profile = prof; });
  scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4)}), st, Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_DOUBLE_EQ(e[0].real(43), 3.0);
  EXPECT_TRUE(e[0].all(40).empty());
}

TEST(Stroke, TheCornerWhereAClosedSubpathJoinsItselfIsChecked) {
  // A triangle whose only sharp angle (about 20 degrees) is at its first vertex, where the closing line meets the first segment.
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(10, 3.6397023426620234)}, true), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(all_hatches(draw(scene, r)));
}

TEST(Stroke, TheSameLayerIsOneRecordAndTheExtentsReachBothEnds) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), scene.style(4.0), Scene::solid(0, 0, 0), nullptr, 7);
  scene.stroke(scene.polyline({P(0, 5), P(10, 5)}), scene.style(4.0), Scene::solid(0, 0, 0), nullptr, 7);
  Result r;
  scene.close();
  render(scene, r);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  int records = 0;
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    if (tags[i] == Tag(0, "LAYER")) {
      for (size_t j = i; j < tags.size() && tags[j].first != 70; j++) {
        if (tags[j] == Tag(2, "L7")) {
          records++;
        }
      }
    }
  }
  EXPECT_EQ(records, 1);
  double xmin = 1e300;
  double xmax = -1e300;
  double ymin = 1e300;
  double ymax = -1e300;
  for (size_t i = 0; i + 3 < tags.size(); i++) {
    if (tags[i] == Tag(9, "$EXTMIN")) {
      xmin = std::strtod(tags[i + 1].second.c_str(), nullptr);
      ymin = std::strtod(tags[i + 2].second.c_str(), nullptr);
    }
    if (tags[i] == Tag(9, "$EXTMAX")) {
      xmax = std::strtod(tags[i + 1].second.c_str(), nullptr);
      ymax = std::strtod(tags[i + 2].second.c_str(), nullptr);
    }
  }
  EXPECT_LE(xmin, 0.0);
  EXPECT_GE(xmax, 10.0);
  EXPECT_LE(ymin, -5.0);
  EXPECT_GE(ymax, 0.0);
}

TEST(Stroke, ALineHasNoBulgeTags) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(4, 0), P(4, 4)}), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_TRUE(e[0].all(42).empty());
}

TEST(Stroke, TheTargetsMapComesBeforeTheFlip) {
  // A target map that translates by (0, 7): list y 0 is target y 7, which is DXF y -7.
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(2, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.close();
  GSHGEOM_Map t;
  gshgeom_map_translate(2, 0.0, 7.0, 0.0, &t);
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, nullptr, -1, &t);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  std::vector<Entity> e = entities(tags);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_DOUBLE_EQ(e[0].real(20, 0), -7.0);
}

TEST(Stroke, TheCapsClaimExactlyWhatAPolylineStates) {
  GSHSCENE_Sink * sink = nullptr;
  ASSERT_EQ(gshdxf_sink_create(nullptr, nullptr, nullptr, &sink), GSHDXF_OK);
  Collector c;
  GSHSCENE_Writer writer = {Collector::write, &c};
  GSHSCENE_Target stream;
  std::memset(&stream, 0, sizeof stream);
  stream.kind = GSHSCENE_TARGET_STREAM;
  stream.surface = &writer;
  stream.unit = GSHSCENE_UNIT_MILLIMETER;
  GSHSCENE_Sink_Caps caps;
  ASSERT_EQ(gshscene_sink_caps(sink, &stream, &caps), GSHSCENE_OK);
  EXPECT_EQ(caps.stroke_native, GSHSCENE_STROKE_NATIVE_JOIN_MITER | GSHSCENE_STROKE_NATIVE_CAP_BUTT |
                GSHSCENE_STROKE_NATIVE_WIDTH_LOCAL | GSHSCENE_STROKE_NATIVE_WIDTH_PROFILE | GSHSCENE_STROKE_NATIVE_DASH |
                GSHSCENE_STROKE_NATIVE_LINETYPE);
  EXPECT_TRUE(caps.flags & GSHSCENE_CAP_STROKE_EXPAND) << "a stroke the polyline cannot state is expanded";
  EXPECT_EQ(caps.item_kinds, (1u << GSHSCENE_ITEM_GROUP_PUSH) | (1u << GSHSCENE_ITEM_GROUP_POP) | (1u << GSHSCENE_ITEM_INSTANCE) |
                (1u << GSHSCENE_ITEM_STROKE) | (1u << GSHSCENE_ITEM_FILL));
  EXPECT_EQ(caps.composites, 1u << GSHSCENE_COMPOSITE_SRC_OVER);
  EXPECT_EQ(caps.gradient_kinds, 0u);
  gshscene_sink_destroy(sink);
}

TEST(Stroke, AnItemThatDoesNotFitTheByteLimitIsRefusedWholeAsAResourceLimit) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.close();
  GSHDXF_Config c;
  gshdxf_config_default(&c);
  c.max_bytes = 100; // one polyline is more than 100 bytes
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, &c);
  EXPECT_EQ(r.result, GSHSCENE_OK);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  EXPECT_TRUE(entities(tags).empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_RESOURCE_LIMIT), 1u);
  Result strict;
  render(scene, strict, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT, &c);
  EXPECT_EQ(strict.result, GSHSCENE_ERR_REFUSED);
}

TEST(Stroke, ALimitLeavesRoomForTheItemsThatFit) {
  Scene scene;
  std::vector<GSHGEOM_Point> many;
  for (int i = 0; i < 60; i++) {
    many.push_back(P(i, 0));
  }
  scene.stroke(scene.polyline(many), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.stroke(scene.polyline({P(0, 3), P(1, 3)}), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.close();
  GSHDXF_Config c;
  gshdxf_config_default(&c);
  c.max_bytes = 600;
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, &c);
  EXPECT_EQ(r.result, GSHSCENE_OK);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  std::vector<Entity> e = entities(tags);
  ASSERT_EQ(e.size(), 1u) << "the big item is refused whole and the small one after it is written";
  EXPECT_EQ(e[0].get(90), "2");
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_RESOURCE_LIMIT), 1u);
}

TEST(Stroke, ADrawingVerbAfterACloseIsAnOpenSubpathFromTheClosedOnesStart) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(2, 3));
    gshgeom_path_line_to(p, P(6, 3));
    gshgeom_path_line_to(p, P(2, 7));
    gshgeom_path_close(p);
    gshgeom_path_line_to(p, P(-1, 3));
    gshgeom_path_line_to(p, P(2, 6));
    gshgeom_path_close(p);
    gshgeom_path_line_to(p, P(2, 9));
  }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  std::vector<Entity> e = draw(scene, r);
  ASSERT_EQ(e.size(), 3u);
  EXPECT_EQ(e[0].get(90), "3");
  EXPECT_EQ(e[0].get(70), "1") << "the triangle is closed";
  EXPECT_EQ(e[1].get(90), "3") << "a second closed subpath, closing back to where the first began, not to the origin";
  EXPECT_EQ(e[1].get(70), "1");
  EXPECT_EQ(e[1].real(10, 0), 2.0) << "it begins where the closed subpath began";
  EXPECT_EQ(e[1].real(20, 0), -3.0);
  EXPECT_EQ(e[1].real(10, 1), -1.0);
  EXPECT_EQ(e[2].get(90), "2");
  EXPECT_EQ(e[2].get(70), "0") << "and the segment after the second close starts at the same point";
  EXPECT_EQ(e[2].real(10, 0), 2.0);
  EXPECT_EQ(e[2].real(20, 0), -3.0);
}

TEST(Stroke, APathOfOnlyAMoveDrawsNothing) {
  /* No segment at all: the geometry the writer builds holds no segment array. */
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) { gshgeom_path_move_to(p, P(1, 1)); }), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  EXPECT_TRUE(draw(scene, r).empty());
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
