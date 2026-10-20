/*
 * lf-save-game.c - save slots: quicksave, quickload, autosave, manual
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.6 (save).  What a save holds follows Daggerfall Unity's
 * SaveLoadManager (MIT; Copyright (C) 2009-2023 Daggerfall Workshop,
 * see docs/licenses.org): the player, the time, the world position and
 * the per-scene state of enemies, loot and doors.  The file is
 * librefall's own: one YAML file per slot written by libregnum's
 * LrgSaveManager, one LrgSaveable (LfSaveSection) per subsystem, each
 * section a printed GVariant.  See docs/save/save-games.org.
 *
 * Loading is two-phase.  Phase 1 reads and checks the whole file (YAML,
 * every section's GVariant type), converts it from the version that
 * wrote it to the current one (U8.1: LrgSaveMigrator, document steps
 * then section steps, see lf-save-migrations.c) and checks the result
 * (the world state's space and location) without touching the game.  Phase 2
 * restores in a fixed order.  The world transition in phase 2 is
 * atomic, but the subsystems around it are not, so before phase 2 the
 * running game is captured exactly as a save would (a snapshot in
 * memory); if phase 2 fails, the snapshot is restored the same way and
 * the load reports the error.
 */

#include "librefall.h"
#include "save/lf-save-file-private.h"
#include "save/lf-save-migrations-private.h"

#include <errno.h>
#include <math.h>
#include <string.h>

#include <glib/gstdio.h>

/* --- LfSaveSlotInfo (boxed) --- */

LfSaveSlotInfo *
lf_save_slot_info_copy(const LfSaveSlotInfo *self)
{
	LfSaveSlotInfo *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfSaveSlotInfo *)g_memdup2(self, sizeof(LfSaveSlotInfo));
	copy->slot = g_strdup(self->slot);
	copy->description = g_strdup(self->description);
	copy->character_name = g_strdup(self->character_name);
	copy->location_name = g_strdup(self->location_name);
	copy->path = g_strdup(self->path);
	return copy;
}

void
lf_save_slot_info_free(LfSaveSlotInfo *self)
{
	if (self == NULL)
		return;
	g_free(self->slot);
	g_free(self->description);
	g_free(self->character_name);
	g_free(self->location_name);
	g_free(self->path);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfSaveSlotInfo, lf_save_slot_info, lf_save_slot_info_copy, lf_save_slot_info_free)

/* --- LfSaveGame --- */

/* shorter names for the built-in sections (lf-save-file-private.h) */
#define SECTION_HEADER   LF_SAVE_FILE_HEADER
#define SECTION_SESSION  LF_SAVE_FILE_SESSION
#define SECTION_TIME     LF_SAVE_FILE_TIME
#define SECTION_WORLD    LF_SAVE_FILE_WORLD
#define SECTION_PLAYER   LF_SAVE_FILE_PLAYER
#define SECTION_ENTITIES LF_SAVE_FILE_ENTITIES
#define SECTION_LOOT     LF_SAVE_FILE_LOOT
#define SECTION_ACTIONS  LF_SAVE_FILE_ACTIONS
#define SECTION_HOOKS    LF_SAVE_FILE_HOOKS
#define SECTION_SECTIONS LF_SAVE_FILE_SECTIONS
#define N_SECTIONS       LF_SAVE_FILE_N_SECTIONS

typedef LfSaveFileStates States;

/* the optional screenshot beside a slot (written by the presentation) */
#define SCREENSHOT_SUFFIX ".png"

/* the hook fields that are the save's own, never stored as handler fields */
static const gchar * const reserved_hook_fields[] = { "hook", "slot", "kind", NULL };

/* one registered section (a built-in subsystem's or a mod's) */
typedef struct {
	guint             version;
	LfSaveSectionSave save_func;
	LfSaveSectionLoad load_func;
	gpointer          user_data;
	GDestroyNotify    destroy;
} Section;

static void
section_free(gpointer data)
{
	Section *section;

	section = (Section *)data;
	if (section->destroy != NULL)
		section->destroy(section->user_data);
	g_free(section);
}

#define states_clear lf_save_file_states_clear

struct _LfSaveGame {
	GObject         parent_instance;

	LfSession      *session;     /* weak: the session owns the save game */
	gchar          *directory;
	gboolean        explicit_directory;
	GHashTable     *sections;    /* name -> Section (owned) */
	gboolean        loading;

	/* U8.1: the built-in versions and steps plus the mods' (owned) */
	LrgSaveMigrator *migrator;
	/* sections of the last load nobody registered (a mod not installed
	 * now), written back by every save so their data is not lost;
	 * forgotten by a new game (owned, nullable) */
	LrgSaveDocument *carried;
	LfHookBus       *hooks;      /* owned, for the new-game handler */
	guint            new_game_id;
};

G_DEFINE_FINAL_TYPE(LfSaveGame, lf_save_game, G_TYPE_OBJECT)

enum {
	SIGNAL_SAVED,
	SIGNAL_LOADED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_save_game_dispose(GObject *object)
{
	LfSaveGame *self;

	self = LF_SAVE_GAME(object);
	g_clear_weak_pointer(&self->session);
	if (self->sections != NULL)
		g_hash_table_remove_all(self->sections);
	if (self->hooks != NULL && self->new_game_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->new_game_id);
	self->new_game_id = 0;
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_save_game_parent_class)->dispose(object);
}

static void
lf_save_game_finalize(GObject *object)
{
	LfSaveGame *self;

	self = LF_SAVE_GAME(object);
	g_free(self->directory);
	g_hash_table_unref(self->sections);
	g_clear_object(&self->migrator);
	g_clear_pointer(&self->carried, lrg_save_document_unref);
	G_OBJECT_CLASS(lf_save_game_parent_class)->finalize(object);
}

static void
lf_save_game_class_init(LfSaveGameClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_save_game_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_save_game_finalize;

	/* documented in lf-save-game.h (LfSaveGame::saved) */
	signals[SIGNAL_SAVED] = g_signal_new("saved", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);

	/* documented in lf-save-game.h (LfSaveGame::loaded) */
	signals[SIGNAL_LOADED] = g_signal_new("loaded", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

/*
 * lf_save_game_init:
 * The registered sections and the migrator with every built-in version
 * and step (lf-save-migrations.c).  All built-in sections are a{sv}
 * dictionaries so fields can be added without a layout change; a field
 * whose meaning changes needs a step.
 */
static void
lf_save_game_init(LfSaveGame *self)
{
	self->sections = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, section_free);
	self->migrator = lf_save_migrations_new_migrator();
}

/* --- small helpers --- */

#define slot_path lf_save_file_slot_path

static gboolean
check_slot_name(
	const gchar  *slot,
	GError      **error
){
	if (lf_save_game_is_valid_slot_name(slot))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
	            "\"%s\" is not a save slot name (1 to 64 letters, digits, '-' or '_')",
	            slot != NULL ? slot : "(null)");
	return FALSE;
}

