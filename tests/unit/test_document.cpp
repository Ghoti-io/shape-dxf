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
 * The document's structure: what an empty render writes, the skeleton's handles and owners, the units, determinism, the
 * stream's failure, and what the sink refuses before it draws anything.
 */

#include "../dxf_helpers.h"

#include <set>

using namespace dxf;

namespace {

/** Every handle (groups 5 and 105) unique; every owner (330) and referenced handle (350) is one of them or 0. */
void expect_consistent_handles(const std::vector<Tag> & tags) {
  std::set<std::string> handles;
  for (const Tag & t : tags) {
    if (t.first == 5 || t.first == 105) {
      EXPECT_TRUE(handles.insert(t.second).second) << "duplicate handle " << t.second;
    }
  }
  for (const Tag & t : tags) {
    if ((t.first == 330 || t.first == 350) && t.second != "0") {
      EXPECT_TRUE(handles.count(t.second)) << "group " << t.first << " names missing handle " << t.second;
    }
  }
}

std::string header_value(const std::vector<Tag> & tags, const char * variable, int code) {
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    if (tags[i].first == 9 && tags[i].second == variable) {
      for (size_t j = i + 1; j < tags.size() && tags[j].first != 9 && tags[j].first != 0; j++) {
        if (tags[j].first == code) {
          return tags[j].second;
        }
      }
    }
  }
  return "<missing>";
}

} // namespace

TEST(Document, EmptyListWritesAValidSkeleton) {
  Scene scene;
  scene.close();
  Result r;
  render(scene, r);
  ASSERT_EQ(r.result, GSHSCENE_OK);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(r.bytes, tags));
  ASSERT_GT(tags.size(), 20u);
  EXPECT_EQ(tags.front(), Tag(0, "SECTION"));
  EXPECT_EQ(tags.back(), Tag(0, "EOF"));
  std::vector<std::string> sections;
  for (size_t i = 0; i + 1 < tags.size(); i++) {
    if (tags[i] == Tag(0, "SECTION")) {
      sections.push_back(tags[i + 1].second);
    }
  }
  EXPECT_EQ(sections, (std::vector<std::string>{"HEADER", "TABLES", "BLOCKS", "ENTITIES", "OBJECTS"}));
  EXPECT_TRUE(entity_names(tags).empty());
  EXPECT_EQ(header_value(tags, "$ACADVER", 1), "AC1015");
  expect_consistent_handles(tags);
  // Nothing was drawn: DXF's own "no extents" values.
  EXPECT_EQ(header_value(tags, "$EXTMIN", 10), "100000000000000000000.0");
  EXPECT_EQ(header_value(tags, "$EXTMAX", 10), "-100000000000000000000.0");
}

TEST(Document, TheWriterIsCalledAFewTimesAndTheHashIsOfAllTheBytes) {
  Scene scene;
  scene.close();
  Result r;
  render(scene, r);
  ASSERT_EQ(r.result, GSHSCENE_OK);
  EXPECT_LE(r.writes, 3);
  ASSERT_TRUE(r.hash_ok);
  uint64_t h = 0xcbf29ce484222325ull;
  for (unsigned char c : r.bytes) {
    h = (h ^ c) * 0x100000001b3ull;
  }
  EXPECT_EQ(r.hash, h);
}

TEST(Document, UnitsAreInsunits) {
  const struct {
    uint32_t unit;
    const char * insunits;
    const char * measurement;
  } cases[] = {
      {GSHSCENE_UNIT_INCH, "1", "0"},
      {GSHSCENE_UNIT_MILLIMETER, "4", "1"},
      {GSHSCENE_UNIT_PIXEL, "0", "1"},
      {GSHSCENE_UNIT_POINT, "0", "1"},
  };
  for (const auto & c : cases) {
    Scene scene;
    scene.close();
    Result r;
    render(scene, r, c.unit);
    ASSERT_EQ(r.result, GSHSCENE_OK) << c.unit;
    std::vector<Tag> tags;
    ASSERT_TRUE(parse(r.bytes, tags));
    EXPECT_EQ(header_value(tags, "$INSUNITS", 70), c.insunits) << c.unit;
    EXPECT_EQ(header_value(tags, "$MEASUREMENT", 70), c.measurement) << c.unit;
  }
}

