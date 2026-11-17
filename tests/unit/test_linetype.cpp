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
 * Complex linetypes: a linetype resource with text is written as an LTYPE record with its text elements and the STYLE records they
 * name; names are the resource's, made safe and unique; what a file cannot state (a shape, an upright text) and what an expansion
 * would draw without its text are refused; text is written as UTF-16 escapes of the UTF-8 it was given.
 */

#include "../dxf_helpers.h"

#include <cmath>

using namespace dxf;

namespace {

GSHSCENE_Linetype_Element dash(double len) {
  GSHSCENE_Linetype_Element e{};
  e.kind = GSHSCENE_LINETYPE_DASH;
  e.length = len;
  return e;
}
GSHSCENE_Linetype_Element space(double len) {
  GSHSCENE_Linetype_Element e{};
  e.kind = GSHSCENE_LINETYPE_SPACE;
  e.length = len;
  return e;
}
GSHSCENE_Linetype_Element text(const char * t, const char * style = "Standard", double scale = 0.5) {
  GSHSCENE_Linetype_Element e{};
  e.kind = GSHSCENE_LINETYPE_TEXT;
  e.text = t;
  e.style = style;
  e.scale = scale;
  e.rotation = 0.0;
  e.rotation_mode = GSHSCENE_LINETYPE_ROTATE_RELATIVE;
  e.offset_x = -0.25;
  e.offset_y = -0.125;
  return e;
}

const GSHSCENE_Resource * linetype(Scene & scene, const char * name, std::vector<GSHSCENE_Linetype_Element> els,
    const char * description = nullptr) {
  GSHSCENE_Linetype lt;
  lt.name = name;
  lt.description = description;
  lt.element_count = els.size();
  lt.elements = els.data();
  const GSHSCENE_Resource * r = nullptr;
  EXPECT_EQ(gshscene_store_intern_linetype(scene.store, &lt, &r), GSHSCENE_OK);
  scene.held.push_back(r);
  return r;
}

const GSHSCENE_Resource * named(Scene & scene, const GSHSCENE_Resource * lt) {
  return scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) { s.linetype = lt; });
}

GSHGEOM_Map scale_map(double s) {
  GSHGEOM_Map m;
  gshgeom_map_scale(2, s, s, 1.0, &m);
  return m;
}

/** The records of a table section in order, each as its tags from the record's own group 0 to the next. */
std::vector<std::vector<Tag>> records(const std::vector<Tag> & tags, const char * type) {
  std::vector<std::vector<Tag>> out;
  for (size_t i = 0; i < tags.size(); i++) {
    if (tags[i] != Tag(0, type)) {
      continue;
    }
    std::vector<Tag> rec;
    for (size_t j = i + 1; j < tags.size() && tags[j].first != 0; j++) {
      rec.push_back(tags[j]);
    }
    out.push_back(rec);
  }
  return out;
}

std::string first(const std::vector<Tag> & rec, int code) {
  for (const Tag & t : rec) {
    if (t.first == code) {
      return t.second;
    }
  }
  return "<none>";
}

struct Drawn {
  Result r;
  std::vector<Tag> tags;
};

void draw(Scene & scene, Drawn & d, bool expect_ok = true) {
  scene.close();
  render(scene, d.r);
  if (expect_ok) {
    ASSERT_EQ(d.r.result, GSHSCENE_OK);
  }
  ASSERT_TRUE(parse(d.r.bytes, d.tags));
}

/** The LTYPE record named @p name. */
std::vector<Tag> ltype(const std::vector<Tag> & tags, const std::string & name) {
  for (auto & rec : records(tags, "LTYPE")) {
    if (first(rec, 2) == name) {
      return rec;
    }
  }
  return {};
}

} // namespace

