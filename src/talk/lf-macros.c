/*
 * lf-macros.c - Daggerfall's text macros, expanded everywhere text is shown
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.4 (m6-talk), porting Daggerfall Unity's MacroHelper (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the scan of a text
 * for '%' macros (DFU ExpandMacros: MACRO_TERMINATORS end a macro, a
 * '|' after it is eaten, every macro evaluated once per text) and for
 * quest symbols ("_name_", "=name_", "__name_", "___name_"; DFU's
 * QuestMacroHelper hands those to the quest), the resolution order
 * (the text's context, registered macros, the session's global macros)
 * and the global macros themselves: the player (%pcn, %pcf, %pcl, %ra,
 * %pg.., %gii, %hnr, attributes and vitals), the time (%tim, %dat,
 * %day, %dayn, %days, %mon, %monn, %year, %min, %hour, %sign, %sea),
 * the place (%cn, %crn, %reg, %ct, %lp, %nt, %cbd, %god, %rn, %rt, %t,
 * %nrn), the law (%cri, %ltn), names (%n, %nam, %fn, %mn, %ln), the
 * rumour factions (%fx1, %fx2, %fl1, %fl2, %ol1, %olf, %lt1) and
 * TEXT.RSC texts (%jok, %oth).  An unknown macro stays as written (DFU
 * appends "[undefined]"; librefall keeps texts clean).  The context
 * providers of persons, buildings and places are #LfMacroTable
 * snapshots.  See docs/talk/macros.org.
 */

#include <string.h>

#include "talk/lf-talk-private.h"

/* nested expansions (a macro whose value is a record with macros) */
#define MACROS_MAX_DEPTH (4)

typedef struct {
	LfMacroFunc     func;
	gpointer        user_data;
	GDestroyNotify  destroy;
} Registered;

struct _LfMacros {
	GObject          parent_instance;

	LfSession       *session;      /* weak */
	GHashTable      *registered;   /* gchar * macro -> Registered * */
	LfTextRsc       *text;         /* owned; NULL until loaded */
	gboolean         text_tried;   /* the session's was looked for */
	LfNamegenFile   *namegen;      /* owned; NULL until loaded */
	LfNameGenerator *names;        /* owned */
	gboolean         names_tried;
	LfRandom        *fallback;     /* rolls without a session */
	gint             depth;
	/* DFU SetFactionIdsAndRegionID */
	gint             faction1;
	gint             faction2;
	gint             region;
};

G_DEFINE_FINAL_TYPE(LfMacros, lf_macros, G_TYPE_OBJECT)

static void
registered_free(gpointer data)
{
	Registered *entry;

	entry = (Registered *)data;
	if (entry->destroy != NULL)
		entry->destroy(entry->user_data);
	g_free(entry);
}

static void
lf_macros_dispose(GObject *object)
{
	LfMacros *self;

	self = LF_MACROS(object);
	g_clear_weak_pointer(&self->session);
	g_clear_pointer(&self->registered, g_hash_table_unref);
	g_clear_object(&self->text);
	g_clear_object(&self->names);
	g_clear_object(&self->namegen);
	g_clear_object(&self->fallback);
	G_OBJECT_CLASS(lf_macros_parent_class)->dispose(object);
}

static void
lf_macros_class_init(LfMacrosClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_macros_dispose;
}

static void
lf_macros_init(LfMacros *self)
{
	self->registered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, registered_free);
	self->faction1 = -1;
	self->faction2 = -1;
	self->region = -1;
}

LfMacros *
lf_macros_new(LfSession *session)
{
	LfMacros *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	self = (LfMacros *)g_object_new(LF_TYPE_MACROS, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/* ------------------------------------------------------------------ */
/* Session data                                                         */

/* the session's random source; a private one without a session */
static LfRandom *
macros_random(LfMacros *self)
{
	if (self->session != NULL && lf_session_get_random(self->session) != NULL)
		return lf_session_get_random(self->session);
	if (self->fallback == NULL)
		self->fallback = lf_random_new(0x6d6163726f73u);
	return self->fallback;
}

static LfPlayer *
macros_player(LfMacros *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

static LfWorldTime *
macros_clock(LfMacros *self)
{
	return self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
}

static LfLocation *
macros_location(LfMacros *self)
{
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	return world != NULL ? lf_world_get_location(world) : NULL;
}

static LfFactionTable *
macros_factions(LfMacros *self)
{
	return self->session != NULL ? lf_session_get_factions(self->session) : NULL;
}

/* the region the player stands in: the location's, else the map pixel's */
gint
lf_macros_current_region(LfMacros *self)
{
	LfLocation *location;
	LfWorld *world;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_MACROS(self), -1);

	location = macros_location(self);
	if (location != NULL)
		return (gint)lf_location_get_region_index(location);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world != NULL && lf_world_get_map_pixel(world, &x, &y) && lf_world_get_maps(world) != NULL)
		return lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), x, y);
	return -1;
}

