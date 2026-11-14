/*
 * lf-quest-session-world.c - the quest world on an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every LfQuestWorld member maps onto a session service:
 *
 *   - places bind to real sites (Daggerfall Unity's Place: local and
 *     remote buildings by type, remote dungeons by type, exteriors by
 *     location type, fixed places by location id; lf-quest-sites.c);
 *   - persons bind to people (Person: the questor clicked, individual
 *     NPCs of FACTION.TXT, career, faction-type and social-group people
 *     with NAMEGEN names and a home building) and stand as #LfNpc in the
 *     building the quest put them in (QuestResourceBehaviour);
 *   - quest items are real LfItems: in the player's inventory, or in a
 *     loot container at an item marker of the site they were placed at;
 *   - foes spawn through the #LfEntityManager at the site's spawn
 *     markers (or next to the player), their deaths and injuries come
 *     back through the hook bus;
 *   - reputation goes to the #LfFactionTable, legal reputation to the
 *     #LfCrimeSystem, topics and rumours to the #LfTalkManager, map
 *     reveals to #LfTravel and the #LfBuildingDirectory, teleports to
 *     #LfWorld, macros to #LfMacros, crimes and guards to the crime
 *     system and the #LfNpcManager;
 *   - what no subsystem performs yet (escort faces, videos and songs,
 *     diseases, foe AI orders) is the "request" signal (the
 *     %LF_HOOK_QUEST_REQUEST hook).
 *
 * The run-time state the machine does not save (placements, persons,
 * spawned foes, quest item ids, the notebook, offered quests' factions)
 * is the save section "quest-world".  Ports Daggerfall Unity's
 * Questing/Place.cs, Person.cs, Item.cs placement,
 * Components/QuestResourceBehaviour.cs and PlayerNotebook (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  Clicks on people and
 * quest offers are in lf-quest-session-world-town.c.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "quest/special/lf-main-quest-private.h"
#include "quest/lf-quest-session-world.h"
#include "quest/lf-quest-session-world-private.h"
#include "quest/lf-quest-machine-private.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* M24: a quest foe's spawn (spawn_point()): this far from the player,
 * short of a wall by SPAWN_WALL_GAP, at least SPAWN_MIN out */
#define SPAWN_DISTANCE (5.0f)
#define SPAWN_WALL_GAP (0.8f)
#define SPAWN_MIN      (1.5f)

#define HOOK_OWNER "quest-session-world"

/* mixed into the session seed for the world's own stream ("QUEST") */
#define RANDOM_STREAM (G_GUINT64_CONSTANT(0x5155455354))

/* RemoteTownSite: random draws before houses fall back, and before giving up */
#define REMOTE_FALLBACK_ATTEMPTS (250)
#define REMOTE_MAX_ATTEMPTS      (500)

/* how far below a marker the floor may be (engine units) */
#define MARKER_GROUND_DROP (4.0f)

/* inside buildings the floor probe starts this far below a marker (grounded()) */
#define MARKER_UNDER_CEILING (0.5f)

/* the Thieves Guild and the Dark Brotherhood never host random quests */
#define FACTION_THIEVES_GUILD     (42)
#define FACTION_DARK_BROTHERHOOD  (108)

/* GetCareerFactionID's targets */
#define FACTION_MAGES_GUILD     (40)
#define FACTION_NOBLES          (242)
#define FACTION_GENERIC_TEMPLE  (450)
#define FACTION_MERCHANTS       (510)
#define FACTION_PROSTITUTES     (512)

enum {
	SIGNAL_SHOW_MESSAGE,
	SIGNAL_SHOW_PROMPT,
	SIGNAL_REQUEST,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lf_quest_session_world_iface_init(LfQuestWorldInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfQuestSessionWorld, lf_quest_session_world, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_QUEST_WORLD, lf_quest_session_world_iface_init))

/* Daggerfall's months (DaggerfallDateTime.MonthNames) for "%qdt" */
static const gchar *const month_names[12] = {
	"Morning Star", "Sun's Dawn", "First Seed", "Rain's Hand", "Second Seed", "Midyear",
	"Sun's Height", "Last Seed", "Hearthfire", "Frostfall", "Sun's Dusk", "Evening Star"
};

/* plain names of building types, for buildings the directory has not named */
static const gchar *
building_type_title(gint building_type)
{
	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:       return "the Alchemist";
	case LF_BUILDING_TYPE_ARMORER:         return "the Armorer";
	case LF_BUILDING_TYPE_BANK:            return "the Bank";
	case LF_BUILDING_TYPE_BOOKSELLER:      return "the Bookseller";
	case LF_BUILDING_TYPE_CLOTHING_STORE:  return "the Clothing Store";
	case LF_BUILDING_TYPE_FURNITURE_STORE: return "the Furniture Store";
	case LF_BUILDING_TYPE_GEM_STORE:       return "the Gem Store";
	case LF_BUILDING_TYPE_GENERAL_STORE:   return "the General Store";
	case LF_BUILDING_TYPE_LIBRARY:         return "the Library";
	case LF_BUILDING_TYPE_GUILD_HALL:      return "the Guild Hall";
	case LF_BUILDING_TYPE_PAWN_SHOP:       return "the Pawn Shop";
	case LF_BUILDING_TYPE_WEAPON_SMITH:    return "the Weapon Smith";
	case LF_BUILDING_TYPE_TEMPLE:          return "the Temple";
	case LF_BUILDING_TYPE_TAVERN:          return "the Tavern";
	case LF_BUILDING_TYPE_PALACE:          return "the Palace";
	default:                               return "a house";
	}
}

/* ------------------------------------------------------------------ */
/* life                                                                */
/* ------------------------------------------------------------------ */

static void
placement_free(LfQswPlacement *placement)
{
	lf_quest_binding_clear(&placement->site);
	g_free(placement);
}

static void
person_free(LfQswPerson *person)
{
	lf_quest_binding_clear(&person->site);
	g_clear_object(&person->npc);
	g_free(person);
}

static void
strv_entry_free(gpointer data)
{
	g_strfreev((gchar **)data);
}

static void
disconnect_hooks(LfQuestSessionWorld *self)
{
	LfHookBus *hooks;

	if (self->session == NULL)
		return;
	hooks = lf_session_get_hooks(self->session);
	if (self->died_handler != 0)
		lf_hook_bus_disconnect(hooks, self->died_handler);
	if (self->damage_handler != 0)
		lf_hook_bus_disconnect(hooks, self->damage_handler);
	if (self->cast_handler != 0)
		lf_hook_bus_disconnect(hooks, self->cast_handler);
	if (self->effect_handler != 0)
		lf_hook_bus_disconnect(hooks, self->effect_handler);
	if (self->inventory_handler != 0)
		lf_hook_bus_disconnect(hooks, self->inventory_handler);
	if (self->new_game_handler != 0)
		lf_hook_bus_disconnect(hooks, self->new_game_handler);
	self->died_handler = 0;
	self->damage_handler = 0;
	self->cast_handler = 0;
	self->effect_handler = 0;
	self->inventory_handler = 0;
	self->new_game_handler = 0;
	lf_qsw_town_disconnect(self);
	if (self->countdown_handler != 0)
		g_signal_handler_disconnect(lf_session_get_config(self->session), self->countdown_handler);
	self->countdown_handler = 0;
	if (self->section && lf_session_get_save_game(self->session) != NULL)
		lf_save_game_unregister_section(lf_session_get_save_game(self->session),
		                                LF_QUEST_SESSION_WORLD_SECTION);
	self->section = FALSE;
}

static void
lf_quest_session_world_dispose(GObject *object)
{
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(object);
	disconnect_hooks(self);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->machine != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->machine), (gpointer *)&self->machine);
		self->machine = NULL;
	}
	g_clear_object(&self->questor);
	g_clear_object(&self->last_clicked);
	g_clear_object(&self->factions);
	g_clear_object(&self->names);
	g_clear_object(&self->random);
	if (self->persons != NULL)
		g_ptr_array_set_size(self->persons, 0);
	G_OBJECT_CLASS(lf_quest_session_world_parent_class)->dispose(object);
}

static void
lf_quest_session_world_finalize(GObject *object)
{
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(object);
	g_hash_table_unref(self->items);
	g_hash_table_unref(self->spawned);
	g_ptr_array_unref(self->placements);
	g_ptr_array_unref(self->persons);
	g_hash_table_unref(self->reputation);
	g_hash_table_unref(self->quest_factions);
	g_array_unref(self->foe_items);
	g_array_unref(self->foe_spells);
	g_clear_pointer(&self->location_ids, g_hash_table_unref);
	g_hash_table_unref(self->site_cache);
	g_free(self->offer_name);
	g_ptr_array_unref(self->notes);
	g_ptr_array_unref(self->finished);
	g_ptr_array_unref(self->messages);
	G_OBJECT_CLASS(lf_quest_session_world_parent_class)->finalize(object);
}

static void
lf_quest_session_world_class_init(LfQuestSessionWorldClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_quest_session_world_dispose;
	object_class->finalize = lf_quest_session_world_finalize;

	signals[SIGNAL_SHOW_MESSAGE] = g_signal_new("show-message",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 4, G_TYPE_UINT64, LF_TYPE_QUEST_MESSAGE_KIND, G_TYPE_UINT, G_TYPE_STRV);
	signals[SIGNAL_SHOW_PROMPT] = g_signal_new("show-prompt",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 4, G_TYPE_UINT64, G_TYPE_UINT, G_TYPE_UINT, G_TYPE_STRV);
	signals[SIGNAL_REQUEST] = g_signal_new("request",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 4, G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING);
}

static void
lf_quest_session_world_init(LfQuestSessionWorld *self)
{
	self->items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->spawned = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->placements = g_ptr_array_new_with_free_func((GDestroyNotify)placement_free);
	self->persons = g_ptr_array_new_with_free_func((GDestroyNotify)person_free);
	self->reputation = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->quest_factions = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->foe_items = g_array_new(FALSE, FALSE, sizeof(LfQswFoeItem));
	self->foe_spells = g_array_new(FALSE, FALSE, sizeof(LfQswFoeItem));
	self->site_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                         (GDestroyNotify)g_ptr_array_unref);
	self->notes = g_ptr_array_new_with_free_func(strv_entry_free);
	self->finished = g_ptr_array_new_with_free_func(strv_entry_free);
	self->messages = g_ptr_array_new_with_free_func(strv_entry_free);
}

LfQuestSessionWorld *
lf_quest_session_world_new(LfSession *session)
{
	LfQuestSessionWorld *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfQuestSessionWorld *)g_object_new(LF_TYPE_QUEST_SESSION_WORLD, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	return self;
}

LfSession *
lf_quest_session_world_get_session(LfQuestSessionWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	return self->session;
}

static void
request(
	LfQuestSessionWorld *self,
	guint64              uid,
	const gchar         *what,
	gint                 value,
	const gchar         *text
){
	g_signal_emit(self, signals[SIGNAL_REQUEST], 0, uid, what, value, text);
}

LfRandom *
lf_qsw_random(LfQuestSessionWorld *self)
{
	if (self->random == NULL)
		self->random = lf_random_new((self->session != NULL ? (guint64)lf_session_get_seed(self->session)
		                                                    : 0) ^ RANDOM_STREAM);
	return self->random;
}

static LfEntity *
player(LfQuestSessionWorld *self)
{
	LfPlayer *p;

	if (self->session == NULL)
		return NULL;
	p = lf_session_get_player(self->session);
	return p != NULL ? LF_ENTITY(p) : NULL;
}

/* "uid:resource" */
static gchar *
item_key(
	guint64 uid,
	guint   item
){
	return g_strdup_printf("%" G_GUINT64_FORMAT ":%u", uid, item);
}

/* the LfItem of a quest item resource in @collection, or NULL */
static LfItem *
find_quest_item(
	LfQuestSessionWorld *self,
	LfItemCollection    *collection,
	guint64              uid,
	guint                item
){
	g_autofree gchar *key = NULL;
	guint64 *item_uid;

	if (collection == NULL)
		return NULL;
	key = item_key(uid, item);
	item_uid = (guint64 *)g_hash_table_lookup(self->items, key);
	return item_uid != NULL ? lf_item_collection_find(collection, *item_uid) : NULL;
}

/* ------------------------------------------------------------------ */
/* factions and reputation                                             */
/* ------------------------------------------------------------------ */

/*
 * lf_qsw_faction:
 * The faction table answers once its rules exist; without them (or for
 * data the table refused) FACTION.TXT is read here once, so persons
 * still get their names, groups and flats.
 */
const LfFactionData *
lf_qsw_faction(
	LfQuestSessionWorld *self,
	gint                 faction_id
){
	LfFactionTable *table;
	const LfFactionData *data;

	if (self->session == NULL || faction_id <= 0)
		return NULL;
	table = lf_session_get_factions(self->session);
	if (table != NULL) {
		data = lf_faction_table_get_faction(table, faction_id);
		if (data != NULL)
			return data;
	}
	if (!self->factions_tried) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GError) error = NULL;

		self->factions_tried = TRUE;
		bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "FACTION.TXT", &error);
		if (bytes != NULL)
			self->factions = lf_faction_file_new_from_bytes(bytes, &error);
		if (self->factions == NULL)
			g_debug("quest world: no FACTION.TXT: %s", error != NULL ? error->message : "?");
	}
	return self->factions != NULL ? lf_faction_file_lookup(self->factions, faction_id) : NULL;
}

/* reputation: the faction table for factions it knows, else the world's own table */
gint
lf_qsw_get_reputation(
	LfQuestSessionWorld *self,
	gint                 faction_id
){
	LfFactionTable *table;

	table = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	if (table != NULL && lf_faction_table_get_faction(table, faction_id) != NULL)
		return lf_faction_table_get_reputation(table, faction_id);
	return GPOINTER_TO_INT(g_hash_table_lookup(self->reputation, GINT_TO_POINTER(faction_id)));
}

static gint
world_get_reputation(
	LfQuestWorld *world,
	gint          faction
){
	return lf_qsw_get_reputation(LF_QUEST_SESSION_WORLD(world), faction);
}

/* change repute with: propagated to allies, enemies and the parent (DFU) */
static void
world_change_reputation(
	LfQuestWorld *world,
	gint          faction,
	gint          delta
){
	LfQuestSessionWorld *self;
	LfFactionTable *table;
	gint value;

	self = LF_QUEST_SESSION_WORLD(world);
	table = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	if (table != NULL && lf_faction_table_get_faction(table, faction) != NULL) {
		lf_faction_table_change_reputation(table, faction, delta, TRUE, "quest");
		return;
	}
	value = CLAMP(lf_qsw_get_reputation(self, faction) + delta, LF_REPUTATION_MIN, LF_REPUTATION_MAX);
	g_hash_table_insert(self->reputation, GINT_TO_POINTER(faction), GINT_TO_POINTER(value));
}

/* the region the player is in, -1 unknown */
static gint
player_region(LfQuestSessionWorld *self)
{
	LfWorld *w;
	LfLocation *location;
	gint x;
	gint y;

	if (self->session == NULL)
		return -1;
	w = lf_session_get_world(self->session);
	location = lf_world_get_location(w);
	if (location != NULL)
		return (gint)lf_location_get_region_index(location);
	if (!lf_world_get_map_pixel(w, &x, &y))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(w), x, y);
}

/* legal repute: the crime system of the region the player is in */
static void
world_change_legal_reputation(
	LfQuestWorld *world,
	gint          delta
){
	LfQuestSessionWorld *self;
	LfCrimeSystem *crime;
	gint region;

	self = LF_QUEST_SESSION_WORLD(world);
	self->legal_reputation = CLAMP(self->legal_reputation + delta, LF_REPUTATION_MIN,
	                               LF_REPUTATION_MAX);
	crime = self->session != NULL ? lf_session_get_crime(self->session) : NULL;
	region = player_region(self);
	if (crime != NULL && region >= 0)
		lf_crime_system_change_legal_reputation(crime, region, delta, "quest");
}

/* ------------------------------------------------------------------ */
/* hooks: kills, injuries, casts                                       */
/* ------------------------------------------------------------------ */

static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	LfQswSpawnedFoe *foe;
	gint64 load_id;

	self = LF_QUEST_SESSION_WORLD(user_data);
	load_id = lf_hook_event_get_int(event, "load-id", -1);
	foe = (LfQswSpawnedFoe *)g_hash_table_lookup(self->spawned, &load_id);
	if (foe != NULL && self->machine != NULL)
		lf_quest_machine_foe_killed(self->machine, foe->uid, foe->foe);
	return FALSE;
}

static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	LfQswSpawnedFoe *foe;
	gint64 load_id;

	self = LF_QUEST_SESSION_WORLD(user_data);
	if (lf_hook_event_get_int(event, "amount", 0) <= 0)
		return FALSE;
	load_id = lf_hook_event_get_int(event, "target-load-id", -1);
	foe = (LfQswSpawnedFoe *)g_hash_table_lookup(self->spawned, &load_id);
	if (foe != NULL && self->machine != NULL)
		lf_quest_machine_foe_injured(self->machine, foe->uid, foe->foe);
	return FALSE;
}

/* the player casting a classic spell: "cast SPELL spell do TASK" */
static gboolean
on_spell_cast(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(user_data);
	if (self->machine != NULL &&
	    lf_hook_event_get_int(event, "caster-load-id", -1) == (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		lf_quest_machine_spell_cast(self->machine,
		                            (gint)lf_hook_event_get_int(event, "standard-spell", -1), NULL);
	return FALSE;
}

/* an effect the player cast landing: "cast KEY effect do TASK" */
static gboolean
on_effect_started(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	const gchar *key;

	self = LF_QUEST_SESSION_WORLD(user_data);
	key = lf_hook_event_get_string(event, "key");
	if (self->machine != NULL && key != NULL &&
	    lf_hook_event_get_int(event, "caster-load-id", -1) == (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		lf_quest_machine_spell_cast(self->machine, -1, key);
	return FALSE;
}

/* the run and resource of a quest item by its item uid */
static gboolean
item_resource_of(
	LfQuestSessionWorld *self,
	guint64              item_uid,
	guint64             *uid,
	guint               *resource
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, self->items);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		guint64 run;
		guint index;

		if (*(guint64 *)value != item_uid)
			continue;
		if (sscanf((const gchar *)key, "%" G_GUINT64_FORMAT ":%u", &run, &index) != 2)
			return FALSE;
		*uid = run;
		*resource = index;
		return TRUE;
	}
	return FALSE;
}

/* the dropped-loot container holding item @item_uid, or NULL */
static LfContainer *
container_of_item(
	LfQuestSessionWorld *self,
	guint64              item_uid,
	LfItem             **out_item
){
	LfLootSystem *loot;
	guint i;

	loot = lf_session_get_loot(self->session);
	if (loot == NULL)
		return NULL;
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfItem *item;

		container = lf_loot_system_get_container(loot, i);
		item = lf_item_collection_find(lf_container_get_items(container), item_uid);
		if (item != NULL) {
			*out_item = item;
			return container;
		}
	}
	return NULL;
}

/*
 * on_inventory_changed:
 * A quest item the player took (reason "take") is clicked, as Daggerfall
 * Unity clicks an item when the player picks it up.
 * A quest item the player dropped (reason "drop"): a "dropped ... at"
 * condition may take it (the machine accepts the drop; the item leaves
 * the game); otherwise, unless quests.can-drop-items allows it, it goes
 * back to the inventory (DFU's CanDropQuestItems refusal).
 */
static gboolean
on_inventory_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	const gchar *reason;
	LfContainer *container;
	LfItem *item;
	LfEntity *p;
	gboolean can_drop;
	guint64 item_uid;
	guint64 uid;
	guint resource;

	self = LF_QUEST_SESSION_WORLD(user_data);
	reason = lf_hook_event_get_string(event, "reason");
	if (self->session == NULL || self->machine == NULL ||
	    (g_strcmp0(reason, "drop") != 0 && g_strcmp0(reason, "take") != 0))
		return FALSE;
	item_uid = (guint64)lf_hook_event_get_int(event, "uid", 0);
	if (item_uid == 0 && lf_hook_event_get_string(event, "uid") != NULL)
		item_uid = g_ascii_strtoull(lf_hook_event_get_string(event, "uid"), NULL, 10);
	if (item_uid == 0 || !item_resource_of(self, item_uid, &uid, &resource))
		return FALSE;

	/* --- taken: Daggerfall Unity's QuestResourceBehaviour.DoClick clicks
	 * a quest item as it moves it to the player, so "clicked item" (the
	 * Mantella's S.04 in S0000008) sees the pick-up --- */
	if (g_strcmp0(reason, "take") == 0) {
		if (lf_quest_machine_get_status(self->machine, uid) == LF_QUEST_STATUS_ACTIVE)
			(void)lf_quest_machine_click(self->machine, uid, resource);
		return FALSE;
	}
	item = NULL;
	container = container_of_item(self, item_uid, &item);
	if (lf_quest_machine_item_dropped(self->machine, uid, resource)) {
		if (container != NULL && item != NULL)
			lf_item_collection_remove(lf_container_get_items(container), item);
		return FALSE;
	}
	g_object_get(lf_session_get_config(self->session), "quests-can-drop-items", &can_drop, NULL);
	p = player(self);
	if (can_drop || container == NULL || item == NULL || p == NULL)
		return FALSE;
	g_object_ref(item);
	lf_item_collection_remove(lf_container_get_items(container), item);
	lf_item_collection_add(lf_entity_get_items(p), item);
	g_object_unref(item);
	lf_session_post_message(self->session, "You cannot drop this item.");
	return FALSE;
}

