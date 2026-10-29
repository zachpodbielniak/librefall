/*
 * lf-building-directory.c - every building of a town: names, types, owners, hours
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.2 (m6-society).  Ports Daggerfall Unity's BuildingDirectory
 * (SetLocation, GetBuildingsOfType / OfFaction, GetHousesForSale),
 * RMBLayout.GetLocationBuildingData / GetBuildingData (the block's
 * building data merged with the location's named buildings of
 * MAPS.BSA), FormulaHelper.GenerateBuildingName, PlayerActivate's
 * opening hours and BuildingIsUnlocked, PlayerGPS's discovered
 * buildings and ExteriorAutomap's name plates (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  The numbers are in
 * data/tables/buildings.yaml; the words of the names come from the
 * user's FALL.EXE, FACTION.TXT, NAMEGEN.DAT and TEXT.RSC.
 *
 * Positions follow the exterior automap's layout (block (0, 0) at the
 * town's origin, x east, z south) so the two agree; with an origin
 * (attached or set) they are engine positions.
 */

#include "librefall.h"
#include "society/lf-society-private.h"

#include <string.h>

/* the exterior automap's layout scale (its RMB_DIMENSION) */
#define RMB_UNITS (4096.0f)

struct _LfBuildingDirectory {
	GObject             parent_instance;

	LfLocation         *location;     /* owned, nullable */
	gint32              map_id;
	GArray             *buildings;    /* LfBuildingInfo, names owned */
	GHashTable         *index;        /* key -> index + 1 */
	GHashTable         *custom;       /* key -> gchar*, current town */
	GHashTable         *discovered;   /* map id -> GHashTable (key set) */

	gfloat              origin[3];
	gboolean            have_origin;

	/* name data */
	LfSocietyNamePool  *pool;         /* nullable */
	LfNameGenerator    *names;        /* nullable */
	LfTextRsc          *text;         /* nullable */

	/* attachment */
	GWeakRef            session;
	LfHookBus          *hooks;        /* owned while attached */
	guint               interior_hook;
	guint               location_hook;
};

static void lf_building_directory_name_provider_init(LfAutomapNameProviderInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBuildingDirectory, lf_building_directory, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_AUTOMAP_NAME_PROVIDER,
	                      lf_building_directory_name_provider_init))

G_DEFINE_BOXED_TYPE(LfBuildingInfo, lf_building_info, lf_building_info_copy,
                    lf_building_info_free)

LfBuildingInfo *
lf_building_info_copy(const LfBuildingInfo *info)
{
	LfBuildingInfo *copy;

	g_return_val_if_fail(info != NULL, NULL);

	copy = g_new(LfBuildingInfo, 1);
	*copy = *info;
	copy->name = g_strdup(info->name);
	return copy;
}

void
lf_building_info_free(LfBuildingInfo *info)
{
	if (info == NULL)
		return;
	g_free(info->name);
	g_free(info);
}

/* frees the names of the building array */
static void
clear_buildings(LfBuildingDirectory *self)
{
	guint i;

	for (i = 0; i < self->buildings->len; i++)
		g_free(g_array_index(self->buildings, LfBuildingInfo, i).name);
	g_array_set_size(self->buildings, 0);
	g_hash_table_remove_all(self->index);
	g_hash_table_remove_all(self->custom);
}

static void
detach(LfBuildingDirectory *self)
{
	if (self->hooks != NULL) {
		if (self->interior_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->interior_hook);
		if (self->location_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->location_hook);
	}
	self->interior_hook = 0;
	self->location_hook = 0;
	g_clear_object(&self->hooks);
	g_weak_ref_set(&self->session, NULL);
}

static void
lf_building_directory_dispose(GObject *object)
{
	LfBuildingDirectory *self;

	self = LF_BUILDING_DIRECTORY(object);
	detach(self);
	g_clear_pointer(&self->location, lf_location_unref);
	g_clear_pointer(&self->pool, lf_society_name_pool_unref);
	g_clear_object(&self->names);
	g_clear_object(&self->text);
	G_OBJECT_CLASS(lf_building_directory_parent_class)->dispose(object);
}

static void
lf_building_directory_finalize(GObject *object)
{
	LfBuildingDirectory *self;

	self = LF_BUILDING_DIRECTORY(object);
	clear_buildings(self);
	g_array_unref(self->buildings);
	g_hash_table_unref(self->index);
	g_hash_table_unref(self->custom);
	g_hash_table_unref(self->discovered);
	g_weak_ref_clear(&self->session);
	G_OBJECT_CLASS(lf_building_directory_parent_class)->finalize(object);
}

static void
lf_building_directory_class_init(LfBuildingDirectoryClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_building_directory_dispose;
	object_class->finalize = lf_building_directory_finalize;
}

static void
lf_building_directory_init(LfBuildingDirectory *self)
{
	self->buildings = g_array_new(FALSE, TRUE, sizeof(LfBuildingInfo));
	self->index = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->custom = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	self->discovered = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                         (GDestroyNotify)g_hash_table_unref);
	g_weak_ref_init(&self->session, NULL);
}

/* --- keys and lookups --- */

gint
lf_building_directory_make_key(
	guint block_x,
	guint block_y,
	guint record
){
	return (gint)((block_x << 16) + (block_y << 8) + record);
}

void
lf_building_directory_split_key(
	gint   key,
	guint *block_x,
	guint *block_y,
	guint *record
){
	if (block_x != NULL)
		*block_x = ((guint)key >> 16) & 0xffu;
	if (block_y != NULL)
		*block_y = ((guint)key >> 8) & 0xffu;
	if (record != NULL)
		*record = (guint)key & 0xffu;
}