TEST(Linetype, ATextElementIsWrittenWithItsStyleScaleOffsetsAndTheLinetypeIsNamedByTheResource) {
  Scene scene;
  GSHGEOM_Map m = scale_map(2.0);
  const GSHSCENE_Resource * lt = linetype(scene, "BORDER", {dash(4.0), space(2.0), text("AB", "Stamp", 0.75), space(2.0)}, "a border");
  scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0), &m);
  Drawn d;
  draw(scene, d);
  std::vector<Tag> rec = ltype(d.tags, "BORDER");
  ASSERT_FALSE(rec.empty());
  EXPECT_EQ(first(rec, 3), "a border");
  EXPECT_EQ(first(rec, 73), "4") << "the text is an element";
  EXPECT_DOUBLE_EQ(std::strtod(first(rec, 40).c_str(), nullptr), 16.0) << "the lengths of 8 + 4 + 4, the text has none";
  // The element tags in order.
  std::vector<std::string> seq;
  for (const Tag & t : rec) {
    if (t.first == 49 || t.first == 74 || t.first == 75 || t.first == 46 || t.first == 50 || t.first == 44 || t.first == 45 ||
        t.first == 9) {
      seq.push_back(std::to_string(t.first) + "=" + t.second);
    }
  }
  std::vector<std::string> want = {"49=8.0", "74=0", "49=-4.0", "74=0", "49=0.0", "74=2", "75=0", "46=1.5", "50=0.0", "44=-0.5", "45=0.25",
      "9=AB", "49=-4.0", "74=0"};
  // The y offset flips with the scene's reflection of the y axis (model y down, DXF y up).
  EXPECT_EQ(seq, want);
  // The text's style has a STYLE record whose handle the element names.
  std::string handle;
  for (const Tag & t : rec) {
    if (t.first == 340) {
      handle = t.second;
    }
  }
  bool found = false;
  for (auto & st : records(d.tags, "STYLE")) {
    if (first(st, 2) == "Stamp") {
      found = true;
      EXPECT_EQ(first(st, 5), handle);
    }
  }
  EXPECT_TRUE(found);
  std::vector<Entity> ents = entities(d.tags);
  ASSERT_EQ(ents.size(), 1u);
  EXPECT_EQ(ents[0].get(6), "BORDER");
  for (auto & table : records(d.tags, "TABLE")) {
    if (first(table, 2) == "STYLE") {
      EXPECT_EQ(first(table, 70), "2") << "Standard and Stamp";
    }
  }
}

TEST(Linetype, ADotIsAZeroLengthElementAndAStrokeNotWrittenLeavesNeitherItsLinetypeNorItsStyles) {
  GSHSCENE_Linetype_Element dot{};
  dot.kind = GSHSCENE_LINETYPE_DOT;
  {
    Scene scene;
    const GSHSCENE_Resource * lt = linetype(scene, "DOTS", {dash(4.0), space(2.0), dot, space(2.0), text("x")});
    scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0));
    Drawn d;
    draw(scene, d);
    std::vector<std::string> seq;
    for (const Tag & t : ltype(d.tags, "DOTS")) {
      if (t.first == 49) {
        seq.push_back(t.second);
      }
    }
    EXPECT_EQ(seq, (std::vector<std::string>{"4.0", "-2.0", "0.0", "-2.0", "0.0"}));
    EXPECT_EQ(first(ltype(d.tags, "DOTS"), 73), "5");
  }
  {
    // A corner whose miter passes what a polyline can state: no native stroke, no expansion for text, so nothing is written, and
    // what the attempt registered (the linetype, the style "Zzz") is gone too.
    Scene scene;
    const GSHSCENE_Resource * lt = linetype(scene, "SPIKE", {dash(4.0), text("x", "Zzz")});
    scene.stroke(scene.polyline({P(0, 0), P(40, 0), P(0, 1)}), named(scene, lt), Scene::solid(0, 0, 0));
    Drawn d;
    draw(scene, d, false);
    EXPECT_EQ(count_entries(d.r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u);
    EXPECT_TRUE(ltype(d.tags, "SPIKE").empty());
    for (auto & rec : records(d.tags, "STYLE")) {
      EXPECT_NE(first(rec, 2), "Zzz");
    }
  }
}

