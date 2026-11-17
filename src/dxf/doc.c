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
 * The document around the entities: HEADER, TABLES, BLOCKS, ENTITIES, OBJECTS and EOF of an R2000 (AC1015) file.
 *
 * The skeleton is what the format asks of a reader that checks the file's structure: every table has its own handle
 * and every record points back to it (group 330), the model-space and paper-space block records and their blocks
 * exist, and the OBJECTS section has the root dictionary.  Handles under ::GSHDXF_H_FIRST_ENTITY are the skeleton's;
 * the entities have the ones above it, and the records of the layers (known only when the walk is over) follow the
 * last of them.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void gshdxf_layer_name(char out[16], int32_t layer) {
  if (layer == 0) {
    memcpy(out, "0", 2);
  } else {
    snprintf(out, 16, "L%d", (int)layer);
  }
}

static int unit_code(uint32_t unit) {
  switch (unit) {
    case GSHSCENE_UNIT_INCH:
      return 1;
    case GSHSCENE_UNIT_MILLIMETER:
      return 4;
    default:
      return 0; /* pixels and points: unitless, DXF has no such unit */
  }
}

static void point3(Gshdxf_Buf * b, int base, double x, double y) {
  gshdxf_tag_real(b, base, x);
  gshdxf_tag_real(b, base + 10, y);
  gshdxf_tag_real(b, base + 20, 0.0);
}

static void header(Gshdxf_Buf * b, const Gshdxf_Doc * doc) {
  gshdxf_tag_begin(b, "SECTION");
  gshdxf_tag_str(b, 2, "HEADER");
  gshdxf_tag_str(b, 9, "$ACADVER");
  gshdxf_tag_str(b, 1, "AC1015");
  gshdxf_tag_str(b, 9, "$DWGCODEPAGE");
  gshdxf_tag_str(b, 3, "ANSI_1252");
  gshdxf_tag_str(b, 9, "$INSBASE");
  point3(b, 10, 0.0, 0.0);
  gshdxf_tag_str(b, 9, "$EXTMIN");
  if (doc->extents_empty) {
    point3(b, 10, 1e20, 1e20);
  } else {
    point3(b, 10, doc->min[0], doc->min[1]);
  }
  gshdxf_tag_str(b, 9, "$EXTMAX");
  if (doc->extents_empty) {
    point3(b, 10, -1e20, -1e20);
  } else {
    point3(b, 10, doc->max[0], doc->max[1]);
  }
  gshdxf_tag_str(b, 9, "$LTSCALE");
  gshdxf_tag_real(b, 40, 1.0);
  gshdxf_tag_str(b, 9, "$FILLMODE");
  gshdxf_tag_int(b, 70, 1);
  gshdxf_tag_str(b, 9, "$CLAYER");
  gshdxf_tag_str(b, 8, "0");
  gshdxf_tag_str(b, 9, "$CELTYPE");
  gshdxf_tag_str(b, 6, "ByLayer");
  gshdxf_tag_str(b, 9, "$CECOLOR");
  gshdxf_tag_int(b, 62, 256);
  gshdxf_tag_str(b, 9, "$HANDSEED");
  /* Past every handle in the file: the entities', and the records of the layers and linetypes that follow them. */
  gshdxf_tag_hex(b, 5, doc->next_handle + doc->layer_count + doc->pattern_count + doc->style_count);
  gshdxf_tag_str(b, 9, "$MEASUREMENT");
  gshdxf_tag_int(b, 70, doc->unit == GSHSCENE_UNIT_INCH ? 0 : 1);
  gshdxf_tag_str(b, 9, "$INSUNITS");
  gshdxf_tag_int(b, 70, unit_code(doc->unit));
  gshdxf_tag_begin(b, "ENDSEC");
}

static void table_begin(Gshdxf_Buf * b, const char * name, uint64_t handle, long long count) {
  gshdxf_tag_begin(b, "TABLE");
  gshdxf_tag_str(b, 2, name);
  gshdxf_tag_hex(b, 5, handle);
  gshdxf_tag_int(b, 330, 0);
  gshdxf_tag_str(b, 100, "AcDbSymbolTable");
  gshdxf_tag_int(b, 70, count);
}

static void record_begin(Gshdxf_Buf * b, const char * kind, const char * sub, uint64_t handle, uint64_t owner) {
  gshdxf_tag_begin(b, kind);
  gshdxf_tag_hex(b, 5, handle);
  gshdxf_tag_hex(b, 330, owner);
  gshdxf_tag_str(b, 100, "AcDbSymbolTableRecord");
  gshdxf_tag_str(b, 100, sub);
}

