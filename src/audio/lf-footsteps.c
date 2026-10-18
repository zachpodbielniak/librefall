/*
 * lf-footsteps.c - immersive footsteps and armour sway
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.6).  Ports Immersive Footsteps 1.01 (Kirk.O, MIT; License:
 * MIT License, http://www.opensource.org/licenses/mit-license.php, as
 * ImmersiveFootstepsMain.cs states): the climate and tile law
 * (DetermineExteriorClimateFootstep), the interior floor walk
 * (UpdateFootsteps_OnTransitionInterior), the armour ladder
 * (CheckToUseArmorFootsteps, UpdateInteriorArmorFootstepSounds), the
 * sway weights (UpdateSwayMaterialWeights), the fixed-step stride and
 * sway clocks (FixedUpdate) and the no-repeat roll
 * (RollRandomFootstepAudioClip).  The mod's tables are in
 * data/tables/footsteps.yaml.  Departures, all documented in
 * docs/audio/footsteps.org: Daggerfall's own clips by default (the mod's
 * clips are its author's and are not shipped; families of replacement
 * clips are loaded from the player's loose files), the set is decided at
 * every step instead of on a tile change (no Ocean leftover), the sway
 * re-roll applies to the armour that swayed (the mod re-rolls leather's
 * interval every time), shoes are unarmoured, water is left to the
 * movement's splashes as the classic stride does, and the weight of the
 * armour worn makes the steps louder.
 */

#include "librefall.h"

#include <string.h>
#include <math.h>

#include "items/lf-items-private.h"

#define FOOTSTEPS_DATA_KEY   "lf-footsteps"
#define FOOTSTEPS_HOOK_OWNER "footsteps"
#define TABLE                "footsteps"

/* Unity bounds a fixed-step catch-up: five ticks a call at most */
#define MAX_TICKS_PER_UPDATE (5)

/* below this horizontal speed (m/s) the player stands still */
#define STANDING_SPEED (0.1f)

/* the sway slots and their order in "sway-weights" */
static const LfEquipSlot sway_slots[] = {
	LF_EQUIP_SLOT_HEAD,
	LF_EQUIP_SLOT_RIGHT_ARM,
	LF_EQUIP_SLOT_LEFT_ARM,
	LF_EQUIP_SLOT_CHEST_ARMOR,
	LF_EQUIP_SLOT_GLOVES,
	LF_EQUIP_SLOT_LEGS_ARMOR
};
#define N_SWAY_SLOTS (G_N_ELEMENTS(sway_slots))

/* one footstep set or sway class: Daggerfall's clips and the family */
typedef struct {
	gint    classic[2];
	gfloat  volume;
	GArray *pack;          /* gint: replacement clips found, nullable */
} ClipSet;

struct _LfFootsteps {
	GObject         parent_instance;

	LfSession      *session;     /* weak */
	LfHookBus      *hooks;       /* owned, nullable */
	gchar          *owner;
	LfConfig       *config;      /* owned */
	LfTables       *tables;      /* owned */
	LfSoundLibrary *library;     /* owned, nullable */
	GRand          *rand;

	/* the table's numbers */
	gdouble         step_interval;
	gdouble         run_factor;
	gdouble         slow_factor;
	gdouble         run_volume;
	gdouble         slow_volume;
	gdouble         sway_interval;
	gdouble         sway_run;
	gdouble         sway_slow;
	gdouble         reroll_min;
	gdouble         reroll_max;
	gdouble         leather_shorten;
	gdouble         full_weight;
	gdouble         boost;
	guint           sway_weights[N_SWAY_SLOTS];
	ClipSet         sets[LF_FOOTSTEP_SET_COUNT];
	ClipSet         sway[LF_ARMOR_WEIGHT_PLATE + 1];

	/* clocks */
	gdouble         acc;
	guint           refresh_ticks;
	gdouble         step_timer;
	gdouble         sway_timer[LF_ARMOR_WEIGHT_PLATE + 1];
	gdouble         sway_iv[LF_ARMOR_WEIGHT_PLATE + 1];

	/* what was seen */
	gboolean        dirty;
	LfFootstepSet   set;
	LfFloorType     floor;
	LfArmorWeight   boots;
	guint           sway_weight[LF_ARMOR_WEIGHT_PLATE + 1];
	gdouble         armor_kg;
	gint            climate;
	gboolean        alternate;
	gint            last_step;
	gint            last_sway;
	guint           steps;
	guint           sways;
};

enum {
	SIGNAL_STEP,
	SIGNAL_SWAY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfFootsteps, lf_footsteps, G_TYPE_OBJECT)

G_DEFINE_ENUM_TYPE(LfFootstepMode, lf_footstep_mode,
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_MODE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_MODE_IMMERSIVE, "immersive"))

