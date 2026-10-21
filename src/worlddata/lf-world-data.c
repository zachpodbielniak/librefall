/*
 * lf-world-data.c - the world-data replacement layer (blocks, locations, buildings)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/Utility/AssetInjection/
 * WorldDataReplacement.cs (original author Hazelnut) and the
 * BuildingReplacementData application of Assets/Scripts/API/BlocksFile.cs,
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * Daggerfall Unity looks a file up by name, first among the loose files
 * of StreamingAssets/WorldData and then in the mods (last loaded first),
 * and caches what it found.  Here every source registers its overrides
 * up front with a priority (loose files above every mod, later mods
 * above earlier ones, ties to the later registration), and the readers
 * ask the registry for the winner: LfBlocksFile for blocks and the
 * buildings laid on them, LfMapsFile for replaced and added locations.
 * The readers drop their caches on LfWorldData::changed, so a mod loaded
 * or unloaded mid-game is seen the next time a block or region is read.
 *
 * Departures, each because the registry is not a cache of file lookups:
 *   - new locations take the indices after a region's classic ones in
 *     name order rather than file enumeration order (stable across
 *     machines);
 *   - new block names get no index of their own here: LfBlocksFile hands
 *     them indices past BLOCKS.BSA's count as they are first asked for;
 *   - a variant (quest WorldUpdate, lf_world_data_apply_world_update())
 *     chosen for one location ("block ... at L in region R", "building
 *     ... at L in region R") is seen by the location builder
 *     (lf_world_data_resolve_rmb_at()); the other readers of a block by
 *     name (automap, NPCs, economy) see the block's plain or
 *     every-location variant.
 */

#include "librefall.h"
#include "formats/lf-block-private.h"
#include "formats/lf-maps-file-private.h"
#include "worlddata/lf-world-data-json-private.h"
#include "worlddata/lf-world-data-private.h"

#include <string.h>

#define WORLD_DATA_VFS_KEY "lf-world-data"

G_DEFINE_ENUM_TYPE(LfWorldDataFormat, lf_world_data_format,
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_FORMAT_JSON, "json"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_FORMAT_YAML, "yaml"))

G_DEFINE_ENUM_TYPE(LfWorldDataKind, lf_world_data_kind,
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_KIND_BLOCK, "block"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_KIND_LOCATION, "location"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_KIND_NEW_LOCATION, "new-location"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_KIND_BUILDING, "building"),
	G_DEFINE_ENUM_VALUE(LF_WORLD_DATA_KIND_STATIONS, "stations"))

/* ================================================================== */
/* LfWorldDataBuilding                                                 */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfWorldDataBuilding, lf_world_data_building,
                    lf_world_data_building_ref, lf_world_data_building_unref)

LfWorldDataBuilding *
lf_world_data_building_new_private(
	LfRmbBlock   *block,
	const guint8 *automap
){
	LfWorldDataBuilding *self;

	self = g_new0(LfWorldDataBuilding, 1);
	self->ref_count = 1;
	self->block = lf_rmb_block_ref(block);
	if (automap != NULL)
		self->automap = (guint8 *)g_memdup2(automap, LF_WORLD_DATA_AUTOMAP_BYTES);
	return self;
}

LfWorldDataBuilding *
lf_world_data_building_new_from_block(
	LfRmbBlock *block,
	guint       record
){
	g_autoptr(LfRmbBlock) one = NULL;
	LfRmbSubRecord *sub;

	g_return_val_if_fail(block != NULL, NULL);
	if (record >= block->subrecords->len)
		return NULL;

	one = lf_rmb_block_new_empty("building");
	lf_rmb_block_set_subrecord_count(one, 1);
	one->num_block_data_records = 1;
	sub = &g_array_index(one->subrecords, LfRmbSubRecord, 0);
	*sub = g_array_index(block->subrecords, LfRmbSubRecord, record);
	lf_rmb_part_copy_into(&one->parts[0], &block->parts[2 * record]);
	lf_rmb_part_copy_into(&one->parts[1], &block->parts[2 * record + 1]);
	one->building_data[0] = block->building_data[record];
	one->block_positions[0] = block->block_positions[record];
	return lf_world_data_building_new_private(one, NULL);
}

LfWorldDataBuilding *
lf_world_data_building_ref(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_world_data_building_unref(LfWorldDataBuilding *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	lf_rmb_block_unref(self->block);
	g_free(self->automap);
	g_free(self);
}

guint16
lf_world_data_building_get_faction_id(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->block->building_data[0].faction_id;
}

guint8
lf_world_data_building_get_building_type(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->block->building_data[0].building_type;
}

guint8
lf_world_data_building_get_quality(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->block->building_data[0].quality;
}

guint16
lf_world_data_building_get_name_seed(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->block->building_data[0].name_seed;
}

LfRmbBlock *
lf_world_data_building_get_block(LfWorldDataBuilding *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->block;
}

const guint8 *
lf_world_data_building_get_automap(
	LfWorldDataBuilding *self,
	guint               *n_bytes
){
	g_return_val_if_fail(self != NULL, NULL);
	if (n_bytes != NULL)
		*n_bytes = self->automap != NULL ? LF_WORLD_DATA_AUTOMAP_BYTES : 0;
	return self->automap;
}

/*
 * lf_world_data_building_apply:
 * BlocksFile.ReadRmbBlockData (a classic block: the whole subrecord) and
 * WorldDataReplacement.ReplaceRmbBlockBuildingData (an override block:
 * exterior and interior only).  In both the building type always
 * replaces the block's and the other three values only when non-zero.
 * The block's position table follows the subrecord when the position
 * changes, so every reader of either sees the same building.
 */
gboolean
lf_world_data_building_apply(
	LfWorldDataBuilding *self,
	LfRmbBlock          *block,
	guint                record,
	gboolean             keep_position
){
	const LfRmbSubRecord *src;
	const LfRmbBuildingData *bd;
	LfRmbSubRecord *dst;
	LfRmbBuildingData *out;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(block != NULL, FALSE);
	if (record >= block->subrecords->len)
		return FALSE;

	src = &g_array_index(self->block->subrecords, LfRmbSubRecord, 0);
	dst = &g_array_index(block->subrecords, LfRmbSubRecord, record);
	dst->exterior_header = src->exterior_header;
	dst->interior_header = src->interior_header;
	lf_rmb_part_copy_into(&block->parts[2 * record], &self->block->parts[0]);
	lf_rmb_part_copy_into(&block->parts[2 * record + 1], &self->block->parts[1]);
	if (!keep_position) {
		dst->x_pos = src->x_pos;
		dst->z_pos = src->z_pos;
		dst->y_rotation = src->y_rotation;
		block->block_positions[record].x_pos = src->x_pos;
		block->block_positions[record].z_pos = src->z_pos;
		block->block_positions[record].y_rotation = src->y_rotation;
	}

	bd = &self->block->building_data[0];
	out = &block->building_data[record];
	if (bd->faction_id > 0)
		out->faction_id = bd->faction_id;
	out->building_type = bd->building_type;
	if (bd->quality > 0)
		out->quality = bd->quality;
	if (bd->name_seed > 0)
		out->name_seed = bd->name_seed;

	/* ApplyBuildingReplacementAutoMapData: 30 leaves the byte alone */
	if (self->automap != NULL) {
		for (i = 0; i < LF_WORLD_DATA_AUTOMAP_BYTES; i++) {
			if (self->automap[i] != LF_WORLD_DATA_AUTOMAP_KEEP)
				block->automap[i] = self->automap[i];
		}
	}
	return TRUE;
}

/* ================================================================== */
/* LfWorldDataStation (gaps, G10)                                      */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfWorldDataStation, lf_world_data_station, lf_world_data_station_copy,
                    lf_world_data_station_free)