/* an a{sv} from a builder of nothing */
static GVariant *
empty_dict(void)
{
	return g_variant_ref_sink(g_variant_new("a{sv}", NULL));
}

/* a subsystem's state, which must be a{sv}; NULL (a stub) is empty */
static GVariant *
dict_or_empty(
	GVariant     *state,
	const gchar  *what,
	GError      **error
){
	if (state == NULL)
		return empty_dict();
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s produced a %s state, not a{sv}", what, g_variant_get_type_string(state));
		g_variant_unref(state);
		return NULL;
	}
	return state;
}

/* an ad of @n floats */
static GVariant *
floats_variant(
	const gfloat *values,
	guint         n
){
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("ad"));
	for (i = 0; i < n; i++)
		g_variant_builder_add(&builder, "d", (gdouble)values[i]);
	return g_variant_builder_end(&builder);
}

/* reads an ad of exactly @n finite values */
static gboolean
lookup_floats(
	GVariant    *dict,
	const gchar *key,
	gfloat      *out,
	guint        n
){
	g_autoptr(GVariant) value = NULL;
	const gdouble *values;
	gsize count;
	guint i;

	value = g_variant_lookup_value(dict, key, G_VARIANT_TYPE("ad"));
	if (value == NULL)
		return FALSE;
	values = (const gdouble *)g_variant_get_fixed_array(value, &count, sizeof(gdouble));
	if (count != n)
		return FALSE;
	for (i = 0; i < n; i++) {
		if (!isfinite(values[i]))
			return FALSE;
		out[i] = (gfloat)values[i];
	}
	return TRUE;
}

/*
 * tolerate:
 * A subsystem's restore error fails the load, prefixed with @what (the
 * caller then rolls back to the snapshot).
 */
static gboolean
tolerate(
	GError      **error,
	GError       *local,
	const gchar  *what
){
	if (local == NULL)
		return TRUE;
	g_propagate_prefixed_error(error, local, "%s: ", what);
	return FALSE;
}

/* --- collecting (save and snapshot) --- */

/*
 * collect_header:
 * The slot information the save window lists without loading.
 */
static GVariant *
collect_header(
	LfSaveGame  *self,
	const gchar *slot,
	LfSaveKind   kind,
	const gchar *description
){
	GVariantDict dict;
	LfWorld *world;
	LfLocation *location;
	LfPlayer *player;
	g_autofree gchar *key = NULL;
	const gchar *name;

	world = lf_session_get_world(self->session);
	player = lf_session_get_player(self->session);
	location = lf_world_get_location(world);
	key = lf_world_get_space_key(world);

	name = lf_session_get_player_name(self->session);
	if ((name == NULL || *name == '\0') && player != NULL)
		name = lf_entity_get_name(LF_ENTITY(player));

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "slot", "s", slot);
	g_variant_dict_insert(&dict, "kind", "s", lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)kind));
	g_variant_dict_insert(&dict, "description", "s", description != NULL ? description : slot);
	g_variant_dict_insert(&dict, "character-name", "s", name != NULL ? name : "");
	if (location != NULL)
		g_variant_dict_insert(&dict, "location-name", "s", lf_location_get_name(location));
	g_variant_dict_insert(&dict, "space", "s",
	                      lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)));
	g_variant_dict_insert(&dict, "space-key", "s", key);
	g_variant_dict_insert(&dict, "level", "i",
	                      (gint32)(player != NULL ? lf_entity_get_level(LF_ENTITY(player)) : 1));
	g_variant_dict_insert(&dict, "game-time", "x",
	                      (gint64)lf_world_time_to_seconds(lf_session_get_world_time(self->session)));
	g_variant_dict_insert(&dict, "real-time", "x", (gint64)g_get_real_time());
	g_variant_dict_insert(&dict, "format-version", "u", (guint32)LF_SAVE_FORMAT_VERSION);
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * collect_session:
 * The session's own state: the seed, tick and simulated time it reached
 * (informational: a session cannot be rewound), the gameplay random
 * state (absent while LfRandom cannot report it), the look, the quest
 * queue and the M2 character record.
 */
static GVariant *
collect_session(LfSaveGame *self)
{
	GVariantDict dict;
	g_autoptr(GVariant) random_state = NULL;
	const gchar * const *quests;
	LfRandom *random;
	gfloat yaw;
	gfloat pitch;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "seed", "u", (guint32)lf_session_get_seed(self->session));
	g_variant_dict_insert(&dict, "tick", "t", (guint64)lf_session_get_tick_count(self->session));
	g_variant_dict_insert(&dict, "time", "d", lf_session_get_time(self->session));

	random = lf_session_get_random(self->session);
	random_state = random != NULL ? lf_random_get_state(random) : NULL;
	if (random_state != NULL)
		g_variant_dict_insert_value(&dict, "random", g_variant_new_variant(random_state));

	lf_session_get_player_look(self->session, &yaw, &pitch);
	g_variant_dict_insert(&dict, "yaw", "d", (gdouble)yaw);
	g_variant_dict_insert(&dict, "pitch", "d", (gdouble)pitch);

	quests = lf_session_get_pending_quests(self->session);
	g_variant_dict_insert_value(&dict, "quests", g_variant_new_strv(quests, -1));
	if (lf_session_get_player_name(self->session) != NULL)
		g_variant_dict_insert(&dict, "player-name", "s", lf_session_get_player_name(self->session));
	if (lf_session_get_player_class(self->session) != NULL)
		g_variant_dict_insert(&dict, "player-class", "s", lf_session_get_player_class(self->session));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * collect_player:
 * The player entity's state and where the player stands.  Engine
 * positions outside are relative to a floating origin that differs
 * between runs, so the exterior also records the map pixel under the
 * feet and the offset from its origin, which a load converts back.
 */
