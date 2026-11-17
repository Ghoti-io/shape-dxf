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
 * The number spelling and the tags: the shortest decimal that reads back, never an exponent, whatever the locale;
 * a string that cannot break the line structure; a buffer that holds to its limit and gives back a failed item whole.
 */

#include "../test_helpers.h"

extern "C" {
#include "../../src/dxf/internal.h"
}

#include <clocale>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

namespace {

std::string fmt(double v) {
  char out[GSHDXF_REAL_MAX];
  size_t n = gshdxf_fmt_real(out, v);
  return std::string(out, n);
}

} // namespace

TEST(Text, KnownSpellings) {
  EXPECT_EQ(fmt(0.0), "0.0");
  EXPECT_EQ(fmt(-0.0), "0.0");
  EXPECT_EQ(fmt(1.0), "1.0");
  EXPECT_EQ(fmt(-1.0), "-1.0");
  EXPECT_EQ(fmt(10.0), "10.0");
  EXPECT_EQ(fmt(0.5), "0.5");
  EXPECT_EQ(fmt(0.1), "0.1");
  EXPECT_EQ(fmt(123.456), "123.456");
  EXPECT_EQ(fmt(1e20), "100000000000000000000.0");
  EXPECT_EQ(fmt(1e-5), "0.00001");
  EXPECT_EQ(fmt(1.5e-7), "0.00000015");
  EXPECT_EQ(fmt(1234567.0), "1234567.0");
  EXPECT_EQ(fmt(-0.000123), "-0.000123");
  EXPECT_EQ(fmt(100.0), "100.0");
  EXPECT_EQ(fmt(0.30000000000000004), "0.30000000000000004");
}

TEST(Text, NotANumberIsRefused) {
  char out[GSHDXF_REAL_MAX];
  EXPECT_EQ(gshdxf_fmt_real(out, std::nan("")), 0u);
  EXPECT_EQ(gshdxf_fmt_real(out, HUGE_VAL), 0u);
  EXPECT_EQ(gshdxf_fmt_real(out, -HUGE_VAL), 0u);
}

TEST(Text, EverySpellingReadsBackAndHasNoExponent) {
  std::mt19937_64 rng(12345);
  for (int i = 0; i < 20000; i++) {
    uint64_t bits = rng();
    double v;
    std::memcpy(&v, &bits, sizeof v);
    if (!std::isfinite(v) || std::fabs(v) > 1e300 || std::fabs(v) < 1e-300) {
      continue;
    }
    std::string s = fmt(v);
    ASSERT_FALSE(s.empty());
    EXPECT_EQ(s.find_first_of("eE"), std::string::npos) << s;
    EXPECT_NE(s.find('.'), std::string::npos) << s;
    EXPECT_EQ(std::strtod(s.c_str(), nullptr), v) << s;
    EXPECT_LT(s.size(), static_cast<size_t>(GSHDXF_REAL_MAX));
  }
  // The extremes of the finite range spell out in full.
  for (double v : {1.7976931348623157e308, 5e-324, -2.2250738585072014e-308, 4503599627370497.0, 0.1 + 0.2}) {
    std::string s = fmt(v);
    EXPECT_EQ(std::strtod(s.c_str(), nullptr), v) << s;
  }
}

#ifndef _WIN32
/** Make a decimal-comma locale in a scratch directory (the host may have none installed) and enter it; false when it cannot. */
bool enter_comma_locale(std::string & old, std::string & dir) {
  char tmpl[] = "/tmp/gshdxf-locale-XXXXXX";
  if (!mkdtemp(tmpl)) {
    return false;
  }
  dir = tmpl;
  std::string cmd = "localedef -i de_DE -f UTF-8 " + dir + "/de_DE.UTF-8 >/dev/null 2>&1";
  // localedef exits 1 for warnings it makes anyway; what matters is whether the locale loads and uses a comma.
  (void)std::system(cmd.c_str());
  setenv("LOCPATH", dir.c_str(), 1);
  old = std::setlocale(LC_NUMERIC, nullptr);
  if (!std::setlocale(LC_NUMERIC, "de_DE.UTF-8")) {
    return false;
  }
  char probe[32];
  std::snprintf(probe, sizeof probe, "%.1f", 1.5);
  return std::strchr(probe, ',') != nullptr;
}

TEST(Text, TheSpellingIsTheSameInACommaLocale) {
  if (std::getenv("GSHDXF_TEST_FOREIGN_LOCALES")) {
    // A cross-target run under an emulator: the localedef on the path is the build host's and makes a locale file of its own byte
    // order, which a big-endian target cannot load.  The host runs this test; the cross run names the skip.
    GTEST_SKIP() << "the locale compiler is the build host's, not the target's";
  }
  std::string old;
  std::string dir;
  bool comma = enter_comma_locale(old, dir);
  if (!comma) {
    if (!old.empty()) {
      std::setlocale(LC_NUMERIC, old.c_str());
    }
    unsetenv("LOCPATH");
    ASSERT_NE(std::system("command -v localedef >/dev/null 2>&1"), 0)
        << "localedef is here, so a comma locale had to be made: this test measures nothing without one";
    GTEST_SKIP() << "no localedef on this host: no decimal-comma locale to test in";
  }
  EXPECT_EQ(fmt(1.5), "1.5");
  EXPECT_EQ(fmt(-0.000123), "-0.000123");
  EXPECT_EQ(fmt(123456.789), "123456.789");
  EXPECT_EQ(fmt(1e-5), "0.00001");
  std::setlocale(LC_NUMERIC, old.c_str());
  unsetenv("LOCPATH");
  std::string rm = "rm -rf " + dir;
  (void)std::system(rm.c_str());
}
#else
// mkdtemp, setenv and localedef are POSIX's: the Windows run names this test as skipped (the host runs it).
TEST(Text, TheSpellingIsTheSameInACommaLocale) {
  GTEST_SKIP() << "no POSIX locale tools on Windows";
}
#endif

