/*
 * lf-save-migrations.c - the built-in save versions and conversion steps
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U8.1 (save conversion).  Every step a save of an older release needs
 * lives here, in two tables: document_steps[] converts the whole file
 * from one LF_SAVE_FORMAT_VERSION to the next, section_steps[] one
 * built-in section from one LF_SAVE_VERSION_* to the next.  A load runs
 * the document steps first, then every section's steps
 * (LrgSaveMigrator), so a save of any older release reaches the current
 * layout in one load.  See lf-save-migrations-private.h for the rule and
 * docs/save/conversion.org for the procedure.
 *
 * Steps are pure: they see the save as data (an LrgSaveDocument or one
 * section's GVariant) and never the running game, which phase 2 of the
 * load restores only after every step succeeded.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

/* --- the built-in sections and their current versions --- */

typedef struct {
	const gchar *name;
	guint        version;
} BuiltinVersion;

static const BuiltinVersion builtin_versions[] = {
	{ "header", LF_SAVE_VERSION_HEADER },
	{ "session", LF_SAVE_VERSION_SESSION },
	{ "time", LF_SAVE_VERSION_TIME },
	{ "world", LF_SAVE_VERSION_WORLD },
	{ "player", LF_SAVE_VERSION_PLAYER },
	{ "entities", LF_SAVE_VERSION_ENTITIES },
	{ "loot", LF_SAVE_VERSION_LOOT },
	{ "actions", LF_SAVE_VERSION_ACTIONS },
	{ "hooks", LF_SAVE_VERSION_HOOKS },
	{ "progression", LF_SAVE_VERSION_PROGRESSION },
	{ "travel", LF_SAVE_VERSION_TRAVEL },
	{ "weather", LF_SAVE_VERSION_WEATHER },
	{ "automap", LF_SAVE_VERSION_AUTOMAP },
	{ "quests", LF_SAVE_VERSION_QUESTS },
	{ "factions", LF_SAVE_VERSION_FACTIONS },
	{ "guilds", LF_SAVE_VERSION_GUILDS },
	{ "buildings", LF_SAVE_VERSION_BUILDINGS },
	{ "npcs", LF_SAVE_VERSION_NPCS },
	{ "talk", LF_SAVE_VERSION_TALK },
	{ "economy", LF_SAVE_VERSION_ECONOMY },
	{ "crime", LF_SAVE_VERSION_CRIME },
	{ "curses", LF_SAVE_VERSION_CURSES },
	{ "daedra", LF_SAVE_VERSION_DAEDRA },
	{ "mainquest", LF_SAVE_VERSION_MAINQUEST },
	{ LF_MOVEMENT_SAVE_SECTION, LF_SAVE_VERSION_MOVEMENT },
	{ LF_PLAYER_HISTORY_SAVE_SECTION, LF_SAVE_VERSION_HISTORY },
	{ LF_CLASSIC_IMPORT_SAVE_SECTION, LF_SAVE_VERSION_CLASSIC_IMPORT },
	{ LF_UI_ADDON_SAVE_SECTION, LF_SAVE_VERSION_UI_ADDONS },
	{ LF_ESCORT_FACES_SAVE_SECTION, LF_SAVE_VERSION_ESCORT_FACES },
	{ "quest-world", LF_SAVE_VERSION_QUEST_WORLD },
	{ LF_TRANSPORT_SAVE_SECTION, LF_SAVE_VERSION_TRANSPORT },
	{ LF_QUEST_GUIDANCE_SAVE_SECTION, LF_SAVE_VERSION_GUIDANCE },
	{ LF_ACTION_BARS_SAVE_SECTION, LF_SAVE_VERSION_ACTION_BARS },
	{ LF_EQUIPMENT_SETS_SAVE_SECTION, LF_SAVE_VERSION_EQUIPMENT_SETS },
	{ "macros", LF_SAVE_VERSION_MACROS },
	{ LF_ACHIEVEMENTS_SAVE_SECTION, LF_SAVE_VERSION_ACHIEVEMENTS },
	{ LF_SKILL_TRACKER_SAVE_SECTION, LF_SAVE_VERSION_SKILL_GAINS },
	{ LF_MAP_PINS_SAVE_SECTION, LF_SAVE_VERSION_MAP_PINS },
	{ LF_JOURNEY_SAVE_SECTION, LF_SAVE_VERSION_JOURNEY },
	{ LF_STEEDS_SAVE_SECTION, LF_SAVE_VERSION_STEEDS },
	{ LF_GEAR_SAVE_SECTION, LF_SAVE_VERSION_GEAR },
	{ LF_MASTERY_SAVE_SECTION, LF_SAVE_VERSION_MASTERY },
	{ LF_COMBAT_FEEL_SAVE_SECTION, LF_SAVE_VERSION_COMBAT },
	{ LF_REVENANTS_SAVE_SECTION, LF_SAVE_VERSION_REVENANTS },
	{ LF_DELVES_SAVE_SECTION, LF_SAVE_VERSION_DELVES },
	{ LF_PROFESSIONS_SAVE_SECTION, LF_SAVE_VERSION_PROFESSIONS },
	{ LF_WORLD_QUESTS_SAVE_SECTION, LF_SAVE_VERSION_WORLD_QUESTS },
	{ LF_HUNTS_SAVE_SECTION, LF_SAVE_VERSION_HUNTS },
	{ LF_GATES_SAVE_SECTION, LF_SAVE_VERSION_GATES },
	{ LF_WORLD_BOSSES_SAVE_SECTION, LF_SAVE_VERSION_WORLD_BOSSES },
	{ LF_ESTATE_SAVE_SECTION, LF_SAVE_VERSION_ESTATE },
	{ LF_BUSINESSES_SAVE_SECTION, LF_SAVE_VERSION_BUSINESSES },
	{ LF_INVESTMENTS_SAVE_SECTION, LF_SAVE_VERSION_INVESTMENTS },
	{ LF_LIVING_SAVE_SECTION, LF_SAVE_VERSION_LIVING },
	{ LF_SURVIVAL_SAVE_SECTION, LF_SAVE_VERSION_SURVIVAL },
	{ LF_LAW_SAVE_SECTION, LF_SAVE_VERSION_LAW },
	{ LF_ACTIVITIES_SAVE_SECTION, LF_SAVE_VERSION_ACTIVITIES },
	{ LF_ATMOSPHERE_SAVE_SECTION, LF_SAVE_VERSION_ATMOSPHERE },
	{ LF_SEA_SAVE_SECTION, LF_SAVE_VERSION_SEA },
	{ LF_NAVAL_SAVE_SECTION, LF_SAVE_VERSION_NAVAL },
	{ LF_CAPTAIN_SAVE_SECTION, LF_SAVE_VERSION_CAPTAIN },
	{ LF_BOTS_SAVE_SECTION, LF_SAVE_VERSION_BOTS },
	{ LF_BIG_CONTENT_SAVE_SECTION, LF_SAVE_VERSION_BIG_CONTENT },
	{ LF_TRANSMOG_SAVE_SECTION, LF_SAVE_VERSION_TRANSMOG },
	{ LF_SPIRIT_SAVE_SECTION, LF_SAVE_VERSION_SPIRIT },
	{ LF_BANK_VAULT_SAVE_SECTION, LF_SAVE_VERSION_BANK_VAULT },
	{ "world-variants", LF_SAVE_VERSION_WORLD_VARIANTS },
	{ "farms", LF_SAVE_VERSION_FARMS },
	{ "airship", LF_SAVE_VERSION_AIRSHIP },
	{ "chalk", LF_SAVE_VERSION_CHALK },
	{ "harvest", LF_SAVE_VERSION_HARVEST },
};

