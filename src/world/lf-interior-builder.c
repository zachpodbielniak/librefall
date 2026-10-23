/*
 * lf-interior-builder.c - lay out the inside of an RMB building
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Internal/DaggerfallInterior.cs
 * (AddModels, IsBadInteriorModel, AddFlats, AddLight, AddPeople,
 * AddActionDoors, AddSpawnPoints), MeshReader.LoadVertices (static door
 * detection) and Utility/GameObjectHelper.GetStaticDoors.
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * As in the exterior and dungeon builders, matrices are composed in
 * Unity space exactly as DFU writes them and converted once with
 * lf_transform_from_unity(); points are converted by negating Z.
 *
 * Scene geometry (M2, U2.2): every interior model also goes to the
 * scene's collision sink (ladder model 41409 tagged as a ladder), each
 * door face becomes an LF_SCENE_OBJECT_KIND_STATIC_DOOR (the way out)
 * and the action doors (models 9000-9004) become
 * LF_SCENE_OBJECT_KIND_DOOR scene objects instead of static models.
 *
 * Left to gameplay systems (see docs/world/interiors.org): furniture
 * actions (shop shelves, bookshelves, house containers), treasure loot
 * piles, ladder behaviour, swinging action doors (LfActionSystem),
 * static NPC behaviour and the "closed shop / owned house" rules that
 * hide people, quest NPC setup and custom model or flat replacements.
 *
 * Lights (M4, U4.6; DaggerfallInterior.AddLight): every lit light flat
 * records a scene light at the billboard centre moved by AddLight's
 * per-record offset, with the Interior light prefab's reach.  See
 * docs/world/lighting.org.
 */

#include "librefall.h"
#include "world/lf-scene-geometry-private.h"
#include "world/lf-lighting-private.h"

#include <math.h>
#include <string.h>

/* TEXTURE.199 editor flats used by interiors (DFU InteriorMarkerTypes) */
#define EDITOR_REST             (4)
#define EDITOR_ENTER            (8)
#define EDITOR_TREASURE         (19)
#define EDITOR_LADDER_BOTTOM    (21)
#define EDITOR_LADDER_TOP       (22)
/* Rosy's Resources: prison and prison-exit flats.  Not a Daggerfall
 * Unity marker name; the pack compares archive 199 records 13 and 14. */
#define EDITOR_PRISON           (13)
#define EDITOR_PRISON_EXIT      (14)

/* load id offsets of interior static doors: flagged so they never meet
 * a door record position (action doors use those, as DFU) */
#define STATIC_DOOR_OFFSET_FLAG (0x80000000u)

/* IsBadInteriorModel: the only model it ever filters */
#define BAD_STAIRS_MODEL        (31000)

G_DEFINE_ENUM_TYPE(LfBuildingType, lf_building_type,
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_ALCHEMIST, "alchemist"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE_FOR_SALE, "house-for-sale"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_ARMORER, "armorer"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_BANK, "bank"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_TOWN4, "town4"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_BOOKSELLER, "bookseller"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_CLOTHING_STORE, "clothing-store"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_FURNITURE_STORE, "furniture-store"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_GEM_STORE, "gem-store"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_GENERAL_STORE, "general-store"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_LIBRARY, "library"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_GUILD_HALL, "guild-hall"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_PAWN_SHOP, "pawn-shop"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_WEAPON_SMITH, "weapon-smith"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_TEMPLE, "temple"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_TAVERN, "tavern"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_PALACE, "palace"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE1, "house1"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE2, "house2"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE3, "house3"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE4, "house4"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE5, "house5"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_HOUSE6, "house6"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_TOWN23, "town23"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_SHIP, "ship"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_SPECIAL1, "special1"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_SPECIAL2, "special2"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_SPECIAL3, "special3"),
	G_DEFINE_ENUM_VALUE(LF_BUILDING_TYPE_SPECIAL4, "special4"))

/*
 * BadModel:
 * One block of IsBadInteriorModel: model 31000 overlaps the stairs in
 * the buildings whose bit is set in @buildings.  DFU keys the table by
 * BLOCKS.BSA index; the builder only has the block, so the names DFU
 * gives in its comments are used instead.
 */
