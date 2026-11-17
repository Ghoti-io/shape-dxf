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
 * @file sink.h
 *
 * The DXF writer sink: a ::GSHSCENE_Sink for a `STREAM` target that writes an ASCII DXF document (R2000, AutoCAD
 * release 15, and later readers) from a closed list.
 *
 * ### What it is
 *
 * A writer sink of shape-scene's sink contract (sink.h, S1 to S24): it takes the list's geometry in model space with
 * its curves intact (S16), composes the maps itself and writes entities, not pixels.  What a DXF file can say it says
 * exactly; what it cannot say is declined, through the caps where the planning pass can decide it and through the
 * report where only the sink can (S6): **nothing is approximated silently, and nothing is drawn as another thing**.
 * documentation/design.md has the whole account: what is native, what is expanded, what is refused and why.
 *
 * ### The target
 *
 * A `STREAM` target whose `surface` is a ::GSHSCENE_Writer and whose unit is stated (S4).  The target's map is model
 * to target units with y down (AD-6); DXF is y up, so the sink flips y itself and no caller ever does (S4).
 * `$INSUNITS` is 1 for inches and 4 for millimetres; a pixel or point target is written unitless (0): DXF has no such
 * unit, and the sink never rescales behind the caller's map.  A raster or GPU target is ::GSHSCENE_ERR_UNSUPPORTED.
 *
 * ### Output
 *
 * Deterministic (S12): the bytes depend on the list, the target and the request only.  The document is built in memory
 * and written in a few calls at the end of the render, a prefix of paint order if the render is cancelled or stopped by
 * strict, always a complete, valid document.  Handles are assigned in file order, numbers are written as the shortest
 * decimal that reads back as the same double, in the C locale's spelling whatever the process's locale is.
 */

#ifndef GHOTI_IO_GSHDXF_SINK_H
#define GHOTI_IO_GSHDXF_SINK_H

#include <ghoti.io/shape-dxf/core.h>
#include <ghoti.io/shape-dxf/macros.h>

#include <ghoti.io/shape-scene/allocator.h>
#include <ghoti.io/shape-scene/core.h>
#include <ghoti.io/shape-scene/sink.h>

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief How a solid color is written.  The values are pinned. */
typedef enum GSHDXF_Color_Mode {
  /** The color's ACI index (group 62) when it is exactly one of the indices every reader draws alike, and true color (group 420) otherwise. */
  GSHDXF_COLOR_ACI_WHEN_EXACT = 0,
  /** Always true color (group 420); never an index. */
  GSHDXF_COLOR_TRUE = 1,
  GSHDXF_COLOR_MODE_COUNT ///< Closes the enum.
} GSHDXF_Color_Mode;

/** @brief The sink's configuration.  Start from ::gshdxf_config_default. */
typedef struct GSHDXF_Config {
  uint32_t color_mode;   ///< A ::GSHDXF_Color_Mode.
  /**
   * The most bytes the entities of one render may take; 0 is the default (::GSHDXF_DEFAULT_MAX_BYTES).  An item that would
   * pass it is refused while drawing (`RESOURCE_LIMIT`, S6), whole: nothing of it is written.
   */
  size_t max_bytes;
  /**
   * The tolerance, in target units, of the one place geometry must be flattened to leave as an entity: an expanded
   * stroke outline's curves (shape-geometry's stroke expansion).  0 is the default (::GSHDXF_DEFAULT_TOLERANCE).
   */
  double tolerance;
  uint8_t _reserved[16]; ///< Zero.
} GSHDXF_Config;

/** The default of ::GSHDXF_Config.max_bytes: 1 GiB. */
#define GSHDXF_DEFAULT_MAX_BYTES ((size_t)1 << 30)
/** The default of ::GSHDXF_Config.tolerance, in target units. */
#define GSHDXF_DEFAULT_TOLERANCE 0.0009765625

/** @brief Fill @p config with the defaults.  NULL is ignored. */
GSHDXF_API void gshdxf_config_default(GSHDXF_Config * config);

/**
 * @brief Make a DXF writer sink (S2).
 *
 * @param alloc The allocator, or NULL for the default; copied.
 * @param limits Only `max_jobs` is read (0 is its default); NULL for the defaults.
 * @param config The configuration, or NULL for the defaults; copied.
 * @param out The sink; written only on success.  Destroy it with ::gshscene_sink_destroy.
 * @return ::GSHDXF_OK; ::GSHDXF_ERR_INVALID (NULL @p out, a field out of range, a nonzero reserved byte);
 *   ::GSHDXF_ERR_OOM.
 */
GSHDXF_API GSHDXF_Result gshdxf_sink_create(const GSHSCENE_Allocator * alloc, const GSHSCENE_Limits * limits,
    const GSHDXF_Config * config, GSHSCENE_Sink ** out);

/**
 * @brief The 16-hex-digit FNV-1a 64 hash of the bytes the job wrote, for a determinism golden (S12).
 *
 * @param job A completed job of a DXF sink.
 * @param out The hash; written only on success.
 * @return ::GSHDXF_OK; ::GSHDXF_ERR_INVALID (NULL, a job that is not done or is not a DXF sink's).
 */
GSHDXF_API GSHDXF_Result gshdxf_sink_output_hash(const GSHSCENE_Job * job, uint64_t * out);

/**
 * @brief The ACI index whose color every reader draws as exactly (@p r, @p g, @p b), or 0 when there is none.
 *
 * Only the 33 indices on which two independent readers draw the same color (documentation/design.md); the others are the
 * reader's own palette, so a color is written as true color instead.  Index 7 is black or white by background and is never given.
 */
GSHDXF_API unsigned gshdxf_aci_exact(uint8_t r, uint8_t g, uint8_t b);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GSHDXF_SINK_H