LfBuildingDirectory *
lf_building_directory_new(void)
{
	return (LfBuildingDirectory *)g_object_new(LF_TYPE_BUILDING_DIRECTORY, NULL);
}

static LfBuildingInfo *
find_info(
	LfBuildingDirectory *self,
	gint                 key
){
	gpointer slot;

	slot = g_hash_table_lookup(self->index, GINT_TO_POINTER(key));
	if (slot == NULL)
		return NULL;
	return &g_array_index(self->buildings, LfBuildingInfo, (guint)GPOINTER_TO_INT(slot) - 1u);
}

/* RMBLayout.IsResidence: House1 .. House4 */
static gboolean
is_residence(LfBuildingType type)
{
	return type >= LF_BUILDING_TYPE_HOUSE1 && type <= LF_BUILDING_TYPE_HOUSE4;
}

/* RMBLayout.IsShop */
static gboolean
is_shop(LfBuildingType type)
{
	switch (type) {
	case LF_BUILDING_TYPE_ALCHEMIST:
	case LF_BUILDING_TYPE_ARMORER:
	case LF_BUILDING_TYPE_BOOKSELLER:
	case LF_BUILDING_TYPE_CLOTHING_STORE:
	case LF_BUILDING_TYPE_FURNITURE_STORE:
	case LF_BUILDING_TYPE_GEM_STORE:
	case LF_BUILDING_TYPE_GENERAL_STORE:
	case LF_BUILDING_TYPE_PAWN_SHOP:
	case LF_BUILDING_TYPE_WEAPON_SMITH:
		return TRUE;
	default:
		return FALSE;
	}
}

/* RMBLayout.IsNamedBuilding */
static gboolean
is_named(LfBuildingType type)
{
	return is_shop(type) || type == LF_BUILDING_TYPE_BANK || type == LF_BUILDING_TYPE_LIBRARY ||
	       type == LF_BUILDING_TYPE_GUILD_HALL || type == LF_BUILDING_TYPE_TEMPLE ||
	       type == LF_BUILDING_TYPE_TAVERN || type == LF_BUILDING_TYPE_PALACE;
}

/* --- naming --- */

/* a random word of a pool list (DFRandom.random_range over its length) */
static const gchar *
pick_word(
	LfSocietyNamePool *pool,
	const gchar       *list,
	LfRandom          *classic
){
	GPtrArray *words;

	words = pool != NULL ? lf_society_name_pool_get_list(pool, list) : NULL;
	if (words == NULL || words->len == 0)
		return NULL;
	return (const gchar *)g_ptr_array_index(words,
		(guint)lf_random_classic_range(classic, 0, (gint)words->len));
}

/* the first text line of a TEXT.RSC record, its last '.' removed */
static gchar *
text_record_line(
	LfTextRsc *text,
	guint      id
){
	g_autoptr(GPtrArray) tokens = NULL;
	guint i;

	if (text == NULL)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, id, NULL);
	for (i = 0; tokens != NULL && i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_TEXT && token->text != NULL) {
			gchar *line;
			gsize length;

			line = g_strstrip(g_strdup(token->text));
			length = strlen(line);
			if (length > 0 && line[length - 1] == '.')
				line[length - 1] = '\0';
			return line;
		}
	}
	return NULL;
}

/* replaces every @macro of @text by @value */
static gchar *
replace_macro(
	gchar       *text,
	const gchar *macro,
	const gchar *value
){
	gchar **parts;
	gchar *joined;

	if (text == NULL || strstr(text, macro) == NULL)
		return text;
	parts = g_strsplit(text, macro, -1);
	joined = g_strjoinv(value != NULL ? value : "", parts);
	g_strfreev(parts);
	g_free(text);
	return joined;
}

/*
 * generate_name:
 * GenerateBuildingName.  Two-part names draw their second word first
 * (the B list), then the first (StoresA / TavernsA) from classic's
 * stream seeded by the name seed; "%ef" burns one draw and takes a male
 * first name of the region's name bank; "%cn" is the town.  Singleton
 * names: guild halls (the faction), temples (the faction's first
 * child, else the faction), palaces, the city wall.
 */
