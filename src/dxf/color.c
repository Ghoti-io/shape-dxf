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
 * A paint's color as a DXF file states it: sRGB, 8 bits a channel, with an alpha for the entity's transparency.
 *
 * A DXF color is an sRGB triple whatever the target's blend space is, so a color in another space (its own, or the
 * target's when it states none) is converted: decoded to linear light, moved between gamuts through XYZ and encoded as
 * sRGB, then clamped to [0, 1] and rounded to a byte.  A color the sRGB gamut cannot reach is clamped, which is the one
 * place a color is not exact (a gamut limit of the format, not a choice); `design.md` says so.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "internal.h"

#include <ghoti.io/color/color.h>
#include <ghoti.io/color/math.h>
#include <ghoti.io/math/math.h>

#include <string.h>

#define SRGB_DECODE_KNEE 0.04045
#define SRGB_ENCODE_KNEE 0.0031308
#define SRGB_SLOPE 12.92
#define SRGB_OFFSET 0.055
#define SRGB_SCALE 1.055
#define SRGB_EXPONENT 2.4

static double signed_pow(double x, double e) {
  if (x == 0.0) {
    return 0.0;
  }
  return x < 0.0 ? -gmath_pow(-x, e) : gmath_pow(x, e);
}

static double decode(const GSHSCENE_Color_Space * s, double x) {
  switch (s->transfer) {
    case GCOL_TRANSFER_SRGB:
      return x <= SRGB_DECODE_KNEE ? x / SRGB_SLOPE : gmath_pow((x + SRGB_OFFSET) / SRGB_SCALE, SRGB_EXPONENT);
    case GCOL_TRANSFER_GAMMA:
      return signed_pow(x, s->gamma);
    default:
      return x;
  }
}

static double encode_srgb(double y) {
  return y <= SRGB_ENCODE_KNEE ? y * SRGB_SLOPE : SRGB_SCALE * gmath_pow(y, 1.0 / SRGB_EXPONENT) - SRGB_OFFSET;
}

static int rgb_to_xyz(GCOL_Primaries primaries, double m[9]) {
  GCOL_Gamut g;
  return gcol_gamut_named(primaries, &g) && gcol_gamut_to_xyz(&g, m) == GCOL_OK;
}

static int xyz_to_rgb(GCOL_Primaries primaries, double m[9]) {
  GCOL_Gamut g;
  return gcol_gamut_named(primaries, &g) && gcol_xyz_to_gamut(&g, m) == GCOL_OK;
}

static uint8_t byte_of(double v) {
  if (!(v > 0.0)) {
    return 0;
  }
  if (v >= 1.0) {
    return 255;
  }
  return (uint8_t)(v * 255.0 + 0.5);
}

static GSHSCENE_Result to_srgb(const GSHSCENE_Color_Space * from, const double in[3], double out[3]) {
  double lin[3];
  for (int i = 0; i < 3; i++) {
    lin[i] = decode(from, in[i]);
  }
  if (from->primaries != GCOL_PRIMARIES_SRGB) {
    double a[9];
    double b[9];
    if (!rgb_to_xyz(from->primaries, a) || !xyz_to_rgb(GCOL_PRIMARIES_SRGB, b)) {
      return GSHSCENE_ERR_UNSUPPORTED;
    }
    double xyz[3];
    for (int r = 0; r < 3; r++) {
      xyz[r] = a[3 * r] * lin[0] + a[3 * r + 1] * lin[1] + a[3 * r + 2] * lin[2];
    }
    for (int r = 0; r < 3; r++) {
      lin[r] = b[3 * r] * xyz[0] + b[3 * r + 1] * xyz[1] + b[3 * r + 2] * xyz[2];
    }
  }
  for (int i = 0; i < 3; i++) {
    out[i] = encode_srgb(lin[i]);
  }
  return GSHSCENE_OK;
}

GSHSCENE_Result gshdxf_color_resolve(const GSHSCENE_Paint * paint, const GSHSCENE_List * list,
    const GSHSCENE_Color_Space * target_space, double opacity, uint32_t color_mode, Gshdxf_Color * out) {
  GSHSCENE_Color fg;
  GSHSCENE_Color c;
  if (gshscene_list_foreground(list, &fg) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INVALID;
  }
  GSHSCENE_Result r = gshscene_paint_resolve(paint, &fg, gshscene_list_palette(list), &c);
  if (r != GSHSCENE_OK) {
    return r;
  }
  const GSHSCENE_Color_Space * space = gshscene_color_space_is_target(&c.space) ? target_space : &c.space;
  double rgb[3];
  r = to_srgb(space, c.rgba, rgb);
  if (r != GSHSCENE_OK) {
    return r;
  }
  out->r = byte_of(rgb[0]);
  out->g = byte_of(rgb[1]);
  out->b = byte_of(rgb[2]);
  out->alpha = byte_of(c.rgba[3] * opacity);
  out->aci = color_mode == GSHDXF_COLOR_ACI_WHEN_EXACT ? gshdxf_aci_exact(out->r, out->g, out->b) : 0;
  return GSHSCENE_OK;
}
