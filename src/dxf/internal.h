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

/** One element of a complex linetype, in DXF units: a dash, a space or a dot, or a text along the line. */
typedef struct Gshdxf_Part {
  int text;               ///< 1: a text element; 0: a length.
  double length;          ///< A length: positive a dash, negative a space, 0 a dot; 0 for a text.
  const char * string;    ///< A text's string (UTF-8, borrowed from the linetype resource).
  size_t style;           ///< A text's style: an index in the document's text styles, SIZE_MAX for "Standard".
  int absolute;           ///< The rotation is relative to the x axis, not to the line.
  double scale, rotation, x, y; ///< Group 46, 50, 44 and 45 as the file states them.
} Gshdxf_Part;

/**
 * A linetype the entities name, named by its content.  Simple: a dash pattern in DXF units (positive a dash, negative a space),
 * "D" and the key in 16 hex digits.  Complex (`parts`): a linetype resource's elements, named by the resource, with text.
 */
typedef struct Gshdxf_Pattern {
  uint64_t key;      ///< FNV-1a 64 of the elements' bits (and, for a complex one, its strings).
  double * elements;
  size_t count;
  Gshdxf_Part * parts;     ///< NULL for a simple pattern.
  size_t part_count;
  const char * description; ///< A complex pattern's description (borrowed), or NULL.
  char name[272];
} Gshdxf_Pattern;