/* a new game: nothing placed, no notebook, no offers */
static void
reset(LfQuestSessionWorld *self)
{
	guint i;

	for (i = 0; self->session != NULL && i < self->persons->len; i++) {
		LfQswPerson *person;
		LfNpcManager *npcs;

		person = (LfQswPerson *)g_ptr_array_index(self->persons, i);
		npcs = lf_session_get_npcs(self->session);
		if (npcs != NULL && !person->questor && person->npc != NULL)
			lf_npc_manager_remove(npcs, person->npc);
		else if (person->npc != NULL)
			lf_npc_set_quest_person(person->npc, 0, 0);
	}
	g_ptr_array_set_size(self->persons, 0);
	g_ptr_array_set_size(self->placements, 0);
	g_hash_table_remove_all(self->items);
	g_hash_table_remove_all(self->spawned);
	g_hash_table_remove_all(self->reputation);
	g_hash_table_remove_all(self->quest_factions);
	g_array_set_size(self->foe_items, 0);
	g_array_set_size(self->foe_spells, 0);
	self->legal_reputation = 0;
	g_ptr_array_set_size(self->notes, 0);
	g_ptr_array_set_size(self->finished, 0);
	g_ptr_array_set_size(self->messages, 0);
	g_clear_object(&self->questor);
	g_clear_object(&self->last_clicked);
	g_clear_object(&self->random);
	lf_qsw_clear_offer(self);
	if (self->session != NULL && lf_session_get_quest_lists(self->session) != NULL)
		lf_quest_lists_set_accepted(lf_session_get_quest_lists(self->session), NULL);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;

	(void)event;
	self = LF_QUEST_SESSION_WORLD(user_data);
	reset(self);
	if (self->session != NULL && lf_session_get_world(self->session) != NULL)
		lf_world_clear_dungeon_layout_pins(lf_session_get_world(self->session));
	return FALSE;
}

/* ui.quest-clocks-as-countdown changed at run time: the clocks follow */
static void
on_countdown_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfQuestSessionWorld *self;
	gboolean countdown;

	(void)pspec;
	self = LF_QUEST_SESSION_WORLD(user_data);
	g_object_get(config, "ui-quest-clocks-as-countdown", &countdown, NULL);
	if (self->machine != NULL)
		lf_quest_machine_set_clocks_as_countdown(self->machine, countdown);
}

/* the save section adapters (defined with the save code below) */
static GVariant *save_section(gpointer user_data, GError **error);
static gboolean load_section(GVariant *state, gpointer user_data, GError **error);

void
lf_quest_session_world_attach(
	LfQuestSessionWorld *self,
	LfQuestMachine      *machine
){
	LfHookBus *hooks;
	LfSaveGame *save;

	g_return_if_fail(LF_IS_QUEST_SESSION_WORLD(self));
	g_return_if_fail(machine == NULL || LF_IS_QUEST_MACHINE(machine));

	disconnect_hooks(self);
	if (self->machine != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->machine), (gpointer *)&self->machine);
	self->machine = machine;
	if (machine == NULL || self->session == NULL)
		return;
	g_object_add_weak_pointer(G_OBJECT(machine), (gpointer *)&self->machine);
	hooks = lf_session_get_hooks(self->session);
	self->died_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_ENTITY_DIED, HOOK_OWNER,
	                                              on_entity_died, self, NULL, 0);
	self->damage_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_DAMAGE, HOOK_OWNER,
	                                                on_damage, self, NULL, 0);
	self->cast_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_SPELL_CAST, HOOK_OWNER,
	                                              on_spell_cast, self, NULL, 0);
	self->effect_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_EFFECT_STARTED, HOOK_OWNER,
	                                                on_effect_started, self, NULL, 0);
	self->inventory_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_INVENTORY_CHANGED,
	                                                   HOOK_OWNER, on_inventory_changed, self,
	                                                   NULL, 0);
	/* before the session starts the new game's quests (priority -90) */
	self->new_game_handler = lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, HOOK_OWNER,
	                                                  on_new_game, self, NULL, -95);
	lf_qsw_town_connect(self);
	self->countdown_handler = g_signal_connect(lf_session_get_config(self->session),
	                                           "notify::ui-quest-clocks-as-countdown",
	                                           G_CALLBACK(on_countdown_changed), self);
	save = lf_session_get_save_game(self->session);
	if (save != NULL)
		self->section = lf_save_game_register_section(save, LF_QUEST_SESSION_WORLD_SECTION,
		                                              LF_SAVE_VERSION_QUEST_WORLD,
		                                              save_section, load_section,
		                                              self, NULL);
}

gboolean
lf_quest_session_world_find_foe(
	LfQuestSessionWorld *self,
	guint64              load_id,
	guint64             *uid,
	guint               *foe
){
	LfQswSpawnedFoe *found;
	gint64 key;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	key = (gint64)load_id;
	found = (LfQswSpawnedFoe *)g_hash_table_lookup(self->spawned, &key);
	if (found == NULL)
		return FALSE;
	if (uid != NULL)
		*uid = found->uid;
	if (foe != NULL)
		*foe = found->foe;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* player queries                                                      */
/* ------------------------------------------------------------------ */

static guint64
world_get_time(LfQuestWorld *world)
{
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL)
		return 0;
	return lf_world_time_to_seconds(lf_session_get_world_time(self->session));
}

static gint
world_get_player_level(LfQuestWorld *world)
{
	LfEntity *p;

	p = player(LF_QUEST_SESSION_WORLD(world));
	return p != NULL ? lf_entity_get_level(p) : 1;
}

static gint
world_get_player_skill(
	LfQuestWorld *world,
	gint          skill
){
	LfEntity *p;

	p = player(LF_QUEST_SESSION_WORLD(world));
	if (p == NULL || skill < 0 || skill >= LF_SKILL_COUNT)
		return 0;
	return lf_entity_get_skill(p, (LfSkill)skill);
}

static gint
world_get_player_attribute(
	LfQuestWorld *world,
	gint          attribute
){
	LfEntity *p;

	p = player(LF_QUEST_SESSION_WORLD(world));
	if (p == NULL || attribute < 0 || attribute > LF_ATTRIBUTE_LUCK)
		return 0;
	return lf_entity_get_attribute(p, (LfAttribute)attribute);
}

static gint
world_get_player_gold(LfQuestWorld *world)
{
	LfEntity *p;

	p = player(LF_QUEST_SESSION_WORLD(world));
	return p != NULL ? lf_entity_get_gold(p) : 0;
}

static void
world_set_player_gold(
	LfQuestWorld *world,
	gint          gold
){
	LfEntity *p;

	p = player(LF_QUEST_SESSION_WORLD(world));
	if (p != NULL)
		lf_entity_set_gold(p, MAX(gold, 0));
}

/* the season in the quest order (fall, summer, spring, winter) */
static gint
world_get_environment(
	LfQuestWorld       *world,
	LfQuestEnvironment  what
){
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL || what != LF_QUEST_ENVIRONMENT_SEASON)
		return -1;
	switch (lf_world_time_get_season(lf_session_get_world_time(self->session))) {
	case LF_WORLD_SEASON_FALL:   return 0;
	case LF_WORLD_SEASON_SUMMER: return 1;
	case LF_WORLD_SEASON_SPRING: return 2;
	case LF_WORLD_SEASON_WINTER: return 3;
	default:                     return -1;
	}
}

/* the player is "in town" anywhere but a dungeon */
static gboolean
world_is_player_in_town(LfQuestWorld *world)
{
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL)
		return FALSE;
	return lf_world_get_space(lf_session_get_world(self->session)) != LF_SPACE_DUNGEON;
}

/* where the player is: space, map pixel, the building inside */
typedef struct {
	LfSpace  space;
	gboolean has_pixel;
	gint     map_x;
	gint     map_y;
	gint     key;            /* building key inside, LF_BUILDING_KEY_NONE */
	gint     building_type;  /* -1 outside */
} Here;

static void
where(
	LfQuestSessionWorld *self,
	Here                *here
){
	LfWorld *w;
	LfBuildingKey key;

	here->space = LF_SPACE_NONE;
	here->has_pixel = FALSE;
	here->map_x = -1;
	here->map_y = -1;
	here->key = LF_BUILDING_KEY_NONE;
	here->building_type = -1;
	if (self->session == NULL)
		return;
	w = lf_session_get_world(self->session);
	here->space = lf_world_get_space(w);
	here->has_pixel = lf_world_get_map_pixel(w, &here->map_x, &here->map_y);
	if (lf_world_get_interior(w, &key, &here->building_type))
		here->key = lf_building_directory_make_key(key.block_x, key.block_y, key.record);
}

/* CheckInsideBuilding / CheckInsideDungeon / CheckInsideTown */
static gboolean
site_is_here(
	const LfQuestBinding *site,
	const Here           *here
){
	if (!here->has_pixel || site->map_x != here->map_x || site->map_y != here->map_y)
		return FALSE;
	switch (site->site_kind) {
	case LF_QUEST_SITE_DUNGEON:
		return here->space == LF_SPACE_DUNGEON;
	case LF_QUEST_SITE_BUILDING:
		return here->space == LF_SPACE_INTERIOR &&
		       (site->building < 0 || site->building == here->key);
	case LF_QUEST_SITE_EXTERIOR:
		return here->space == LF_SPACE_EXTERIOR;
	default:
		return FALSE;
	}
}

static gboolean
world_is_player_at(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	Here here;

	where(LF_QUEST_SESSION_WORLD(world), &here);
	return site_is_here(site, &here);
}

/* ------------------------------------------------------------------ */
/* sites                                                               */
/* ------------------------------------------------------------------ */

static LfMapsFile *
maps(LfQuestSessionWorld *self)
{
	return self->session != NULL ? lf_world_get_maps(lf_session_get_world(self->session)) : NULL;
}

static LfBlocksFile *
blocks(LfQuestSessionWorld *self)
{
	return self->session != NULL ? lf_world_get_blocks(lf_session_get_world(self->session)) : NULL;
}

/* the location the player is at (the world's), or NULL in the wilderness */
static LfLocation *
current_location(LfQuestSessionWorld *self)
{
	return self->session != NULL ? lf_world_get_location(lf_session_get_world(self->session))
	                             : NULL;
}

static gboolean
same_location(
	LfLocation *a,
	LfLocation *b
){
	return a != NULL && b != NULL &&
	       lf_location_get_region_index(a) == lf_location_get_region_index(b) &&
	       lf_location_get_location_index(a) == lf_location_get_location_index(b);
}

/* the buildings of a location as site candidates (cached), never NULL */
static GPtrArray *
buildings_of(
	LfQuestSessionWorld *self,
	LfLocation          *location
){
	g_autofree gchar *key = NULL;
	GPtrArray *found;

	key = g_strdup_printf("%u:%u", lf_location_get_region_index(location),
	                      lf_location_get_location_index(location));
	found = (GPtrArray *)g_hash_table_lookup(self->site_cache, key);
	if (found != NULL)
		return found;
	found = NULL;
	if (self->buildings_func != NULL)
		found = self->buildings_func(self, location, self->sites_data);
	if (found == NULL && blocks(self) != NULL)
		found = lf_quest_sites_collect_buildings(location, blocks(self));
	if (found == NULL)
		found = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_site_building_free);
	g_hash_table_insert(self->site_cache, g_steal_pointer(&key), found);
	return found;
}

/* a building of a location by key, or NULL */
static const LfQuestSiteBuilding *
building_of(
	LfQuestSessionWorld *self,
	LfLocation          *location,
	gint                 key
){
	GPtrArray *list;
	guint i;

	if (location == NULL)
		return NULL;
	list = buildings_of(self, location);
	for (i = 0; i < list->len; i++) {
		const LfQuestSiteBuilding *b;

		b = (const LfQuestSiteBuilding *)g_ptr_array_index(list, i);
		if (b->key == key)
			return b;
	}
	return NULL;
}

/* the dungeon markers of a location */
static void
dungeon_markers(
	LfQuestSessionWorld *self,
	LfLocation          *location,
	GArray              *spawn_markers,
	GArray              *item_markers
){
	if (self->dungeon_func != NULL &&
	    self->dungeon_func(self, location, spawn_markers, item_markers, self->sites_data))
		return;
	if (blocks(self) != NULL)
		lf_quest_sites_collect_dungeon_markers(location, blocks(self), spawn_markers,
		                                       item_markers);
}

gint
lf_qsw_building_faction(
	LfQuestSessionWorld *self,
	gint                 key
){
	LfBuildingDirectory *directory;
	const LfBuildingInfo *info;
	const LfQuestSiteBuilding *b;

	if (self->session == NULL || key == LF_BUILDING_KEY_NONE)
		return 0;
	directory = lf_session_get_buildings(self->session);
	info = directory != NULL ? lf_building_directory_lookup(directory, key) : NULL;
	if (info != NULL)
		return info->faction_id;
	b = building_of(self, current_location(self), key);
	return b != NULL ? b->faction_id : 0;
}

/* NAMEGEN, read once */
static LfNameGenerator *
names(LfQuestSessionWorld *self)
{
	if (!self->names_tried && self->session != NULL) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfNamegenFile) file = NULL;

		self->names_tried = TRUE;
		bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "NAMEGEN.DAT", NULL);
		if (bytes != NULL)
			file = lf_namegen_file_new_from_bytes(bytes, NULL);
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
	return self->names;
}

/* the NAMEGEN bank of a region's people (MapsFile.RegionRaces) */
static LfNameBank
region_bank(gint region)
{
	return region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? LF_NAME_BANK_REDGUARD
	                                                                         : LF_NAME_BANK_BRETON;
}

static LfRace
region_race(gint region)
{
	return region >= 0 && lf_maps_file_get_region_race((guint)region) == 1 ? LF_RACE_REDGUARD
	                                                                         : LF_RACE_BRETON;
}

/* a full name from NAMEGEN; NULL without the file */
static gchar *
random_name(
	LfQuestSessionWorld *self,
	gint                 region,
	LfMobileGender       gender
){
	LfNameGenerator *generator;

	generator = names(self);
	if (generator == NULL)
		return NULL;
	return lf_name_generator_full_name(generator, region_bank(region), gender,
	                                   lf_qsw_random(self));
}

/*
 * building_name:
 * The name the building directory gives the building (the town the
 * player is in, or a directory set up for the remote town); residences
 * are "The <surname> Residence" (Place.GetBuildingName); otherwise the
 * building type.
 */
static gchar *
building_name(
	LfQuestSessionWorld       *self,
	LfLocation                *location,
	const LfQuestSiteBuilding *b
){
	LfBuildingDirectory *directory;
	const LfBuildingInfo *info;

	if (lf_quest_sites_is_residence(b->building_type)) {
		g_autofree gchar *full = NULL;
		const gchar *surname;

		full = random_name(self, (gint)lf_location_get_region_index(location),
		                   LF_MOBILE_GENDER_MALE);
		if (full == NULL || *full == '\0')
			return g_strdup(building_type_title(b->building_type));
		surname = strrchr(full, ' ');
		return g_strdup_printf("The %s Residence", surname != NULL ? surname + 1 : full);
	}
	directory = lf_session_get_buildings(self->session);
	info = NULL;
	if (directory != NULL && same_location(lf_building_directory_get_location(directory), location))
		info = lf_building_directory_lookup(directory, b->key);
	if (info != NULL && info->name != NULL && *info->name != '\0')
		return g_strdup(info->name);
	if (blocks(self) != NULL) {
		g_autoptr(LfBuildingDirectory) remote = NULL;

		remote = lf_building_directory_new();
		if (lf_building_directory_set_location(remote, location, blocks(self),
		                                       lf_session_get_factions(self->session), NULL)) {
			info = lf_building_directory_lookup(remote, b->key);
			if (info != NULL && info->name != NULL && *info->name != '\0')
				return g_strdup(info->name);
		}
	}
	return g_strdup(building_type_title(b->building_type));
}

/* fills a binding's site and names from a location */
static void
bind_location_full(
	LfQuestBinding  *binding,
	LfQuestSiteKind  kind,
	LfLocation      *location,
	gboolean         keep_name
){
	const LfLocationSummary *summary;

	summary = lf_location_get_summary(location);
	binding->site_kind = kind;
	binding->region = (gint)lf_location_get_region_index(location);
	binding->location = (gint)lf_location_get_location_index(location);
	binding->map_x = summary->map_pixel_x;
	binding->map_y = summary->map_pixel_y;
	g_free(binding->location_name);
	binding->location_name = g_strdup(lf_location_get_name(location));
	g_free(binding->region_name);
	binding->region_name = g_strdup(lf_location_get_region_name(location));
	if (kind != LF_QUEST_SITE_BUILDING) {
		if (!keep_name) {
			g_free(binding->name);
			binding->name = g_strdup(lf_location_get_name(location));
		}
		g_free(binding->place_name);
		binding->place_name = g_strdup(lf_location_get_name(location));
	}
}

static void
bind_location(
	LfQuestBinding  *binding,
	LfQuestSiteKind  kind,
	LfLocation      *location
){
	bind_location_full(binding, kind, location, FALSE);
}

/* a building site; a person's binding keeps the person's name (@keep_name) */
static void
bind_building_full(
	LfQuestSessionWorld       *self,
	LfQuestBinding            *binding,
	LfLocation                *location,
	const LfQuestSiteBuilding *b,
	gboolean                   keep_name
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *kept = NULL;

	kept = keep_name ? g_strdup(binding->name) : NULL;
	bind_location_full(binding, LF_QUEST_SITE_BUILDING, location, keep_name);
	binding->building = b->key;
	name = building_name(self, location, b);
	g_free(binding->name);
	binding->name = keep_name ? g_steal_pointer(&kept) : g_strdup(name);
	g_free(binding->place_name);
	binding->place_name = g_strdup(name);
}

static void
bind_building(
	LfQuestSessionWorld       *self,
	LfQuestBinding            *binding,
	LfLocation                *location,
	const LfQuestSiteBuilding *b
){
	bind_building_full(self, binding, location, b, FALSE);
}

/* a place resource of any run (or the run being bound) already holds the site */
static gboolean
site_taken(
	LfQuestSessionWorld *self,
	LfQuestSiteKind      kind,
	gint                 map_x,
	gint                 map_y,
	gint                 key
){
	g_autofree guint64 *uids = NULL;
	guint n;
	guint i;

	if (self->machine == NULL)
		return FALSE;
	uids = lf_quest_machine_get_quest_uids(self->machine, &n);
	for (i = 0; i < n; i++) {
		LfQuest *quest;
		guint r;

		if (lf_quest_machine_get_status(self->machine, uids[i]) == LF_QUEST_STATUS_TOMBSTONED)
			continue;
		quest = lf_quest_machine_get_quest(self->machine, uids[i]);
		for (r = 0; quest != NULL && r < lf_quest_get_resource_count(quest); r++) {
			const LfQuestResource *resource;
			const LfQuestBinding *bound;

			resource = lf_quest_get_resource(quest, r);
			if (resource->kind != LF_QUEST_RESOURCE_PLACE)
				continue;
			bound = lf_quest_machine_get_binding(self->machine, uids[i], resource->name);
			if (bound != NULL && bound->site_kind == kind && bound->map_x == map_x &&
			    bound->map_y == map_y && (kind != LF_QUEST_SITE_BUILDING || bound->building == key))
				return TRUE;
		}
	}
	return FALSE;
}