guint
lf_save_migrations_builtin_version(const gchar *section)
{
	guint i;

	if (section == NULL)
		return 0;
	for (i = 0; i < G_N_ELEMENTS(builtin_versions); i++) {
		if (g_strcmp0(builtin_versions[i].name, section) == 0)
			return builtin_versions[i].version;
	}
	return 0;
}

/* --- document steps (LF_SAVE_FORMAT_VERSION N -> N + 1) --- */

/*
 * format_1_to_2:
 * Format 1 (v0.1.0) had no section versions: every section of such a
 * save is at its first layout, version 1.  Format 2 stores them in the
 * header ("section-versions"); in the document they are the sections'
 * own versions, which the writer puts into the header.
 */
static gboolean
format_1_to_2(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	g_auto(GStrv) names = NULL;
	guint i;

	(void)user_data;
	(void)error;
	names = lrg_save_document_get_section_names(document);
	for (i = 0; names[i] != NULL; i++) {
		if (lrg_save_document_get_section_version(document, names[i]) == 0)
			lrg_save_document_set_section_version(document, names[i], 1);
	}
	return TRUE;
}

typedef struct {
	guint                    from;
	const gchar             *description;
	LrgSaveDocumentStepFunc  func;
} DocumentStep;

static const DocumentStep document_steps[] = {
	{ 1, "section versions in the header; every section of a v0.1.0 save is version 1",
	  format_1_to_2 },
};

/* --- section steps (LF_SAVE_VERSION_<SECTION> N -> N + 1) --- */

typedef struct {
	const gchar            *section;
	guint                   from;
	const gchar            *description;
	LrgSaveSectionStepFunc  func;
	const gchar            *output_type;   /* checked type of the result, NULL for any */
} SectionStep;

/*
 * movement_1_to_2:
 * M10 (U10.4): the motor state gains a "parkour" entry (the hang or
 * free climb held, the grip) and both the section's and the motor's own
 * "version" fields become 2.  A save from before parkour holds nothing:
 * state "none", a full grip.  Everything else is kept as it was.
 */
static GVariant *
movement_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantBuilder section;
	GVariantBuilder motor;
	GVariantBuilder parkour;
	g_autoptr(GVariant) old_motor = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "movement 1: not a{sv}");
		return NULL;
	}
	old_motor = g_variant_lookup_value(state, "motor", G_VARIANT_TYPE_VARDICT);
	if (old_motor == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "movement 1: no motor state");
		return NULL;
	}

	g_variant_builder_init(&parkour, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&parkour, "{sv}", "state", g_variant_new_string("none"));
	g_variant_builder_add(&parkour, "{sv}", "grip", g_variant_new_double(1.0));
	g_variant_builder_add(&parkour, "{sv}", "face", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	g_variant_builder_add(&parkour, "{sv}", "normal", g_variant_new("(ddd)", 0.0, 0.0, 0.0));
	g_variant_builder_add(&parkour, "{sv}", "lip-y", g_variant_new_double(0.0));
	g_variant_builder_add(&parkour, "{sv}", "depth", g_variant_new_double(0.0));
	g_variant_builder_add(&parkour, "{sv}", "eave", g_variant_new_boolean(FALSE));

	g_variant_builder_init(&motor, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, old_motor);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (g_strcmp0(key, "version") != 0 && g_strcmp0(key, "parkour") != 0)
			g_variant_builder_add(&motor, "{sv}", key, value);
		g_variant_unref(value);
	}
	g_variant_builder_add(&motor, "{sv}", "version", g_variant_new_int32(2));
	g_variant_builder_add(&motor, "{sv}", "parkour", g_variant_builder_end(&parkour));

	g_variant_builder_init(&section, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		if (g_strcmp0(key, "version") != 0 && g_strcmp0(key, "motor") != 0)
			g_variant_builder_add(&section, "{sv}", key, value);
		g_variant_unref(value);
	}
	g_variant_builder_add(&section, "{sv}", "version", g_variant_new_int32(2));
	g_variant_builder_add(&section, "{sv}", "motor", g_variant_builder_end(&motor));
	return g_variant_ref_sink(g_variant_builder_end(&section));
}

