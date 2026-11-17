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
 * The sink: caps, the walk over a closed list's expansion, the refusals only the sink can find, and the end of the
 * render, which writes the document.
 */

#include <ghoti.io/shape-dxf/macros.h>

#include "aci_table.h"
#include "internal.h"

#include "geom.h"
#include "region.h"

#include <ghoti.io/shape-geometry/map.h>
#include <ghoti.io/shape-scene/hatch.h>
#include <ghoti.io/shape-scene/list.h>
#include <ghoti.io/shape-scene/report.h>

#include <stdlib.h>
#include <string.h>

#define NAME "dxf"

/* --- caps ---------------------------------------------------------------------------------- */

static GSHSCENE_Result op_caps(void * impl, const GSHSCENE_Target * target, GSHSCENE_Sink_Caps * out) {
  (void)impl;
  if (target->kind != GSHSCENE_TARGET_STREAM) {
    return GSHSCENE_ERR_UNSUPPORTED;
  }
  memset(out, 0, sizeof *out);
  out->item_kinds = (UINT32_C(1) << GSHSCENE_ITEM_GROUP_PUSH) | (UINT32_C(1) << GSHSCENE_ITEM_GROUP_POP) |
      (UINT32_C(1) << GSHSCENE_ITEM_INSTANCE) | (UINT32_C(1) << GSHSCENE_ITEM_STROKE) |
      (UINT32_C(1) << GSHSCENE_ITEM_FILL);
  /* What a polyline states exactly (design.md, strokes): a miter join, a butt cap, a local width under a similarity, a
   * width that varies along the line.  Everything else a stroke can ask for is not native. */
  out->stroke_native = GSHSCENE_STROKE_NATIVE_JOIN_MITER | GSHSCENE_STROKE_NATIVE_CAP_BUTT |
      GSHSCENE_STROKE_NATIVE_WIDTH_LOCAL | GSHSCENE_STROKE_NATIVE_WIDTH_PROFILE | GSHSCENE_STROKE_NATIVE_DASH |
      GSHSCENE_STROKE_NATIVE_LINETYPE;
  out->composites = UINT32_C(1) << GSHSCENE_COMPOSITE_SRC_OVER;
  out->flags = GSHSCENE_CAP_CAN_BLOCK | GSHSCENE_CAP_HATCH | GSHSCENE_CAP_STROKE_EXPAND | GSHSCENE_CAP_GLYPHS_FROM_FONT;
  out->cancel_unit = GSHSCENE_CANCEL_BETWEEN_UNITS;
  out->cancel_work_bound = 1;
  out->work_measure = "units";
  return GSHSCENE_OK;
}

/* --- skipping (S6) --------------------------------------------------------------------------- */

static void skip_begin(Gshdxf_Run * run, const GSHSCENE_Item * item, size_t count) {
  int tiled = (item->kind == GSHSCENE_ITEM_FILL || item->kind == GSHSCENE_ITEM_STROKE) &&
      item->paint.kind == GSHSCENE_PAINT_PATTERN;
  if (item->kind == GSHSCENE_ITEM_CLIP_PUSH || item->kind == GSHSCENE_ITEM_GROUP_PUSH ||
      item->kind == GSHSCENE_ITEM_INSTANCE || tiled) {
    run->skip_level = count;
    run->skip_depth = 0;
    run->skip_instance = item->kind == GSHSCENE_ITEM_INSTANCE || tiled;
  }
}

/** Whether the unit is inside what is being skipped (and step past it). */
static int skip_step(Gshdxf_Run * run, const GSHSCENE_Item * item, size_t count) {
  if (!run->skip_level) {
    return 0;
  }
  if (count > run->skip_level) {
    return 1;
  }
  if (run->skip_instance || count < run->skip_level) {
    run->skip_level = 0;
    return 0;
  }
  if (item->kind == GSHSCENE_ITEM_CLIP_PUSH || item->kind == GSHSCENE_ITEM_GROUP_PUSH) {
    run->skip_depth++;
  } else if (item->kind == GSHSCENE_ITEM_CLIP_POP || item->kind == GSHSCENE_ITEM_GROUP_POP) {
    if (run->skip_depth == 0) {
      run->skip_level = 0;
    } else {
      run->skip_depth--;
    }
  }
  return 1;
}

