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
 * @file namespace.h
 *
 * Maps every public name of this library into its version namespace.
 *
 * Kept in one file rather than beside each declaration: a type rename has to
 * be in effect before any struct tag that uses the name, and an internal
 * header may define such a tag without including the public header that
 * declares the typedef.
 *
 * `make check-symbols` fails if an exported symbol is missing from this list.
 *
 *
 * The token is the version's own, so two versions of this library can live in one process.
 */

#ifndef GHOTI_IO_GSHDXF_NAMESPACE_H
#define GHOTI_IO_GSHDXF_NAMESPACE_H

#include <ghoti.io/shape-dxf/libver.h>

/// @cond HIDDEN_SYMBOLS

/* Public functions. */
#define GSHDXF_Result GHOTIIO_SHAPE_DXF(GSHDXF_Result)
#define GSHDXF_Config GHOTIIO_SHAPE_DXF(GSHDXF_Config)
#define GSHDXF_Color_Mode GHOTIIO_SHAPE_DXF(GSHDXF_Color_Mode)
#define gshdxf_config_default GHOTIIO_SHAPE_DXF(gshdxf_config_default)
#define gshdxf_sink_create GHOTIIO_SHAPE_DXF(gshdxf_sink_create)
#define gshdxf_sink_output_hash GHOTIIO_SHAPE_DXF(gshdxf_sink_output_hash)
#define gshdxf_aci_exact GHOTIIO_SHAPE_DXF(gshdxf_aci_exact)
#define gshdxf_result_string GHOTIIO_SHAPE_DXF(gshdxf_result_string)
#define gshdxf_version_number GHOTIIO_SHAPE_DXF(gshdxf_version_number)
#define gshdxf_version_string GHOTIIO_SHAPE_DXF(gshdxf_version_string)

/// @endcond

#endif // GHOTI_IO_GSHDXF_NAMESPACE_H