typedef struct {
	const gchar *name;
	guint32      buildings;
} BadModel;

/* a marker position kept for later */
typedef struct {
	gfloat p[3];
} Point;

#define B(n) (1u << (n))

static const BadModel bad_models[] = {
	{ "ARMRGL01.RMB", B(1) },                       /* 51 */
	{ "GENRGM00.RMB", B(8) | B(9) | B(10) | B(11) },  /* 84 */
	{ "GENRGL01.RMB", B(2) | B(3) | B(4) },           /* 88 */
	{ "TVRNGL04.RMB", B(2) | B(5) | B(6) },           /* 96 */
	{ "FIGHGL00.RMB", B(1) },                       /* 106 */
	{ "RESIGL00.RMB", B(0) | B(1) | B(2) },           /* 154 */
	{ "RESIGL04.RMB", B(0) | B(1) | B(2) | B(3) },    /* 155 */
	{ "RESIGL03.RMB", B(0) | B(1) },                 /* 156 */
	{ "RESIGM01.RMB", B(6) | B(7) },                 /* 158 */
	{ "RENRGS00.RMB", B(0) },                       /* 159 */
	{ "TVRNGL02.RMB", B(5) | B(8) },                 /* 169 */
	{ "GENRBM00.RMB", B(2) | B(3) | B(4) | B(5) },    /* 388 */
	{ "LIBRBL00.RMB", B(2) },                       /* 502 */
	{ "CUSTGA07.RMB", B(1) | B(2) | B(12) },          /* 513 */
	{ "CUSTGA08.RMB", B(0) | B(5) | B(6) },           /* 514 */
	{ "CUSTGA10.RMB", B(0) },                       /* 516 */
	{ "CUSTGA11.RMB", B(10) },                      /* 534 */
	{ "CUSTGA13.RMB", B(5) },                       /* 537 */
	{ "CUSTGA34.RMB", B(12) },                      /* 538 */
	{ "CUSTGA32.RMB", B(10) | B(12) },               /* 574 */
	{ "CUSTGA29.RMB", B(12) | B(13) },               /* 575 */
	{ "RESIBL02.RMB", B(7) | B(8) },                 /* 597 */
	{ "RESIBM01.RMB", B(6) | B(7) },                 /* 601 */
	{ "RESIGL02.RMB", B(7) | B(8) },                 /* 680 */
	{ "CUSTAA02.RMB", B(0) | B(1) | B(2) | B(3) },    /* 697 */
	{ "ARMRBL01.RMB", B(1) },                       /* 1195 */
	{ "CUSTGA05.RMB", B(1) | B(2) | B(3) | B(4) }     /* 1278 */
};

#undef B

/* IsBadInteriorModel */
static gboolean
is_bad_model(
	LfRmbBlock *block,
	guint       building,
	guint32     model_id
){
	const gchar *name;
	guint i;

	if (model_id != BAD_STAIRS_MODEL || building >= 32)
		return FALSE;

	name = lf_rmb_block_get_name(block);
	if (name == NULL)
		return FALSE;

	for (i = 0; i < G_N_ELEMENTS(bad_models); i++) {
		if (g_ascii_strcasecmp(name, bad_models[i].name) == 0)
			return (bad_models[i].buildings & (1u << building)) != 0;
	}
	return FALSE;
}

/* Unity-space point (already scaled) -> engine point */
static void
unity_to_engine(
	const gfloat *unity,
	gfloat       *engine
){
	engine[0] = unity[0];
	engine[1] = unity[1];
	engine[2] = -unity[2];
}

/* a record position (x, -y, z) * GlobalScale, straight to engine space */
static void
record_to_engine(
	gint32  x,
	gint32  y,
	gint32  z,
	gfloat *engine
){
	gfloat unity[3];

	unity[0] = (gfloat)x * LF_WORLD_SCALE;
	unity[1] = -(gfloat)y * LF_WORLD_SCALE;
	unity[2] = (gfloat)z * LF_WORLD_SCALE;
	unity_to_engine(unity, engine);
}

