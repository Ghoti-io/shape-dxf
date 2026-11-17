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
 * The result strings and the version.
 */

#include "../test_helpers.h"

#include <cstring>
#include <set>
#include <string>

TEST(Core, EveryResultHasADistinctString) {
  std::set<std::string> seen;
  for (int r = 0; r < GSHDXF_RESULT_COUNT; r++) {
    const char * s = gshdxf_result_string(static_cast<GSHDXF_Result>(r));
    ASSERT_NE(s, nullptr);
    EXPECT_STRNE(s, "unknown result") << r;
    EXPECT_TRUE(seen.insert(s).second) << s;
  }
  EXPECT_STREQ(gshdxf_result_string(GSHDXF_RESULT_COUNT), "unknown result");
  EXPECT_STREQ(gshdxf_result_string(static_cast<GSHDXF_Result>(-1)), "unknown result");
}

TEST(Core, ResultValuesAreShapeScenesInTheSameOrder) {
  EXPECT_EQ(static_cast<int>(GSHDXF_ERR_IO), static_cast<int>(GSHSCENE_ERR_IO));
  EXPECT_EQ(static_cast<int>(GSHDXF_ERR_LIMIT), static_cast<int>(GSHSCENE_ERR_LIMIT));
  EXPECT_EQ(static_cast<int>(GSHDXF_ERR_OOM), static_cast<int>(GSHSCENE_ERR_OOM));
  EXPECT_EQ(static_cast<int>(GSHDXF_ERR_REFUSED), static_cast<int>(GSHSCENE_ERR_REFUSED));
  EXPECT_EQ(static_cast<int>(GSHDXF_ERR_CANCELLED), static_cast<int>(GSHSCENE_ERR_CANCELLED));
}

TEST(Core, TheVersionIsConsistent) {
  EXPECT_NE(std::strlen(gshdxf_version_string()), 0u);
  EXPECT_EQ(gshdxf_version_number(), GSHDXF_VERSION_NUMBER);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