G_DEFINE_ENUM_TYPE(LfFootstepSet, lf_footstep_set,
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_PATH, "path"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_STONE, "stone"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_WOOD, "wood"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_TILE, "tile"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_GRASS, "grass"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_GRAVEL, "gravel"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_MUD, "mud"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_SAND, "sand"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_SNOW, "snow"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_SHALLOW_WATER, "shallow-water"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_DEEP_WATER, "deep-water"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_UNARMORED, "unarmored"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_LEATHER, "leather"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_CHAIN, "chain"),
	G_DEFINE_ENUM_VALUE(LF_FOOTSTEP_SET_PLATE, "plate"))

G_DEFINE_ENUM_TYPE(LfArmorWeight, lf_armor_weight,
	G_DEFINE_ENUM_VALUE(LF_ARMOR_WEIGHT_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_ARMOR_WEIGHT_LEATHER, "leather"),
	G_DEFINE_ENUM_VALUE(LF_ARMOR_WEIGHT_CHAIN, "chain"),
	G_DEFINE_ENUM_VALUE(LF_ARMOR_WEIGHT_PLATE, "plate"))

G_DEFINE_ENUM_TYPE(LfFloorType, lf_floor_type,
	G_DEFINE_ENUM_VALUE(LF_FLOOR_TYPE_TILE, "tile"),
	G_DEFINE_ENUM_VALUE(LF_FLOOR_TYPE_STONE, "stone"),
	G_DEFINE_ENUM_VALUE(LF_FLOOR_TYPE_WOOD, "wood"))

/* ---------------------------------------------------------------- */
/* table helpers                                                      */
/* ---------------------------------------------------------------- */

static gdouble
table_double(
	LfTables    *tables,
	const gchar *path,
	gdouble      fallback
){
	gdouble value;

	if (tables != NULL && lf_tables_lookup_double(tables, TABLE, path, &value))
		return value;
	return fallback;
}

/* whether the integer list at @path holds @value */
static gboolean
table_list_contains(
	LfTables    *tables,
	const gchar *path,
	gint64       value
){
	guint i;

	if (tables == NULL)
		return FALSE;
	for (i = 0;; i++) {
		g_autofree gchar *element = g_strdup_printf("%s/%u", path, i);
		gint64 item;

		if (!lf_tables_lookup_int(tables, TABLE, element, &item))
			return FALSE;
		if (item == value)
			return TRUE;
	}
}

/* ---------------------------------------------------------------- */
/* the laws                                                           */
/* ---------------------------------------------------------------- */

LfArmorWeight
lf_armor_weight_for_material(gint material)
{
	if (material < 0)
		return LF_ARMOR_WEIGHT_NONE;
	if (material >= LF_ITEM_ARMOR_PLATE_BASE)
		return LF_ARMOR_WEIGHT_PLATE;
	if (material >= LF_ITEM_ARMOR_CHAIN)
		return LF_ARMOR_WEIGHT_CHAIN;
	return LF_ARMOR_WEIGHT_LEATHER;
}

/* armour only: shoes and other clothing are unarmoured */
LfArmorWeight
lf_armor_weight_for_item(LfItem *item)
{
	if (item == NULL || lf_item_get_group(item) != LF_ITEM_GROUP_ARMOR)
		return LF_ARMOR_WEIGHT_NONE;
	return lf_armor_weight_for_material(lf_item_get_material(item));
}

gboolean
lf_footsteps_floor_for_texture(
	LfTables    *tables,
	guint        archive,
	guint        record,
	LfFloorType *out_type
){
	gint64 key;

	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), FALSE);

	/* the walk's order at each material: wood, stone, tile */
	key = (gint64)archive * 1000 + record;
	if (table_list_contains(tables, "floors/wood", key)) {
		if (out_type != NULL)
			*out_type = LF_FLOOR_TYPE_WOOD;
		return TRUE;
	}
	if (table_list_contains(tables, "floors/stone", key)) {
		if (out_type != NULL)
			*out_type = LF_FLOOR_TYPE_STONE;
		return TRUE;
	}
	if (table_list_contains(tables, "floors/tile", key)) {
		if (out_type != NULL)
			*out_type = LF_FLOOR_TYPE_TILE;
		return TRUE;
	}
	return FALSE;
}

LfFloorType
lf_footsteps_floor_for_scene(
	LfTables *tables,
	LfScene  *scene
){
	LfModelBatch *batch;
	guint count;
	guint m;

	g_return_val_if_fail(scene == NULL || LF_IS_SCENE(scene), LF_FLOOR_TYPE_TILE);

	batch = scene != NULL ? lf_scene_get_models(scene) : NULL;
	count = batch != NULL ? lf_model_batch_get_material_count(batch) : 0;
	for (m = 0; m < count; m++) {
		LfFloorType type;
		guint archive;
		guint record;

		if (!lf_model_batch_get_material_texture(batch, m, &archive, &record) ||
		    archive == LF_MESH_NO_TEXTURE)
			continue;
		if (lf_footsteps_floor_for_texture(tables, archive, record, &type))
			return type;
	}
	return LF_FLOOR_TYPE_TILE;
}