/*
 * items_1_to_2:
 * M11 (U11.1): item states 1 -> 2.
 *
 * Every LfItem state (lf_item_save_state()) gained a "version" (2) and an
 * optional "gear" dictionary.  An item state of v0.1.0 .. v0.4 has no
 * "version"; the step finds every such state anywhere in a section (an
 * a{sv} holding "template", "group-index", "enchantments" and "magic")
 * and stamps it version 2 without "gear": a piece that never rolled a
 * tier, exactly what the old item was.  Everything else is copied as it
 * is.  The sections that hold items (player, entities, loot, economy,
 * transport, and steeds for the wagons' cargo) take this step from 1 to 2.
 */
static gboolean
has_key(
	GVariant    *dict,
	const gchar *key
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(dict, key, NULL);
	return value != NULL;
}

static gboolean
is_item_state(GVariant *dict)
{
	return has_key(dict, "template") && has_key(dict, "group-index") &&
	       has_key(dict, "enchantments") && has_key(dict, "magic");
}

/* (transfer full) @value with every unversioned item state stamped */
static GVariant *
stamp_items(GVariant *value)
{
	GVariantBuilder builder;
	GVariantIter iter;
	GVariant *child;

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;
		g_autoptr(GVariant) stamped = NULL;

		/* stamp_items() returns a full reference: the box takes its own */
		inner = g_variant_get_variant(value);
		stamped = stamp_items(inner);
		return g_variant_ref_sink(g_variant_new_variant(stamped));
	}
	if (!g_variant_is_container(value))
		return g_variant_ref(value);

	g_variant_builder_init(&builder, g_variant_get_type(value));
	g_variant_iter_init(&iter, value);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = child;
		g_autoptr(GVariant) stamped = NULL;

		stamped = stamp_items(owned);
		g_variant_builder_add_value(&builder, stamped);
	}
	/* an item state of layout 1: add its version */
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT) && is_item_state(value) &&
	    !has_key(value, "version"))
		g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(2));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static GVariant *
items_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	return stamp_items(state);
}

/*
 * items_2_to_3:
 * M21 (U21.2): item states 2 -> 3.
 *
 * Every LfItem state gained an optional "look" (the appearance id of a
 * transmogrified item) and its layout version moved to 3.  A layout 2
 * state never was transmogrified: the step finds every item state
 * stamped 2 anywhere in a section and stamps it 3 without a "look",
 * exactly what the old item was.  Everything else is copied as it is.
 * The same six sections as items_1_to_2() take this step, and the
 * activities section (its world items, M13, since the M21 integration).
 */
static GVariant *
restamp_items(GVariant *value)
{
	GVariantBuilder builder;
	GVariantIter iter;
	GVariant *child;
	guint32 version;
	gboolean item;

	if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		g_autoptr(GVariant) inner = NULL;
		g_autoptr(GVariant) stamped = NULL;

		inner = g_variant_get_variant(value);
		stamped = restamp_items(inner);
		return g_variant_ref_sink(g_variant_new_variant(stamped));
	}
	if (!g_variant_is_container(value))
		return g_variant_ref(value);

	/* an item state of layout 2 keeps everything but its version */
	item = g_variant_is_of_type(value, G_VARIANT_TYPE_VARDICT) && is_item_state(value) &&
	       g_variant_lookup(value, "version", "u", &version) && version == 2;
	g_variant_builder_init(&builder, g_variant_get_type(value));
	g_variant_iter_init(&iter, value);
	while ((child = g_variant_iter_next_value(&iter)) != NULL) {
		g_autoptr(GVariant) owned = child;
		g_autoptr(GVariant) stamped = NULL;

		if (item && g_variant_is_of_type(owned, G_VARIANT_TYPE("{sv}"))) {
			g_autoptr(GVariant) key = NULL;

			key = g_variant_get_child_value(owned, 0);
			if (g_strcmp0(g_variant_get_string(key, NULL), "version") == 0) {
				g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_uint32(3));
				continue;
			}
		}
		stamped = restamp_items(owned);
		g_variant_builder_add_value(&builder, stamped);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static GVariant *
items_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	return restamp_items(state);
}

/*
 * M11 (U11.2): entities 2 -> 3.
 *
 * Every enemy record (lf_entity_save_state() of an LfEnemy: an a{sv}
 * holding "mobile-id" and "load-id") gained a "foe" dictionary: what
 * the foe stands as (elite, champion), its powers, its damage scale,
 * Meaner Monsters, its summoner and its kind's name.  Every foe of an
 * older save was one of Daggerfall's: the step gives each record
 * {"rank": "plain", "affixes": [], "damage-scale": 1.0, "meaner": false,
 * "summoner": 0, "kind-name": its "name"}.  The section's shape
 * ("spaces" -> space -> load id -> record, "next-dynamic-id") is
 * otherwise copied as it is.
 */