/**
 * A refusal only the sink can find (S6): the entry, and either a stop (strict) or the skip of the item's block.
 * @return ::GSHSCENE_OK to go on; ::GSHSCENE_ERR_REFUSED to stop the render here; an error of the report.
 */
static GSHSCENE_Result refuse_here(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count,
    GSHSCENE_Reason reason) {
  GSHSCENE_Result r = gshscene_job_report(run->job, GSHSCENE_ENTRY_REFUSED, reason, chain, count);
  if (r != GSHSCENE_OK) {
    return r;
  }
  if (run->job->request.flags & GSHSCENE_RENDER_STRICT) {
    memcpy(run->stop, chain, count * sizeof *chain);
    run->stop_count = count;
    return GSHSCENE_ERR_REFUSED;
  }
  skip_begin(run, item, count);
  return GSHSCENE_OK;
}

/* --- one unit ---------------------------------------------------------------------------------- */

/** The maps of the instances that enclose the unit, root to leaf, in `maps[0 .. count - 2]`. */
static int instance_maps(Gshdxf_Run * run, size_t count) {
  for (size_t i = 0; i + 1 < count; i++) {
    const GSHSCENE_Item * instance = NULL;
    if (gshscene_list_item(run->walk.lists[i], run->walk.chain[i], &instance) != GSHSCENE_OK) {
      return 1;
    }
    run->maps[i] = instance->map;
  }
  return 0;
}

/** The composed map of the unit: the instances', the item's, the target's with the y flip last (AD-24, S4). */
static int unit_map(Gshdxf_Run * run, const GSHSCENE_Item * item, size_t count, GSHGEOM_Map * out) {
  if (instance_maps(run, count)) {
    return 1;
  }
  run->maps[count - 1] = item->map;
  return gshgeom_map_compose_chain(run->maps, count, &run->target_map, out) != GSHGEOM_OK;
}

/** A stroke: written as polylines when they state it exactly, else refused (the exact expansion is the next story's). */
static GSHSCENE_Result stroke_unit(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count) {
  if (gshscene_stroke_notice(item, run->maps, count - 1, &run->job->target.map)) {
    return GSHSCENE_OK; /* the plan wrote the notice: it draws nothing */
  }
  GSHGEOM_Map composed;
  Gshdxf_Color color;
  if (unit_map(run, item, count, &composed)) {
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  }
  GSHSCENE_Result r = gshdxf_color_resolve(&item->paint, run->job->request.list, &run->job->target_space,
      run->opacity, run->sink->config.color_mode, &color);
  if (r != GSHSCENE_OK) {
    return r == GSHSCENE_ERR_OOM ? r : refuse_here(run, item, chain, count, GSHSCENE_REASON_PALETTE_ENTRY);
  }
  r = gshdxf_run_layer(run, item->layer);
  if (r != GSHSCENE_OK) {
    return r;
  }
  Gshdxf_Native native = GSHDXF_NATIVE_IMPOSSIBLE;
  /* A feature the polylines do not emit (a round join, an anisotropic pen, dashes across subpaths...) goes straight to the expansion. */
  if (!(gshscene_stroke_required(item, run->maps, count - 1, &run->job->target.map) & ~run->job->caps.stroke_native)) {
    r = gshdxf_stroke_native(run, item, &composed, &color, &native);
  } else {
    r = GSHSCENE_OK;
  }
  if (r == GSHSCENE_ERR_LIMIT) {
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  }
  if (r != GSHSCENE_OK) {
    return r;
  }
  if (native == GSHDXF_NATIVE_IMPOSSIBLE && gshdxf_style_complex(item->style)) {
    /* Text along the line is a linetype's: an expansion would draw the stroke without it, so it is refused instead. */
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_STROKE_STYLE);
  }
  if (native == GSHDXF_NATIVE_IMPOSSIBLE) {
    /* Not a polyline: drawn as defined by its exact expansion (STROKE_EXPAND), or refused where a hatch cannot state it. */
    Gshdxf_Expand verdict;
    r = gshdxf_stroke_expand(run, item, &composed, &color, &verdict);
    if (r != GSHSCENE_OK) {
      return r;
    }
    if (verdict != GSHDXF_EXPAND_DRAWN) {
      return refuse_here(run, item, chain, count,
          verdict == GSHDXF_EXPAND_REGION ? GSHSCENE_REASON_REGION : GSHSCENE_REASON_RESOURCE_LIMIT);
    }
  }
  return GSHSCENE_OK;
}

