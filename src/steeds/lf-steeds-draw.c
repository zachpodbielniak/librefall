/*
 * lf-steeds-draw.c - the steeds in the 3D view: horses as Daggerfall's
 * horse billboard in their coat, wagons as plain wooden boxes
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M10 unit U10.3 (docs/steeds/steeds.org, "Presentation").  A horse is
 * TEXTURE.201 record 0 of the player's own data, recoloured through its
 * coat's palette (lf_horse_coat_recolour_palette()) when the textures
 * are uploaded, its four frames walked while it moves.  Wagons are
 * placeholders drawn from boxes until a model of our own exists: a bed,
 * four wheels, and on the caravan a canvas roof.  Ridden steeds are not
 * drawn (the riding view shows them).
 */

#include "librefall.h"
#include "steeds/lf-steeds-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define HORSE_ARCHIVE (201)
#define HORSE_RECORD  (0)
#define HORSE_FRAMES  (4)
#define FRAME_SECONDS (0.15)

typedef struct {
	LrgBillboardBatch *batch;      /* owned */
	GHashTable        *textures;   /* coat * HORSE_FRAMES + frame + 1 -> GrlTexture */
	GHashTable        *last;       /* id -> gfloat[3], where it was drawn */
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

/* a box centred at @centre, @long_side along the facing's main axis */
static void
draw_box(
	const gfloat   *centre,
	gfloat          width,
	gfloat          height,
	gfloat          length,
	gboolean        along_x,
	const GrlColor *color
){
	GrlVector3 position;

	position.x = centre[0];
	position.y = centre[1];
	position.z = centre[2];
	if (along_x)
		grl_draw_cube(&position, length, height, width, color);
	else
		grl_draw_cube(&position, width, height, length, color);
}

/* the placeholder wagon: bed, wheels, the caravan's roof */
static void
draw_wagon(
	const LfSteed *wagon,
	const gfloat  *feet
){
	GrlColor wood = { 120, 82, 46, 255 };
	GrlColor dark = { 60, 40, 24, 255 };
	GrlColor canvas = { 214, 204, 170, 255 };
	gfloat length;
	gfloat width;
	gfloat centre[3];
	gfloat rad;
	gboolean along_x;
	gint i;

	length = wagon->size == LF_WAGON_SIZE_SMALL ? 2.2f : wagon->size == LF_WAGON_SIZE_MEDIUM ? 3.0f : 4.0f;
	width = wagon->size == LF_WAGON_SIZE_SMALL ? 1.4f : 1.8f;
	rad = (gfloat)wagon->heading * (gfloat)(G_PI / 180.0);
	along_x = fabsf(sinf(rad)) > fabsf(cosf(rad));
	if (wagon->condition <= 0.0) {
		wood.r = 90;
		wood.g = 70;
		wood.b = 55;
	}

	/* the bed */
	centre[0] = feet[0];
	centre[1] = feet[1] + 0.9f;
	centre[2] = feet[2];
	draw_box(centre, width, 0.5f, length, along_x, &wood);
	/* the wheels: dark slabs at the four corners */
	for (i = 0; i < 4; i++) {
		gfloat along;
		gfloat across;

		along = (i < 2 ? -0.35f : 0.35f) * length;
		across = (i % 2 == 0 ? -0.55f : 0.55f) * width;
		centre[1] = feet[1] + 0.45f;
		if (along_x) {
			centre[0] = feet[0] + along;
			centre[2] = feet[2] + across;
			draw_box(centre, 0.15f, 0.9f, 0.9f, TRUE, &dark);
		} else {
			centre[0] = feet[0] + across;
			centre[2] = feet[2] + along;
			draw_box(centre, 0.15f, 0.9f, 0.9f, FALSE, &dark);
		}
	}
	/* the caravan's canvas */
	if (lf_wagon_size_has_caravan(wagon->size)) {
		centre[0] = feet[0];
		centre[1] = feet[1] + 1.9f;
		centre[2] = feet[2];
		draw_box(centre, width * 0.95f, 1.5f, length * 0.9f, along_x, &canvas);
	}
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
			draw_wagon(steed, feet);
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