static GVariant *
plain_foe_record(GVariant *record)
{
	GVariantDict dict;
	GVariantDict foe;
	const gchar *name;

	g_variant_dict_init(&dict, record);
	if (g_variant_dict_contains(&dict, "foe") || !g_variant_dict_contains(&dict, "mobile-id"))
		return g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!g_variant_lookup(record, "name", "&s", &name))
		name = "";
	g_variant_dict_init(&foe, NULL);
	g_variant_dict_insert(&foe, "rank", "s", "plain");
	g_variant_dict_insert_value(&foe, "affixes", g_variant_new_strv(NULL, 0));
	g_variant_dict_insert(&foe, "damage-scale", "d", 1.0);
	g_variant_dict_insert(&foe, "meaner", "b", FALSE);
	g_variant_dict_insert(&foe, "summoner", "t", (guint64)0);
	g_variant_dict_insert(&foe, "kind-name", "s", name);
	g_variant_dict_insert_value(&dict, "foe", g_variant_dict_end(&foe));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static GVariant *
map_entity_records(
	GVariant  *state,
	GVariant *(*convert)(GVariant *record),
	GError   **error
){
	g_autoptr(GVariant) spaces = NULL;
	GVariantBuilder out_spaces;
	GVariantDict dict;
	GVariantIter iter;
	const gchar *space;
	GVariant *records;

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	spaces = g_variant_lookup_value(state, "spaces", G_VARIANT_TYPE_VARDICT);
	if (spaces == NULL)
		return g_variant_ref_sink(g_variant_dict_end(&dict));

	g_variant_builder_init(&out_spaces, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, spaces);
	while (g_variant_iter_next(&iter, "{&sv}", &space, &records)) {
		g_autoptr(GVariant) owned = records;
		GVariantBuilder out_records;
		GVariantIter inner;
		const gchar *key;
		GVariant *record;

		if (!g_variant_is_of_type(owned, G_VARIANT_TYPE_VARDICT)) {
			/* not ours to judge: the restore refuses it with its own message */
			g_variant_builder_add(&out_spaces, "{sv}", space, owned);
			continue;
		}
		g_variant_builder_init(&out_records, G_VARIANT_TYPE_VARDICT);
		g_variant_iter_init(&inner, owned);
		while (g_variant_iter_next(&inner, "{&sv}", &key, &record)) {
			g_autoptr(GVariant) owned_record = record;
			g_autoptr(GVariant) converted = NULL;

			converted = g_variant_is_of_type(owned_record, G_VARIANT_TYPE_VARDICT)
			            ? convert(owned_record) : g_variant_ref(owned_record);
			g_variant_builder_add(&out_records, "{sv}", key, converted);
		}
		g_variant_builder_add(&out_spaces, "{sv}", space, g_variant_builder_end(&out_records));
	}
	g_variant_dict_insert_value(&dict, "spaces", g_variant_builder_end(&out_spaces));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static GVariant *
entities_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	return map_entity_records(state, plain_foe_record, error);
}

/*
 * G9 gaps (U11.2): entities 4 -> 5.
 *
 * A champion's "foe" dictionary gained "clocks" (ad, six doubles: the
 * ward's cycle, whether it is up, the aura's, the summoner's, the
 * teleporter's and the minions called) so a reload keeps its cycles.  A
 * champion of an older save starts its cycles again, which is what a
 * reload always did: the step seeds the clocks the way a fresh champion
 * has them (the summoner's a third of the way into a fight).  Records of
 * other ranks are copied as they are.
 */
static GVariant *
champion_clocks_record(GVariant *record)
{
	GVariantDict dict;
	GVariantDict foe;
	g_autoptr(GVariant) foe_value = NULL;
	const gchar *rank;
	gdouble clocks[6] = { 0.0, 0.0, 0.0, 20.0 / 3.0, 0.0, 0.0 };

	g_variant_dict_init(&dict, record);
	foe_value = g_variant_dict_lookup_value(&dict, "foe", G_VARIANT_TYPE_VARDICT);
	if (foe_value == NULL || !g_variant_lookup(foe_value, "rank", "&s", &rank) ||
	    g_strcmp0(rank, "champion") != 0 || g_variant_lookup_value(foe_value, "clocks", NULL) != NULL)
		return g_variant_ref_sink(g_variant_dict_end(&dict));
	g_variant_dict_init(&foe, foe_value);
	g_variant_dict_insert_value(&foe, "clocks",
	                            g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, clocks, 6, sizeof(gdouble)));
	g_variant_dict_insert_value(&dict, "foe", g_variant_dict_end(&foe));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static GVariant *
entities_4_to_5(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	return map_entity_records(state, champion_clocks_record, error);
}

/*
 * G9 gaps (U12.3's later arc): revenants 1 -> 2.
 *
 * Each record of the feud ledger gained "habit" (the LfRevenantHabit
 * nick it learned of the player) and "weakness-known" (b).  A revenant of
 * an older save learned nothing yet and hides its weakness still: the
 * step writes "none" and false.  A version 1 record that already holds
 * either (no such save was ever written) or a record that is not a
 * dictionary is refused.
 */
