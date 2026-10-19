/*
 * lf-steeds-draw.c - the steeds in the 3D view: horses as Daggerfall's
 * horse billboard in their coat, wagons as our own procedural model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/steeds.org, "Presentation").  A horse is
 * TEXTURE.201 record 0 of the player's own data, recoloured through its
 * coat's palette (lf_horse_coat_recolour_palette()) when the textures
 * are uploaded, its four frames walked while it moves.  Wagons are drawn
 * by lf_wagon_model_draw() (gaps G8): a bed with boards, spoked wheels that
 * turn, a tongue, the caravan's canvas roof and a rope harness to the horse
 * in front.  Ridden steeds are not drawn (the riding view shows them).
 */

#include "librefall.h"
#include "steeds/lf-steeds-private.h"
#include "steeds/lf-wagon-model-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define HORSE_ARCHIVE (201)
#define HORSE_RECORD  (0)
#define HORSE_FRAMES  (4)
#define FRAME_SECONDS (0.15)

static void
wagon_state_free(gpointer data)
{
	lf_wagon_state_clear((LfWagonState *)data);
	g_free(data);
}

typedef struct {
	LrgBillboardBatch *batch;      /* owned */
	GHashTable        *textures;   /* coat * HORSE_FRAMES + frame + 1 -> GrlTexture */
	GHashTable        *last;       /* id -> gfloat[3], where it was drawn */
	GHashTable        *wagons;     /* id -> LfWagonState: wheels and harness (gaps G8) */
	gdouble            clock;
	gint               frame;
} SteedsView;

static void
view_free(gpointer data)
{
	SteedsView *view;

	view = (SteedsView *)data;
	g_clear_object(&view->batch);
	g_clear_pointer(&view->textures, g_hash_table_unref);
	g_clear_pointer(&view->last, g_hash_table_unref);
	g_clear_pointer(&view->wagons, g_hash_table_unref);
	g_free(view);
}

static SteedsView *
view_of(LfSteeds *self)
{
	SteedsView *view;

	if (self->view == NULL) {
		view = g_new0(SteedsView, 1);
		view->textures = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_object_unref);
		view->last = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
		view->wagons = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, wagon_state_free);
		self->view = view;
		self->view_free = view_free;
	}
	return (SteedsView *)self->view;
}

/* the horse's frame in @coat, uploaded once */
static GrlTexture *
coat_texture(
	SteedsView  *view,
	LfAssets    *assets,
	LfHorseCoat  coat,
	guint        frame
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfIndexedImage) indexed = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) image = NULL;
	LfTextureFile *file;
	LfPalette *base;
	GrlTexture *texture;
	guint key;

	key = (guint)coat * HORSE_FRAMES + frame + 1;
	texture = (GrlTexture *)g_hash_table_lookup(view->textures, GUINT_TO_POINTER(key));
	if (texture != NULL)
		return texture;

	/* the game's own horse: whatever replaces it (mods) applies */
	if (coat == LF_HORSE_COAT_BAY) {
		texture = lf_assets_get_texture(assets, HORSE_ARCHIVE, HORSE_RECORD, frame, TRUE, &error);
		if (texture == NULL)
			return NULL;
		g_hash_table_insert(view->textures, GUINT_TO_POINTER(key), g_object_ref(texture));
		return texture;
	}

	/* a coat: the classic frame through the recoloured palette */
	file = lf_assets_get_texture_file(assets, HORSE_ARCHIVE, &error);
	base = file != NULL ? lf_assets_get_palette(assets, &error) : NULL;
	indexed = base != NULL ? lf_texture_file_get_frame(file, HORSE_RECORD, frame, &error) : NULL;
	if (indexed == NULL) {
		g_debug("steeds: no horse art: %s", error != NULL ? error->message : "?");
		return NULL;
	}
	palette = lf_horse_coat_recolour_palette(base, coat);
	if (palette == NULL)
		return NULL;
	rgba = lf_indexed_image_to_rgba(indexed, palette, LF_TRANSPARENT_INDEX);
	image = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
	                                  (gint)lf_indexed_image_get_height(indexed),
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
	texture = image != NULL ? grl_texture_new_from_image(image) : NULL;
	if (texture == NULL)
		return NULL;
	g_hash_table_insert(view->textures, GUINT_TO_POINTER(key), texture);
	return texture;
}

/*
 * puller_of:
 * The horse standing nearest the wagon's hitch, not ridden and within
 * 7 m of it: the one the harness runs to.  FALSE when none.
 */
