/*
 * lf-poses.c - sleepers lying in their beds, patrons sitting on seats
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The gaps unit (G2).  Daggerfall has no lying or sitting billboards, so
 * the poses are procedural on the people's own flats (no new art):
 *
 *   lying    the person's billboard texture on a horizontal quad (a
 *            cutout mesh of our own) laid along the bed's long side on
 *            its top, head at the bed's head (lf_living_lying_mesh(),
 *            lf_living_place_lying());
 *   sitting  the upright billboard with its base sunk into the seat
 *            (a chair's or a bench's top, found by a ray down a seat's
 *            height above the floor, lf_living_find_seat()): the legs
 *            go behind the seat and the table, the body sits on it.
 *
 * Used by the people of the town (lf-npc-manager.c) under
 * living.schedules.  See docs/living/day-plans.org.
 */

#include "librefall.h"
#include "living/lf-living-private.h"
#include "formats/lf-mesh-private.h"

#include <math.h>
#include <string.h>

/* a seat's top lies this far above the floor (chairs, benches, stools) */
#define SEAT_LOW   (0.30f)
#define SEAT_HIGH  (0.70f)

/* a bed's top: at most this far above the floor (a bed without one found: half a metre) */
#define BED_HIGH    (1.2f)
#define BED_DEFAULT (0.5f)

/* a lying person floats this little above the bed (no fighting with the blanket) */
#define LYING_LIFT (0.04f)

/* the share of a seated billboard sunk below the seat's top */
#define SIT_SINK (0.38f)

GArray *
lf_living_collect_bed_poses(
	LfRmbBlock *block,
	guint       record
){
	const LfRmbModelRecord *models;
	GArray *beds;
	guint n;
	guint i;

	beds = g_array_new(FALSE, TRUE, sizeof(LfLivingBed));
	if (block == NULL)
		return beds;
	models = lf_rmb_block_get_models(block, record, LF_RMB_BLOCK_PART_INTERIOR, &n);
	for (i = 0; models != NULL && i < n; i++) {
		LfLivingBed bed;

		if (!lf_day_plan_is_bed_model(models[i].model_id_num))
			continue;
		bed.at[0] = (gfloat)models[i].x_pos * LF_WORLD_SCALE;
		bed.at[1] = 0.0f;
		bed.at[2] = -(gfloat)models[i].z_pos * LF_WORLD_SCALE;
		/* Daggerfall's rotation: 2048 to the turn (engine yaw: mirrored Z) */
		bed.yaw = -(gfloat)models[i].y_rotation * 360.0f / 2048.0f;
		bed.model = models[i].model_id_num;
		g_array_append_val(beds, bed);
	}
	return beds;
}

/* the height of the first surface a ray down from @top meets within @depth, FALSE for none */
static gboolean
surface_below(
	LfCollisionWorld *collision,
	const gfloat     *top,
	gfloat            depth,
	gfloat           *out_y
){
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LfCollisionHit hit;

	if (collision == NULL || !lf_collision_world_raycast(collision, top, down, depth, &hit))
		return FALSE;
	*out_y = top[1] - hit.distance;
	return TRUE;
}

gboolean
lf_living_find_seat(
	LfCollisionWorld *collision,
	const gfloat     *at,
	gfloat            floor_y,
	gfloat           *out_seat_y
){
	gfloat top[3];
	gfloat y;

	g_return_val_if_fail(at != NULL, FALSE);

	top[0] = at[0];
	top[1] = floor_y + SEAT_HIGH + 0.05f;
	top[2] = at[2];
	if (!surface_below(collision, top, SEAT_HIGH + 0.4f, &y))
		return FALSE;
	if (y - floor_y < SEAT_LOW || y - floor_y > SEAT_HIGH)
		return FALSE;
	if (out_seat_y != NULL)
		*out_seat_y = y;
	return TRUE;
}

gfloat
lf_living_bed_top(
	LfCollisionWorld *collision,
	const gfloat     *bed,
	gfloat            floor_y
){
	gfloat top[3];
	gfloat y;

	g_return_val_if_fail(bed != NULL, floor_y + BED_DEFAULT);

	top[0] = bed[0];
	top[1] = floor_y + BED_HIGH;
	top[2] = bed[2];
	if (surface_below(collision, top, BED_HIGH + 0.3f, &y) && y > floor_y + 0.1f && y <= floor_y + BED_HIGH)
		return y;
	return floor_y + BED_DEFAULT;
}