LfFootstepSet
lf_footsteps_armor_set(LfArmorWeight boots)
{
	switch (boots) {
	case LF_ARMOR_WEIGHT_PLATE:
		return LF_FOOTSTEP_SET_PLATE;
	case LF_ARMOR_WEIGHT_CHAIN:
		return LF_FOOTSTEP_SET_CHAIN;
	case LF_ARMOR_WEIGHT_LEATHER:
		return LF_FOOTSTEP_SET_LEATHER;
	case LF_ARMOR_WEIGHT_NONE:
	default:
		return LF_FOOTSTEP_SET_UNARMORED;
	}
}

LfFootstepSet
lf_footsteps_interior_set(
	LfFloorType   floor,
	LfArmorWeight boots
){
	if (boots == LF_ARMOR_WEIGHT_PLATE)
		return LF_FOOTSTEP_SET_PLATE;
	if (boots == LF_ARMOR_WEIGHT_CHAIN)
		return LF_FOOTSTEP_SET_CHAIN;
	switch (floor) {
	case LF_FLOOR_TYPE_WOOD:
		return LF_FOOTSTEP_SET_WOOD;
	case LF_FLOOR_TYPE_STONE:
		return boots == LF_ARMOR_WEIGHT_LEATHER ? LF_FOOTSTEP_SET_PATH : LF_FOOTSTEP_SET_UNARMORED;
	case LF_FLOOR_TYPE_TILE:
	default:
		return boots == LF_ARMOR_WEIGHT_LEATHER ? LF_FOOTSTEP_SET_TILE : LF_FOOTSTEP_SET_UNARMORED;
	}
}

/* the mod's climate classes (Object.cs:302-362) */
static gboolean
is_snowy(gint climate)
{
	return !(climate == LF_CLIMATE_DESERT || climate == LF_CLIMATE_DESERT2 ||
	         climate == LF_CLIMATE_RAINFOREST || climate == LF_CLIMATE_SUBTROPICAL);
}

LfFootstepSet
lf_footsteps_exterior_set(
	LfTables       *tables,
	gint            climate,
	LfWorldSeason   season,
	guint           tile,
	gboolean        water_walking,
	LfArmorWeight   boots
){
	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), LF_FOOTSTEP_SET_PATH);

	if (climate < 0)
		climate = LF_CLIMATE_DEFAULT;

	/* water, then paths and the boots, then snow */
	if (tile == 0)
		return water_walking ? LF_FOOTSTEP_SET_SHALLOW_WATER : LF_FOOTSTEP_SET_DEEP_WATER;
	if (table_list_contains(tables, "tiles/shallow-water", tile))
		return LF_FOOTSTEP_SET_SHALLOW_WATER;
	if (table_list_contains(tables, "tiles/path", tile))
		return lf_footsteps_armor_set(boots);
	if (season == LF_WORLD_SEASON_WINTER && is_snowy(climate)) {
		if (climate == LF_CLIMATE_SWAMP && table_list_contains(tables, "tiles/swamp-snow-mud", tile))
			return LF_FOOTSTEP_SET_MUD;
		return LF_FOOTSTEP_SET_SNOW;
	}

	/* the climate's own ground */
	switch (climate) {
	case LF_CLIMATE_WOODLANDS:
	case LF_CLIMATE_HAUNTED_WOODLANDS:
	case LF_CLIMATE_MOUNTAIN:
	case LF_CLIMATE_MOUNTAIN_WOODS:
		/* the mod's mountain tables equal the temperate ones */
		if (table_list_contains(tables, "tiles/temperate-dirt", tile))
			return LF_FOOTSTEP_SET_GRAVEL;
		if (table_list_contains(tables, "tiles/temperate-stone", tile))
			return lf_footsteps_armor_set(boots);
		return LF_FOOTSTEP_SET_GRASS;
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
	case LF_CLIMATE_SUBTROPICAL:
		if (table_list_contains(tables, "tiles/desert-gravel", tile))
			return LF_FOOTSTEP_SET_GRAVEL;
		if (table_list_contains(tables, "tiles/desert-stone", tile))
			return lf_footsteps_armor_set(boots);
		return LF_FOOTSTEP_SET_SAND;
	case LF_CLIMATE_SWAMP:
	case LF_CLIMATE_RAINFOREST:
		if (table_list_contains(tables, "tiles/swamp-bog", tile))
			return LF_FOOTSTEP_SET_MUD;
		if (table_list_contains(tables, "tiles/swamp-grass", tile))
			return LF_FOOTSTEP_SET_GRASS;
		return LF_FOOTSTEP_SET_MUD;
	default:
		/* the ocean is off every ladder: a path */
		return LF_FOOTSTEP_SET_PATH;
	}
}