TEST(Text, TagsHaveTheirOwnLines) {
  Gshdxf_Buf b;
  gshdxf_buf_init(&b, gshscene_allocator_default(), SIZE_MAX);
  gshdxf_tag_int(&b, 70, -5);
  gshdxf_tag_real(&b, 10, 2.5);
  gshdxf_tag_hex(&b, 5, 0xABC);
  gshdxf_tag_begin(&b, "LINE");
  EXPECT_EQ(std::string(b.data, b.len), " 70\n-5\n 10\n2.5\n  5\nABC\n  0\nLINE\n");
  gshdxf_buf_free(&b);
}

TEST(Text, AStringCannotBreakTheLineStructure) {
  Gshdxf_Buf b;
  gshdxf_buf_init(&b, gshscene_allocator_default(), SIZE_MAX);
  gshdxf_tag_str(&b, 1, "a\nb\r\x01" "c");
  EXPECT_EQ(std::string(b.data, b.len), "  1\na_b__c\n");
  gshdxf_buf_free(&b);
}

TEST(Text, ABufferHoldsToItsLimitAndGivesAnItemBackWhole) {
  Gshdxf_Buf b;
  gshdxf_buf_init(&b, gshscene_allocator_default(), 20);
  gshdxf_buf_append(&b, "0123456789", 10);
  size_t mark = b.len;
  gshdxf_buf_append(&b, "0123456789012", 13);
  EXPECT_EQ(b.failed, GSHDXF_ERR_LIMIT);
  EXPECT_EQ(b.len, 10u) << "nothing of the item that did not fit";
  gshdxf_buf_append(&b, "x", 1);
  EXPECT_EQ(b.len, 10u) << "a failed buffer takes nothing more";
  gshdxf_buf_truncate(&b, mark);
  EXPECT_EQ(b.failed, 0) << "truncating back past the failure clears a limit failure";
  gshdxf_buf_append(&b, "0123456789", 10);
  EXPECT_EQ(b.len, 20u);
  gshdxf_buf_append(&b, "x", 1);
  EXPECT_EQ(b.failed, GSHDXF_ERR_LIMIT);
  gshdxf_buf_free(&b);
}

TEST(Text, AnInfiniteCoordinateFailsTheItem) {
  Gshdxf_Buf b;
  gshdxf_buf_init(&b, gshscene_allocator_default(), SIZE_MAX);
  gshdxf_tag_real(&b, 10, HUGE_VAL);
  EXPECT_NE(b.failed, 0);
  gshdxf_buf_free(&b);
}

TEST(Text, TheFnvIsFnv1a64) {
  EXPECT_EQ(gshdxf_fnv(0xcbf29ce484222325ull, "", 0), 0xcbf29ce484222325ull);
  EXPECT_EQ(gshdxf_fnv(0xcbf29ce484222325ull, "a", 1), 0xaf63dc4c8601ec8cull);
  EXPECT_EQ(gshdxf_fnv(0xcbf29ce484222325ull, "foobar", 6), 0x85944171f73967e8ull);
}

TEST(Text, AciIsOnlyTheIndicesEveryReaderDrawsAlike) {
  EXPECT_EQ(gshdxf_aci_exact(255, 0, 0), 1u);
  EXPECT_EQ(gshdxf_aci_exact(255, 255, 0), 2u);
  EXPECT_EQ(gshdxf_aci_exact(0, 255, 0), 3u);
  EXPECT_EQ(gshdxf_aci_exact(0, 255, 255), 4u);
  EXPECT_EQ(gshdxf_aci_exact(0, 0, 255), 5u);
  EXPECT_EQ(gshdxf_aci_exact(255, 0, 255), 6u);
  EXPECT_EQ(gshdxf_aci_exact(0x80, 0x80, 0x80), 8u);
  EXPECT_EQ(gshdxf_aci_exact(0xC0, 0xC0, 0xC0), 9u);
  // 7 is black or white by the reader's background, and index 10 and up are the reader's palette: true color.
  EXPECT_EQ(gshdxf_aci_exact(0, 0, 0), 0u);
  EXPECT_EQ(gshdxf_aci_exact(0xA5, 0, 0), 0u) << "ACI 12 is 165,0,0 in one palette and 204,0,0 in another";
  EXPECT_EQ(gshdxf_aci_exact(255, 0, 0), 1u) << "ACI 10 is the same red, and 1 is the index a person means";
  EXPECT_EQ(gshdxf_aci_exact(0x00, 0xFF, 0x7F), 110u) << "a full-saturation hue every reader draws alike";
  EXPECT_EQ(gshdxf_aci_exact(1, 2, 3), 0u);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
