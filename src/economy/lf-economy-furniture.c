/*
 * lf-economy-furniture.c - the shelves and private containers of interiors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.5 (m6-economy).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Internal/DaggerfallInterior.cs (AddFurnitureAction with its
 * shopShelvesObjectGroupIndices, houseContainerObjectGroup and
 * houseContainerObjectGroupIndices, MakeHouseContainer, the furniture
 * load id) and the prop placement of AddModels.
 *
 * M2's interior builder leaves furniture actions to gameplay; the
 * economy finds them again in the building's RMB records: a prop model
 * 41000 + i is a shelf when i is a shelf index (goods in shops, the
 * player's own storage in an owned house) and a private container when
 * its model id / 100 is 418 or i is a house container index.  Library,
 * guild hall and temple shelves are bookshelves (the book reader's).
 * Each piece's bounds are its mesh's bounds placed as the builder
 * places the model, so a hit of the activation ray on the model lands
 * inside them.  See docs/economy/furniture.org.
 */

#include "librefall.h"
#include "economy/lf-economy-private.h"

/* DaggerfallInterior.posMask: 10 bits of each doubled coordinate */
#define POS_MASK (0x3ffu)

/*
 * lf_economy_furniture_kind:
 * AddFurnitureAction's decision for one model.
 */
gint
lf_economy_furniture_kind(
	guint32  model_id,
	gint     building_type,
	gboolean owned
){
	gint base;
	gint index;

	base = lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "furniture-model-base", 41000);
	index = (gint)model_id - base;

	/* --- shelves --- */
	if (lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "shelf-indices", index)) {
		if (lf_economy_is_shop_type(building_type))
			return (gint)LF_CONTAINER_KIND_SHOP_SHELVES;
		if (building_type == LF_BUILDING_TYPE_LIBRARY || building_type == LF_BUILDING_TYPE_GUILD_HALL ||
		    building_type == LF_BUILDING_TYPE_TEMPLE)
			return -1;
		if (owned)
			return (gint)LF_CONTAINER_KIND_HOUSE_CONTAINER;
		return -1;
	}

	/* --- generic furniture is private property --- */
	if ((gint)(model_id / 100u) == lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "house-container-group", 418) ||
	    lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "house-container-indices", index))
		return (gint)LF_CONTAINER_KIND_HOUSE_CONTAINER;
	return -1;
}

gboolean
lf_economy_furniture_is_bookshelf(
	guint32  model_id,
	gint     building_type
){
	gint base;

	base = lf_economy_table_int(LF_ECONOMY_SHOPS_TABLE, "furniture-model-base", 41000);
	return lf_economy_table_contains(LF_ECONOMY_SHOPS_TABLE, "shelf-indices", (gint)model_id - base) &&
	       (building_type == LF_BUILDING_TYPE_LIBRARY || building_type == LF_BUILDING_TYPE_GUILD_HALL ||
	        building_type == LF_BUILDING_TYPE_TEMPLE);
}

/* buildingKey << 30 | (x << 1 & mask) << 20 | (y << 1 & mask) << 10 | (z << 1 & mask) */
guint64
lf_economy_furniture_load_id(
	gint building_key,
	gint x_pos,
	gint y_pos,
	gint z_pos
){
	return ((guint64)(guint32)building_key << 30) |
	       ((guint64)(((guint32)x_pos << 1) & POS_MASK) << 20) |
	       ((guint64)(((guint32)y_pos << 1) & POS_MASK) << 10) |
	       (guint64)(((guint32)z_pos << 1) & POS_MASK);
}

/* grows @lo / @hi by the engine point of a Unity-space point */
static void
grow(
	gfloat       *lo,
	gfloat       *hi,
	const gfloat *unity
){
	gfloat engine[3];
	gint axis;

	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
	for (axis = 0; axis < 3; axis++) {
		lo[axis] = MIN(lo[axis], engine[axis]);
		hi[axis] = MAX(hi[axis], engine[axis]);
	}
}

/*
 * place:
 * The interior builder's prop placement (AddModels): props stand on
 * their lowest vertex (DFU's +YPos for props, kept verbatim), Unity
 * Euler rotation, the record's scale (0 means 1); the mesh's eight
 * bound corners (Daggerfall units: Unity vertex (x, -y, z) * scale)
 * through the model matrix give the engine bounds.
 */