static void ltype_simple(Gshdxf_Buf * b, uint64_t handle, const char * name) {
  record_begin(b, "LTYPE", "AcDbLinetypeTableRecord", handle, GSHDXF_H_LTYPE_TABLE);
  gshdxf_tag_str(b, 2, name);
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_str(b, 3, "");
  gshdxf_tag_int(b, 72, 65);
  gshdxf_tag_int(b, 73, 0);
  gshdxf_tag_real(b, 40, 0.0);
}

static void layer_record(Gshdxf_Buf * b, uint64_t handle, const char * name) {
  record_begin(b, "LAYER", "AcDbLayerTableRecord", handle, GSHDXF_H_LAYER_TABLE);
  gshdxf_tag_str(b, 2, name);
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_int(b, 62, 7);
  gshdxf_tag_str(b, 6, "Continuous");
}

static void tables(Gshdxf_Buf * b, const Gshdxf_Doc * doc) {
  gshdxf_tag_begin(b, "SECTION");
  gshdxf_tag_str(b, 2, "TABLES");

  table_begin(b, "VPORT", GSHDXF_H_VPORT_TABLE, 1);
  record_begin(b, "VPORT", "AcDbViewportTableRecord", GSHDXF_H_VPORT_ACTIVE, GSHDXF_H_VPORT_TABLE);
  gshdxf_tag_str(b, 2, "*Active");
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_real(b, 10, 0.0);
  gshdxf_tag_real(b, 20, 0.0);
  gshdxf_tag_real(b, 11, 1.0);
  gshdxf_tag_real(b, 21, 1.0);
  gshdxf_tag_real(b, 12, doc->extents_empty ? 0.0 : (doc->min[0] + doc->max[0]) / 2);
  gshdxf_tag_real(b, 22, doc->extents_empty ? 0.0 : (doc->min[1] + doc->max[1]) / 2);
  gshdxf_tag_real(b, 40, doc->extents_empty ? 1.0 : (doc->max[1] - doc->min[1] > 0.0 ? doc->max[1] - doc->min[1] : 1.0));
  gshdxf_tag_real(b, 41, 1.0);
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "LTYPE", GSHDXF_H_LTYPE_TABLE, 3 + (long long)doc->pattern_count);
  ltype_simple(b, GSHDXF_H_LTYPE_BYBLOCK, "ByBlock");
  ltype_simple(b, GSHDXF_H_LTYPE_BYLAYER, "ByLayer");
  ltype_simple(b, GSHDXF_H_LTYPE_CONTINUOUS, "Continuous");
  /* The dash patterns the entities name: handles after the layers'. */
  for (size_t i = 0; i < doc->pattern_count; i++) {
    const Gshdxf_Pattern * p = &doc->patterns[i];
    double total = 0.0;
    size_t count = p->parts ? p->part_count : p->count;
    for (size_t k = 0; k < count; k++) {
      double len = p->parts ? p->parts[k].length : p->elements[k];
      total += len < 0.0 ? -len : len;
    }
    record_begin(b, "LTYPE", "AcDbLinetypeTableRecord", doc->next_handle + doc->layer_count + i, GSHDXF_H_LTYPE_TABLE);
    gshdxf_tag_str(b, 2, p->name);
    gshdxf_tag_int(b, 70, 0);
    gshdxf_tag_str(b, 3, p->description ? p->description : "");
    gshdxf_tag_int(b, 72, 65);
    gshdxf_tag_int(b, 73, (long long)count);
    gshdxf_tag_real(b, 40, total);
    for (size_t k = 0; p->parts && k < count; k++) {
      const Gshdxf_Part * e = &p->parts[k];
      gshdxf_tag_real(b, 49, e->text ? 0.0 : e->length);
      if (!e->text) {
        gshdxf_tag_int(b, 74, 0);
        continue;
      }
      gshdxf_tag_int(b, 74, 2 | (e->absolute ? 1 : 0));
      gshdxf_tag_int(b, 75, 0);
      gshdxf_tag_hex(b, 340, e->style == SIZE_MAX ? GSHDXF_H_STYLE_STANDARD
                                                  : doc->next_handle + doc->layer_count + doc->pattern_count + e->style);
      gshdxf_tag_real(b, 46, e->scale);
      gshdxf_tag_real(b, 50, e->rotation);
      gshdxf_tag_real(b, 44, e->x);
      gshdxf_tag_real(b, 45, e->y);
      gshdxf_tag_str(b, 9, e->string);
    }
    for (size_t k = 0; !p->parts && k < p->count; k++) {
      gshdxf_tag_real(b, 49, p->elements[k]);
      gshdxf_tag_int(b, 74, 0);
    }
  }
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "LAYER", GSHDXF_H_LAYER_TABLE, (long long)doc->layer_count + 1);
  layer_record(b, GSHDXF_H_LAYER_ZERO, "0");
  uint64_t handle = doc->next_handle;
  for (size_t i = 0; i < doc->layer_count; i++) {
    char name[16];
    gshdxf_layer_name(name, doc->layers[i]);
    layer_record(b, handle++, name);
  }
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "STYLE", GSHDXF_H_STYLE_TABLE, 1 + (long long)doc->style_count);
  record_begin(b, "STYLE", "AcDbTextStyleTableRecord", GSHDXF_H_STYLE_STANDARD, GSHDXF_H_STYLE_TABLE);
  gshdxf_tag_str(b, 2, "Standard");
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_real(b, 40, 0.0);
  gshdxf_tag_real(b, 41, 1.0);
  gshdxf_tag_real(b, 50, 0.0);
  gshdxf_tag_int(b, 71, 0);
  gshdxf_tag_real(b, 42, 2.5);
  gshdxf_tag_str(b, 3, "txt");
  gshdxf_tag_str(b, 4, "");
  /* The text styles the linetypes' texts name: the same record as Standard's under their own names. */
  for (size_t i = 0; i < doc->style_count; i++) {
    record_begin(b, "STYLE", "AcDbTextStyleTableRecord", doc->next_handle + doc->layer_count + doc->pattern_count + i,
        GSHDXF_H_STYLE_TABLE);
    gshdxf_tag_str(b, 2, doc->styles[i]);
    gshdxf_tag_int(b, 70, 0);
    gshdxf_tag_real(b, 40, 0.0);
    gshdxf_tag_real(b, 41, 1.0);
    gshdxf_tag_real(b, 50, 0.0);
    gshdxf_tag_int(b, 71, 0);
    gshdxf_tag_real(b, 42, 2.5);
    gshdxf_tag_str(b, 3, "txt");
    gshdxf_tag_str(b, 4, "");
  }
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "VIEW", GSHDXF_H_VIEW_TABLE, 0);
  gshdxf_tag_begin(b, "ENDTAB");
  table_begin(b, "UCS", GSHDXF_H_UCS_TABLE, 0);
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "APPID", GSHDXF_H_APPID_TABLE, 1);
  record_begin(b, "APPID", "AcDbRegAppTableRecord", GSHDXF_H_APPID_ACAD, GSHDXF_H_APPID_TABLE);
  gshdxf_tag_str(b, 2, "ACAD");
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "DIMSTYLE", GSHDXF_H_DIMSTYLE_TABLE, 1);
  gshdxf_tag_str(b, 100, "AcDbDimStyleTable");
  gshdxf_tag_begin(b, "DIMSTYLE");
  gshdxf_tag_hex(b, 105, GSHDXF_H_DIMSTYLE_STANDARD);
  gshdxf_tag_hex(b, 330, GSHDXF_H_DIMSTYLE_TABLE);
  gshdxf_tag_str(b, 100, "AcDbSymbolTableRecord");
  gshdxf_tag_str(b, 100, "AcDbDimStyleTableRecord");
  gshdxf_tag_str(b, 2, "Standard");
  gshdxf_tag_int(b, 70, 0);
  gshdxf_tag_begin(b, "ENDTAB");

  table_begin(b, "BLOCK_RECORD", GSHDXF_H_BLOCK_RECORD_TABLE, 2);
  record_begin(b, "BLOCK_RECORD", "AcDbBlockTableRecord", GSHDXF_H_BLOCK_RECORD_MODEL, GSHDXF_H_BLOCK_RECORD_TABLE);
  gshdxf_tag_str(b, 2, "*Model_Space");
  record_begin(b, "BLOCK_RECORD", "AcDbBlockTableRecord", GSHDXF_H_BLOCK_RECORD_PAPER, GSHDXF_H_BLOCK_RECORD_TABLE);
  gshdxf_tag_str(b, 2, "*Paper_Space");
  gshdxf_tag_begin(b, "ENDTAB");

  gshdxf_tag_begin(b, "ENDSEC");
}