LfWorldDataStation *
lf_world_data_station_copy(const LfWorldDataStation *self)
{
	LfWorldDataStation *copy;

	g_return_val_if_fail(self != NULL, NULL);
	copy = g_new0(LfWorldDataStation, 1);
	copy->station = g_strdup(self->station);
	copy->block = g_strdup(self->block);
	copy->record = self->record;
	copy->location = g_strdup(self->location);
	memcpy(copy->position, self->position, sizeof(copy->position));
	return copy;
}

void
lf_world_data_station_free(LfWorldDataStation *self)
{
	if (self == NULL)
		return;
	g_free(self->station);
	g_free(self->block);
	g_free(self->location);
	g_free(self);
}

void
lf_world_data_station_to_engine(
	const LfWorldDataStation *self,
	gfloat                   *out
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(out != NULL);

	/* the interior builder's record_to_engine(): (x, -y, z) * scale, Z negated */
	out[0] = self->position[0] * LF_WORLD_SCALE;
	out[1] = -self->position[1] * LF_WORLD_SCALE;
	out[2] = -self->position[2] * LF_WORLD_SCALE;
}

/* ================================================================== */
/* File names                                                          */
/* ================================================================== */

/* what a world-data file name says */
typedef struct {
	LfWorldDataKind  kind;
	gchar           *variant;      /* "" for none */
	gchar           *block_name;   /* block, building */
	gchar           *new_name;     /* new-location: the file's tag */
	guint            region;       /* location, new-location */
	guint            index;        /* location */
	guint            block_index;  /* building (informative) */
	guint            record;       /* building */
} FileName;

static void
file_name_clear(FileName *fn)
{
	g_clear_pointer(&fn->variant, g_free);
	g_clear_pointer(&fn->block_name, g_free);
	g_clear_pointer(&fn->new_name, g_free);
}

/* reads a decimal number at *p, advancing it; FALSE when there is none */
static gboolean
read_uint(
	const gchar **p,
	guint        *out
){
	guint64 value;
	const gchar *s;

	s = *p;
	if (!g_ascii_isdigit(*s))
		return FALSE;
	value = 0;
	while (g_ascii_isdigit(*s)) {
		value = value * 10 + (guint64)(*s - '0');
		if (value > G_MAXINT32)
			return FALSE;
		s++;
	}
	*out = (guint)value;
	*p = s;
	return TRUE;
}

/* the base name without its .json / .yaml / .yml, or NULL */
static gchar *
strip_extension(const gchar *file_name)
{
	static const gchar * const extensions[] = { ".json", ".yaml", ".yml", NULL };
	gsize len;
	guint i;

	len = strlen(file_name);
	for (i = 0; extensions[i] != NULL; i++) {
		gsize ext;

		ext = strlen(extensions[i]);
		if (len > ext && g_ascii_strcasecmp(file_name + len - ext, extensions[i]) == 0)
			return g_strndup(file_name, len - ext);
	}
	return NULL;
}

/* the end of "NAME.RMB" / "NAME.RDB" inside @stem (case-insensitive), or NULL */
static const gchar *
find_block_extension(
	const gchar *stem,
	gboolean     rmb_only
){
	const gchar *p;

	for (p = stem; *p != '\0'; p++) {
		if (p[0] == '.' && p != stem &&
		    (g_ascii_strncasecmp(p, ".RMB", 4) == 0 ||
		     (!rmb_only && g_ascii_strncasecmp(p, ".RDB", 4) == 0)))
			return p + 4;
	}
	return NULL;
}