/* the block name used for load ids */
static const gchar *
load_scope(LfRmbBlock *block)
{
	const gchar *name;

	name = lf_rmb_block_get_name(block);
	return name != NULL ? name : "RMB";
}

/*
 * add_mesh:
 * A static interior model: drawn and collided with, in the space the
 * Unity-space matrix @unity_world places it.
 */
static gboolean
add_mesh(
	LfScene            *scene,
	LfMesh             *mesh,
	guint32             model_id,
	const LfTransform  *unity_world,
	GError            **error
){
	LfTransform engine;

	lf_transform_from_unity(unity_world, &engine);
	return lf_scene_geometry_add_static_mesh(scene, mesh, model_id, &engine, TRUE, error);
}

/*
 * add_static_doors:
 * Each face of a door submesh is one door (MeshReader); its centre is
 * the midpoint of the face's points 0 and 2 in model space
 * (GameObjectHelper.GetStaticDoors), carried into the interior by the
 * model matrix.  Interior static doors lead outside, so they are
 * recorded as enter markers and become static door scene objects
 * without a building key (lf_world_exit_interior() uses them).
 */
static void
add_static_doors(
	LfScene            *scene,
	LfRmbBlock         *block,
	guint               building,
	guint               model_index,
	LfMesh             *mesh,
	const LfTransform  *unity_world
){
	LfTransform engine;
	LfStaticDoorType type;
	guint s;

	/* the original's door faces, as lf_scene_geometry_add_static_doors() */
	mesh = lf_mesh_get_original(mesh);
	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		const guint *faces;
		guint archive;
		guint record;
		guint n_points;
		guint n_faces;
		guint first;
		guint f;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		if (!lf_scene_geometry_door_type(archive, record, &type))
			continue;

		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		faces = lf_mesh_get_submesh_faces(mesh, s, &n_faces);
		first = 0;
		for (f = 0; f < n_faces; f++) {
			gfloat centre[3];
			gfloat world[3];
			gfloat engine_pos[3];

			if (faces[f] >= 3 && first + faces[f] <= n_points) {
				const LfMeshPoint *p0;
				const LfMeshPoint *p2;

				p0 = &pts[first];
				p2 = &pts[first + 2];
				centre[0] = (p0->x + p2->x) / 2.0f * LF_WORLD_SCALE;
				centre[1] = -(p0->y + p2->y) / 2.0f * LF_WORLD_SCALE;
				centre[2] = (p0->z + p2->z) / 2.0f * LF_WORLD_SCALE;
				lf_transform_apply(unity_world, centre, world);
				unity_to_engine(world, engine_pos);
				lf_scene_add_marker(scene, LF_SCENE_MARKER_ENTER, engine_pos);
			}
			first += faces[f];
		}
	}

	lf_transform_from_unity(unity_world, &engine);
	lf_scene_geometry_add_static_doors(scene, mesh, &engine, load_scope(block), building,
	                                   STATIC_DOOR_OFFSET_FLAG | ((guint32)model_index << 8),
	                                   NULL, NULL);
}

/*
 * add_windows:
 * M14 (U14.1): every window face of an interior model (the textures
 * lf_assets_is_exterior_window() names; DaggerfallInterior disables
 * their glow) is recorded with its centre and face normal in engine
 * space, for the interior lighting rules' daylight
 * (lf_lighting_scene_add_window()).
 */