/*
 * candidates:
 * CollectQuestSitesOfBuildingType: buildings of @wanted type (or
 * wildcard) with a quest marker; guild halls of the asked faction
 * (@guild_faction 0: any); never the Thieves Guild's or the Dark
 * Brotherhood's; none another quest holds (guild halls excepted).
 */
static GPtrArray *
candidates(
	LfQuestSessionWorld *self,
	LfLocation          *location,
	gint                 wanted,
	gint                 guild_faction
){
	GPtrArray *list;
	GPtrArray *found;
	const LfLocationSummary *summary;
	guint i;

	found = g_ptr_array_new();
	list = buildings_of(self, location);
	summary = lf_location_get_summary(location);
	for (i = 0; i < list->len; i++) {
		LfQuestSiteBuilding *b;

		b = (LfQuestSiteBuilding *)g_ptr_array_index(list, i);
		if (!lf_quest_sites_type_matches(b->building_type, wanted))
			continue;
		if (b->building_type == (gint)LF_BUILDING_TYPE_GUILD_HALL && guild_faction != 0 &&
		    b->faction_id != guild_faction)
			continue;
		if (b->faction_id == FACTION_THIEVES_GUILD || b->faction_id == FACTION_DARK_BROTHERHOOD)
			continue;
		if (b->building_type != (gint)LF_BUILDING_TYPE_GUILD_HALL &&
		    site_taken(self, LF_QUEST_SITE_BUILDING, summary->map_pixel_x, summary->map_pixel_y,
		               b->key))
			continue;
		if (!lf_quest_site_building_has_markers(b))
			continue;
		g_ptr_array_add(found, b);
	}
	return found;
}

static gint
random_index(
	LfQuestSessionWorld *self,
	guint                n
){
	return lf_random_range(lf_qsw_random(self), 0, (gint)n);
}

/* a random building of a candidate list into the binding */
static gboolean
pick_building(
	LfQuestSessionWorld *self,
	LfLocation          *location,
	GPtrArray           *found,
	LfQuestBinding      *binding
){
	const LfQuestSiteBuilding *b;

	if (found == NULL || found->len == 0)
		return FALSE;
	b = (const LfQuestSiteBuilding *)g_ptr_array_index(found, (guint)random_index(self, found->len));
	bind_building(self, binding, location, b);
	binding->faction_id = b->faction_id;
	return TRUE;
}

/*
 * SetupLocalSite: a building of the town the player is in; houses fall
 * back to any house.  Fails (LF_ERROR_NOT_FOUND) in the wilderness or
 * when the town has no such building, as Daggerfall Unity throws.
 */
static gboolean
bind_local_building(
	LfQuestSessionWorld  *self,
	gint                  p2,
	gint                  p3,
	LfQuestBinding       *binding,
	GError              **error
){
	g_autoptr(GPtrArray) found = NULL;
	LfLocation *location;
	gint wanted;

	location = current_location(self);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "a local site needs the player in a location");
		return FALSE;
	}
	wanted = lf_quest_sites_wanted_type(p2, p3);
	found = candidates(self, location, wanted, p2 == (gint)LF_BUILDING_TYPE_GUILD_HALL ? p3 : 0);
	if (found->len == 0 && p2 >= (gint)LF_BUILDING_TYPE_HOUSE1 &&
	    p2 <= (gint)LF_BUILDING_TYPE_HOUSE6) {
		g_ptr_array_unref(found);
		found = candidates(self, location, LF_QUEST_SITES_ANY_HOUSE, 0);
	}
	if (!pick_building(self, location, found, binding)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no local building of type %d in %s", p2, lf_location_get_name(location));
		return FALSE;
	}
	return TRUE;
}

/* HasBuildingType: MAPS.BSA lists the type (a quick, inexact check) */
static gboolean
lists_building_type(
	LfLocation *location,
	gint        building_type
){
	const LfLocationBuilding *list;
	guint n;
	guint i;

	list = lf_location_get_buildings(location, &n);
	for (i = 0; i < n; i++) {
		if ((gint)list[i].building_type == building_type)
			return TRUE;
	}
	return FALSE;
}

/*
 * SelectRemoteTownSite: random locations of the player's region (not
 * the current one, not dungeons) until one has a matching building;
 * houses fall back to any house after REMOTE_FALLBACK_ATTEMPTS draws.
 */
static gboolean
bind_remote_building(
	LfQuestSessionWorld *self,
	gint                 region,
	gint                 p2,
	gint                 p3,
	LfQuestBinding      *binding
){
	g_autoptr(LfRegion) data = NULL;
	LfLocation *here;
	gint attempt;
	gint wanted;
	guint count;

	data = lf_maps_file_get_region(maps(self), (guint)region, NULL);
	count = data != NULL ? lf_region_get_location_count(data) : 0;
	if (count == 0)
		return FALSE;
	here = current_location(self);
	wanted = lf_quest_sites_wanted_type(p2, p3);
	for (attempt = 1; attempt < REMOTE_MAX_ATTEMPTS; attempt++) {
		g_autoptr(LfLocation) location = NULL;
		g_autoptr(GPtrArray) found = NULL;
		const LfLocationSummary *summary;
		gint index;

		if (attempt >= REMOTE_FALLBACK_ATTEMPTS && p2 >= (gint)LF_BUILDING_TYPE_HOUSE1 &&
		    p2 <= (gint)LF_BUILDING_TYPE_HOUSE6)
			wanted = LF_QUEST_SITES_ANY_HOUSE;
		index = random_index(self, count);
		summary = lf_region_get_location(data, (guint)index);
		if (summary == NULL || lf_quest_sites_is_dungeon_location(summary->location_type))
			continue;
		if (here != NULL && (gint)lf_location_get_region_index(here) == region &&
		    (gint)lf_location_get_location_index(here) == index)
			continue;
		location = lf_maps_file_get_location(maps(self), (guint)region, (guint)index, NULL);
		if (location == NULL)
			continue;
		if (wanted >= 0 && !lists_building_type(location, wanted))
			continue;
		found = candidates(self, location, wanted,
		                   p2 == (gint)LF_BUILDING_TYPE_GUILD_HALL ? p3 : 0);
		if (pick_building(self, location, found, binding))
			return TRUE;
	}
	return FALSE;
}

/*
 * SelectRemoteDungeonSite: a random dungeon of the region of the type
 * (-1: any of 0 .. 16) no other quest uses, with quest markers.
 */
static gboolean
bind_remote_dungeon(
	LfQuestSessionWorld *self,
	gint                 region,
	gint                 dungeon_type,
	LfQuestBinding      *binding
){
	g_autoptr(LfRegion) data = NULL;
	g_autoptr(GArray) found = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GArray) spawn = NULL;
	g_autoptr(GArray) item = NULL;
	guint count;
	guint i;
	gint index;

	data = lf_maps_file_get_region(maps(self), (guint)region, NULL);
	count = data != NULL ? lf_region_get_location_count(data) : 0;
	found = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < count; i++) {
		const LfLocationSummary *summary;
		gint candidate;

		summary = lf_region_get_location(data, i);
		if (summary == NULL || !lf_quest_sites_dungeon_matches(summary, dungeon_type))
			continue;
		if (site_taken(self, LF_QUEST_SITE_DUNGEON, summary->map_pixel_x, summary->map_pixel_y, -1))
			continue;
		candidate = (gint)i;
		g_array_append_val(found, candidate);
	}
	if (found->len == 0)
		return FALSE;
	/* the random pick first, then the next ones in turn: a dungeon with
	 * no quest markers is passed over, not the whole binding failed (a
	 * guild's work failed "no remote site" in Wayrest's region over and
	 * over, and the brain asked again within the same minute) */
	{
		guint first = (guint)random_index(self, found->len);
		guint k;

		for (k = 0; k < found->len; k++) {
			index = g_array_index(found, gint, (first + k) % found->len);
			g_clear_pointer(&location, lf_location_unref);
			location = lf_maps_file_get_location(maps(self), (guint)region, (guint)index, NULL);
			if (location == NULL)
				continue;
			g_clear_pointer(&spawn, g_array_unref);
			g_clear_pointer(&item, g_array_unref);
			spawn = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
			item = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
			dungeon_markers(self, location, spawn, item);
			if (spawn->len == 0 && item->len == 0)
				continue;
			bind_location(binding, LF_QUEST_SITE_DUNGEON, location);
			return TRUE;
		}
	}
	return FALSE;
}

/* SelectRemoteLocationExteriorSite: a location of the type (-1 any) */
static gboolean
bind_remote_exterior(
	LfQuestSessionWorld *self,
	gint                 region,
	gint                 location_type,
	LfQuestBinding      *binding
){
	g_autoptr(LfRegion) data = NULL;
	g_autoptr(GArray) found = NULL;
	g_autoptr(LfLocation) location = NULL;
	guint count;
	guint i;
	gint index;

	data = lf_maps_file_get_region(maps(self), (guint)region, NULL);
	count = data != NULL ? lf_region_get_location_count(data) : 0;
	found = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < count; i++) {
		const LfLocationSummary *summary;
		gint candidate;

		summary = lf_region_get_location(data, i);
		if (summary == NULL ||
		    (location_type != -1 && (gint)summary->location_type != location_type))
			continue;
		candidate = (gint)i;
		g_array_append_val(found, candidate);
	}
	if (found->len == 0)
		return FALSE;
	index = g_array_index(found, gint, (guint)random_index(self, found->len));
	location = lf_maps_file_get_location(maps(self), (guint)region, (guint)index, NULL);
	if (location == NULL)
		return FALSE;
	bind_location(binding, LF_QUEST_SITE_EXTERIOR, location);
	return TRUE;
}

/* SetupRemoteSite: by p1, dungeons falling back to any dungeon type */
static gboolean
bind_remote(
	LfQuestSessionWorld  *self,
	const LfQuestResource *r,
	LfQuestBinding       *binding,
	GError              **error
){
	gint region;
	gboolean ok;

	region = player_region(self);
	if (region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "a remote site needs a region");
		return FALSE;
	}
	switch (r->place_p1) {
	case 0:
		ok = bind_remote_building(self, region, r->place_p2, r->place_p3, binding);
		break;
	case 1:
		ok = bind_remote_dungeon(self, region, r->place_p2, binding);
		if (!ok)
			ok = bind_remote_dungeon(self, region, -1, binding);
		break;
	case 2:
		ok = bind_remote_exterior(self, region, r->place_p2, binding);
		break;
	default:
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown place p1 %d", r->place_p1);
		return FALSE;
	}
	if (!ok)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no remote site (p1 %d, p2 %d) in region %d", r->place_p1, r->place_p2,
		            region);
	return ok;
}

/*
 * location_by_id:
 * ContentReader.GetQuestLocation: every location's exterior location id
 * indexed once, then decoded on demand.
 */
static LfLocation *
location_by_id(
	LfQuestSessionWorld *self,
	gint                 location_id
){
	gpointer value;
	guint packed;

	if (maps(self) == NULL || location_id <= 0)
		return NULL;
	if (self->location_ids == NULL) {
		guint r;

		self->location_ids = g_hash_table_new(g_direct_hash, g_direct_equal);
		for (r = 0; r < lf_maps_file_get_region_count(maps(self)); r++) {
			g_autoptr(LfRegion) region = NULL;
			guint l;

			region = lf_maps_file_get_region(maps(self), r, NULL);
			for (l = 0; region != NULL && l < lf_region_get_location_count(region); l++) {
				g_autoptr(LfLocation) location = NULL;
				gint id;

				location = lf_maps_file_get_location(maps(self), r, l, NULL);
				if (location == NULL)
					continue;
				/* ReadLocationIdFast: the exterior record's location id
				 * (ExteriorData's copy too, when it differs) */
				id = (gint)lf_location_get_exterior_header(location)->location_id;
				if (id > 0 && !g_hash_table_contains(self->location_ids, GINT_TO_POINTER(id)))
					g_hash_table_insert(self->location_ids, GINT_TO_POINTER(id),
					                    GUINT_TO_POINTER((r << 16) | (l + 1)));
				id = (gint)lf_location_get_exterior_location_id(location);
				if (id > 0 && !g_hash_table_contains(self->location_ids, GINT_TO_POINTER(id)))
					g_hash_table_insert(self->location_ids, GINT_TO_POINTER(id),
					                    GUINT_TO_POINTER((r << 16) | (l + 1)));
			}
		}
	}
	if (!g_hash_table_lookup_extended(self->location_ids, GINT_TO_POINTER(location_id), NULL,
	                                  &value))
		return NULL;
	packed = GPOINTER_TO_UINT(value);
	return lf_maps_file_get_location(maps(self), packed >> 16, (packed & 0xffff) - 1, NULL);
}

/*
 * SetupFixedLocation: p1 is the exterior's location id (a town site),
 * p1 - 1 a dungeon's (a dungeon site), or the location id of a building
 * of a location (its MAPS.BSA record and the block record holding the
 * same location id).  50000 is Mantellan Crux, a dungeon (M7 U7.1).
 */
static gboolean
bind_fixed(
	LfQuestSessionWorld  *self,
	const LfQuestResource *r,
	LfQuestBinding       *binding
){
	g_autoptr(LfLocation) location = NULL;
	const LfLocationBuilding *list;
	guint n;
	guint i;
	gint p1;

	/* --- M7 U7.1 (main quest block): the Mantellan Crux, a dungeon
	 * whatever its exterior id says, and the classic S0000016 coding
	 * of it (0xc352 / 0xfa01, see lf_main_quest_resolve_place()) --- */
	p1 = lf_main_quest_resolve_place(r->place_p1, r->place_p2);
	location = location_by_id(self, p1);
	if (location != NULL) {
		bind_location(binding, p1 == LF_MAIN_QUEST_MANTELLAN_CRUX_SITE ? LF_QUEST_SITE_DUNGEON
		                                                              : LF_QUEST_SITE_EXTERIOR,
		              location);
		return TRUE;
	}
	location = location_by_id(self, r->place_p1 - 1);
	if (location == NULL)
		return FALSE;
	if (lf_location_has_dungeon(location)) {
		bind_location(binding, LF_QUEST_SITE_DUNGEON, location);
		return TRUE;
	}
	/* a building whose record carries the location id */
	list = lf_location_get_buildings(location, &n);
	for (i = 0; i < n; i++) {
		GPtrArray *all;
		guint width;
		guint x;
		guint y;
		guint b;

		if ((gint)list[i].location_id != r->place_p1)
			continue;
		width = MAX(lf_location_get_width(location), 1u);
		x = (guint)MAX(list[i].sector, 0) % width;
		y = (guint)MAX(list[i].sector, 0) / width;
		all = buildings_of(self, location);
		for (b = 0; b < all->len; b++) {
			const LfQuestSiteBuilding *candidate;

			candidate = (const LfQuestSiteBuilding *)g_ptr_array_index(all, b);
			if (candidate->block_x == x && candidate->block_y == y &&
			    candidate->building_type == (gint)list[i].building_type) {
				bind_building(self, binding, location, candidate);
				return TRUE;
			}
		}
		break;
	}
	bind_location(binding, LF_QUEST_SITE_EXTERIOR, location);
	return TRUE;
}

/* a place resource: the scope picks the site */
static gboolean
bind_place(
	LfQuestSessionWorld   *self,
	const LfQuestResource *r,
	LfQuestBinding        *binding,
	GError               **error
){
	if (maps(self) == NULL)
		return FALSE;
	switch (r->place_scope) {
	case LF_QUEST_PLACE_FIXED:
		if (!bind_fixed(self, r, binding)) {
			g_message("quest world: place %s: no location with id %d", r->name, r->place_p1);
			return FALSE;
		}
		return TRUE;
	case LF_QUEST_PLACE_LOCAL:
		/* Daggerfall has no local dungeons: a remote one stashes the resource */
		if (r->place_p1 == 1)
			return bind_remote(self, r, binding, error);
		return bind_local_building(self, r->place_p2, r->place_p3, binding, error);
	case LF_QUEST_PLACE_REMOTE:
	default:
		return bind_remote(self, r, binding, error);
	}
}

/* ------------------------------------------------------------------ */
/* persons                                                             */
/* ------------------------------------------------------------------ */

gboolean
lf_qsw_is_questor(
	LfQuestSessionWorld *self,
	guint64              load_id
){
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	for (i = 0; i < self->persons->len; i++) {
		const LfQswPerson *person = (const LfQswPerson *)g_ptr_array_index(self->persons, i);

		if (person->questor && person->npc != NULL && lf_npc_get_load_id(person->npc) == load_id)
			return TRUE;
	}
	return FALSE;
}

LfQswPerson *
lf_qsw_find_person(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
){
	guint i;

	for (i = 0; i < self->persons->len; i++) {
		LfQswPerson *person;

		person = (LfQswPerson *)g_ptr_array_index(self->persons, i);
		if (person->uid == uid && person->resource == resource)
			return person;
	}
	return NULL;
}

/* GetRandomFactionOfType (the generic temple left out of temples) */
static gint
random_faction_of_type(
	LfQuestSessionWorld *self,
	gint                 type,
	gint                 region
){
	g_autoptr(GArray) found = NULL;
	LfFactionTable *table;
	guint count;
	guint i;

	found = g_array_new(FALSE, FALSE, sizeof(gint));
	table = lf_session_get_factions(self->session);
	if (table != NULL && lf_faction_table_get_count(table) > 0) {
		g_autoptr(GArray) ids = NULL;

		ids = lf_faction_table_get_ids(table);
		for (i = 0; i < ids->len; i++) {
			const LfFactionData *data;

			data = lf_faction_table_get_faction(table, g_array_index(ids, gint, i));
			if (data != NULL && data->type == type && data->id != FACTION_GENERIC_TEMPLE &&
			    (region < 0 || data->region == region + 1))
				g_array_append_val(found, data->id);
		}
	} else {
		(void)lf_qsw_faction(self, 1);
		count = self->factions != NULL ? lf_faction_file_get_count(self->factions) : 0;
		for (i = 0; i < count; i++) {
			const LfFactionData *data;

			data = lf_faction_file_get_faction(self->factions, i);
			if (data != NULL && data->type == type && data->id != FACTION_GENERIC_TEMPLE &&
			    (region < 0 || data->region == region + 1))
				g_array_append_val(found, data->id);
		}
	}
	if (found->len == 0)
		return -1;
	return g_array_index(found, gint, (guint)random_index(self, found->len));
}

/* GetCareerFactionID: careers map onto a few factions */
static gint
career_faction(
	LfQuestSessionWorld *self,
	gint                 career,
	gint                 region
){
	gint people;

	switch (career) {
	case 0: case 1: case 2: case 3: case 5: case 6: case 7: case 8: case 9:
	case 10: case 12: case 13: case 15: case 10000:
		return FACTION_MERCHANTS;
	case 11:
		return FACTION_MAGES_GUILD;
	case 14:
		return FACTION_GENERIC_TEMPLE;
	case 16:
		return FACTION_NOBLES;
	default:
		people = random_faction_of_type(self, (gint)LF_FACTION_TYPE_PEOPLE, region);
		return people > 0 ? people : FACTION_MERCHANTS;
	}
}

/* GetFactionTypeFactionID: the region's province, court or people, else a random one */
static gint
faction_type_faction(
	LfQuestSessionWorld *self,
	gint                 type,
	gint                 region
){
	gint id;

	switch (type) {
	case LF_FACTION_TYPE_PROVINCE:
	case LF_FACTION_TYPE_COURTS:
	case LF_FACTION_TYPE_PEOPLE:
		if (type == (gint)LF_FACTION_TYPE_PROVINCE && self->session != NULL &&
		    lf_session_get_factions(self->session) != NULL) {
			id = lf_faction_table_get_region_faction(lf_session_get_factions(self->session), region);
			if (id > 0)
				return id;
		}
		id = random_faction_of_type(self, type, region);
		return id > 0 ? id : random_faction_of_type(self, type, -1);
	case LF_FACTION_TYPE_MAGIC_USER:
		return FACTION_MAGES_GUILD;
	case LF_FACTION_TYPE_THIEVES:
		return FACTION_THIEVES_GUILD;
	case LF_FACTION_TYPE_GENERIC:
		return random_index(self, 2) == 0 ? FACTION_GENERIC_TEMPLE : 844;
	case -1:
		return random_faction_of_type(self, (gint)LF_FACTION_TYPE_PEOPLE, region);
	default:
		return random_faction_of_type(self, type, -1);
	}
}