static const gchar *
region_name(gint region)
{
	const gchar *name;

	name = region >= 0 ? lf_maps_file_get_region_name((guint)region) : NULL;
	return name != NULL ? name : "";
}

LfTextRsc *
lf_macros_get_text(LfMacros *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);

	if (self->text != NULL || self->text_tried)
		return self->text;
	self->text_tried = TRUE;
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs == NULL)
		return NULL;
	bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", &error);
	if (bytes != NULL)
		self->text = lf_text_rsc_new_from_bytes(bytes, &error);
	if (self->text == NULL)
		g_debug("macros: no TEXT.RSC: %s", error != NULL ? error->message : "unknown");
	return self->text;
}

void
lf_macros_set_text(
	LfMacros  *self,
	LfTextRsc *text
){
	g_return_if_fail(LF_IS_MACROS(self));
	g_return_if_fail(text == NULL || LF_IS_TEXT_RSC(text));

	g_set_object(&self->text, text);
	self->text_tried = text != NULL;
}

/* NAMEGEN.DAT's generator, once */
static LfNameGenerator *
macros_names(LfMacros *self)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfVfs *vfs;

	if (self->names != NULL || self->names_tried)
		return self->names;
	self->names_tried = TRUE;
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs == NULL)
		return NULL;
	bytes = lf_vfs_map_arena2(vfs, "NAMEGEN.DAT", &error);
	if (bytes != NULL)
		self->namegen = lf_namegen_file_new_from_bytes(bytes, &error);
	{
		LfNamegenFile *localized;

		/* M9: a translation pack's name banks over NAMEGEN.DAT */
		localized = lf_l10n_localize_namegen(lf_l10n_get_default(), self->namegen);
		g_clear_object(&self->namegen);
		self->namegen = localized;
	}
	if (self->namegen != NULL)
		self->names = lf_name_generator_new(self->namegen);
	else
		g_debug("macros: no NAMEGEN.DAT: %s", error != NULL ? error->message : "unknown");
	return self->names;
}

/* DFU GetRandomFullName: the region's name bank (MapsFile.RegionRaces) */
gchar *
lf_macros_random_name(
	LfMacros       *self,
	LfMobileGender  gender
){
	LfNameGenerator *names;
	LfRandom *random;
	LfNameBank bank;
	gint region;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);

	names = macros_names(self);
	if (names == NULL)
		return NULL;
	random = macros_random(self);
	region = lf_macros_current_region(self);
	bank = region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? LF_NAME_BANK_REDGUARD
	                                                                       : LF_NAME_BANK_BRETON;
	if (gender != LF_MOBILE_GENDER_FEMALE && gender != LF_MOBILE_GENDER_MALE)
		gender = lf_random_range_inclusive(random, 0, 1) == 1 ? LF_MOBILE_GENDER_FEMALE
		                                                      : LF_MOBILE_GENDER_MALE;
	return lf_name_generator_full_name(names, bank, gender, random);
}

void
lf_macros_set_rumor(
	LfMacros *self,
	gint      faction1,
	gint      faction2,
	gint      region
){
	g_return_if_fail(LF_IS_MACROS(self));

	self->faction1 = faction1;
	self->faction2 = faction2;
	self->region = region;
}

/* ------------------------------------------------------------------ */
/* TEXT.RSC records                                                     */

/* the variants of a record, NULL with an error */
static GPtrArray *
record_variants(
	LfMacros     *self,
	guint         id,
	const gchar  *line_break,
	GError      **error
){
	g_autoptr(GPtrArray) tokens = NULL;
	GPtrArray *variants;
	LfTextRsc *text;

	text = lf_macros_get_text(self);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no TEXT.RSC for record %u", id);
		return NULL;
	}
	tokens = lf_text_rsc_get_tokens(text, id, error);
	if (tokens == NULL)
		return NULL;
	variants = lf_talk_tokens_to_variants(tokens, line_break);
	if (variants->len == 0) {
		g_ptr_array_unref(variants);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "TEXT.RSC record %u has no text", id);
		return NULL;
	}
	return variants;
}

gchar *
lf_macros_expand_record(
	LfMacros        *self,
	guint            id,
	LfMacroContext  *context,
	GError         **error
){
	g_autoptr(GPtrArray) variants = NULL;
	guint pick;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	variants = record_variants(self, id, " ", error);
	if (variants == NULL)
		return NULL;
	pick = variants->len > 1 ? (guint)lf_random_range(macros_random(self), 0, (gint)variants->len) : 0;
	return lf_macros_expand(self, (const gchar *)g_ptr_array_index(variants, pick), context);
}

gchar **
lf_macros_expand_record_lines(
	LfMacros        *self,
	guint            id,
	LfMacroContext  *context,
	GError         **error
){
	g_autoptr(GPtrArray) variants = NULL;
	g_auto(GStrv) lines = NULL;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	variants = record_variants(self, id, "\n", error);
	if (variants == NULL)
		return NULL;
	lines = g_strsplit((const gchar *)g_ptr_array_index(variants, 0), "\n", -1);
	return lf_macros_expand_lines(self, (const gchar *const *)lines, context);
}