static gchar *
generate_name(
	LfBuildingDirectory  *self,
	const LfBuildingInfo *info,
	LfFactionTable       *factions
){
	g_autoptr(LfRandom) classic = NULL;
	g_autofree gchar *a = NULL;
	g_autofree gchar *b = NULL;
	const gchar *town;
	const gchar *nick;
	gboolean singleton;
	gint region;

	town = self->location != NULL ? lf_location_get_name(self->location) : "";
	region = self->location != NULL ? (gint)lf_location_get_region_index(self->location) : 0;
	classic = lf_random_new(0);
	lf_random_classic_seed(classic, info->name_seed);
	singleton = FALSE;

	switch (info->building_type) {
	case LF_BUILDING_TYPE_HOUSE_FOR_SALE:
		return g_strdup(lf_exterior_automap_type_name(info->building_type));
	case LF_BUILDING_TYPE_TAVERN:
		b = g_strdup(pick_word(self->pool, "taverns-b", classic));
		a = g_strdup(pick_word(self->pool, "taverns-a", classic));
		break;
	case LF_BUILDING_TYPE_BANK:
		a = g_strdup_printf("The Bank of %s", self->location != NULL
		                    ? lf_location_get_region_name(self->location) : town);
		singleton = TRUE;
		break;
	case LF_BUILDING_TYPE_GUILD_HALL:
		a = g_strdup(factions != NULL ? lf_faction_table_get_name(factions, info->faction_id) : NULL);
		singleton = TRUE;
		break;
	case LF_BUILDING_TYPE_TEMPLE:
		if (factions != NULL) {
			g_autoptr(GArray) children = NULL;

			children = lf_faction_table_get_children(factions, info->faction_id);
			a = g_strdup(lf_faction_table_get_name(factions, children->len > 0
				? g_array_index(children, gint, 0) : info->faction_id));
		}
		singleton = TRUE;
		break;
	case LF_BUILDING_TYPE_PALACE: {
		g_autofree gchar *path = NULL;
		gint record;

		path = g_strdup_printf("palaces/%s", town);
		record = lf_society_table_int(NULL, "buildings", path, 0);
		if (record > 0)
			a = text_record_line(self->text, (guint)record);
		if (a == NULL)
			a = g_strdup(lf_exterior_automap_type_name(info->building_type));
		singleton = TRUE;
		break;
	}
	case LF_BUILDING_TYPE_TOWN23:
		a = g_strdup("City Wall");
		singleton = TRUE;
		break;
	default:
		if (!is_shop(info->building_type) && info->building_type != LF_BUILDING_TYPE_LIBRARY)
			return NULL;
		nick = lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type);
		b = g_strdup(nick != NULL ? pick_word(self->pool, nick, classic) : NULL);
		a = g_strdup(pick_word(self->pool, "stores-a", classic));
		break;
	}

	/* no words (no FALL.EXE): the town and the type */
	if (a == NULL || (!singleton && b == NULL)) {
		if (singleton && a != NULL)
			return g_steal_pointer(&a);
		return g_strdup_printf("%s %s", town, lf_exterior_automap_type_name(info->building_type));
	}

	a = replace_macro(a, "%cn", town);
	if (strstr(a, "%ef") != NULL) {
		g_autofree gchar *first = NULL;
		gint bank;

		lf_random_classic_rand(classic);
		bank = lf_maps_file_get_region_race((guint)MAX(region, 0));
		if (self->names != NULL)
			first = lf_name_generator_first_name(self->names,
			                                     bank == 1 ? LF_NAME_BANK_REDGUARD : LF_NAME_BANK_BRETON,
			                                     LF_MOBILE_GENDER_MALE, classic);
		a = replace_macro(a, "%ef", first != NULL ? first : town);
	}
	a = replace_macro(a, "%rt", "Lord");
	if (singleton)
		return g_steal_pointer(&a);
	return g_strdup_printf("%s %s", a, b);
}

static void reveal_guild_halls(LfBuildingDirectory *self);

/* --- collecting a town --- */

/* the named buildings of MAPS.BSA, in file order, with a used flag */
typedef struct {
	LfLocationBuilding data;
	gboolean           used;
} PoolItem;

/* GetNextBuildingFromPool: the first unused named building of @type */
static const PoolItem *
take_from_pool(
	GArray *pool,
	guint   type
){
	guint i;

	for (i = 0; i < pool->len; i++) {
		PoolItem *item;

		item = &g_array_index(pool, PoolItem, i);
		if (!item->used && (guint)item->data.building_type == type) {
			item->used = TRUE;
			return item;
		}
	}
	return NULL;
}

/* buildings.yaml special-buildings: the type and owner of an RMB other name */
static gboolean
special_building(
	const gchar *other_name,
	gint        *type,
	gint        *faction
){
	g_autoptr(GVariant) list = NULL;
	gsize i;

	if (other_name == NULL)
		return FALSE;
	list = lf_society_table_node(NULL, "buildings", "special-buildings");
	if (list == NULL || !g_variant_is_of_type(list, G_VARIANT_TYPE("av")))
		return FALSE;
	for (i = 0; i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) item = NULL;
		g_autoptr(GVariant) row = NULL;
		const gchar *name;

		item = g_variant_get_child_value(list, i);
		row = g_variant_get_variant(item);
		name = lf_society_variant_string(row, "other-name");
		if (name != NULL && g_ascii_strcasecmp(name, other_name) == 0) {
			*type = lf_society_variant_int(row, "type", -1);
			*faction = lf_society_variant_int(row, "faction", 0);
			return TRUE;
		}
	}
	return FALSE;
}