static GVariant *
revenants_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) records = NULL;
	GVariantBuilder out;
	GVariantDict dict;
	gsize i;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	records = g_variant_dict_lookup_value(&dict, "records", G_VARIANT_TYPE("av"));
	if (records == NULL) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a ledger without its \"records\" (av)");
		return NULL;
	}
	g_variant_builder_init(&out, G_VARIANT_TYPE("av"));
	for (i = 0; i < g_variant_n_children(records); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) record = NULL;
		g_autoptr(GVariant) habit = NULL;
		g_autoptr(GVariant) known = NULL;
		GVariantDict converted;

		boxed = g_variant_get_child_value(records, i);
		record = g_variant_get_variant(boxed);
		if (!g_variant_is_of_type(record, G_VARIANT_TYPE_VARDICT)) {
			g_variant_builder_clear(&out);
			g_variant_dict_clear(&dict);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant record %" G_GSIZE_FORMAT
			            " is not an a{sv}", i);
			return NULL;
		}
		habit = g_variant_lookup_value(record, "habit", NULL);
		known = g_variant_lookup_value(record, "weakness-known", NULL);
		if (habit != NULL || known != NULL) {
			g_variant_builder_clear(&out);
			g_variant_dict_clear(&dict);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "revenant record %" G_GSIZE_FORMAT
			            " of version 1 already holds the arc's fields", i);
			return NULL;
		}
		g_variant_dict_init(&converted, record);
		g_variant_dict_insert_value(&converted, "habit", g_variant_new_string("none"));
		g_variant_dict_insert_value(&converted, "weakness-known", g_variant_new_boolean(FALSE));
		g_variant_builder_add(&out, "v", g_variant_dict_end(&converted));
	}
	g_variant_dict_insert_value(&dict, "records", g_variant_builder_end(&out));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * G9 gaps (U12.5): delves 1 -> 2.
 *
 * A run record gained "resume" (b) and, when true, what a resume needs
 * (the layout's seed, the counts, the keeper, the companion, the
 * player's feet and yaw).  A run saved by an older release had none of
 * it and restarted at the entrance: the step writes "resume" false so
 * it still does.  A save without a run is copied as it is; a version 1
 * run that already holds "resume", or a "run" that is not a dictionary,
 * is refused.
 */
static GVariant *
delves_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) run = NULL;
	g_autoptr(GVariant) any = NULL;
	GVariantDict dict;
	GVariantDict converted;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	any = g_variant_lookup_value(state, "run", NULL);
	if (any == NULL)
		return g_variant_ref(state);
	if (!g_variant_is_of_type(any, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the delve run is %s, not an a{sv}",
		            g_variant_get_type_string(any));
		return NULL;
	}
	run = g_variant_lookup_value(any, "resume", NULL);
	if (run != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a version 1 delve run already holds \"resume\"");
		return NULL;
	}
	g_variant_dict_init(&converted, any);
	g_variant_dict_insert_value(&converted, "resume", g_variant_new_boolean(FALSE));
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, "run", g_variant_dict_end(&converted));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * M11 (U11.4): player 2 -> 3.
 *
 * The player's entity state (the section's "entity" dictionary) gained
 * the softcap's bank and the skill gains: "skill-progress" (ad, one
 * fraction per skill), "skill-gains" (i) and "attribute-gains" (ai, one
 * count per attribute); its "skills" may now hold values up to 200.  A
 * character of an older save never climbed past 100 and counted no
 * gains: the step adds zeros.  Everything else is copied as it is.
 */
static GVariant *
player_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) entity = NULL;
	GVariantDict dict;
	GVariantDict inner;
	gdouble progress[LF_SKILL_COUNT];
	gint32 gains[LF_ATTRIBUTE_COUNT];

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	entity = g_variant_lookup_value(state, "entity", G_VARIANT_TYPE_VARDICT);
	if (entity == NULL)
		/* no player in the save: nothing to convert, the restore judges */
		return g_variant_ref_sink(g_variant_dict_end(&dict));

	memset(progress, 0, sizeof(progress));
	memset(gains, 0, sizeof(gains));
	g_variant_dict_init(&inner, entity);
	if (!g_variant_dict_contains(&inner, "skill-progress"))
		g_variant_dict_insert_value(&inner, "skill-progress",
		                            g_variant_new_fixed_array(G_VARIANT_TYPE_DOUBLE, progress,
		                                                      LF_SKILL_COUNT, sizeof(gdouble)));
	if (!g_variant_dict_contains(&inner, "skill-gains"))
		g_variant_dict_insert(&inner, "skill-gains", "i", 0);
	if (!g_variant_dict_contains(&inner, "attribute-gains"))
		g_variant_dict_insert_value(&inner, "attribute-gains",
		                            g_variant_new_fixed_array(G_VARIANT_TYPE_INT32, gains,
		                                                      LF_ATTRIBUTE_COUNT, sizeof(gint32)));
	g_variant_dict_insert_value(&dict, "entity", g_variant_dict_end(&inner));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * Adding a step: one row per section and version, e.g.
 *
 *   { "player", 2, "the stamina pool", player_2_to_3, "a{sv}" },
 *
 * and raise the section's LF_SAVE_VERSION_* in lf-save-migrations-private.h.
 */
#define ITEMS_STEP "item states gain a layout version (2) for gear tiers (M11)"
#define ITEMS_STEP_3 "item states move to layout 3: the optional transmog look (M21)"
/*
 * M13 (U13.4): world 1 -> 2.
 *
 * The world state gained an optional "custom-dungeon" dictionary (the
 * Oblivion plane the player is in, lf_world_enter_custom_dungeon()).  A
 * world state of v0.1.0 .. v0.6 was never inside a custom dungeon: it
 * converts unchanged.  The step still checks the shape, so a broken
 * section is refused with the step's name.
 */