TEST(Linetype, EqualLinetypesAreOneRecordAndTwoThatShareANameAreMadeUnique) {
  Scene scene;
  const GSHSCENE_Resource * a = linetype(scene, "GAS", {dash(4.0), space(2.0), text("GAS")});
  const GSHSCENE_Resource * b = linetype(scene, "gas", {dash(5.0), space(2.0), text("GAS")});
  const GSHSCENE_Resource * c = linetype(scene, "Continuous", {dash(1.0), text("c")});
  const GSHSCENE_Resource * u = linetype(scene, "a:b/c", {dash(1.0), text("u")});
  GSHSCENE_Paint k = Scene::solid(0, 0, 0);
  scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, a), k);
  scene.stroke(scene.polyline({P(0, 5), P(40, 5)}), named(scene, a), k);
  scene.stroke(scene.polyline({P(0, 10), P(40, 10)}), named(scene, b), k);
  scene.stroke(scene.polyline({P(0, 15), P(40, 15)}), named(scene, c), k);
  scene.stroke(scene.polyline({P(0, 20), P(40, 20)}), named(scene, u), k);
  Drawn d;
  draw(scene, d);
  std::vector<std::string> names;
  for (auto & rec : records(d.tags, "LTYPE")) {
    names.push_back(first(rec, 2));
  }
  EXPECT_EQ(names, (std::vector<std::string>{"ByBlock", "ByLayer", "Continuous", "GAS", "gas_2", "Continuous_2", "a_b_c"}));
  std::vector<Entity> ents = entities(d.tags);
  ASSERT_EQ(ents.size(), 5u);
  EXPECT_EQ(ents[0].get(6), "GAS");
  EXPECT_EQ(ents[1].get(6), "GAS");
  EXPECT_EQ(ents[2].get(6), "gas_2");
  EXPECT_EQ(ents[3].get(6), "Continuous_2");
  EXPECT_EQ(ents[4].get(6), "a_b_c");
}

TEST(Linetype, StyleRecordsAreOnePerNameAndStandardHasItsOwn) {
  Scene scene;
  const GSHSCENE_Resource * lt = linetype(scene, "T", {dash(4.0), text("1", "Standard"), space(1.0), text("2", "Fancy"),
      dash(1.0), text("3", "FANCY"), space(1.0), text("4", "Other")});
  scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0));
  Drawn d;
  draw(scene, d);
  std::vector<std::string> names;
  for (auto & rec : records(d.tags, "STYLE")) {
    names.push_back(first(rec, 2));
  }
  EXPECT_EQ(names, (std::vector<std::string>{"Standard", "Fancy", "Other"}));
  EXPECT_EQ(first(records(d.tags, "TABLE")[0], 2), "VPORT");
  // The handles after every other one, below the seed.
  std::vector<uint64_t> style_handles;
  uint64_t seed = 0;
  for (size_t i = 0; i + 1 < d.tags.size(); i++) {
    if (d.tags[i] == Tag(9, "$HANDSEED")) {
      seed = std::strtoull(d.tags[i + 1].second.c_str(), nullptr, 16);
    }
  }
  for (auto & rec : records(d.tags, "STYLE")) {
    style_handles.push_back(std::strtoull(first(rec, 5).c_str(), nullptr, 16));
  }
  ASSERT_EQ(style_handles.size(), 3u);
  EXPECT_EQ(style_handles[0], 0x14u);
  EXPECT_LT(style_handles[2], seed);
  EXPECT_EQ(style_handles[2], style_handles[1] + 1);
  std::vector<std::string> refs;
  for (const Tag & t : ltype(d.tags, "T")) {
    if (t.first == 340) {
      refs.push_back(t.second);
    }
  }
  ASSERT_EQ(refs.size(), 4u);
  EXPECT_EQ(refs[0], "14");
  EXPECT_EQ(refs[1], refs[2]) << "Fancy and FANCY are one style";
  EXPECT_NE(refs[1], refs[3]);
}

TEST(Linetype, AbsoluteRotationAndTheReflectionOfTheTargetAreStated) {
  GSHSCENE_Linetype_Element rel = text("R");
  rel.rotation = 30.0;
  GSHSCENE_Linetype_Element abs = text("A");
  abs.rotation = 10.0;
  abs.rotation_mode = GSHSCENE_LINETYPE_ROTATE_ABSOLUTE;
  Scene scene;
  const GSHSCENE_Resource * lt = linetype(scene, "R", {dash(4.0), rel, abs});
  GSHGEOM_Map rot;
  gshgeom_map_rotate(GSHGEOM_ANGLE_DEGREES, 90.0, &rot); // a quarter turn in the model
  scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0), &rot);
  Drawn d;
  draw(scene, d);
  std::vector<double> angles;
  std::vector<std::string> flags;
  for (const Tag & t : ltype(d.tags, "R")) {
    if (t.first == 50) {
      angles.push_back(std::strtod(t.second.c_str(), nullptr));
    } else if (t.first == 74 && t.second != "0") {
      flags.push_back(t.second);
    }
  }
  ASSERT_EQ(angles.size(), 2u);
  // The scene's y axis points down and DXF's up, so an angle in the model is the opposite angle in the file: the relative rotation
  // changes its sign; the absolute one is the map's own rotation (the quarter turn's image, -90) plus the opposite of its angle.
  EXPECT_NEAR(angles[0], -30.0, 1e-9);
  EXPECT_NEAR(angles[1], -100.0, 1e-9);
  EXPECT_EQ(flags, (std::vector<std::string>{"2", "3"})) << "bit 1: the rotation is absolute";
}