/* the engine position of a layout point (ExteriorAutomap's mapping) */
static void
layout_to_engine(
	LfBuildingDirectory *self,
	guint                height,
	gfloat               layout_x,
	gfloat               layout_y,
	gfloat              *out
){
	gfloat block_px;
	gfloat east;
	gfloat north;

	block_px = (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
	east = layout_x / block_px * LF_RMB_SIDE;
	north = ((gfloat)height * block_px - layout_y) / block_px * LF_RMB_SIDE;
	out[0] = (self->have_origin ? self->origin[0] : 0.0f) + east;
	out[1] = self->have_origin ? self->origin[1] : 0.0f;
	out[2] = (self->have_origin ? self->origin[2] : 0.0f) - north;
}

/* the building records of one block */
static void
add_block(
	LfBuildingDirectory *self,
	LfRmbBlock          *block,
	guint                x,
	guint                y,
	guint                height,
	GArray              *pool,
	LfFactionTable      *factions
){
	const LfRmbBuildingData *data;
	const LfRmbSubRecord *subs;
	gfloat block_px;
	guint n_data;
	guint n_subs;
	guint i;

	block_px = (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
	data = lf_rmb_block_get_building_data(block, &n_data);
	subs = lf_rmb_block_get_subrecords(block, &n_subs);
	for (i = 0; i < n_subs; i++) {
		LfBuildingInfo info;
		gint special_type;
		gint special_faction;

		memset(&info, 0, sizeof(info));
		info.key = lf_building_directory_make_key(x, y, i);
		info.block_x = x;
		info.block_y = y;
		info.record = i;
		info.building_type = (LfBuildingType)(data != NULL && i < n_data ? data[i].building_type : 0);
		if (data != NULL && i < n_data) {
			info.name_seed = data[i].name_seed;
			info.faction_id = data[i].faction_id;
			info.quality = data[i].quality;
		}

		/* named buildings take the location's data, in order */
		if (is_named(info.building_type)) {
			const PoolItem *item;

			item = take_from_pool(pool, (guint)info.building_type);
			info.name_seed = item != NULL ? item->data.name_seed : 0u;
			info.faction_id = item != NULL ? (gint)item->data.faction_id : 0;
			info.quality = item != NULL ? (gint)item->data.quality : 0;
			if (special_building(lf_rmb_block_get_other_name(block, i), &special_type,
			                     &special_faction)) {
				info.building_type = (LfBuildingType)special_type;
				info.faction_id = special_faction;
			}
		}

		info.layout_x = (gfloat)x * block_px + (gfloat)subs[i].x_pos / RMB_UNITS * block_px;
		info.layout_y = (gfloat)(height - 1u - y) * block_px +
		                (gfloat)subs[i].z_pos / RMB_UNITS * block_px;
		layout_to_engine(self, height, info.layout_x, info.layout_y, info.position);
		g_array_append_val(self->buildings, info);
		g_array_index(self->buildings, LfBuildingInfo, self->buildings->len - 1).name =
			generate_name(self, &info, factions);
		g_hash_table_insert(self->index, GINT_TO_POINTER(info.key),
		                    GINT_TO_POINTER((gint)self->buildings->len));
	}
}

/* the overworld origin of the current town, when attached and loaded */
static void
origin_from_session(LfBuildingDirectory *self)
{
	g_autoptr(LfSession) session = NULL;
	const LfLocationSummary *summary;
	LfOverworld *overworld;
	LfWorld *world;
	gfloat origin[3];

	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL || self->location == NULL)
		return;
	world = lf_session_get_world(session);
	overworld = world != NULL ? lf_world_get_overworld(world) : NULL;
	summary = lf_location_get_summary(self->location);
	if (overworld != NULL && summary != NULL &&
	    lf_overworld_get_pixel_scene_origin(overworld, summary->map_pixel_x, summary->map_pixel_y,
	                                        origin))
		lf_building_directory_set_origin(self, origin);
}

gboolean
lf_building_directory_set_location(
	LfBuildingDirectory  *self,
	LfLocation           *location,
	LfBlocksFile         *blocks,
	LfFactionTable       *factions,
	GError              **error
){
	g_autoptr(GArray) pool = NULL;
	const LfLocationBuilding *named;
	guint n_named;
	guint width;
	guint height;
	guint x;
	guint y;
	guint i;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(blocks == NULL || LF_IS_BLOCKS_FILE(blocks), FALSE);
	g_return_val_if_fail(factions == NULL || LF_IS_FACTION_TABLE(factions), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* the same town keeps everything */
	if (location == self->location ||
	    (location != NULL && self->location != NULL &&
	     lf_location_get_summary(location)->map_id == self->map_id))
		return TRUE;
	clear_buildings(self);
	g_clear_pointer(&self->location, lf_location_unref);
	self->have_origin = FALSE;
	self->map_id = 0;
	if (location == NULL)
		return TRUE;
	self->location = lf_location_ref(location);
	self->map_id = lf_location_get_summary(location)->map_id;
	origin_from_session(self);

	width = lf_location_get_width(location);
	height = lf_location_get_height(location);
	if (width == 0 || height == 0 || blocks == NULL)
		return TRUE;

	/* the location's named buildings */
	pool = g_array_new(FALSE, TRUE, sizeof(PoolItem));
	named = lf_location_get_buildings(location, &n_named);
	for (i = 0; named != NULL && i < n_named; i++) {
		PoolItem item;

		if (!is_named((LfBuildingType)named[i].building_type))
			continue;
		item.data = named[i];
		item.used = FALSE;
		g_array_append_val(pool, item);
	}

	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			g_autoptr(LfRmbBlock) block = NULL;
			const gchar *raw;
			const gchar *name;
			guint index;

			raw = lf_location_get_block_name(location, x, y);
			name = raw != NULL ? lf_blocks_file_check_name(blocks, raw) : NULL;
			if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index)) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
				            "%s: block %s at (%u, %u) not found in BLOCKS.BSA",
				            lf_location_get_name(location), raw != NULL ? raw : "?", x, y);
				clear_buildings(self);
				return FALSE;
			}
			block = lf_blocks_file_get_rmb(blocks, index, error);
			if (block == NULL) {
				clear_buildings(self);
				return FALSE;
			}
			add_block(self, block, x, y, height, pool, factions);
		}
	}
	reveal_guild_halls(self);
	return TRUE;
}

LfLocation *
lf_building_directory_get_location(LfBuildingDirectory *self)
{
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	return self->location;
}

guint
lf_building_directory_get_count(LfBuildingDirectory *self)
{
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), 0);

	return self->buildings->len;
}

const LfBuildingInfo *
lf_building_directory_get_building(
	LfBuildingDirectory *self,
	guint                index
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	if (index >= self->buildings->len)
		return NULL;
	return &g_array_index(self->buildings, LfBuildingInfo, index);
}

const LfBuildingInfo *
lf_building_directory_lookup(
	LfBuildingDirectory *self,
	gint                 key
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	return find_info(self, key);
}

