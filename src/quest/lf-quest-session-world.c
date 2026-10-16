/*
 * lf-quest-session-world.c - the quest world on an LfSession
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every LfQuestWorld member this file implements maps onto a session
 * service that exists in M7's master; the others are left to the
 * interface's neutral defaults or re-emitted as the "request" signal.
 * Quest items are real LfItems in the player's inventory, keyed by
 * (run, resource) so "have item" / "toting" ask the inventory itself.
 * Spawned foes are tracked by entity load id; the hook bus reports
 * their deaths (entity-died) and hits (damage) back to the machine, and
 * the player's casts (spell-cast, effect-started) as cast events.
 */

#include "librefall.h"
#include "quest/lf-quest-session-world.h"

#include <math.h>
#include <string.h>

#define HOOK_OWNER "quest-session-world"

/* a foe or item a quest placed at a site, spawned when the player is there */
typedef struct {
	LfQuest         *quest;
	guint64          uid;
	guint            resource;
	LfQuestBinding   site;
	gint             marker;
	gboolean         spawned;
} Placement;

/* the quest foe an entity was spawned for */
typedef struct {
	guint64  uid;
	guint    foe;
} SpawnedFoe;

struct _LfQuestSessionWorld {
	GObject          parent_instance;

	LfSession       *session;       /* weak */
	LfQuestMachine  *machine;       /* weak */
	guint            died_handler;
	guint            damage_handler;
	guint            cast_handler;
	guint            effect_handler;
	GHashTable      *items;         /* "uid:resource" -> LfItem (ref) */
	GHashTable      *spawned;       /* load id (guint64 *) -> SpawnedFoe */
	GPtrArray       *placements;    /* Placement */
	GHashTable      *reputation;    /* faction -> reputation (interim) */
	gint             legal_reputation;
};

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

static void
placement_free(Placement *placement)
{
	lf_quest_binding_clear(&placement->site);
	g_object_unref(placement->quest);
	g_free(placement);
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
	self->died_handler = 0;
	self->damage_handler = 0;
	self->cast_handler = 0;
	self->effect_handler = 0;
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
	g_hash_table_unref(self->reputation);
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
	self->items = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->spawned = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->placements = g_ptr_array_new_with_free_func((GDestroyNotify)placement_free);
	self->reputation = g_hash_table_new(g_direct_hash, g_direct_equal);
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

static LfEntity *
player(LfQuestSessionWorld *self)
{
	LfPlayer *p;

	if (self->session == NULL)
		return NULL;
	p = lf_session_get_player(self->session);
	return p != NULL ? LF_ENTITY(p) : NULL;
}

/* --- hooks: kills and injuries of spawned foes --- */

static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestSessionWorld *self;
	SpawnedFoe *foe;
	gint64 load_id;

	self = LF_QUEST_SESSION_WORLD(user_data);
	load_id = lf_hook_event_get_int(event, "load-id", -1);
	foe = (SpawnedFoe *)g_hash_table_lookup(self->spawned, &load_id);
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
	SpawnedFoe *foe;
	gint64 load_id;

	self = LF_QUEST_SESSION_WORLD(user_data);
	if (lf_hook_event_get_int(event, "amount", 0) <= 0)
		return FALSE;
	load_id = lf_hook_event_get_int(event, "target-load-id", -1);
	foe = (SpawnedFoe *)g_hash_table_lookup(self->spawned, &load_id);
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

void
lf_quest_session_world_attach(
	LfQuestSessionWorld *self,
	LfQuestMachine      *machine
){
	LfHookBus *hooks;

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
}

gboolean
lf_quest_session_world_find_foe(
	LfQuestSessionWorld *self,
	guint64              load_id,
	guint64             *uid,
	guint               *foe
){
	SpawnedFoe *found;
	gint64 key;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), FALSE);

	key = (gint64)load_id;
	found = (SpawnedFoe *)g_hash_table_lookup(self->spawned, &key);
	if (found == NULL)
		return FALSE;
	if (uid != NULL)
		*uid = found->uid;
	if (foe != NULL)
		*foe = found->foe;
	return TRUE;
}

/* --- queries --- */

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

/* interim faction reputation until the faction system exists (M6) */
static gint
world_get_reputation(
	LfQuestWorld *world,
	gint          faction
){
	return GPOINTER_TO_INT(g_hash_table_lookup(LF_QUEST_SESSION_WORLD(world)->reputation,
	                                           GINT_TO_POINTER(faction)));
}

static void
world_change_reputation(
	LfQuestWorld *world,
	gint          faction,
	gint          delta
){
	LfQuestSessionWorld *self;
	gint value;

	self = LF_QUEST_SESSION_WORLD(world);
	value = CLAMP(world_get_reputation(world, faction) + delta, -100, 100);
	g_hash_table_insert(self->reputation, GINT_TO_POINTER(faction), GINT_TO_POINTER(value));
}

