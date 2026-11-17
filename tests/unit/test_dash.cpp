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
 * Dashes as linetypes: the pattern in DXF units, the offset as a rotation of the cycle, PLINEGEN, one record for equal
 * patterns, and the dashes a linetype cannot state.
 */

#include "../dxf_helpers.h"

#include <cmath>

using namespace dxf;

namespace {

struct Doc {
  std::vector<Tag> tags;
  std::vector<Entity> ents;
};

Doc draw(Scene & scene, Result & r) {
  scene.close();
  render(scene, r);
  Doc d;
  EXPECT_EQ(r.result, GSHSCENE_OK);
  EXPECT_TRUE(parse(r.bytes, d.tags));
  d.ents = entities(d.tags);
  return d;
}

/** The LTYPE records of the table after the three standard ones: name, then its 49 values. */
struct Ltype {
  std::string name;
  std::vector<double> elements;
  double total;
  std::string count;
};

std::vector<Ltype> linetypes(const std::vector<Tag> & tags) {
  std::vector<Ltype> out;
  for (size_t i = 0; i < tags.size(); i++) {
    if (tags[i] != Tag(0, "LTYPE")) {
      continue;
    }
    Ltype l;
    l.total = 0;
    size_t j = i + 1;
    for (; j < tags.size() && tags[j].first != 0; j++) {
      if (tags[j].first == 2) {
        l.name = tags[j].second;
      } else if (tags[j].first == 73) {
        l.count = tags[j].second;
      } else if (tags[j].first == 40) {
        l.total = std::strtod(tags[j].second.c_str(), nullptr);
      } else if (tags[j].first == 49) {
        l.elements.push_back(std::strtod(tags[j].second.c_str(), nullptr));
      }
    }
    if (l.name != "ByBlock" && l.name != "ByLayer" && l.name != "Continuous") {
      out.push_back(l);
    }
  }
  return out;
}

const GSHSCENE_Resource * dashed(Scene & scene, std::vector<double> d, double offset = 0.0, double width = 1.0) {
  return scene.style(width, [&](GSHSCENE_Stroke_Style & s) {
    s.dash_count = d.size();
    s.dashes = d.data();
    s.dash_offset = offset;
  });
}

GSHGEOM_Map scale_map(double s) {
  GSHGEOM_Map m;
  gshgeom_map_scale(2, s, s, 1.0, &m);
  return m;
}

uint64_t max_handle(const std::vector<Tag> & tags) {
  uint64_t m = 0;
  for (size_t i = 0; i < tags.size(); i++) {
    bool seed = i > 0 && tags[i - 1] == Tag(9, "$HANDSEED"); // the header names the seed with a group 5 too
    if ((tags[i].first == 5 || tags[i].first == 105) && !seed) {
      m = std::max<uint64_t>(m, std::strtoull(tags[i].second.c_str(), nullptr, 16));
    }
  }
  return m;
}

uint64_t handle_seed(const std::vector<Tag> & tags) {
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    if (tags[i] == Tag(9, "$HANDSEED")) {
      return std::strtoull(tags[i + 1].second.c_str(), nullptr, 16);
    }
  }
  return 0;
}

} // namespace

TEST(Dash, ADashArrayIsALinetypeInDxfUnitsAndTheEntityNamesIt) {
  Scene scene;
  GSHGEOM_Map m = scale_map(3.0);
  scene.stroke(scene.polyline({P(0, 0), P(20, 0)}), dashed(scene, {4.0, 2.0}), Scene::solid(0, 0, 0), &m);
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 1u);
  std::vector<Ltype> lt = linetypes(d.tags);
  ASSERT_EQ(lt.size(), 1u);
  EXPECT_EQ(d.ents[0].get(6), lt[0].name);
  EXPECT_EQ(lt[0].name.size(), 17u);
  EXPECT_EQ(lt[0].name[0], 'D');
  EXPECT_EQ(lt[0].name, "D88CDDE920321BAB5") << "the name is the FNV-1a 64 of the elements' IEEE bits, least significant byte first, on every host";
  EXPECT_EQ(lt[0].count, "2");
  EXPECT_EQ(lt[0].elements, (std::vector<double>{12.0, -6.0}));
  EXPECT_DOUBLE_EQ(lt[0].total, 18.0);
  EXPECT_EQ(d.ents[0].get(70), "128") << "PLINEGEN: the pattern runs on through the vertices";
}