static void
add_windows(
	LfScene            *scene,
	LfMesh             *mesh,
	const LfTransform  *unity_world
){
	guint s;

	mesh = lf_mesh_get_original(mesh);
	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		const guint *faces;
		guint archive;
		guint record;
		guint n_points;
		guint n_faces;
		guint first;
		guint f;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		if (!lf_assets_is_exterior_window(archive, record))
			continue;
		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		faces = lf_mesh_get_submesh_faces(mesh, s, &n_faces);
		first = 0;
		for (f = 0; f < n_faces; f++) {
			gfloat centre[3] = { 0.0f, 0.0f, 0.0f };
			gfloat tip[3];
			gfloat world[3];
			gfloat world_tip[3];
			gfloat engine_centre[3];
			gfloat engine_tip[3];
			gfloat normal[3];
			gfloat len;
			guint v;
			guint k;

			if (faces[f] < 3 || first + faces[f] > n_points) {
				first += faces[f];
				continue;
			}
			/* the centre and face normal in Unity space, scaled */
			for (v = 0; v < faces[f]; v++) {
				centre[0] += pts[first + v].x;
				centre[1] += -pts[first + v].y;
				centre[2] += pts[first + v].z;
			}
			for (k = 0; k < 3; k++)
				centre[k] = centre[k] / (gfloat)faces[f] * LF_WORLD_SCALE;
			tip[0] = centre[0] + pts[first].nx;
			tip[1] = centre[1] - pts[first].ny;
			tip[2] = centre[2] + pts[first].nz;
			lf_transform_apply(unity_world, centre, world);
			lf_transform_apply(unity_world, tip, world_tip);
			unity_to_engine(world, engine_centre);
			unity_to_engine(world_tip, engine_tip);
			for (k = 0; k < 3; k++)
				normal[k] = engine_tip[k] - engine_centre[k];
			len = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
			if (len > 1e-6f) {
				for (k = 0; k < 3; k++)
					normal[k] /= len;
				lf_lighting_scene_add_window(scene, engine_centre, normal);
			}
			first += faces[f];
		}
	}
}

/* --- models (AddModels) --- */