/* a record's random variant as written (no expansion), NULL without one */
gchar *
lf_macros_get_record_text(
	LfMacros *self,
	guint     id
){
	g_autoptr(GPtrArray) variants = NULL;
	guint pick;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);

	variants = record_variants(self, id, " ", NULL);
	if (variants == NULL)
		return NULL;
	pick = variants->len > 1 ? (guint)lf_random_range(macros_random(self), 0, (gint)variants->len) : 0;
	return g_strdup((const gchar *)g_ptr_array_index(variants, pick));
}

/* ------------------------------------------------------------------ */
/* Global macros                                                        */

typedef gchar *(*GlobalFunc)(LfMacros    *self,
                             const gchar *macro);

/* --- the player --- */

static gchar *
global_player_name(
	LfMacros    *self,
	const gchar *macro
){
	const gchar *name;
	const gchar *space;

	/* DFU PlayerEntity.Name; the session's record before a character */
	name = macros_player(self) != NULL ? lf_entity_get_name(LF_ENTITY(macros_player(self))) : NULL;
	if ((name == NULL || name[0] == '\0') && self->session != NULL)
		name = lf_session_get_player_name(self->session);
	if (name == NULL || name[0] == '\0')
		return NULL;
	space = strchr(name, ' ');
	if (strcmp(macro, "%pcf") == 0)
		return space != NULL ? g_strndup(name, (gsize)(space - name)) : g_strdup(name);
	if (strcmp(macro, "%pcl") == 0)
		return g_strdup(space != NULL ? space + 1 : name);
	return g_strdup(name);
}

static gchar *
global_player_race(
	LfMacros    *self,
	const gchar *macro
){
	LfPlayer *player;
	const gchar *name;

	(void)macro;
	player = macros_player(self);
	name = player != NULL ? lf_talk_race_name(lf_player_get_race(player)) : NULL;
	return name != NULL ? g_strdup(name) : NULL;
}

/* %pg, %pg1 .. %pg4, %pg2self */
static gchar *
global_player_pronoun(
	LfMacros    *self,
	const gchar *macro
){
	LfPlayer *player;
	gint which;

	player = macros_player(self);
	if (player == NULL)
		return NULL;
	if (strcmp(macro, "%pg2self") == 0)
		which = 5;
	else if (macro[3] >= '1' && macro[3] <= '4')
		which = macro[3] - '0';
	else
		which = 1;
	return g_strdup(lf_talk_pronoun(lf_entity_get_gender(LF_ENTITY(player)), which));
}

/* %hnr: DFU GetHonoric */
static gchar *
global_honorific(
	LfMacros    *self,
	const gchar *macro
){
	LfPlayer *player;

	(void)macro;
	player = macros_player(self);
	if (player == NULL)
		return NULL;
	return g_strdup(lf_entity_get_gender(LF_ENTITY(player)) == LF_MOBILE_GENDER_FEMALE ? "Ma'am" : "Sir");
}

/* %gii, %spc, %spt, %str .. %luc: numbers of the player */
static gchar *
global_player_number(
	LfMacros    *self,
	const gchar *macro
){
	static const struct {
		const gchar *macro;
		LfAttribute  attribute;
	} attributes[] = {
		{ "%str", LF_ATTRIBUTE_STRENGTH }, { "%int", LF_ATTRIBUTE_INTELLIGENCE },
		{ "%wil", LF_ATTRIBUTE_WILLPOWER }, { "%agi", LF_ATTRIBUTE_AGILITY },
		{ "%end", LF_ATTRIBUTE_ENDURANCE }, { "%per", LF_ATTRIBUTE_PERSONALITY },
		{ "%spd", LF_ATTRIBUTE_SPEED }, { "%luc", LF_ATTRIBUTE_LUCK }
	};
	LfEntity *entity;
	guint i;

	if (macros_player(self) == NULL)
		return NULL;
	entity = LF_ENTITY(macros_player(self));
	if (strcmp(macro, "%gii") == 0)
		return g_strdup_printf("%d", lf_entity_get_gold(entity));
	if (strcmp(macro, "%spc") == 0)
		return g_strdup_printf("%d", lf_entity_get_magicka(entity));
	if (strcmp(macro, "%spt") == 0)
		return g_strdup_printf("%d", lf_entity_get_max_magicka(entity));
	for (i = 0; i < G_N_ELEMENTS(attributes); i++)
		if (strcmp(macro, attributes[i].macro) == 0)
			return g_strdup_printf("%d", lf_entity_get_attribute(entity, attributes[i].attribute));
	return NULL;
}

/* %lev, %pct without a context: DFU answers the player's name */
static gchar *
global_guild_title(
	LfMacros    *self,
	const gchar *macro
){
	(void)macro;
	return global_player_name(self, "%pcn");
}

/* --- the time --- */