static void
place(
	const LfRmbModelRecord *obj,
	LfMesh                 *mesh,
	LfEconomyFurniture     *out
){
	LfTransform local;
	gfloat pos[3];
	gfloat rot[3];
	gfloat scl[3];
	gfloat min[3];
	gfloat max[3];
	gint corner;

	lf_mesh_get_bounds(mesh, min, max);
	pos[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
	pos[1] = (gfloat)obj->y_pos * LF_WORLD_SCALE + max[1] * LF_WORLD_SCALE;
	pos[2] = (gfloat)obj->z_pos * LF_WORLD_SCALE;
	rot[0] = -(gfloat)obj->x_rotation / LF_BLOCKS_ROTATION_DIVISOR;
	rot[1] = -(gfloat)obj->y_rotation / LF_BLOCKS_ROTATION_DIVISOR;
	rot[2] = -(gfloat)obj->z_rotation / LF_BLOCKS_ROTATION_DIVISOR;
	scl[0] = obj->x_scale == 0.0f ? 1.0f : obj->x_scale;
	scl[1] = obj->y_scale == 0.0f ? 1.0f : obj->y_scale;
	scl[2] = obj->z_scale == 0.0f ? 1.0f : obj->z_scale;
	lf_transform_unity_trs(pos, rot, scl, &local);

	out->lo[0] = out->lo[1] = out->lo[2] = G_MAXFLOAT;
	out->hi[0] = out->hi[1] = out->hi[2] = -G_MAXFLOAT;
	for (corner = 0; corner < 8; corner++) {
		gfloat vertex[3];
		gfloat world[3];

		vertex[0] = ((corner & 1) ? max[0] : min[0]) * LF_WORLD_SCALE;
		vertex[1] = -((corner & 2) ? max[1] : min[1]) * LF_WORLD_SCALE;
		vertex[2] = ((corner & 4) ? max[2] : min[2]) * LF_WORLD_SCALE;
		lf_transform_apply(&local, vertex, world);
		grow(out->lo, out->hi, world);
	}
}

/* a metre box around the model's origin (no mesh to measure) */
static void
place_box(
	const LfRmbModelRecord *obj,
	LfEconomyFurniture     *out
){
	gfloat centre[3];
	gint axis;

	centre[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
	centre[1] = (gfloat)obj->y_pos * LF_WORLD_SCALE;
	centre[2] = -(gfloat)obj->z_pos * LF_WORLD_SCALE;
	for (axis = 0; axis < 3; axis++) {
		out->lo[axis] = centre[axis] - 0.5f;
		out->hi[axis] = centre[axis] + 0.5f;
	}
}

GArray *
lf_economy_collect_furniture(
	LfRmbBlock *block,
	guint       record,
	gint        building_key,
	gint        building_type,
	gboolean    owned,
	LfAssets   *assets
){
	const LfRmbModelRecord *models;
	GArray *out;
	guint n_models;
	guint i;

	g_return_val_if_fail(block != NULL, NULL);
	g_return_val_if_fail(assets == NULL || LF_IS_ASSETS(assets), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(LfEconomyFurniture));
	models = lf_rmb_block_get_models(block, record, LF_RMB_BLOCK_PART_INTERIOR, &n_models);
	for (i = 0; models != NULL && i < n_models; i++) {
		const LfRmbModelRecord *obj;
		LfEconomyFurniture piece;
		LfMesh *mesh;
		gint kind;

		obj = &models[i];
		if (obj->object_type != LF_INTERIOR_PROP_OBJECT_TYPE)
			continue;
		kind = lf_economy_furniture_kind(obj->model_id_num, building_type, owned);
		piece.bookshelf = kind < 0 && lf_economy_furniture_is_bookshelf(obj->model_id_num, building_type);
		if (kind < 0 && !piece.bookshelf)
			continue;

		piece.load_id = lf_economy_furniture_load_id(building_key, obj->x_pos, obj->y_pos, obj->z_pos);
		piece.kind = kind >= 0 ? (LfContainerKind)kind : LF_CONTAINER_KIND_HOUSE_CONTAINER;
		piece.model_id = obj->model_id_num;
		mesh = NULL;
		if (assets != NULL) {
			g_autoptr(GError) error = NULL;

			mesh = lf_assets_get_mesh(assets, obj->model_id_num, &error);
			if (mesh == NULL)
				g_debug("economy: furniture model %u: %s", obj->model_id_num, error->message);
		}
		/* layout from the original model even when a mod replaced it */
		if (mesh != NULL)
			place(obj, lf_mesh_get_original(mesh), &piece);
		else
			place_box(obj, &piece);
		g_array_append_val(out, piece);
	}
	return out;
}