/**
 * A fill: a HATCH whose loops are the path's subpaths, when that is exactly the region the fill covers (region.c), else
 * refused (`REGION`): never written as the wrong region.
 */
/**
 * Fill @p path under the item.  @p pre, when not NULL, places the path before the item's own maps (a glyph's place in its run).
 * @p deferred, when not NULL, is for a caller with something else to try: a region that cannot be proved is then not refused, but
 * @p *deferred is set and nothing is written; @p opaque (when not NULL) receives whether the color is opaque and the paint solid.
 */
static GSHSCENE_Result fill_path(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count,
    const GSHGEOM_Path * path, const GSHGEOM_Map * pre, int * deferred, int * opaque) {
  int hatched = item->paint.kind == GSHSCENE_PAINT_HATCH;
  GSHSCENE_Reason notice = hatched ? gshscene_hatch_notice(item, run->maps, count - 1, &run->job->target.map)
                                   : gshscene_paint_notice(item, run->maps, count - 1, &run->job->target.map);
  if (notice && notice != GSHSCENE_REASON_HATCH_DEGENERATE) {
    return GSHSCENE_OK; /* the plan wrote the notice: it draws nothing */
  }
  GSHGEOM_Map composed;
  Gshdxf_Color color;
  if (unit_map(run, item, count, &composed)) {
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  }
  GSHSCENE_Result r;
  Gshdxf_Hatch_Def def;
  memset(&def, 0, sizeof def);
  if (hatched) {
    /* The pen's features the caps do not emit: a hatch is checked as a stroke is (S23). */
    if (gshscene_hatch_required(item, run->maps, count - 1, &run->job->target.map) & ~run->job->caps.stroke_native) {
      return refuse_here(run, item, chain, count, GSHSCENE_REASON_STROKE_STYLE);
    }
    GSHSCENE_Reason refused;
    r = gshdxf_hatch_define(run, item, &composed, &def, &color, &refused);
    if (r != GSHSCENE_OK) {
      return r;
    }
    if (refused) {
      gshdxf_hatch_def_free(&run->sink->alloc, &def);
      return refuse_here(run, item, chain, count, refused);
    }
  } else {
    r = gshdxf_color_resolve(&item->paint, run->job->request.list, &run->job->target_space, run->opacity,
        run->sink->config.color_mode, &color);
    if (r != GSHSCENE_OK) {
      return r == GSHSCENE_ERR_OOM ? r : refuse_here(run, item, chain, count, GSHSCENE_REASON_PALETTE_ENTRY);
    }
  }
  if (opaque) {
    *opaque = !hatched && color.alpha == 255;
  }
  GSHGEOM_Map placed = composed;
  if (pre && gshgeom_map_compose(&composed, pre, &placed) != GSHGEOM_OK) {
    gshdxf_hatch_def_free(&run->sink->alloc, &def);
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  }
  Gshdxf_Geom g;
  r = gshdxf_geom_build(&g, &run->sink->alloc, path, &placed);
  if (r != GSHSCENE_OK) {
    gshdxf_hatch_def_free(&run->sink->alloc, &def);
    return r == GSHSCENE_ERR_LIMIT ? refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT) : r;
  }
  /* The region: the fill's rule, or for a hatch that nests by itself (the outer ring, or all inside it) any simple loops. */
  GSHGEOM_Fill_Rule rule = item->fill_rule;
  if (hatched && def.style != 0) {
    rule = GSHGEOM_FILL_EVEN_ODD;
  }
  Gshdxf_Region region;
  Gshdxf_Verdict v = gshdxf_region_analyze(&region, &run->sink->alloc, &g, rule, GSHDXF_TAU_DEFAULT);
  if (v == GSHDXF_REGION_OOM) {
    gshdxf_geom_free(&g);
    gshdxf_hatch_def_free(&run->sink->alloc, &def);
    return GSHSCENE_ERR_OOM;
  }
  if (v != GSHDXF_REGION_EXACT) {
    gshdxf_region_free(&region);
    gshdxf_geom_free(&g);
    gshdxf_hatch_def_free(&run->sink->alloc, &def);
    if (deferred && v != GSHDXF_REGION_TOO_LARGE) {
      *deferred = 1;
      return GSHSCENE_OK;
    }
    return refuse_here(run, item, chain, count,
        v == GSHDXF_REGION_TOO_LARGE ? GSHSCENE_REASON_RESOURCE_LIMIT : GSHSCENE_REASON_REGION);
  }
  size_t loops = 0;
  for (size_t i = 0; i < region.count; i++) {
    loops += region.loops[i].skip ? 0 : 1;
  }
  r = GSHSCENE_OK;
  if (loops > 0 && (!hatched || def.count > 0)) {
    r = gshdxf_run_layer(run, item->layer);
    size_t mark = run->body.len;
    uint64_t handle_mark = run->next_handle;
    if (r == GSHSCENE_OK) {
      gshdxf_ent_hatch_begin(run, item->layer, &color, loops, hatched ? &def : NULL);
      for (size_t i = 0; i < region.count; i++) {
        if (!region.loops[i].skip) {
          gshdxf_ent_hatch_path(run, &g, &g.subs[region.loops[i].sub], region.loops[i].depth == 0);
        }
      }
      gshdxf_ent_hatch_end(run, hatched ? &def : NULL);
      if (run->body.failed) {
        int failed = run->body.failed;
        gshdxf_buf_truncate(&run->body, mark);
        run->next_handle = handle_mark;
        r = failed == GSHDXF_ERR_OOM ? GSHSCENE_ERR_OOM : GSHSCENE_ERR_LIMIT;
      }
    }
  }
  gshdxf_region_free(&region);
  gshdxf_geom_free(&g);
  gshdxf_hatch_def_free(&run->sink->alloc, &def);
  if (r == GSHSCENE_ERR_LIMIT) {
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  }
  return r;
}