/* ---------------------------------------------------------------- */
/* clip sets                                                          */
/* ---------------------------------------------------------------- */

static void
clip_set_clear(ClipSet *set)
{
	g_clear_pointer(&set->pack, g_array_unref);
}

/* the replacement family "<pack>_000" .. "<pack>_<count - 1>" found */
static void
clip_set_find_pack(
	LfFootsteps *self,
	ClipSet     *set,
	const gchar *base
){
	g_autofree gchar *pack = NULL;
	gboolean generated;
	gint64 count;
	gint64 i;

	clip_set_clear(set);
	/* the pack's own loose files win; failing those, clips made by code */
	generated = TRUE;
	g_object_get(self->config, "audio-generated-clips", &generated, NULL);
	if (self->library == NULL)
		return;
	pack = lf_tables_lookup_string(self->tables, TABLE, base);
	if (pack == NULL)
		return;
	{
		g_autofree gchar *count_path = g_strdup_printf("%s", base);
		gchar *slash;

		/* "<...>/pack" -> "<...>/count" */
		slash = strrchr(count_path, '/');
		if (slash == NULL)
			return;
		*slash = '\0';
		{
			g_autofree gchar *path = g_strconcat(count_path, "/count", NULL);

			if (!lf_tables_lookup_int(self->tables, TABLE, path, &count))
				count = 1;
		}
	}
	for (i = 0; i < MIN(count, (gint64)100); i++) {
		g_autofree gchar *name = g_strdup_printf("%s_%03d", pack, (gint)i);
		gint clip;

		clip = lf_sound_library_find_named_clip(self->library, name);
		if (clip < 0)
			continue;
		if (set->pack == NULL)
			set->pack = g_array_new(FALSE, FALSE, sizeof(gint));
		g_array_append_val(set->pack, clip);
	}
	/* no loose file of the family at all: the whole family made by code
	 * (never a mix, so a pack's own takes are not diluted) */
	if (set->pack != NULL || !generated)
		return;
	for (i = 0; i < MIN(count, (gint64)100); i++) {
		g_autofree gchar *name = g_strdup_printf("%s_%03d", pack, (gint)i);
		gint clip;

		clip = lf_sound_library_find_generated_clip(self->library, name);
		if (clip < 0)
			break;
		if (set->pack == NULL)
			set->pack = g_array_new(FALSE, FALSE, sizeof(gint));
		g_array_append_val(set->pack, clip);
	}
}

/* every set's clips and volume from the table */
static void
load_sets(LfFootsteps *self)
{
	GEnumClass *klass;
	guint s;

	klass = (GEnumClass *)g_type_class_ref(LF_TYPE_FOOTSTEP_SET);
	for (s = 0; s < LF_FOOTSTEP_SET_COUNT; s++) {
		ClipSet *set = &self->sets[s];
		const gchar *nick = g_enum_get_value(klass, (gint)s)->value_nick;
		g_autofree gchar *first = g_strdup_printf("sets/%s/classic/0", nick);
		g_autofree gchar *second = g_strdup_printf("sets/%s/classic/1", nick);
		g_autofree gchar *volume = g_strdup_printf("sets/%s/volume", nick);
		g_autofree gchar *pack = g_strdup_printf("sets/%s/pack", nick);
		gint64 a;
		gint64 b;

		set->classic[0] = lf_tables_lookup_int(self->tables, TABLE, first, &a) ? (gint)a :
		                  LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1;
		set->classic[1] = lf_tables_lookup_int(self->tables, TABLE, second, &b) ? (gint)b :
		                  set->classic[0];
		set->volume = (gfloat)table_double(self->tables, volume, 1.0);
		clip_set_find_pack(self, set, pack);
	}
	g_type_class_unref(klass);

	for (s = LF_ARMOR_WEIGHT_LEATHER; s <= LF_ARMOR_WEIGHT_PLATE; s++) {
		static const gchar * const names[] = { NULL, "leather", "chain", "plate" };
		ClipSet *set = &self->sway[s];
		g_autofree gchar *classic = g_strdup_printf("sway/%s/classic", names[s]);
		g_autofree gchar *volume = g_strdup_printf("sway/%s/volume", names[s]);
		g_autofree gchar *pack = g_strdup_printf("sway/%s/pack", names[s]);
		gint64 clip;

		set->classic[0] = lf_tables_lookup_int(self->tables, TABLE, classic, &clip) ? (gint)clip :
		                  LF_SOUND_CLIP_EQUIP_PLATE;
		set->classic[1] = set->classic[0];
		set->volume = (gfloat)table_double(self->tables, volume, 0.3);
		clip_set_find_pack(self, set, pack);
	}
}