static GVariant *
world_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) stray = NULL;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	stray = g_variant_lookup_value(state, "custom-dungeon", NULL);
	if (stray != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a version 1 world state cannot hold a custom dungeon");
		return NULL;
	}
	return g_variant_ref(state);
}

/*
 * M13 (U13.11): worldquests 1 -> 2.
 *
 * The boards' rare mounts used to be a recorded list the steeds never
 * honoured; they are real horses now, and the section also keeps the
 * mounts the steeds have not taken yet ("mounts-pending").  Every mount
 * a version 1 save recorded was never given, so all of them become
 * pending: the first update after the load puts each in the player's
 * stable.  The inner "version" moves to 2 with them.
 */
static GVariant *
worldquests_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) mounts = NULL;
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	mounts = g_variant_lookup_value(state, "mounts", G_VARIANT_TYPE("as"));
	if (mounts == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the world quests state has no \"mounts\" list");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_contains(&dict, "mounts-pending"))
		g_variant_dict_insert_value(&dict, "mounts-pending", mounts);
	g_variant_dict_insert(&dict, "version", "u", 2u);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * M13 (U13.11): living 1 -> 2.
 *
 * The living world's state (a tuple: the clock, the next raid, the random
 * state, the spawn timer, the next id, the parties, the plundered towns)
 * gained an eighth member: what the raids wrecked, "a(saiut)" per town
 * (name, wrecked building keys, casualties, the next repair).  A version 1
 * state never had a town damaged: the new member is the empty list.  The
 * step checks the old shape so a broken section is refused with the step's
 * name.
 */
static GVariant *
living_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantBuilder builder;
	gsize n;
	gsize i;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_TUPLE) || g_variant_n_children(state) != 7) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not the 7-member living state (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_TUPLE);
	n = g_variant_n_children(state);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) child = NULL;

		/* g_variant_get_child_value() is a full reference the builder
		 * does not take over (it sinks floating ones only) */
		child = g_variant_get_child_value(state, i);
		g_variant_builder_add_value(&builder, child);
	}
	g_variant_builder_add_value(&builder, g_variant_new_array(G_VARIANT_TYPE("(saiut)"), NULL, 0));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * M19 (U19.3): world-bosses 1 -> 2.
 *
 * The section gained the weekly loot lockouts ("lockouts", a(ssx):
 * account, key, reset period) and the mounts won ("mounts", ai: the
 * regions).  A boss of v0.7 .. v0.12 never locked anyone out and never
 * dropped a mount: the step adds both empty and copies the bosses as
 * they are.  A state that is not a dictionary, or whose "bosses" is not
 * a list of dictionaries, is refused with the step's name; so is one
 * that already holds the new keys (a version 1 section never did).
 */