static GVariant *
collect_player(
	LfSaveGame  *self,
	GError     **error
){
	GVariantDict dict;
	g_autoptr(GVariant) entity = NULL;
	LfPlayer *player;
	LfWorld *world;
	gfloat feet[3];

	world = lf_session_get_world(self->session);
	player = lf_session_get_player(self->session);
	lf_session_get_player_position(self->session, feet);

	g_variant_dict_init(&dict, NULL);
	if (player != NULL) {
		gfloat look_yaw;
		gfloat look_pitch;

		/*
		 * The session copies the motor into the entity once per tick;
		 * a save between ticks (a teleport, a script) must not store
		 * a stale position or yaw.
		 */
		lf_session_get_player_look(self->session, &look_yaw, &look_pitch);
		lf_entity_set_position(LF_ENTITY(player), feet);
		lf_entity_set_yaw(LF_ENTITY(player), look_yaw);
		entity = dict_or_empty(lf_entity_save_state(LF_ENTITY(player)), "the player entity", error);
		if (entity == NULL) {
			g_variant_dict_clear(&dict);
			return NULL;
		}
		g_variant_dict_insert_value(&dict, "entity", entity);
		g_variant_dict_insert(&dict, "dead", "b", lf_entity_is_dead(LF_ENTITY(player)));
	}
	g_variant_dict_insert_value(&dict, "feet", floats_variant(feet, 3));

	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL) {
		LfStreamingPlan *plan;
		gfloat origin[3];
		gfloat offset[3];
		gint x;
		gint y;

		plan = lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
		lf_streaming_plan_engine_to_map_pixel(plan, feet, &x, &y);
		lf_streaming_plan_get_map_pixel_origin(plan, x, y, origin);
		offset[0] = feet[0] - origin[0];
		offset[1] = feet[1] - origin[1];
		offset[2] = feet[2] - origin[2];
		g_variant_dict_insert(&dict, "feet-map-x", "i", (gint32)x);
		g_variant_dict_insert(&dict, "feet-map-y", "i", (gint32)y);
		g_variant_dict_insert_value(&dict, "feet-offset", floats_variant(offset, 3));
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/*
 * collect_mod_sections:
 * Every registered section's state by name, in name order, then the
 * carried sections of the last load that nobody registered since.
 */
static GVariant *
collect_mod_sections(
	LfSaveGame  *self,
	GError     **error
){
	GVariantBuilder builder;
	g_autoptr(GList) names = NULL;
	GList *l;

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	names = g_list_sort(g_hash_table_get_keys(self->sections), (GCompareFunc)g_strcmp0);
	for (l = names; l != NULL; l = l->next) {
		Section *section;
		GVariant *state;
		GError *local;

		section = (Section *)g_hash_table_lookup(self->sections, l->data);
		local = NULL;
		state = section->save_func(section->user_data, &local);
		if (state == NULL) {
			if (local == NULL)
				g_set_error(&local, LF_ERROR, LF_ERROR_FAILED, "no state and no error");
			g_propagate_prefixed_error(error, local, "save section \"%s\": ",
			                           (const gchar *)l->data);
			g_variant_builder_clear(&builder);
			return NULL;
		}
		/* the callback returns a full reference, floating or not:
		 * take_ref sinks a floating one without adding a reference */
		state = g_variant_take_ref(state);
		g_variant_builder_add(&builder, "{sv}", (const gchar *)l->data, state);
		g_variant_unref(state);
	}
	if (self->carried != NULL) {
		g_auto(GStrv) carried = NULL;
		guint i;

		carried = lrg_save_document_get_section_names(self->carried);
		for (i = 0; carried[i] != NULL; i++) {
			if (!g_hash_table_contains(self->sections, carried[i]))
				g_variant_builder_add(&builder, "{sv}", carried[i],
				                      lrg_save_document_get_section(self->carried, carried[i]));
		}
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * section_versions:
 * The a{su} the header stores: every built-in section at its current
 * version, every registered one at its declared version, every carried
 * one at the version it was read with.
 */
static GVariant *
section_versions(
	LfSaveGame *self,
	GVariant   *sections
){
	GVariantBuilder builder;
	GVariantIter iter;
	const gchar *name;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{su}"));
	for (i = 0; i < SECTION_SECTIONS; i++)
		g_variant_builder_add(&builder, "{su}", lf_save_file_sections[i],
		                      (guint32)lf_save_migrations_builtin_version(lf_save_file_sections[i]));
	g_variant_iter_init(&iter, sections);
	while (g_variant_iter_next(&iter, "{&s*}", &name, NULL)) {
		Section *section;
		guint version;

		section = (Section *)g_hash_table_lookup(self->sections, name);
		if (section != NULL)
			version = section->version;
		else if (self->carried != NULL)
			version = lrg_save_document_get_section_version(self->carried, name);
		else
			version = 0;
		g_variant_builder_add(&builder, "{su}", name, (guint32)version);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * collect_states:
 * The game as a save holds it.  @hook_fields (nullable) are the fields
 * the save hook's handlers added.
 */
static gboolean
collect_states(
	LfSaveGame   *self,
	const gchar  *slot,
	LfSaveKind    kind,
	const gchar  *description,
	GVariant     *hook_fields,
	States       *out,
	GError      **error
){
	g_autofree gchar *key = NULL;
	LfEntityManager *entities;
	LfLootSystem *loot;
	LfWorld *world;
	GVariantDict time;

	world = lf_session_get_world(self->session);
	entities = lf_session_get_entities(self->session);
	loot = lf_session_get_loot(self->session);
	key = lf_world_get_space_key(world);

	out->state[SECTION_HEADER] = collect_header(self, slot, kind, description);
	out->state[SECTION_SESSION] = collect_session(self);

	g_variant_dict_init(&time, NULL);
	g_variant_dict_insert(&time, "seconds", "t",
	                      (guint64)lf_world_time_to_seconds(lf_session_get_world_time(self->session)));
	out->state[SECTION_TIME] = g_variant_ref_sink(g_variant_dict_end(&time));

	out->state[SECTION_WORLD] = lf_world_save_state(world);
	out->state[SECTION_PLAYER] = collect_player(self, error);
	if (out->state[SECTION_PLAYER] == NULL)
		return FALSE;

	out->state[SECTION_ENTITIES] = entities != NULL ?
		dict_or_empty(lf_entity_manager_save_state(entities), "the entity manager", error) :
		empty_dict();
	if (out->state[SECTION_ENTITIES] == NULL)
		return FALSE;
	out->state[SECTION_LOOT] = loot != NULL ?
		dict_or_empty(lf_loot_system_save_state(loot), "the loot system", error) : empty_dict();
	if (out->state[SECTION_LOOT] == NULL)
		return FALSE;
	out->state[SECTION_ACTIONS] =
		lf_action_system_save_state(lf_session_get_action_system(self->session), key);

	out->state[SECTION_HOOKS] = hook_fields != NULL ? g_variant_ref(hook_fields) : empty_dict();
	out->state[SECTION_SECTIONS] = collect_mod_sections(self, error);
	if (out->state[SECTION_SECTIONS] == NULL)
		return FALSE;

	/* --- the versions every section was written at (format 2) --- */
	{
		g_autoptr(GVariant) versions = NULL;

		versions = section_versions(self, out->state[SECTION_SECTIONS]);
		lf_save_file_set_versions(out, LF_SAVE_FORMAT_VERSION, versions);
	}
	return TRUE;
}

/* --- restoring --- */

/*
 * check_states:
 * Phase 1 beyond the GVariant types the sections checked and the
 * conversion (which refused newer versions): the world's space and
 * location, which the world transition would otherwise only discover
 * after the reset.
 */
static gboolean
check_states(
	LfSaveGame  *self,
	States      *states,
	GError     **error
){
	GVariant *world;
	const gchar *nick;
	gint space;
	gint32 map_x;
	gint32 map_y;
	guint region;
	guint location;

	world = states->state[SECTION_WORLD];
	if (!g_variant_lookup(world, "space", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_SPACE, nick, &space) || space == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the save's world has no space to enter");
		return FALSE;
	}
	if (!g_variant_lookup(world, "map-x", "i", &map_x) ||
	    !g_variant_lookup(world, "map-y", "i", &map_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the save's world has no map pixel");
		return FALSE;
	}
	if (space != LF_SPACE_EXTERIOR &&
	    !lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(lf_session_get_world(self->session)),
	                                             map_x, map_y, &region, &location, error)) {
		g_prefix_error(error, "the save's location: ");
		return FALSE;
	}
	return TRUE;
}

/*
 * restore_player:
 * A new LfPlayer from the saved entity state becomes the session's
 * player (the subsystems follow); then the feet and the look.  Outside,
 * the feet come from the saved map pixel offset in the new frame.
 */
static gboolean
restore_player(
	LfSaveGame  *self,
	GVariant    *state,
	GVariant    *session_state,
	GError     **error
){
	g_autoptr(GVariant) entity = NULL;
	LfWorld *world;
	gfloat feet[3];
	gdouble yaw;
	gdouble pitch;
	gfloat look_yaw;
	gfloat look_pitch;
	gint32 x;
	gint32 y;
	gfloat offset[3];

	world = lf_session_get_world(self->session);

	/* --- the entity --- */
	entity = g_variant_lookup_value(state, "entity", G_VARIANT_TYPE_VARDICT);
	if (entity != NULL && g_variant_n_children(entity) > 0) {
		g_autoptr(LfPlayer) player = NULL;
		GError *local;

		player = lf_player_new(NULL, NULL);
		local = NULL;
		if (lf_entity_restore_state(LF_ENTITY(player), entity,
		                            lf_session_get_item_templates(self->session), &local)) {
			const gchar *career_name;
			GPtrArray *classes;

			/*
			 * The career is not part of an entity's state: the save
			 * keeps its name and the class files give it back (a
			 * class missing from this install leaves none).
			 */
			classes = lf_session_get_classes(self->session);
			if (classes != NULL && g_variant_lookup(entity, "career", "&s", &career_name)) {
				gint index;

				index = lf_class_file_find_class(classes, career_name);
				if (index >= 0)
					lf_entity_set_career(LF_ENTITY(player),
					                     (LfCareer *)g_ptr_array_index(classes, (guint)index));
				else
					g_debug("save game: the saved class \"%s\" is not in this install",
					        career_name);
			}
			lf_session_set_player(self->session, player);
		} else if (!tolerate(error, local, "the player")) {
			return FALSE;
		}
	}

	/* --- where --- */
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL &&
	    g_variant_lookup(state, "feet-map-x", "i", &x) &&
	    g_variant_lookup(state, "feet-map-y", "i", &y) &&
	    lookup_floats(state, "feet-offset", offset, 3)) {
		gfloat origin[3];

		lf_streaming_plan_get_map_pixel_origin(
			lf_overworld_get_streaming_plan(lf_world_get_overworld(world)), x, y, origin);
		feet[0] = origin[0] + offset[0];
		feet[1] = origin[1] + offset[1];
		feet[2] = origin[2] + offset[2];
		lf_session_teleport_player(self->session, feet);
	} else if (lookup_floats(state, "feet", feet, 3)) {
		lf_session_teleport_player(self->session, feet);
	}
	if (lf_session_get_player(self->session) != NULL) {
		lf_session_get_player_position(self->session, feet);
		lf_entity_set_position(LF_ENTITY(lf_session_get_player(self->session)), feet);
	}

	/* --- the look --- */
	lf_session_get_player_look(self->session, &look_yaw, &look_pitch);
	if (g_variant_lookup(session_state, "yaw", "d", &yaw) && isfinite(yaw))
		look_yaw = (gfloat)yaw;
	if (g_variant_lookup(session_state, "pitch", "d", &pitch) && isfinite(pitch))
		look_pitch = (gfloat)pitch;
	lf_session_set_player_look(self->session, look_yaw, look_pitch);
	if (lf_session_get_player(self->session) != NULL)
		lf_entity_set_yaw(LF_ENTITY(lf_session_get_player(self->session)), look_yaw);
	return TRUE;
}

/*
 * restore_session:
 * The random state, the quest queue and the character record.
 */
static gboolean
restore_session(
	LfSaveGame  *self,
	GVariant    *state,
	GError     **error
){
	g_autoptr(GVariant) random_state = NULL;
	g_autofree const gchar **quests = NULL;
	const gchar *name;
	const gchar *class_name;
	LfRandom *random;
	guint i;

	random = lf_session_get_random(self->session);
	random_state = g_variant_lookup_value(state, "random", G_VARIANT_TYPE_VARIANT);
	if (random != NULL && random_state != NULL) {
		g_autoptr(GVariant) inner = NULL;
		GError *local;

		inner = g_variant_get_variant(random_state);
		local = NULL;
		if (!lf_random_set_state(random, inner, &local) &&
		    !tolerate(error, local, "the random state"))
			return FALSE;
	}

	if (g_variant_lookup(state, "quests", "^a&s", &quests)) {
		lf_session_clear_pending_quests(self->session);
		for (i = 0; quests[i] != NULL; i++)
			lf_session_add_pending_quest(self->session, quests[i]);
	}

	if (!g_variant_lookup(state, "player-name", "&s", &name))
		name = NULL;
	if (!g_variant_lookup(state, "player-class", "&s", &class_name))
		class_name = NULL;
	if (name != NULL && class_name != NULL)
		lf_session_set_player_character(self->session, name, class_name);
	return TRUE;
}

/*
 * restore_mod_sections:
 * The registered sections a save has, in name order.  While rolling a
 * failed load back (@best_effort) a section that refuses its own
 * earlier state is only logged: the rest of the game matters more.
 */
static gboolean
restore_mod_sections(
	LfSaveGame  *self,
	GVariant    *state,
	gboolean     best_effort,
	GError     **error
){
	g_autoptr(GList) names = NULL;
	GList *l;

	names = g_list_sort(g_hash_table_get_keys(self->sections), (GCompareFunc)g_strcmp0);
	for (l = names; l != NULL; l = l->next) {
		g_autoptr(GVariant) value = NULL;
		Section *section;
		GError *local;

		value = g_variant_lookup_value(state, (const gchar *)l->data, NULL);
		if (value == NULL)
			continue;
		section = (Section *)g_hash_table_lookup(self->sections, l->data);
		local = NULL;
		if (!section->load_func(value, section->user_data, &local)) {
			if (local == NULL)
				g_set_error(&local, LF_ERROR, LF_ERROR_FAILED, "the section refused its state");
			if (best_effort) {
				g_debug("save: section \"%s\" not rolled back: %s", (const gchar *)l->data,
				        local->message);
				g_error_free(local);
				continue;
			}
			g_propagate_prefixed_error(error, local, "save section \"%s\": ",
			                           (const gchar *)l->data);
			return FALSE;
		}
	}
	return TRUE;
}

/*
 * apply_states:
 * Phase 2, in order: reset (entities, loot, the action system's
 * remembered spaces), time (before the world: dungeon textures follow
 * the season), world (its transition hooks fire; no autosave), entities,
 * loot, actions, the player entity with its feet and look, the session
 * state, then the registered sections.  Sections whose subsystem wrote
 * an empty dictionary leave that
 * subsystem as the transition made it.  @rollback marks the restore of
 * the snapshot after a failed load (see restore_mod_sections()).
 */
static gboolean
apply_states(
	LfSaveGame  *self,
	States      *states,
	gboolean     rollback,
	GError     **error
){
	g_autoptr(GVariant) none = NULL;
	g_autofree gchar *key = NULL;
	LfEntityManager *entities;
	LfLootSystem *loot;
	LfActionSystem *actions;
	LfWorld *world;
	guint64 seconds;
	gboolean layout_changed;
	GError *local;

	world = lf_session_get_world(self->session);
	entities = lf_session_get_entities(self->session);
	loot = lf_session_get_loot(self->session);
	actions = lf_session_get_action_system(self->session);

	/* --- reset --- */
	if (entities != NULL)
		lf_entity_manager_clear(entities);
	if (loot != NULL)
		lf_loot_system_clear(loot);
	none = empty_dict();
	key = lf_world_get_space_key(world);
	if (!lf_action_system_restore_state(actions, none, key, error))
		return FALSE;
	g_clear_pointer(&key, g_free);

	/* --- time, then the space --- */
	if (g_variant_lookup(states->state[SECTION_TIME], "seconds", "t", &seconds))
		lf_world_time_from_seconds(lf_session_get_world_time(self->session), seconds);
	if (!lf_world_restore_state(world, states->state[SECTION_WORLD], error))
		return FALSE;
	layout_changed = lf_world_take_dungeon_layout_changed(world);
	key = lf_world_get_space_key(world);

	/* --- the space's records --- */
	local = NULL;
	if (entities != NULL && g_variant_n_children(states->state[SECTION_ENTITIES]) > 0 &&
	    !lf_entity_manager_restore_state(entities, states->state[SECTION_ENTITIES],
	                                     lf_session_get_item_templates(self->session), &local) &&
	    !tolerate(error, local, "the entities"))
		return FALSE;
	local = NULL;
	if (loot != NULL && g_variant_n_children(states->state[SECTION_LOOT]) > 0 &&
	    !lf_loot_system_restore_state(loot, states->state[SECTION_LOOT], &local) &&
	    !tolerate(error, local, "the loot"))
		return FALSE;
	if (!lf_action_system_restore_state(actions, states->state[SECTION_ACTIONS], key, error))
		return FALSE;

	/* --- the player, the session, the mods --- */
	if (!restore_player(self, states->state[SECTION_PLAYER], states->state[SECTION_SESSION], error))
		return FALSE;
	/* the dungeon's layout changed with the smaller-dungeons setting
	 * since the save: the saved position may be in rock, so the player
	 * starts at the start marker (DFU SerializablePlayer) */
	if (layout_changed) {
		LfArrivalPoint arrival;

		if (lf_world_get_arrival(world, &arrival)) {
			lf_session_teleport_player(self->session, arrival.position);
			if (lf_session_get_player(self->session) != NULL)
				lf_entity_set_position(LF_ENTITY(lf_session_get_player(self->session)),
				                       arrival.position);
		}
		lf_session_post_message(self->session,
		                        "This dungeon's layout changed with the smaller dungeons setting; "
		                        "you are back at its entrance.");
	}
	if (!restore_session(self, states->state[SECTION_SESSION], error))
		return FALSE;
	return restore_mod_sections(self, states->state[SECTION_SECTIONS], rollback, error);
}

/*
 * carried_from:
 * The sections of @document that are neither built-in nor registered
 * now, with their versions (NULL when there are none).
 */
static LrgSaveDocument *
carried_from(
	LfSaveGame      *self,
	LrgSaveDocument *document
){
	g_autoptr(LrgSaveDocument) carried = NULL;
	g_auto(GStrv) names = NULL;
	guint i;

	names = lrg_save_document_get_section_names(document);
	for (i = 0; names[i] != NULL; i++) {
		if (lf_save_file_is_builtin(names[i]) || g_hash_table_contains(self->sections, names[i]))
			continue;
		if (carried == NULL)
			carried = lrg_save_document_new(LF_SAVE_FORMAT_VERSION);
		lrg_save_document_set_section(carried, names[i],
		                              lrg_save_document_get_section(document, names[i]),
		                              lrg_save_document_get_section_version(document, names[i]));
	}
	return (LrgSaveDocument *)g_steal_pointer(&carried);
}

/*
 * read_file:
 * Phase 1: the file's YAML and every built-in section parsed, the whole
 * save converted to the current versions (U8.1) and handed back as
 * states in @out; @carried (out) receives its sections nobody
 * registered.  Nothing in the game changes.
 */
static gboolean
read_file(
	LfSaveGame       *self,
	const gchar      *path,
	States           *out,
	LrgSaveDocument **carried,
	GError          **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	States raw;
	guint from;
	guint i;

	memset(&raw, 0, sizeof(raw));
	if (!lf_save_file_read(path, &raw, error))
		return FALSE;
	document = lf_save_file_to_document(&raw, error);
	states_clear(&raw);
	if (document == NULL) {
		g_prefix_error(error, "%s: ", path);
		return FALSE;
	}

	/* --- the conversion: document steps, then section steps --- */
	from = lrg_save_document_get_format_version(document);
	if (!lf_save_file_convert(self->migrator, document, &applied, error) ||
	    !lf_save_file_from_document(document, out, error)) {
		g_prefix_error(error, "%s: ", path);
		return FALSE;
	}
	if (applied->len > 0) {
		g_message("save: converted %s from format %u in %u step%s", path, from, applied->len,
		          applied->len == 1 ? "" : "s");
		for (i = 0; i < applied->len; i++) {
			g_autofree gchar *step = NULL;

			step = lrg_save_migration_to_string((LrgSaveMigration *)g_ptr_array_index(applied, i));
			g_debug("save:   %s", step);
		}
	}
	*carried = carried_from(self, document);
	return TRUE;
}

/* --- slot information --- */

/* newest first; equal times by slot name */
static gint
compare_slots(
	gconstpointer a,
	gconstpointer b
){
	const LfSaveSlotInfo *x;
	const LfSaveSlotInfo *y;

	x = *(const LfSaveSlotInfo * const *)a;
	y = *(const LfSaveSlotInfo * const *)b;
	if (x->real_time != y->real_time)
		return x->real_time > y->real_time ? -1 : 1;
	return g_strcmp0(x->slot, y->slot);
}

/* --- autosave on transitions --- */

/*
 * on_space_changed:
 * Connected after every other handler of LfWorld::space-changed (the
 * session has placed the player, the entity manager and loot system
 * have filled the space).  A transition out of no space (a new game)
 * and the transitions of a load are not the player's.
 */
static void
on_space_changed(
	LfWorld  *world,
	LfSpace   space,
	LfSpace   previous,
	gpointer  user_data
){
	LfSaveGame *self;
	g_autoptr(GError) error = NULL;
	gboolean enabled;

	(void)world;
	(void)space;
	self = LF_SAVE_GAME(user_data);
	if (self->loading || self->session == NULL || previous == LF_SPACE_NONE ||
	    lf_session_is_player_dead(self->session))
		return;
	g_object_get(lf_session_get_config(self->session),
	             "saves-autosave-on-transition", &enabled, NULL);
	if (!enabled)
		return;
	if (!lf_save_game_autosave(self, &error))
		g_warning("autosave failed: %s", error->message);
}

/* a new game has no unregistered sections to carry */
static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSaveGame *self;

	(void)event;
	self = LF_SAVE_GAME(user_data);
	g_clear_pointer(&self->carried, lrg_save_document_unref);
	return FALSE;
}

/* saves.dir changed: follow it unless a directory was set explicitly */
static void
on_saves_dir_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfSaveGame *self;

	(void)config;
	(void)pspec;
	self = LF_SAVE_GAME(user_data);
	if (!self->explicit_directory)
		lf_save_game_set_directory(self, NULL);
}

/* --- API --- */

/*
 * lf_save_game_new:
 * Reads saves.dir (and follows it), connects the autosave after every
 * other space-changed handler and the new-game handler that forgets
 * the carried sections.
 */
LfSaveGame *
lf_save_game_new(LfSession *session)
{
	LfSaveGame *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfSaveGame *)g_object_new(LF_TYPE_SAVE_GAME, NULL);
	g_set_weak_pointer(&self->session, session);
	lf_save_game_set_directory(self, NULL);
	if (lf_session_get_config(session) != NULL)
		g_signal_connect_object(lf_session_get_config(session), "notify::saves-dir",
		                        G_CALLBACK(on_saves_dir_changed), self, (GConnectFlags)0);
	if (lf_session_get_world(session) != NULL)
		g_signal_connect_object(lf_session_get_world(session), "space-changed",
		                        G_CALLBACK(on_space_changed), self, G_CONNECT_AFTER);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->new_game_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, "save-game",
		                                             on_new_game, self, NULL,
		                                             LF_HOOK_PRIORITY_DEFAULT);
	}
	return self;
}