/* the numbers of the table */
static void
load_numbers(LfFootsteps *self)
{
	guint i;

	self->step_interval = MAX(table_double(self->tables, "step-interval", 0.6), 0.05);
	self->run_factor = table_double(self->tables, "run-factor", 1.5);
	self->slow_factor = table_double(self->tables, "slow-factor", 0.7);
	self->run_volume = table_double(self->tables, "run-volume", 1.25);
	self->slow_volume = table_double(self->tables, "slow-volume", 0.6);
	self->sway_interval = MAX(table_double(self->tables, "sway-interval", 0.6), 0.05);
	self->sway_run = table_double(self->tables, "sway-run-factor", 1.8);
	self->sway_slow = table_double(self->tables, "sway-slow-factor", 0.5);
	self->reroll_min = table_double(self->tables, "sway-reroll-min", 0.1);
	self->reroll_max = MAX(table_double(self->tables, "sway-reroll-max", 0.4), self->reroll_min);
	self->leather_shorten = table_double(self->tables, "sway-leather-shorten", 0.02);
	self->full_weight = MAX(table_double(self->tables, "armor-volume/full-weight", 30.0), 1.0);
	self->boost = MAX(table_double(self->tables, "armor-volume/boost", 0.35), 0.0);
	for (i = 0; i < N_SWAY_SLOTS; i++) {
		g_autofree gchar *path = g_strdup_printf("sway-weights/%u", i);
		gint64 weight;

		self->sway_weights[i] = lf_tables_lookup_int(self->tables, TABLE, path, &weight) && weight > 0 ?
		                        (guint)weight : 0;
	}
	for (i = 0; i <= LF_ARMOR_WEIGHT_PLATE; i++)
		self->sway_iv[i] = self->sway_interval;
}

/* ---------------------------------------------------------------- */
/* reading the session                                                */
/* ---------------------------------------------------------------- */

static LfFootstepMode
configured_mode(LfFootsteps *self)
{
	LfFootstepMode mode;

	g_object_get(self->config, "audio-footsteps", &mode, NULL);
	return mode;
}

static gboolean
configured_sway(LfFootsteps *self)
{
	gboolean sway;

	g_object_get(self->config, "audio-armor-sway", &sway, NULL);
	return sway;
}

/* RefreshEquipmentSlotReferences + UpdateSwayMaterialWeights */
static void
read_armor(LfFootsteps *self)
{
	LfPlayer *player;
	LfEquipTable *equipment;
	guint i;

	memset(self->sway_weight, 0, sizeof(self->sway_weight));
	self->boots = LF_ARMOR_WEIGHT_NONE;
	self->armor_kg = 0.0;
	player = lf_session_get_player(self->session);
	equipment = player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL;
	if (equipment == NULL)
		return;

	for (i = 0; i < N_SWAY_SLOTS; i++) {
		LfItem *item;
		LfArmorWeight weight;

		item = lf_equip_table_get_item(equipment, sway_slots[i]);
		weight = lf_armor_weight_for_item(item);
		if (weight == LF_ARMOR_WEIGHT_NONE)
			continue;
		self->sway_weight[weight] += self->sway_weights[i];
		self->armor_kg += lf_item_get_weight(item);
	}
	{
		LfItem *boots = lf_equip_table_get_item(equipment, LF_EQUIP_SLOT_FEET);

		self->boots = lf_armor_weight_for_item(boots);
		if (self->boots != LF_ARMOR_WEIGHT_NONE)
			self->armor_kg += lf_item_get_weight(boots);
	}
}

/* the building floor, or tile (OnTransitionInterior / DungeonInterior) */
static void
read_floor(LfFootsteps *self)
{
	LfWorld *world;
	gint building_type;

	self->floor = LF_FLOOR_TYPE_TILE;
	world = lf_session_get_world(self->session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_INTERIOR)
		return;
	building_type = 0;
	(void)lf_world_get_interior(world, NULL, &building_type);
	/* BuildingTypes.None skips the walk */
	if (building_type < 0)
		return;
	self->floor = lf_footsteps_floor_for_scene(self->tables, lf_world_get_scene(world));
}

/* the climate of the place (the map pixel hook, else the location's) */
static gint
current_climate(LfFootsteps *self)
{
	LfLocation *location;

	if (self->climate >= 0)
		return self->climate;
	location = lf_session_get_world(self->session) != NULL ?
	           lf_world_get_location(lf_session_get_world(self->session)) : NULL;
	return location != NULL ? (gint)lf_location_get_climate_index(location) : -1;
}