GPtrArray *
lf_building_directory_find_by_type(
	LfBuildingDirectory *self,
	LfBuildingType       building_type
){
	GPtrArray *found;
	guint i;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	found = g_ptr_array_new();
	for (i = 0; i < self->buildings->len; i++) {
		LfBuildingInfo *info;

		info = &g_array_index(self->buildings, LfBuildingInfo, i);
		if (info->building_type == building_type)
			g_ptr_array_add(found, info);
	}
	return found;
}

GPtrArray *
lf_building_directory_find_by_faction(
	LfBuildingDirectory *self,
	gint                 faction_id
){
	GPtrArray *found;
	guint i;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	found = g_ptr_array_new();
	for (i = 0; i < self->buildings->len; i++) {
		LfBuildingInfo *info;

		info = &g_array_index(self->buildings, LfBuildingInfo, i);
		if (info->faction_id == faction_id)
			g_ptr_array_add(found, info);
	}
	return found;
}

/* the custom name, then the generated one */
const gchar *
lf_building_directory_get_display_name(
	LfBuildingDirectory *self,
	gint                 key
){
	LfBuildingInfo *info;
	const gchar *custom;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	info = find_info(self, key);
	if (info == NULL)
		return NULL;
	custom = (const gchar *)g_hash_table_lookup(self->custom, GINT_TO_POINTER(key));
	if (custom != NULL)
		return custom;
	if (info->name != NULL)
		return info->name;
	return lf_exterior_automap_type_name(info->building_type);
}

gint
lf_building_directory_find_by_name(
	LfBuildingDirectory *self,
	const gchar         *name
){
	guint i;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), LF_BUILDING_KEY_NONE);

	if (name == NULL)
		return LF_BUILDING_KEY_NONE;
	for (i = 0; i < self->buildings->len; i++) {
		const gchar *shown;
		gint key;

		key = g_array_index(self->buildings, LfBuildingInfo, i).key;
		shown = lf_building_directory_get_display_name(self, key);
		if (shown != NULL && g_ascii_strcasecmp(shown, name) == 0)
			return key;
	}
	return LF_BUILDING_KEY_NONE;
}

GPtrArray *
lf_building_directory_get_houses_for_sale(
	LfBuildingDirectory *self,
	gint                 month
){
	g_autoptr(GPtrArray) candidates = NULL;
	g_autoptr(LfRandom) random = NULL;
	GPtrArray *houses;
	gint wanted;
	guint i;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	houses = g_ptr_array_new();
	candidates = g_ptr_array_new();
	wanted = MIN((gint)self->buildings->len /
	             MAX(lf_society_table_int(NULL, "buildings", "houses-for-sale/divisor", 10), 1),
	             lf_society_table_int(NULL, "buildings", "houses-for-sale/max", 20));
	for (i = 0; i < self->buildings->len; i++) {
		LfBuildingInfo *info;

		info = &g_array_index(self->buildings, LfBuildingInfo, i);
		if (info->building_type == LF_BUILDING_TYPE_HOUSE_FOR_SALE)
			g_ptr_array_add(houses, info);
		else if (is_residence(info->building_type) &&
		         !g_hash_table_contains(self->custom, GINT_TO_POINTER(info->key)))
			g_ptr_array_add(candidates, info);
	}

	/* the same choice for the town all month */
	random = lf_random_new(((guint64)(guint32)self->map_id << 8) ^ (guint64)(guint)month);
	while ((gint)houses->len < wanted && candidates->len > 0) {
		guint pick;

		pick = (guint)lf_random_range(random, 0, (gint)candidates->len);
		g_ptr_array_add(houses, g_ptr_array_index(candidates, pick));
		g_ptr_array_remove_index(candidates, pick);
	}
	return houses;
}

gboolean
lf_building_directory_set_custom_name(
	LfBuildingDirectory *self,
	gint                 key,
	const gchar         *name
){
	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);

	if (find_info(self, key) == NULL)
		return FALSE;
	if (name == NULL) {
		g_hash_table_remove(self->custom, GINT_TO_POINTER(key));
		return TRUE;
	}
	g_hash_table_replace(self->custom, GINT_TO_POINTER(key), g_strdup(name));
	lf_building_directory_mark_discovered(self, key);
	return TRUE;
}

/* --- hours and doors --- */

gboolean
lf_building_directory_get_hours(
	LfBuildingType  building_type,
	gint           *open_hour,
	gint           *close_hour
){
	g_autofree gchar *open_path = NULL;
	g_autofree gchar *close_path = NULL;
	gint open;
	gint close;

	open = 0;
	close = 0;
	if ((gint)building_type >= 0 && (gint)building_type <= (gint)LF_BUILDING_TYPE_SHIP) {
		open_path = g_strdup_printf("open-hours/%d", (gint)building_type);
		close_path = g_strdup_printf("close-hours/%d", (gint)building_type);
		open = lf_society_table_int(NULL, "buildings", open_path, 0);
		close = lf_society_table_int(NULL, "buildings", close_path, 0);
	}
	if (open_hour != NULL)
		*open_hour = open;
	if (close_hour != NULL)
		*close_hour = close;
	return close > open;
}

/* PlayerActivate.IsBuildingOpen at @hour */
static gboolean
type_open_at(
	LfBuildingType type,
	gint           hour
){
	gint open;
	gint close;

	if (!lf_building_directory_get_hours(type, &open, &close))
		return FALSE;
	return open <= hour && close > hour;
}

/* the town's region, 0 without a town */
static gint
town_region(LfBuildingDirectory *self)
{
	return self->location != NULL ? (gint)lf_location_get_region_index(self->location) : 0;
}