/* the quest gender as a person's gender */
static LfMobileGender
mobile_gender(LfQuestGender gender)
{
	return gender == LF_QUEST_GENDER_FEMALE ? LF_MOBILE_GENDER_FEMALE : LF_MOBILE_GENDER_MALE;
}

static LfQuestGender
quest_gender(LfMobileGender gender)
{
	return gender == LF_MOBILE_GENDER_FEMALE ? LF_QUEST_GENDER_FEMALE : LF_QUEST_GENDER_MALE;
}

/* the questor binding: the NPC the offer came from, else the last one clicked */
static LfNpc *
questor_npc(LfQuestSessionWorld *self)
{
	return self->questor != NULL ? self->questor : self->last_clicked;
}

/* the binding's home site: where a building NPC stands (the current interior) */
static void
bind_questor_home(
	LfQuestSessionWorld *self,
	LfNpc               *npc,
	LfQuestBinding      *binding
){
	LfLocation *location;
	const LfQuestSiteBuilding *b;
	Here here;

	location = current_location(self);
	if (location == NULL)
		return;
	where(self, &here);
	b = building_of(self, location,
	                lf_npc_get_building_key(npc) != LF_BUILDING_KEY_NONE ? lf_npc_get_building_key(npc)
	                                                                     : here.key);
	if (b != NULL)
		bind_building_full(self, binding, location, b, TRUE);
	else
		bind_location_full(binding, LF_QUEST_SITE_EXTERIOR, location, TRUE);
}

/*
 * adopt_site:
 * A person's binding takes a home site found for it: the site and the
 * place, town and region names, never the place's own name or faction.
 */
static void
adopt_site(
	LfQuestBinding       *binding,
	const LfQuestBinding *home
){
	binding->site_kind = home->site_kind;
	binding->region = home->region;
	binding->location = home->location;
	binding->building = home->building;
	binding->map_x = home->map_x;
	binding->map_y = home->map_y;
	g_free(binding->place_name);
	binding->place_name = g_strdup(home->place_name);
	g_free(binding->location_name);
	binding->location_name = g_strdup(home->location_name);
	g_free(binding->region_name);
	binding->region_name = g_strdup(home->region_name);
}

/*
 * home_site:
 * AssignHomeTown: questors and individuals at home live where the
 * player is (an individual whose court the main quest's table knows,
 * there: lf_main_quest_get_court()); individuals elsewhere wait for
 * "place npc"; everyone else
 * gets a local or remote building of their career's type (a palace for a
 * noble), else a house.
 */
static void
home_site(
	LfQuestSessionWorld   *self,
	const LfQuestResource *r,
	gboolean               individual,
	gint                   career,
	LfQuestBinding        *binding
){
	LfQuestBinding home;
	LfLocation *location;
	gboolean local;
	gboolean ok;
	gint region;

	location = current_location(self);
	if (individual) {
		gint map_x;
		gint map_y;
		guint court_region;
		guint court_index;

		/* M24: an individual at home whose court the main quest's table
		 * knows (Nulfaga in Shedungent, the royals in their palaces)
		 * lives there, not where the player happens to be: S0000005
		 * sent the brain to speak with Nulfaga in Daggerfall's castle,
		 * where she never was */
		if (r->person_at_home && lf_main_quest_get_court(binding->faction_id, &map_x, &map_y) &&
		    maps(self) != NULL &&
		    lf_maps_file_find_location_at_map_pixel(maps(self), map_x, map_y, &court_region, &court_index, NULL)) {
			g_autoptr(LfLocation) court = lf_maps_file_get_location(maps(self), court_region, court_index, NULL);

			if (court != NULL) {
				bind_location_full(binding, LF_QUEST_SITE_DUNGEON, court, TRUE);
				return;
			}
		}
		if (r->person_at_home && location != NULL)
			bind_location_full(binding, LF_QUEST_SITE_EXTERIOR, location, TRUE);
		return;
	}
	switch (r->person_locality) {
	case LF_QUEST_LOCALITY_LOCAL:
		local = location != NULL;
		break;
	case LF_QUEST_LOCALITY_REMOTE:
		local = FALSE;
		break;
	default:
		local = location != NULL && random_index(self, 2) == 0;
		break;
	}
	region = player_region(self);
	lf_quest_binding_init(&home, NULL);
	ok = FALSE;
	if (career >= 0 && career <= 20 && career != (gint)LF_BUILDING_TYPE_HOUSE_FOR_SALE) {
		if (local)
			ok = bind_local_building(self, career, 0, &home, NULL);
		else if (region >= 0)
			ok = bind_remote_building(self, region, career, 0, &home);
	}
	if (!ok && local)
		ok = bind_local_building(self, -1, 1, &home, NULL);
	if (!ok && region >= 0)
		ok = bind_remote_building(self, region, -1, 1, &home);
	if (ok)
		adopt_site(binding, &home);
	lf_quest_binding_clear(&home);
}

/*
 * bind_person:
 * Person.SetResource: the questor (the NPC the offer came from), an
 * individual of FACTION.TXT, a faction or faction type, a career or a
 * social group; then race, gender, name and home.
 */
static gboolean
bind_person(
	LfQuestSessionWorld   *self,
	LfQuest               *quest,
	guint64                uid,
	guint                  resource,
	const LfQuestResource *r,
	LfQuestBinding        *binding
){
	const LfFactionData *faction;
	LfQswPerson *person;
	LfMobileGender gender;
	g_autofree gchar *name = NULL;
	gint region;
	gint faction_id;
	gint career;
	LfNpc *questor;

	(void)quest;
	region = player_region(self);
	career = -1;

	/* --- the questor: an NPC of the world --- */
	questor = questor_npc(self);
	if (r->person_group == LF_QUEST_PERSON_GROUP_QUESTOR && questor != NULL) {
		person = g_new0(LfQswPerson, 1);
		person->uid = uid;
		person->resource = resource;
		person->npc = (LfNpc *)g_object_ref(questor);
		person->questor = TRUE;
		person->marker = -1;
		lf_quest_binding_init(&person->site, NULL);
		g_ptr_array_add(self->persons, person);
		lf_npc_set_quest_person(questor, uid, resource);
		g_free(binding->name);
		binding->name = g_strdup(lf_npc_get_name(questor) != NULL ? lf_npc_get_name(questor) : r->name);
		binding->faction_id = lf_npc_get_faction_id(questor);
		binding->gender = lf_npc_get_gender(questor) == LF_MOBILE_GENDER_FEMALE
		                  ? LF_QUEST_GENDER_FEMALE : LF_QUEST_GENDER_MALE;
		faction = lf_qsw_faction(self, binding->faction_id);
		if (faction != NULL && faction->name != NULL) {
			g_free(binding->faction_name);
			binding->faction_name = g_strdup(faction->name);
		}
		bind_questor_home(self, questor, binding);
		return TRUE;
	}

	/* --- the faction the person belongs to --- */
	if (r->person_group == LF_QUEST_PERSON_GROUP_FACTION) {
		faction_id = r->person_faction;
	} else if (r->person_group == LF_QUEST_PERSON_GROUP_FACTION_TYPE) {
		faction_id = faction_type_faction(self, r->person_faction, region);
	} else if (r->person_group < LF_QUEST_PERSON_GROUP_FACTION_TYPE) {
		/* Local_X.Y groups: the subgroup is the career (all merchants) */
		career = r->person_faction;
		faction_id = career_faction(self, career, region);
	} else {
		career = r->person_group;
		faction_id = career_faction(self, career, region);
	}
	faction = lf_qsw_faction(self, faction_id);

	/* --- gender: witches and prostitutes only have female flats --- */
	if (r->person_gender == LF_QUEST_GENDER_ANY)
		gender = random_index(self, 2) == 0 ? LF_MOBILE_GENDER_MALE : LF_MOBILE_GENDER_FEMALE;
	else
		gender = mobile_gender(r->person_gender);
	if (faction != NULL && (faction->type == (gint)LF_FACTION_TYPE_WITCHES_COVEN ||
	                        faction->id == FACTION_PROSTITUTES))
		gender = LF_MOBILE_GENDER_FEMALE;

	/* --- name: individuals and daedra have their own --- */
	if (faction != NULL && faction->name != NULL &&
	    (faction->type == (gint)LF_FACTION_TYPE_INDIVIDUAL ||
	     faction->type == (gint)LF_FACTION_TYPE_DAEDRA))
		name = g_strdup(faction->name);
	else
		name = random_name(self, region, gender);
	if (name == NULL || *name == '\0') {
		g_free(name);
		name = g_strdup(r->name);
	}

	g_free(binding->name);
	binding->name = g_strdup(name);
	binding->faction_id = faction_id;
	binding->gender = quest_gender(gender);
	if (faction != NULL && faction->name != NULL) {
		g_free(binding->faction_name);
		binding->faction_name = g_strdup(faction->name);
	}
	home_site(self, r,
	          r->person_individual != NULL ||
	          (faction != NULL && faction->type == (gint)LF_FACTION_TYPE_INDIVIDUAL),
	          career, binding);

	/* --- the NPC that stands where the quest puts the person --- */
	person = g_new0(LfQswPerson, 1);
	person->uid = uid;
	person->resource = resource;
	person->marker = -1;
	person->npc = lf_npc_new(LF_NPC_KIND_STATIC, LF_QUEST_PERSON_LOAD_ID(uid, resource));
	lf_npc_set_name(person->npc, name);
	lf_npc_set_faction_id(person->npc, faction_id > 0 ? faction_id : 0);
	lf_npc_set_appearance(person->npc, region_race(region), gender,
	                      faction != NULL && faction->flat1 > 0
	                          ? ((gender == LF_MOBILE_GENDER_FEMALE ? faction->flat2 : faction->flat1) >> 7)
	                          : 0,
	                      faction != NULL && faction->flat1 > 0
	                          ? ((gender == LF_MOBILE_GENDER_FEMALE ? faction->flat2 : faction->flat1) & 0x7f)
	                          : 0,
	                      r->person_face >= 0 ? r->person_face : random_index(self, 24));
	lf_npc_set_service(person->npc, LF_NPC_SERVICE_TALK);
	lf_npc_set_quest_person(person->npc, uid, resource);
	lf_quest_binding_init(&person->site, NULL);
	g_ptr_array_add(self->persons, person);
	return TRUE;
}

/*
 * a probe item for an item resource's group/subgroup; NULL without
 * templates.  M7 U7.1 (main quest block): artifacts and magic items are
 * the main quest's special items (lf_main_quest_make_item(), the same
 * item for the same run and resource).
 */
static LfItem *
make_item(
	LfQuestSessionWorld   *self,
	const LfQuestResource *r,
	guint64                uid,
	guint                  resource,
	gint                   gold
){
	LfItemTemplateTable *templates;

	if (self->session == NULL)
		return NULL;
	templates = lf_session_get_item_templates(self->session);
	if (templates == NULL)
		return NULL;
	if (r->item_kind == LF_QUEST_ITEM_GOLD)
		return lf_item_new_gold(templates, MAX(gold, 1));
	if (r->item_group < 0)
		return NULL;
	/* --- M7 U7.1: artifacts and magic items --- */
	if (lf_main_quest_is_special_item(r)) {
		g_autoptr(GError) error = NULL;
		LfItem *special;

		special = lf_main_quest_make_item(self->session, r, uid, resource, &error);
		if (special != NULL)
			return special;
		g_message("quest world: item %s: %s", r->name, error->message);
		return NULL;
	}
	{
		LfItem *item;

		item = lf_item_new(templates, (LfItemGroup)r->item_group, MAX(r->item_subgroup, 0), NULL);
		/* classic quests use subgroups that are no template index of
		 * groups with one template (S0000017's painting is 13, 3;
		 * Daggerfall Unity's decompiled script says 13, 0): the
		 * group's first template stands in */
		if (item == NULL && r->item_subgroup > 0)
			item = lf_item_new(templates, (LfItemGroup)r->item_group, 0, NULL);
		return item;
	}
}

/*
 * Items take their template's name, foes their enemy name, places a
 * site, persons a person; a place that cannot be found locally or in
 * the region fails the quest (Daggerfall Unity throws there).
 */
static gboolean
world_bind_resource(
	LfQuestWorld    *world,
	LfQuest         *quest,
	guint64          uid,
	guint            resource,
	LfQuestBinding  *binding,
	GError         **error
){
	LfQuestSessionWorld *self;
	const LfQuestResource *r;

	self = LF_QUEST_SESSION_WORLD(world);
	r = lf_quest_get_resource(quest, resource);
	if (self->session == NULL)
		return FALSE;
	switch (r->kind) {
	case LF_QUEST_RESOURCE_ITEM: {
		g_autoptr(LfItem) item = NULL;

		item = make_item(self, r, uid, resource, 1);
		if (item == NULL)
			return FALSE;
		if (r->item_kind != LF_QUEST_ITEM_GOLD) {
			g_free(binding->name);
			binding->name = lf_item_get_name(item);
		}
		return TRUE;
	}
	case LF_QUEST_RESOURCE_FOE: {
		LfEnemyCatalog *catalog;
		const gchar *name;

		catalog = lf_session_get_enemies(self->session);
		name = catalog != NULL ? lf_enemy_catalog_get_name(catalog, r->foe_type) : NULL;
		if (name == NULL)
			return FALSE;
		g_free(binding->name);
		binding->name = g_strdup(name);
		g_free(binding->details);
		binding->details = g_strdup(name);
		return TRUE;
	}
	case LF_QUEST_RESOURCE_PLACE:
		if (!bind_place(self, r, binding, error))
			return FALSE;
		/* a dungeon site keeps the layout it was bound in (smaller dungeons) */
		if (binding->site_kind == LF_QUEST_SITE_DUNGEON && lf_session_get_world(self->session) != NULL)
			lf_world_pin_dungeon_layout(lf_session_get_world(self->session), uid, binding->region,
			                            binding->location);
		return TRUE;
	case LF_QUEST_RESOURCE_PERSON:
		return bind_person(self, quest, uid, resource, r, binding);
	default:
		return FALSE;
	}
}

/* takes a quest person's NPC out of the world (a quest-made one) or unmarks it */
static void
retire_person(
	LfQuestSessionWorld *self,
	LfQswPerson         *person
){
	LfNpcManager *npcs;

	npcs = self->session != NULL ? lf_session_get_npcs(self->session) : NULL;
	if (person->questor) {
		guint64 uid;

		if (lf_npc_get_quest_person(person->npc, &uid, NULL) && uid == person->uid)
			lf_npc_set_quest_person(person->npc, 0, 0);
		return;
	}
	if (npcs != NULL && lf_npc_manager_find(npcs, lf_npc_get_load_id(person->npc)) != NULL)
		lf_npc_manager_remove(npcs, person->npc);
}

/* the journal of a finished run, as one notebook entry */
static void
note_finished(
	LfQuestSessionWorld *self,
	guint64              uid
){
	g_autoptr(GPtrArray) log = NULL;
	g_autoptr(GPtrArray) lines = NULL;
	guint i;

	if (self->machine == NULL)
		return;
	log = lf_quest_machine_get_run_log(self->machine, uid);
	if (log == NULL || log->len == 0)
		return;
	lines = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < log->len; i++) {
		const LfQuestLogEntry *entry;
		guint l;

		entry = (const LfQuestLogEntry *)g_ptr_array_index(log, i);
		for (l = 0; entry->lines != NULL && entry->lines[l] != NULL; l++)
			g_ptr_array_add(lines, g_strdup(entry->lines[l]));
	}
	g_ptr_array_add(lines, NULL);
	g_ptr_array_add(self->finished, g_strdupv((gchar **)lines->pdata));
}

/*
 * The quest ended (tombstoned) or an offer was refused: its journal goes
 * to the notebook's finished quests, its people leave, its placements,
 * spawned-foe records, topics and rumours are forgotten.  Spawned foes
 * stay in the world.
 */
static void
world_quest_ended(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid
){
	LfQuestSessionWorld *self;
	GHashTableIter iter;
	gpointer value;
	gint64 key;
	guint i;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	if (self->machine != NULL && !lf_quest_machine_is_held(self->machine, uid))
		note_finished(self, uid);
	if (self->session != NULL && lf_session_get_world(self->session) != NULL)
		lf_world_unpin_dungeon_layout(lf_session_get_world(self->session), uid);
	for (i = self->placements->len; i > 0; i--) {
		if (((LfQswPlacement *)g_ptr_array_index(self->placements, i - 1))->uid == uid)
			g_ptr_array_remove_index(self->placements, i - 1);
	}
	for (i = self->persons->len; i > 0; i--) {
		LfQswPerson *person;

		person = (LfQswPerson *)g_ptr_array_index(self->persons, i - 1);
		if (person->uid != uid)
			continue;
		retire_person(self, person);
		g_ptr_array_remove_index(self->persons, i - 1);
	}
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((LfQswSpawnedFoe *)value)->uid == uid)
			g_hash_table_iter_remove(&iter);
	}
	for (i = self->foe_items->len; i > 0; i--) {
		if (g_array_index(self->foe_items, LfQswFoeItem, i - 1).uid == uid)
			g_array_remove_index(self->foe_items, i - 1);
	}
	for (i = self->foe_spells->len; i > 0; i--) {
		if (g_array_index(self->foe_spells, LfQswFoeItem, i - 1).uid == uid)
			g_array_remove_index(self->foe_spells, i - 1);
	}
	key = (gint64)uid;
	g_hash_table_remove(self->quest_factions, &key);
	if (self->session != NULL && lf_session_get_talk(self->session) != NULL) {
		LfTalkManager *talk;

		talk = lf_session_get_talk(self->session);
		lf_talk_manager_remove_quest_topics(talk, uid);
		lf_rumor_mill_remove_quest(lf_talk_manager_get_rumor_mill(talk), uid);
	}
}

/*
 * IsPlayerAtBuildingType (p1 0) / IsPlayerAtDungeonType (p1 1): the
 * building the player is in, by type and (guild halls) faction; the
 * dungeon by its MAPS.BSA dungeon type.
 */
static gboolean
world_is_player_at_type(
	LfQuestWorld *world,
	gint          p1,
	gint          p2,
	gint          p3
){
	LfQuestSessionWorld *self;
	LfLocation *location;
	Here here;

	self = LF_QUEST_SESSION_WORLD(world);
	where(self, &here);
	if (p1 == 0) {
		if (here.space != LF_SPACE_INTERIOR)
			return FALSE;
		return lf_quest_sites_player_at_building_type(here.building_type,
		                                              lf_qsw_building_faction(self, here.key),
		                                              p2, p3);
	}
	if (p1 != 1 || here.space != LF_SPACE_DUNGEON)
		return FALSE;
	if (p2 == -1)
		return TRUE;
	location = current_location(self);
	return location != NULL && (gint)lf_location_get_summary(location)->dungeon_type == p2;
}

/* TravelTimeCalculator: a cautious trip on foot from the player's pixel */
static gint
world_get_travel_minutes(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	LfQuestSessionWorld *self;
	LfTravelOptions options;
	gint x;
	gint y;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL || site->map_x < 0 || site->map_y < 0 ||
	    !lf_travel_get_player_pixel(self->session, &x, &y))
		return -1;
	/* Clock's CalculateTravelTime(position, true, false, false, false,
	 * false): cautious, camping, on foot (lf_travel_options_init() would
	 * leave the ship on, whose sea crossings shorten every quest's clock) */
	lf_travel_options_init(&options);
	options.speed_cautious = TRUE;
	options.sleep_inn = FALSE;
	options.travel_ship = FALSE;
	return lf_travel_time_calculate(maps(self), x, y, site->map_x, site->map_y, &options, NULL);
}

/*
 * place npc / place item / place foe / create npc: persons move to the
 * site (one site at a time); items and foes are spawned when the player
 * is there.
 */