/* the set under the feet now */
static LfFootstepSet
determine_set(LfFootsteps *self)
{
	LfWorld *world;
	LfOverworld *overworld;
	LfPlayerMotor *motor;
	gfloat feet[3];
	guint tile;

	world = lf_session_get_world(self->session);
	switch (world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE) {
	case LF_SPACE_DUNGEON:
		return lf_footsteps_interior_set(LF_FLOOR_TYPE_TILE, self->boots);
	case LF_SPACE_INTERIOR:
		return lf_footsteps_interior_set(self->floor, self->boots);
	case LF_SPACE_EXTERIOR:
		break;
	case LF_SPACE_NONE:
	default:
		return lf_footsteps_armor_set(self->boots);
	}

	overworld = lf_world_get_overworld(world);
	motor = lf_session_get_player_motor(self->session);
	if (overworld == NULL || motor == NULL)
		return LF_FOOTSTEP_SET_PATH;
	lf_player_motor_get_position(motor, feet);
	if (!lf_overworld_get_tile_at(overworld, feet[0], feet[2], &tile))
		return self->set;
	/* standing (not swimming) on a water tile: walking on water */
	return lf_footsteps_exterior_set(self->tables, current_climate(self),
	                                 lf_world_time_get_season(lf_session_get_world_time(self->session)),
	                                 tile, tile == 0, self->boots);
}

/* ---------------------------------------------------------------- */
/* requests                                                           */
/* ---------------------------------------------------------------- */

/*
 * roll:
 * RollRandomFootstepAudioClip: a random clip of the family; a repeat of
 * the last one steps one over (up from the first, down from the last, a
 * coin flip in between).
 */
static gint
roll(
	LfFootsteps *self,
	GArray      *clips,
	gint         last
){
	gint choice;
	gint clip;

	choice = g_rand_int_range(self->rand, 0, (gint32)clips->len);
	clip = g_array_index(clips, gint, choice);
	if (clip == last && clips->len > 1) {
		if (choice == 0)
			choice++;
		else if ((guint)choice == clips->len - 1)
			choice--;
		else
			choice += g_rand_boolean(self->rand) ? 1 : -1;
		clip = g_array_index(clips, gint, choice);
	}
	return clip;
}

gint
lf_footsteps_play_step(
	LfFootsteps *self,
	gfloat       volume
){
	ClipSet *set;
	gdouble multi;
	gint clip;

	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), -1);

	if (self->session == NULL)
		return -1;
	if (self->dirty)
		lf_footsteps_refresh(self);
	self->set = determine_set(self);
	set = &self->sets[self->set];
	if (set->pack != NULL && set->pack->len > 0) {
		clip = roll(self, set->pack, self->last_step);
	} else {
		clip = set->classic[self->alternate ? 1 : 0];
		self->alternate = !self->alternate;
	}
	self->last_step = clip;

	g_object_get(self->config, "audio-footstep-volume", &multi, NULL);
	volume = CLAMP(volume * set->volume * (gfloat)multi * lf_footsteps_get_armor_volume(self), 0.0f, 1.0f);
	lf_session_play_sound(self->session, clip, NULL, volume);
	self->steps++;
	g_signal_emit(self, signals[SIGNAL_STEP], 0, (gint)self->set, clip, volume);
	return clip;
}

static void
play_sway(
	LfFootsteps   *self,
	LfArmorWeight  weight,
	gfloat         scale
){
	ClipSet *set;
	gdouble multi;
	gfloat volume;
	gint clip;

	set = &self->sway[weight];
	clip = set->pack != NULL && set->pack->len > 0 ? roll(self, set->pack, self->last_sway) : set->classic[0];
	self->last_sway = clip;
	g_object_get(self->config, "audio-armor-sway-volume", &multi, NULL);
	volume = CLAMP(scale * set->volume * (gfloat)multi, 0.0f, 1.0f);
	lf_session_play_sound(self->session, clip, NULL, volume);
	self->sways++;
	g_signal_emit(self, signals[SIGNAL_SWAY], 0, (gint)weight, clip, volume);
}

/* ---------------------------------------------------------------- */
/* the clocks (FixedUpdate)                                           */
/* ---------------------------------------------------------------- */