static gchar *
global_time(
	LfMacros    *self,
	const gchar *macro
){
	LfWorldTime *clock;
	gint day;

	clock = macros_clock(self);
	if (clock == NULL)
		return NULL;
	day = lf_world_time_get_day_of_month(clock);
	if (strcmp(macro, "%tim") == 0)
		return g_strdup_printf("%02d:%02d", lf_world_time_get_hour(clock), lf_world_time_get_minute(clock));
	if (strcmp(macro, "%dat") == 0)
		/* DFU dateFormatString "{0} the {1}{2} of {3}" */
		return g_strdup_printf("%s the %d%s of %s",
		                       lf_talk_weekday_name((gint)lf_world_time_get_weekday(clock)), day,
		                       lf_talk_day_suffix(day), lf_talk_month_name(lf_world_time_get_month(clock)));
	if (strcmp(macro, "%day") == 0)
		return g_strdup_printf("%d", day);
	if (strcmp(macro, "%dayn") == 0)
		return g_strdup(lf_talk_weekday_name((gint)lf_world_time_get_weekday(clock)));
	if (strcmp(macro, "%days") == 0)
		return g_strdup_printf("%d%s", day, lf_talk_day_suffix(day));
	if (strcmp(macro, "%mon") == 0)
		return g_strdup_printf("%d", lf_world_time_get_month(clock) + 1);
	if (strcmp(macro, "%monn") == 0)
		return g_strdup(lf_talk_month_name(lf_world_time_get_month(clock)));
	if (strcmp(macro, "%year") == 0)
		return g_strdup_printf("%d", lf_world_time_get_year(clock));
	if (strcmp(macro, "%min") == 0)
		return g_strdup_printf("%d", lf_world_time_get_minute(clock));
	if (strcmp(macro, "%hour") == 0)
		return g_strdup_printf("%d", lf_world_time_get_hour(clock));
	if (strcmp(macro, "%sign") == 0)
		return g_strdup(lf_talk_birth_sign_name(lf_world_time_get_month(clock)));
	if (strcmp(macro, "%sea") == 0)
		return g_strdup(lf_talk_season_name((gint)lf_world_time_get_season(clock)));
	return NULL;
}

/* --- the place --- */

/* %cn: the location's name, the region's outside any */
static gchar *
global_city(
	LfMacros    *self,
	const gchar *macro
){
	LfLocation *location;

	(void)macro;
	location = macros_location(self);
	if (location != NULL)
		return g_strdup(lf_location_get_name(location));
	return g_strdup(region_name(lf_macros_current_region(self)));
}

/* %cn2: DFU CityName2, the region's first other city (only TEXT.RSC
 * 200 uses it), "Daggerfall" without one */
static gchar *
global_city2(
	LfMacros    *self,
	const gchar *macro
){
	g_autoptr(LfRegion) region = NULL;
	const LfLocationSummary *locations;
	LfLocation *location;
	LfWorld *world;
	guint count;
	guint i;

	(void)macro;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	location = macros_location(self);
	if (world != NULL && lf_world_get_maps(world) != NULL && lf_macros_current_region(self) >= 0)
		region = lf_maps_file_get_region(lf_world_get_maps(world), (guint)lf_macros_current_region(self), NULL);
	count = 0;
	locations = region != NULL ? lf_region_get_locations(region, &count) : NULL;
	for (i = 0; locations != NULL && i < count; i++) {
		if (locations[i].location_type == LF_LOCATION_TYPE_TOWN_CITY &&
		    (location == NULL || i != lf_location_get_location_index(location)))
			return g_strdup(locations[i].name);
	}
	return g_strdup("Daggerfall");
}

/* %crn, and %reg without a rumour's region */
static gchar *
global_region(
	LfMacros    *self,
	const gchar *macro
){
	if (strcmp(macro, "%reg") == 0 && self->region >= 0)
		return g_strdup(region_name(self->region));
	return g_strdup(region_name(lf_macros_current_region(self)));
}

static gchar *
global_city_type(
	LfMacros    *self,
	const gchar *macro
){
	LfLocation *location;
	const LfLocationSummary *summary;

	(void)macro;
	location = macros_location(self);
	summary = location != NULL ? lf_location_get_summary(location) : NULL;
	return g_strdup(summary != NULL ? lf_talk_location_type_name(summary->location_type) : "place");
}

/* %lp: DFU LocalProvince by the region's race */
static gchar *
global_province(
	LfMacros    *self,
	const gchar *macro
){
	gint region;

	(void)macro;
	region = lf_macros_current_region(self);
	return g_strdup(region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? "Hammerfell"
	                                                                                 : "High Rock");
}