static void block(Gshdxf_Buf * b, uint64_t handle, uint64_t end, uint64_t owner, const char * name, int paper) {
  gshdxf_tag_begin(b, "BLOCK");
  gshdxf_tag_hex(b, 5, handle);
  gshdxf_tag_hex(b, 330, owner);
  gshdxf_tag_str(b, 100, "AcDbEntity");
  if (paper) {
    gshdxf_tag_int(b, 67, 1);
  }
  gshdxf_tag_str(b, 8, "0");
  gshdxf_tag_str(b, 100, "AcDbBlockBegin");
  gshdxf_tag_str(b, 2, name);
  gshdxf_tag_int(b, 70, 0);
  point3(b, 10, 0.0, 0.0);
  gshdxf_tag_str(b, 3, name);
  gshdxf_tag_str(b, 1, "");
  gshdxf_tag_begin(b, "ENDBLK");
  gshdxf_tag_hex(b, 5, end);
  gshdxf_tag_hex(b, 330, owner);
  gshdxf_tag_str(b, 100, "AcDbEntity");
  if (paper) {
    gshdxf_tag_int(b, 67, 1);
  }
  gshdxf_tag_str(b, 8, "0");
  gshdxf_tag_str(b, 100, "AcDbBlockEnd");
}

static void blocks(Gshdxf_Buf * b) {
  gshdxf_tag_begin(b, "SECTION");
  gshdxf_tag_str(b, 2, "BLOCKS");
  block(b, GSHDXF_H_BLOCK_MODEL, GSHDXF_H_ENDBLK_MODEL, GSHDXF_H_BLOCK_RECORD_MODEL, "*Model_Space", 0);
  block(b, GSHDXF_H_BLOCK_PAPER, GSHDXF_H_ENDBLK_PAPER, GSHDXF_H_BLOCK_RECORD_PAPER, "*Paper_Space", 1);
  gshdxf_tag_begin(b, "ENDSEC");
}