/** The glyphs of a run, each filled on its own (the notes name the ones the face could not give, which are left out). */
static GSHSCENE_Result fill_glyphs(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count,
    const GSHSCENE_Glyph_Run * gr, const GSHSCENE_Glyph_Note * notes) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  GSHGEOM_Map identity;
  if (gshgeom_map_identity(2, &identity) != GSHGEOM_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  GSHSCENE_Result r = GSHSCENE_OK;
  for (size_t i = 0; i < gr->glyph_count && r == GSHSCENE_OK; i++) {
    if (notes[i].reason != 0) {
      continue;
    }
    GSHGEOM_Map pre;
    GSHGEOM_Path * owned = NULL;
    const GSHGEOM_Path * path = NULL;
    if (gr->source == GSHSCENE_GLYPHS_FROM_OUTLINES) {
      path = gr->glyphs[i].outline ? gshscene_resource_path(gr->glyphs[i].outline) : NULL;
      if (!path) {
        continue; /* a glyph with no outline draws nothing */
      }
      if (gshgeom_map_translate(2, gr->glyphs[i].x, gr->glyphs[i].y, 0.0, &pre) != GSHGEOM_OK) {
        return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
      }
    } else {
      GSHSCENE_Glyph_Note note;
      memset(&note, 0, sizeof note);
      r = gshscene_glyph_outline(item->resource, i, a, NULL, &owned, &note);
      if (r != GSHSCENE_OK) {
        return r == GSHSCENE_ERR_LIMIT ? refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT) : r;
      }
      if (!owned) {
        continue;
      }
      path = owned;
      if (gshscene_glyph_map(item->resource, &identity, i, &pre) != GSHSCENE_OK) {
        gshgeom_path_destroy(owned);
        return refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
      }
    }
    r = fill_path(run, item, chain, count, path, &pre, NULL, NULL);
    gshgeom_path_destroy(owned);
  }
  return r;
}