/* %nt: a random tavern of the town (DFU NearbyTavern) */
static gchar *
global_tavern(
	LfMacros    *self,
	const gchar *macro
){
	g_autoptr(GPtrArray) taverns = NULL;
	LfBuildingDirectory *buildings;
	const LfBuildingInfo *tavern;

	(void)macro;
	buildings = self->session != NULL ? lf_session_get_buildings(self->session) : NULL;
	if (buildings != NULL)
		taverns = lf_building_directory_find_by_type(buildings, LF_BUILDING_TYPE_TAVERN);
	if (taverns == NULL || taverns->len == 0)
		return g_strdup("tavern");
	tavern = (const LfBuildingInfo *)g_ptr_array_index(taverns,
		(guint)lf_random_range(macros_random(self), 0, (gint)taverns->len));
	return g_strdup(tavern->name != NULL ? tavern->name : "tavern");
}

/* the building the player is in, NULL outside */
static const LfBuildingInfo *
current_building(LfMacros *self)
{
	LfBuildingDirectory *buildings;
	LfBuildingKey key;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	buildings = self->session != NULL ? lf_session_get_buildings(self->session) : NULL;
	if (world == NULL || buildings == NULL || !lf_world_get_interior(world, &key, NULL))
		return NULL;
	return lf_building_directory_lookup(buildings,
		lf_building_directory_make_key(key.block_x, key.block_y, key.record));
}

/* %cbd: DFU CurrentBuilding ("[invalid]" outside) */
static gchar *
global_building(
	LfMacros    *self,
	const gchar *macro
){
	const LfBuildingInfo *building;

	(void)macro;
	building = current_building(self);
	if (building == NULL || building->name == NULL)
		return NULL;
	return g_strdup(building->name);
}

/* %god: the deity of the temple the player is in, else of the region */
static gchar *
global_god(
	LfMacros    *self,
	const gchar *macro
){
	const LfBuildingInfo *building;
	LfFactionTable *factions;
	const gchar *name;
	gint region;
	gint faction;

	(void)macro;
	factions = macros_factions(self);
	if (factions == NULL)
		return NULL;
	building = current_building(self);
	faction = building != NULL && building->building_type == LF_BUILDING_TYPE_TEMPLE ? building->faction_id : 0;
	if (faction <= 0) {
		region = lf_macros_current_region(self);
		faction = region >= 0 ? lf_maps_file_get_region_temple((guint)region) : 0;
	}
	name = faction > 0 ? lf_faction_table_get_name(factions, faction) : NULL;
	return name != NULL ? g_strdup(name) : NULL;
}

/* the ruler of a faction: its first child when an individual (DFU
 * GetLordNameForFaction), else a name of the ruler's gender */
static gchar *
lord_of_faction(
	LfMacros *self,
	gint      faction_id,
	gboolean  old_ruler
){
	g_autoptr(GArray) ids = NULL;
	LfFactionTable *factions;
	const LfFactionData *data;
	guint i;

	factions = macros_factions(self);
	data = factions != NULL ? lf_faction_table_get_faction(factions, faction_id) : NULL;
	if (data == NULL)
		return lf_macros_random_name(self, LF_MOBILE_GENDER_UNSPECIFIED);
	if (!old_ruler) {
		ids = lf_faction_table_get_ids(factions);
		for (i = 0; ids != NULL && i < ids->len; i++) {
			const LfFactionData *child;

			child = lf_faction_table_get_faction(factions, g_array_index(ids, gint, i));
			if (child != NULL && child->parent == faction_id && child->type == LF_FACTION_TYPE_INDIVIDUAL)
				return g_strdup(child->name);
		}
	}
	/* even ruler titles are female (DFU: (ruler + 1) % 2) */
	return lf_macros_random_name(self, data->ruler % 2 == 0 ? LF_MOBILE_GENDER_FEMALE
	                                                        : LF_MOBILE_GENDER_MALE);
}

/* %rn, %rt, %t, %nrn: the region's ruler */
static gchar *
global_regent(
	LfMacros    *self,
	const gchar *macro
){
	LfFactionTable *factions;
	const LfFactionData *data;
	gint region;
	gint faction;

	region = lf_macros_current_region(self);
	factions = macros_factions(self);
	faction = factions != NULL && region >= 0 ? lf_faction_table_get_region_faction(factions, region) : -1;
	if (strcmp(macro, "%rt") == 0 || strcmp(macro, "%t") == 0) {
		data = faction > 0 ? lf_faction_table_get_faction(factions, faction) : NULL;
		return g_strdup(lf_talk_ruler_title(data != NULL ? data->ruler : 0));
	}
	return lord_of_faction(self, faction, FALSE);
}

/* --- rumours' factions --- */

static gchar *
global_rumor_faction(
	LfMacros    *self,
	const gchar *macro
){
	LfFactionTable *factions;
	const LfFactionData *data;
	const gchar *name;
	gint faction;

	factions = macros_factions(self);
	faction = macro[3] == '2' ? self->faction2 : self->faction1;
	if (strcmp(macro, "%fx1") == 0 || strcmp(macro, "%fx2") == 0) {
		name = factions != NULL && faction > 0 ? lf_faction_table_get_name(factions, faction) : NULL;
		return name != NULL ? g_strdup(name) : NULL;
	}
	if (strcmp(macro, "%fl1") == 0 || strcmp(macro, "%fl2") == 0)
		return lord_of_faction(self, faction, FALSE);
	if (strcmp(macro, "%ol1") == 0)
		return lord_of_faction(self, self->faction1, TRUE);
	if (strcmp(macro, "%lt1") == 0) {
		data = factions != NULL ? lf_faction_table_get_faction(factions, self->faction1) : NULL;
		return g_strdup(lf_talk_ruler_title(data != NULL ? data->ruler : 0));
	}
	return NULL;
}