static gboolean
add_models(
	LfScene     *scene,
	LfRmbBlock  *block,
	guint        building,
	GError     **error
){
	g_autoptr(GError) failure = NULL;
	const LfRmbModelRecord *models;
	LfAssets *assets;
	guint n_models;
	guint m;

	assets = lf_scene_get_assets(scene);
	models = lf_rmb_block_get_models(block, building, LF_RMB_BLOCK_PART_INTERIOR, &n_models);
	for (m = 0; m < n_models; m++) {
		const LfRmbModelRecord *obj;
		LfMesh *mesh;
		gfloat pos[3];
		gfloat rot[3];
		gfloat scl[3];
		LfTransform local;

		obj = &models[m];
		if (is_bad_model(block, building, obj->model_id_num))
			continue;

		mesh = lf_assets_get_mesh(assets, obj->model_id_num, &failure);
		if (mesh == NULL) {
			/* a mod's model no ARCH3D has is left out, not the building */
			if (lf_assets_skip_missing_model(assets, obj->model_id_num, failure)) {
				g_clear_error(&failure);
				continue;
			}
			g_propagate_error(error, g_steal_pointer(&failure));
			return FALSE;
		}

		if (obj->object_type == LF_INTERIOR_PROP_OBJECT_TYPE) {
			gfloat min[3];
			gfloat max[3];

			/* props stand on their lowest vertex.  Unity vertices are
			 * (x, -y, z) * scale, so the lowest Unity Y is
			 * -max(y) * scale.  DFU uses +YPos here (not -YPos as
			 * everywhere else); kept verbatim */
			lf_mesh_get_bounds(lf_mesh_get_original(mesh), min, max);
			pos[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
			pos[1] = (gfloat)obj->y_pos * LF_WORLD_SCALE + max[1] * LF_WORLD_SCALE;
			pos[2] = (gfloat)obj->z_pos * LF_WORLD_SCALE;
		} else {
			pos[0] = (gfloat)obj->x_pos * LF_WORLD_SCALE;
			pos[1] = -(gfloat)obj->y_pos * LF_WORLD_SCALE;
			pos[2] = (gfloat)obj->z_pos * LF_WORLD_SCALE;
		}

		rot[0] = -(gfloat)obj->x_rotation / LF_BLOCKS_ROTATION_DIVISOR;
		rot[1] = -(gfloat)obj->y_rotation / LF_BLOCKS_ROTATION_DIVISOR;
		rot[2] = -(gfloat)obj->z_rotation / LF_BLOCKS_ROTATION_DIVISOR;

		/* RMBLayout.GetModelScaleVector: zero means 1 */
		scl[0] = obj->x_scale == 0.0f ? 1.0f : obj->x_scale;
		scl[1] = obj->y_scale == 0.0f ? 1.0f : obj->y_scale;
		scl[2] = obj->z_scale == 0.0f ? 1.0f : obj->z_scale;
		lf_transform_unity_trs(pos, rot, scl, &local);

		if (!add_mesh(scene, mesh, obj->model_id_num, &local, error))
			return FALSE;
		add_static_doors(scene, block, building, m, mesh, &local);
		add_windows(scene, mesh, &local);
	}
	return TRUE;
}

/* --- flats (AddFlats, AddLight) --- */

/*
 * light_offset:
 * AddLight moves the light from the billboard centre by a per-record
 * amount (Unity units == engine units); @height is the billboard height.
 */
static gfloat
light_offset(
	gint   record,
	gfloat height
){
	switch (record) {
	case 0:     /* bowl with fire */
		return -0.1f;
	case 2:     /* skull candle */
	case 3:     /* candle */
		return 0.1f;
	case 5:     /* candleholder with 3 candles */
		return 0.15f;
	case 6:     /* skull torch */
		return 0.6f;
	case 9:     /* metallic chandelier, burning */
		return 0.4f;
	case 11:    /* candle in lamp */
		return -0.4f;
	case 13:    /* round lamp */
		return -0.35f;
	case 14:    /* standing lantern */
	case 15:    /* standing lantern round */
		return height / 2.0f;
	case 17:    /* mounted torch 1 */
		return 0.2f;
	case 20:    /* brazier torch */
		return 0.6f;
	case 21:    /* standing candle */
		return height / 2.4f;
	case 22:    /* round lantern, medium chain */
		return -0.5f;
	case 24:    /* lantern, long chain */
		return -1.85f;
	case 25:    /* lantern, medium chain */
		return -1.0f;
	case 27:    /* lantern, no chain */
		return -0.02f;
	default:
		return 0.0f;
	}
}

static gboolean
add_flats(
	LfScene     *scene,
	LfRmbBlock  *block,
	guint        building,
	GError     **error
){
	const LfRmbFlatRecord *flats;
	g_autoptr(GArray) rests = NULL;
	LfAssets *assets;
	guint n_flats;
	guint enters;
	guint i;

	assets = lf_scene_get_assets(scene);
	rests = g_array_new(FALSE, FALSE, sizeof(Point));
	enters = 0;

	flats = lf_rmb_block_get_flats(block, building, LF_RMB_BLOCK_PART_INTERIOR, &n_flats);
	for (i = 0; i < n_flats; i++) {
		const LfRmbFlatRecord *obj;
		LfSceneLight light;
		gfloat base[3];
		gfloat centre[3];
		gfloat width;
		gfloat height;

		obj = &flats[i];
		record_to_engine(obj->x_pos, obj->y_pos, obj->z_pos, base);

		/* editor flats are hidden in game; their marker is the
		 * billboard's transform, i.e. its centre */
		if (obj->texture_archive == LF_CLIMATE_ARCHIVE_EDITOR_FLATS) {
			if (!lf_assets_get_billboard_size(assets, (guint)obj->texture_archive,
			                                  (guint)obj->texture_record,
			                                  &width, &height, error))
				return FALSE;
			centre[0] = base[0];
			centre[1] = base[1] + height / 2.0f;
			centre[2] = base[2];

			switch (obj->texture_record) {
			case EDITOR_ENTER:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_START, centre);
				enters++;
				break;
			case EDITOR_REST:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_REST, centre);
				g_array_append_vals(rests, centre, 1);	/* one Point */
				break;
			case EDITOR_TREASURE:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_TREASURE, centre);
				break;
			case EDITOR_LADDER_BOTTOM:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_LADDER_BOTTOM, centre);
				break;
			case EDITOR_LADDER_TOP:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_LADDER_TOP, centre);
				break;
			case EDITOR_PRISON:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_PRISON, centre);
				break;
			case EDITOR_PRISON_EXIT:
				lf_scene_add_marker(scene, LF_SCENE_MARKER_PRISON_EXIT, centre);
				break;
			default:
				break;
			}
			continue;
		}

		if (obj->texture_archive == LF_CLIMATE_ARCHIVE_LIGHTS) {
			if (!lf_assets_get_billboard_size(assets, (guint)obj->texture_archive,
			                                  (guint)obj->texture_record,
			                                  &width, &height, error))
				return FALSE;
			centre[0] = base[0];
			centre[1] = base[1] + height / 2.0f +
			            light_offset(obj->texture_record, height);
			centre[2] = base[2];
			lf_scene_add_marker(scene, LF_SCENE_MARKER_LIGHT, centre);

			/* the point light AddLight places there (extinguished flats
			 * give none) */
			if (lf_lighting_describe_flat(LF_LIGHTING_CONTEXT_INTERIOR,
			                              obj->texture_record, &light)) {
				memcpy(light.position, centre, sizeof(light.position));
				light.load_id = lf_scene_object_make_load_id(load_scope(block), building,
				                                             (guint32)obj->position);
				lf_scene_add_light(scene, &light);
			}
		}

		if (!lf_scene_add_flat(scene, (guint)obj->texture_archive,
		                       (guint)obj->texture_record, base, error))
			return FALSE;
	}

	/* FindClosestEnterMarker also accepts rest markers (199.4) because
	 * some buildings use them where 199.8 belongs; without a door to
	 * measure from, they become start markers only when there is no
	 * real enter marker */
	if (enters == 0) {
		for (i = 0; i < rests->len; i++)
			lf_scene_add_marker(scene, LF_SCENE_MARKER_START,
			                    g_array_index(rests, Point, i).p);
	}
	return TRUE;
}