static gboolean
puller_of(
	LfSteeds      *self,
	const LfSteed *wagon,
	const gfloat  *hitch,
	gfloat        *out_feet
){
	gfloat best;
	gboolean found;
	guint i;

	best = 7.0f * 7.0f;
	found = FALSE;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *horse;
		gfloat feet[3];
		gfloat dx;
		gfloat dz;
		gfloat d;

		horse = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (horse == wagon || horse->kind != LF_STEED_KIND_HORSE ||
		    horse->state == LF_STEED_STATE_RIDDEN || !lf_steeds_resolve(self, horse, feet))
			continue;
		dx = feet[0] - hitch[0];
		dz = feet[2] - hitch[2];
		d = dx * dx + dz * dz;
		if (d < best) {
			best = d;
			memcpy(out_feet, feet, sizeof(gfloat) * 3);
			found = TRUE;
		}
	}
	return found;
}

void
lf_steeds_draw(
	LfSteeds     *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       delta
){
	SteedsView *view;
	GrlVector3 camera;
	gfloat width;
	gfloat height;
	guint i;
	gboolean any_moving;

	g_return_if_fail(LF_IS_STEEDS(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	if (!lf_steeds_is_enabled(self) || !lf_steeds_player_outside(self, NULL))
		return;
	view = view_of(self);
	if (view->batch == NULL)
		view->batch = lrg_billboard_batch_new();
	lrg_billboard_batch_clear(view->batch);
	if (!lf_assets_get_billboard_size(assets, HORSE_ARCHIVE, HORSE_RECORD, &width, &height, NULL)) {
		width = 2.4f;
		height = 2.2f;
	}

	/* a shared walk cycle while any horse moves */
	view->clock += MAX(delta, 0.0);
	while (view->clock >= FRAME_SECONDS) {
		view->clock -= FRAME_SECONDS;
		view->frame = (view->frame + 1) % HORSE_FRAMES;
	}
	any_moving = FALSE;
	for (i = 0; i < self->steeds->len; i++) {
		LfSteed *steed;
		gfloat feet[3];
		gfloat *last;
		gboolean moved;

		steed = (LfSteed *)g_ptr_array_index(self->steeds, i);
		if (steed->state == LF_STEED_STATE_RIDDEN || !lf_steeds_resolve(self, steed, feet))
			continue;
		last = (gfloat *)g_hash_table_lookup(view->last, GUINT_TO_POINTER(steed->id));
		moved = last != NULL && (fabsf(last[0] - feet[0]) + fabsf(last[2] - feet[2])) > 0.01f;
		if (last == NULL) {
			last = g_new(gfloat, 3);
			g_hash_table_insert(view->last, GUINT_TO_POINTER(steed->id), last);
		}
		memcpy(last, feet, sizeof(gfloat) * 3);

		if (steed->kind == LF_STEED_KIND_WAGON) {
			LfWagonPose pose;
			LfWagonState *state;
			gfloat left[3];
			gfloat right[3];
			gfloat hitch[3];
			gfloat puller[3];
			guint k;

			/* gaps G8: our own wagon model, the wheels turning with the
			 * distance and a rope harness to the horse standing in front */
			memcpy(pose.feet, feet, sizeof(pose.feet));
			pose.heading = (gfloat)steed->heading;
			pose.size = steed->size;
			pose.ruined = steed->condition <= 0.0;
			state = (LfWagonState *)g_hash_table_lookup(view->wagons, GUINT_TO_POINTER(steed->id));
			if (state == NULL) {
				state = g_new0(LfWagonState, 1);
				g_hash_table_insert(view->wagons, GUINT_TO_POINTER(steed->id), state);
			}
			lf_wagon_model_hitch_points(&pose, left, right);
			for (k = 0; k < 3; k++)
				hitch[k] = (left[k] + right[k]) * 0.5f;
			lf_wagon_model_draw(&pose, state, puller_of(self, steed, hitch, puller) ? puller : NULL,
			                    height, delta);
		} else {
			GrlTexture *texture;
			GrlVector3 position;
			guint frame;
			guint material;

			frame = moved ? (guint)view->frame : 0u;
			any_moving = any_moving || moved;
			texture = coat_texture(view, assets, steed->coat, frame);
			if (texture == NULL)
				continue;
			material = (guint)steed->coat * HORSE_FRAMES + frame;
			lrg_billboard_batch_set_material_texture(view->batch, material, texture);
			position.x = feet[0];
			position.y = feet[1];
			position.z = feet[2];
			lrg_billboard_batch_add(view->batch, material, &position, width, height);
		}
	}
	if (!any_moving)
		view->clock = 0.0;
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	/* gaps G8: receives the sun's shadows and casts next frame */
	lf_lighting_billboard_actor(view->batch);
	lrg_billboard_batch_draw(view->batch, &camera);
}

void
lf_steeds_release_gpu(LfSteeds *self)
{
	g_return_if_fail(LF_IS_STEEDS(self));

	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
}