static void
world_place_resource(
	LfQuestWorld         *world,
	LfQuest              *quest,
	guint64               uid,
	guint                 resource,
	const LfQuestBinding *site,
	gint                  marker
){
	LfQuestSessionWorld *self;
	LfQswPlacement *placement;
	LfQswPerson *person;
	LfQuestBinding *copy;

	self = LF_QUEST_SESSION_WORLD(world);
	if (lf_quest_get_resource(quest, resource)->kind == LF_QUEST_RESOURCE_PERSON) {
		person = lf_qsw_find_person(self, uid, resource);
		if (person == NULL || person->questor)
			return;
		lf_quest_binding_clear(&person->site);
		copy = lf_quest_binding_copy(site);
		person->site = *copy;
		g_free(copy);
		person->marker = marker;
		if (person->site.site_kind == LF_QUEST_SITE_BUILDING)
			lf_npc_set_building_key(person->npc, person->site.building);
		return;
	}
	placement = g_new0(LfQswPlacement, 1);
	placement->uid = uid;
	placement->resource = resource;
	copy = lf_quest_binding_copy(site);
	placement->site = *copy;
	g_free(copy);
	placement->marker = marker;
	g_ptr_array_add(self->placements, placement);
}

/* hide npc, destroy npc, mute npc ...: the person's presence follows its flags */
static void
world_resource_changed(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	guint         flags
){
	LfQuestSessionWorld *self;
	LfQswPerson *person;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	person = lf_qsw_find_person(self, uid, resource);
	if (person != NULL) {
		person->flags = flags;
		if ((flags & (LF_QUEST_RESOURCE_FLAG_HIDDEN | LF_QUEST_RESOURCE_FLAG_DESTROYED)) != 0 &&
		    !person->questor)
			retire_person(self, person);
		return;
	}
	request(self, uid, "resource", (gint)resource, NULL);
}

/* ------------------------------------------------------------------ */
/* items                                                               */
/* ------------------------------------------------------------------ */

static gboolean
world_player_has_item(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	LfQuestSessionWorld *self;
	LfEntity *p;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	p = player(self);
	return p != NULL && find_quest_item(self, lf_entity_get_items(p), uid, item) != NULL;
}

/* remembers which LfItem a quest item resource is */
static void
remember_item(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource,
	LfItem              *item
){
	guint64 *value;

	value = g_new(guint64, 1);
	*value = lf_item_get_uid(item);
	g_hash_table_insert(self->items, item_key(uid, resource), value);
	/* quest items never stack: S0000022's lich dust merged into the dust
	 * S0000018 had left with the player and was lost to its quest */
	lf_item_set_quest_uid(item, uid);
}

static gboolean give_to_target(LfQuestSessionWorld *self, LfQuest *quest, guint64 uid,
                               guint item, guint target);

/*
 * The quest item enters the player's inventory (gold the purse); a
 * reward offered on completion goes straight to the inventory too.
 * Items for a foe go to its enemy (M7 U7.1, give_to_target()); items
 * for a person leave the player; anything else is a request.
 */
static void
world_give_item(
	LfQuestWorld      *world,
	LfQuest           *quest,
	guint64            uid,
	guint              item,
	gint               target,
	LfQuestGivePcMode  mode
){
	LfQuestSessionWorld *self;
	const LfQuestResource *r;
	g_autoptr(LfItem) it = NULL;
	LfEntity *p;

	(void)mode;
	self = LF_QUEST_SESSION_WORLD(world);
	r = lf_quest_get_resource(quest, item);
	p = player(self);
	if (target >= 0) {
		if (!give_to_target(self, quest, uid, item, (guint)target))
			request(self, uid, "give-item", target, r->name);
		return;
	}
	if (p == NULL)
		return;
	if (r->item_kind == LF_QUEST_ITEM_GOLD && self->machine != NULL) {
		const LfQuestBinding *binding;

		binding = lf_quest_machine_get_binding(self->machine, uid, r->name);
		lf_entity_set_gold(p, lf_entity_get_gold(p) + MAX(binding != NULL ? binding->gold : 1, 1));
		return;
	}
	if (find_quest_item(self, lf_entity_get_items(p), uid, item) != NULL)
		return;
	it = make_item(self, r, uid, item, 1);
	if (it == NULL) {
		request(self, uid, "give-item", -1, r->name);
		return;
	}
	remember_item(self, uid, item, it);
	lf_item_collection_add(lf_entity_get_items(p), it);
}

static void
world_take_item(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	LfQuestSessionWorld *self;
	LfItem *held;
	LfEntity *p;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	p = player(self);
	if (p == NULL)
		return;
	held = find_quest_item(self, lf_entity_get_items(p), uid, item);
	if (held != NULL)
		lf_item_collection_remove(lf_entity_get_items(p), held);
}

/* ------------------------------------------------------------------ */
/* foes                                                                */
/* ------------------------------------------------------------------ */

/* a spot 5 metres around the player, spread by @index */
static void
spawn_point(
	LfQuestSessionWorld *self,
	guint                index,
	gfloat              *feet
){
	LfCollisionWorld *collision;
	gfloat player[3];
	guint k;

	lf_session_get_player_position(self->session, player);
	collision = lf_session_get_world(self->session) != NULL
	            ? lf_world_get_collision(lf_session_get_world(self->session)) : NULL;
	/* M24: in the player's sight, on a floor: SPAWN_DISTANCE out along
	 * the foe's angle, short of the first wall at the waist, on the floor
	 * below; another angle when that leaves under SPAWN_MIN (a house's
	 * small room).  A fixed 5 m put a rat quest's rats and bats in the
	 * walls of Daggerfall's houses, where no swing or walk reached them */
	for (k = 0; collision != NULL && k < 8; k++) {
		LfCollisionHit hit;
		gfloat angle = (gfloat)index * 1.3f + (gfloat)k * 0.785f;
		gfloat from[3];
		gfloat direction[3];
		gfloat reach = SPAWN_DISTANCE;
		gfloat probe[3];
		gfloat height;

		from[0] = player[0];
		from[1] = player[1] + 1.0f;
		from[2] = player[2];
		direction[0] = cosf(angle);
		direction[1] = 0.0f;
		direction[2] = sinf(angle);
		if (lf_collision_world_raycast(collision, from, direction, SPAWN_DISTANCE, &hit))
			reach = MIN(SPAWN_DISTANCE, hit.distance - SPAWN_WALL_GAP);
		if (reach < SPAWN_MIN)
			continue;
		probe[0] = player[0] + direction[0] * reach;
		probe[1] = player[1] + 1.0f;
		probe[2] = player[2] + direction[2] * reach;
		if (!lf_collision_world_probe_ground(collision, probe, 3.0f, &height) || fabsf(height - player[1]) > 1.5f)
			continue;
		feet[0] = probe[0];
		feet[1] = height;
		feet[2] = probe[2];
		return;
	}
	/* no collision (tests) or nowhere clear: as before */
	memcpy(feet, player, sizeof(gfloat) * 3);
	feet[0] += SPAWN_DISTANCE * cosf((gfloat)index * 1.3f);
	feet[2] += SPAWN_DISTANCE * sinf((gfloat)index * 1.3f);
}

/*
 * grounded:
 * A marker lowered onto the floor below it, when the floor is found.
 * Inside buildings (@from_below) the classic editor markers hang at the
 * room's ceiling height (y -40 in a 3.2 m room) and the game drops what
 * stands there to the floor; the collision here is double sided, so a
 * probe from the marker itself would stop on the ceiling's plane, the
 * very surface Daggerfall Unity's one-sided ray passes.  The probe then
 * starts half a metre below the marker (under the ceiling's slab and its
 * beams), and only when that finds nothing (a
 * marker at floor level) from the marker.
 */
static void
grounded(
	LfQuestSessionWorld *self,
	const gfloat        *marker,
	gboolean             from_below,
	gfloat              *feet
){
	LfCollisionWorld *collision;
	gfloat below[3];
	gfloat height;

	feet[0] = marker[0];
	feet[1] = marker[1];
	feet[2] = marker[2];
	collision = lf_world_get_collision(lf_session_get_world(self->session));
	if (collision == NULL)
		return;
	memcpy(below, marker, sizeof(below));
	below[1] -= MARKER_UNDER_CEILING;
	if (from_below && lf_collision_world_probe_ground(collision, below, MARKER_GROUND_DROP, &height)) {
		feet[1] = height;
		return;
	}
	if (lf_collision_world_probe_ground(collision, marker, MARKER_GROUND_DROP, &height))
		feet[1] = height;
}

/*
 * the markers of the space the player is in that a site offers:
 * the building's (from its block data) or the dungeon's
 */
static GArray *
site_markers(
	LfQuestSessionWorld  *self,
	const LfQuestBinding *site,
	gboolean              items
){
	GArray *out;
	LfLocation *location;

	out = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
	location = current_location(self);
	if (location == NULL)
		return out;
	if (site->site_kind == LF_QUEST_SITE_BUILDING) {
		const LfQuestSiteBuilding *b;

		b = building_of(self, location, site->building);
		if (b != NULL) {
			GArray *src;

			src = items && b->item_markers->len > 0 ? b->item_markers : b->spawn_markers;
			if (src->len == 0)
				src = b->item_markers;
			g_array_append_vals(out, src->data, src->len);
		}
	} else if (site->site_kind == LF_QUEST_SITE_DUNGEON) {
		g_autoptr(GArray) spawn = NULL;
		g_autoptr(GArray) item = NULL;
		GArray *src;

		spawn = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
		item = g_array_new(FALSE, FALSE, sizeof(LfQuestMarker));
		dungeon_markers(self, location, spawn, item);
		src = items && item->len > 0 ? item : spawn;
		if (src->len == 0)
			src = item;
		g_array_append_vals(out, src->data, src->len);
	}
	return out;
}

/* the reachable_way() test's session and how lax it is */
typedef struct {
	LfSession *session;
	gboolean   locks;     /* a lesser lock may be picked or bashed on the way */
} ReachQuery;

/* a way the player may walk on the way to an item's marker: no door held
 * by magic (a lock of LF_ACTION_DOOR_MAGIC_LOCK or more opens only to an
 * Open spell of that level), and on the strict pass no locked door at
 * all; a lever, a leap or a drop is the player's */
static gboolean
reachable_way(
	guint64  load_id,
	gpointer user_data
){
	ReachQuery *query = (ReachQuery *)user_data;
	LfSession *session = query->session;
	LfActionSystem *actions = lf_session_get_action_system(session);
	LfWorld *world = lf_session_get_world(session);
	LfScene *scene = world != NULL ? lf_world_get_scene(world) : NULL;
	LfSceneObject *object;

	/* the mesh's own links: the strict pass walks only; the lax one
	 * also leaps and jumps; never a one-way drop or a long fall, which
	 * an approach to a person does not take and which may leave the
	 * player no way back */
	if (load_id == LF_NAV_MESH_DROP_ID || lf_nav_mesh_decode_fall(load_id, NULL))
		return FALSE;
	if (load_id == LF_NAV_MESH_LEAP_ID || lf_nav_mesh_decode_jump(load_id, NULL, NULL))
		return query->locks;
	object = scene != NULL ? lf_scene_find_object(scene, load_id) : NULL;

	if (object == NULL || actions == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
		return TRUE;
	return lf_action_system_is_open(actions, object) ||
	       lf_action_system_get_door_lock(actions, object) < (query->locks ? LF_ACTION_DOOR_MAGIC_LOCK : 1);
}

/*
 * reachable_marker:
 * enhancements.reachable-quest-items: from @index on, the first of
 * @markers the player can walk to from where they stand in the dungeon
 * (a run's cloak lay in Castle Llugwych behind a door held by magic, a
 * lock 20 that only a level 20 Open spell opens, and the story stopped
 * there); @index itself when none is, or the walk is not known.
 */
static guint
reachable_marker(
	LfQuestSessionWorld  *self,
	const LfQuestBinding *site,
	GArray               *markers,
	guint                 index
){
	g_autoptr(GError) error = NULL;
	gboolean enabled = TRUE;
	LfNavigator *navigator;
	LfWorld *world;
	gfloat feet[3];
	guint pass;
	guint k;

	if (self->session == NULL || site->site_kind != LF_QUEST_SITE_DUNGEON || markers->len < 2)
		return index;
	g_object_get(lf_session_get_config(self->session), "enhancements-reachable-quest-items", &enabled, NULL);
	world = lf_session_get_world(self->session);
	if (!enabled || world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return index;
	navigator = lf_navigator_ensure_for_world(world, &error);
	if (navigator == NULL)
		return index;
	lf_session_get_player_position(self->session, feet);
	/* first a marker behind no locked door at all (a lesser lock is
	 * picked or bashed by luck: a run's walk to marker 1 of Castle
	 * Llugwych stood at one for minutes), then one behind lesser locks */
	for (pass = 0; pass < 2; pass++) {
		ReachQuery query;

		query.session = self->session;
		query.locks = pass == 1;
		for (k = 0; k < markers->len; k++) {
			guint at = (index + k) % markers->len;
			g_autoptr(GError) none = NULL;
			g_autofree gfloat *path = NULL;
			guint n = 0;

			path = lf_navigator_find_path(navigator, feet, g_array_index(markers, LfQuestMarker, at).position, 0,
			                              reachable_way, &query, NULL, &n, &none);
			if (path != NULL) {
				if (at != index)
					g_debug("quest: marker %u of %u is out of the player's way; marker %u instead%s", index,
					        markers->len, at, pass == 1 ? " (behind a lesser lock)" : "");
				return at;
			}
		}
	}
	return index;
}

/*
 * where_to_put:
 * QuestMarker selection: marker @marker of the site's (or, -1, the
 * resource's own pick, spread over the markers by resource index); next
 * to the player when the site has no markers in the active space.  @reach
 * (an item, a person, a foe): one the player can walk to (reachable_marker()).
 */
static void
where_to_put(
	LfQuestSessionWorld  *self,
	const LfQuestBinding *site,
	gint                  marker,
	guint                 spread,
	gboolean              items,
	gboolean              reach,
	gfloat               *feet
){
	g_autoptr(GArray) markers = NULL;
	guint index;

	markers = site_markers(self, site, items);
	if (markers->len == 0) {
		spawn_point(self, spread, feet);
		return;
	}
	index = marker >= 0 ? (guint)marker % markers->len : spread % markers->len;
	if (reach)
		index = reachable_marker(self, site, markers, index);
	grounded(self, g_array_index(markers, LfQuestMarker, index).position,
	         site->site_kind == LF_QUEST_SITE_BUILDING, feet);
}

static void foe_spawned(LfQuestSessionWorld *self, LfEnemy *enemy, guint64 uid, guint foe);
static void restrain_foe(LfQuestSessionWorld *self, guint64 uid, guint foe, gboolean restrained);
static void queue_foe_spell(LfQuestSessionWorld *self, guint64 uid, guint foe, gint spell);

/* records an enemy spawned for a quest foe */
static void
track_foe(
	LfQuestSessionWorld *self,
	LfEnemy             *enemy,
	guint64              uid,
	guint                foe
){
	LfQswSpawnedFoe *record;
	gint64 *key;

	record = g_new0(LfQswSpawnedFoe, 1);
	record->uid = uid;
	record->foe = foe;
	key = g_new(gint64, 1);
	*key = (gint64)lf_entity_get_load_id(LF_ENTITY(enemy));
	g_hash_table_insert(self->spawned, key, record);
	/* G9: the town watch leaves a quest's foe to the player */
	lf_enemy_set_quest_foe(enemy, TRUE);
	foe_spawned(self, enemy, uid, foe);
}

static gint
spawn_enemies(
	LfQuestSessionWorld  *self,
	guint64               uid,
	guint                 foe,
	gint                  foe_type,
	gint                  count,
	const LfQuestBinding *site,
	gint                  marker
){
	LfEntityManager *entities;
	gint spawned;
	gint i;

	if (self->session == NULL)
		return 0;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL || lf_session_get_enemies(self->session) == NULL)
		return 0;
	spawned = 0;
	for (i = 0; i < count; i++) {
		LfEnemy *enemy;
		gfloat feet[3];

		/* M24: a foe at a dungeon's marker is one the player can walk
		 * to as well (Hircine's wereboar stood off the walk mesh of The
		 * Masoleum of Inverivaran and Ruins of Gaercroft's Hold, r195,
		 * and the quest's clock ran out on the fight's "no path") */
		if (site != NULL)
			where_to_put(self, site, marker, foe + (guint)i, FALSE, TRUE, feet);
		else
			spawn_point(self, (guint)i, feet);
		enemy = lf_entity_manager_spawn_enemy(entities, foe_type, feet, NULL);
		if (enemy == NULL)
			continue;
		track_foe(self, enemy, uid, foe);
		spawned++;
	}
	return spawned;
}

/* "send" foes only come where the player is in a location (not a dungeon) */
static gint
world_spawn_foe(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         foe,
	gint          count,
	gboolean      send
){
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(world);
	if (send && !world_is_player_in_town(world))
		return 0;
	return spawn_enemies(self, uid, foe, lf_quest_get_resource(quest, foe)->foe_type, count,
	                     NULL, -1);
}

/* kill and remove act on the enemies this world spawned for the foe */
static void
world_foe_command(
	LfQuestWorld      *world,
	LfQuest           *quest,
	guint64            uid,
	guint              foe,
	LfQuestFoeCommand  command,
	gint               value,
	const gchar       *text
){
	LfQuestSessionWorld *self;
	g_autoptr(GPtrArray) targets = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer record;
	LfEntityManager *entities;
	guint i;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	if (command == LF_QUEST_FOE_RESTRAIN || command == LF_QUEST_FOE_UNRESTRAIN) {
		restrain_foe(self, uid, foe, command == LF_QUEST_FOE_RESTRAIN);
		return;
	}
	if (command == LF_QUEST_FOE_CAST_SPELL && text == NULL && value >= 0) {
		queue_foe_spell(self, uid, foe, value);
		return;
	}
	if (command != LF_QUEST_FOE_KILL && command != LF_QUEST_FOE_REMOVE) {
		g_autofree gchar *what = NULL;

		what = g_strconcat("foe:", lf_enum_to_nick(LF_TYPE_QUEST_FOE_COMMAND, (gint)command), NULL);
		request(self, uid, what, value, text);
		return;
	}
	if (self->session == NULL)
		return;
	entities = lf_session_get_entities(self->session);
	targets = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, &key, &record)) {
		LfEntity *entity;

		if (((LfQswSpawnedFoe *)record)->uid != uid || ((LfQswSpawnedFoe *)record)->foe != foe)
			continue;
		entity = lf_entity_manager_find(entities, (guint64)*(gint64 *)key);
		if (entity != NULL)
			g_ptr_array_add(targets, entity);
	}
	for (i = 0; i < targets->len; i++) {
		LfEntity *entity;

		entity = (LfEntity *)g_ptr_array_index(targets, i);
		if (command == LF_QUEST_FOE_KILL)
			lf_entity_die(entity, NULL);
		else
			lf_entity_manager_remove(entities, entity);
	}
}

/* ------------------------------------------------------------------ */
/* M7 U7.1 (main quest block): what the story's foes carry and do      */
/* ------------------------------------------------------------------ */

/*
 * the live enemies this world spawned for a run's foe (borrowed), in
 * no particular order
 */
static GPtrArray *
foe_enemies(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                foe
){
	GPtrArray *out;
	GHashTableIter iter;
	gpointer key;
	gpointer record;
	LfEntityManager *entities;

	out = g_ptr_array_new();
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (entities == NULL)
		return out;
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, &key, &record)) {
		LfEntity *entity;

		if (((LfQswSpawnedFoe *)record)->uid != uid || ((LfQswSpawnedFoe *)record)->foe != foe)
			continue;
		entity = lf_entity_manager_find(entities, (guint64)*(gint64 *)key);
		if (entity != NULL && LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity))
			g_ptr_array_add(out, entity);
	}
	return out;
}

/*
 * Foe.QueueItem / QuestResourceBehaviour.AddItemQueue: the quest item
 * goes into the enemy's inventory, so its corpse holds it (the loot
 * system moves an enemy's inventory into its corpse).  The player's copy
 * moves when the player has it (GiveItem removes it from the player),
 * otherwise the item is made now and remembered as the quest's item.
 */