static gboolean
parse_file_name(
	const gchar *file_name,
	FileName    *fn
){
	g_autofree gchar *stem = NULL;
	const gchar *p;
	const gchar *end;

	memset(fn, 0, sizeof(*fn));
	stem = strip_extension(file_name);
	if (stem == NULL)
		return FALSE;

	/* locationnew-NAME-R[variant]: NAME may hold '-', the region is
	 * the last dash's number */
	if (g_ascii_strncasecmp(stem, "locationnew-", 12) == 0) {
		const gchar *dash;

		p = stem + 12;
		for (dash = p + strlen(p); dash > p; dash--) {
			const gchar *q;
			guint region;

			if (dash[-1] != '-')
				continue;
			q = dash;
			if (read_uint(&q, &region) && dash - 1 > p) {
				fn->kind = LF_WORLD_DATA_KIND_NEW_LOCATION;
				fn->new_name = g_strndup(p, (gsize)(dash - 1 - p));
				fn->region = region;
				fn->variant = g_strdup(q);
				return TRUE;
			}
		}
		return FALSE;
	}

	/* gaps (G10): stations-NAME, librefall's own station records (no variants) */
	if (g_ascii_strncasecmp(stem, "stations-", 9) == 0 && stem[9] != '\0') {
		fn->kind = LF_WORLD_DATA_KIND_STATIONS;
		fn->new_name = g_strdup(stem + 9);
		fn->variant = g_strdup("");
		return TRUE;
	}

	/* location-R-I[variant] */
	if (g_ascii_strncasecmp(stem, "location-", 9) == 0) {
		p = stem + 9;
		if (!read_uint(&p, &fn->region) || *p != '-')
			return FALSE;
		p++;
		if (!read_uint(&p, &fn->index))
			return FALSE;
		fn->kind = LF_WORLD_DATA_KIND_LOCATION;
		fn->variant = g_strdup(p);
		return TRUE;
	}

	/* NAME.RMB-I-buildingN[variant] */
	end = find_block_extension(stem, TRUE);
	if (end != NULL && *end == '-') {
		p = end + 1;
		if (!read_uint(&p, &fn->block_index) || g_ascii_strncasecmp(p, "-building", 9) != 0)
			return FALSE;
		p += 9;
		if (!read_uint(&p, &fn->record))
			return FALSE;
		fn->kind = LF_WORLD_DATA_KIND_BUILDING;
		fn->block_name = g_ascii_strup(stem, end - stem);
		fn->variant = g_strdup(p);
		return TRUE;
	}

	/* NAME.RMB[variant] / NAME.RDB[variant] */
	end = find_block_extension(stem, FALSE);
	if (end != NULL) {
		fn->kind = LF_WORLD_DATA_KIND_BLOCK;
		fn->block_name = g_ascii_strup(stem, end - stem);
		fn->variant = g_strdup(end);
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_world_data_file_kind(
	const gchar      *file_name,
	LfWorldDataKind  *out_kind,
	gchar           **out_variant
){
	FileName fn;

	g_return_val_if_fail(file_name != NULL, FALSE);

	if (!parse_file_name(file_name, &fn))
		return FALSE;
	if (out_kind != NULL)
		*out_kind = fn.kind;
	if (out_variant != NULL)
		*out_variant = g_strdup(fn.variant);
	file_name_clear(&fn);
	return TRUE;
}

LfWorldDataFormat
lf_world_data_format_for_file(const gchar *file_name)
{
	g_return_val_if_fail(file_name != NULL, LF_WORLD_DATA_FORMAT_JSON);

	if (g_str_has_suffix(file_name, ".yaml") || g_str_has_suffix(file_name, ".yml") ||
	    g_str_has_suffix(file_name, ".YAML") || g_str_has_suffix(file_name, ".YML"))
		return LF_WORLD_DATA_FORMAT_YAML;
	return LF_WORLD_DATA_FORMAT_JSON;
}

static const gchar *
extension_for(LfWorldDataFormat format)
{
	return format == LF_WORLD_DATA_FORMAT_YAML ? "yaml" : "json";
}

gchar *
lf_world_data_block_file_name(
	const gchar       *block_name,
	LfWorldDataFormat  format
){
	g_return_val_if_fail(block_name != NULL, NULL);
	return g_strdup_printf("%s.%s", block_name, extension_for(format));
}

gchar *
lf_world_data_location_file_name(
	guint              region,
	guint              location,
	LfWorldDataFormat  format
){
	return g_strdup_printf("location-%u-%u.%s", region, location, extension_for(format));
}

gchar *
lf_world_data_new_location_file_name(
	const gchar       *name,
	guint              region,
	LfWorldDataFormat  format
){
	g_return_val_if_fail(name != NULL, NULL);
	return g_strdup_printf("locationnew-%s-%u.%s", name, region, extension_for(format));
}

gchar *
lf_world_data_stations_file_name(
	const gchar       *name,
	LfWorldDataFormat  format
){
	g_return_val_if_fail(name != NULL, NULL);
	return g_strdup_printf("stations-%s.%s", name, extension_for(format));
}

gchar *
lf_world_data_building_file_name(
	const gchar       *block_name,
	guint              block_index,
	guint              record,
	LfWorldDataFormat  format
){
	g_return_val_if_fail(block_name != NULL, NULL);
	return g_strdup_printf("%s-%u-building%u.%s", block_name, block_index, record,
	                       extension_for(format));
}

/* ================================================================== */
/* LfWorldData                                                         */
/* ================================================================== */

/* one registration */
typedef struct {
	LfWorldDataKind  kind;
	gchar           *owner;
	gchar           *variant;    /* "" active, else a quest variant */
	gint             priority;
	guint64          serial;     /* registration order, ties go to the later */
	gpointer         value;      /* LfRmbBlock, LfRdbBlock, LfLocation, LfWorldDataBuilding */
	LfBlockType      block_type; /* for blocks */
} Entry;

struct _LfWorldData {
	GObject      parent_instance;

	GMutex       lock;         /* everything below; readers stream on worker threads */
	GHashTable  *entries;      /* map key -> GPtrArray of Entry */
	GHashTable  *owner_prios;  /* owner -> GINT_TO_POINTER(priority) */
	GPtrArray   *failures;     /* GError */
	guint64      next_serial;
	GHashTable  *selected;     /* G7: map key -> the active variant (gchar *); lock held */
	GHashTable  *selected_files; /* G7: map key -> the file name it was chosen by (gchar *) */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfWorldData, lf_world_data, G_TYPE_OBJECT)

static void
entry_free(gpointer data)
{
	Entry *e;

	e = (Entry *)data;
	switch (e->kind) {
	case LF_WORLD_DATA_KIND_BLOCK:
		if (e->block_type == LF_BLOCK_TYPE_RDB)
			lf_rdb_block_unref((LfRdbBlock *)e->value);
		else
			lf_rmb_block_unref((LfRmbBlock *)e->value);
		break;
	case LF_WORLD_DATA_KIND_LOCATION:
	case LF_WORLD_DATA_KIND_NEW_LOCATION:
		lf_location_unref((LfLocation *)e->value);
		break;
	case LF_WORLD_DATA_KIND_BUILDING:
		lf_world_data_building_unref((LfWorldDataBuilding *)e->value);
		break;
	case LF_WORLD_DATA_KIND_STATIONS:
		g_ptr_array_unref((GPtrArray *)e->value);
		break;
	default:
		break;
	}
	g_free(e->owner);
	g_free(e->variant);
	g_free(e);
}

static void
lf_world_data_finalize(GObject *object)
{
	LfWorldData *self;

	self = LF_WORLD_DATA(object);
	g_hash_table_unref(self->entries);
	g_hash_table_unref(self->owner_prios);
	g_ptr_array_unref(self->failures);
	g_hash_table_unref(self->selected);
	g_hash_table_unref(self->selected_files);
	g_mutex_clear(&self->lock);

	G_OBJECT_CLASS(lf_world_data_parent_class)->finalize(object);
}

static void
lf_world_data_class_init(LfWorldDataClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_world_data_finalize;

	/**
	 * LfWorldData::changed:
	 * @self: the registry
	 *
	 * An override was added or removed; readers drop what they cached.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
	                                       G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                       G_TYPE_NONE, 0);
}

static void
lf_world_data_init(LfWorldData *self)
{
	g_mutex_init(&self->lock);
	self->entries = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)g_ptr_array_unref);
	self->owner_prios = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->failures = g_ptr_array_new_with_free_func((GDestroyNotify)g_error_free);
	self->next_serial = 1;
	self->selected = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->selected_files = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfWorldData *
lf_world_data_new(void)
{
	return (LfWorldData *)g_object_new(LF_TYPE_WORLD_DATA, NULL);
}

LfWorldData *
lf_world_data_get_for_vfs(LfVfs *vfs)
{
	LfWorldData *self;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	self = (LfWorldData *)g_object_get_data(G_OBJECT(vfs), WORLD_DATA_VFS_KEY);
	if (self == NULL) {
		self = lf_world_data_new();
		g_object_set_data_full(G_OBJECT(vfs), WORLD_DATA_VFS_KEY, self, g_object_unref);
	}
	return self;
}

/* the map key of a registration: kind prefix + upper-case name parts */
static gchar *
block_key(const gchar *name)
{
	g_autofree gchar *upper = NULL;

	upper = g_ascii_strup(name, -1);
	return g_strconcat("b:", upper, NULL);
}

static gchar *
location_key(
	guint region,
	guint location
){
	return g_strdup_printf("l:%u:%u", region, location);
}

static gchar *
new_location_key(
	guint        region,
	const gchar *name
){
	return g_strdup_printf("n:%u:%s", region, name);
}

static gchar *
building_key(
	const gchar *block_name,
	guint        record
){
	g_autofree gchar *upper = NULL;

	upper = g_ascii_strup(block_name, -1);
	return g_strdup_printf("u:%s:%u", upper, record);
}

/* the kind prefix of @kind's keys */
static const gchar *
kind_prefix(LfWorldDataKind kind)
{
	switch (kind) {
	case LF_WORLD_DATA_KIND_BLOCK:
		return "b:";
	case LF_WORLD_DATA_KIND_LOCATION:
		return "l:";
	case LF_WORLD_DATA_KIND_NEW_LOCATION:
		return "n:";
	case LF_WORLD_DATA_KIND_STATIONS:
		return "s:";
	case LF_WORLD_DATA_KIND_BUILDING:
	default:
		return "u:";
	}
}

/* the map key for a public key ("NAME", "R:I", "R:NAME", "NAME:REC") */
static gchar *
map_key(
	LfWorldDataKind  kind,
	const gchar     *key
){
	if (kind == LF_WORLD_DATA_KIND_BLOCK || kind == LF_WORLD_DATA_KIND_BUILDING ||
	    kind == LF_WORLD_DATA_KIND_STATIONS) {
		g_autofree gchar *upper = NULL;

		upper = g_ascii_strup(key, -1);
		return g_strconcat(kind_prefix(kind), upper, NULL);
	}
	return g_strconcat(kind_prefix(kind), key, NULL);
}

/* the resolved priority (lock held) */
static gint
resolve_priority(
	LfWorldData *self,
	const gchar *owner,
	gint         priority
){
	gpointer value;

	if (priority != LF_WORLD_DATA_PRIORITY_OWNER)
		return priority;
	if (owner != NULL && g_hash_table_lookup_extended(self->owner_prios, owner, NULL, &value))
		return GPOINTER_TO_INT(value);
	return 0;
}

static void
emit_changed(LfWorldData *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/*
 * insert:
 * Registers @value (ownership taken) under @key.  An owner registering
 * the same key and variant again replaces its earlier entry, as a mod
 * reloading a file does.
 */
static void
insert(
	LfWorldData     *self,
	LfWorldDataKind  kind,
	gchar           *key,
	const gchar     *variant,
	gpointer         value,
	LfBlockType      block_type,
	const gchar     *owner,
	gint             priority
){
	GPtrArray *list;
	Entry *e;
	guint i;

	e = g_new0(Entry, 1);
	e->kind = kind;
	e->owner = g_strdup(owner != NULL ? owner : "");
	e->variant = g_strdup(variant != NULL ? variant : "");
	e->value = value;
	e->block_type = block_type;

	g_mutex_lock(&self->lock);
	e->priority = resolve_priority(self, owner, priority);
	e->serial = self->next_serial++;
	list = (GPtrArray *)g_hash_table_lookup(self->entries, key);
	if (list == NULL) {
		list = g_ptr_array_new_with_free_func(entry_free);
		g_hash_table_insert(self->entries, key, list);
	} else {
		g_free(key);
		for (i = 0; i < list->len; i++) {
			Entry *old;

			old = (Entry *)g_ptr_array_index(list, i);
			if (g_strcmp0(old->owner, e->owner) == 0 && g_strcmp0(old->variant, e->variant) == 0 &&
			    (kind != LF_WORLD_DATA_KIND_BLOCK || old->block_type == block_type)) {
				g_ptr_array_remove_index(list, i);
				break;
			}
		}
	}
	g_ptr_array_add(list, e);
	g_mutex_unlock(&self->lock);

	emit_changed(self);
}

/* the active winner of @key (lock held), optionally of one block type */
static Entry *
winner_at(
	LfWorldData *self,
	const gchar *key,
	LfBlockType  block_type,
	const gchar *at
){
	const gchar *want;
	GPtrArray *list;
	Entry *best;
	guint pass;
	guint i;

	list = (GPtrArray *)g_hash_table_lookup(self->entries, key);
	if (list == NULL)
		return NULL;

	/* G7: a chosen variant (lf_world_data_select_variant()) is looked for first, the
	 * one chosen for this location (@at, "R:L") before the one for every location; the
	 * plain entries are the fallback, so a choice nothing registered changes nothing */
	want = NULL;
	if (at != NULL) {
		g_autofree gchar *local = g_strconcat(key, "@", at, NULL);

		want = (const gchar *)g_hash_table_lookup(self->selected, local);
	}
	if (want == NULL)
		want = (const gchar *)g_hash_table_lookup(self->selected, key);
	best = NULL;
	for (pass = want != NULL ? 0 : 1; pass < 2 && best == NULL; pass++) {
		for (i = 0; i < list->len; i++) {
			Entry *e;

			e = (Entry *)g_ptr_array_index(list, i);
			if (pass == 0 ? g_strcmp0(e->variant, want) != 0 : e->variant[0] != '\0')
				continue;
			if (block_type != LF_BLOCK_TYPE_UNKNOWN && e->block_type != block_type)
				continue;
			if (best == NULL || e->priority > best->priority ||
			    (e->priority == best->priority && e->serial > best->serial))
				best = e;
		}
	}
	return best;
}

/* the winner for every location */
static Entry *
winner(
	LfWorldData *self,
	const gchar *key,
	LfBlockType  block_type
){
	return winner_at(self, key, block_type, NULL);
}

void
lf_world_data_set_owner_priority(
	LfWorldData *self,
	const gchar *owner,
	gint         priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(owner != NULL);

	g_mutex_lock(&self->lock);
	g_hash_table_insert(self->owner_prios, g_strdup(owner), GINT_TO_POINTER(priority));
	g_mutex_unlock(&self->lock);
}

void
lf_world_data_add_rmb_block(
	LfWorldData *self,
	LfRmbBlock  *block,
	const gchar *owner,
	gint         priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(block != NULL);

	insert(self, LF_WORLD_DATA_KIND_BLOCK, block_key(lf_rmb_block_get_name(block)), "",
	       lf_rmb_block_ref(block), LF_BLOCK_TYPE_RMB, owner, priority);
}

void
lf_world_data_add_rdb_block(
	LfWorldData *self,
	LfRdbBlock  *block,
	const gchar *owner,
	gint         priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(block != NULL);

	insert(self, LF_WORLD_DATA_KIND_BLOCK, block_key(lf_rdb_block_get_name(block)), "",
	       lf_rdb_block_ref(block), LF_BLOCK_TYPE_RDB, owner, priority);
}

/* a copy of @location placed at @region / @index (G_MAXUINT: unplaced) */
static LfLocation *
placed_copy(
	LfLocation *location,
	guint       region,
	guint       index
){
	LfLocation *copy;

	copy = lf_location_copy(location);
	copy->region_index = region;
	if (index != G_MAXUINT) {
		copy->location_index = index;
		/* AddLocationToRegion / AddNewDFLocationVariant */
		copy->exterior_header.unknown2 = index;
	}
	return copy;
}

void
lf_world_data_add_location(
	LfWorldData *self,
	guint        region,
	guint        location,
	LfLocation  *replacement,
	const gchar *owner,
	gint         priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(replacement != NULL);

	insert(self, LF_WORLD_DATA_KIND_LOCATION, location_key(region, location), "",
	       placed_copy(replacement, region, location), LF_BLOCK_TYPE_UNKNOWN, owner, priority);
}

void
lf_world_data_add_new_location(
	LfWorldData *self,
	guint        region,
	LfLocation  *location,
	const gchar *owner,
	gint         priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(location != NULL);

	insert(self, LF_WORLD_DATA_KIND_NEW_LOCATION,
	       new_location_key(region, lf_location_get_name(location)), "",
	       placed_copy(location, region, G_MAXUINT), LF_BLOCK_TYPE_UNKNOWN, owner, priority);
}

void
lf_world_data_add_building(
	LfWorldData         *self,
	const gchar         *block_name,
	guint                record,
	LfWorldDataBuilding *building,
	const gchar         *owner,
	gint                 priority
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(block_name != NULL);
	g_return_if_fail(building != NULL);

	insert(self, LF_WORLD_DATA_KIND_BUILDING, building_key(block_name, record), "",
	       lf_world_data_building_ref(building), LF_BLOCK_TYPE_UNKNOWN, owner, priority);
}

/* the map key of a station file: "s:" + its name, upper case */
static gchar *
stations_key(const gchar *name)
{
	g_autofree gchar *upper = NULL;

	upper = g_ascii_strup(name, -1);
	return g_strconcat("s:", upper, NULL);
}

void
lf_world_data_add_stations(
	LfWorldData *self,
	const gchar *name,
	GPtrArray   *stations,
	const gchar *owner,
	gint         priority
){
	GPtrArray *copy;
	guint i;

	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(name != NULL);
	g_return_if_fail(stations != NULL);

	copy = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_data_station_free);
	for (i = 0; i < stations->len; i++)
		g_ptr_array_add(copy, lf_world_data_station_copy((const LfWorldDataStation *)g_ptr_array_index(stations, i)));
	insert(self, LF_WORLD_DATA_KIND_STATIONS, stations_key(name), "", copy, LF_BLOCK_TYPE_UNKNOWN, owner,
	       priority);
}

static gint
compare_keys(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GPtrArray *
lf_world_data_list_stations(
	LfWorldData *self,
	const gchar *block_name,
	guint        record,
	const gchar *location
){
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	GPtrArray *out;
	guint i;
	guint j;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_data_station_free);
	keys = g_ptr_array_new();
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->entries);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		if (g_str_has_prefix((const gchar *)key, "s:"))
			g_ptr_array_add(keys, key);
	g_ptr_array_sort(keys, compare_keys);
	for (i = 0; i < keys->len; i++) {
		Entry *e = winner(self, (const gchar *)g_ptr_array_index(keys, i), LF_BLOCK_TYPE_UNKNOWN);
		GPtrArray *list;

		if (e == NULL)
			continue;
		list = (GPtrArray *)e->value;
		for (j = 0; j < list->len; j++) {
			const LfWorldDataStation *st = (const LfWorldDataStation *)g_ptr_array_index(list, j);

			if (st->block != NULL && (block_name == NULL || g_ascii_strcasecmp(st->block, block_name) != 0))
				continue;
			if (st->record >= 0 && (guint)st->record != record)
				continue;
			if (st->location != NULL && (location == NULL || g_ascii_strcasecmp(st->location, location) != 0))
				continue;
			g_ptr_array_add(out, lf_world_data_station_copy(st));
		}
	}
	g_mutex_unlock(&self->lock);
	return out;
}

/*
 * add_parsed:
 * Turns a parsed tree into the registration @fn names.  Variant files
 * are registered inactive.
 */
static gboolean
add_parsed(
	LfWorldData     *self,
	const FileName  *fn,
	JsonNode        *root,
	const gchar     *what,
	const gchar     *owner,
	gint             priority,
	GError         **error
){
	switch (fn->kind) {
	case LF_WORLD_DATA_KIND_BLOCK: {
		LfBlockType type;

		type = lf_wd_block_type_of(root, fn->block_name);
		if (type == LF_BLOCK_TYPE_RMB) {
			LfRmbBlock *block;

			block = lf_wd_rmb_from_json(root, fn->block_name, what, error);
			if (block == NULL)
				return FALSE;
			insert(self, fn->kind, block_key(fn->block_name), fn->variant, block,
			       LF_BLOCK_TYPE_RMB, owner, priority);
		} else if (type == LF_BLOCK_TYPE_RDB) {
			LfRdbBlock *block;

			block = lf_wd_rdb_from_json(root, fn->block_name, what, error);
			if (block == NULL)
				return FALSE;
			insert(self, fn->kind, block_key(fn->block_name), fn->variant, block,
			       LF_BLOCK_TYPE_RDB, owner, priority);
		} else {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "%s: only RMB and RDB blocks can be replaced", what);
			return FALSE;
		}
		return TRUE;
	}
	case LF_WORLD_DATA_KIND_LOCATION: {
		LfLocation *loc;

		if (fn->region >= LF_MAPS_REGION_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: there is no region %u", what, fn->region);
			return FALSE;
		}
		loc = lf_wd_location_from_json(root, fn->region, what, error);
		if (loc == NULL)
			return FALSE;
		loc->location_index = fn->index;
		loc->exterior_header.unknown2 = fn->index;
		insert(self, fn->kind, location_key(fn->region, fn->index), fn->variant, loc,
		       LF_BLOCK_TYPE_UNKNOWN, owner, priority);
		return TRUE;
	}
	case LF_WORLD_DATA_KIND_NEW_LOCATION: {
		LfLocation *loc;

		if (fn->region >= LF_MAPS_REGION_COUNT) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: there is no region %u", what, fn->region);
			return FALSE;
		}
		loc = lf_wd_location_from_json(root, fn->region, what, error);
		if (loc == NULL)
			return FALSE;
		insert(self, fn->kind, new_location_key(fn->region, loc->name), fn->variant, loc,
		       LF_BLOCK_TYPE_UNKNOWN, owner, priority);
		return TRUE;
	}
	case LF_WORLD_DATA_KIND_BUILDING: {
		LfWorldDataBuilding *building;

		if (fn->record >= LF_RMB_MAX_SUBRECORDS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: an RMB block has at most %d buildings", what, LF_RMB_MAX_SUBRECORDS);
			return FALSE;
		}
		building = lf_wd_building_from_json(root, what, error);
		if (building == NULL)
			return FALSE;
		insert(self, fn->kind, building_key(fn->block_name, fn->record), fn->variant, building,
		       LF_BLOCK_TYPE_UNKNOWN, owner, priority);
		return TRUE;
	}
	case LF_WORLD_DATA_KIND_STATIONS: {
		GPtrArray *stations;

		/* gaps (G10) */
		stations = lf_wd_stations_from_json(root, what, error);
		if (stations == NULL)
			return FALSE;
		insert(self, fn->kind, stations_key(fn->new_name), fn->variant, stations, LF_BLOCK_TYPE_UNKNOWN, owner,
		       priority);
		return TRUE;
	}
	default:
		break;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: not a world-data file", what);
	return FALSE;
}

gboolean
lf_world_data_add_text(
	LfWorldData   *self,
	const gchar   *file_name,
	const gchar   *text,
	gssize         length,
	const gchar   *owner,
	gint           priority,
	GError       **error
){
	g_autoptr(JsonNode) root = NULL;
	g_autofree gchar *base = NULL;
	FileName fn;
	gboolean ok;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), FALSE);
	g_return_val_if_fail(file_name != NULL, FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	base = g_path_get_basename(file_name);
	if (!parse_file_name(base, &fn)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: not a world-data file name (NAME.RMB.json, location-R-I.json, "
		            "locationnew-NAME-R.json, NAME.RMB-I-buildingN.json, stations-NAME.json)", base);
		return FALSE;
	}

	root = lf_wd_json_parse(text, length, lf_world_data_format_for_file(base), base, error);
	ok = root != NULL && add_parsed(self, &fn, root, base, owner, priority, error);
	if (ok && fn.variant[0] != '\0')
		g_debug("world data %s: variant \"%s\" registered inactive", base, fn.variant);
	file_name_clear(&fn);
	return ok;
}