gchar *
lf_save_game_default_directory(void)
{
	/* the active profile's saves (U8.6; the default profile's are the
	 * historic $XDG_DATA_HOME/librefall/saves) */
	return lf_profile_get_saves_dir(lf_profile_get_active());
}

const gchar *
lf_save_game_get_directory(LfSaveGame *self)
{
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);

	return self->directory;
}

/* NULL reads saves.dir, whose NULL is the XDG default */
void
lf_save_game_set_directory(
	LfSaveGame  *self,
	const gchar *directory
){
	g_autofree gchar *configured = NULL;

	g_return_if_fail(LF_IS_SAVE_GAME(self));

	g_free(self->directory);
	self->explicit_directory = directory != NULL;
	/* a leading ~/ is the home directory; the stored option stays as written */
	if (directory != NULL) {
		self->directory = lf_fs_expand_user_path(directory);
		return;
	}
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), "saves-dir", &configured, NULL);
	self->directory = configured != NULL ? lf_fs_expand_user_path(configured)
	                                     : lf_save_game_default_directory();
}

/* the rule is the contract's: main.c validates --load with it */
gboolean
lf_save_game_is_valid_slot_name(const gchar *slot)
{
	const gchar *c;
	gsize length;

	if (slot == NULL)
		return FALSE;
	length = strlen(slot);
	if (length == 0 || length > 64)
		return FALSE;
	for (c = slot; *c != '\0'; c++) {
		if (!g_ascii_isalnum(*c) && *c != '-' && *c != '_')
			return FALSE;
	}
	return TRUE;
}