gboolean
lf_building_directory_is_open(
	LfBuildingDirectory *self,
	gint                 key,
	LfWorldTime         *clock
){
	LfBuildingInfo *info;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), FALSE);

	info = find_info(self, key);
	if (info == NULL)
		return FALSE;
	if (is_shop(info->building_type) &&
	    lf_society_holiday_id(lf_world_time_to_classic(clock), town_region(self)) ==
	    lf_society_holiday_named("suns-rest"))
		return FALSE;
	return type_open_at(info->building_type, (gint)lf_world_time_get_hour(clock));
}

/* whether the building is a running quest's site in the town the
 * player is in (lf_quest_machine_is_building_site()) */
static gboolean
quest_site(
	LfSession      *session,
	LfBuildingInfo *info
){
	LfQuestMachine *machine;
	LfWorld *world;
	gint map_x;
	gint map_y;

	machine = session != NULL ? lf_session_get_quest_machine(session) : NULL;
	world = session != NULL ? lf_session_get_world(session) : NULL;
	if (machine == NULL || world == NULL)
		return FALSE;
	lf_world_get_map_pixel(world, &map_x, &map_y);
	return lf_quest_machine_is_building_site(machine, map_x, map_y, info->key);
}

/*
 * unlocked_by_rule:
 * BuildingIsUnlocked: guild halls by the hall's guild (any hour for a
 * rank with HallAccessAnytime), the thieves' and assassins' houses
 * (House2 with a faction) for members only, residences, shops (closed
 * on Sun's Rest) and the public buildings by their hours, the player's
 * ship.
 */
static gboolean
unlocked_by_rule(
	LfBuildingDirectory *self,
	LfBuildingInfo      *info,
	LfWorldTime         *clock
){
	g_autoptr(LfSession) session = NULL;
	LfGuildManager *guilds;
	LfBuildingType type;
	gint hour;

	session = (LfSession *)g_weak_ref_get(&self->session);
	guilds = session != NULL ? lf_session_get_guilds(session) : NULL;
	type = info->building_type;
	hour = (gint)lf_world_time_get_hour(clock);

	if (type == LF_BUILDING_TYPE_GUILD_HALL) {
		LfGuild *guild;

		guild = guilds != NULL ? lf_guild_manager_get_guild(guilds, info->faction_id) : NULL;
		return (guild != NULL && lf_guild_hall_access_anytime(guild)) || type_open_at(type, hour);
	}
	if (type == LF_BUILDING_TYPE_HOUSE2 && info->faction_id != 0)
		return guilds != NULL && lf_guild_manager_is_member(guilds, info->faction_id);
	/* PlayerActivate.BuildingIsUnlocked: a house is unlocked while it is
	 * a running quest's site (the guilds' initiations send the player
	 * into a residence of a manor or a palace, HOUSE1 never opens) */
	if (is_residence(type))
		return type_open_at(type, hour) || quest_site(session, info);
	if (is_shop(type)) {
		if (lf_society_holiday_id(lf_world_time_to_classic(clock), town_region(self)) ==
		    lf_society_holiday_named("suns-rest"))
			return FALSE;
		return type_open_at(type, hour);
	}
	if (type <= LF_BUILDING_TYPE_PALACE)
		return type_open_at(type, hour);
	if (type == LF_BUILDING_TYPE_SHIP && session != NULL) {
		LfEconomy *economy;

		economy = lf_session_get_economy(session);
		return economy != NULL && lf_bank_owns_ship(lf_economy_get_bank(economy));
	}
	return FALSE;
}

gboolean
lf_building_directory_is_door_locked(
	LfBuildingDirectory *self,
	LfHookBus           *hooks,
	gint                 key,
	LfWorldTime         *clock
){
	g_autoptr(LfHookEvent) event = NULL;
	LfBuildingInfo *info;
	gboolean locked;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), FALSE);
	g_return_val_if_fail(LF_IS_WORLD_TIME(clock), FALSE);

	info = find_info(self, key);
	if (info == NULL)
		return FALSE;
	locked = !unlocked_by_rule(self, info, clock);
	if (hooks == NULL)
		return locked;

	/* building-locked: allow opens, deny locks */
	event = lf_hook_event_new(LF_HOOK_BUILDING_LOCKED);
	lf_hook_event_set_int(event, "building-key", key);
	lf_hook_event_set_string(event, "building-type",
		lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type) != NULL
		? lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type) : "");
	if (lf_building_directory_get_display_name(self, key) != NULL)
		lf_hook_event_set_string(event, "building-name",
		                         lf_building_directory_get_display_name(self, key));
	lf_hook_event_set_int(event, "hour", (gint)lf_world_time_get_hour(clock));
	lf_hook_event_set_boolean(event, "locked", locked);
	lf_hook_bus_emit(hooks, event);
	switch (lf_hook_event_get_decision(event)) {
	case LF_HOOK_DECISION_ALLOW:
		return FALSE;
	case LF_HOOK_DECISION_DENY:
		return TRUE;
	default:
		return locked;
	}
}

/* --- discovery --- */

/* the discovered set of the current town, created on demand */
static GHashTable *
town_discovered(
	LfBuildingDirectory *self,
	gboolean             create
){
	GHashTable *set;

	if (self->location == NULL)
		return NULL;
	set = (GHashTable *)g_hash_table_lookup(self->discovered, GINT_TO_POINTER(self->map_id));
	if (set == NULL && create) {
		set = g_hash_table_new(g_direct_hash, g_direct_equal);
		g_hash_table_insert(self->discovered, GINT_TO_POINTER(self->map_id), set);
	}
	return set;
}

void
lf_building_directory_mark_discovered(
	LfBuildingDirectory *self,
	gint                 key
){
	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));

	if (find_info(self, key) == NULL)
		return;
	g_hash_table_add(town_discovered(self, TRUE), GINT_TO_POINTER(key));
}