/**
 * A fill: of a path, or of a glyph run, which is one region (shape-scene's glyph.h: the run's outlines placed in its model space, as one
 * path) and so is filled as that path is, its notes reported glyph by glyph.  A plane has no boundary: it is no set of loops.
 */
static GSHSCENE_Result fill_unit(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count) {
  const GSHGEOM_Path * path = gshscene_resource_path(item->resource);
  if (path) {
    return fill_path(run, item, chain, count, path, NULL, NULL, NULL);
  }
  if (gshscene_resource_kind(item->resource) != GSHSCENE_RESOURCE_GLYPH_RUN) {
    return refuse_here(run, item, chain, count, GSHSCENE_REASON_REGION);
  }
  GSHSCENE_Glyph_Run gr;
  if (gshscene_resource_glyph_run(item->resource, &gr) != GSHSCENE_OK) {
    return GSHSCENE_ERR_INTERNAL;
  }
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  GSHSCENE_Glyph_Note * notes = a->calloc_fn(a->ctx, gr.glyph_count ? gr.glyph_count : 1, sizeof *notes);
  if (!notes) {
    return GSHSCENE_ERR_OOM;
  }
  GSHGEOM_Path * owned = NULL;
  GSHSCENE_Result gres = gshscene_glyph_run_centerline(item->resource, a, NULL, &owned, notes);
  GSHSCENE_Result r = GSHSCENE_OK;
  if (gres == GSHSCENE_OK) {
    for (size_t i = 0; i < gr.glyph_count && r == GSHSCENE_OK; i++) {
      if (notes[i].entry_class != 0 && notes[i].reason != 0) {
        r = gshscene_job_report_glyph(run->job, (GSHSCENE_Entry_Class)notes[i].entry_class, (GSHSCENE_Reason)notes[i].reason,
            chain, count, i);
      }
    }
    int deferred = 0;
    int opaque = 0;
    if (r == GSHSCENE_OK) {
      r = fill_path(run, item, chain, count, owned, NULL, &deferred, &opaque);
    }
    gshgeom_path_destroy(owned);
    if (r == GSHSCENE_OK && deferred) {
      /* The glyphs, put together, are not loops the writer can prove.  Painted one over another in one solid opaque color they
       * give the same picture as their union, so each glyph is filled on its own; a translucent paint would darken where they
       * overlap, and that is refused. */
      r = opaque ? fill_glyphs(run, item, chain, count, &gr, notes) : refuse_here(run, item, chain, count, GSHSCENE_REASON_REGION);
    }
  } else if (gres == GSHSCENE_ERR_OOM) {
    r = GSHSCENE_ERR_OOM;
  } else if (gres == GSHSCENE_ERR_LIMIT) {
    r = refuse_here(run, item, chain, count, GSHSCENE_REASON_RESOURCE_LIMIT);
  } else {
    r = refuse_here(run, item, chain, count, GSHSCENE_REASON_REGION);
  }
  a->free_fn(a->ctx, notes);
  return r;
}

/**
 * Whether the block of the group pushed at the unit being visited (chain depth @p count) holds exactly one leaf, a fill or a stroke,
 * with groups around it and nothing else: no second leaf, no instance, clip, or placeholder.  Such a group composites to the leaf
 * with its alpha multiplied by the group's opacity, which a DXF entity states (its transparency).
 */
static int single_leaf(const Gshdxf_Run * run, size_t count) {
  const GSHSCENE_List * list = run->walk.lists[count - 1];
  size_t n = gshscene_list_count(list);
  size_t depth = 1;
  int leaves = 0;
  for (size_t i = run->walk.chain[count - 1] + 1; i < n; i++) {
    const GSHSCENE_Item * it = NULL;
    if (gshscene_list_item(list, i, &it) != GSHSCENE_OK) {
      return 0;
    }
    switch (it->kind) {
      case GSHSCENE_ITEM_GROUP_PUSH:
        depth++;
        break;
      case GSHSCENE_ITEM_GROUP_POP:
        if (--depth == 0) {
          return leaves == 1;
        }
        break;
      case GSHSCENE_ITEM_FILL:
      case GSHSCENE_ITEM_STROKE:
        if (++leaves > 1) {
          return 0;
        }
        break;
      default:
        return 0;
    }
  }
  return 0;
}