/* letters, digits and '-' (the YAML key of a section) */
static gboolean
is_valid_section_name(const gchar *name)
{
	const gchar *c;

	if (name == NULL || *name == '\0')
		return FALSE;
	for (c = name; *c != '\0'; c++) {
		if (!g_ascii_isalnum(*c) && *c != '-')
			return FALSE;
	}
	return TRUE;
}

/*
 * lf_save_game_register_section:
 * A built-in subsystem's section must declare the version of
 * lf-save-migrations-private.h (the migrator already knows it); a mod's
 * version is declared to the migrator here.
 */
gboolean
lf_save_game_register_section(
	LfSaveGame        *self,
	const gchar       *name,
	guint              version,
	LfSaveSectionSave  save_func,
	LfSaveSectionLoad  load_func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	Section *section;
	guint builtin;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(save_func != NULL && load_func != NULL, FALSE);

	if (!is_valid_section_name(name) || version == 0 || lf_save_file_is_builtin(name) ||
	    g_hash_table_contains(self->sections, name))
		return FALSE;
	builtin = lf_save_migrations_builtin_version(name);
	if (builtin != 0 && builtin != version) {
		g_warning("save: section \"%s\" registered at version %u, but its built-in version is %u",
		          name, version, builtin);
		return FALSE;
	}
	if (builtin == 0)
		lrg_save_migrator_set_section_version(self->migrator, name, version);
	section = g_new0(Section, 1);
	section->version = version;
	section->save_func = save_func;
	section->load_func = load_func;
	section->user_data = user_data;
	section->destroy = destroy;
	g_hash_table_insert(self->sections, g_strdup(name), section);
	return TRUE;
}