gboolean
lf_world_data_add_file(
	LfWorldData   *self,
	const gchar   *path,
	const gchar   *owner,
	gint           priority,
	GError       **error
){
	g_autofree gchar *contents = NULL;
	gsize length;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	if (!g_file_get_contents(path, &contents, &length, error))
		return FALSE;
	return lf_world_data_add_text(self, path, contents, (gssize)length, owner, priority, error);
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gint
lf_world_data_load_directory(
	LfWorldData   *self,
	const gchar   *directory,
	const gchar   *owner,
	gint           priority,
	GError       **error
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GPtrArray) names = NULL;
	const gchar *name;
	gint loaded;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), -1);
	g_return_val_if_fail(directory != NULL, -1);

	if (!g_file_test(directory, G_FILE_TEST_IS_DIR))
		return 0;
	dir = g_dir_open(directory, 0, error);
	if (dir == NULL)
		return -1;

	/* name order, so a directory always loads the same way */
	names = g_ptr_array_new_with_free_func(g_free);
	while ((name = g_dir_read_name(dir)) != NULL) {
		if (lf_world_data_file_kind(name, NULL, NULL))
			g_ptr_array_add(names, g_strdup(name));
	}
	g_ptr_array_sort(names, compare_names);

	loaded = 0;
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GError) local = NULL;

		path = g_build_filename(directory, (const gchar *)g_ptr_array_index(names, i), NULL);
		if (lf_world_data_add_file(self, path, owner, priority, &local)) {
			loaded++;
			continue;
		}
		/* the classic (or the next mod's) data stays in place */
		g_message("world data %s: %s (ignored)", path, local->message);
		lf_world_data_add_failure(self, owner, local);
	}
	if (loaded > 0)
		g_debug("world data: %d override(s) from %s", loaded, directory);
	return loaded;
}