static void
world_change_legal_reputation(
	LfQuestWorld *world,
	gint          delta
){
	LfQuestSessionWorld *self;

	self = LF_QUEST_SESSION_WORLD(world);
	self->legal_reputation = CLAMP(self->legal_reputation + delta, -100, 100);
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

/* --- binding --- */

/* a probe item for an item resource's group/subgroup; NULL without templates */
static LfItem *
make_item(
	LfQuestSessionWorld   *self,
	const LfQuestResource *r,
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
	return lf_item_new(templates, (LfItemGroup)r->item_group, MAX(r->item_subgroup, 0), NULL);
}

/*
 * Items take their template's name, foes their enemy name; places and
 * persons stay unbound until towns and NPCs exist.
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

	(void)uid;
	(void)error;
	self = LF_QUEST_SESSION_WORLD(world);
	r = lf_quest_get_resource(quest, resource);
	if (self->session == NULL)
		return FALSE;
	switch (r->kind) {
	case LF_QUEST_RESOURCE_ITEM: {
		g_autoptr(LfItem) item = NULL;

		item = make_item(self, r, 1);
		if (item == NULL)
			return FALSE;
		if (r->item_kind != LF_QUEST_ITEM_GOLD) {
			g_free(binding->name);
			binding->name = g_strdup(lf_item_get_name(item));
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
	default:
		return FALSE;
	}
}

/* forget the quest's items and placements; its spawned foes stay in the world */
static void
world_quest_ended(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid
){
	LfQuestSessionWorld *self;
	GHashTableIter iter;
	gpointer value;
	guint i;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	for (i = self->placements->len; i > 0; i--) {
		if (((Placement *)g_ptr_array_index(self->placements, i - 1))->uid == uid)
			g_ptr_array_remove_index(self->placements, i - 1);
	}
	g_hash_table_iter_init(&iter, self->spawned);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((SpawnedFoe *)value)->uid == uid)
			g_hash_table_iter_remove(&iter);
	}
}

/* a bound site matches the player's space and map pixel */
static gboolean
world_is_player_at(
	LfQuestWorld         *world,
	const LfQuestBinding *site
){
	LfQuestSessionWorld *self;
	LfWorld *w;
	LfSpace space;
	gint x;
	gint y;

	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL)
		return FALSE;
	w = lf_session_get_world(self->session);
	space = lf_world_get_space(w);
	if (!lf_world_get_map_pixel(w, &x, &y) || x != site->map_x || y != site->map_y)
		return FALSE;
	switch (site->site_kind) {
	case LF_QUEST_SITE_DUNGEON:  return space == LF_SPACE_DUNGEON;
	case LF_QUEST_SITE_BUILDING: return space == LF_SPACE_INTERIOR;
	case LF_QUEST_SITE_EXTERIOR: return space == LF_SPACE_EXTERIOR;
	default:                     return FALSE;
	}
}

/* only "any dungeon" can be answered without dungeon types (M8) */
static gboolean
world_is_player_at_type(
	LfQuestWorld *world,
	gint          p1,
	gint          p2,
	gint          p3
){
	LfQuestSessionWorld *self;
	LfSpace space;

	(void)p3;
	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL || p2 >= 0)
		return FALSE;
	space = lf_world_get_space(lf_session_get_world(self->session));
	return (p1 == 1 && space == LF_SPACE_DUNGEON) || (p1 == 0 && space == LF_SPACE_INTERIOR);
}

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
	Placement *placement;
	LfQuestBinding *copy;

	self = LF_QUEST_SESSION_WORLD(world);
	placement = g_new0(Placement, 1);
	placement->quest = (LfQuest *)g_object_ref(quest);
	placement->uid = uid;
	placement->resource = resource;
	copy = lf_quest_binding_copy(site);
	placement->site = *copy;
	g_free(copy);
	placement->marker = marker;
	g_ptr_array_add(self->placements, placement);
}

static void
world_resource_changed(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         resource,
	guint         flags
){
	(void)quest;
	(void)flags;
	request(LF_QUEST_SESSION_WORLD(world), uid, "resource", (gint)resource, NULL);
}

/* --- items --- */

static gchar *
item_key(
	guint64 uid,
	guint   item
){
	return g_strdup_printf("%" G_GUINT64_FORMAT ":%u", uid, item);
}

static gboolean
world_player_has_item(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	guint         item
){
	LfQuestSessionWorld *self;
	g_autofree gchar *key = NULL;
	LfItem *it;
	LfEntity *p;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	key = item_key(uid, item);
	it = (LfItem *)g_hash_table_lookup(self->items, key);
	p = player(self);
	return it != NULL && p != NULL &&
	       lf_item_collection_find(lf_entity_get_items(p), lf_item_get_uid(it)) != NULL;
}