static void
fixed_tick(LfFootsteps *self)
{
	LfPlayerMotor *motor;
	LfMotorState state;
	LfTransport *transport;
	gboolean immersive;
	gboolean sway;
	gfloat velocity[3];
	gdouble step_factor;
	gdouble sway_factor;
	gfloat scale;
	guint w;

	immersive = configured_mode(self) == LF_FOOTSTEP_MODE_IMMERSIVE;
	sway = configured_sway(self);
	if (!immersive && !sway)
		return;

	/* the slots every 250 ticks (and after a space change) */
	if (++self->refresh_ticks >= LF_FOOTSTEPS_REFRESH_TICKS || self->dirty) {
		self->refresh_ticks = 0;
		lf_footsteps_refresh(self);
	}

	/* grounded, alive, walking on dry ground (water is the movement's) */
	motor = lf_session_get_player_motor(self->session);
	if (motor == NULL || lf_session_is_player_dead(self->session))
		return;
	state = lf_player_motor_get_state(motor);
	if (state == LF_MOTOR_STATE_NOCLIP || !lf_player_motor_is_grounded(motor) ||
	    lf_player_motor_get_water_depth(motor) != LF_WATER_DEPTH_NONE)
		return;
	lf_player_motor_get_velocity(motor, velocity);
	if (sqrtf(velocity[0] * velocity[0] + velocity[2] * velocity[2]) < STANDING_SPEED)
		return;

	switch (state) {
	case LF_MOTOR_STATE_RUN:
		step_factor = self->run_factor;
		sway_factor = self->sway_run;
		scale = (gfloat)self->run_volume;
		break;
	case LF_MOTOR_STATE_SNEAK:
	case LF_MOTOR_STATE_CROUCH:
		step_factor = self->slow_factor;
		sway_factor = self->sway_slow;
		scale = (gfloat)self->slow_volume;
		break;
	default:
		step_factor = 1.0;
		sway_factor = 1.0;
		scale = 1.0f;
		break;
	}

	/* the stride: none on horseback or in the cart */
	transport = lf_transport_get_for_session(self->session);
	if (immersive && !(transport != NULL && lf_transport_is_riding(transport))) {
		self->step_timer += step_factor * LF_FOOTSTEPS_TICK;
		if (self->step_timer >= self->step_interval) {
			(void)lf_footsteps_play_step(self, LF_SOUND_EVENTS_FOOTSTEP_VOLUME * scale);
			self->step_timer = 0.0;
		}
	}

	/* the sway of each kind of armour worn */
	if (!sway)
		return;
	for (w = LF_ARMOR_WEIGHT_LEATHER; w <= LF_ARMOR_WEIGHT_PLATE; w++) {
		if (self->sway_weight[w] == 0) {
			self->sway_timer[w] = 0.0;
			continue;
		}
		self->sway_timer[w] += sway_factor * LF_FOOTSTEPS_TICK;
		if (self->sway_timer[w] < self->sway_iv[w])
			continue;
		play_sway(self, (LfArmorWeight)w, scale);
		self->sway_timer[w] = 0.0;
		self->sway_iv[w] = g_rand_double_range(self->rand, self->sway_interval + self->reroll_min,
		                                        self->sway_interval + self->reroll_max) -
		                   (gdouble)self->sway_weight[LF_ARMOR_WEIGHT_LEATHER] * self->leather_shorten;
		self->sway_iv[w] = MAX(self->sway_iv[w], LF_FOOTSTEPS_TICK);
	}
}

void
lf_footsteps_update(
	LfFootsteps *self,
	gdouble      delta
){
	guint ticks;
	guint i;

	g_return_if_fail(LF_IS_FOOTSTEPS(self));

	if (self->session == NULL || !(delta > 0.0))
		return;
	self->acc += delta;
	ticks = (guint)floor(self->acc / LF_FOOTSTEPS_TICK + 1e-9);
	if (ticks > MAX_TICKS_PER_UPDATE) {
		ticks = MAX_TICKS_PER_UPDATE;
		self->acc = 0.0;
	} else {
		self->acc -= (gdouble)ticks * LF_FOOTSTEPS_TICK;
		if (self->acc < 1e-9)
			self->acc = 0.0;
	}
	for (i = 0; i < ticks; i++)
		fixed_tick(self);
}

void
lf_footsteps_refresh(LfFootsteps *self)
{
	g_return_if_fail(LF_IS_FOOTSTEPS(self));

	self->dirty = FALSE;
	if (self->session == NULL)
		return;
	read_armor(self);
	read_floor(self);
	self->set = determine_set(self);
}

/* ---------------------------------------------------------------- */
/* hooks                                                              */
/* ---------------------------------------------------------------- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_footsteps_update(LF_FOOTSTEPS(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* a new space: a new floor (read on the next tick, after the build) */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFootsteps *self;

	(void)event;
	self = LF_FOOTSTEPS(user_data);
	self->dirty = TRUE;
	self->step_timer = 0.0;
	return FALSE;
}

static gboolean
on_map_pixel_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LF_FOOTSTEPS(user_data)->climate = (gint)lf_hook_event_get_int(event, "climate", -1);
	return FALSE;
}

/* ---------------------------------------------------------------- */
/* GObject                                                            */
/* ---------------------------------------------------------------- */