/* documented in lf-world-data-private.h */
void
lf_world_data_add_failure(
	LfWorldData  *self,
	const gchar  *owner,
	const GError *failure
){
	g_return_if_fail(LF_IS_WORLD_DATA(self));
	g_return_if_fail(failure != NULL);

	g_mutex_lock(&self->lock);
	g_ptr_array_add(self->failures, g_error_new(failure->domain, failure->code, "%s: %s",
	                                            owner != NULL ? owner : "world data",
	                                            failure->message));
	g_mutex_unlock(&self->lock);
}

GPtrArray *
lf_world_data_get_failures(LfWorldData *self)
{
	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	return self->failures;
}

/* removes the entries of @list matching @owner (NULL: all); lock held */
static guint
remove_from_list(
	GPtrArray   *list,
	const gchar *owner
){
	guint removed;
	guint i;

	removed = 0;
	i = 0;
	while (i < list->len) {
		Entry *e;

		e = (Entry *)g_ptr_array_index(list, i);
		if (owner == NULL || g_strcmp0(e->owner, owner) == 0) {
			g_ptr_array_remove_index(list, i);
			removed++;
		} else {
			i++;
		}
	}
	return removed;
}

guint
lf_world_data_remove(
	LfWorldData     *self,
	LfWorldDataKind  kind,
	const gchar     *key,
	const gchar     *owner
){
	g_autofree gchar *mk = NULL;
	GPtrArray *list;
	guint removed;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), 0);
	g_return_val_if_fail(key != NULL, 0);

	mk = map_key(kind, key);
	removed = 0;
	g_mutex_lock(&self->lock);
	list = (GPtrArray *)g_hash_table_lookup(self->entries, mk);
	if (list != NULL) {
		removed = remove_from_list(list, owner);
		if (list->len == 0)
			g_hash_table_remove(self->entries, mk);
	}
	g_mutex_unlock(&self->lock);

	if (removed > 0)
		emit_changed(self);
	return removed;
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* the map key a parsed file name registers under, NULL when it holds none */
static gchar *
key_for_file(const FileName *fn)
{
	switch (fn->kind) {
	case LF_WORLD_DATA_KIND_BLOCK:
		return block_key(fn->block_name);
	case LF_WORLD_DATA_KIND_LOCATION:
		return location_key(fn->region, fn->index);
	case LF_WORLD_DATA_KIND_BUILDING:
		return building_key(fn->block_name, fn->record);
	case LF_WORLD_DATA_KIND_NEW_LOCATION:
		return new_location_key(fn->region, fn->new_name);
	default:
		return NULL;
	}
}