TEST(Document, TheBytesDoNotDependOnTheAllocatorOrTheRun) {
  Scene scene;
  scene.close();
  Result a;
  Result b;
  render(scene, a);
  render(scene, b);
  ASSERT_EQ(a.result, GSHSCENE_OK);
  EXPECT_EQ(a.bytes, b.bytes);
  EXPECT_EQ(a.hash, b.hash);
}

TEST(Document, ARasterTargetHasNoCaps) {
  GSHSCENE_Sink * sink = nullptr;
  ASSERT_EQ(gshdxf_sink_create(nullptr, nullptr, nullptr, &sink), GSHDXF_OK);
  EXPECT_STREQ(gshscene_sink_name(sink), "dxf");
  GSHSCENE_Sink_Caps caps;
  Collector c;
  GSHSCENE_Writer writer = {Collector::write, &c};
  GSHSCENE_Target stream;
  std::memset(&stream, 0, sizeof stream);
  stream.kind = GSHSCENE_TARGET_STREAM;
  stream.surface = &writer;
  stream.unit = GSHSCENE_UNIT_MILLIMETER;
  ASSERT_EQ(gshscene_sink_caps(sink, &stream, &caps), GSHSCENE_OK);
  EXPECT_FALSE(caps.flags & GSHSCENE_CAP_CALLER_MEMORY);
  EXPECT_TRUE(caps.flags & GSHSCENE_CAP_CAN_BLOCK);
  GIMG_Raster * raster = nullptr;
  ASSERT_EQ(gimg_raster_create(8, 8, &GIMG_PIXEL_RGBA8, GIMG_RASTER_OWNED, nullptr, 0, &raster), GIMG_OK);
  GSHSCENE_Target pixels;
  std::memset(&pixels, 0, sizeof pixels);
  pixels.kind = GSHSCENE_TARGET_RASTER;
  pixels.surface = raster;
  pixels.extent = GSHSCENE_Rect{0, 0, 8, 8};
  EXPECT_EQ(gshscene_sink_caps(sink, &pixels, &caps), GSHSCENE_ERR_UNSUPPORTED);
  gimg_raster_destroy(raster);
  GSHSCENE_Target gpu = stream;
  gpu.kind = GSHSCENE_TARGET_GPU_TEXTURE;
  EXPECT_EQ(gshscene_sink_caps(sink, &gpu, &caps), GSHSCENE_ERR_UNSUPPORTED);
  gshscene_sink_destroy(sink);
}

TEST(Document, AFailingWriteEndsTheRenderWithItsResult) {
  Scene scene;
  scene.close();
  Result clean;
  render(scene, clean);
  ASSERT_GE(clean.writes, 2);
  for (int call = 0; call < clean.writes; call++) {
    Result r;
    render(scene, r, GSHSCENE_UNIT_MILLIMETER, 0, nullptr, call);
    EXPECT_EQ(r.result, GSHSCENE_ERR_IO) << "call " << call;
  }
}

TEST(Document, CallerMemoryIsRefusedWithAnEntry) {
  Scene scene;
  scene.close();
  Result r;
  render(scene, r, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_CALLER_MEMORY);
  EXPECT_EQ(r.result, GSHSCENE_ERR_REFUSED);
  EXPECT_TRUE(r.bytes.empty());
  EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_CALLER_MEMORY), 1u);
}

TEST(Document, AClipIsRefusedByThePlanWithItsBlockAndTheStreamIsUntouchedUnderStrict) {
  Scene scene;
  const GSHSCENE_Resource * sq = scene.square(0, 0, 10);
  ASSERT_EQ(gshscene_list_clip_push(scene.list, sq, nullptr, GSHGEOM_FILL_NONZERO, 0, 0.0), GSHSCENE_OK);
  scene.stroke(scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  ASSERT_EQ(gshscene_list_clip_pop(scene.list), GSHSCENE_OK);
  scene.close();
  Result best;
  render(scene, best);
  EXPECT_EQ(best.result, GSHSCENE_OK);
  EXPECT_EQ(count_entries(best.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_ITEM_KIND), 1u);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(best.bytes, tags));
  EXPECT_TRUE(entity_names(tags).empty()) << "nothing inside a refused clip is drawn unclipped";
  Result strict;
  render(scene, strict, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT);
  EXPECT_EQ(strict.result, GSHSCENE_ERR_REFUSED);
  EXPECT_EQ(strict.writes, 0);
}