static void
arm_enemy(
	LfQuestSessionWorld *self,
	LfQuest             *quest,
	guint64              uid,
	guint                item,
	LfEntity            *enemy
){
	g_autoptr(LfItem) made = NULL;
	LfItem *held;
	LfEntity *p;

	p = player(self);
	held = p != NULL ? find_quest_item(self, lf_entity_get_items(p), uid, item) : NULL;
	if (held != NULL) {
		lf_item_collection_transfer(lf_entity_get_items(p), held, lf_entity_get_items(enemy));
		return;
	}
	made = make_item(self, lf_quest_get_resource(quest, item), uid, item, 1);
	if (made == NULL)
		return;
	remember_item(self, uid, item, made);
	lf_item_collection_add(lf_entity_get_items(enemy), made);
}

/*
 * give_to_target:
 * "give item ITEM to FOE": the foe's live enemy carries it, or the first
 * one spawned later (the queue, saved as "foe-items").  "give item to
 * PERSON": persons carry nothing here; the item leaves the player as
 * Daggerfall Unity's GiveItem takes it.  FALSE for other targets (a
 * request).
 */
static gboolean
give_to_target(
	LfQuestSessionWorld *self,
	LfQuest             *quest,
	guint64              uid,
	guint                item,
	guint                target
){
	const LfQuestResource *t;

	if (target >= lf_quest_get_resource_count(quest))
		return FALSE;
	t = lf_quest_get_resource(quest, target);
	if (t->kind == LF_QUEST_RESOURCE_FOE) {
		g_autoptr(GPtrArray) enemies = NULL;
		LfQswFoeItem queued;

		enemies = foe_enemies(self, uid, target);
		if (enemies->len > 0) {
			arm_enemy(self, quest, uid, item, (LfEntity *)g_ptr_array_index(enemies, 0));
			return TRUE;
		}
		queued.uid = uid;
		queued.foe = target;
		queued.item = item;
		g_array_append_val(self->foe_items, queued);
		return TRUE;
	}
	if (t->kind == LF_QUEST_RESOURCE_PERSON) {
		LfItem *held;
		LfEntity *p;

		p = player(self);
		held = p != NULL ? find_quest_item(self, lf_entity_get_items(p), uid, item) : NULL;
		if (held != NULL)
			lf_item_collection_remove(lf_entity_get_items(p), held);
		return TRUE;
	}
	return FALSE;
}

/* restrain foe / unrestrain foe: its enemies are not hostile meanwhile */
static void
restrain_foe(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                foe,
	gboolean             restrained
){
	g_autoptr(GPtrArray) enemies = NULL;
	guint i;

	enemies = foe_enemies(self, uid, foe);
	for (i = 0; i < enemies->len; i++)
		lf_enemy_set_hostile(LF_ENEMY(g_ptr_array_index(enemies, i)), !restrained);
}

/*
 * QuestResourceBehaviour.CastSpellQueue: a SPELLS.STD spell the enemy
 * casts on itself, past the saving throws
 */
static void
cast_on_enemy(
	LfQuestSessionWorld *self,
	LfEntity            *enemy,
	gint                 spell
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(GError) error = NULL;
	LfMagic *magic;

	magic = self->session != NULL ? lf_session_get_magic(self->session) : NULL;
	if (magic == NULL || lf_entity_get_effects(enemy) == NULL)
		return;
	settings = lf_effect_registry_classic_spell_settings(lf_magic_get_registry(magic), spell, &error);
	if (settings == NULL) {
		g_message("quest world: cast spell %d on a foe: %s", spell, error->message);
		return;
	}
	bundle = lf_effect_bundle_new(settings, enemy);
	lf_effect_manager_assign_bundle(lf_entity_get_effects(enemy), bundle,
	                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS);
}

/*
 * cast spell N on FOE (Foe.QueueSpell): the foe's live enemies get it now,
 * every enemy spawned for the foe later too (the queue, saved as
 * "foe-spells")
 */
static void
queue_foe_spell(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                foe,
	gint                 spell
){
	g_autoptr(GPtrArray) enemies = NULL;
	LfQswFoeItem queued;
	guint i;

	queued.uid = uid;
	queued.foe = foe;
	queued.item = (guint)spell;
	g_array_append_val(self->foe_spells, queued);
	enemies = foe_enemies(self, uid, foe);
	for (i = 0; i < enemies->len; i++)
		cast_on_enemy(self, (LfEntity *)g_ptr_array_index(enemies, i), spell);
}

/*
 * a new enemy of a quest foe: the items queued for the foe, its spells,
 * and the foe's restraint (QuestResourceBehaviour: restrained foes spawn
 * non-hostile)
 */
static void
foe_spawned(
	LfQuestSessionWorld *self,
	LfEnemy             *enemy,
	guint64              uid,
	guint                foe
){
	LfQuest *quest;
	guint i;

	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	if (quest == NULL || foe >= lf_quest_get_resource_count(quest))
		return;
	for (i = 0; i < self->foe_items->len;) {
		LfQswFoeItem queued;

		queued = g_array_index(self->foe_items, LfQswFoeItem, i);
		if (queued.uid != uid || queued.foe != foe) {
			i++;
			continue;
		}
		g_array_remove_index(self->foe_items, i);
		arm_enemy(self, quest, uid, queued.item, LF_ENTITY(enemy));
	}
	for (i = 0; i < self->foe_spells->len; i++) {
		const LfQswFoeItem *spell;

		spell = &g_array_index(self->foe_spells, LfQswFoeItem, i);
		if (spell->uid == uid && spell->foe == foe)
			cast_on_enemy(self, LF_ENTITY(enemy), (gint)spell->item);
	}
	if ((lf_quest_machine_get_resource_flags(self->machine, uid,
	                                         lf_quest_get_resource(quest, foe)->name) &
	     LF_QUEST_RESOURCE_FLAG_RESTRAINED) != 0)
		lf_enemy_set_hostile(enemy, FALSE);
}

/* ------------------------------------------------------------------ */
/* presentation                                                        */
/* ------------------------------------------------------------------ */

/*
 * HUD lines go to the session's message line; notes to the notebook,
 * message boxes to its message history (PlayerNotebook); then the
 * signal the windows and the hooks follow.
 */
static void
world_show_message(
	LfQuestWorld        *world,
	LfQuest             *quest,
	guint64              uid,
	LfQuestMessageKind   kind,
	guint                message,
	const gchar * const *lines
){
	LfQuestSessionWorld *self;
	guint i;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	if (kind == LF_QUEST_MESSAGE_HUD && self->session != NULL) {
		for (i = 0; lines != NULL && lines[i] != NULL; i++)
			lf_session_post_message(self->session, lines[i]);
	}
	if (lines != NULL && kind == LF_QUEST_MESSAGE_NOTE)
		g_ptr_array_add(self->notes, g_strdupv((gchar **)lines));
	if (lines != NULL && (kind == LF_QUEST_MESSAGE_POPUP || kind == LF_QUEST_MESSAGE_QUEST_COMPLETE))
		g_ptr_array_add(self->messages, g_strdupv((gchar **)lines));
	g_signal_emit(self, signals[SIGNAL_SHOW_MESSAGE], 0, uid, kind, message, lines);
}

static void
world_show_prompt(
	LfQuestWorld        *world,
	LfQuest             *quest,
	guint64              uid,
	guint                prompt,
	guint                message,
	const gchar * const *lines,
	const gint          *buttons,
	guint                n_buttons
){
	(void)quest;
	(void)buttons;
	(void)n_buttons;
	g_signal_emit(LF_QUEST_SESSION_WORLD(world), signals[SIGNAL_SHOW_PROMPT], 0,
	              uid, prompt, message, lines);
}

/* "add dialog": one quest topic per resource, answered by its anyInfo message */
static void
add_topic(
	LfQuestSessionWorld *self,
	LfTalkManager       *talk,
	LfQuest             *quest,
	guint64              uid,
	gint                 resource
){
	const LfQuestResource *r;
	const LfQuestBinding *binding;
	g_auto(GStrv) answers = NULL;
	LfTalkQuestion question;

	if (resource < 0 || (guint)resource >= lf_quest_get_resource_count(quest))
		return;
	r = lf_quest_get_resource(quest, (guint)resource);
	switch (r->kind) {
	case LF_QUEST_RESOURCE_PLACE:  question = LF_TALK_QUESTION_QUEST_LOCATION; break;
	case LF_QUEST_RESOURCE_PERSON: question = LF_TALK_QUESTION_QUEST_PERSON; break;
	case LF_QUEST_RESOURCE_ITEM:   question = LF_TALK_QUESTION_QUEST_ITEM; break;
	default:                       return;
	}
	binding = self->machine != NULL ? lf_quest_machine_get_binding(self->machine, uid, r->name) : NULL;
	if (r->info_message != 0 && self->machine != NULL)
		answers = lf_quest_machine_expand_message(self->machine, uid, r->info_message, -1);
	lf_talk_manager_add_quest_topic(talk, uid, question, r->name,
	                                binding != NULL && binding->name != NULL ? binding->name : r->name,
	                                (const gchar *const *)answers);
	/*
	 * asking about a place shows it on the town map (DFU discovers it);
	 * only in the place's own town: a building key means nothing in
	 * another town's directory (U8.2: a quest place of another town was
	 * marking whatever building of the current town had the same key;
	 * #LfQuestGuidance marks it when the player gets there)
	 */
	if (r->kind == LF_QUEST_RESOURCE_PLACE && binding != NULL &&
	    binding->site_kind == LF_QUEST_SITE_BUILDING && self->session != NULL &&
	    lf_session_get_buildings(self->session) != NULL) {
		LfLocation *town;

		town = lf_building_directory_get_location(lf_session_get_buildings(self->session));
		if (town != NULL && (gint)lf_location_get_region_index(town) == binding->region &&
		    (gint)lf_location_get_location_index(town) == binding->location)
			lf_building_directory_mark_discovered(lf_session_get_buildings(self->session),
			                                      binding->building);
	}
}

/*
 * talk: topics of "add dialog" / "dialog link", rumours to the rumour
 * mill (the post-quest ones outlive the quest), questors marked through
 * their resource flags (the click handler reads them)
 */
static void
world_talk(
	LfQuestWorld    *world,
	LfQuest         *quest,
	guint64          uid,
	LfQuestTalkKind  kind,
	gint             place,
	gint             person,
	gint             item,
	guint            message
){
	LfQuestSessionWorld *self;
	LfTalkManager *talk;

	self = LF_QUEST_SESSION_WORLD(world);
	talk = self->session != NULL ? lf_session_get_talk(self->session) : NULL;
	switch (kind) {
	case LF_QUEST_TALK_ADD_DIALOG:
	case LF_QUEST_TALK_DIALOG_LINK:
		if (talk == NULL)
			break;
		add_topic(self, talk, quest, uid, place);
		add_topic(self, talk, quest, uid, person);
		add_topic(self, talk, quest, uid, item);
		return;
	case LF_QUEST_TALK_RUMOR: {
		g_auto(GStrv) lines = NULL;

		if (talk == NULL || self->machine == NULL || message == 0)
			break;
		lines = lf_quest_machine_expand_message(self->machine, uid, message, -1);
		if (lines == NULL)
			return;
		lf_rumor_mill_add_quest_rumor(lf_talk_manager_get_rumor_mill(talk),
		                              message == LF_QUEST_MSG_ID_RUMORS_POST_SUCCESS ||
		                              message == LF_QUEST_MSG_ID_RUMORS_POST_FAILURE ? 0 : uid,
		                              (const gchar *const *)lines);
		return;
	}
	case LF_QUEST_TALK_ADD_QUESTOR:
	case LF_QUEST_TALK_DROP_QUESTOR:
		return;
	default:
		break;
	}
	{
		g_autofree gchar *what = NULL;

		what = g_strconcat("talk:", lf_enum_to_nick(LF_TYPE_QUEST_TALK_KIND, (gint)kind), NULL);
		request(self, uid, what, person >= 0 ? person : (gint)message, NULL);
	}
}

static void
world_escort_face(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	gboolean      add
){
	(void)quest;
	request(LF_QUEST_SESSION_WORLD(world), uid, add ? "face:add" : "face:drop", (gint)resource, NULL);
}

/* reveal location: the travel map shows it; a building of this town its plate */
static void
world_reveal(
	LfQuestWorld         *world,
	const LfQuestBinding *site,
	gboolean              read_map
){
	LfQuestSessionWorld *self;
	LfTravel *travel;
	LfBuildingDirectory *directory;
	g_autofree gchar *note = NULL;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL || site->map_x < 0)
		return;
	travel = lf_session_get_travel(self->session);
	if (travel != NULL)
		lf_travel_discover(travel, site->map_x, site->map_y);
	directory = lf_session_get_buildings(self->session);
	if (site->site_kind == LF_QUEST_SITE_BUILDING && directory != NULL &&
	    same_location(lf_building_directory_get_location(directory), current_location(self)))
		lf_building_directory_mark_discovered(directory, site->building);
	/* "read map": the notebook remembers where the place is */
	if (read_map && site->location_name != NULL) {
		gchar *lines[2];

		note = g_strdup_printf("%s, %s", site->name != NULL ? site->name : site->location_name,
		                       site->region_name != NULL ? site->region_name : site->location_name);
		lines[0] = note;
		lines[1] = NULL;
		g_ptr_array_add(self->notes, g_strdupv(lines));
	}
}

/* teleport pc: into the building or dungeon (its marker), or to the town */
static gboolean
world_teleport(
	LfQuestWorld         *world,
	const LfQuestBinding *site,
	gint                  marker
){
	LfQuestSessionWorld *self;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *w;
	gboolean ok;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL || site->region < 0 || site->location < 0)
		return FALSE;
	w = lf_session_get_world(self->session);
	location = lf_maps_file_get_location(maps(self), (guint)site->region, (guint)site->location,
	                                     &error);
	if (location == NULL)
		return FALSE;
	switch (site->site_kind) {
	case LF_QUEST_SITE_BUILDING: {
		guint bx;
		guint by;
		guint record;

		lf_building_directory_split_key(site->building, &bx, &by, &record);
		ok = lf_world_enter_building(w, location, bx, by, record, -1, &error);
		break;
	}
	case LF_QUEST_SITE_DUNGEON:
		ok = lf_world_enter_dungeon(w, location, FALSE, &error);
		break;
	case LF_QUEST_SITE_EXTERIOR:
		ok = lf_world_teleport_map_pixel(w, site->map_x, site->map_y, LF_ARRIVAL_ORIGIN, &error);
		break;
	default:
		return FALSE;
	}
	if (!ok) {
		g_message("quest world: teleport to %s: %s", site->name != NULL ? site->name : "?",
		          error != NULL ? error->message : "?");
		return FALSE;
	}
	/* the quest marker inside, when the site has one */
	if (marker >= 0 && site->site_kind != LF_QUEST_SITE_EXTERIOR) {
		g_autoptr(GArray) markers = NULL;
		gfloat feet[3];

		markers = site_markers(self, site, FALSE);
		if (markers->len > 0) {
			guint index;

			/* M7 U7.1 (main quest block): the classic S0000016 transfers
			 * carry the destination's location constants (1001, 50966)
			 * where a marker would be; Daggerfall Unity's text says
			 * "marker 0": an index past the markers is the first one */
			index = (guint)marker < markers->len ? (guint)marker : 0u;
			grounded(self, g_array_index(markers, LfQuestMarker, index).position,
			         site->site_kind == LF_QUEST_SITE_BUILDING, feet);
			lf_session_teleport_player(self->session, feet);
		}
	}
	return TRUE;
}

/*
 * play sound: the DAGGER.SND clip at the player; songs and videos are
 * requests (the music system and the cinematics of M9 pick them up)
 */
static void
world_play_media(
	LfQuestWorld     *world,
	LfQuestMediaKind  kind,
	gint              id,
	const gchar      *name
){
	LfQuestSessionWorld *self;
	g_autofree gchar *what = NULL;

	self = LF_QUEST_SESSION_WORLD(world);
	if (kind == LF_QUEST_MEDIA_SOUND && id >= 0 && self->session != NULL) {
		lf_session_play_sound(self->session, id, NULL, 1.0f);
		return;
	}
	/* M7 contract: "play video" queues an unskippable cinematic and
	 * "play song" goes to the main quest (U7.1); an unknown song stays a
	 * request */
	if (self->session != NULL && lf_session_get_main_quest(self->session) != NULL) {
		LfMainQuest *main_quest;

		main_quest = lf_session_get_main_quest(self->session);
		if (kind == LF_QUEST_MEDIA_VIDEO && id >= 0) {
			lf_main_quest_play_video(main_quest, id, NULL);
			return;
		}
		if (kind == LF_QUEST_MEDIA_SONG && name != NULL) {
			g_autoptr(GError) error = NULL;

			if (lf_main_quest_play_song(main_quest, name, &error))
				return;
			g_debug("quest world: play song %s: %s", name, error->message);
		}
	}
	what = g_strconcat("media:", lf_enum_to_nick(LF_TYPE_QUEST_MEDIA_KIND, (gint)kind), NULL);
	request(self, 0, what, id, name);
}

/* "make pc wanted for crime": the crime's nick from the quest's name of it */
static LfCrime
crime_of(const gchar *text)
{
	g_autofree gchar *nick = NULL;
	gint value;
	gchar *c;

	if (text == NULL)
		return LF_CRIME_NONE;
	nick = g_ascii_strdown(text, -1);
	for (c = nick; *c != '\0'; c++) {
		if (*c == '_' || *c == ' ')
			*c = '-';
	}
	if (!lf_enum_from_nick(LF_TYPE_CRIME, nick, &value))
		return LF_CRIME_CRIMINAL_CONSPIRACY;
	return (LfCrime)value;
}

/*
 * crimes and guards go to the crime system and the people manager,
 * every enemy away to the entity manager; diseases, cures, training and
 * world updates are requests for their subsystems
 */
static void
world_player_effect(
	LfQuestWorld        *world,
	LfQuestPlayerEffect  effect,
	gint                 value,
	const gchar         *text
){
	LfQuestSessionWorld *self;
	g_autofree gchar *what = NULL;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session != NULL) {
		switch (effect) {
		case LF_QUEST_EFFECT_CRIME:
			if (lf_session_get_crime(self->session) != NULL) {
				lf_crime_system_commit(lf_session_get_crime(self->session), self->session,
				                       crime_of(text), TRUE);
				return;
			}
			break;
		case LF_QUEST_EFFECT_CITY_GUARDS:
			if (lf_session_get_npcs(self->session) != NULL) {
				g_autoptr(GError) error = NULL;

				if (lf_npc_manager_spawn_guards(lf_session_get_npcs(self->session), self->session,
				                                value > 0 ? 3u : 2u, &error) > 0)
					return;
			}
			break;
		/* M7 contract (special lane request 9): the curses' cures */
		case LF_QUEST_EFFECT_CURE_VAMPIRISM:
		case LF_QUEST_EFFECT_CURE_LYCANTHROPY:
			if (lf_session_get_curses(self->session) != NULL) {
				lf_curses_cure_player(lf_session_get_curses(self->session));
				return;
			}
			break;
		/* G7: Daggerfall Unity's WorldUpdate chooses a world-data variant
		 * (lf_world_data_apply_world_update()); seen at the next build */
		case LF_QUEST_EFFECT_WORLD_UPDATE:
			if (text != NULL && lf_session_get_vfs(self->session) != NULL) {
				g_autoptr(GError) error = NULL;

				if (lf_world_data_apply_world_update(
				        lf_world_data_get_for_vfs(lf_session_get_vfs(self->session)), text, &error))
					return;
				g_warning("quest: %s", error->message);
				return;
			}
			break;
		case LF_QUEST_EFFECT_ENEMIES_CLEAR: {
			LfEntityManager *entities;
			guint i;

			entities = lf_session_get_entities(self->session);
			for (i = entities != NULL ? lf_entity_manager_get_count(entities) : 0; i > 0; i--) {
				LfEntity *entity;

				entity = lf_entity_manager_get_entity(entities, i - 1);
				if (entity != NULL && LF_IS_ENEMY(entity))
					lf_entity_manager_remove(entities, entity);
			}
			return;
		}
		default:
			break;
		}
	}
	what = g_strconcat("effect:", lf_enum_to_nick(LF_TYPE_QUEST_PLAYER_EFFECT, (gint)effect), NULL);
	request(self, 0, what, value, text);
}