/*
 * selection_key:
 * The key a choice is kept under for @file_name: the place's map key,
 * with "@R:L" for a choice made for one location ("NAME.RMB.json@R-L",
 * blocks and buildings only).  NULL when the name names no place.
 */
static gchar *
selection_key(
	const gchar  *file_name,
	gchar       **out_base
){
	g_autofree gchar *base = NULL;
	g_autofree gchar *key = NULL;
	const gchar *at;
	FileName fn;
	guint region;
	guint location;

	base = g_path_get_basename(file_name);
	region = 0;
	location = 0;
	at = strchr(base, '@');
	if (at != NULL) {
		const gchar *p;

		p = at + 1;
		if (!read_uint(&p, &region) || *p != '-')
			return NULL;
		p++;
		if (!read_uint(&p, &location) || *p != '\0')
			return NULL;
		base[at - base] = '\0';
	}
	if (!parse_file_name(base, &fn))
		return NULL;
	key = key_for_file(&fn);
	if (key != NULL && at != NULL) {
		gchar *local;

		if (fn.kind != LF_WORLD_DATA_KIND_BLOCK && fn.kind != LF_WORLD_DATA_KIND_BUILDING) {
			file_name_clear(&fn);
			return NULL;
		}
		local = g_strdup_printf("%s@%u:%u", key, region, location);
		g_free(key);
		key = local;
	}
	file_name_clear(&fn);
	if (key != NULL && out_base != NULL) {
		g_autofree gchar *whole = g_path_get_basename(file_name);

		*out_base = g_steal_pointer(&whole);
	}
	return (gchar *)g_steal_pointer(&key);
}

gboolean
lf_world_data_select_variant(
	LfWorldData *self,
	const gchar *file_name,
	const gchar *variant
){
	g_autofree gchar *base = NULL;
	g_autofree gchar *key = NULL;
	const gchar *old;
	gboolean changed;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), FALSE);
	g_return_val_if_fail(file_name != NULL, FALSE);

	key = selection_key(file_name, &base);
	if (key == NULL)
		return FALSE;

	g_mutex_lock(&self->lock);
	old = (const gchar *)g_hash_table_lookup(self->selected, key);
	changed = g_strcmp0(old != NULL ? old : "", variant != NULL ? variant : "") != 0;
	if (changed) {
		if (variant == NULL || variant[0] == '\0') {
			g_hash_table_remove(self->selected, key);
			g_hash_table_remove(self->selected_files, key);
		} else {
			g_hash_table_insert(self->selected, g_strdup(key), g_strdup(variant));
			g_hash_table_insert(self->selected_files, g_strdup(key), g_strdup(base));
		}
	}
	g_mutex_unlock(&self->lock);
	if (changed)
		emit_changed(self);
	return TRUE;
}

gchar *
lf_world_data_get_variant(
	LfWorldData *self,
	const gchar *file_name
){
	g_autofree gchar *key = NULL;
	const gchar *chosen;
	gchar *out;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(file_name != NULL, NULL);

	key = selection_key(file_name, NULL);
	if (key == NULL)
		return NULL;
	g_mutex_lock(&self->lock);
	chosen = (const gchar *)g_hash_table_lookup(self->selected, key);
	out = g_strdup(chosen != NULL ? chosen : "");
	g_mutex_unlock(&self->lock);
	return out;
}

/* --- G7: Daggerfall Unity's quest WorldUpdate lines --- */

/* the forms of QuestMachine/Actions/WorldUpdate.cs, in its own words */
static const gchar world_update_pattern[] =
	"^\\s*worldupdate\\s+(?:"
	"(?<location>location)\\s+at\\s+(?<l1>\\d+)\\s+in\\s+region\\s+(?<r1>\\d+)|"
	"(?<locationnew>locationnew)\\s+named\\s+(?<name>.+?)\\s+in\\s+region\\s+(?<r2>\\d+)|"
	"(?<block>block)\\s+(?<b3>\\S+)\\s+at\\s+(?<l3>\\d+)\\s+in\\s+region\\s+(?<r3>\\d+)|"
	"(?<blockall>blockAll)\\s+(?<b4>\\S+)|"
	"(?<building>building)\\s+(?<b5>\\S+)\\s+(?<n5>\\d+)\\s+at\\s+(?<l5>\\d+)\\s+in\\s+region\\s+(?<r5>\\d+)|"
	"(?<buildingall>buildingAll)\\s+(?<b6>\\S+)\\s+(?<n6>\\d+)"
	")\\s+variant\\s+(?<variant>[a-zA-Z0-9_.-]+)\\s*$";

/* a named group's number, 0 when it did not match */
static guint
group_uint(
	GMatchInfo  *m,
	const gchar *name
){
	g_autofree gchar *text = g_match_info_fetch_named(m, name);

	return text != NULL && text[0] != '\0' ? (guint)g_ascii_strtoull(text, NULL, 10) : 0;
}

/* whether a named group took part in the match */
static gboolean
group_set(
	GMatchInfo  *m,
	const gchar *name
){
	g_autofree gchar *text = g_match_info_fetch_named(m, name);

	return text != NULL && text[0] != '\0';
}

/* a block name as world-data files spell it: upper case, ".RMB" added when missing */
static gchar *
block_file_stem(const gchar *name)
{
	g_autofree gchar *upper = g_ascii_strup(name, -1);

	if (strchr(upper, '.') == NULL)
		return g_strconcat(upper, ".RMB", NULL);
	return (gchar *)g_steal_pointer(&upper);
}