/* a mod's section takes its version and steps along; a built-in one keeps them */
gboolean
lf_save_game_unregister_section(
	LfSaveGame  *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	if (!g_hash_table_remove(self->sections, name))
		return FALSE;
	if (lf_save_migrations_builtin_version(name) == 0)
		lrg_save_migrator_forget_section(self->migrator, name);
	return TRUE;
}

gboolean
lf_save_game_register_step(
	LfSaveGame         *self,
	const gchar        *section,
	guint               from_version,
	const gchar        *description,
	LfSaveSectionStep   func,
	gpointer            user_data,
	GDestroyNotify      destroy,
	GError            **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(section != NULL, FALSE);
	g_return_val_if_fail(func != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- refusals; @user_data is ours to free from here --- */
	if (!is_valid_section_name(section) || from_version == 0 || from_version == G_MAXUINT ||
	    lf_save_file_is_builtin(section) || lf_save_migrations_builtin_version(section) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "cannot add a conversion step for section \"%s\" from version %u: %s",
		            section, from_version,
		            is_valid_section_name(section) && from_version > 0 && from_version < G_MAXUINT ?
		            "built-in sections convert with librefall's own steps" :
		            "not a section name or version");
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}

	/* --- the step; its signature is LrgSaveSectionStepFunc's --- */
	{
		g_autoptr(GError) local = NULL;

		if (!lrg_save_migrator_add_section_step(self->migrator, section, from_version,
		                                        description, (LrgSaveSectionStepFunc)func,
		                                        user_data, destroy, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s", local->message);
			return FALSE;
		}
	}
	return TRUE;
}

guint
lf_save_game_get_section_version(
	LfSaveGame  *self,
	const gchar *name
){
	Section *section;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), 0);
	g_return_val_if_fail(name != NULL, 0);

	section = (Section *)g_hash_table_lookup(self->sections, name);
	if (section != NULL)
		return section->version;
	return lf_save_migrations_builtin_version(name);
}