TEST(Document, ATranslucentGroupIsRefusedWithItsBlockAndAnOpaqueOneIsTransparent) {
  Scene scene;
  GSHSCENE_Group g;
  std::memset(&g, 0, sizeof g);
  g.opacity = 0.5;
  ASSERT_EQ(gshscene_list_group_push(scene.list, &g, 0, 0.0), GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  g.opacity = 1.0;
  ASSERT_EQ(gshscene_list_group_push(scene.list, &g, 0, 1.0), GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  scene.close();
  Result best;
  render(scene, best);
  EXPECT_EQ(best.result, GSHSCENE_OK);
  EXPECT_EQ(count_entries(best.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_COMPOSITE), 1u);
  GSHSCENE_Report_Summary s;
  ASSERT_EQ(gshscene_report_summary(best.report, &s), GSHSCENE_OK);
  EXPECT_EQ(s.counted, 1u);
  Result strict;
  render(scene, strict, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT);
  EXPECT_EQ(strict.result, GSHSCENE_ERR_REFUSED);
  // A render stopped by strict still writes a complete document: the finished prefix (none here).
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(strict.bytes, tags));
  EXPECT_EQ(tags.back(), Tag(0, "EOF"));
}

namespace {

void push_group(Scene & scene, double opacity, int32_t layer = 0) {
  GSHSCENE_Group g;
  std::memset(&g, 0, sizeof g);
  g.opacity = opacity;
  ASSERT_EQ(gshscene_list_group_push(scene.list, &g, layer, 0.0), GSHSCENE_OK);
}

std::vector<Entity> rendered(Scene & scene, Result & r) {
  scene.close();
  render(scene, r);
  EXPECT_EQ(r.result, GSHSCENE_OK);
  std::vector<Tag> tags;
  EXPECT_TRUE(parse(r.bytes, tags));
  return entities(tags);
}

} // namespace

TEST(Document, AGroupOfOneFillIsThatFillWithItsAlphaScaled) {
  Scene grouped;
  push_group(grouped, 0.5);
  grouped.fill(grouped.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(1, 0, 0, 0.5));
  ASSERT_EQ(gshscene_list_group_pop(grouped.list), GSHSCENE_OK);
  Result a;
  std::vector<Entity> ea = rendered(grouped, a);
  ASSERT_EQ(ea.size(), 1u);
  EXPECT_EQ(count_entries(a.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_COMPOSITE), 0u);

  Scene direct; // the same picture without the group: the leaf at alpha 0.25
  direct.fill(direct.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(1, 0, 0, 0.25));
  Result b;
  std::vector<Entity> eb = rendered(direct, b);
  ASSERT_EQ(eb.size(), 1u);
  EXPECT_EQ(ea[0].get(440), eb[0].get(440)) << "the group's opacity times the fill's alpha";
  EXPECT_EQ(ea[0].get(440), std::to_string(0x02000000 | 64));
  EXPECT_EQ(ea[0].get(62), eb[0].get(62));
}

TEST(Document, NestedGroupsEachOfOneLeafMultiplyAndAPopRestoresTheOpacity) {
  Scene scene;
  push_group(scene, 0.5);
  push_group(scene, 0.5);
  scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 0, 1));
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  scene.fill(scene.square(20, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 0, 1));
  Result r;
  std::vector<Entity> e = rendered(scene, r);
  ASSERT_EQ(e.size(), 2u);
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 64)) << "one half times one half";
  EXPECT_EQ(e[1].get(440), "<none>") << "after the groups the fill is opaque again";
}

TEST(Document, AnInnerGroupOfOpacityOneRestoresTheOuterOpacityAtItsPop) {
  Scene scene;
  push_group(scene, 0.5);
  push_group(scene, 1.0);
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 0, 1));
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  Result r;
  std::vector<Entity> e = rendered(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 128)) << "the empty inner group changed nothing for the leaf after it";
}

TEST(Document, GroupsNestToAnyDepthWithTheOpacityStackGrowing) {
  Scene scene;
  const int depth = 100;
  for (int i = 0; i < depth; i++) {
    push_group(scene, 1.0);
  }
  push_group(scene, 0.5);
  scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 0, 1));
  for (int i = 0; i <= depth; i++) {
    ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  }
  Result r;
  std::vector<Entity> e = rendered(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 128));
}

