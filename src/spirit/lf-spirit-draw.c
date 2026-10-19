/*
 * lf-spirit-draw.c - the WoW style death in the 3D view: the spirit
 * healer, the resurrection stones, the corpse
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6 (docs/combat/death.org, "What the dead see").  Every
 * sight of lf_spirit_get_sights() is an upright billboard of the
 * player's own data (no art is committed): the spirit healer is the
 * temple's robed elder (TEXTURE.181 record 2) turned into a pale,
 * luminous spirit of the same shape (lf_spirit_ghostly_pixels()), seen
 * only by the ghost; a resurrection stone is the outdoor
 * standing stone (TEXTURE.212 record 18) drawn larger with half the
 * spirit's light mixed in, shining; the
 * corpse is the fallen body Daggerfall leaves of a slain human
 * (TEXTURE.380 record 1).  For the ghost a pale column of light stands
 * over its corpse and its healer, seen from afar.
 */

#include "librefall.h"
#include "spirit/lf-spirit-private.h"

#include <libregnum.h>

typedef struct {
	LrgBillboardBatch *batch;    /* owned */
	GrlTexture        *healer;   /* owned: the figure made ghostly, lazily */
	GrlTexture        *stone;    /* owned: the stone with a glow, lazily */
	gboolean           healer_tried;
	gboolean           stone_tried;
} SpiritView;

static void
view_free(gpointer data)
{
	SpiritView *view;

	view = (SpiritView *)data;
	g_clear_object(&view->batch);
	g_clear_object(&view->healer);
	g_clear_object(&view->stone);
	g_free(view);
}

static SpiritView *
view_of(LfSpirit *self)
{
	SpiritView *view;

	view = (SpiritView *)lf_spirit_get_view_private(self);
	if (view == NULL) {
		view = g_new0(SpiritView, 1);
		lf_spirit_set_view_private(self, view, view_free);
	}
	return view;
}

/*
 * spirit_texture:
 * A figure of the player's data turned luminous and pale by @amount
 * (lf_spirit_ghostly_pixels()), uploaded once into @slot; NULL without it.
 */
static GrlTexture *
spirit_texture(
	GrlTexture **slot,
	gboolean    *tried,
	LfAssets    *assets,
	guint        archive,
	guint        record,
	gdouble      amount
){
	g_autoptr(GrlImage) image = NULL;
	guint8 *pixels;
	gsize size;

	if (*slot != NULL || *tried)
		return *slot;
	*tried = TRUE;
	image = lf_assets_load_texture_image(assets, archive, record, 0, TRUE, NULL);
	if (image == NULL)
		return NULL;
	size = 0;
	pixels = grl_image_get_pixels(image, &size);
	if (pixels == NULL)
		return NULL;
	lf_spirit_ghostly_pixels(pixels, size, amount);
	*slot = grl_texture_new_from_image(image);
	if (*slot != NULL)
		grl_texture_set_filter(*slot, GRL_TEXTURE_FILTER_POINT);
	return *slot;
}

/* the column of light: thin, tall, seen from far off, fading up close */
static void
column_style(LrgBeaconStyle *style)
{
	lrg_beacon_style_init(style);
	style->min_radius = 0.08f;
	style->radius_per_unit = 0.008f;
	style->max_radius = 8.0f;
	style->height = 150.0f;
	style->fade_near = 2.0f;
	style->fade_far = 6.0f;
	style->alpha = 0.35f;
	style->marker_size = 0.0f;
	style->bob_amplitude = 0.0f;
	style->bob_period = 0.0f;
}

void
lf_spirit_draw(
	LfSpirit     *self,
	LfAssets     *assets,
	const gfloat *eye
){
	static const GrlColor healer_tint = { 255, 255, 255, 255 };
	static const GrlColor stone_tint = { 225, 238, 255, 255 };
	static const GrlColor home_tint = { 255, 255, 255, 255 };
	g_autoptr(GPtrArray) sights = NULL;
	LrgBeaconStyle style;
	SpiritView *view;
	GrlVector3 camera;
	gboolean ghost;
	guint drawn;
	guint i;

	g_return_if_fail(LF_IS_SPIRIT(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	sights = lf_spirit_get_sights(self);
	if (sights->len == 0)
		return;
	view = view_of(self);
	if (view->batch == NULL)
		view->batch = lrg_billboard_batch_new();
	lrg_billboard_batch_clear(view->batch);
	ghost = lf_spirit_get_state(self) == LF_SPIRIT_STATE_GHOST;

	/* --- the billboards: one material per kind (one texture each) --- */
	drawn = 0;
	for (i = 0; i < sights->len; i++) {
		const LfSpiritSight *sight;
		GrlTexture *texture;
		GrlVector3 position;
		gfloat width;
		gfloat height;
		guint material;
		guint index;

		sight = (const LfSpiritSight *)g_ptr_array_index(sights, i);
		if (sight->kind == LF_SPIRIT_SIGHT_HEALER)
			texture = spirit_texture(&view->healer, &view->healer_tried, assets, sight->archive,
			                         sight->record, 1.0);
		else if (sight->kind == LF_SPIRIT_SIGHT_STONE)
			texture = spirit_texture(&view->stone, &view->stone_tried, assets, sight->archive,
			                         sight->record, 0.45);
		else
			texture = lf_assets_get_texture(assets, sight->archive, sight->record, 0, TRUE, NULL);
		if (texture == NULL ||
		    !lf_assets_get_billboard_size(assets, sight->archive, sight->record, &width, &height, NULL))
			continue;
		material = (guint)sight->kind;
		lrg_billboard_batch_set_material_texture(view->batch, material, texture);
		position.x = sight->position[0];
		position.y = sight->position[1];
		position.z = sight->position[2];
		index = lrg_billboard_batch_add(view->batch, material, &position, width * sight->scale,
		                                height * sight->scale);
		if (sight->kind == LF_SPIRIT_SIGHT_HEALER) {
			lrg_billboard_batch_set_tint(view->batch, index, &healer_tint);
			lrg_billboard_batch_set_emissive(view->batch, index, TRUE);
		} else if (sight->kind == LF_SPIRIT_SIGHT_STONE) {
			lrg_billboard_batch_set_tint(view->batch, index, sight->home ? &home_tint : &stone_tint);
			lrg_billboard_batch_set_emissive(view->batch, index, TRUE);
		}
		drawn++;
	}
	if (drawn > 0) {
		camera.x = eye[0];
		camera.y = eye[1];
		camera.z = eye[2];
		lrg_billboard_batch_draw(view->batch, &camera);
	}

	/* --- the ghost's columns of light: the corpse, the healer --- */
	if (!ghost)
		return;
	column_style(&style);
	for (i = 0; i < sights->len; i++) {
		const LfSpiritSight *sight;
		LrgBeaconShape shape;

		sight = (const LfSpiritSight *)g_ptr_array_index(sights, i);
		if (sight->kind == LF_SPIRIT_SIGHT_STONE && !sight->home)
			continue;
		if (!lrg_beacon_compute(&style, eye, sight->position, 0.0, &shape))
			continue;
		if (sight->kind == LF_SPIRIT_SIGHT_CORPSE)
			lrg_beacon_draw(&shape, 235, 240, 255);
		else
			lrg_beacon_draw(&shape, 150, 205, 255);
	}
}

void
lf_spirit_release_gpu(LfSpirit *self)
{
	g_return_if_fail(LF_IS_SPIRIT(self));

	lf_spirit_set_view_private(self, NULL, NULL);
}