TEST(Linetype, AShapeAnUprightTextAndAnyRoundAboutThatNeedsAnExpansionAreRefusedNeverDrawnWithoutTheirText) {
  GSHSCENE_Paint k = Scene::solid(0, 0, 0);
  {
    Scene scene;
    GSHSCENE_Linetype_Element sh = text("CIRC", "ltypeshp.shx");
    sh.kind = GSHSCENE_LINETYPE_SHAPE;
    scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, linetype(scene, "S", {dash(4.0), sh})), k);
    Drawn d;
    draw(scene, d, false);
    EXPECT_EQ(count_entries(d.r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u) << "no shape number is known";
    EXPECT_TRUE(entities(d.tags).empty());
    EXPECT_TRUE(ltype(d.tags, "S").empty()) << "a refused stroke leaves no linetype behind";
  }
  {
    Scene scene;
    GSHSCENE_Linetype_Element up = text("U");
    up.rotation_mode = GSHSCENE_LINETYPE_ROTATE_UPRIGHT;
    scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, linetype(scene, "U", {dash(4.0), up})), k);
    Drawn d;
    draw(scene, d, false);
    EXPECT_EQ(count_entries(d.r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u);
    EXPECT_TRUE(entities(d.tags).empty());
  }
  {
    // A round join is expanded for a plain dash array, never for a linetype that carries text.
    Scene scene;
    const GSHSCENE_Resource * lt = linetype(scene, "J", {dash(4.0), space(2.0), text("J")});
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) {
      s.linetype = lt;
      s.join = GSHSCENE_STROKE_JOIN_ROUND;
    });
    scene.stroke(scene.polyline({P(0, 0), P(40, 0), P(40, 40)}), st, k);
    Drawn d;
    draw(scene, d, false);
    EXPECT_EQ(count_entries(d.r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_STROKE_STYLE), 1u);
    EXPECT_TRUE(entities(d.tags).empty());
    EXPECT_TRUE(ltype(d.tags, "J").empty());
  }
  {
    Scene scene;
    const GSHSCENE_Resource * lt = linetype(scene, "P", {dash(4.0), space(2.0)});
    const GSHSCENE_Resource * st = scene.style(1.0, [&](GSHSCENE_Stroke_Style & s) {
      s.linetype = lt;
      s.join = GSHSCENE_STROKE_JOIN_ROUND;
    });
    scene.stroke(scene.polyline({P(0, 0), P(40, 0), P(40, 40)}), st, k);
    Drawn d;
    draw(scene, d);
    EXPECT_FALSE(entities(d.tags).empty()) << "a linetype of dashes alone is expanded like a dash array";
  }
}

TEST(Linetype, ASimpleLinetypeIsAnOrdinaryDashPatternAndTextIsWrittenInTheLoadersEscapes) {
  {
    Scene scene;
    const GSHSCENE_Resource * lt = linetype(scene, "P", {dash(4.0), space(2.0)});
    scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0));
    Drawn d;
    draw(scene, d);
    std::vector<Entity> ents = entities(d.tags);
    ASSERT_EQ(ents.size(), 1u);
    EXPECT_EQ(ents[0].get(6).size(), 17u) << "named by its dashes, like any array";
    EXPECT_EQ(ents[0].get(6)[0], 'D');
  }
  Scene scene;
  // "é", a snowman, a letter past the plane and a byte that is no UTF-8.
  const GSHSCENE_Resource * lt = linetype(scene, "U", {dash(4.0), text("\xc3\xa9\xe2\x98\x83\xf0\x9f\x98\x80z")});
  scene.stroke(scene.polyline({P(0, 0), P(40, 0)}), named(scene, lt), Scene::solid(0, 0, 0));
  Drawn d;
  draw(scene, d);
  EXPECT_EQ(first(ltype(d.tags, "U"), 9), "\\U+00E9\\U+2603\\U+D83D\\U+DE00z");
  EXPECT_NE(d.r.bytes.find("\\U+00E9\\U+2603"), std::string::npos);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