static GSHSCENE_Result unit(Gshdxf_Run * run, const GSHSCENE_Item * item, const size_t * chain, size_t count) {
  if (skip_step(run, item, count)) {
    return GSHSCENE_OK;
  }
  if (instance_maps(run, count)) {
    return GSHSCENE_ERR_INTERNAL;
  }
  GSHSCENE_Disposition d = gshscene_caps_disposition(&run->job->caps, item, run->maps, count - 1, &run->job->target.map,
      &run->job->target_space, gshscene_list_palette(run->job->request.list));
  if (item->kind == GSHSCENE_ITEM_PLACEHOLDER) {
    return GSHSCENE_OK; /* PH6: the plan wrote the entry; a writer may leave a comment, this one leaves nothing */
  }
  if (d.entry_class == GSHSCENE_ENTRY_REFUSED) {
    skip_begin(run, item, count); /* the plan wrote the entry */
    return GSHSCENE_OK;
  }
  switch (item->kind) {
    case GSHSCENE_ITEM_GROUP_PUSH:
      if (item->group.opacity != 1.0 && !single_leaf(run, count)) {
        /* Nothing a DXF entity list can say composites a translucent group of several things (design.md, groups). */
        return refuse_here(run, item, chain, count, GSHSCENE_REASON_COMPOSITE);
      }
      /* A group of one leaf is that leaf with its alpha scaled (the group is isolated, source-over, with no mask or filter: the
       * plan refused anything else), so the opacity is carried to the leaf, which takes it into its color. */
      if (run->groups_open == run->opacity_cap) {
        /* Groups nest to any depth (the walk's capacity counts instances only), so the stack grows. */
        size_t cap = run->opacity_cap ? run->opacity_cap * 2 : 16;
        double * grown = run->sink->alloc.realloc_fn(run->sink->alloc.ctx, run->opacity_stack, cap * sizeof *grown);
        if (!grown) {
          return GSHSCENE_ERR_OOM;
        }
        run->opacity_stack = grown;
        run->opacity_cap = cap;
      }
      run->opacity_stack[run->groups_open++] = run->opacity;
      run->opacity *= item->group.opacity;
      return GSHSCENE_OK;
    case GSHSCENE_ITEM_GROUP_POP:
      if (run->groups_open == 0) {
        return GSHSCENE_ERR_INTERNAL;
      }
      run->opacity = run->opacity_stack[--run->groups_open];
      return GSHSCENE_OK;
    case GSHSCENE_ITEM_INSTANCE:
      return GSHSCENE_OK; /* the walk enters the picture; its items are composed through this map */
    case GSHSCENE_ITEM_STROKE:
      return stroke_unit(run, item, chain, count);
    case GSHSCENE_ITEM_FILL:
      return fill_unit(run, item, chain, count);
    default:
      return GSHSCENE_ERR_INTERNAL; /* a kind the caps do not claim reached the sink */
  }
}

/* --- a render ---------------------------------------------------------------------------------- */

static int cmp_layer(const void * a, const void * b) {
  int32_t x = *(const int32_t *)a;
  int32_t y = *(const int32_t *)b;
  return (x > y) - (x < y);
}

static void run_free(Gshdxf_Run * run) {
  const GSHSCENE_Allocator * a = &run->sink->alloc;
  gshdxf_buf_free(&run->body);
  for (size_t i = 0; i < run->pattern_count; i++) {
    gshdxf_run_pattern_free(a, &run->patterns[i]);
  }
  a->free_fn(a->ctx, run->patterns);
  a->free_fn(a->ctx, (void *)run->styles);
  a->free_fn(a->ctx, run->layers);
  a->free_fn(a->ctx, run->maps);
  a->free_fn(a->ctx, run->walk_memory);
  a->free_fn(a->ctx, run->stop);
  a->free_fn(a->ctx, run->opacity_stack);
  a->free_fn(a->ctx, run);
}