/* %olf: DFU's oldLeaderFate0 .. 5, picked from 0 .. 4 as DFU does */
static gchar *
global_old_leader_fate(
	LfMacros    *self,
	const gchar *macro
){
	static const gchar *const fates[5] = {
		"died of heart failure", "fell and struck his head", "died of the plague",
		"stepped down under pressure", "was overthrown"
	};

	(void)macro;
	return g_strdup(fates[lf_random_range(macros_random(self), 0, 5)]);
}

/* --- the law --- */

static gchar *
global_law(
	LfMacros    *self,
	const gchar *macro
){
	LfCrimeSystem *crime;

	crime = self->session != NULL ? lf_session_get_crime(self->session) : NULL;
	if (crime == NULL)
		return NULL;
	if (strcmp(macro, "%cri") == 0)
		return g_strdup(lf_talk_crime_name(lf_crime_system_get_crime(crime)));
	return g_strdup(lf_talk_legal_reputation_name(
		lf_crime_system_get_legal_reputation(crime, lf_macros_current_region(self))));
}

/* --- names and texts --- */

static gchar *
global_name(
	LfMacros    *self,
	const gchar *macro
){
	g_autofree gchar *name = NULL;
	const gchar *space;

	if (strcmp(macro, "%fn") == 0 || strcmp(macro, "%fn2") == 0)
		return lf_macros_random_name(self, LF_MOBILE_GENDER_FEMALE);
	if (strcmp(macro, "%mn") == 0 || strcmp(macro, "%mn2") == 0)
		return lf_macros_random_name(self, LF_MOBILE_GENDER_MALE);
	name = lf_macros_random_name(self, LF_MOBILE_GENDER_UNSPECIFIED);
	if (name == NULL)
		return NULL;
	if (strcmp(macro, "%ln") == 0) {
		space = strrchr(name, ' ');
		return g_strdup(space != NULL ? space + 1 : name);
	}
	return (gchar *)g_steal_pointer(&name);
}

/* %jok: a random line of record 200; %oth: the region race's oath */
static gchar *
global_text(
	LfMacros    *self,
	const gchar *macro
){
	g_autofree gchar *raw = NULL;
	gint region;
	gint race;

	if (strcmp(macro, "%jok") == 0) {
		raw = lf_macros_get_record_text(self, LF_TALK_TEXT_JOKE);
	} else {
		/* DFU uses the NPC's faction race; without one the region's */
		region = lf_macros_current_region(self);
		race = region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? 2 : 3;
		raw = lf_macros_get_record_text(self, (guint)(LF_TALK_TEXT_OATH_BASE + race));
	}
	return raw != NULL ? lf_macros_expand(self, raw, NULL) : NULL;
}

static gchar *
global_percent(
	LfMacros    *self,
	const gchar *macro
){
	(void)self;
	(void)macro;
	return g_strdup("%");
}

/* the global macro table (DFU MacroHelper.macroHandlers' global part) */
static const struct {
	const gchar *macro;
	GlobalFunc   func;
} globals[] = {
	{ "%", global_percent },
	{ "%pcn", global_player_name }, { "%pcf", global_player_name }, { "%pcl", global_player_name },
	{ "%ra", global_player_race },
	{ "%pg", global_player_pronoun }, { "%pg1", global_player_pronoun },
	{ "%pg2", global_player_pronoun }, { "%pg2self", global_player_pronoun },
	{ "%pg3", global_player_pronoun }, { "%pg4", global_player_pronoun },
	{ "%hnr", global_honorific },
	{ "%gii", global_player_number }, { "%spc", global_player_number },
	{ "%spt", global_player_number }, { "%str", global_player_number },
	{ "%int", global_player_number }, { "%wil", global_player_number },
	{ "%agi", global_player_number }, { "%end", global_player_number },
	{ "%per", global_player_number }, { "%spd", global_player_number },
	{ "%luc", global_player_number },
	{ "%lev", global_guild_title }, { "%pct", global_guild_title },
	{ "%tim", global_time }, { "%dat", global_time }, { "%day", global_time },
	{ "%dayn", global_time }, { "%days", global_time }, { "%mon", global_time },
	{ "%monn", global_time }, { "%year", global_time }, { "%min", global_time },
	{ "%hour", global_time }, { "%sign", global_time }, { "%sea", global_time },
	{ "%cn", global_city }, { "%cn2", global_city2 }, { "%crn", global_region }, { "%reg", global_region },
	{ "%ct", global_city_type }, { "%lp", global_province }, { "%nt", global_tavern },
	{ "%cbd", global_building }, { "%god", global_god },
	{ "%rn", global_regent }, { "%rt", global_regent }, { "%t", global_regent },
	{ "%nrn", global_regent },
	{ "%fx1", global_rumor_faction }, { "%fx2", global_rumor_faction },
	{ "%fl1", global_rumor_faction }, { "%fl2", global_rumor_faction },
	{ "%ol1", global_rumor_faction }, { "%lt1", global_rumor_faction },
	{ "%olf", global_old_leader_fate },
	{ "%cri", global_law }, { "%ltn", global_law },
	{ "%n", global_name }, { "%nam", global_name }, { "%fn", global_name },
	{ "%fn2", global_name }, { "%mn", global_name }, { "%mn2", global_name },
	{ "%ln", global_name },
	{ "%jok", global_text }, { "%oth", global_text }
};