gchar *
lf_world_data_world_update_file(
	const gchar  *line,
	gchar       **out_variant,
	GError      **error
){
	g_autoptr(GRegex) regex = NULL;
	g_autoptr(GMatchInfo) m = NULL;
	g_autofree gchar *variant = NULL;
	g_autofree gchar *file = NULL;

	g_return_val_if_fail(line != NULL, NULL);

	regex = g_regex_new(world_update_pattern, G_REGEX_CASELESS, 0, NULL);
	g_assert(regex != NULL);
	if (!g_regex_match(regex, line, 0, &m)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "not a world update line: %s", line);
		return NULL;
	}
	variant = g_match_info_fetch_named(m, "variant");

	/* --- the place the line names, as the file a mod would register it in --- */
	if (group_set(m, "location")) {
		file = lf_world_data_location_file_name(group_uint(m, "r1"), group_uint(m, "l1"),
		                                        LF_WORLD_DATA_FORMAT_JSON);
	} else if (group_set(m, "locationnew")) {
		g_autofree gchar *name = g_match_info_fetch_named(m, "name");

		file = lf_world_data_new_location_file_name(name, group_uint(m, "r2"),
		                                            LF_WORLD_DATA_FORMAT_JSON);
	} else if (group_set(m, "block")) {
		g_autofree gchar *b = g_match_info_fetch_named(m, "b3");
		g_autofree gchar *stem = block_file_stem(b);

		file = g_strdup_printf("%s.json@%u-%u", stem, group_uint(m, "r3"), group_uint(m, "l3"));
	} else if (group_set(m, "blockall")) {
		g_autofree gchar *b = g_match_info_fetch_named(m, "b4");
		g_autofree gchar *stem = block_file_stem(b);

		file = g_strdup_printf("%s.json", stem);
	} else if (group_set(m, "building")) {
		g_autofree gchar *b = g_match_info_fetch_named(m, "b5");
		g_autofree gchar *stem = block_file_stem(b);

		file = g_strdup_printf("%s-0-building%u.json@%u-%u", stem, group_uint(m, "n5"),
		                       group_uint(m, "r5"), group_uint(m, "l5"));
	} else {
		g_autofree gchar *b = g_match_info_fetch_named(m, "b6");
		g_autofree gchar *stem = block_file_stem(b);

		file = g_strdup_printf("%s-0-building%u.json", stem, group_uint(m, "n6"));
	}
	if (out_variant != NULL)
		*out_variant = g_steal_pointer(&variant);
	return (gchar *)g_steal_pointer(&file);
}

gboolean
lf_world_data_apply_world_update(
	LfWorldData  *self,
	const gchar  *line,
	GError      **error
){
	g_autofree gchar *file = NULL;
	g_autofree gchar *variant = NULL;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	file = lf_world_data_world_update_file(line, &variant, error);
	if (file == NULL)
		return FALSE;
	if (!lf_world_data_select_variant(self, file, variant)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "world update names no place: %s", line);
		return FALSE;
	}
	g_debug("world data: %s chose variant \"%s\" for %s", line, variant, file);
	return TRUE;
}

gchar **
lf_world_data_list_variants(LfWorldData *self)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GPtrArray *out;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);

	out = g_ptr_array_new();
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->selected);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const gchar *file;

		file = (const gchar *)g_hash_table_lookup(self->selected_files, key);
		g_ptr_array_add(out, g_strdup_printf("%s\t%s", file != NULL ? file : (const gchar *)key,
		                                     (const gchar *)value));
	}
	g_mutex_unlock(&self->lock);
	g_ptr_array_sort(out, compare_strings);
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

void
lf_world_data_clear_variants(LfWorldData *self)
{
	gboolean any;

	g_return_if_fail(LF_IS_WORLD_DATA(self));

	g_mutex_lock(&self->lock);
	any = g_hash_table_size(self->selected) > 0;
	g_hash_table_remove_all(self->selected);
	g_hash_table_remove_all(self->selected_files);
	g_mutex_unlock(&self->lock);
	if (any)
		emit_changed(self);
}

guint
lf_world_data_remove_owner(
	LfWorldData *self,
	const gchar *owner
){
	GHashTableIter iter;
	gpointer value;
	guint removed;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), 0);
	g_return_val_if_fail(owner != NULL, 0);

	removed = 0;
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->entries);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		GPtrArray *list;

		list = (GPtrArray *)value;
		removed += remove_from_list(list, owner);
		if (list->len == 0)
			g_hash_table_iter_remove(&iter);
	}
	g_mutex_unlock(&self->lock);

	if (removed > 0)
		emit_changed(self);
	return removed;
}

void
lf_world_data_clear(LfWorldData *self)
{
	g_return_if_fail(LF_IS_WORLD_DATA(self));

	g_mutex_lock(&self->lock);
	g_hash_table_remove_all(self->entries);
	g_ptr_array_set_size(self->failures, 0);
	g_mutex_unlock(&self->lock);
	emit_changed(self);
}

/* the public key of map key @mk (its prefix removed) */
static const gchar *
public_key(const gchar *mk)
{
	return mk + 2;
}

GStrv
lf_world_data_list(
	LfWorldData     *self,
	LfWorldDataKind  kind
){
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter iter;
	gpointer key;
	const gchar *prefix;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);

	prefix = kind_prefix(kind);
	keys = g_ptr_array_new();
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->entries);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		if (g_str_has_prefix((const gchar *)key, prefix) &&
		    winner(self, (const gchar *)key, LF_BLOCK_TYPE_UNKNOWN) != NULL)
			g_ptr_array_add(keys, g_strdup(public_key((const gchar *)key)));
	}
	g_mutex_unlock(&self->lock);

	g_ptr_array_sort(keys, compare_names);
	g_ptr_array_add(keys, NULL);
	return (GStrv)g_ptr_array_free(g_steal_pointer(&keys), FALSE);
}

guint
lf_world_data_get_count(
	LfWorldData     *self,
	LfWorldDataKind  kind
){
	g_auto(GStrv) keys = NULL;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), 0);
	keys = lf_world_data_list(self, kind);
	return g_strv_length(keys);
}

gchar *
lf_world_data_get_owner(
	LfWorldData     *self,
	LfWorldDataKind  kind,
	const gchar     *key
){
	g_autofree gchar *mk = NULL;
	gchar *owner;
	Entry *e;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	mk = map_key(kind, key);
	g_mutex_lock(&self->lock);
	e = winner(self, mk, LF_BLOCK_TYPE_UNKNOWN);
	owner = e != NULL ? g_strdup(e->owner) : NULL;
	g_mutex_unlock(&self->lock);
	return owner;
}

LfRmbBlock *
lf_world_data_lookup_rmb(
	LfWorldData *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	LfRmbBlock *block;
	Entry *e;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	key = block_key(name);
	g_mutex_lock(&self->lock);
	e = winner(self, key, LF_BLOCK_TYPE_RMB);
	block = e != NULL ? lf_rmb_block_ref((LfRmbBlock *)e->value) : NULL;
	g_mutex_unlock(&self->lock);
	return block;
}

LfRdbBlock *
lf_world_data_lookup_rdb(
	LfWorldData *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	LfRdbBlock *block;
	Entry *e;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	key = block_key(name);
	g_mutex_lock(&self->lock);
	e = winner(self, key, LF_BLOCK_TYPE_RDB);
	block = e != NULL ? lf_rdb_block_ref((LfRdbBlock *)e->value) : NULL;
	g_mutex_unlock(&self->lock);
	return block;
}

gboolean
lf_world_data_has_block(
	LfWorldData *self,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	gboolean found;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	key = block_key(name);
	g_mutex_lock(&self->lock);
	found = winner(self, key, LF_BLOCK_TYPE_UNKNOWN) != NULL;
	g_mutex_unlock(&self->lock);
	return found;
}

LfWorldDataBuilding *
lf_world_data_lookup_building(
	LfWorldData *self,
	const gchar *block_name,
	guint        record
){
	g_autofree gchar *key = NULL;
	LfWorldDataBuilding *building;
	Entry *e;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(block_name != NULL, NULL);

	key = building_key(block_name, record);
	g_mutex_lock(&self->lock);
	e = winner(self, key, LF_BLOCK_TYPE_UNKNOWN);
	building = e != NULL ? lf_world_data_building_ref((LfWorldDataBuilding *)e->value) : NULL;
	g_mutex_unlock(&self->lock);
	return building;
}

LfLocation *
lf_world_data_lookup_location(
	LfWorldData *self,
	guint        region,
	guint        location
){
	g_autofree gchar *key = NULL;
	LfLocation *copy;
	Entry *e;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);

	key = location_key(region, location);
	g_mutex_lock(&self->lock);
	e = winner(self, key, LF_BLOCK_TYPE_UNKNOWN);
	copy = e != NULL ? placed_copy((LfLocation *)e->value, region, location) : NULL;
	g_mutex_unlock(&self->lock);
	return copy;
}