TEST(Document, AGroupOfOneStrokeIsThatStrokeWithItsAlphaScaled) {
  Scene scene;
  push_group(scene, 0.5);
  scene.stroke(scene.polyline({P(0, 0), P(10, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
  Result r;
  std::vector<Entity> e = rendered(scene, r);
  ASSERT_EQ(e.size(), 1u);
  EXPECT_EQ(e[0].type, "LWPOLYLINE");
  EXPECT_EQ(e[0].get(440), std::to_string(0x02000000 | 128));
}

TEST(Document, AGroupOfTwoLeavesOrAnInstanceOrAnEmptyOneIsStillRefusedWithItsBlock) {
  {
    Scene scene;
    push_group(scene, 0.5);
    scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(1, 0, 0));
    scene.fill(scene.square(5, 5, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 1, 0));
    ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
    Result r;
    EXPECT_TRUE(rendered(scene, r).empty()) << "two leaves overlap, and the sum of their alphas is not the group's";
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_COMPOSITE), 1u);
  }
  {
    Scene scene;
    push_group(scene, 0.5);
    push_group(scene, 1.0);
    scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(1, 0, 0));
    ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
    scene.fill(scene.square(5, 5, 10), GSHGEOM_FILL_NONZERO, Scene::solid(0, 1, 0));
    ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
    Result r;
    EXPECT_TRUE(rendered(scene, r).empty()) << "a leaf beside a nested group is a second leaf";
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_COMPOSITE), 1u);
  }
  {
    Scene scene;
    push_group(scene, 0.5);
    ASSERT_EQ(gshscene_list_clip_push(scene.list, scene.square(0, 0, 10), nullptr, GSHGEOM_FILL_NONZERO, 0, 0.0), GSHSCENE_OK);
    scene.fill(scene.square(0, 0, 10), GSHGEOM_FILL_NONZERO, Scene::solid(1, 0, 0));
    ASSERT_EQ(gshscene_list_clip_pop(scene.list), GSHSCENE_OK);
    ASSERT_EQ(gshscene_list_group_pop(scene.list), GSHSCENE_OK);
    Result r;
    EXPECT_TRUE(rendered(scene, r).empty());
    EXPECT_EQ(count_entries(r.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_COMPOSITE), 1u)
        << "a clip in the block is not a leaf: the group is refused, as well as the clip";
  }
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}

TEST(Document, AProjectiveItemIsRefusedByThePlanAsAnItemKindAndItsNeighboursAreDrawn) {
  /* a writer that does not claim the projective capability: the plan refuses the item whole (PROJECTIVE) and the writer never meets it */
  Scene scene;
  GSHSCENE_List * inner = nullptr;
  ASSERT_EQ(gshscene_list_create(nullptr, nullptr, scene.store, &inner), GSHSCENE_OK);
  GSHSCENE_Paint black = Scene::solid(0, 0, 0);
  ASSERT_EQ(gshscene_list_stroke(inner, scene.polyline({P(0, 0), P(1, 0)}), scene.style(1.0), nullptr, &black, 0, 0.0), GSHSCENE_OK);
  ASSERT_EQ(gshscene_list_close(inner), GSHSCENE_OK);
  const GSHSCENE_Resource * pic = nullptr;
  ASSERT_EQ(gshscene_store_intern_picture(scene.store, inner, &pic), GSHSCENE_OK);
  scene.held.push_back(pic);
  gshscene_list_destroy(inner);
  const int32_t window[4] = {0, 0, 4, 4};
  const double h[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  const double poly[8] = {0, 0, 4, 0, 4, 4, 0, 4};
  ASSERT_EQ(gshscene_list_projective(scene.list, pic, window, h, poly, 4, GSHSCENE_IMAGE_FILTER_LINEAR, GSHSCENE_IMAGE_FILTER_AREA, 0, 0.0),
      GSHSCENE_OK);
  scene.stroke(scene.polyline({P(0, 0), P(2, 0)}), scene.style(1.0), Scene::solid(0, 0, 0));
  scene.close();
  Result best;
  render(scene, best);
  EXPECT_EQ(best.result, GSHSCENE_OK);
  EXPECT_EQ(count_entries(best.report, GSHSCENE_ENTRY_REFUSED, GSHSCENE_REASON_PROJECTIVE), 1u);
  std::vector<Tag> tags;
  ASSERT_TRUE(parse(best.bytes, tags));
  EXPECT_EQ(entity_names(tags).size(), 1u) << "the stroke after it is drawn";
  Result strict;
  render(scene, strict, GSHSCENE_UNIT_MILLIMETER, GSHSCENE_RENDER_STRICT);
  EXPECT_EQ(strict.result, GSHSCENE_ERR_REFUSED);
  EXPECT_EQ(strict.writes, 0);
}