static gchar *
resolve_global(
	LfMacros    *self,
	const gchar *macro
){
	guint i;

	for (i = 0; i < G_N_ELEMENTS(globals); i++)
		if (strcmp(globals[i].macro, macro) == 0)
			return globals[i].func(self, macro);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Resolution and expansion                                             */

/*
 * lf_macros_resolve:
 * The context, then the registered functions, then the global macros
 * (quest symbols have no global value).
 */
gchar *
lf_macros_resolve(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroContext *context
){
	Registered *entry;
	gchar *value;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(macro != NULL, NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);

	if (context != NULL) {
		value = lf_macro_context_resolve(context, macro);
		if (value != NULL)
			return value;
	}
	entry = (Registered *)g_hash_table_lookup(self->registered, macro);
	if (entry != NULL) {
		value = entry->func(macro, context, entry->user_data);
		if (value != NULL)
			return value;
	}
	if (macro[0] != '%')
		return NULL;
	return resolve_global(self, macro);
}

/* a macro's value through the per-text cache; NULL when unknown */
static const gchar *
cached_value(
	LfMacros       *self,
	GHashTable     *cache,
	const gchar    *macro,
	LfMacroContext *context
){
	gpointer value;

	if (g_hash_table_lookup_extended(cache, macro, NULL, &value))
		return (const gchar *)value;
	value = lf_macros_resolve(self, macro, context);
	g_hash_table_insert(cache, g_strdup(macro), value);
	return (const gchar *)value;
}

/*
 * lf_macros_expand:
 * DFU ExpandMacros over one string: '%' macros up to a terminator (a
 * '|' right after one is eaten, "%di|ern"), quest symbols at '_' and
 * '='.  Each macro is evaluated once per text (DFU's macro cache: a
 * random name stays the same within one text).
 */
gchar *
lf_macros_expand(
	LfMacros       *self,
	const gchar    *text,
	LfMacroContext *context
){
	g_autoptr(GHashTable) cache = NULL;
	GString *out;
	const gchar *p;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(context == NULL || LF_IS_MACRO_CONTEXT(context), NULL);

	if (text == NULL)
		return NULL;
	if (self->depth >= MACROS_MAX_DEPTH || (strchr(text, '%') == NULL && strchr(text, '_') == NULL &&
	                                        strchr(text, '=') == NULL))
		return g_strdup(text);

	self->depth++;
	cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	out = g_string_new(NULL);
	p = text;
	while (*p != '\0') {
		const gchar *end;
		const gchar *value;
		g_autofree gchar *macro = NULL;

		if (*p == '%') {
			end = lf_talk_macro_end(p);
			macro = g_strndup(p, (gsize)(end - p));
			value = cached_value(self, cache, macro, context);
			g_string_append(out, value != NULL ? value : macro);
			if (*end == '|')
				end++;
			p = end;
			continue;
		}
		/* a symbol starts a word: "_x_" inside "a_x_b" is prose */
		if ((*p == '_' || *p == '=') &&
		    (p == text || !(g_ascii_isalnum(p[-1]) || p[-1] == '_' || p[-1] == '=')) &&
		    (end = lf_talk_symbol_end(p)) != NULL) {
			macro = g_strndup(p, (gsize)(end - p));
			value = cached_value(self, cache, macro, context);
			g_string_append(out, value != NULL ? value : macro);
			p = end;
			continue;
		}
		g_string_append_c(out, *p++);
	}
	self->depth--;
	return g_string_free(out, FALSE);
}

/* every line through lf_macros_expand() */
gchar **
lf_macros_expand_lines(
	LfMacros           *self,
	const gchar *const *lines,
	LfMacroContext     *context
){
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(lines != NULL, NULL);

	out = g_ptr_array_new();
	for (i = 0; lines[i] != NULL; i++)
		g_ptr_array_add(out, lf_macros_expand(self, lines[i], context));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

void
lf_macros_register(
	LfMacros       *self,
	const gchar    *macro,
	LfMacroFunc     func,
	gpointer        user_data,
	GDestroyNotify  destroy
){
	Registered *entry;

	g_return_if_fail(LF_IS_MACROS(self));
	g_return_if_fail(macro != NULL);
	g_return_if_fail(func != NULL);

	entry = g_new0(Registered, 1);
	entry->func = func;
	entry->user_data = user_data;
	entry->destroy = destroy;
	g_hash_table_replace(self->registered, g_strdup(macro), entry);
}

gboolean
lf_macros_unregister(
	LfMacros    *self,
	const gchar *macro
){
	g_return_val_if_fail(LF_IS_MACROS(self), FALSE);
	g_return_val_if_fail(macro != NULL, FALSE);

	return g_hash_table_remove(self->registered, macro);
}

/* ------------------------------------------------------------------ */
/* Context providers                                                    */

/* the three pronoun forms of a gender, plain and capitalised */
static void
set_pronouns(
	LfMacroTable   *table,
	LfMobileGender  gender
){
	static const struct {
		const gchar *macro;
		gint         which;
	} forms[] = {
		{ "g", 1 }, { "g1", 1 }, { "g2", 2 }, { "g2self", 5 }, { "g3", 3 }, { "g4", 4 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(forms); i++) {
		g_autofree gchar *lower = NULL;
		g_autofree gchar *upper = NULL;
		g_autofree gchar *capital = NULL;

		lower = g_strconcat("%", forms[i].macro, NULL);
		upper = g_strconcat("%G", forms[i].macro + 1, NULL);
		capital = lf_talk_capitalize(lf_talk_pronoun(gender, forms[i].which));
		lf_macro_table_set(table, lower, lf_talk_pronoun(gender, forms[i].which));
		lf_macro_table_set(table, upper, capital);
	}
}

/*
 * lf_macros_new_npc_context:
 * A snapshot of the person's macros; the oath is drawn now (DFU draws
 * it per text, a talk window's text is one).
 */
LfMacroTable *
lf_macros_new_npc_context(
	LfMacros       *self,
	LfNpc          *npc,
	LfMacroContext *parent
){
	g_autofree gchar *oath = NULL;
	LfMacroTable *table;
	LfFactionTable *factions;
	const gchar *faction;
	gint race;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(LF_IS_NPC(npc), NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_MACRO_CONTEXT(parent), NULL);

	table = lf_macro_table_new(parent);
	if (lf_npc_get_name(npc) != NULL) {
		lf_macro_table_set(table, "%n", lf_npc_get_name(npc));
		lf_macro_table_set(table, "%nam", lf_npc_get_name(npc));
	}
	set_pronouns(table, lf_npc_get_gender(npc));
	factions = macros_factions(self);
	faction = factions != NULL ? lf_faction_table_get_name(factions, lf_npc_get_faction_id(npc)) : NULL;
	if (faction != NULL) {
		lf_macro_table_set(table, "%fnpc", faction);
		lf_macro_table_set(table, "%fpa", faction);
	}
	race = lf_talk_faction_race(lf_npc_get_race(npc));
	if (race >= 0) {
		oath = lf_macros_get_record_text(self, (guint)(LF_TALK_TEXT_OATH_BASE + race));
		if (oath != NULL)
			lf_macro_table_set(table, "%oth", oath);
	}
	lf_macro_table_set(table, "%hrn", region_name(lf_macros_current_region(self)));
	return table;
}

LfMacroTable *
lf_macros_new_building_context(
	LfMacros             *self,
	const LfBuildingInfo *building,
	LfMacroContext       *parent
){
	LfMacroTable *table;
	LfFactionTable *factions;
	const gchar *god;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(building != NULL, NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_MACRO_CONTEXT(parent), NULL);

	table = lf_macro_table_new(parent);
	if (building->name != NULL) {
		lf_macro_table_set(table, "%cpn", building->name);
		lf_macro_table_set(table, "%cbd", building->name);
	}
	if (building->building_type == LF_BUILDING_TYPE_TEMPLE) {
		factions = macros_factions(self);
		god = factions != NULL ? lf_faction_table_get_name(factions, building->faction_id) : NULL;
		if (god != NULL)
			lf_macro_table_set(table, "%god", god);
	}
	return table;
}

LfMacroTable *
lf_macros_new_place_context(
	LfMacros       *self,
	const gchar    *location,
	gint            region,
	LfMacroContext *parent
){
	LfMacroTable *table;

	g_return_val_if_fail(LF_IS_MACROS(self), NULL);
	g_return_val_if_fail(parent == NULL || LF_IS_MACRO_CONTEXT(parent), NULL);

	table = lf_macro_table_new(parent);
	if (location != NULL)
		lf_macro_table_set(table, "%cn", location);
	if (region >= 0) {
		lf_macro_table_set(table, "%reg", region_name(region));
		lf_macro_table_set(table, "%crn", region_name(region));
		if (location == NULL)
			lf_macro_table_set(table, "%cn", region_name(region));
	}
	return table;
}