/** Write the document and complete the job.  @p result is the walk's. */
static void finish(Gshdxf_Run * run, GSHSCENE_Result result) {
  Gshdxf_Doc doc;
  memset(&doc, 0, sizeof doc);
  doc.unit = run->job->target.unit;
  if (run->layer_count > 1) {
    qsort(run->layers, run->layer_count, sizeof *run->layers, cmp_layer);
  }
  doc.layers = run->layers;
  doc.layer_count = run->layer_count;
  doc.patterns = run->patterns;
  doc.pattern_count = run->pattern_count;
  doc.styles = run->styles;
  doc.style_count = run->style_count;
  doc.extents_empty = run->extents_empty;
  doc.min[0] = run->min[0];
  doc.min[1] = run->min[1];
  doc.max[0] = run->max[0];
  doc.max[1] = run->max[1];
  doc.next_handle = run->next_handle;
  uint64_t hash = 0;
  GSHSCENE_Result w = gshdxf_doc_write(&doc, &run->body, &run->sink->alloc, run->job->request.target->surface, &hash);
  if (w != GSHSCENE_OK && (result == GSHSCENE_OK || result == GSHSCENE_ERR_REFUSED || result == GSHSCENE_ERR_CANCELLED)) {
    result = w;
  }
  GSHSCENE_Job * job = run->job;
  gshscene_job_set_impl_value(job, hash);
  gshscene_job_set_impl_state(job, NULL);
  const char * reason = result == GSHSCENE_OK ? NULL
      : result == GSHSCENE_ERR_CANCELLED ? "cancelled between units"
      : result == GSHSCENE_ERR_REFUSED ? "strict: refused while drawing (the sink's own limit, or a group it cannot composite)"
      : result == GSHSCENE_ERR_IO ? "the stream refused a write"
      : "the DXF sink failed";
  size_t stop[64];
  size_t stop_count = run->stop_count < 64 ? run->stop_count : 64;
  memcpy(stop, run->stop, stop_count * sizeof *stop);
  run_free(run);
  gshscene_job_complete(job, result, stop, stop_count, reason);
}

static GSHSCENE_Result op_begin(void * impl, GSHSCENE_Job * job) {
  Gshdxf_Sink * ds = impl;
  const GSHSCENE_Render_Request * request = gshscene_job_request(job);
  const GSHSCENE_Allocator * a = &ds->alloc;
  Gshdxf_Run * run = a->calloc_fn(a->ctx, 1, sizeof *run);
  if (!run) {
    return GSHSCENE_ERR_OOM;
  }
  run->sink = ds;
  run->job = job;
  run->next_handle = GSHDXF_H_FIRST_ENTITY;
  run->extents_empty = 1;
  size_t limit = ds->config.max_bytes ? ds->config.max_bytes : GSHDXF_DEFAULT_MAX_BYTES;
  gshdxf_buf_init(&run->body, a, limit);
  size_t walk_bytes = gshscene_expansion_bytes(request->list);
  run->walk_memory = a->malloc_fn(a->ctx, walk_bytes ? walk_bytes : 1);
  if (!run->walk_memory ||
      gshscene_expansion_init(&run->walk, request->list, run->walk_memory, walk_bytes) != GSHSCENE_OK) {
    run_free(run);
    return GSHSCENE_ERR_OOM;
  }
  run->maps = a->calloc_fn(a->ctx, run->walk.capacity + 1, sizeof *run->maps);
  run->stop = a->calloc_fn(a->ctx, run->walk.capacity + 1, sizeof *run->stop);
  if (!run->maps || !run->stop) {
    run_free(run);
    return GSHSCENE_ERR_OOM;
  }
  run->opacity = 1.0;
  {
    GSHGEOM_Map target = request->target->map;
    GSHGEOM_Map flip;
    if (target.dim == 0) {
      gshgeom_map_identity(2, &target);
    }
    if (gshgeom_map_flip_y(2, &flip) != GSHGEOM_OK || gshgeom_map_compose(&flip, &target, &run->target_map) != GSHGEOM_OK) {
      run_free(run);
      return GSHSCENE_ERR_INVALID;
    }
  }
  gshscene_job_set_impl_state(job, run);
  const GSHSCENE_Item * item;
  const size_t * chain;
  size_t count;
  GSHSCENE_Result result = GSHSCENE_OK;
  while (gshscene_expansion_next(&run->walk, &item, &chain, &count)) {
    gshscene_job_work(job, 1);
    result = unit(run, item, chain, count);
    if (result != GSHSCENE_OK) {
      break;
    }
    run->processed++;
    if (run->groups_open == 0) {
      run->done = run->processed;
    }
    if (gshscene_job_unit(job, run->processed, run->done)) {
      result = GSHSCENE_ERR_CANCELLED;
      break;
    }
  }
  if (run->body.failed == GSHDXF_ERR_OOM) {
    result = GSHSCENE_ERR_OOM;
  }
  finish(run, result);
  return GSHSCENE_OK;
}