static void
lf_footsteps_dispose(GObject *object)
{
	LfFootsteps *self;
	guint i;

	self = LF_FOOTSTEPS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	for (i = 0; i < LF_FOOTSTEP_SET_COUNT; i++)
		clip_set_clear(&self->sets[i]);
	for (i = 0; i <= LF_ARMOR_WEIGHT_PLATE; i++)
		clip_set_clear(&self->sway[i]);
	g_clear_object(&self->library);
	g_clear_object(&self->tables);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_footsteps_parent_class)->dispose(object);
}

static void
lf_footsteps_finalize(GObject *object)
{
	LfFootsteps *self;

	self = LF_FOOTSTEPS(object);
	g_free(self->owner);
	g_rand_free(self->rand);
	G_OBJECT_CLASS(lf_footsteps_parent_class)->finalize(object);
}

static void
lf_footsteps_class_init(LfFootstepsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_footsteps_dispose;
	object_class->finalize = lf_footsteps_finalize;

	/* documented in lf-footsteps.h */
	signals[SIGNAL_STEP] = g_signal_new("step", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_FOOTSTEP_SET, G_TYPE_INT, G_TYPE_FLOAT);
	signals[SIGNAL_SWAY] = g_signal_new("sway", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
		0, NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_ARMOR_WEIGHT, G_TYPE_INT, G_TYPE_FLOAT);
}

static void
lf_footsteps_init(LfFootsteps *self)
{
	self->climate = -1;
	self->last_step = -1;
	self->last_sway = -1;
	self->dirty = TRUE;
	self->set = LF_FOOTSTEP_SET_PATH;
}

LfFootsteps *
lf_footsteps_attach(LfSession *session)
{
	LfFootsteps *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_footsteps_get_for_session(session);
	if (self != NULL)
		return self;

	self = (LfFootsteps *)g_object_new(LF_TYPE_FOOTSTEPS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	self->tables = (LfTables *)g_object_ref(lf_session_get_tables(session));
	/* a stream of its own: the steps never move gameplay's dice */
	self->rand = g_rand_new_with_seed((guint32)lf_session_get_seed(session) ^ 0x46745374u);
	load_numbers(self);
	load_sets(self);
	g_object_set_data_full(G_OBJECT(session), FOOTSTEPS_DATA_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", FOOTSTEPS_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, self->owner, on_space_changed,
		                         self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAP_PIXEL_CHANGED, self->owner,
		                         on_map_pixel_changed, self, NULL, 0);
	}
	return self;
}

LfFootsteps *
lf_footsteps_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfFootsteps *)g_object_get_data(G_OBJECT(session), FOOTSTEPS_DATA_KEY);
}

void
lf_footsteps_set_library(
	LfFootsteps    *self,
	LfSoundLibrary *library
){
	g_return_if_fail(LF_IS_FOOTSTEPS(self));
	g_return_if_fail(library == NULL || LF_IS_SOUND_LIBRARY(library));

	if (library == self->library)
		return;
	g_clear_object(&self->library);
	if (library != NULL)
		self->library = (LfSoundLibrary *)g_object_ref(library);
	load_sets(self);
}

gboolean
lf_footsteps_owns_stride(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), FALSE);

	return configured_mode(self) == LF_FOOTSTEP_MODE_IMMERSIVE;
}

LfFootstepSet
lf_footsteps_get_set(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), LF_FOOTSTEP_SET_PATH);

	return self->set;
}

LfFloorType
lf_footsteps_get_floor(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), LF_FLOOR_TYPE_TILE);

	return self->floor;
}

LfArmorWeight
lf_footsteps_get_boots(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), LF_ARMOR_WEIGHT_NONE);

	return self->boots;
}

guint
lf_footsteps_get_sway_weight(
	LfFootsteps   *self,
	LfArmorWeight  weight
){
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 0);

	if ((guint)weight > LF_ARMOR_WEIGHT_PLATE)
		return 0;
	return self->sway_weight[weight];
}

gdouble
lf_footsteps_get_armor_kg(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 0.0);

	return self->armor_kg;
}

gfloat
lf_footsteps_get_armor_volume(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 1.0f);

	return (gfloat)(1.0 + MIN(self->armor_kg / self->full_weight, 1.0) * self->boost);
}

guint
lf_footsteps_get_set_clips(
	LfFootsteps   *self,
	LfFootstepSet  set,
	gint          *out_first,
	gint          *out_second
){
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 0);
	g_return_val_if_fail((guint)set < LF_FOOTSTEP_SET_COUNT, 0);

	if (out_first != NULL)
		*out_first = self->sets[set].classic[0];
	if (out_second != NULL)
		*out_second = self->sets[set].classic[1];
	return self->sets[set].pack != NULL ? self->sets[set].pack->len : 0;
}

guint
lf_footsteps_get_step_count(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 0);

	return self->steps;
}

guint
lf_footsteps_get_sway_count(LfFootsteps *self)
{
	g_return_val_if_fail(LF_IS_FOOTSTEPS(self), 0);

	return self->sways;
}