/* --- people (AddPeople) --- */

static gboolean
add_people(
	LfScene     *scene,
	LfRmbBlock  *block,
	guint        building,
	GError     **error
){
	const LfRmbPeopleRecord *people;
	guint n_people;
	guint i;

	people = lf_rmb_block_get_people(block, building, LF_RMB_BLOCK_PART_INTERIOR, &n_people);
	for (i = 0; i < n_people; i++) {
		gfloat base[3];

		record_to_engine(people[i].x_pos, people[i].y_pos, people[i].z_pos, base);
		if (!lf_scene_add_flat(scene, (guint)people[i].texture_archive,
		                       (guint)people[i].texture_record, base, error))
			return FALSE;
	}
	return TRUE;
}

/* --- action doors (AddActionDoors) --- */

/*
 * add_action_doors:
 * Each door record becomes an LF_SCENE_OBJECT_KIND_DOOR scene object
 * (drawn on its own, swung by LfActionSystem) with the door marker at
 * its hinge.  The load id follows DFU (block position + record
 * position): lf_scene_object_make_load_id (block, building, record
 * position).  Interior doors start unlocked; locking by building rules
 * is a later gameplay system.
 */
static gboolean
add_action_doors(
	LfScene     *scene,
	LfRmbBlock  *block,
	guint        building,
	GError     **error
){
	const LfRmbDoorRecord *doors;
	guint n_doors;
	guint i;

	doors = lf_rmb_block_get_doors(block, building, LF_RMB_BLOCK_PART_INTERIOR, &n_doors);
	for (i = 0; i < n_doors; i++) {
		g_autoptr(LfSceneObject) object = NULL;
		LfSceneObjectDoor door;
		guint32 model_id;
		gfloat pos[3];
		gfloat rot[3];
		gfloat engine[3];
		LfTransform local;
		LfTransform placed;
		guint64 load_id;

		/* 9000-9004; identical doors exist at 910x..980x but with
		 * different origins, so DFU sticks to this range */
		model_id = (guint32)(LF_INTERIOR_ACTION_DOOR_MODEL + doors[i].door_model_index % 5);

		pos[0] = (gfloat)doors[i].x_pos * LF_WORLD_SCALE;
		pos[1] = -(gfloat)doors[i].y_pos * LF_WORLD_SCALE;
		pos[2] = (gfloat)doors[i].z_pos * LF_WORLD_SCALE;
		rot[0] = 0.0f;
		rot[1] = -(gfloat)doors[i].y_rotation / LF_BLOCKS_ROTATION_DIVISOR;
		rot[2] = 0.0f;
		lf_transform_unity_trs(pos, rot, NULL, &local);
		lf_transform_from_unity(&local, &placed);

		load_id = lf_scene_object_make_load_id(load_scope(block), building,
		                                       (guint32)doors[i].position);
		object = lf_scene_geometry_new_model_object(scene, LF_SCENE_OBJECT_KIND_DOOR,
		                                            model_id, load_id, &placed, error);
		if (object == NULL)
			return FALSE;

		unity_to_engine(pos, engine);
		door.lock_level = 0;
		door.start_lock_level = 0;
		door.open_angle = LF_ACTION_DOOR_OPEN_ANGLE;
		door.open_duration = LF_ACTION_DOOR_OPEN_DURATION;
		door.hinge[0] = engine[0];
		door.hinge[1] = engine[1];
		door.hinge[2] = engine[2];
		lf_scene_object_set_door(object, &door);
		lf_scene_add_object(scene, object);

		lf_scene_add_marker(scene, LF_SCENE_MARKER_DOOR, engine);
	}
	return TRUE;
}