/* the gender of a run's first bound person (the "%g" pronouns) */
static LfQuestGender
quest_person_gender(
	LfQuestSessionWorld *self,
	LfQuest             *quest,
	guint64              uid
){
	guint i;

	for (i = 0; self->machine != NULL && i < lf_quest_get_resource_count(quest); i++) {
		const LfQuestResource *r;
		const LfQuestBinding *binding;

		r = lf_quest_get_resource(quest, i);
		if (r->kind != LF_QUEST_RESOURCE_PERSON)
			continue;
		binding = lf_quest_machine_get_binding(self->machine, uid, r->name);
		if (binding != NULL && binding->gender != LF_QUEST_GENDER_ANY)
			return binding->gender;
	}
	return LF_QUEST_GENDER_MALE;
}

/* "%qdt": the date the quest started, "<day> <month>, 3E <year>" */
static gchar *
quest_date(
	LfQuestSessionWorld *self,
	guint64              uid
){
	g_autoptr(LfWorldTime) when = NULL;
	gint month;

	if (self->machine == NULL)
		return NULL;
	when = lf_world_time_new();
	lf_world_time_from_seconds(when, lf_quest_machine_get_start_time(self->machine, uid));
	month = CLAMP(lf_world_time_get_month(when), 0, 11);
	return g_strdup_printf("%d %s, 3E %d", lf_world_time_get_day(when) + 1, month_names[month],
	                       lf_world_time_get_year(when));
}

/*
 * world_expand_macro:
 * The quest's own macros (MacroHelper's quest data source: "%qdt", the
 * pronouns of the quest's person "%g", "%g1", "%g2", "%g2self", "%g3"),
 * then the session's #LfMacros (the player, the town, the time ...),
 * then the player's name the lane always answered.
 */
static gchar *
world_expand_macro(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	const gchar  *macro
){
	LfQuestSessionWorld *self;
	g_autoptr(LfMacroTable) context = NULL;
	gboolean female;
	const gchar *name;
	gchar *value;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL)
		return NULL;
	female = quest_person_gender(self, quest, uid) == LF_QUEST_GENDER_FEMALE;
	context = lf_macro_table_new(NULL);
	if (g_strcmp0(macro, "%qdt") == 0) {
		g_autofree gchar *date = NULL;

		date = quest_date(self, uid);
		if (date != NULL)
			lf_macro_table_set(context, "%qdt", date);
	}
	lf_macro_table_set(context, "%g", female ? "She" : "He");
	lf_macro_table_set(context, "%g1", female ? "she" : "he");
	lf_macro_table_set(context, "%g2", female ? "her" : "him");
	lf_macro_table_set(context, "%g2self", female ? "herself" : "himself");
	lf_macro_table_set(context, "%g3", female ? "her" : "his");
	value = NULL;
	if (lf_session_get_macros(self->session) != NULL)
		value = lf_macros_resolve(lf_session_get_macros(self->session), macro,
		                          LF_MACRO_CONTEXT(context));
	else
		value = lf_macro_context_resolve(LF_MACRO_CONTEXT(context), macro);
	if (value != NULL)
		return value;

	/* the player's names, when the global macros do not answer them yet */
	name = lf_session_get_player_name(self->session);
	if (name == NULL)
		return NULL;
	if (g_strcmp0(macro, "%pcn") == 0)
		return g_strdup(name);
	if (g_strcmp0(macro, "%pcf") == 0) {
		const gchar *space;

		space = strchr(name, ' ');
		return space != NULL ? g_strndup(name, (gsize)(space - name)) : g_strdup(name);
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* placements                                                          */
/* ------------------------------------------------------------------ */

/* a quest person stands in the space while the player is at its site */
/*
 * place_at_home:
 * Daggerfall Unity Person.Tick and PlaceAtHome (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop): a person no "place npc" has put
 * anywhere is hot-placed at their home the moment the player is there,
 * as if the quest had said "place npc P at home"; the assignment is
 * permanent for the run.  Questors (the caller returns before) and
 * individuals (at home they are the layout's own NPC, elsewhere only
 * "place npc" moves them) are left alone.  The guild initiations' and
 * most story quests' people are only ever found this way.
 */
static void
place_at_home(
	LfQuestSessionWorld *self,
	LfQswPerson         *person,
	const Here          *here
){
	const LfQuestBinding *home;
	const LfQuestResource *r;
	const LfFactionData *faction;
	LfQuest *quest;

	if (self->machine == NULL ||
	    (person->flags & (LF_QUEST_RESOURCE_FLAG_HIDDEN | LF_QUEST_RESOURCE_FLAG_DESTROYED)) != 0 ||
	    lf_quest_machine_get_status(self->machine, person->uid) != LF_QUEST_STATUS_ACTIVE)
		return;
	quest = lf_quest_machine_get_quest(self->machine, person->uid);
	if (quest == NULL || person->resource >= lf_quest_get_resource_count(quest))
		return;
	r = lf_quest_get_resource(quest, person->resource);
	if (r->kind != LF_QUEST_RESOURCE_PERSON || r->person_individual != NULL || r->person_at_home)
		return;
	faction = lf_qsw_faction(self, lf_npc_get_faction_id(person->npc));
	if (faction != NULL && faction->type == (gint)LF_FACTION_TYPE_INDIVIDUAL)
		return;
	home = lf_quest_machine_get_binding(self->machine, person->uid, r->name);
	if (home == NULL || home->site_kind == LF_QUEST_SITE_NONE || !site_is_here(home, here))
		return;
	world_place_resource(LF_QUEST_WORLD(self), quest, person->uid, person->resource, home, -1);
}

/*
 * hide_displaced_individuals:
 * Daggerfall Unity QuestMachine.SetupIndividualStaticNPC and
 * IsIndividualQuestNPCAtSiteLink (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): an individual a running quest has put somewhere
 * ("place npc", not at home) is not also standing at home: the layout's
 * NPC of that individual leaves the space while the quest's stands
 * elsewhere.
 */
static void
hide_displaced_individuals(
	LfQuestSessionWorld *self,
	LfNpcManager        *npcs
){
	guint i;

	for (i = 0; self->machine != NULL && i < self->persons->len; i++) {
		LfQswPerson *person;
		const LfQuestResource *r;
		const LfFactionData *faction;
		LfQuest *quest;
		gint faction_id;
		guint k;

		person = (LfQswPerson *)g_ptr_array_index(self->persons, i);
		if (person->questor || person->site.site_kind == LF_QUEST_SITE_NONE ||
		    lf_quest_machine_get_status(self->machine, person->uid) != LF_QUEST_STATUS_ACTIVE)
			continue;
		quest = lf_quest_machine_get_quest(self->machine, person->uid);
		if (quest == NULL || person->resource >= lf_quest_get_resource_count(quest))
			continue;
		r = lf_quest_get_resource(quest, person->resource);
		faction_id = lf_npc_get_faction_id(person->npc);
		faction = lf_qsw_faction(self, faction_id);
		if (r->person_at_home || faction == NULL || faction->type != (gint)LF_FACTION_TYPE_INDIVIDUAL)
			continue;
		k = 0;
		while (k < lf_npc_manager_get_count(npcs)) {
			LfNpc *npc;

			npc = lf_npc_manager_get_npc(npcs, k);
			if (npc != person->npc && lf_npc_get_kind(npc) == LF_NPC_KIND_STATIC &&
			    lf_npc_get_faction_id(npc) == faction_id && !lf_npc_get_quest_person(npc, NULL, NULL) &&
			    lf_npc_manager_hide(npcs, npc))
				continue;
			k++;
		}
	}
}

static void
update_person(
	LfQuestSessionWorld *self,
	LfNpcManager        *npcs,
	LfQswPerson         *person,
	const Here          *here
){
	gboolean wanted;
	gboolean present;

	if (person->questor) {
		guint64 uid;
		LfNpc *live;

		/* a reload or a new visit made a fresh NPC with the same load id */
		live = lf_npc_manager_find(npcs, lf_npc_get_load_id(person->npc));
		if (live != NULL && (!lf_npc_get_quest_person(live, &uid, NULL) || uid != person->uid)) {
			lf_npc_set_quest_person(live, person->uid, person->resource);
			g_object_ref(live);
			g_object_unref(person->npc);
			person->npc = live;
		}
		return;
	}
	if (person->site.site_kind == LF_QUEST_SITE_NONE)
		place_at_home(self, person, here);
	wanted = person->site.site_kind != LF_QUEST_SITE_NONE && site_is_here(&person->site, here) &&
	         (person->flags & (LF_QUEST_RESOURCE_FLAG_HIDDEN | LF_QUEST_RESOURCE_FLAG_DESTROYED)) == 0 &&
	         !lf_npc_is_dead(person->npc);
	present = lf_npc_manager_find(npcs, lf_npc_get_load_id(person->npc)) != NULL;
	if (wanted && !present) {
		gfloat feet[3];

		/* (a person the player must reach too: the King of Worms stood
		 * where no walk led, and a run met him "no path" for days) */
		where_to_put(self, &person->site, person->marker, person->resource, FALSE, TRUE, feet);
		lf_npc_set_position(person->npc, feet);
		lf_npc_set_building_key(person->npc, here->key);
		lf_npc_manager_add(npcs, person->npc);
	} else if (!wanted && present) {
		lf_npc_manager_remove(npcs, person->npc);
	}
}

/* a quest item waits in a loot container at an item marker of its site */
static void
spawn_item(
	LfQuestSessionWorld *self,
	LfQswPlacement      *placement
){
	g_autoptr(LfContainer) container = NULL;
	g_autoptr(LfItem) item = NULL;
	const LfQuestResource *r;
	LfQuest *quest;
	LfLootSystem *loot;
	LfEntity *p;
	guint64 load_id;
	gfloat feet[3];

	loot = lf_session_get_loot(self->session);
	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, placement->uid) : NULL;
	p = player(self);
	if (loot == NULL || quest == NULL || p == NULL)
		return;
	/* picked up already, or the container is still in the space */
	if (find_quest_item(self, lf_entity_get_items(p), placement->uid, placement->resource) != NULL)
		return;
	load_id = LF_QUEST_ITEM_LOAD_ID(placement->uid, placement->resource);
	if (lf_loot_system_find(loot, load_id) != NULL)
		return;
	r = lf_quest_get_resource(quest, placement->resource);
	item = make_item(self, r, placement->uid, placement->resource, 1);
	if (item == NULL)
		return;
	if (r->item_kind == LF_QUEST_ITEM_GOLD && self->machine != NULL) {
		const LfQuestBinding *binding;

		binding = lf_quest_machine_get_binding(self->machine, placement->uid, r->name);
		g_clear_object(&item);
		item = lf_item_new_gold(lf_session_get_item_templates(self->session),
		                        MAX(binding != NULL ? binding->gold : 1, 1));
	} else {
		remember_item(self, placement->uid, placement->resource, item);
	}
	where_to_put(self, &placement->site, placement->marker, placement->resource, TRUE, TRUE, feet);
	container = lf_container_new(LF_CONTAINER_KIND_DROPPED_LOOT, load_id, feet);
	lf_item_collection_add(lf_container_get_items(container), item);
	lf_loot_system_add(loot, container);
}

/*
 * lf_quest_session_world_update:
 * Offered quests get their faction back after a load; quest persons
 * enter and leave the active space with the player; foes placed at a
 * site spawn once when the player gets there (at its spawn markers);
 * items placed there wait in a container at an item marker, made again
 * on every visit until the player has them.
 */
guint
lf_quest_session_world_update(LfQuestSessionWorld *self)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	LfNpcManager *npcs;
	guint spawned;
	guint i;
	Here here;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);

	spawned = 0;
	if (self->session == NULL)
		return 0;

	/* --- offered quests keep the questor's faction for their reputation --- */
	g_hash_table_iter_init(&iter, self->quest_factions);
	while (self->machine != NULL && g_hash_table_iter_next(&iter, &key, &value)) {
		LfQuest *quest;

		quest = lf_quest_machine_get_quest(self->machine, (guint64)*(gint64 *)key);
		if (quest != NULL && lf_quest_get_faction_id(quest) != GPOINTER_TO_INT(value))
			lf_quest_set_faction_id(quest, GPOINTER_TO_INT(value));
	}

	where(self, &here);

	/* --- persons --- */
	npcs = lf_session_get_npcs(self->session);
	for (i = 0; npcs != NULL && i < self->persons->len; i++)
		update_person(self, npcs, (LfQswPerson *)g_ptr_array_index(self->persons, i), &here);
	if (npcs != NULL)
		hide_displaced_individuals(self, npcs);

	/* --- foes and items --- */
	for (i = 0; i < self->placements->len; i++) {
		LfQswPlacement *placement;
		LfQuest *quest;
		const LfQuestResource *r;

		placement = (LfQswPlacement *)g_ptr_array_index(self->placements, i);
		if (!site_is_here(&placement->site, &here)) {
			/* items are put out again on the next visit */
			quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, placement->uid)
			                              : NULL;
			if (quest != NULL &&
			    lf_quest_get_resource(quest, placement->resource)->kind == LF_QUEST_RESOURCE_ITEM)
				placement->spawned = FALSE;
			continue;
		}
		if (placement->spawned)
			continue;
		quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, placement->uid)
		                              : NULL;
		if (quest == NULL)
			continue;
		r = lf_quest_get_resource(quest, placement->resource);
		if (r->kind == LF_QUEST_RESOURCE_FOE)
			spawned += (guint)spawn_enemies(self, placement->uid, placement->resource, r->foe_type,
			                                MAX(r->foe_count, 1), &placement->site,
			                                placement->marker);
		else if (r->kind == LF_QUEST_RESOURCE_ITEM)
			spawn_item(self, placement);
		placement->spawned = TRUE;
	}
	return spawned;
}

/* ------------------------------------------------------------------ */
/* public helpers                                                      */
/* ------------------------------------------------------------------ */

gboolean
lf_quest_session_world_use_item(
	LfQuestSessionWorld *self,
	LfItem              *item
){
	guint64 uid;
	guint resource;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (self->machine == NULL || !item_resource_of(self, lf_item_get_uid(item), &uid, &resource))
		return FALSE;
	lf_quest_machine_item_used(self->machine, uid, resource);
	return TRUE;
}

gboolean
lf_quest_session_world_is_quest_item(
	LfQuestSessionWorld *self,
	LfItem              *item
){
	guint64 uid;
	guint resource;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	return item_resource_of(self, lf_item_get_uid(item), &uid, &resource);
}

gboolean
lf_quest_session_world_get_item_run(
	LfQuestSessionWorld *self,
	LfItem              *item,
	guint64             *out_uid
){
	guint64 uid;
	guint resource;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!item_resource_of(self, lf_item_get_uid(item), &uid, &resource))
		return FALSE;
	if (out_uid != NULL)
		*out_uid = uid;
	return TRUE;
}

gboolean
lf_quest_session_world_is_delivery_item(
	LfQuestSessionWorld *self,
	LfItem              *item
){
	LfQuest *quest;
	guint64 uid;
	guint resource;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	if (!item_resource_of(self, lf_item_get_uid(item), &uid, &resource))
		return FALSE;
	quest = self->machine != NULL ? lf_quest_machine_get_quest(self->machine, uid) : NULL;
	for (i = 0; quest != NULL && i < lf_quest_get_action_count(quest); i++) {
		const LfQuestAction *action = lf_quest_get_action(quest, i);

		if (action != NULL && action->op == LF_QUEST_OP_TOTING_ITEM_AND_CLICKED_NPC && action->n_args > 0 &&
		    (action->args[0].kind == LF_QUEST_ARG_ITEM || action->args[0].kind == LF_QUEST_ARG_RESOURCE) &&
		    action->args[0].index == (gint)resource)
			return TRUE;
	}
	return FALSE;
}

/* the entries of a notebook page, each joined with newlines */
static gchar **
page(GPtrArray *entries)
{
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new();
	for (i = 0; i < entries->len; i++)
		g_ptr_array_add(out, g_strjoinv("\n", (gchar **)g_ptr_array_index(entries, i)));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

gchar **
lf_quest_session_world_get_notes(LfQuestSessionWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	return page(self->notes);
}

gchar **
lf_quest_session_world_get_finished_quests(LfQuestSessionWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	return page(self->finished);
}

gchar **
lf_quest_session_world_get_messages(LfQuestSessionWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), NULL);
	return page(self->messages);
}

void
lf_quest_session_world_add_note(
	LfQuestSessionWorld *self,
	const gchar         *text
){
	g_auto(GStrv) lines = NULL;

	g_return_if_fail(LF_IS_QUEST_SESSION_WORLD(self));
	g_return_if_fail(text != NULL);

	lines = g_strsplit(text, "\n", -1);
	g_ptr_array_add(self->notes, g_steal_pointer(&lines));
}

gboolean
lf_quest_session_world_remove_note(
	LfQuestSessionWorld *self,
	guint                index
){
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	if (index >= self->notes->len)
		return FALSE;
	g_ptr_array_remove_index(self->notes, index);
	return TRUE;
}

void
lf_quest_session_world_set_sites_funcs(
	LfQuestSessionWorld *self,
	LfQswBuildingsFunc   buildings_func,
	LfQswDungeonFunc     dungeon_func,
	gpointer             user_data
){
	g_return_if_fail(LF_IS_QUEST_SESSION_WORLD(self));

	self->buildings_func = buildings_func;
	self->dungeon_func = dungeon_func;
	self->sites_data = user_data;
	g_hash_table_remove_all(self->site_cache);
}

guint
lf_quest_session_world_get_placement_count(LfQuestSessionWorld *self)
{
	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);
	return self->placements->len + self->persons->len;
}

/* ------------------------------------------------------------------ */
/* U8.2: "repair active quests"                                        */
/* ------------------------------------------------------------------ */

/* the item is lying in a container of the active space (a pile, a corpse) */
static gboolean
item_lying_here(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
){
	LfLootSystem *loot;
	guint i;

	loot = lf_session_get_loot(self->session);
	if (loot == NULL)
		return FALSE;
	if (lf_loot_system_find(loot, LF_QUEST_ITEM_LOAD_ID(uid, resource)) != NULL)
		return TRUE;
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;

		container = lf_loot_system_get_container(loot, i);
		if (find_quest_item(self, lf_container_get_items(container), uid, resource) != NULL)
			return TRUE;
	}
	return FALSE;
}

/*
 * the quest gave @item to the player (a "give pc" or "get item" action
 * of it has run) and has not taken it back or handed it on since (no
 * "take item" or "give item ... to" of it has run)
 */
static gboolean
item_given_to_player(
	LfQuestRun *run,
	guint       item
){
	gboolean given;
	gboolean gone;
	guint i;

	given = FALSE;
	gone = FALSE;
	for (i = 0; i < lf_quest_get_action_count(run->quest); i++) {
		const LfQuestAction *action;

		action = lf_quest_get_action(run->quest, i);
		if (!run->actions[action->index].complete || action->n_args == 0 ||
		    action->args[0].index != (gint)item)
			continue;
		switch (action->op) {
		case LF_QUEST_OP_GIVE_PC:
		case LF_QUEST_OP_GET_ITEM:
			given = TRUE;
			break;
		case LF_QUEST_OP_TAKE_ITEM:
		case LF_QUEST_OP_GIVE_ITEM:
			gone = TRUE;
			break;
		default:
			break;
		}
	}
	return given && !gone && !run->resources[item].dropped;
}

/*
 * lf_qsw_repair:
 * What a running quest needs and the world lost: (1) foes placed at
 * the player's site that are short of the kills a "killed N" waits for
 * and have no live enemy here are spawned again (the space was rebuilt,
 * a load dropped them); (2) quest items the quest gave the player that
 * are neither carried nor lying in this space are given again; (3) the
 * quest persons who belong here are put back (the update).  Suspended
 * (abandoned) runs are left alone.
 */