TEST(Dash, TheOffsetRotatesTheCycle) {
  const struct {
    double offset;
    std::vector<double> want;
  } cases[] = {
      {0.0, {4, -2}},
      {1.0, {3, -2, 1}},   // into the dash
      {4.0, {-2, 4}},      // exactly at the end of the dash
      {5.0, {-1, 4, -1}},  // into the space
      {6.0, {4, -2}},      // a whole period
      {7.0, {3, -2, 1}},   // past it
      {-1.0, {-1, 4, -1}}, // before it: the floored remainder, 5
      {-6.0, {4, -2}},
  };
  for (const auto & c : cases) {
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(20, 0)}), dashed(scene, {4.0, 2.0}, c.offset), Scene::solid(0, 0, 0));
    Result r;
    Doc d = draw(scene, r);
    std::vector<Ltype> lt = linetypes(d.tags);
    ASSERT_EQ(lt.size(), 1u) << c.offset;
    EXPECT_EQ(lt[0].elements, c.want) << "offset " << c.offset;
    EXPECT_DOUBLE_EQ(lt[0].total, 6.0) << c.offset;
  }
}

TEST(Dash, TheOffsetIsInModelUnitsSoTheMapScalesTheRotatedPatternToo) {
  Scene scene;
  GSHGEOM_Map m = scale_map(2.0);
  scene.stroke(scene.polyline({P(0, 0), P(20, 0)}), dashed(scene, {4.0, 2.0}, 1.0), Scene::solid(0, 0, 0), &m);
  Result r;
  Doc d = draw(scene, r);
  std::vector<Ltype> lt = linetypes(d.tags);
  ASSERT_EQ(lt.size(), 1u);
  EXPECT_EQ(lt[0].elements, (std::vector<double>{6.0, -4.0, 2.0}));
  EXPECT_DOUBLE_EQ(lt[0].total, 12.0);
}

TEST(Dash, ALongerCycleIsRotatedAcrossItsElements) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(50, 0)}), dashed(scene, {5.0, 1.0, 2.0, 1.0}, 6.5), Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  std::vector<Ltype> lt = linetypes(d.tags);
  ASSERT_EQ(lt.size(), 1u);
  // The cycle 5 -1 2 -1 (period 9); 6.5 is 0.5 into the dash of 2: 1.5, -1, then 5, -1, 2 (the first 0.5 of it) at the end.
  ASSERT_EQ(lt[0].elements.size(), 5u);
  EXPECT_DOUBLE_EQ(lt[0].elements[0], 1.5);
  EXPECT_DOUBLE_EQ(lt[0].elements[1], -1.0);
  EXPECT_DOUBLE_EQ(lt[0].elements[2], 5.0);
  EXPECT_DOUBLE_EQ(lt[0].elements[3], -1.0);
  EXPECT_DOUBLE_EQ(lt[0].elements[4], 0.5);
}

TEST(Dash, EqualPatternsShareOneRecordAndDifferentOnesDoNot) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(20, 0)}), dashed(scene, {4.0, 2.0}), Scene::solid(0, 0, 0));
  scene.stroke(scene.polyline({P(0, 5), P(20, 5)}), dashed(scene, {4.0, 2.0}, 0.0, 3.0), Scene::solid(1, 0, 0));
  scene.stroke(scene.polyline({P(0, 9), P(20, 9)}), dashed(scene, {3.0, 3.0}), Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 3u);
  EXPECT_EQ(d.ents[0].get(6), d.ents[1].get(6));
  EXPECT_NE(d.ents[0].get(6), d.ents[2].get(6));
  EXPECT_EQ(linetypes(d.tags).size(), 2u);
}

TEST(Dash, AClosedPolylineKeepsItsFlagBesidePlinegen) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true), dashed(scene, {2.0, 1.0}), Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 1u);
  EXPECT_EQ(d.ents[0].get(70), "129");
}

