/*
 * lf-lighting-private.h - lighting internals shared with the builders and
 *                         the draw paths
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected (U4.6).  The scene builders describe
 * the lights they record through lf_lighting_describe_flat() and
 * lf_lighting_describe_rdb_light() (numbers from
 * data/tables/lighting.yaml); the dungeon builder marks castle blocks with
 * lf_lighting_scene_add_zone().  The model batches, the overworld terrain
 * and the scene's billboards ask lf_lighting_get_draw_shader() which
 * shader to draw with between lf_lighting_begin_draw() and
 * lf_lighting_end_draw().
 */

#ifndef LF_LIGHTING_PRIVATE_H
#define LF_LIGHTING_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/*
 * LfLightingContext:
 * Where a light flat stands; selects the reach and intensity of its
 * light (DFU's Dungeon, Interior and City light prefabs).
 */
typedef enum {
	LF_LIGHTING_CONTEXT_DUNGEON,
	LF_LIGHTING_CONTEXT_INTERIOR,
	LF_LIGHTING_CONTEXT_EXTERIOR
} LfLightingContext;

/*
 * LfLightingZoneKind:
 * Dungeon areas with their own ambient light (DFU PlayerAmbientLight):
 * castle blocks (start marker magnitude != 0) and special areas
 * (Daggerfall's treasure room block).
 */
typedef enum {
	LF_LIGHTING_ZONE_CASTLE,
	LF_LIGHTING_ZONE_SPECIAL
} LfLightingZoneKind;

/*
 * lf_lighting_describe_flat:
 * Fills @out (kind flat, colour, radius, intensity, archive 210 and
 * @record; the caller sets position and load id) for the TEXTURE.210
 * light flat @record in @context.  Returns FALSE for an extinguished
 * flat, which gives no light.
 */
gboolean
lf_lighting_describe_flat(
	LfLightingContext  context,
	gint               record,
	LfSceneLight      *out
);

/*
 * lf_lighting_describe_rdb_light:
 * Fills @out (kind marker, colour, radius, intensity, no texture) for an
 * RDB light object of @radius (Daggerfall units).
 */
void
lf_lighting_describe_rdb_light(
	guint          radius,
	LfSceneLight  *out
);

/*
 * lf_lighting_get_merge_distance:
 * A dungeon light flat this close (metres) to a LIGHT object of its block
 * is the same source and records no light of its own.
 */
gfloat
lf_lighting_get_merge_distance(void);

/*
 * lf_lighting_scene_add_zone:
 * Records a dungeon area of @kind covering engine X @min_x .. @max_x and
 * Z @min_z .. @max_z on @scene (kept as scene data, read by
 * #LfLighting).
 */
void
lf_lighting_scene_add_zone(
	LfScene            *scene,
	LfLightingZoneKind  kind,
	gfloat              min_x,
	gfloat              min_z,
	gfloat              max_x,
	gfloat              max_z
);

/*
 * lf_lighting_scene_find_zone:
 * Returns TRUE and the kind when engine (@x, @z) lies in a zone of
 * @scene.
 */
gboolean
lf_lighting_scene_find_zone(
	LfScene            *scene,
	gfloat              x,
	gfloat              z,
	LfLightingZoneKind *kind
);

/*
 * lf_lighting_get_draw_shader:
 * The lighting shader while a lighting is between begin_draw and
 * end_draw with a working shader, else NULL (raylib's default: unlit).
 */
GrlShader *
lf_lighting_get_draw_shader(void);

/*
 * M5 (U5.3): transient spell lights.
 *
 * lf_lighting_set_spell_lights:
 * Replaces the spell lights (missiles, impacts, the casting hand; engine
 * space) with a copy of @lights; the next lf_lighting_begin_draw()
 * uploads them beside the space's lights and the torch.  LfSpellCast
 * sets them every tick while enhancements.spell-lighting is on (an empty
 * list otherwise).  Headless: only the list is kept.
 *
 * lf_lighting_get_spell_light_count / lf_lighting_get_spell_light:
 * Read the current list (tests).
 */
void
lf_lighting_set_spell_lights(
	LfLighting         *self,
	const LfSceneLight *lights,
	guint               n_lights
);

guint
lf_lighting_get_spell_light_count(LfLighting *self);

const LfSceneLight *
lf_lighting_get_spell_light(
	LfLighting *self,
	guint       index
);

G_END_DECLS

#endif /* LF_LIGHTING_PRIVATE_H */