/** What the document needs to know beyond its entities. */
typedef struct Gshdxf_Doc {
  uint32_t unit;            ///< A GSHSCENE_Unit: $INSUNITS and $MEASUREMENT.
  int32_t * layers;         ///< The item layers used, ascending, without 0 (written as "L<n>").
  size_t layer_count;
  const Gshdxf_Pattern * patterns; ///< The linetypes the entities name, in order of first use.
  size_t pattern_count;
  const char * const * styles; ///< The text styles the linetypes name (besides "Standard"), in order of first use.
  size_t style_count;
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

/* --- a render -------------------------------------------------------------------------------- */

typedef struct Gshdxf_Sink {
  GSHSCENE_Allocator alloc;
  GSHDXF_Config config;
  GSHSCENE_Sink * sink;
} Gshdxf_Sink;

/** One render: the walk's state and the document being built. */
typedef struct Gshdxf_Run {
  Gshdxf_Sink * sink;
  GSHSCENE_Job * job;
  GSHSCENE_Expansion walk;
  void * walk_memory;
  GSHGEOM_Map * maps;     ///< The instances' maps, root to leaf, then the item's: `walk.capacity + 1`.
  Gshdxf_Buf body;        ///< The ENTITIES section's records.
  uint64_t next_handle;
  int32_t * layers;       ///< The item layers used, ascending, without 0 (written as "L<n>").
  size_t layer_count;
  size_t layer_capacity;
  Gshdxf_Pattern * patterns;
  size_t pattern_count;
  size_t pattern_capacity;
  const char ** styles;   ///< The text styles the complex linetypes name, besides "Standard", in order of first use (borrowed).
  size_t style_count;
  size_t style_capacity;
  int extents_empty;
  double min[2];
  double max[2];
  /* What a refusal skips (S6): a refused push its whole block, a refused instance its picture. */
  size_t skip_level;
  size_t skip_depth;
  int skip_instance;
  size_t * stop;          ///< The chain a strict stop names.
  size_t stop_count;
  size_t processed;
  size_t done;
  size_t groups_open;
  GSHGEOM_Map target_map; ///< The target's map followed by the y flip: model space to DXF space.
  double opacity;         ///< The product of the opacities of the groups in force, each of which holds one solid leaf and so folds into it.
  size_t opacity_cap;
  double * opacity_stack; ///< `opacity` before each open group's push, so a pop restores it exactly.
} Gshdxf_Run;

/** Take the next entity handle. */
uint64_t gshdxf_run_handle(Gshdxf_Run * run);
/** Note that an item is on @p layer (it gets a layer record).  ::GSHSCENE_ERR_OOM on failure. */
GSHSCENE_Result gshdxf_run_layer(Gshdxf_Run * run, int32_t layer);
/**
 * The linetype of @p elements (DXF units, alternately dash and space, the first a dash or a space as the phase makes it):
 * registered once by content.  @p name receives its name.  ::GSHSCENE_ERR_OOM on failure.
 */
GSHSCENE_Result gshdxf_run_pattern(Gshdxf_Run * run, const double * elements, size_t count, const char ** name);
/**
 * A complex linetype: @p parts (@p count of them, whose text `style` fields hold *no* index yet: @p style_names gives each part's
 * style name) registered once by content; the strings stay borrowed.  The name is the resource's, made safe and unique.
 */
GSHSCENE_Result gshdxf_run_complex_pattern(Gshdxf_Run * run, const char * name, const char * description,
    const Gshdxf_Part * parts, const char * const * style_names, size_t count, const char ** out_name);
/** Free what a pattern owns. */
void gshdxf_run_pattern_free(const GSHSCENE_Allocator * a, Gshdxf_Pattern * p);
/** Drop the text styles registered after the first @p mark. */
void gshdxf_run_style_truncate(Gshdxf_Run * run, size_t mark);
/** Drop the linetypes registered after the first @p mark: a stroke that is not written leaves none behind. */
void gshdxf_run_pattern_truncate(Gshdxf_Run * run, size_t mark);
/** Whether the stroke style @p style names a linetype that carries text or shapes (which no expansion can draw). */
int gshdxf_style_complex(const GSHSCENE_Resource * style);
/** Grow the extents by a point of DXF space. */
void gshdxf_run_extend(Gshdxf_Run * run, double x, double y);

/* --- color ------------------------------------------------------------------------------------ */

/** A color as the file states it. */
typedef struct Gshdxf_Color {
  uint8_t r, g, b;
  uint8_t alpha;      ///< 0 to 255; 255 is opaque and writes no transparency.
  unsigned aci;       ///< The ACI index to write (1 to 255), or 0 for true color.
} Gshdxf_Color;

/**
 * The color of @p paint (solid, foreground or palette) against @p list's foreground and palette, in sRGB, with @p opacity
 * (a group's, in [0, 1]) multiplying its alpha.
 * @return ::GSHSCENE_OK; ::GSHSCENE_ERR_REFUSED (a palette entry that is missing); ::GSHSCENE_ERR_INVALID.
 */
GSHSCENE_Result gshdxf_color_resolve(const GSHSCENE_Paint * paint, const GSHSCENE_List * list,
    const GSHSCENE_Color_Space * target_space, double opacity, uint32_t color_mode, Gshdxf_Color * out);

/* --- entities --------------------------------------------------------------------------------- */

/** The tags every entity starts with, through its color and transparency. */
void gshdxf_ent_common(Gshdxf_Run * run, const char * type, int32_t layer, const Gshdxf_Color * color, const char * linetype);

/** One line of a hatch's pattern, in DXF space (group 53 to 49): its angle, base point, offsets and dash elements. */
typedef struct Gshdxf_Pattern_Line {
  double angle_deg;
  double base_x, base_y;
  double offset_x, offset_y;
  size_t count;
  double * dashes;
} Gshdxf_Pattern_Line;

/** What a hatch fill adds to a solid one: the pattern's lines, the nesting style (group 75) and the pen's lineweight (group 370, in 1/100 mm; 0 for none). */
typedef struct Gshdxf_Hatch_Def {
  Gshdxf_Pattern_Line * lines;
  size_t count;
  int style;
  int lineweight;
} Gshdxf_Hatch_Def;

/** One vertex of a polyline. */
typedef struct Gshdxf_Vertex {
  double x, y;
  double start_width;  ///< Used when the polyline has per-vertex widths.
  double end_width;
  double bulge;
} Gshdxf_Vertex;

/**
 * Write an LWPOLYLINE.  With @p per_vertex_widths the vertices' widths are written (groups 40 and 41); else @p const_width is
 * (group 43) when it is not 0.  A @p linetype names the entity's dash pattern (group 6) and sets PLINEGEN, so that the
 * pattern runs on through the vertices instead of starting again at each.
 */
void gshdxf_ent_lwpolyline(Gshdxf_Run * run, int32_t layer, const Gshdxf_Color * color, const Gshdxf_Vertex * v,
    size_t count, int closed, int per_vertex_widths, double const_width, const char * linetype);

/* --- strokes ---------------------------------------------------------------------------------- */

/** What ::gshdxf_stroke_native decided. */
typedef enum Gshdxf_Native {
  GSHDXF_NATIVE_DRAWN = 0,    ///< Written as polylines.
  GSHDXF_NATIVE_IMPOSSIBLE = 1 ///< Not expressible as a polyline exactly: nothing was written.
} Gshdxf_Native;

/**
 * The corner rule of a native stroke (design.md): a vertex between two lines is written as a polyline corner only when
 * its miter ratio is within the style's limit and within this one, `1 / sin(22.5 degrees)`.
 */
#define GSHDXF_NATIVE_MITER_RATIO_MAX 2.6131259297527532

/**
 * Write a stroke as LWPOLYLINEs when a DXF polyline states it exactly: a centerline of lines and circular arcs, a miter join
 * within the limits above, butt caps, a width (a constant or a profile of line segments without jumps or zeros) in a
 * similarity's scale; tangent joins at arcs.
 *
 * @param composed The composed map to DXF space (a similarity, which the caps' feature test has established).
 * @return ::GSHSCENE_OK with @p native set; ::GSHSCENE_ERR_OOM; ::GSHSCENE_ERR_LIMIT (a coordinate that is not a finite number).
 */
GSHSCENE_Result gshdxf_stroke_native(Gshdxf_Run * run, const GSHSCENE_Item * item, const GSHGEOM_Map * composed,
    const Gshdxf_Color * color, Gshdxf_Native * native);

/** What ::gshdxf_stroke_expand decided. */
typedef enum Gshdxf_Expand {
  GSHDXF_EXPAND_DRAWN = 0,  ///< Written (or the stroke covers nothing).
  GSHDXF_EXPAND_REGION = 1, ///< Not a region a HATCH states exactly: refused, `REGION`.
  GSHDXF_EXPAND_LIMIT = 2   ///< A limit of the expansion, the lattice or the byte limit: refused, `RESOURCE_LIMIT`.
} Gshdxf_Expand;

/** Write @p item's stroke as its exact expansion (expand.c); nothing is written unless the verdict is ::GSHDXF_EXPAND_DRAWN. */
GSHSCENE_Result gshdxf_stroke_expand(Gshdxf_Run * run, const GSHSCENE_Item * item, const GSHGEOM_Map * composed,
    const Gshdxf_Color * color, Gshdxf_Expand * verdict);

#endif // GHOTI_IO_GSHDXF_INTERNAL_H