TEST(Dash, ASolidStrokeNamesNoLinetypeAndWritesNoPlinegen) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 1u);
  EXPECT_EQ(d.ents[0].get(6), "<none>");
  EXPECT_EQ(d.ents[0].get(70), "0");
  EXPECT_TRUE(linetypes(d.tags).empty());
}

TEST(Dash, DashesAndAWidthProfileAreBothWritten) {
  Scene scene;
  const GSHSCENE_Resource * prof = scene.profile({{0.0, 1.0}, {10.0, 3.0}});
  std::vector<double> dd = {2.0, 1.0};
  const GSHSCENE_Resource * st = scene.style(2.0, [&](GSHSCENE_Stroke_Style & s) {
    s.dash_count = dd.size();
    s.dashes = dd.data();
    s.width_profile = prof;
  });
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 1u);
  EXPECT_FALSE(d.ents[0].get(6) == "<none>");
  EXPECT_DOUBLE_EQ(d.ents[0].real(41, 0), 6.0);
}

TEST(Dash, ADotAZeroSpaceAndAPathScopeAreNotLinetypes) {
  {
    // A dot (a zero-length dash): a butt-capped wide stroke draws nothing of it and a linetype draws a point.
    Scene scene;
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), dashed(scene, {0.0, 2.0}), Scene::solid(0, 0, 0));
    Result r;
    Doc d = draw(scene, r);
    // Expanded instead: the dashes become outlines, hatches, and no linetype.
    for (const Entity & e : d.ents) {
      EXPECT_EQ(e.type, "HATCH");
    }
    EXPECT_TRUE(linetypes(d.tags).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 0u);
  }
  {
    // Dashes that continue across subpaths are not a linetype: expanded.
    Scene scene;
    std::vector<double> dd = {2.0, 1.0};
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) {
      s.dash_count = dd.size();
      s.dashes = dd.data();
      s.dash_scope = GSHSCENE_STROKE_DASH_PATH;
    });
    scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), st, Scene::solid(0, 0, 0));
    Result r;
    Doc d = draw(scene, r);
    ASSERT_FALSE(d.ents.empty());
    for (const Entity & e : d.ents) {
      EXPECT_EQ(e.type, "HATCH");
    }
    EXPECT_TRUE(linetypes(d.tags).empty());
  }
}

TEST(Dash, AStrokeThatIsRefusedLeavesNoLinetypeBehind) {
  Scene scene;
  scene.stroke(scene.path([](GSHGEOM_Path * p) {
    gshgeom_path_move_to(p, P(0, 0));
    gshgeom_path_quadratic_to(p, P(5, 5), P(10, 0));
  }), dashed(scene, {2.0, 1.0}), Scene::solid(0, 0, 0));
  scene.stroke(scene.path([](GSHGEOM_Path * p) { gshgeom_path_move_to(p, P(1, 1)); }), dashed(scene, {7.0, 1.0}),
      Scene::solid(0, 0, 0));
  Result r;
  Doc d = draw(scene, r);
  EXPECT_FALSE(d.ents.empty()) << "the curve is expanded";
  EXPECT_TRUE(linetypes(d.tags).empty()) << "a curve is expanded and a point draws nothing: no linetype for either";
}

TEST(Dash, TheHandleSeedIsPastEveryHandleOfTheFile) {
  Scene scene;
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), dashed(scene, {2.0, 1.0}), Scene::solid(0, 0, 0), nullptr, 3);
  scene.stroke(scene.polyline({P(0, 3), P(10, 3)}), dashed(scene, {5.0, 1.0}), Scene::solid(0, 0, 0), nullptr, 4);
  Result r;
  Doc d = draw(scene, r);
  ASSERT_EQ(d.ents.size(), 2u);
  EXPECT_GT(handle_seed(d.tags), max_handle(d.tags));
  std::set<std::string> handles;
  for (size_t i = 0; i < d.tags.size(); i++) {
    bool seed = i > 0 && d.tags[i - 1] == Tag(9, "$HANDSEED");
    if ((d.tags[i].first == 5 || d.tags[i].first == 105) && !seed) {
      EXPECT_TRUE(handles.insert(d.tags[i].second).second) << "duplicate handle " << d.tags[i].second;
    }
  }
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