/*
 * The quest item enters the player's inventory (gold the purse); a
 * reward offered on completion goes straight to the inventory too until
 * the loot window can show quest rewards.  Items for a foe or person
 * are kept for when they spawn.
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
	it = make_item(self, r, 1);
	if (it == NULL) {
		request(self, uid, "give-item", -1, r->name);
		return;
	}
	g_hash_table_insert(self->items, item_key(uid, item), g_object_ref(it));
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
	g_autofree gchar *key = NULL;
	LfItem *it;
	LfItem *held;
	LfEntity *p;

	(void)quest;
	self = LF_QUEST_SESSION_WORLD(world);
	key = item_key(uid, item);
	it = (LfItem *)g_hash_table_lookup(self->items, key);
	p = player(self);
	if (it == NULL || p == NULL)
		return;
	held = lf_item_collection_find(lf_entity_get_items(p), lf_item_get_uid(it));
	if (held != NULL)
		lf_item_collection_remove(lf_entity_get_items(p), held);
}

/* --- foes --- */

/* a spot @distance metres around the player, spread by @index */
static void
spawn_point(
	LfQuestSessionWorld *self,
	guint                index,
	gfloat              *feet
){
	gfloat angle;

	lf_session_get_player_position(self->session, feet);
	angle = (gfloat)index * 1.3f;
	feet[0] += 5.0f * cosf(angle);
	feet[2] += 5.0f * sinf(angle);
}

static gint
spawn_enemies(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                foe,
	gint                 foe_type,
	gint                 count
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
		SpawnedFoe *record;
		gint64 *key;
		gfloat feet[3];

		spawn_point(self, (guint)i, feet);
		enemy = lf_entity_manager_spawn_enemy(entities, foe_type, feet, NULL);
		if (enemy == NULL)
			continue;
		record = g_new0(SpawnedFoe, 1);
		record->uid = uid;
		record->foe = foe;
		key = g_new(gint64, 1);
		*key = (gint64)lf_entity_get_load_id(LF_ENTITY(enemy));
		g_hash_table_insert(self->spawned, key, record);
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
	return spawn_enemies(self, uid, foe, lf_quest_get_resource(quest, foe)->foe_type, count);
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

		if (((SpawnedFoe *)record)->uid != uid || ((SpawnedFoe *)record)->foe != foe)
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

/* --- presentation --- */

/* HUD lines go to the session's message line; the rest is a signal */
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
	g_autofree gchar *what = NULL;

	(void)quest;
	(void)place;
	(void)item;
	what = g_strconcat("talk:", lf_enum_to_nick(LF_TYPE_QUEST_TALK_KIND, (gint)kind), NULL);
	request(LF_QUEST_SESSION_WORLD(world), uid, what, person >= 0 ? person : (gint)message, NULL);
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

static void
world_reveal(
	LfQuestWorld         *world,
	const LfQuestBinding *site,
	gboolean              read_map
){
	request(LF_QUEST_SESSION_WORLD(world), 0, "reveal", read_map ? 1 : 0, site->name);
}

static void
world_play_media(
	LfQuestWorld     *world,
	LfQuestMediaKind  kind,
	gint              id,
	const gchar      *name
){
	g_autofree gchar *what = NULL;

	what = g_strconcat("media:", lf_enum_to_nick(LF_TYPE_QUEST_MEDIA_KIND, (gint)kind), NULL);
	request(LF_QUEST_SESSION_WORLD(world), 0, what, id, name);
}

static void
world_player_effect(
	LfQuestWorld        *world,
	LfQuestPlayerEffect  effect,
	gint                 value,
	const gchar         *text
){
	g_autofree gchar *what = NULL;

	what = g_strconcat("effect:", lf_enum_to_nick(LF_TYPE_QUEST_PLAYER_EFFECT, (gint)effect), NULL);
	request(LF_QUEST_SESSION_WORLD(world), 0, what, value, text);
}

/* %pcn (the player's name) and %pcf (the first name) */
static gchar *
world_expand_macro(
	LfQuestWorld *world,
	LfQuest      *quest,
	guint64       uid,
	const gchar  *macro
){
	LfQuestSessionWorld *self;
	const gchar *name;

	(void)quest;
	(void)uid;
	self = LF_QUEST_SESSION_WORLD(world);
	if (self->session == NULL)
		return NULL;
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

/* --- placements --- */

guint
lf_quest_session_world_update(LfQuestSessionWorld *self)
{
	guint spawned;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_SESSION_WORLD(self), 0);

	spawned = 0;
	for (i = 0; i < self->placements->len; i++) {
		Placement *placement;
		const LfQuestResource *r;

		placement = (Placement *)g_ptr_array_index(self->placements, i);
		if (placement->spawned ||
		    !world_is_player_at(LF_QUEST_WORLD(self), &placement->site))
			continue;
		r = lf_quest_get_resource(placement->quest, placement->resource);
		if (r->kind == LF_QUEST_RESOURCE_FOE) {
			spawned += (guint)spawn_enemies(self, placement->uid, placement->resource,
			                                r->foe_type, r->foe_count);
		} else {
			request(self, placement->uid, "place", (gint)placement->resource, r->name);
		}
		placement->spawned = TRUE;
	}
	return spawned;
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
	iface->play_media = world_play_media;
	iface->player_effect = world_player_effect;
	iface->expand_macro = world_expand_macro;
}
