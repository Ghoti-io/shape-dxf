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
 * @file internal.h
 *
 * The writer's private declarations: the growing text buffer, the tag and number spelling, the handles and the
 * document's skeleton.  Never installed.
 */

#ifndef GHOTI_IO_GSHDXF_INTERNAL_H
#define GHOTI_IO_GSHDXF_INTERNAL_H

#include <ghoti.io/shape-dxf/macros.h>

#include <ghoti.io/shape-dxf/core.h>
#include <ghoti.io/shape-dxf/sink.h>

#include <ghoti.io/shape-geometry/map.h>
#include <ghoti.io/shape-scene/sink.h>

#include <stddef.h>
#include <stdint.h>

/* --- text -------------------------------------------------------------------------------- */

/** A growing buffer of text.  An allocation failure or the limit sets `failed` and later appends do nothing. */
typedef struct Gshdxf_Buf {
  const GSHSCENE_Allocator * alloc;
  char * data;
  size_t len;
  size_t cap;
  size_t limit;  ///< The most bytes it may hold (SIZE_MAX for none).
  int failed;    ///< 0, or the GSHDXF_Result of the failure (OOM or LIMIT).
} Gshdxf_Buf;

void gshdxf_buf_init(Gshdxf_Buf * buf, const GSHSCENE_Allocator * alloc, size_t limit);
void gshdxf_buf_free(Gshdxf_Buf * buf);
void gshdxf_buf_append(Gshdxf_Buf * buf, const char * text, size_t count);
/** Cut back to @p len bytes (a mark taken earlier) and clear a limit failure: an item that did not fit leaves nothing. */
void gshdxf_buf_truncate(Gshdxf_Buf * buf, size_t len);

/** The longest spelling ::gshdxf_fmt_real makes. */
#define GSHDXF_REAL_MAX 352

/**
 * The shortest decimal that reads back as exactly @p v, in positional notation (never an exponent), always with a
 * decimal point, in the C locale's spelling whatever the process's locale is; `-0` is `0.0`.
 *
 * @return The length, or 0 when @p v is not finite (nothing is written).
 */
size_t gshdxf_fmt_real(char out[GSHDXF_REAL_MAX], double v);

/** A tag: the group code, then its value, each on its own line. */
void gshdxf_tag_int(Gshdxf_Buf * buf, int code, long long value);
void gshdxf_tag_real(Gshdxf_Buf * buf, int code, double value);
/** A string value, made valid: a control character or a line break becomes `_` (a value cannot span lines), and a character past 126 is `\U+XXXX`. */
void gshdxf_tag_str(Gshdxf_Buf * buf, int code, const char * value);
/** A handle: upper-case hexadecimal, no prefix. */
void gshdxf_tag_hex(Gshdxf_Buf * buf, int code, uint64_t value);
/** `0 NAME`. */
void gshdxf_tag_begin(Gshdxf_Buf * buf, const char * name);

/* --- the document ------------------------------------------------------------------------ */

/** The fixed handles of the skeleton (all below GSHDXF_H_FIRST_ENTITY). */
enum {
  GSHDXF_H_BLOCK_RECORD_TABLE = 0x1,
  GSHDXF_H_LAYER_TABLE = 0x2,
  GSHDXF_H_LTYPE_TABLE = 0x3,
  GSHDXF_H_STYLE_TABLE = 0x4,
  GSHDXF_H_VIEW_TABLE = 0x5,
  GSHDXF_H_UCS_TABLE = 0x6,
  GSHDXF_H_APPID_TABLE = 0x7,
  GSHDXF_H_DIMSTYLE_TABLE = 0x8,
  GSHDXF_H_VPORT_TABLE = 0x9,
  GSHDXF_H_VPORT_ACTIVE = 0x10,
  GSHDXF_H_LTYPE_BYBLOCK = 0x11,
  GSHDXF_H_LTYPE_BYLAYER = 0x12,
  GSHDXF_H_LTYPE_CONTINUOUS = 0x13,
  GSHDXF_H_STYLE_STANDARD = 0x14,
  GSHDXF_H_APPID_ACAD = 0x15,
  GSHDXF_H_DIMSTYLE_STANDARD = 0x16,
  GSHDXF_H_BLOCK_RECORD_MODEL = 0x17,
  GSHDXF_H_BLOCK_RECORD_PAPER = 0x18,
  GSHDXF_H_BLOCK_MODEL = 0x19,
  GSHDXF_H_ENDBLK_MODEL = 0x1A,
  GSHDXF_H_BLOCK_PAPER = 0x1B,
  GSHDXF_H_ENDBLK_PAPER = 0x1C,
  GSHDXF_H_DICT_ROOT = 0x1D,
  GSHDXF_H_DICT_GROUP = 0x1E,
  GSHDXF_H_LAYER_ZERO = 0x1F,
  GSHDXF_H_FIRST_ENTITY = 0x100
};

/** What the document needs to know beyond its entities. */
typedef struct Gshdxf_Doc {
  uint32_t unit;            ///< A GSHSCENE_Unit: $INSUNITS and $MEASUREMENT.
  int32_t * layers;         ///< The item layers used, ascending, without 0 (written as "L<n>").
  size_t layer_count;
  int extents_empty;        ///< No entity: $EXTMIN and $EXTMAX stay at DXF's "none" values.
  double min[2];            ///< The extents of what was written, DXF space.
  double max[2];
  uint64_t next_handle;     ///< The first handle no entity used.
} Gshdxf_Doc;

/** The layer name of an item layer: "0" for 0, "L<n>" otherwise.  @p out holds at least 16 bytes. */
void gshdxf_layer_name(char out[16], int32_t layer);

/** Write the document: header, tables, blocks, @p entities, objects and EOF, through @p writer.  The result is GSHSCENE_OK or GSHSCENE_ERR_IO / OOM. */
GSHSCENE_Result gshdxf_doc_write(const Gshdxf_Doc * doc, const Gshdxf_Buf * entities, const GSHSCENE_Allocator * alloc,
    const GSHSCENE_Writer * writer, uint64_t * hash);

/** FNV-1a 64 of @p bytes continued from @p hash (start from 0xcbf29ce484222325). */
uint64_t gshdxf_fnv(uint64_t hash, const void * bytes, size_t count);

#endif // GHOTI_IO_GSHDXF_INTERNAL_H