guint
lf_qsw_repair(LfQuestSessionWorld *self)
{
	LfEntity *p;
	guint restored;
	guint i;
	Here here;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);

	if (self->session == NULL || self->machine == NULL)
		return 0;
	restored = 0;
	where(self, &here);
	p = player(self);

	/* --- (1) foes short of their kills --- */
	for (i = 0; i < self->placements->len; i++) {
		g_autoptr(GPtrArray) live = NULL;
		LfQswPlacement *placement;
		LfQuest *quest;
		const LfQuestResource *r;
		gint kills;
		gint wanted;

		placement = (LfQswPlacement *)g_ptr_array_index(self->placements, i);
		quest = lf_quest_machine_get_quest(self->machine, placement->uid);
		if (quest == NULL || !placement->spawned || !site_is_here(&placement->site, &here) ||
		    lf_quest_machine_get_status(self->machine, placement->uid) != LF_QUEST_STATUS_ACTIVE ||
		    lf_quest_machine_is_suspended(self->machine, placement->uid))
			continue;
		r = lf_quest_get_resource(quest, placement->resource);
		if (r->kind != LF_QUEST_RESOURCE_FOE)
			continue;
		live = foe_enemies(self, placement->uid, placement->resource);
		if (live->len > 0)
			continue;
		kills = lf_quest_machine_get_foe_kills(self->machine, placement->uid, r->name);
		wanted = MAX(r->foe_count, 1) - MAX(kills, 0);
		if (wanted <= 0)
			continue;
		restored += (guint)spawn_enemies(self, placement->uid, placement->resource, r->foe_type,
		                                 wanted, &placement->site, placement->marker);
	}

	/* --- (2) quest items the player lost --- */
	for (i = 0; p != NULL && i < self->machine->runs->len; i++) {
		LfQuestRun *run;
		guint resource;

		run = (LfQuestRun *)g_ptr_array_index(self->machine->runs, i);
		if (!run->started || run->complete || run->held || run->suspended)
			continue;
		for (resource = 0; resource < lf_quest_get_resource_count(run->quest); resource++) {
			const LfQuestResource *r;

			r = lf_quest_get_resource(run->quest, resource);
			if (r->kind != LF_QUEST_RESOURCE_ITEM || r->item_kind == LF_QUEST_ITEM_GOLD ||
			    !item_given_to_player(run, resource) ||
			    find_quest_item(self, lf_entity_get_items(p), run->uid, resource) != NULL ||
			    item_lying_here(self, run->uid, resource))
				continue;
			world_give_item(LF_QUEST_WORLD(self), run->quest, run->uid, resource, -1,
			                LF_QUEST_GIVE_PC_SILENTLY);
			if (find_quest_item(self, lf_entity_get_items(p), run->uid, resource) != NULL)
				restored++;
		}
	}

	/* --- (3) persons back where they stand --- */
	{
		LfNpcManager *npcs;
		guint before;
		guint after;

		npcs = lf_session_get_npcs(self->session);
		before = npcs != NULL ? lf_npc_manager_get_count(npcs) : 0;
		lf_quest_session_world_update(self);
		after = npcs != NULL ? lf_npc_manager_get_count(npcs) : 0;
		if (after > before)
			restored += after - before;
	}
	return restored;
}

/* ------------------------------------------------------------------ */
/* save section "quest-world"                                          */
/* ------------------------------------------------------------------ */

static GVariant *
site_to_variant(const LfQuestBinding *b)
{
	return g_variant_new("(iiiiii)", (gint)b->site_kind, b->region, b->location, b->building,
	                     b->map_x, b->map_y);
}

static void
site_from_variant(
	LfQuestBinding *b,
	GVariant       *v
){
	gint kind;

	lf_quest_binding_init(b, NULL);
	g_variant_get(v, "(iiiiii)", &kind, &b->region, &b->location, &b->building, &b->map_x,
	              &b->map_y);
	b->site_kind = (LfQuestSiteKind)kind;
}

static GVariant *
pages_to_variant(GPtrArray *entries)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("aas"));
	for (i = 0; i < entries->len; i++)
		g_variant_builder_add(&builder, "^as", (gchar **)g_ptr_array_index(entries, i));
	return g_variant_builder_end(&builder);
}

static void
pages_from_variant(
	GPtrArray *entries,
	GVariant  *v
){
	GVariantIter iter;
	gchar **lines;

	g_ptr_array_set_size(entries, 0);
	if (v == NULL)
		return;
	g_variant_iter_init(&iter, v);
	while (g_variant_iter_next(&iter, "^as", &lines))
		g_ptr_array_add(entries, lines);
}

/*
 * save_section:
 * `a{sv}`: "version" (u), "persons" (a(tubtsiiiiiii(iiiiii)iu): run,
 * resource, questor, NPC load id, name, faction, race, gender, flat
 * archive, flat record, face, building key, site, marker, flags),
 * "placements" (a(tu(iiiiii)ib)), "items" (a(tut)), "foes" (a(ttu)),
 * "reputation" (a(ii)), "legal" (i), "factions" (a(ti)), "accepted"
 * (as), "notes", "finished", "messages" (aas).  See docs/quests/world.org.
 */
static GVariant *
save_section(
	gpointer   user_data,
	GError   **error
){
	LfQuestSessionWorld *self;
	GVariantBuilder builder;
	GVariantBuilder list;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	(void)error;
	self = LF_QUEST_SESSION_WORLD(user_data);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_QUEST_SESSION_WORLD_STATE_VERSION));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(tubtsiiiiiii(iiiiii)iu)"));
	for (i = 0; i < self->persons->len; i++) {
		LfQswPerson *p;
		gint archive;
		gint record;

		p = (LfQswPerson *)g_ptr_array_index(self->persons, i);
		if (self->machine != NULL && lf_quest_machine_is_held(self->machine, p->uid))
			continue;
		archive = 0;
		record = 0;
		(void)lf_npc_get_flat(p->npc, &archive, &record);
		g_variant_builder_add(&list, "(tubtsiiiiiii@(iiiiii)iu)", p->uid, p->resource, p->questor,
		                      lf_npc_get_load_id(p->npc),
		                      lf_npc_get_name(p->npc) != NULL ? lf_npc_get_name(p->npc) : "",
		                      lf_npc_get_faction_id(p->npc), (gint)lf_npc_get_race(p->npc),
		                      (gint)lf_npc_get_gender(p->npc), archive, record,
		                      lf_npc_get_face(p->npc), lf_npc_get_building_key(p->npc),
		                      site_to_variant(&p->site), p->marker, p->flags);
	}
	g_variant_builder_add(&builder, "{sv}", "persons", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(tu(iiiiii)ib)"));
	for (i = 0; i < self->placements->len; i++) {
		LfQswPlacement *p;

		p = (LfQswPlacement *)g_ptr_array_index(self->placements, i);
		g_variant_builder_add(&list, "(tu@(iiiiii)ib)", p->uid, p->resource,
		                      site_to_variant(&p->site), p->marker, p->spawned);
	}
	g_variant_builder_add(&builder, "{sv}", "placements", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(tut)"));
	g_hash_table_iter_init(&iter, self->items);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		guint64 uid;
		guint resource;

		if (sscanf((const gchar *)key, "%" G_GUINT64_FORMAT ":%u", &uid, &resource) == 2)
			g_variant_builder_add(&list, "(tut)", uid, resource, *(guint64 *)value);
	}
	g_variant_builder_add(&builder, "{sv}", "items", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(ttu)"));
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&list, "(ttu)", (guint64)*(gint64 *)key,
		                      ((LfQswSpawnedFoe *)value)->uid, ((LfQswSpawnedFoe *)value)->foe);
	g_variant_builder_add(&builder, "{sv}", "foes", g_variant_builder_end(&list));

	/* M7 U7.1: items queued for foes not spawned yet */
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(tuu)"));
	for (i = 0; i < self->foe_items->len; i++) {
		const LfQswFoeItem *queued;

		queued = &g_array_index(self->foe_items, LfQswFoeItem, i);
		g_variant_builder_add(&list, "(tuu)", queued->uid, queued->foe, queued->item);
	}
	g_variant_builder_add(&builder, "{sv}", "foe-items", g_variant_builder_end(&list));
	g_variant_builder_init(&list, G_VARIANT_TYPE("a(tuu)"));
	for (i = 0; i < self->foe_spells->len; i++) {
		const LfQswFoeItem *queued;

		queued = &g_array_index(self->foe_spells, LfQswFoeItem, i);
		g_variant_builder_add(&list, "(tuu)", queued->uid, queued->foe, queued->item);
	}
	g_variant_builder_add(&builder, "{sv}", "foe-spells", g_variant_builder_end(&list));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(ii)"));
	g_hash_table_iter_init(&iter, self->reputation);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&list, "(ii)", GPOINTER_TO_INT(key), GPOINTER_TO_INT(value));
	g_variant_builder_add(&builder, "{sv}", "reputation", g_variant_builder_end(&list));
	g_variant_builder_add(&builder, "{sv}", "legal", g_variant_new_int32(self->legal_reputation));

	g_variant_builder_init(&list, G_VARIANT_TYPE("a(ti)"));
	g_hash_table_iter_init(&iter, self->quest_factions);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_variant_builder_add(&list, "(ti)", (guint64)*(gint64 *)key, GPOINTER_TO_INT(value));
	g_variant_builder_add(&builder, "{sv}", "factions", g_variant_builder_end(&list));

	if (self->session != NULL && lf_session_get_quest_lists(self->session) != NULL) {
		g_auto(GStrv) accepted = NULL;

		accepted = lf_quest_lists_get_accepted(lf_session_get_quest_lists(self->session));
		g_variant_builder_add(&builder, "{sv}", "accepted",
		                      g_variant_new_strv((const gchar *const *)accepted, -1));
	}
	g_variant_builder_add(&builder, "{sv}", "notes", pages_to_variant(self->notes));
	g_variant_builder_add(&builder, "{sv}", "finished", pages_to_variant(self->finished));
	g_variant_builder_add(&builder, "{sv}", "messages", pages_to_variant(self->messages));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * load_section:
 * A section that does not parse is logged and the world keeps a fresh
 * state (as every M6 section does); persons are rebuilt as NPCs, the
 * questors' NPCs are found again by load id when their building loads.
 */
static gboolean
load_section(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfQuestSessionWorld *self;
	g_autoptr(GVariantDict) dict = NULL;
	g_autoptr(GVariant) persons = NULL;
	g_autoptr(GVariant) placements = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) foes = NULL;
	g_autoptr(GVariant) foe_items = NULL;
	g_autoptr(GVariant) foe_spells = NULL;
	g_autoptr(GVariant) reputation = NULL;
	g_autoptr(GVariant) factions = NULL;
	g_autofree const gchar **accepted = NULL;
	GVariantIter iter;
	guint32 version;

	(void)error;
	self = LF_QUEST_SESSION_WORLD(user_data);
	reset(self);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_message("quest world: save section skipped: not a dictionary");
		return TRUE;
	}
	dict = g_variant_dict_new(state);
	if (!g_variant_dict_lookup(dict, "version", "u", &version) ||
	    version != LF_QUEST_SESSION_WORLD_STATE_VERSION) {
		g_message("quest world: save section skipped: unknown version");
		return TRUE;
	}

	persons = g_variant_dict_lookup_value(dict, "persons", G_VARIANT_TYPE("a(tubtsiiiiiii(iiiiii)iu)"));
	if (persons != NULL) {
		GVariant *site;
		guint64 uid;
		guint64 load_id;
		guint resource;
		gboolean questor;
		const gchar *name;
		gint faction;
		gint race;
		gint gender;
		gint archive;
		gint record;
		gint face;
		gint building;
		gint marker;
		guint flags;

		g_variant_iter_init(&iter, persons);
		while (g_variant_iter_next(&iter, "(tubt&siiiiiii@(iiiiii)iu)", &uid, &resource, &questor,
		                           &load_id, &name, &faction, &race, &gender, &archive, &record,
		                           &face, &building, &site, &marker, &flags)) {
			LfQswPerson *p;

			p = g_new0(LfQswPerson, 1);
			p->uid = uid;
			p->resource = resource;
			p->questor = questor;
			p->marker = marker;
			p->flags = flags;
			p->npc = lf_npc_new(LF_NPC_KIND_STATIC, load_id);
			lf_npc_set_name(p->npc, *name != '\0' ? name : NULL);
			lf_npc_set_faction_id(p->npc, faction);
			lf_npc_set_appearance(p->npc, (LfRace)race, (LfMobileGender)gender, archive, record, face);
			lf_npc_set_building_key(p->npc, building);
			lf_npc_set_service(p->npc, LF_NPC_SERVICE_TALK);
			if (!questor)
				lf_npc_set_quest_person(p->npc, uid, resource);
			site_from_variant(&p->site, site);
			g_variant_unref(site);
			g_ptr_array_add(self->persons, p);
		}
	}

	placements = g_variant_dict_lookup_value(dict, "placements", G_VARIANT_TYPE("a(tu(iiiiii)ib)"));
	if (placements != NULL) {
		GVariant *site;
		guint64 uid;
		guint resource;
		gint marker;
		gboolean spawned;

		g_variant_iter_init(&iter, placements);
		while (g_variant_iter_next(&iter, "(tu@(iiiiii)ib)", &uid, &resource, &site, &marker,
		                           &spawned)) {
			LfQswPlacement *p;

			p = g_new0(LfQswPlacement, 1);
			p->uid = uid;
			p->resource = resource;
			p->marker = marker;
			p->spawned = spawned;
			site_from_variant(&p->site, site);
			g_variant_unref(site);
			g_ptr_array_add(self->placements, p);
		}
	}

	items = g_variant_dict_lookup_value(dict, "items", G_VARIANT_TYPE("a(tut)"));
	if (items != NULL) {
		guint64 uid;
		guint resource;
		guint64 item_uid;

		g_variant_iter_init(&iter, items);
		while (g_variant_iter_next(&iter, "(tut)", &uid, &resource, &item_uid)) {
			guint64 *v;

			v = g_new(guint64, 1);
			*v = item_uid;
			g_hash_table_insert(self->items, item_key(uid, resource), v);
		}
	}

	/* M7 U7.1: optional (saves before it have none) */
	foe_items = g_variant_dict_lookup_value(dict, "foe-items", G_VARIANT_TYPE("a(tuu)"));
	if (foe_items != NULL) {
		LfQswFoeItem queued;

		g_variant_iter_init(&iter, foe_items);
		while (g_variant_iter_next(&iter, "(tuu)", &queued.uid, &queued.foe, &queued.item))
			g_array_append_val(self->foe_items, queued);
	}
	foe_spells = g_variant_dict_lookup_value(dict, "foe-spells", G_VARIANT_TYPE("a(tuu)"));
	if (foe_spells != NULL) {
		LfQswFoeItem queued;

		g_variant_iter_init(&iter, foe_spells);
		while (g_variant_iter_next(&iter, "(tuu)", &queued.uid, &queued.foe, &queued.item))
			g_array_append_val(self->foe_spells, queued);
	}

	foes = g_variant_dict_lookup_value(dict, "foes", G_VARIANT_TYPE("a(ttu)"));
	if (foes != NULL) {
		guint64 load_id;
		guint64 uid;
		guint foe;

		g_variant_iter_init(&iter, foes);
		while (g_variant_iter_next(&iter, "(ttu)", &load_id, &uid, &foe)) {
			LfQswSpawnedFoe *record;
			gint64 *k;

			record = g_new0(LfQswSpawnedFoe, 1);
			record->uid = uid;
			record->foe = foe;
			k = g_new(gint64, 1);
			*k = (gint64)load_id;
			g_hash_table_insert(self->spawned, k, record);
		}
	}

	reputation = g_variant_dict_lookup_value(dict, "reputation", G_VARIANT_TYPE("a(ii)"));
	if (reputation != NULL) {
		gint faction;
		gint value;

		g_variant_iter_init(&iter, reputation);
		while (g_variant_iter_next(&iter, "(ii)", &faction, &value))
			g_hash_table_insert(self->reputation, GINT_TO_POINTER(faction), GINT_TO_POINTER(value));
	}
	g_variant_dict_lookup(dict, "legal", "i", &self->legal_reputation);

	factions = g_variant_dict_lookup_value(dict, "factions", G_VARIANT_TYPE("a(ti)"));
	if (factions != NULL) {
		guint64 uid;
		gint faction;

		g_variant_iter_init(&iter, factions);
		while (g_variant_iter_next(&iter, "(ti)", &uid, &faction)) {
			gint64 *k;

			k = g_new(gint64, 1);
			*k = (gint64)uid;
			g_hash_table_insert(self->quest_factions, k, GINT_TO_POINTER(faction));
		}
	}
	if (g_variant_dict_lookup(dict, "accepted", "^a&s", &accepted) && self->session != NULL &&
	    lf_session_get_quest_lists(self->session) != NULL)
		lf_quest_lists_set_accepted(lf_session_get_quest_lists(self->session),
		                            (const gchar *const *)accepted);
	{
		g_autoptr(GVariant) notes = NULL;
		g_autoptr(GVariant) finished = NULL;
		g_autoptr(GVariant) messages = NULL;

		notes = g_variant_dict_lookup_value(dict, "notes", G_VARIANT_TYPE("aas"));
		finished = g_variant_dict_lookup_value(dict, "finished", G_VARIANT_TYPE("aas"));
		messages = g_variant_dict_lookup_value(dict, "messages", G_VARIANT_TYPE("aas"));
		pages_from_variant(self->notes, notes);
		pages_from_variant(self->finished, finished);
		pages_from_variant(self->messages, messages);
	}
	return TRUE;
}

static void
lf_quest_session_world_iface_init(LfQuestWorldInterface *iface)
{
	iface->get_time = world_get_time;
	iface->get_player_level = world_get_player_level;
	iface->get_player_skill = world_get_player_skill;
	iface->get_player_attribute = world_get_player_attribute;
	iface->get_player_gold = world_get_player_gold;
	iface->set_player_gold = world_set_player_gold;
	iface->get_reputation = world_get_reputation;
	iface->change_reputation = world_change_reputation;
	iface->change_legal_reputation = world_change_legal_reputation;
	iface->get_environment = world_get_environment;
	iface->is_player_in_town = world_is_player_in_town;
	iface->bind_resource = world_bind_resource;
	iface->quest_ended = world_quest_ended;
	iface->is_player_at = world_is_player_at;
	iface->is_player_at_type = world_is_player_at_type;
	iface->get_travel_minutes = world_get_travel_minutes;
	iface->place_resource = world_place_resource;
	iface->resource_changed = world_resource_changed;
	iface->player_has_item = world_player_has_item;
	iface->give_item = world_give_item;
	iface->take_item = world_take_item;
	iface->spawn_foe = world_spawn_foe;
	iface->foe_command = world_foe_command;
	iface->show_message = world_show_message;
	iface->show_prompt = world_show_prompt;
	iface->talk = world_talk;
	iface->escort_face = world_escort_face;
	iface->reveal = world_reveal;
	iface->teleport = world_teleport;
	iface->play_media = world_play_media;
	iface->player_effect = world_player_effect;
	iface->expand_macro = world_expand_macro;
}

/* ------------------------------------------------------------------ */
/* M16 (U16.3): shared kill credit                                     */
/* ------------------------------------------------------------------ */

gboolean
lf_quest_session_world_share_kill(
	LfQuestSessionWorld *self,
	gint                 mobile_id
){
	GHashTableIter iter;
	gpointer key;
	LfEntityManager *entities;
	LfEntity *nearest;
	gfloat feet[3];
	gfloat best;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	if (self->session == NULL || mobile_id < 0)
		return FALSE;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return FALSE;
	lf_session_get_player_position(self->session, feet);

	/* the living quest enemy of that kind nearest to the player */
	nearest = NULL;
	best = G_MAXFLOAT;
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, &key, NULL)) {
		LfEntity *entity;
		gfloat at[3];
		gfloat d;

		entity = lf_entity_manager_find(entities, (guint64)*(gint64 *)key);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity) ||
		    lf_enemy_get_mobile_id(LF_ENEMY(entity)) != mobile_id)
			continue;
		lf_entity_get_position(entity, at);
		d = (at[0] - feet[0]) * (at[0] - feet[0]) + (at[1] - feet[1]) * (at[1] - feet[1]) +
		    (at[2] - feet[2]) * (at[2] - feet[2]);
		if (d < best) {
			best = d;
			nearest = entity;
		}
	}
	if (nearest == NULL)
		return FALSE;
	/* no killer: the player's own kill reports (and loot rules) stay out of it */
	lf_entity_die(nearest, NULL);
	return TRUE;
}