gboolean
lf_building_directory_is_discovered(
	LfBuildingDirectory *self,
	gint                 key
){
	GHashTable *set;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);

	set = town_discovered(self, FALSE);
	return set != NULL && g_hash_table_contains(set, GINT_TO_POINTER(key));
}

void
lf_building_directory_translate(
	LfBuildingDirectory *self,
	const gfloat        *offset
){
	guint i;

	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->buildings->len; i++) {
		LfBuildingInfo *info;

		info = &g_array_index(self->buildings, LfBuildingInfo, i);
		info->position[0] += offset[0];
		info->position[1] += offset[1];
		info->position[2] += offset[2];
	}
	if (self->have_origin) {
		self->origin[0] += offset[0];
		self->origin[1] += offset[1];
		self->origin[2] += offset[2];
	}
}

void
lf_building_directory_set_origin(
	LfBuildingDirectory *self,
	const gfloat        *origin
){
	gfloat delta[3];
	guint i;

	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));
	g_return_if_fail(origin != NULL);

	/* the recorded positions move by the change of origin */
	for (i = 0; i < 3; i++)
		delta[i] = origin[i] - (self->have_origin ? self->origin[i] : 0.0f);
	for (i = 0; i < self->buildings->len; i++) {
		LfBuildingInfo *info;

		info = &g_array_index(self->buildings, LfBuildingInfo, i);
		info->position[0] += delta[0];
		info->position[1] += delta[1];
		info->position[2] += delta[2];
	}
	memcpy(self->origin, origin, sizeof(self->origin));
	self->have_origin = TRUE;
}

/* --- data and attachment --- */

void
lf_building_directory_set_data(
	LfBuildingDirectory *self,
	LfVfs               *vfs
){
	g_autoptr(GBytes) namegen = NULL;
	g_autoptr(GBytes) text = NULL;

	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));
	g_return_if_fail(vfs == NULL || LF_IS_VFS(vfs));

	g_clear_pointer(&self->pool, lf_society_name_pool_unref);
	g_clear_object(&self->names);
	g_clear_object(&self->text);
	if (vfs == NULL)
		return;
	self->pool = lf_society_name_pool_new_for_vfs(vfs, NULL);
	namegen = lf_vfs_map_arena2(vfs, "NAMEGEN.DAT", NULL);
	if (namegen != NULL) {
		g_autoptr(LfNamegenFile) file = NULL;

		file = lf_namegen_file_new_from_bytes(namegen, NULL);
		{
			LfNamegenFile *localized;

			/* M9: a translation pack's name banks over NAMEGEN.DAT */
			localized = lf_l10n_localize_namegen(lf_l10n_get_default(), file);
			g_clear_object(&file);
			file = localized;
		}
		if (file != NULL)
			self->names = lf_name_generator_new(file);
	}
	text = lf_vfs_map_arena2(vfs, "TEXT.RSC", NULL);
	if (text != NULL)
		self->text = lf_text_rsc_new_from_bytes(text, NULL);
}

/* interior-enter: the building the player walked into is discovered */
static gboolean
on_interior_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBuildingDirectory *self;
	gint x;
	gint y;
	gint record;

	self = LF_BUILDING_DIRECTORY(user_data);
	x = lf_hook_event_get_int(event, "block-x", -1);
	y = lf_hook_event_get_int(event, "block-y", -1);
	record = lf_hook_event_get_int(event, "building-index", -1);
	if (x >= 0 && y >= 0 && record >= 0)
		lf_building_directory_mark_discovered(self,
			lf_building_directory_make_key((guint)x, (guint)y, (guint)record));
	return FALSE;
}

/*
 * reveal_guild_halls:
 * ThievesGuild / DarkBrotherhood.RevealGuildHallOnMap: their members see
 * the guild's buildings of every town they reach (attached only).
 */
static void
reveal_guild_halls(LfBuildingDirectory *self)
{
	g_autoptr(LfSession) session = NULL;
	LfGuildManager *guilds;
	guint kind;

	session = (LfSession *)g_weak_ref_get(&self->session);
	guilds = session != NULL ? lf_session_get_guilds(session) : NULL;
	if (guilds == NULL)
		return;
	for (kind = LF_GUILD_KIND_THIEVES_GUILD; kind <= LF_GUILD_KIND_DARK_BROTHERHOOD; kind++) {
		g_autoptr(GPtrArray) halls = NULL;
		LfGuild *guild;
		guint i;

		guild = lf_guild_manager_get_membership(guilds, (LfGuildKind)kind);
		if (guild == NULL)
			continue;
		halls = lf_building_directory_find_by_faction(self, lf_guild_get_faction_id(guild));
		for (i = 0; i < halls->len; i++)
			lf_building_directory_mark_discovered(self,
				((const LfBuildingInfo *)g_ptr_array_index(halls, i))->key);
	}
}

/* location-enter, after the session set the town: its origin, the halls */
static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBuildingDirectory *self;

	(void)event;
	self = LF_BUILDING_DIRECTORY(user_data);
	origin_from_session(self);
	reveal_guild_halls(self);
	return FALSE;
}

