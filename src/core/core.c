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
 * The result strings and the version this build reports.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include <ghoti.io/shape-dxf/core.h>
#include <ghoti.io/shape-dxf/libver.h>

const char * gshdxf_result_string(GSHDXF_Result result) {
  switch (result) {
  case GSHDXF_OK:
    return "ok";
  case GSHDXF_ERR_IO:
    return "input/output error";
  case GSHDXF_ERR_FORMAT:
    return "not a format handled here";
  case GSHDXF_ERR_UNSUPPORTED:
    return "feature not supported";
  case GSHDXF_ERR_LIMIT:
    return "a limit was exceeded";
  case GSHDXF_ERR_CORRUPT:
    return "corrupt data";
  case GSHDXF_ERR_OOM:
    return "out of memory";
  case GSHDXF_ERR_INVALID:
    return "invalid argument";
  case GSHDXF_ERR_INTERNAL:
    return "internal error";
  case GSHDXF_ERR_REFUSED:
    return "refused";
  case GSHDXF_ERR_CANCELLED:
    return "cancelled";
  case GSHDXF_RESULT_COUNT:
    break;
  }
  return "unknown result";
}

const char * gshdxf_version_string(void) {
  return GSHDXF_VERSION_STRING;
}

unsigned gshdxf_version_number(void) {
  return GSHDXF_VERSION_NUMBER;
}
