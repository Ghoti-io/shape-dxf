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
 * @file core.h
 *
 * The result codes and the version this build reports.
 */

#ifndef GHOTI_IO_GSHDXF_CORE_H
#define GHOTI_IO_GSHDXF_CORE_H

#include <ghoti.io/shape-dxf/macros.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Result of an operation.
 *
 * Zero is success.  This is the suite's fixed vocabulary followed by
 * ::GSHDXF_ERR_REFUSED and ::GSHDXF_ERR_CANCELLED, which the sink contract adds (shape-scene's sink.h, S6 and S7),
 * in the same order as shape-scene's enumeration.  A render through the sink returns shape-scene's result.
 * ::GSHDXF_RESULT_COUNT closes the enum so that a test can check the string table is complete.
 */
typedef enum {
  GSHDXF_OK = 0,          ///< The operation succeeded.
  GSHDXF_ERR_IO,          ///< A write to a caller's stream failed.
  GSHDXF_ERR_FORMAT,      ///< Not returned by this library.
  GSHDXF_ERR_UNSUPPORTED, ///< A target or a configuration this sink does not write.
  GSHDXF_ERR_LIMIT,       ///< A stated cap was exceeded; nothing was truncated.
  GSHDXF_ERR_CORRUPT,     ///< Not returned by this library.
  GSHDXF_ERR_OOM,         ///< The allocator returned NULL.
  GSHDXF_ERR_INVALID,     ///< A caller-supplied argument is wrong.
  GSHDXF_ERR_INTERNAL,    ///< The library's own invariant failed.
  GSHDXF_ERR_REFUSED,     ///< An effect was refused under strict mode (sink.h, S6).
  GSHDXF_ERR_CANCELLED,   ///< The render's cancel token was set (sink.h, S7).
  GSHDXF_RESULT_COUNT
} GSHDXF_Result;

/** @brief Static description of a result code; "unknown result" for a value outside the enum. */
GSHDXF_API const char * gshdxf_result_string(GSHDXF_Result result);

/** @brief This build's version as a string, e.g. "0.0.0" or "0.0.0-dev". */
GSHDXF_API const char * gshdxf_version_string(void);

/** @brief This build's version, packed one byte per component (GSHDXF_MAKE_VERSION). */
GSHDXF_API unsigned gshdxf_version_number(void);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GSHDXF_CORE_H