static GVariant *
world_bosses_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) bosses = NULL;
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	bosses = g_variant_lookup_value(state, "bosses", NULL);
	if (bosses == NULL || !g_variant_is_of_type(bosses, G_VARIANT_TYPE("aa{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the \"bosses\" of a version 1 world-bosses state are not an aa{sv}");
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (g_variant_dict_contains(&dict, "lockouts") || g_variant_dict_contains(&dict, "mounts")) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a version 1 world-bosses state cannot hold lockouts or mounts");
		return NULL;
	}
	g_variant_dict_insert_value(&dict, "lockouts",
	                            g_variant_new_array(G_VARIANT_TYPE("(ssx)"), NULL, 0));
	g_variant_dict_insert_value(&dict, "mounts", g_variant_new_array(G_VARIANT_TYPE_INT32, NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * The gaps unit (M15 .. M17): naval 1 -> 2.
 *
 * Daggerfall's ship passage is ambushed on its way now (the voyage cut
 * where the ambush falls), so an interrupted passage keeps the voyage's
 * minutes still to pass ("passage-minutes"), and lane merchants sunk or
 * taken stay gone for their voyage ("lost", "LANE:K:VOYAGE" keys).  A
 * version 1 passage was ambushed after the whole voyage had passed:
 * nothing is left to pass (0); no merchant was remembered (empty).
 */
static GVariant *
naval_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_contains(&dict, "passage-minutes"))
		g_variant_dict_insert(&dict, "passage-minutes", "i", 0);
	if (!g_variant_dict_contains(&dict, "lost"))
		g_variant_dict_insert_value(&dict, "lost", g_variant_new_strv(NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * steeds_3_to_4:
 * The gaps unit (G2): a horse has health (steeds.combat); every steed of
 * a version 3 section was whole.  Refuses a section that is no a{sv} or
 * whose steeds are no aa{sv}.
 */
static GVariant *
steeds_3_to_4(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) steeds = NULL;
	GVariantBuilder whole;
	GVariantDict dict;
	GVariantIter iter;
	GVariant *steed;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	steeds = g_variant_lookup_value(state, "steeds", NULL);
	if (steeds != NULL && !g_variant_is_of_type(steeds, G_VARIANT_TYPE("aa{sv}"))) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "steeds: the steeds are no aa{sv} (%s)",
		            g_variant_get_type_string(steeds));
		return NULL;
	}
	if (steeds != NULL) {
		g_variant_builder_init(&whole, G_VARIANT_TYPE("aa{sv}"));
		g_variant_iter_init(&iter, steeds);
		while ((steed = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = steed;
			GVariantDict one;

			g_variant_dict_init(&one, owned);
			if (!g_variant_dict_contains(&one, "health"))
				g_variant_dict_insert(&one, "health", "d", 100.0);
			g_variant_builder_add_value(&whole, g_variant_dict_end(&one));
		}
		g_variant_dict_insert_value(&dict, "steeds", g_variant_builder_end(&whole));
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * The gaps pass G1 (U13.9): activities 2 -> 3.
 *
 * An item lying outside is kept in its map pixel's fixed frame (the
 * pixel's south-west corner at height zero) since G1; a version 2 save
 * kept the engine position under the floating origin of the moment it
 * was laid down.  The floating origin sits on the player's pixel, and an
 * item is laid where the player stands, so that engine position is (but
 * for a vertical rebase) the position in its own pixel's frame: the step
 * keeps every item where it is and only names the frame.  Items inside
 * are untouched.
 */
static GVariant *
activities_2_to_3(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	return g_variant_ref(state);
}

/*
 * Gaps (G10): steeds 4 -> 5.
 *
 * Every steed record gained its "rarity" (a rare mount, a world quest's
 * reward, runs with steeds.rare-edge).  A version 4 save (G2's health) never kept the
 * difference: every steed becomes "common".  The shape (next-id, the active
 * steeds, "steeds" as aa{sv}, "cargo") is otherwise copied as it is; a
 * state without the list is refused with the step's name.
 */
static GVariant *
steeds_4_to_5(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GVariant) list = NULL;
	GVariantBuilder steeds;
	GVariantDict dict;
	gsize n;
	gsize i;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	list = g_variant_lookup_value(state, "steeds", G_VARIANT_TYPE("aa{sv}"));
	if (list == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the steeds state has no \"steeds\" list");
		return NULL;
	}
	g_variant_builder_init(&steeds, G_VARIANT_TYPE("aa{sv}"));
	n = g_variant_n_children(list);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) record = NULL;
		GVariantDict steed;

		record = g_variant_get_child_value(list, i);
		g_variant_dict_init(&steed, record);
		if (!g_variant_dict_contains(&steed, "rarity"))
			g_variant_dict_insert(&steed, "rarity", "s", "common");
		g_variant_builder_add_value(&steeds, g_variant_dict_end(&steed));
	}
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, "steeds", g_variant_builder_end(&steeds));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * Gaps (G10): activities 3 -> 4.
 *
 * The section gained "games": the tavern games and the arena bout in
 * play (a hand of cards, a mill board with its wager, the champion of a
 * bout), so a save mid-game keeps the game.  A version 3 section (G1's fixed frames) never had
 * one: the step adds the empty dictionary, exactly what the old save was
 * (nothing in play).  The rest of the section is copied as it is.
 */
static GVariant *
activities_3_to_4(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_contains(&dict, "games"))
		g_variant_dict_insert_value(&dict, "games", g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * Gaps (G10): law 1 -> 2.
 *
 * The section gained "stock": the stolen goods the fences bought, kept
 * for sale (item states with what was paid).  A version 1 save never had
 * a stock: the step adds the empty list and raises the state's own
 * "version" to 2; the rest is copied as it is.
 */
static GVariant *
law_1_to_2(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	GVariantDict dict;

	(void)user_data;
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (!g_variant_dict_contains(&dict, "stock"))
		g_variant_dict_insert_value(&dict, "stock", g_variant_new_array(G_VARIANT_TYPE("(vi)"), NULL, 0));
	g_variant_dict_insert(&dict, "version", "u", (guint32)2);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * The pack-gaps unit: entities 5 -> 6 and loot 3 -> 4.
 *
 * The enemies and treasure piles of the streamed overworld's markers
 * (World of Daggerfall's camps) are saved from now on: the entity
 * manager's state gains "wild" (a{sv}: an enemy record per load id, as
 * "spaces" holds them) and the loot system's "wild" (av: the piles' states).
 * An older save never had any (a loaded game spawned them afresh): both
 * steps add the empty collection, and refuse a section that is no
 * dictionary or already holds one.
 */
static GVariant *
add_empty_wild(
	GVariant            *state,
	const GVariantType  *type,
	GError             **error
){
	GVariantDict dict;

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not an a{sv} (%s)",
		            g_variant_get_type_string(state));
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	if (g_variant_dict_contains(&dict, "wild")) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an older section already holds \"wild\"");
		return NULL;
	}
	if (g_variant_type_equal(type, G_VARIANT_TYPE_VARDICT))
		g_variant_dict_insert_value(&dict, "wild", g_variant_new_array(G_VARIANT_TYPE("{sv}"), NULL, 0));
	else
		g_variant_dict_insert_value(&dict, "wild", g_variant_new_array(G_VARIANT_TYPE_VARIANT, NULL, 0));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

static GVariant *
entities_5_to_6(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	return add_empty_wild(state, G_VARIANT_TYPE_VARDICT, error);
}

static GVariant *
loot_3_to_4(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	(void)user_data;
	return add_empty_wild(state, G_VARIANT_TYPE("av"), error);
}