static void objects(Gshdxf_Buf * b) {
  gshdxf_tag_begin(b, "SECTION");
  gshdxf_tag_str(b, 2, "OBJECTS");
  gshdxf_tag_begin(b, "DICTIONARY");
  gshdxf_tag_hex(b, 5, GSHDXF_H_DICT_ROOT);
  gshdxf_tag_int(b, 330, 0);
  gshdxf_tag_str(b, 100, "AcDbDictionary");
  gshdxf_tag_int(b, 281, 1);
  gshdxf_tag_str(b, 3, "ACAD_GROUP");
  gshdxf_tag_hex(b, 350, GSHDXF_H_DICT_GROUP);
  gshdxf_tag_begin(b, "DICTIONARY");
  gshdxf_tag_hex(b, 5, GSHDXF_H_DICT_GROUP);
  gshdxf_tag_hex(b, 330, GSHDXF_H_DICT_ROOT);
  gshdxf_tag_str(b, 100, "AcDbDictionary");
  gshdxf_tag_int(b, 281, 1);
  gshdxf_tag_begin(b, "ENDSEC");
  gshdxf_tag_begin(b, "EOF");
}

static GSHSCENE_Result put(const GSHSCENE_Writer * writer, const char * data, size_t count, uint64_t * hash) {
  if (count == 0) {
    return GSHSCENE_OK;
  }
  *hash = gshdxf_fnv(*hash, data, count);
  return writer->write(writer->ctx, data, count);
}

GSHSCENE_Result gshdxf_doc_write(const Gshdxf_Doc * doc, const Gshdxf_Buf * entities, const GSHSCENE_Allocator * alloc,
    const GSHSCENE_Writer * writer, uint64_t * hash) {
  Gshdxf_Buf head;
  Gshdxf_Buf tail;
  gshdxf_buf_init(&head, alloc, SIZE_MAX);
  gshdxf_buf_init(&tail, alloc, SIZE_MAX);
  header(&head, doc);
  tables(&head, doc);
  blocks(&head);
  gshdxf_tag_begin(&head, "SECTION");
  gshdxf_tag_str(&head, 2, "ENTITIES");
  gshdxf_tag_begin(&tail, "ENDSEC");
  objects(&tail);
  GSHSCENE_Result result = GSHSCENE_OK;
  if (head.failed || tail.failed) {
    result = GSHSCENE_ERR_OOM;
  } else {
    *hash = 0xcbf29ce484222325ull;
    result = put(writer, head.data, head.len, hash);
    if (result == GSHSCENE_OK) {
      result = put(writer, entities->data, entities->len, hash);
    }
    if (result == GSHSCENE_OK) {
      result = put(writer, tail.data, tail.len, hash);
    }
  }
  gshdxf_buf_free(&head);
  gshdxf_buf_free(&tail);
  return result;
}