void
lf_building_directory_attach(
	LfBuildingDirectory *self,
	LfSession           *session
){
	g_autoptr(LfSession) current = NULL;
	LfHookBus *hooks;

	g_return_if_fail(LF_IS_BUILDING_DIRECTORY(self));
	g_return_if_fail(LF_IS_SESSION(session));

	current = (LfSession *)g_weak_ref_get(&self->session);
	if (current == session)
		return;
	detach(self);
	g_weak_ref_set(&self->session, session);
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(hooks);
		self->interior_hook = lf_hook_bus_connect(hooks, LF_HOOK_INTERIOR_ENTER,
		                                          on_interior_enter, self, NULL,
		                                          LF_HOOK_PRIORITY_DEFAULT);
		self->location_hook = lf_hook_bus_connect(hooks, LF_HOOK_LOCATION_ENTER,
		                                          on_location_enter, self, NULL,
		                                          LF_HOOK_PRIORITY_LATE);
	}
	lf_building_directory_set_data(self, lf_session_get_vfs(session));
	origin_from_session(self);
}

/* --- the town map's name plates --- */

/*
 * get_building_name (LfAutomapNameProvider):
 * ExteriorAutomap.CreateBuildingNameplates: a building of the current
 * town shows its custom name, or its name once discovered (a door
 * clicked, the building entered, a "where is" answer, a quest), and
 * nothing while undiscovered or when it is a residence (M6 integration:
 * DFU's empty default plate); a building the directory does not know
 * shows the type of a public building, as the town map does without a
 * directory.
 */
static gchar *
get_building_name(
	LfAutomapNameProvider           *provider,
	LfExteriorAutomap               *automap,
	const LfExteriorAutomapBuilding *building
){
	LfBuildingDirectory *self;
	LfBuildingInfo *info;
	const gchar *custom;
	gint key;
	gint type;

	(void)automap;
	self = LF_BUILDING_DIRECTORY(provider);
	if (building == NULL)
		return NULL;
	key = lf_building_directory_make_key(building->key.block_x, building->key.block_y,
	                                     building->key.record);
	info = find_info(self, key);
	if (info != NULL) {
		custom = (const gchar *)g_hash_table_lookup(self->custom, GINT_TO_POINTER(key));
		if (custom != NULL)
			return g_strdup(custom);
		type = (gint)info->building_type;
		if (lf_exterior_automap_is_residence(type) || !lf_building_directory_is_discovered(self, key) ||
		    info->name == NULL)
			return NULL;
		return g_strdup(info->name);
	} else {
		type = building->building_type;
	}
	if (type < 0 || lf_exterior_automap_is_residence(type) || type == LF_BUILDING_TYPE_HOUSE5 ||
	    type == LF_BUILDING_TYPE_HOUSE6 || type == LF_BUILDING_TYPE_SHIP ||
	    type == LF_BUILDING_TYPE_TOWN4 || type == LF_BUILDING_TYPE_TOWN23 ||
	    type > LF_BUILDING_TYPE_SHIP)
		return NULL;
	return g_strdup(lf_exterior_automap_type_name(type));
}

static void
lf_building_directory_name_provider_init(LfAutomapNameProviderInterface *iface)
{
	iface->get_building_name = get_building_name;
}

/* --- saves --- */

GVariant *
lf_building_directory_save_state(LfBuildingDirectory *self)
{
	GVariantBuilder builder;
	GVariantBuilder towns;
	GHashTableIter iter;
	gpointer map_id;
	gpointer set;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), NULL);

	g_variant_builder_init(&towns, G_VARIANT_TYPE("a(iai)"));
	g_hash_table_iter_init(&iter, self->discovered);
	while (g_hash_table_iter_next(&iter, &map_id, &set)) {
		GVariantBuilder keys;
		GHashTableIter keys_iter;
		gpointer key;

		g_variant_builder_init(&keys, G_VARIANT_TYPE("ai"));
		g_hash_table_iter_init(&keys_iter, (GHashTable *)set);
		while (g_hash_table_iter_next(&keys_iter, &key, NULL))
			g_variant_builder_add(&keys, "i", GPOINTER_TO_INT(key));
		g_variant_builder_add(&towns, "(i@ai)", GPOINTER_TO_INT(map_id),
		                      g_variant_builder_end(&keys));
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_BUILDING_DIRECTORY_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "discovered", g_variant_builder_end(&towns));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_building_directory_restore_state(
	LfBuildingDirectory  *self,
	GVariant             *state,
	GError              **error
){
	g_autoptr(GVariant) towns = NULL;
	GVariantIter iter;
	GVariant *keys;
	guint32 version;
	gint map_id;

	g_return_val_if_fail(LF_IS_BUILDING_DIRECTORY(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_hash_table_remove_all(self->discovered);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buildings: state is not a{sv}");
		return FALSE;
	}
	if (!g_variant_lookup(state, "version", "u", &version)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buildings: no version");
		return FALSE;
	}
	if (version != LF_BUILDING_DIRECTORY_STATE_VERSION) {
		g_set_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "buildings: state version %u, expected %u", version,
		            LF_BUILDING_DIRECTORY_STATE_VERSION);
		return FALSE;
	}
	towns = g_variant_lookup_value(state, "discovered", NULL);
	if (towns == NULL)
		return TRUE;
	if (!g_variant_is_of_type(towns, G_VARIANT_TYPE("a(iai)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "buildings: malformed state");
		return FALSE;
	}
	g_variant_iter_init(&iter, towns);
	while (g_variant_iter_next(&iter, "(i@ai)", &map_id, &keys)) {
		GHashTable *set;
		GVariantIter key_iter;
		gint key;

		set = g_hash_table_new(g_direct_hash, g_direct_equal);
		g_variant_iter_init(&key_iter, keys);
		while (g_variant_iter_next(&key_iter, "i", &key))
			g_hash_table_add(set, GINT_TO_POINTER(key));
		g_hash_table_replace(self->discovered, GINT_TO_POINTER(map_id), set);
		g_variant_unref(keys);
	}
	return TRUE;
}