static void op_destroy(void * impl) {
  Gshdxf_Sink * ds = impl;
  GSHSCENE_Allocator a = ds->alloc;
  a.free_fn(a.ctx, ds);
}

/* --- the public surface ------------------------------------------------------------------------ */

void gshdxf_config_default(GSHDXF_Config * config) {
  if (config) {
    memset(config, 0, sizeof *config);
  }
}

GSHDXF_Result gshdxf_sink_create(const GSHSCENE_Allocator * alloc, const GSHSCENE_Limits * limits,
    const GSHDXF_Config * config, GSHSCENE_Sink ** out) {
  if (!out) {
    return GSHDXF_ERR_INVALID;
  }
  GSHDXF_Config c;
  if (config) {
    c = *config;
  } else {
    gshdxf_config_default(&c);
  }
  for (size_t i = 0; i < sizeof c._reserved; i++) {
    if (c._reserved[i]) {
      return GSHDXF_ERR_INVALID;
    }
  }
  if (c.color_mode >= GSHDXF_COLOR_MODE_COUNT || !(c.tolerance >= 0.0) || !(c.tolerance - c.tolerance == 0.0)) {
    return GSHDXF_ERR_INVALID;
  }
  if (!alloc) {
    alloc = gshscene_allocator_default();
  }
  Gshdxf_Sink * ds = alloc->calloc_fn(alloc->ctx, 1, sizeof *ds);
  if (!ds) {
    return GSHDXF_ERR_OOM;
  }
  ds->alloc = *alloc;
  ds->config = c;
  GSHSCENE_Sink_Ops ops;
  memset(&ops, 0, sizeof ops);
  ops.name = NAME;
  ops.caps = op_caps;
  ops.begin = op_begin;
  ops.destroy = op_destroy;
  GSHSCENE_Result r = gshscene_sink_create(alloc, limits, &ops, ds, &ds->sink);
  if (r != GSHSCENE_OK) {
    op_destroy(ds);
    return r == GSHSCENE_ERR_OOM ? GSHDXF_ERR_OOM : GSHDXF_ERR_INVALID;
  }
  *out = ds->sink;
  return GSHDXF_OK;
}

GSHDXF_Result gshdxf_sink_output_hash(const GSHSCENE_Job * job, uint64_t * out) {
  if (!job || !out || !job->sink || strcmp(gshscene_sink_name(job->sink), NAME) != 0) {
    return GSHDXF_ERR_INVALID;
  }
  GSHSCENE_Job_Status status;
  if (gshscene_job_poll(job, &status) != GSHSCENE_OK || status.state != GSHSCENE_JOB_DONE) {
    return GSHDXF_ERR_INVALID;
  }
  *out = gshscene_job_impl_value(job);
  return GSHDXF_OK;
}

unsigned gshdxf_aci_exact(uint8_t r, uint8_t g, uint8_t b) {
  uint32_t rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  for (unsigned i = 1; i < 256; i++) {
    if (gshdxf_aci_rgb[i] == rgb) {
      return i;
    }
  }
  return 0;
}