gfloat
lf_living_bed_long_yaw(
	LfAssets          *assets,
	const LfLivingBed *bed
){
	LfMesh *mesh;
	gfloat min[3];
	gfloat max[3];

	g_return_val_if_fail(bed != NULL, 0.0f);

	mesh = assets != NULL ? lf_assets_get_mesh(assets, bed->model, NULL) : NULL;
	if (mesh == NULL)
		return bed->yaw;
	lf_mesh_get_bounds(mesh, min, max);
	/* the quad lies along local Z: a bed long in X turns a quarter */
	return max[0] - min[0] > max[2] - min[2] ? bed->yaw + 90.0f : bed->yaw;
}

gfloat
lf_living_sit_height(
	gfloat seat_y,
	gfloat billboard_height
){
	return seat_y - billboard_height * SIT_SINK;
}

/* one vertex of the quad in Daggerfall's model space (Y down, Z mirrored, x40) */
static void
quad_point(
	LfMeshPoint *p,
	gfloat       x,
	gfloat       z,
	gfloat       u,
	gfloat       v
){
	p->x = x * 40.0f;
	p->y = 0.0f;
	p->z = -z * 40.0f;
	p->nx = 0.0f;
	p->ny = -1.0f;       /* up, in Daggerfall's Y-down space */
	p->nz = 0.0f;
	p->u = u;
	p->v = v;
}

LfMesh *
lf_living_lying_mesh(
	LfAssets  *assets,
	guint      archive,
	guint      record,
	GError   **error
){
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *key = NULL;
	static const guint8 white[4] = { 255, 255, 255, 255 };
	LfMeshPoint face[4];
	LfMesh *mesh;
	gfloat width;
	gfloat height;
	guint submesh;

	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);

	if (!lf_assets_get_billboard_size(assets, archive, record, &width, &height, error))
		return NULL;
	image = lf_assets_load_texture_image(assets, archive, record, 0, TRUE, error);
	if (image == NULL)
		return NULL;
	mesh = lf_mesh_new(0, 0.0f);
	key = g_strdup_printf("librefall:lying:%u:%u", archive, record);
	submesh = lf_mesh_submesh_for_image(mesh, key, image, white, TRUE);
	/*
	 * Local space: the quad lies flat at y 0, the feet at -Z, the head at
	 * +Z (the billboard's top), its width across X; the texture's top row
	 * (v 0) at the head, both faces drawn (the second wound the other way)
	 */
	quad_point(&face[0], -width * 0.5f, -height * 0.5f, 0.0f, 1.0f);
	quad_point(&face[1], width * 0.5f, -height * 0.5f, 1.0f, 1.0f);
	quad_point(&face[2], width * 0.5f, height * 0.5f, 1.0f, 0.0f);
	quad_point(&face[3], -width * 0.5f, height * 0.5f, 0.0f, 0.0f);
	lf_mesh_add_face(mesh, submesh, face, 4);
	{
		LfMeshPoint back[4];
		guint k;

		for (k = 0; k < 4; k++) {
			back[k] = face[3 - k];
			back[k].ny = 1.0f;
		}
		lf_mesh_add_face(mesh, submesh, back, 4);
	}
	return mesh;
}

gint
lf_living_place_lying(
	LfScene           *scene,
	LfMesh            *mesh,
	const LfLivingBed *bed,
	gfloat             top_y,
	GError           **error
){
	LfTransform unity;
	LfTransform engine;
	gfloat pos[3];
	gfloat rot[3];

	g_return_val_if_fail(LF_IS_SCENE(scene), -1);
	g_return_val_if_fail(mesh != NULL && bed != NULL, -1);

	/* Unity space (Z mirrored) turned about Y by the bed's yaw */
	pos[0] = bed->at[0];
	pos[1] = top_y + LYING_LIFT;
	pos[2] = -bed->at[2];
	rot[0] = 0.0f;
	rot[1] = -bed->yaw;
	rot[2] = 0.0f;
	lf_transform_unity_trs(pos, rot, NULL, &unity);
	lf_transform_from_unity(&unity, &engine);
	return lf_scene_add_model_mesh(scene, mesh, &engine, FALSE, error);
}