static gint
compare_location_names(
	gconstpointer a,
	gconstpointer b
){
	LfLocation *la;
	LfLocation *lb;

	la = *(LfLocation * const *)a;
	lb = *(LfLocation * const *)b;
	return g_strcmp0(lf_location_get_name(la), lf_location_get_name(lb));
}

GPtrArray *
lf_world_data_get_new_locations(
	LfWorldData *self,
	guint        region
){
	g_autofree gchar *prefix = NULL;
	GHashTableIter iter;
	gpointer key;
	GPtrArray *out;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);

	prefix = g_strdup_printf("n:%u:", region);
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_location_unref);
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->entries);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		Entry *e;

		if (!g_str_has_prefix((const gchar *)key, prefix))
			continue;
		e = winner(self, (const gchar *)key, LF_BLOCK_TYPE_UNKNOWN);
		if (e != NULL)
			g_ptr_array_add(out, lf_location_ref((LfLocation *)e->value));
	}
	g_mutex_unlock(&self->lock);

	g_ptr_array_sort(out, compare_location_names);
	return out;
}

LfRmbBlock *
lf_world_data_resolve_rmb(
	LfWorldData *self,
	const gchar *name,
	LfRmbBlock  *classic
){
	g_autoptr(LfRmbBlock) base = NULL;
	LfRmbBlock *out;
	gboolean is_override;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);

	base = lf_world_data_lookup_rmb(self, name);
	is_override = base != NULL;
	if (base == NULL) {
		if (classic == NULL)
			return NULL;
		base = lf_rmb_block_ref(classic);
	}

	/* building overrides, laid on a private copy made on the first one */
	out = NULL;
	n = base->subrecords->len;
	for (i = 0; i < n; i++) {
		g_autoptr(LfWorldDataBuilding) building = NULL;

		building = lf_world_data_lookup_building(self, name, i);
		if (building == NULL)
			continue;
		if (out == NULL)
			out = lf_rmb_block_copy(base, name);
		lf_world_data_building_apply(building, out, i, is_override);
	}
	if (out != NULL)
		return out;
	return (LfRmbBlock *)g_steal_pointer(&base);
}

LfRmbBlock *
lf_world_data_resolve_rmb_at(
	LfWorldData *self,
	const gchar *name,
	LfRmbBlock  *block,
	guint        region,
	guint        location
){
	g_autofree gchar *suffix = NULL;
	g_autofree gchar *key = NULL;
	g_autoptr(LfRmbBlock) base = NULL;
	LfRmbBlock *out;
	GHashTableIter iter;
	gpointer selected;
	gboolean any;
	gboolean is_override;
	Entry *e;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD_DATA(self), NULL);
	g_return_val_if_fail(name != NULL, NULL);
	g_return_val_if_fail(block != NULL, NULL);

	/* --- nothing chosen for this location: the caller keeps its block --- */
	suffix = g_strdup_printf("@%u:%u", region, location);
	any = FALSE;
	g_mutex_lock(&self->lock);
	g_hash_table_iter_init(&iter, self->selected);
	while (!any && g_hash_table_iter_next(&iter, &selected, NULL))
		any = g_str_has_suffix((const gchar *)selected, suffix);
	if (!any) {
		g_mutex_unlock(&self->lock);
		return NULL;
	}

	/* --- the block chosen for this location, else the caller's --- */
	key = block_key(name);
	base = NULL;
	{
		g_autofree gchar *local = g_strconcat(key, suffix, NULL);

		if (g_hash_table_contains(self->selected, local)) {
			e = winner_at(self, key, LF_BLOCK_TYPE_RMB, suffix + 1);
			if (e != NULL && e->variant[0] != '\0')
				base = lf_rmb_block_ref((LfRmbBlock *)e->value);
		}
	}
	is_override = base != NULL;
	if (base == NULL)
		base = lf_rmb_block_ref(block);

	/* --- the buildings chosen for this location on a private copy --- */
	out = NULL;
	n = base->subrecords->len;
	for (i = 0; i < n; i++) {
		g_autofree gchar *bkey = building_key(name, i);
		g_autofree gchar *local = g_strconcat(bkey, suffix, NULL);

		if (!g_hash_table_contains(self->selected, local))
			continue;
		e = winner_at(self, bkey, LF_BLOCK_TYPE_UNKNOWN, suffix + 1);
		if (e == NULL || e->variant[0] == '\0')
			continue;
		if (out == NULL)
			out = lf_rmb_block_copy(base, name);
		lf_world_data_building_apply((LfWorldDataBuilding *)e->value, out, i, is_override);
	}
	g_mutex_unlock(&self->lock);
	if (out != NULL)
		return out;
	if (is_override)
		return (LfRmbBlock *)g_steal_pointer(&base);
	return NULL;
}

/* ================================================================== */
/* Text in and out                                                     */
/* ================================================================== */

LfRmbBlock *
lf_world_data_parse_rmb(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *name,
	GError            **error
){
	g_autoptr(JsonNode) root = NULL;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	root = lf_wd_json_parse(text, length, format, name, error);
	return root != NULL ? lf_wd_rmb_from_json(root, name, name, error) : NULL;
}

LfRdbBlock *
lf_world_data_parse_rdb(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *name,
	GError            **error
){
	g_autoptr(JsonNode) root = NULL;

	g_return_val_if_fail(text != NULL, NULL);
	g_return_val_if_fail(name != NULL, NULL);

	root = lf_wd_json_parse(text, length, format, name, error);
	return root != NULL ? lf_wd_rdb_from_json(root, name, name, error) : NULL;
}

LfLocation *
lf_world_data_parse_location(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	guint               region,
	GError            **error
){
	g_autoptr(JsonNode) root = NULL;

	g_return_val_if_fail(text != NULL, NULL);

	root = lf_wd_json_parse(text, length, format, "location", error);
	return root != NULL ? lf_wd_location_from_json(root, region, "location", error) : NULL;
}

LfWorldDataBuilding *
lf_world_data_parse_building(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	GError            **error
){
	g_autoptr(JsonNode) root = NULL;

	g_return_val_if_fail(text != NULL, NULL);

	root = lf_wd_json_parse(text, length, format, "building", error);
	return root != NULL ? lf_wd_building_from_json(root, "building", error) : NULL;
}

/* prints and frees @node */
static gchar *
print_node(
	JsonNode           *node,
	LfWorldDataFormat   format,
	GError            **error
){
	gchar *text;

	text = lf_wd_json_print(node, format, error);
	json_node_unref(node);
	return text;
}

gchar *
lf_world_data_dump_rmb(
	LfRmbBlock         *block,
	gint                index,
	LfWorldDataFormat   format,
	GError            **error
){
	g_return_val_if_fail(block != NULL, NULL);
	return print_node(lf_wd_rmb_to_json(block, index), format, error);
}

gchar *
lf_world_data_dump_rdb(
	LfRdbBlock         *block,
	gint                index,
	LfWorldDataFormat   format,
	GError            **error
){
	g_return_val_if_fail(block != NULL, NULL);
	return print_node(lf_wd_rdb_to_json(block, index), format, error);
}

gchar *
lf_world_data_dump_location(
	LfLocation         *location,
	LfWorldDataFormat   format,
	GError            **error
){
	g_return_val_if_fail(location != NULL, NULL);
	return print_node(lf_wd_location_to_json(location), format, error);
}

gchar *
lf_world_data_dump_building(
	LfRmbBlock         *block,
	guint               record,
	LfWorldDataFormat   format,
	GError            **error
){
	JsonNode *node;

	g_return_val_if_fail(block != NULL, NULL);

	node = lf_wd_building_to_json(block, record);
	if (node == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no building %u",
		            lf_rmb_block_get_name(block), record);
		return NULL;
	}
	return print_node(node, format, error);
}