gpointer
lf_save_game_get_migrator(LfSaveGame *self)
{
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);
	return self->migrator;
}

gchar **
lf_save_game_get_section_names(LfSaveGame *self)
{
	g_autoptr(GList) names = NULL;
	GPtrArray *out;
	GList *l;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);

	names = g_list_sort(g_hash_table_get_keys(self->sections), (GCompareFunc)g_strcmp0);
	out = g_ptr_array_new();
	for (l = names; l != NULL; l = l->next)
		g_ptr_array_add(out, g_strdup((const gchar *)l->data));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

guint
lf_save_game_get_builtin_version(const gchar *name)
{
	g_return_val_if_fail(name != NULL, 0);

	return lf_save_migrations_builtin_version(name);
}

gboolean
lf_save_game_is_loading(LfSaveGame *self)
{
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);

	return self->loading;
}

/*
 * save_hook_fields:
 * Emits LF_HOOK_SAVE and returns the fields its handlers added (the
 * save's own fields removed).
 */
static GVariant *
save_hook_fields(
	LfSaveGame  *self,
	const gchar *slot,
	LfSaveKind   kind
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GVariant) all = NULL;
	GVariantBuilder builder;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	event = lf_hook_event_new(LF_HOOK_SAVE);
	lf_hook_event_set_string(event, "slot", slot);
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)kind));
	lf_hook_bus_emit(lf_session_get_hooks(self->session), event);

	all = lf_hook_event_to_variant(event);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_iter_init(&iter, all);
	while (g_variant_iter_loop(&iter, "{&sv}", &key, &value)) {
		if (!g_strv_contains(reserved_hook_fields, key))
			g_variant_builder_add(&builder, "{sv}", key, value);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_save_game_save:
 * Checks, the save hook, every state collected before anything is
 * written (LrgSaveManager aborts on a failing saveable), then the
 * backup of a file an older release wrote (U8.1), the file, written
 * atomically (g_file_set_contents: temporary file and rename), and the
 * notifications.
 */
gboolean
lf_save_game_save(
	LfSaveGame   *self,
	const gchar  *slot,
	LfSaveKind    kind,
	const gchar  *description,
	GError      **error
){
	g_autoptr(GVariant) hook_fields = NULL;
	g_autoptr(LfHookEvent) written = NULL;
	g_autofree gchar *path = NULL;
	States states;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- checks --- */
	if (!check_slot_name(slot, error))
		return FALSE;
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the session is gone");
		return FALSE;
	}
	if (self->loading) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "cannot save while a save is loading");
		return FALSE;
	}
	if (lf_world_get_space(lf_session_get_world(self->session)) == LF_SPACE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no game is running (no space loaded)");
		return FALSE;
	}
	if (lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the dead cannot save");
		return FALSE;
	}
	if (description == NULL)
		description = slot;

	/* --- the hook, then every state --- */
	hook_fields = save_hook_fields(self, slot, kind);
	memset(&states, 0, sizeof(states));
	if (!collect_states(self, slot, kind, description, hook_fields, &states, error)) {
		states_clear(&states);
		return FALSE;
	}

	/* --- the file: an older release's save is kept once beside it --- */
	path = slot_path(self->directory, slot);
	ok = lf_save_file_backup(path, self->migrator, NULL, error) &&
	     lf_save_file_write(self->directory, slot, description, &states, error);
	states_clear(&states);
	if (!ok)
		return FALSE;

	/* --- notifications --- */
	written = lf_hook_event_new(LF_HOOK_SAVE_SLOT_WRITTEN);
	lf_hook_event_set_string(written, "slot", slot);
	lf_hook_event_set_string(written, "kind", lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)kind));
	lf_hook_event_set_string(written, "path", path);
	lf_hook_event_set_string(written, "description", description);
	lf_hook_bus_emit(lf_session_get_hooks(self->session), written);
	g_signal_emit(self, signals[SIGNAL_SAVED], 0, slot);
	g_debug("save: wrote %s (%s)", path, lf_enum_to_nick(LF_TYPE_SAVE_KIND, (gint)kind));
	return TRUE;
}