/* --- spawn points (AddSpawnPoints) --- */

static void
add_spawn_points(
	LfScene    *scene,
	LfRmbBlock *block,
	guint       building
){
	const LfRmbSection3Record *points;
	guint n_points;
	guint i;

	points = lf_rmb_block_get_section3(block, building, LF_RMB_BLOCK_PART_INTERIOR, &n_points);
	for (i = 0; i < n_points; i++) {
		gfloat engine[3];

		record_to_engine(points[i].x_pos, points[i].y_pos, points[i].z_pos, engine);
		lf_scene_add_marker(scene, LF_SCENE_MARKER_SPAWN, engine);
	}
}

/* --- public --- */

gint
lf_interior_builder_get_building_type(
	LfRmbBlock *block,
	guint       building
){
	const LfRmbBuildingData *data;
	guint n_subs;
	guint n_data;

	g_return_val_if_fail(block != NULL, -1);

	lf_rmb_block_get_subrecords(block, &n_subs);
	data = lf_rmb_block_get_building_data(block, &n_data);
	if (building >= n_subs || building >= n_data)
		return -1;
	return (gint)data[building].building_type;
}

gboolean
lf_interior_builder_build(
	LfScene               *scene,
	LfRmbBlock            *block,
	guint                  building,
	const LfBuildOptions  *options,
	GError               **error
){
	LfBuildOptions defaults;
	LfModelBatch *models;
	const LfRmbSubRecord *subs;
	guint n_subs;
	const gchar *name;

	g_return_val_if_fail(LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);

	if (options == NULL) {
		lf_build_options_init(&defaults);
		options = &defaults;
	}

	/* AssignBlockData: the record must exist and have interior models */
	name = lf_rmb_block_get_name(block);
	subs = lf_rmb_block_get_subrecords(block, &n_subs);
	if (building >= n_subs) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: building %u does not exist (%u buildings)",
		            name != NULL ? name : "RMB block", building, n_subs);
		return FALSE;
	}
	if (subs[building].interior_header.num_3d_object_records == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s: building %u has no interior models",
		            name != NULL ? name : "RMB block", building);
		return FALSE;
	}

	/* DaggerfallInterior keeps climateSeason at its Summer default and
	 * only takes the climate base from the caller */
	models = lf_scene_get_models(scene);
	lf_model_batch_set_dungeon_textures(models, NULL, 0);
	lf_model_batch_set_climate(models, options->apply_climate, options->climate,
	                           LF_CLIMATE_SEASON_SUMMER);

	if (!add_models(scene, block, building, error))
		return FALSE;
	if (!add_flats(scene, block, building, error))
		return FALSE;
	if (!add_people(scene, block, building, error))
		return FALSE;
	if (!add_action_doors(scene, block, building, error))
		return FALSE;
	add_spawn_points(scene, block, building);
	return TRUE;
}