static const SectionStep section_steps[] = {
	{ LF_MOVEMENT_SAVE_SECTION, 1, "the motor's parkour state (M10)", movement_1_to_2, "a{sv}" },
	{ "player", 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	{ "entities", 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	{ "loot", 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	{ "economy", 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	{ LF_TRANSPORT_SAVE_SECTION, 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	/* the wagons' cargo (M10 U10.3), stamped by the integration (U11.6) */
	{ LF_STEEDS_SAVE_SECTION, 1, ITEMS_STEP, items_1_to_2, "a{sv}" },
	{ "entities", 2, "every foe gains its \"foe\" state, plain (elite and champion foes, M11)",
	  entities_2_to_3, "a{sv}" },
	{ "player", 2, "the player's skills past 100 and skill gains, zero (progression, M11)",
	  player_2_to_3, "a{sv}" },
	{ "world", 1, "the world may hold a custom dungeon; a v1 world never did (Oblivion planes, M13)",
	  world_1_to_2, "a{sv}" },
	{ LF_WORLD_QUESTS_SAVE_SECTION, 1, "rare mounts the steeds have not taken yet (world quests, M13 gaps)",
	  worldquests_1_to_2, "a{sv}" },
	{ LF_LIVING_SAVE_SECTION, 1, "the damage of plundered towns (living world, M13 gaps)",
	  living_1_to_2, "(tt(ttu)dua(uuussddiiiiuiiiba(nny))a(st)a(saiut))" },
	{ LF_WORLD_BOSSES_SAVE_SECTION, 1, "world bosses gain the weekly lockouts and the mounts won, empty (M19)",
	  world_bosses_1_to_2, "a{sv}" },
	/* the gaps unit (M15 .. M17) */
	{ LF_NAVAL_SAVE_SECTION, 1, "the passage's minutes left and the lanes' lost merchants (naval, M15 gaps)",
	  naval_1_to_2, "a{sv}" },
	/* M21 (U21.2): item states 2 -> 3 in the seven sections that hold them
	 * (the activities' world items since the M21 integration) */
	{ "player", 3, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ "entities", 3, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ "loot", 2, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ "economy", 2, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ LF_TRANSPORT_SAVE_SECTION, 2, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ LF_STEEDS_SAVE_SECTION, 2, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	{ LF_ACTIVITIES_SAVE_SECTION, 1, ITEMS_STEP_3, items_2_to_3, "a{sv}" },
	/* the gaps unit (G2): a horse's health */
	{ LF_STEEDS_SAVE_SECTION, 3, "every horse whole: its health 100 (steeds.combat, G2)", steeds_3_to_4, "a{sv}" },
	/* the gaps unit G9 (combat and foes) */
	{ "entities", 4, "every champion gains its saved power clocks, seeded (combat gaps, G9)",
	  entities_4_to_5, "a{sv}" },
	{ LF_REVENANTS_SAVE_SECTION, 1, "every revenant learned no habit yet and hides its weakness (combat gaps, G9)",
	  revenants_1_to_2, "a{sv}" },
	{ LF_DELVES_SAVE_SECTION, 1, "a delve run saved inside restarts at its entrance, as it did (combat gaps, G9)",
	  delves_1_to_2, "a{sv}" },
	/* the gaps pass G1 */
	{ LF_ACTIVITIES_SAVE_SECTION, 2, "items lying outside are in their map pixel's fixed frame (gaps G1)",
	  activities_2_to_3, "a{sv}" },
	/* the gaps unit (G10) */
	{ LF_STEEDS_SAVE_SECTION, 4, "every steed gains its rarity, common (steeds, gaps G10)", steeds_4_to_5, "a{sv}" },
	{ LF_ACTIVITIES_SAVE_SECTION, 3, "the games in play: none (activities, gaps G10)", activities_3_to_4, "a{sv}" },
	{ LF_LAW_SAVE_SECTION, 1, "the fences' stock: empty (law, gaps G10)", law_1_to_2, "a{sv}" },
	/* the pack-gaps unit: the streamed overworld's enemies and piles */
	{ "entities", 5, "the streamed pixels' enemies: none saved before (pack gaps)", entities_5_to_6, "a{sv}" },
	{ "loot", 3, "the streamed pixels' treasure piles: none saved before (pack gaps)", loot_3_to_4, "a{sv}" },
	{ NULL, 0, NULL, NULL, NULL }
};

LrgSaveMigrator *
lf_save_migrations_new_migrator(void)
{
	LrgSaveMigrator *migrator;
	guint i;

	migrator = lrg_save_migrator_new();
	lrg_save_migrator_set_current_format(migrator, LF_SAVE_FORMAT_VERSION);
	for (i = 0; i < G_N_ELEMENTS(builtin_versions); i++)
		lrg_save_migrator_set_section_version(migrator, builtin_versions[i].name,
		                                      builtin_versions[i].version);

	/* the tables are ours: a duplicate is a programming error */
	for (i = 0; i < G_N_ELEMENTS(document_steps); i++) {
		g_autoptr(GError) error = NULL;

		if (!lrg_save_migrator_add_document_step(migrator, document_steps[i].from,
		                                         document_steps[i].description,
		                                         document_steps[i].func, NULL, NULL, &error))
			g_critical("save: built-in step: %s", error->message);
	}
	for (i = 0; section_steps[i].section != NULL; i++) {
		g_autoptr(LrgSaveMigration) step = NULL;
		g_autoptr(GError) error = NULL;

		step = lrg_save_migration_new_section(section_steps[i].section, section_steps[i].from,
		                                      section_steps[i].description,
		                                      section_steps[i].func, NULL, NULL);
		if (section_steps[i].output_type != NULL)
			lrg_save_migration_set_output_type(step,
			                                   G_VARIANT_TYPE(section_steps[i].output_type));
		if (!lrg_save_migrator_add(migrator, step, &error))
			g_critical("save: built-in step: %s", error->message);
	}
	return migrator;
}