/* LF_HOOK_LOAD: the slot, its kind and the fields save handlers stored */
static void
emit_load_hook(
	LfSaveGame *self,
	const gchar *slot,
	States      *states
){
	g_autoptr(LfHookEvent) event = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	const gchar *kind;

	event = lf_hook_event_new(LF_HOOK_LOAD);
	g_variant_iter_init(&iter, states->state[SECTION_HOOKS]);
	while (g_variant_iter_loop(&iter, "{&sv}", &key, &value)) {
		if (g_strv_contains(reserved_hook_fields, key))
			continue;
		if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			lf_hook_event_set_string(event, key, g_variant_get_string(value, NULL));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			lf_hook_event_set_int(event, key, g_variant_get_int64(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
			lf_hook_event_set_double(event, key, g_variant_get_double(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
			lf_hook_event_set_boolean(event, key, g_variant_get_boolean(value));
	}
	lf_hook_event_set_string(event, "slot", slot);
	if (!g_variant_lookup(states->state[SECTION_HEADER], "kind", "&s", &kind))
		kind = lf_enum_to_nick(LF_TYPE_SAVE_KIND, LF_SAVE_KIND_MANUAL);
	lf_hook_event_set_string(event, "kind", kind);
	lf_hook_bus_emit(lf_session_get_hooks(self->session), event);
}

/*
 * lf_save_game_load:
 * Phase 1 (read_file with the conversion, check_states) changes nothing.  Phase 2 runs with
 * the loading flag set (no autosave), after a snapshot of the running
 * game; a failure restores the snapshot.
 */
gboolean
lf_save_game_load(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(LrgSaveDocument) carried = NULL;
	States states;
	States snapshot;
	gboolean have_snapshot;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!check_slot_name(slot, error))
		return FALSE;
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the session is gone");
		return FALSE;
	}
	if (self->loading) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a save is already loading");
		return FALSE;
	}

	/* --- phase 1: read and check --- */
	path = slot_path(self->directory, slot);
	memset(&states, 0, sizeof(states));
	if (!read_file(self, path, &states, &carried, error) || !check_states(self, &states, error)) {
		states_clear(&states);
		return FALSE;
	}

	/* --- the running game, to fall back on --- */
	memset(&snapshot, 0, sizeof(snapshot));
	have_snapshot = FALSE;
	if (lf_world_get_space(lf_session_get_world(self->session)) != LF_SPACE_NONE) {
		g_autoptr(GError) snapshot_error = NULL;

		have_snapshot = collect_states(self, "snapshot", LF_SAVE_KIND_MANUAL, NULL, NULL,
		                               &snapshot, &snapshot_error);
		if (!have_snapshot)
			g_debug("save: no snapshot to fall back on: %s", snapshot_error->message);
	}

	/* --- phase 2: restore --- */
	self->loading = TRUE;
	ok = apply_states(self, &states, FALSE, error);
	if (!ok && have_snapshot) {
		g_autoptr(GError) rollback_error = NULL;

		if (!apply_states(self, &snapshot, TRUE, &rollback_error))
			g_warning("save: restoring the game after a failed load of %s failed too: %s",
			          slot, rollback_error->message);
	}
	self->loading = FALSE;
	states_clear(&snapshot);

	if (ok) {
		/* the loaded game's unregistered sections replace the last ones */
		g_clear_pointer(&self->carried, lrg_save_document_unref);
		self->carried = (LrgSaveDocument *)g_steal_pointer(&carried);
		emit_load_hook(self, slot, &states);
		g_signal_emit(self, signals[SIGNAL_LOADED], 0, slot);
		g_debug("save: loaded %s", path);
	}
	states_clear(&states);
	return ok;
}

gboolean
lf_save_game_quicksave(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return lf_save_game_save(self, LF_SAVE_QUICK_SLOT, LF_SAVE_KIND_QUICK, "Quicksave", error);
}

gboolean
lf_save_game_quickload(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return lf_save_game_load(self, LF_SAVE_QUICK_SLOT, error);
}

/* saves.autosave off: nothing to do, which is success */
gboolean
lf_save_game_autosave(
	LfSaveGame  *self,
	GError     **error
){
	gboolean enabled;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the session is gone");
		return FALSE;
	}
	g_object_get(lf_session_get_config(self->session), "saves-autosave", &enabled, NULL);
	if (!enabled)
		return TRUE;
	return lf_save_game_save(self, LF_SAVE_AUTO_SLOT, LF_SAVE_KIND_AUTO, "Autosave", error);
}

GPtrArray *
lf_save_game_list_slots(
	LfSaveGame  *self,
	GError     **error
){
	g_return_val_if_fail(LF_IS_SAVE_GAME(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	return lf_save_game_list_directory(self->directory, error);
}

/*
 * lf_save_game_list_directory:
 * Every <slot>.yaml whose stem is a slot name and whose header reads;
 * other files are left alone, unreadable saves are skipped with a
 * warning.
 */
GPtrArray *
lf_save_game_list_directory(
	const gchar  *directory,
	GError      **error
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GError) local = NULL;
	GPtrArray *slots;
	const gchar *name;

	g_return_val_if_fail(directory != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	slots = g_ptr_array_new_with_free_func((GDestroyNotify)lf_save_slot_info_free);
	if (!g_file_test(directory, G_FILE_TEST_EXISTS))
		return slots;
	dir = g_dir_open(directory, 0, &local);
	if (dir == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
		g_ptr_array_unref(slots);
		return NULL;
	}

	while ((name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *stem = NULL;
		g_autofree gchar *path = NULL;
		g_autoptr(GError) read_error = NULL;
		LfSaveSlotInfo *info;

		if (!g_str_has_suffix(name, LF_SAVE_FILE_SUFFIX))
			continue;
		stem = g_strndup(name, strlen(name) - strlen(LF_SAVE_FILE_SUFFIX));
		if (!lf_save_game_is_valid_slot_name(stem))
			continue;
		path = g_build_filename(directory, name, NULL);
		if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
			continue;
		info = lf_save_file_read_info(path, NULL, &read_error);
		if (info == NULL) {
			g_warning("save: skipping %s: %s", path, read_error->message);
			continue;
		}
		/* the file name is the slot (a renamed file loads under its new name) */
		g_free(info->slot);
		info->slot = g_steal_pointer(&stem);
		g_ptr_array_add(slots, info);
	}
	g_ptr_array_sort(slots, compare_slots);
	return slots;
}

gboolean
lf_save_game_slot_exists(
	LfSaveGame  *self,
	const gchar *slot
){
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);

	if (!lf_save_game_is_valid_slot_name(slot))
		return FALSE;
	path = slot_path(self->directory, slot);
	return g_file_test(path, G_FILE_TEST_IS_REGULAR);
}

/* removes <slot>.yaml and its screenshot <slot>.png when there is one */
gboolean
lf_save_game_delete_slot(
	LfSaveGame   *self,
	const gchar  *slot,
	GError      **error
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *shot_name = NULL;
	g_autofree gchar *shot = NULL;

	g_return_val_if_fail(LF_IS_SAVE_GAME(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!check_slot_name(slot, error))
		return FALSE;
	path = slot_path(self->directory, slot);
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no save slot \"%s\" in %s", slot,
		            self->directory);
		return FALSE;
	}
	if (g_remove(path) != 0) {
		gint saved_errno;

		saved_errno = errno;
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot delete %s: %s", path,
		            g_strerror(saved_errno));
		return FALSE;
	}
	shot_name = g_strconcat(slot, SCREENSHOT_SUFFIX, NULL);
	shot = g_build_filename(self->directory, shot_name, NULL);
	if (g_file_test(shot, G_FILE_TEST_IS_REGULAR) && g_remove(shot) != 0)
		g_debug("save: could not delete the screenshot %s", shot);
	return TRUE;
}
