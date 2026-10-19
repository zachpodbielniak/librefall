/*
 * lf-activities.c - things to do: the session side of M13's activities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  One object per session (object data of the session,
 * like the estate and the professions): options, the activate key on
 * boards, gravestones, searchables and items lying around, kills and
 * deaths, the ambient timer, gold in and out, the save section and the
 * account's family tree.  Re-derived behaviour (Project Legacy's family
 * line, Ambient Text's lines, Daggerfall Online's bounty boards,
 * searchables and arena) is written from descriptions only; see
 * docs/activities/00_index.org and docs/licenses.org.
 */

#include "librefall.h"
#include "activities/lf-activities-private.h"
#include "economy/lf-economy-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define ACTIVITIES_DATA_KEY "lf-activities"
#define AMBIENT_GAP_SECONDS (20.0)
#define FLAT_RADIUS (0.6f)
#define FLAT_HEIGHT (0.6f)
#define ITEM_RADIUS (0.45f)

G_DEFINE_ENUM_TYPE(LfActivity, lf_activity,
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_BOUNTY_BOARDS, "bounty-boards"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_SEARCHABLES, "searchables"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_WORLD_ITEMS, "world-items"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_AMBIENT_TEXT, "ambient-text"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_GRAVESTONES, "gravestones"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_FAMILY_LINE, "family-line"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_TAVERN_GAMES, "tavern-games"),
	G_DEFINE_ENUM_VALUE(LF_ACTIVITY_ARENA, "arena"))

/* =========================================================================
 * LfWorldItem
 * ========================================================================= */

LfWorldItem *
lf_world_item_ref(LfWorldItem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_world_item_unref(LfWorldItem *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->space);
	g_clear_object(&self->item);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfWorldItem, lf_world_item, lf_world_item_ref, lf_world_item_unref)

/* =========================================================================
 * The object
 * ========================================================================= */

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfActivities {
	GObject          parent_instance;

	LfSession       *session;        /* weak pointer */
	LfHookBus       *hooks;          /* owned, nullable */
	gchar           *owner;
	guint64          seed;
	LfRandom        *random;         /* owned: the ambient lines */

	LfBountyBoard   *bounties;       /* owned */
	GHashTable      *searched;       /* guint64 key (owned copy) -> day */
	GPtrArray       *items;          /* LfWorldItem */
	guint            next_item;
	GHashTable      *scattered;      /* space keys laid */
	LfArenaLeague   *arena;          /* owned */
	LfFamilyLine    *family;         /* owned */
	LfCardGame      *cards;          /* owned */
	LfBoardGame     *board;          /* owned */
	gint             board_wager;    /* 0: no game in play */
	guint64          arena_fight;    /* the champion's load id, 0 none */

	gboolean         heir_waits;
	gchar           *death_cause;

	gint             ambient_last;
	gdouble          ambient_next;
	gdouble          ambient_quiet_until;
	guint            last_day;

	gboolean         window_pending;
	LfUiWindowKind   window;
	gchar           *pending_text;
	gchar           *last_text;
	gboolean         section_seen;
};

G_DEFINE_FINAL_TYPE(LfActivities, lf_activities, G_TYPE_OBJECT)

static void
lf_activities_dispose(GObject *object)
{
	LfActivities *self;

	self = LF_ACTIVITIES(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_activities_parent_class)->dispose(object);
}

static void
lf_activities_finalize(GObject *object)
{
	LfActivities *self;

	self = LF_ACTIVITIES(object);
	g_free(self->owner);
	g_clear_object(&self->random);
	g_clear_object(&self->bounties);
	g_hash_table_unref(self->searched);
	g_ptr_array_unref(self->items);
	g_hash_table_unref(self->scattered);
	g_clear_object(&self->arena);
	g_clear_object(&self->family);
	g_clear_object(&self->cards);
	g_clear_object(&self->board);
	g_free(self->death_cause);
	g_free(self->pending_text);
	g_free(self->last_text);
	G_OBJECT_CLASS(lf_activities_parent_class)->finalize(object);
}

static void
lf_activities_class_init(LfActivitiesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_activities_dispose;
	object_class->finalize = lf_activities_finalize;

	/**
	 * LfActivities::changed:
	 * @self: the activities
	 *
	 * Something the windows show changed (a bounty, a search, an item, a
	 * hand, a move, the ladder, the family tree).
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                       NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_activities_init(LfActivities *self)
{
	self->bounties = lf_bounty_board_new();
	self->searched = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->items = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_item_unref);
	self->next_item = 1;
	self->scattered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->ambient_last = -1;
}

static void
changed(LfActivities *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* LF_HOOK_ACTIVITY_EVENT: activity, event, amount, text */
static void
emit_event(
	LfActivities *self,
	LfActivity    activity,
	const gchar  *event,
	gint64        amount,
	const gchar  *text
){
	g_autoptr(LfHookEvent) hook = NULL;

	if (self->hooks == NULL || lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_ACTIVITY_EVENT) == 0)
		return;
	hook = lf_hook_event_new(LF_HOOK_ACTIVITY_EVENT);
	lf_hook_event_set_string(hook, "activity", lf_enum_to_nick(LF_TYPE_ACTIVITY, (gint)activity));
	lf_hook_event_set_string(hook, "event", event);
	lf_hook_event_set_int(hook, "amount", amount);
	lf_hook_event_set_string(hook, "text", text != NULL ? text : "");
	lf_hook_bus_emit(self->hooks, hook);
}

static void
message(
	LfActivities *self,
	const gchar  *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

gboolean
lf_activities_is_enabled(
	LfActivities *self,
	LfActivity    activity
){
	g_autofree gchar *name = NULL;
	LfConfig *config;
	gboolean value;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (self->session == NULL || (config = lf_session_get_config(self->session)) == NULL)
		return FALSE;
	name = g_strconcat("activities-", lf_enum_to_nick(LF_TYPE_ACTIVITY, (gint)activity), NULL);
	value = FALSE;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gboolean
option_bool(
	LfActivities *self,
	const gchar  *name
){
	gboolean value;

	value = FALSE;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

static gint
option_int(
	LfActivities *self,
	const gchar  *name,
	gint          fallback
){
	gint value;

	value = fallback;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

guint
lf_activities_get_day(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	if (self->session == NULL)
		return 0;
	return lf_economy_now(self->session) / 1440u;
}

static LfPlayer *
player_of(LfActivities *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

static gint
player_gold(LfActivities *self)
{
	LfPlayer *player;

	player = player_of(self);
	return player != NULL ? lf_entity_get_gold(LF_ENTITY(player)) : 0;
}

/* adds (or with a negative amount takes, never below 0) gold */
static void
give_gold(
	LfActivities *self,
	gint          amount
){
	LfPlayer *player;

	player = player_of(self);
	if (player == NULL || amount == 0)
		return;
	lf_entity_set_gold(LF_ENTITY(player), MAX(0, lf_entity_get_gold(LF_ENTITY(player)) + amount));
}

/* gaps (G10): with activities.gear-rewards a bounty and an arena bout also
 * pay a piece of gear: a random weapon or armour for the player's level
 * that rolls a tier through the M11 gear state (a treasure's odds, so the
 * boards' better bounties and higher ranks lean on the same luck).  Returns
 * the piece's name for the message, or NULL when no gear was given (the
 * option off, no templates).  @bonus raises the level the tier rolls at
 * (a bounty's reader tier, an arena rank). */
static gchar *
give_gear_reward(
	LfActivities *self,
	gint          bonus
){
	g_autoptr(LfItem) item = NULL;
	LfPlayer *player;
	LfGear *gear;
	LfRandom *random;
	gint level;

	player = player_of(self);
	if (player == NULL || self->session == NULL || !option_bool(self, "activities-gear-rewards") ||
	    lf_session_get_item_templates(self->session) == NULL)
		return NULL;
	random = lf_session_get_random(self->session);
	level = MAX(1, lf_entity_get_level(LF_ENTITY(player)));
	if (lf_random_range(random, 0, 2) == 0)
		item = lf_item_builder_create_random_weapon(lf_session_get_item_templates(self->session), level,
		                                           lf_entity_get_gender(LF_ENTITY(player)), random);
	else
		item = lf_item_builder_create_random_armor(lf_session_get_item_templates(self->session), level,
		                                          lf_entity_get_gender(LF_ENTITY(player)), random);
	if (item == NULL)
		return NULL;
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL)
		lf_gear_roll_item(gear, item, MIN(100, level + MAX(bonus, 0)), LF_GEAR_SOURCE_TREASURE, NULL, 50, random);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	return lf_item_get_name(item);
}

/* =========================================================================
 * Where the player is
 * ========================================================================= */

static LfWorld *
world_of(LfActivities *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

/* the overworld's location type, or -1 */
static gint
location_type(LfActivities *self)
{
	LfLocation *location;
	LfWorld *world;

	world = world_of(self);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL)
		return -1;
	return (gint)lf_location_get_summary(location)->location_type;
}

static gboolean
is_town_type(gint type)
{
	return type == LF_LOCATION_TYPE_TOWN_CITY || type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

gboolean
lf_activities_in_city(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	return location_type(self) == LF_LOCATION_TYPE_TOWN_CITY && world_of(self) != NULL &&
	       lf_world_get_space(world_of(self)) != LF_SPACE_DUNGEON;
}

gboolean
lf_activities_in_tavern(LfActivities *self)
{
	LfWorld *world;
	gint type;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	world = world_of(self);
	type = -1;
	return world != NULL && lf_world_get_interior(world, NULL, &type) && type == LF_BUILDING_TYPE_TAVERN;
}

/* the space key the activities key things by: exteriors per map pixel */
static gchar *
space_key(LfActivities *self)
{
	LfWorld *world;
	gint x;
	gint y;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return NULL;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		if (!lf_world_get_map_pixel(world, &x, &y))
			return NULL;
		return g_strdup_printf("exterior:%d,%d", x, y);
	}
	return lf_world_get_space_key(world);
}

/*
 * item_frame:
 * G1 (U13.9): an item lying outside is kept in its map pixel's fixed
 * frame; @out is that frame's engine origin now (TRUE), or zero for a
 * space with no frame (inside: engine positions are the space's own).
 */
static gboolean
item_frame(
	LfActivities *self,
	const gchar  *space,
	gfloat       *out
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gint x;
	gint y;

	out[0] = 0.0f;
	out[1] = 0.0f;
	out[2] = 0.0f;
	world = world_of(self);
	if (world == NULL || lf_world_get_overworld(world) == NULL ||
	    !lf_online_room_key_parse(space, &kind, &x, &y) || kind != LF_ONLINE_SPACE_EXTERIOR)
		return FALSE;
	return lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, out);
}

/* the scenes of the active space with their origins and keys */
typedef struct {
	LfScene *scene;
	gfloat   origin[3];
	gchar   *key;
} SceneRef;

static void
scene_ref_clear(gpointer data)
{
	g_free(((SceneRef *)data)->key);
}

static GArray *
active_scenes(LfActivities *self)
{
	GArray *out;
	LfWorld *world;

	out = g_array_new(FALSE, TRUE, sizeof(SceneRef));
	g_array_set_clear_func(out, scene_ref_clear);
	world = world_of(self);
	if (world == NULL)
		return out;
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR) {
		g_autoptr(GArray) pixels = NULL;
		LfOverworld *overworld;
		guint p;

		overworld = lf_world_get_overworld(world);
		pixels = overworld != NULL ? lf_overworld_list_pixels(overworld) : NULL;
		for (p = 0; pixels != NULL && p < pixels->len; p++) {
			const LfMapPixel *pixel = &g_array_index(pixels, LfMapPixel, p);
			SceneRef ref;

			ref.scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
			if (ref.scene == NULL ||
			    !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, ref.origin))
				continue;
			ref.key = g_strdup_printf("exterior:%d,%d", pixel->x, pixel->y);
			g_array_append_val(out, ref);
		}
	} else if (lf_world_get_scene(world) != NULL) {
		SceneRef ref;

		ref.scene = lf_world_get_scene(world);
		memset(ref.origin, 0, sizeof(ref.origin));
		ref.key = lf_world_get_space_key(world);
		g_array_append_val(out, ref);
	}
	return out;
}

/* the ray's distance along itself to the point nearest @c, or -1 when
 * @c is farther than @radius from the ray or out of reach */
static gfloat
ray_hit(
	const gfloat *eye,
	const gfloat *dir,
	const gfloat *c,
	gfloat        radius,
	gfloat        reach
){
	gfloat v[3];
	gfloat t;
	gfloat d2;
	guint k;

	for (k = 0; k < 3; k++)
		v[k] = c[k] - eye[k];
	t = v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2];
	if (t < 0.0f || t > reach + radius)
		return -1.0f;
	d2 = 0.0f;
	for (k = 0; k < 3; k++) {
		gfloat p;

		p = v[k] - t * dir[k];
		d2 += p * p;
	}
	return d2 <= radius * radius ? t : -1.0f;
}

gboolean
lf_activities_find_searchable(
	LfActivities     *self,
	const gfloat     *eye,
	const gfloat     *direction,
	LfSearchableKind *out_kind,
	guint64          *out_key
){
	g_autoptr(GArray) scenes = NULL;
	LfSearchableKind best_kind;
	guint64 best_key;
	gfloat best;
	guint s;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	scenes = active_scenes(self);
	best = G_MAXFLOAT;
	best_kind = LF_SEARCHABLE_KIND_NONE;
	best_key = 0;
	for (s = 0; s < scenes->len; s++) {
		const SceneRef *ref = &g_array_index(scenes, SceneRef, s);
		guint i;

		/* --- models the builders placed --- */
		for (i = 0; i < lf_scene_get_placement_count(ref->scene); i++) {
			LfSearchableKind kind;
			guint32 model;
			gfloat local[3];
			gfloat at[3];
			gfloat radius;
			gfloat t;
			guint k;

			if (!lf_scene_get_placement(ref->scene, i, &model, local, &radius))
				continue;
			kind = lf_searchable_kind_for_model(model);
			if (kind == LF_SEARCHABLE_KIND_NONE)
				continue;
			for (k = 0; k < 3; k++)
				at[k] = local[k] + ref->origin[k];
			t = ray_hit(eye, direction, at, CLAMP(radius, 0.4f, 1.2f), LF_ACTIVITIES_REACH);
			if (t >= 0.0f && t < best) {
				best = t;
				best_kind = kind;
				best_key = lf_searchable_key(ref->key, local);
			}
		}
		/* --- flats (billboards) --- */
		for (i = 0; i < lf_scene_get_flat_count(ref->scene); i++) {
			LfSearchableKind kind;
			guint archive;
			guint record;
			gfloat base[3];
			gfloat at[3];
			gfloat t;

			if (!lf_scene_get_flat(ref->scene, i, &archive, &record, base) ||
			    !lf_scene_get_flat_visible(ref->scene, i))
				continue;
			kind = lf_searchable_kind_for_flat(archive, record);
			if (kind == LF_SEARCHABLE_KIND_NONE)
				continue;
			at[0] = base[0] + ref->origin[0];
			at[1] = base[1] + ref->origin[1] + FLAT_HEIGHT;
			at[2] = base[2] + ref->origin[2];
			t = ray_hit(eye, direction, at, FLAT_RADIUS, LF_ACTIVITIES_REACH);
			if (t >= 0.0f && t < best) {
				best = t;
				best_kind = kind;
				best_key = lf_searchable_key(ref->key, base);
			}
		}
	}
	if (best_kind == LF_SEARCHABLE_KIND_NONE)
		return FALSE;
	if (out_kind != NULL)
		*out_kind = best_kind;
	if (out_key != NULL)
		*out_key = best_key;
	return TRUE;
}

/* =========================================================================
 * Bounty boards
 * ========================================================================= */

LfBountyBoard *
lf_activities_get_bounties(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->bounties;
}

/* the name of an enemy, from the session's monster catalog */
static gchar *
enemy_name(
	LfActivities *self,
	gint          mobile_id,
	gint          count
){
	const gchar *name;

	/* the career's name: MONSTER.BSA's for monsters, the class's for people */
	name = NULL;
	if (self->session != NULL && lf_session_get_enemies(self->session) != NULL) {
		LfCareer *career;

		career = lf_enemy_catalog_get_career(lf_session_get_enemies(self->session), mobile_id);
		name = career != NULL ? career->name : NULL;
	}
	if (name == NULL || name[0] == '\0')
		return NULL;
	return count > 1 ? g_strdup_printf("%s%s", name, g_str_has_suffix(name, "s") ? "" : "s") : g_strdup(name);
}

/* the name of an item kind, from the user's templates */
static gchar *
item_kind_name(
	LfActivities *self,
	LfItemGroup   group,
	gint          index
){
	LfItemTemplateTable *templates;
	const LfItemTemplate *t;
	gint template_index;

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL)
		return NULL;
	template_index = lf_item_template_table_lookup(templates, group, index);
	t = template_index >= 0 ? lf_item_template_table_get_template(templates, template_index) : NULL;
	return t != NULL && t->name != NULL ? g_strdup(t->name) : NULL;
}

static void
name_target(
	LfActivities *self,
	LfBounty     *b
){
	if (b->target != NULL)
		return;
	if (b->kind == LF_BOUNTY_KIND_KILL)
		b->target = enemy_name(self, b->mobile_id, b->count);
	else
		b->target = item_kind_name(self, b->group, b->group_index);
}

/* the town the player stands in (map pixel and region) */
static gboolean
current_town(
	LfActivities *self,
	gint         *out_x,
	gint         *out_y,
	gint         *out_region
){
	LfLocation *location;
	LfWorld *world;

	world = world_of(self);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (location == NULL || !is_town_type((gint)lf_location_get_summary(location)->location_type))
		return FALSE;
	*out_x = lf_location_get_summary(location)->map_pixel_x;
	*out_y = lf_location_get_summary(location)->map_pixel_y;
	*out_region = lf_location_get_region_index(location);
	return TRUE;
}

GPtrArray *
lf_activities_get_postings(LfActivities *self)
{
	GPtrArray *out;
	g_autoptr(GPtrArray) all = NULL;
	LfPlayer *player;
	gint x;
	gint y;
	gint region;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bounty_unref);
	player = player_of(self);
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_BOUNTY_BOARDS) || player == NULL ||
	    !current_town(self, &x, &y, &region))
		return out;
	all = lf_bounty_board_generate(self->seed, x, y, region, lf_activities_get_day(self),
	                               lf_entity_get_level(LF_ENTITY(player)));
	for (i = 0; i < all->len; i++) {
		LfBounty *b = (LfBounty *)g_ptr_array_index(all, i);

		if (lf_bounty_board_was_taken(self->bounties, b))
			continue;
		name_target(self, b);
		g_ptr_array_add(out, lf_bounty_ref(b));
	}
	return out;
}

LfBounty *
lf_activities_take_bounty(
	LfActivities  *self,
	guint          slot,
	GError       **error
){
	g_autoptr(GPtrArray) postings = NULL;
	LfBounty *taken;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	postings = lf_activities_get_postings(self);
	for (i = 0; i < postings->len; i++) {
		LfBounty *b = (LfBounty *)g_ptr_array_index(postings, i);

		if (b->slot != slot)
			continue;
		taken = lf_bounty_board_take(self->bounties, b, lf_activities_get_day(self), error);
		if (taken != NULL) {
			g_autofree gchar *line = lf_bounty_describe(taken);

			emit_event(self, LF_ACTIVITY_BOUNTY_BOARDS, "taken", taken->gold, line);
			changed(self);
		}
		return taken;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No such notice on this board.");
	return NULL;
}

gint
lf_activities_count_items(
	LfActivities *self,
	LfItemGroup   group,
	gint          group_index
){
	LfItemCollection *items;
	LfPlayer *player;
	gint n;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);

	player = player_of(self);
	if (player == NULL)
		return 0;
	items = lf_entity_get_items(LF_ENTITY(player));
	n = 0;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);

		if (lf_item_get_group(item) == group && lf_item_get_group_index(item) == group_index)
			n += MAX(1, lf_item_get_stack_count(item));
	}
	return n;
}

/* takes @count items of a kind from the player's inventory */
static void
take_items(
	LfActivities *self,
	LfItemGroup   group,
	gint          group_index,
	gint          count
){
	LfItemCollection *items;
	guint i;

	items = lf_entity_get_items(LF_ENTITY(player_of(self)));
	for (i = lf_item_collection_get_count(items); i > 0 && count > 0; i--) {
		LfItem *item = lf_item_collection_get_item(items, i - 1);
		gint stack;

		if (lf_item_get_group(item) != group || lf_item_get_group_index(item) != group_index)
			continue;
		stack = MAX(1, lf_item_get_stack_count(item));
		if (stack > count) {
			lf_item_set_stack_count(item, stack - count);
			count = 0;
		} else {
			count -= stack;
			lf_item_collection_remove(items, item);
		}
	}
}

gint
lf_activities_claim_bounty(
	LfActivities  *self,
	guint          index,
	GError       **error
){
	g_autoptr(LfBounty) b = NULL;
	g_autofree gchar *line = NULL;
	GPtrArray *taken;
	LfFactionTable *factions;
	gint gold;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), -1);

	taken = lf_bounty_board_get_taken(self->bounties);
	if (index >= taken->len || player_of(self) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "No such bounty.");
		return -1;
	}
	b = lf_bounty_ref((LfBounty *)g_ptr_array_index(taken, index));

	/* --- a fetch is done when the items are in the pack --- */
	if (b->kind == LF_BOUNTY_KIND_FETCH && b->state == LF_BOUNTY_STATE_TAKEN) {
		if (lf_activities_count_items(self, b->group, b->group_index) < b->count) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You carry %d of the %d asked for.",
			            lf_activities_count_items(self, b->group, b->group_index), b->count);
			return -1;
		}
		take_items(self, b->group, b->group_index, b->count);
		b->progress = b->count;
		b->state = LF_BOUNTY_STATE_DONE;
	}
	if (!lf_bounty_board_claim(self->bounties, b, error))
		return -1;

	/* --- the reward: gold and the region's goodwill --- */
	gold = b->gold;
	give_gold(self, gold);
	factions = self->session != NULL ? lf_session_get_factions(self->session) : NULL;
	if (factions != NULL && b->reputation != 0) {
		gint faction;

		faction = lf_faction_table_get_region_faction(factions, b->region);
		if (faction >= 0)
			lf_faction_table_change_reputation(factions, faction, b->reputation, FALSE, "bounty");
	}
	{
		g_autofree gchar *gear_name = give_gear_reward(self, (gint)lf_bounty_board_tier(
			MAX(1, lf_entity_get_level(LF_ENTITY(player_of(self))))) * 2);

		if (gear_name != NULL)
			line = g_strdup_printf("The bounty is paid: %d gold and %s.", gold, gear_name);
		else
			line = g_strdup_printf("The bounty is paid: %d gold.", gold);
	}
	message(self, line);
	emit_event(self, LF_ACTIVITY_BOUNTY_BOARDS, "claimed", gold, line);
	changed(self);
	return gold;
}

gboolean
lf_activities_abandon_bounty(
	LfActivities *self,
	guint         index
){
	GPtrArray *taken;
	gboolean done;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	taken = lf_bounty_board_get_taken(self->bounties);
	if (index >= taken->len)
		return FALSE;
	done = lf_bounty_board_abandon(self->bounties, (LfBounty *)g_ptr_array_index(taken, index));
	if (done) {
		emit_event(self, LF_ACTIVITY_BOUNTY_BOARDS, "abandoned", 0, NULL);
		changed(self);
	}
	return done;
}

/* the town's boards, absolute centres, in position order (x, z, y) */
static gint
compare_points(
	gconstpointer a,
	gconstpointer b
){
	const gfloat *p = (const gfloat *)a;
	const gfloat *q = (const gfloat *)b;
	guint order[3] = { 0, 2, 1 };
	guint i;

	for (i = 0; i < 3; i++) {
		if (p[order[i]] < q[order[i]] - 0.01f)
			return -1;
		if (p[order[i]] > q[order[i]] + 0.01f)
			return 1;
	}
	return 0;
}

gboolean
lf_activities_is_bounty_board(
	LfActivities *self,
	const gfloat *point
){
	g_autoptr(GArray) scenes = NULL;
	g_autoptr(GArray) boards = NULL;
	gfloat centre[3];
	guint s;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	if (!lf_activities_is_enabled(self, LF_ACTIVITY_BOUNTY_BOARDS) || self->session == NULL ||
	    !lf_bulletin_board_find(self->session, point, centre))
		return FALSE;
	scenes = active_scenes(self);
	boards = g_array_new(FALSE, FALSE, sizeof(gfloat) * 3);
	for (s = 0; s < scenes->len; s++) {
		const SceneRef *ref = &g_array_index(scenes, SceneRef, s);

		for (i = 0; i < lf_scene_get_marker_count(ref->scene, LF_SCENE_MARKER_BULLETIN_BOARD); i++) {
			gfloat at[3];

			if (!lf_scene_get_marker(ref->scene, LF_SCENE_MARKER_BULLETIN_BOARD, i, at))
				continue;
			at[0] += ref->origin[0];
			at[1] += ref->origin[1];
			at[2] += ref->origin[2];
			g_array_append_vals(boards, at, 1);
		}
	}
	/* a town's only board keeps its news */
	if (boards->len < 2)
		return FALSE;
	g_array_sort(boards, compare_points);
	for (i = 0; i < boards->len; i++)
		if (compare_points(&g_array_index(boards, gfloat, i * 3), centre) == 0)
			return i % 2 == 0;
	return FALSE;
}

/* =========================================================================
 * Searchables and gravestones
 * ========================================================================= */

gboolean
lf_activities_was_searched_today(
	LfActivities *self,
	guint64       key
){
	gpointer day;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	if (!g_hash_table_lookup_extended(self->searched, &key, NULL, &day))
		return FALSE;
	return GPOINTER_TO_UINT(day) == lf_activities_get_day(self);
}

/* a new item of a kind into the player's inventory; FALSE when the
 * install lacks it */
static gboolean
give_item(
	LfActivities  *self,
	LfItemGroup    group,
	gint           index,
	gchar        **out_name
){
	g_autoptr(LfItem) item = NULL;
	LfItemTemplateTable *templates;

	templates = lf_session_get_item_templates(self->session);
	item = templates != NULL ? lf_item_new(templates, group, index, NULL) : NULL;
	if (item == NULL)
		return FALSE;
	if (out_name != NULL)
		*out_name = lf_item_get_name(item);   /* (transfer full) */
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player_of(self))), item);
	return TRUE;
}

gboolean
lf_activities_search(
	LfActivities      *self,
	LfSearchableKind   kind,
	guint64            key,
	LfSearchFind      *out_find,
	GError           **error
){
	g_autofree gchar *text = NULL;
	g_autofree gchar *item_name = NULL;
	LfSearchFind find;
	LfPlayer *player;
	guint64 *stored;
	const gchar *what;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	player = player_of(self);
	if (player == NULL || kind == LF_SEARCHABLE_KIND_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is nothing to search.");
		return FALSE;
	}
	if (lf_activities_was_searched_today(self, key)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have searched this already today.");
		return FALSE;
	}
	lf_searchable_roll(kind, self->seed, key, lf_activities_get_day(self),
	                   lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_LUCK),
	                   lf_entity_get_level(LF_ENTITY(player)), &find);
	stored = g_new(guint64, 1);
	*stored = key;
	g_hash_table_replace(self->searched, stored, GUINT_TO_POINTER(lf_activities_get_day(self)));

	/* --- hand over the find; an item the install lacks becomes gold --- */
	what = lf_enum_to_nick(LF_TYPE_SEARCHABLE_KIND, (gint)kind);
	if (find.found && find.group != LF_ITEM_GROUP_NONE &&
	    !give_item(self, find.group, find.group_index, &item_name)) {
		find.group = LF_ITEM_GROUP_NONE;
		find.gold = 1 + find.chance / 5;
	}
	if (find.found && find.gold > 0)
		give_gold(self, find.gold);
	if (!find.found)
		text = g_strdup_printf("You search the %s but find nothing of value.", what);
	else if (item_name != NULL)
		text = g_strdup_printf("You search the %s and find %s.", what, item_name);
	else
		text = g_strdup_printf("You search the %s and find %d gold.", what, find.gold);
	message(self, text);
	emit_event(self, LF_ACTIVITY_SEARCHABLES, find.found ? "found" : "nothing", find.gold, text);
	if (out_find != NULL)
		*out_find = find;
	changed(self);
	return TRUE;
}

/* the region's NAMEGEN bank: the people of the region, Breton otherwise */
static LfNameGenerator *
session_names(LfActivities *self)
{
	LfNameGenerator *names;

	names = (LfNameGenerator *)g_object_get_data(G_OBJECT(self), "names");
	if (names == NULL && self->session != NULL && g_object_get_data(G_OBJECT(self), "names-tried") == NULL) {
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfNamegenFile) file = NULL;

		g_object_set_data(G_OBJECT(self), "names-tried", GINT_TO_POINTER(1));
		if (lf_session_get_vfs(self->session) != NULL)
			bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "NAMEGEN.DAT", NULL);
		if (bytes != NULL)
			file = lf_namegen_file_new_from_bytes(bytes, NULL);
		if (file != NULL) {
			names = lf_name_generator_new(file);
			g_object_set_data_full(G_OBJECT(self), "names", names, g_object_unref);
		}
	}
	return names;
}

gchar *
lf_activities_read_gravestone(
	LfActivities *self,
	guint64       key
){
	LfPlayer *player;
	LfRace race;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	/* the dead of a graveyard are the region's people; the player's race
	 * stands in for the region's (a stone's name never changes with the
	 * reader: only an install with or without NAMEGEN.DAT does) */
	player = player_of(self);
	race = LF_RACE_BRETON;
	(void)player;
	return lf_epitaph_generate(self->seed, key, session_names(self), lf_name_generator_bank_for_race(race));
}

static void
show_text(
	LfActivities *self,
	const gchar  *text
){
	g_free(self->pending_text);
	self->pending_text = g_strdup(text);
	g_free(self->last_text);
	self->last_text = g_strdup(text);
}

const gchar *
lf_activities_get_last_text(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->last_text;
}

gchar *
lf_activities_take_text(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return g_steal_pointer(&self->pending_text);
}

/* =========================================================================
 * Items lying in the world
 * ========================================================================= */

guint
lf_activities_place_item(
	LfActivities *self,
	LfItem       *item,
	const gfloat *position
){
	g_autofree gchar *space = NULL;
	LfWorldItem *w;
	gfloat frame[3];

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0);
	g_return_val_if_fail(position != NULL, 0);

	space = space_key(self);
	if (space == NULL) {
		g_object_unref(item);
		return 0;
	}
	w = g_new0(LfWorldItem, 1);
	w->ref_count = 1;
	w->id = self->next_item++;
	/* G1 (U13.9): outside, kept in the pixel's fixed frame (the floating origin moves) */
	item_frame(self, space, frame);
	w->space = g_steal_pointer(&space);
	w->position[0] = position[0] - frame[0];
	w->position[1] = position[1] - frame[1];
	w->position[2] = position[2] - frame[2];
	w->item = item;
	g_ptr_array_add(self->items, w);
	changed(self);
	return w->id;
}

GPtrArray *
lf_activities_get_world_items(LfActivities *self)
{
	g_autofree gchar *space = NULL;
	GPtrArray *out;
	gboolean framed;
	gfloat frame[3];
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_item_unref);
	space = space_key(self);
	if (space == NULL)
		return out;
	/* G1 (U13.9): an exterior's items are handed out at their engine positions now */
	framed = item_frame(self, space, frame);
	for (i = 0; i < self->items->len; i++) {
		LfWorldItem *w = (LfWorldItem *)g_ptr_array_index(self->items, i);
		LfWorldItem *seen;

		if (strcmp(w->space, space) != 0)
			continue;
		if (!framed) {
			g_ptr_array_add(out, lf_world_item_ref(w));
			continue;
		}
		seen = g_new0(LfWorldItem, 1);
		seen->ref_count = 1;
		seen->id = w->id;
		seen->space = g_strdup(w->space);
		seen->position[0] = w->position[0] + frame[0];
		seen->position[1] = w->position[1] + frame[1];
		seen->position[2] = w->position[2] + frame[2];
		seen->item = (LfItem *)g_object_ref(w->item);
		g_ptr_array_add(out, seen);
	}
	return out;
}

guint
lf_activities_get_world_item_count(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	return self->items->len;
}

guint
lf_activities_find_world_item(
	LfActivities *self,
	const gfloat *eye,
	const gfloat *direction
){
	g_autoptr(GPtrArray) here = NULL;
	gfloat best;
	guint id;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	g_return_val_if_fail(eye != NULL && direction != NULL, 0);

	here = lf_activities_get_world_items(self);
	best = G_MAXFLOAT;
	id = 0;
	for (i = 0; i < here->len; i++) {
		const LfWorldItem *w = (const LfWorldItem *)g_ptr_array_index(here, i);
		gfloat at[3];
		gfloat t;

		at[0] = w->position[0];
		at[1] = w->position[1] + 0.2f;
		at[2] = w->position[2];
		t = ray_hit(eye, direction, at, ITEM_RADIUS, LF_ACTIVITIES_REACH);
		if (t >= 0.0f && t < best) {
			best = t;
			id = w->id;
		}
	}
	return id;
}

gboolean
lf_activities_pick_up(
	LfActivities  *self,
	guint          id,
	GError       **error
){
	g_autofree gchar *item_name = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *space = NULL;
	g_autofree gchar *text = NULL;
	LfWorldItem *w;
	LfPlayer *player;
	LfItem *item;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	player = player_of(self);
	space = space_key(self);
	w = NULL;
	for (i = 0; space != NULL && i < self->items->len; i++) {
		LfWorldItem *c = (LfWorldItem *)g_ptr_array_index(self->items, i);

		if (c->id == id && strcmp(c->space, space) == 0) {
			w = c;
			break;
		}
	}
	if (w == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no such item here.");
		return FALSE;
	}
	item = (LfItem *)g_object_ref(w->item);
	item_name = lf_item_get_name(item);
	text = g_strdup_printf("You pick up %s.", item_name);
	g_ptr_array_remove_index(self->items, i);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), item);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_ITEM_PICKED_UP);
		lf_hook_event_set_subject(event, G_OBJECT(item));
		lf_hook_event_set_int(event, "uid", (gint64)lf_item_get_uid(item));
		lf_hook_event_set_int(event, "template", lf_item_get_template_index(item));
		lf_hook_event_set_string(event, "group", lf_enum_to_nick(LF_TYPE_ITEM_GROUP, (gint)lf_item_get_group(item)));
		lf_hook_event_set_int(event, "group-index", lf_item_get_group_index(item));
		lf_hook_event_set_string(event, "name", item_name);
		lf_hook_event_set_int(event, "count", lf_item_get_stack_count(item));
		lf_hook_event_set_int(event, "container-load-id", 0);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_object_unref(item);
	message(self, text);
	emit_event(self, LF_ACTIVITY_WORLD_ITEMS, "picked-up", 1, text);
	changed(self);
	return TRUE;
}

/* a house, shop or tavern: where things lie about */
static gboolean
scatter_building(gint type)
{
	return type != LF_BUILDING_TYPE_TEMPLE && type != LF_BUILDING_TYPE_PALACE && type != LF_BUILDING_TYPE_GUILD_HALL &&
	       type != LF_BUILDING_TYPE_BANK && type != LF_BUILDING_TYPE_SHIP && type <= LF_BUILDING_TYPE_TOWN23;
}

guint
lf_activities_scatter_items(LfActivities *self)
{
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GArray) spots = NULL;
	g_autoptr(GVariant) scatter = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autofree gchar *space = NULL;
	LfItemTemplateTable *templates;
	LfWorld *world;
	LfScene *scene;
	gint type;
	gint64 lo;
	gint64 hi;
	guint want;
	guint laid;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);

	world = world_of(self);
	type = -1;
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_WORLD_ITEMS) || world == NULL ||
	    !lf_world_get_interior(world, NULL, &type) || !scatter_building(type) ||
	    (scene = lf_world_get_scene(world)) == NULL ||
	    (templates = lf_session_get_item_templates(self->session)) == NULL)
		return 0;
	space = space_key(self);
	if (space == NULL || g_hash_table_contains(self->scattered, space))
		return 0;
	g_hash_table_add(self->scattered, g_strdup(space));

	/* --- the spots: treasure markers, then spawn markers --- */
	spots = g_array_new(FALSE, FALSE, sizeof(gfloat) * 3);
	for (i = 0; i < lf_scene_get_marker_count(scene, LF_SCENE_MARKER_TREASURE); i++) {
		gfloat at[3];

		if (lf_scene_get_marker(scene, LF_SCENE_MARKER_TREASURE, i, at))
			g_array_append_vals(spots, at, 1);
	}
	for (i = 0; i < lf_scene_get_marker_count(scene, LF_SCENE_MARKER_SPAWN); i++) {
		gfloat at[3];

		if (lf_scene_get_marker(scene, LF_SCENE_MARKER_SPAWN, i, at))
			g_array_append_vals(spots, at, 1);
	}
	if (spots->len == 0)
		return 0;

	/* --- the items: the table's scatter list, seeded by the building --- */
	scatter = lf_activities_table_member(lf_activities_table_data("searchables"), "scatter");
	items = lf_activities_table_member(scatter, "items");
	lo = lf_activities_table_int(scatter, "min", 1);
	hi = MAX(lo, lf_activities_table_int(scatter, "max", 3));
	random = lf_random_new(lf_activities_mix(self->seed, lf_searchable_key(space, NULL), 0x736361));
	want = (guint)(lo + lf_random_range(random, 0, (gint)(hi - lo + 1)));
	laid = 0;
	for (i = 0; i < want && spots->len > 0 && lf_activities_table_length(items) > 0; i++) {
		g_autoptr(GVariant) pair = NULL;
		g_autoptr(GVariant) g = NULL;
		g_autoptr(GVariant) x = NULL;
		LfItem *item;
		guint spot;
		gfloat at[3];

		pair = lf_activities_table_element(items, (gsize)lf_random_range(random, 0,
		                                   (gint)lf_activities_table_length(items)));
		g = lf_activities_table_element(pair, 0);
		x = lf_activities_table_element(pair, 1);
		if (g == NULL || x == NULL)
			continue;
		item = lf_item_new(templates, (LfItemGroup)g_variant_get_int64(g), (gint)g_variant_get_int64(x), NULL);
		if (item == NULL)
			continue;
		spot = (guint)lf_random_range(random, 0, (gint)spots->len);
		memcpy(at, &g_array_index(spots, gfloat, spot * 3), sizeof(at));
		g_array_remove_index(spots, spot);
		if (lf_activities_place_item(self, item, at) != 0)
			laid++;
	}
	return laid;
}

/* =========================================================================
 * Ambient text
 * ========================================================================= */

gboolean
lf_activities_get_ambient_context(
	LfActivities     *self,
	LfAmbientContext *out_context
){
	LfWorld *world;
	LfLocation *location;
	LfWorldTime *clock;
	LfWeather *weather;
	gint type;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(out_context != NULL, FALSE);

	memset(out_context, 0, sizeof(*out_context));
	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;

	/* --- the place --- */
	type = -1;
	location = lf_world_get_location(world);
	if (lf_world_get_space(world) == LF_SPACE_DUNGEON) {
		out_context->place = "dungeon";
	} else if (lf_world_get_interior(world, NULL, &type)) {
		out_context->place = type == LF_BUILDING_TYPE_TAVERN ? "tavern" : "interior";
	} else {
		switch (location_type(self)) {
		case LF_LOCATION_TYPE_TOWN_CITY:
			out_context->place = "city";
			break;
		case LF_LOCATION_TYPE_TOWN_HAMLET:
			out_context->place = "town";
			break;
		case LF_LOCATION_TYPE_TOWN_VILLAGE:
			out_context->place = "village";
			break;
		case LF_LOCATION_TYPE_GRAVEYARD:
			out_context->place = "graveyard";
			break;
		default:
			out_context->place = "wilderness";
			break;
		}
		weather = lf_weather_get_for_session(self->session);
		if (weather != NULL)
			out_context->weather = lf_enum_to_nick(LF_TYPE_WEATHER_TYPE, (gint)lf_weather_get_weather(weather));
	}

	/* --- the time and the climate --- */
	clock = lf_session_get_world_time(self->session);
	out_context->time = lf_ambient_text_time_of_day(clock != NULL ? (gint)lf_world_time_get_hour(clock) : 12);
	if (location != NULL)
		out_context->climate = lf_ambient_text_climate_name(lf_location_get_climate_index(location));
	return TRUE;
}

const gchar *
lf_activities_ambient_line(
	LfActivities *self,
	gboolean      force
){
	LfAmbientContext context;
	const gchar *line;
	gint index;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	if (!lf_activities_is_enabled(self, LF_ACTIVITY_AMBIENT_TEXT) || !lf_activities_get_ambient_context(self, &context))
		return NULL;
	if (!force && lf_random_range(self->random, 0, 100) >= lf_ambient_text_get_chance())
		return NULL;
	index = lf_ambient_text_select(&context, self->random, self->ambient_last);
	if (index < 0)
		return NULL;
	self->ambient_last = index;
	line = lf_ambient_text_get_line((guint)index);
	if (self->session != NULL)
		self->ambient_quiet_until = lf_session_get_time(self->session) + AMBIENT_GAP_SECONDS;
	message(self, line);
	emit_event(self, LF_ACTIVITY_AMBIENT_TEXT, "line", index, line);
	return line;
}

/* a place, the weather or the hour changed: maybe a line */
static void
ambient_moment(LfActivities *self)
{
	if (self->session == NULL || !lf_activities_is_enabled(self, LF_ACTIVITY_AMBIENT_TEXT) ||
	    lf_session_get_time(self->session) < self->ambient_quiet_until)
		return;
	lf_activities_ambient_line(self, FALSE);
}

/* =========================================================================
 * The family line
 * ========================================================================= */

LfFamilyLine *
lf_activities_get_family_line(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->family;
}

static void
save_family(LfActivities *self)
{
	g_autoptr(GError) error = NULL;

	if (!lf_family_line_save(self->family, &error))
		g_warning("activities: the family tree: %s", error->message);
}

LfFamilyMember *
lf_activities_record_family(LfActivities *self)
{
	LfFamilyMember *m;
	LfCareer *career;
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	player = player_of(self);
	if (player == NULL || lf_entity_get_name(LF_ENTITY(player))[0] == '\0')
		return NULL;
	career = lf_entity_get_career(LF_ENTITY(player));
	m = lf_family_line_record(self->family, lf_entity_get_name(LF_ENTITY(player)), (gint)lf_player_get_race(player),
	                          (gint)lf_entity_get_gender(LF_ENTITY(player)), career != NULL ? career->name : NULL,
	                          lf_entity_get_level(LF_ENTITY(player)), lf_entity_get_gold(LF_ENTITY(player)));
	save_family(self);
	return m;
}

LfItem *
lf_activities_choose_heirloom(LfActivities *self)
{
	LfItemCollection *items;
	LfPlayer *player;
	LfItem *best;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	player = player_of(self);
	if (player == NULL)
		return NULL;
	items = lf_entity_get_items(LF_ENTITY(player));
	best = NULL;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfItem *item = lf_item_collection_get_item(items, i);
		LfItemGroup group;

		group = lf_item_get_group(item);
		if (group == LF_ITEM_GROUP_CURRENCY || group == LF_ITEM_GROUP_QUEST_ITEMS || group == LF_ITEM_GROUP_DEEDS ||
		    lf_item_get_quest_uid(item) != 0)
			continue;
		if (best == NULL || lf_item_get_value(item) > lf_item_get_value(best))
			best = item;
	}
	return best;
}

gboolean
lf_activities_heir_waits(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	return self->heir_waits;
}

/* gaps (G10): with activities.permadeath-purge a death ends the character
 * for good: every slot written for the ancestor (by character name) is
 * deleted, so a load cannot bring it back.  The heir's saves carry another
 * name and stay.  Failures to delete one slot are logged, never fatal. */
static guint
purge_ancestor_saves(
	LfActivities *self,
	const gchar  *name
){
	g_autoptr(GPtrArray) slots = NULL;
	LfSaveGame *save;
	guint removed;
	guint i;

	removed = 0;
	save = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	if (save == NULL || name == NULL || name[0] == '\0')
		return 0;
	slots = lf_save_game_list_slots(save, NULL);
	if (slots == NULL)
		return 0;
	for (i = 0; i < slots->len; i++) {
		LfSaveSlotInfo *info = (LfSaveSlotInfo *)g_ptr_array_index(slots, i);
		g_autoptr(GError) error = NULL;

		if (info->character_name == NULL || g_strcmp0(info->character_name, name) != 0)
			continue;
		if (lf_save_game_delete_slot(save, info->slot, &error))
			removed++;
		else
			g_warning("permadeath: cannot delete slot %s: %s", info->slot, error->message);
	}
	return removed;
}

LfFamilyMember *
lf_activities_continue_line(
	LfActivities  *self,
	LfFamilyFate   fate,
	const gchar   *cause,
	GError       **error
){
	g_autofree gchar *heirloom_label = NULL;
	g_autoptr(LfPlayer) next = NULL;
	g_autoptr(GPtrArray) carried = NULL;
	g_autofree gchar *heirloom_name = NULL;
	g_autofree gchar *surname = NULL;
	g_autofree gchar *text = NULL;
	LfFamilyMember *member;
	LfFamilyMember *heir;
	LfItemCollection *old_items;
	LfItem *heirloom;
	LfPlayer *player;
	LfCareer *career;
	gint gold;
	gint inherit;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	player = player_of(self);
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_FAMILY_LINE) || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The family line is off (activities.family-line).");
		return NULL;
	}
	if (fate == LF_FAMILY_FATE_DEAD && cause == NULL)
		cause = self->death_cause;
	if (fate == LF_FAMILY_FATE_RETIRED && cause == NULL)
		cause = "retired";

	/* --- the tree: the end, then the heir --- */
	member = lf_activities_record_family(self);
	if (member == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "A nameless character has no family.");
		return NULL;
	}
	heirloom = lf_activities_choose_heirloom(self);
	gold = lf_entity_get_gold(LF_ENTITY(player));
	inherit = gold * CLAMP(option_int(self, "activities-heir-gold-percent", 50), 0, 100) / 100;
	heirloom_label = heirloom != NULL ? lf_item_get_name(heirloom) : NULL;
	if (!lf_family_line_end(self->family, member->id, fate, cause, gold, heirloom_label, error))
		return NULL;
	heir = lf_family_line_make_heir(self->family, member->id, self->seed ^ (guint64)lf_activities_get_day(self),
	                                inherit, error);
	if (heir == NULL)
		return NULL;

	/* --- what the heir carries: the deeds and the heirloom --- */
	old_items = lf_entity_get_items(LF_ENTITY(player));
	carried = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_item_collection_get_count(old_items); i++) {
		LfItem *item = lf_item_collection_get_item(old_items, i);

		if (lf_item_get_group(item) == LF_ITEM_GROUP_DEEDS || item == heirloom)
			g_ptr_array_add(carried, g_object_ref(item));
	}

	/* --- the new character, where the old one stood --- */
	career = lf_entity_get_career(LF_ENTITY(player));
	next = lf_player_new_quick(heir->name, career, lf_session_get_item_templates(self->session),
	                           lf_session_get_random(self->session));
	lf_player_set_race(next, lf_player_get_race(player));
	lf_entity_set_gold(LF_ENTITY(next), heir->gold);
	surname = lf_family_member_get_surname(heir);
	for (i = 0; i < carried->len; i++) {
		LfItem *item = (LfItem *)g_ptr_array_index(carried, i);

		lf_item_collection_remove(old_items, item);
		if (item == heirloom) {
			g_autofree gchar *base = lf_item_get_name(item);
			g_autofree gchar *named = g_strdup_printf("%s of the %s", base, surname);

			lf_item_set_custom_name(item, named);
			heirloom_name = g_strdup(named);
		}
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(next)), item);
	}
	if (fate == LF_FAMILY_FATE_DEAD && option_bool(self, "activities-permadeath-purge"))
		purge_ancestor_saves(self, lf_entity_get_name(LF_ENTITY(player)));
	lf_session_set_player(self->session, next);
	self->heir_waits = FALSE;
	g_clear_pointer(&self->death_cause, g_free);
	save_family(self);

	text = heirloom_name != NULL ? g_strdup_printf("%s takes up the family's road with %d gold and the %s.", heir->name,
	                                               heir->gold, heirloom_name)
	                             : g_strdup_printf("%s takes up the family's road with %d gold.", heir->name, heir->gold);
	message(self, text);
	emit_event(self, LF_ACTIVITY_FAMILY_LINE, fate == LF_FAMILY_FATE_DEAD ? "heir-after-death" : "heir-after-retiring",
	           heir->gold, text);
	changed(self);
	return heir;
}

/* =========================================================================
 * Tavern games
 * ========================================================================= */

LfCardGame *
lf_activities_get_card_game(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->cards;
}

LfBoardGame *
lf_activities_get_board_game(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->board;
}

gint
lf_activities_get_board_wager(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	return self->board_wager;
}

/* whether a wager may be played here and now */
static gboolean
may_wager(
	LfActivities  *self,
	gint           wager,
	GError       **error
){
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_TAVERN_GAMES)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Tavern games are off (activities.tavern-games).");
		return FALSE;
	}
	if (!lf_activities_in_tavern(self) && !option_bool(self, "activities-anywhere")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Find a tavern for a game.");
		return FALSE;
	}
	if (wager < 1 || player_of(self) == NULL || player_gold(self) < wager) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot cover a stake of %d gold.", wager);
		return FALSE;
	}
	return TRUE;
}

/* a settled hand: the stake moves */
static void
settle_cards(LfActivities *self)
{
	g_autofree gchar *text = NULL;
	LfCardGameOutcome outcome;
	gint net;

	outcome = lf_card_game_get_outcome(self->cards);
	if (outcome == LF_CARD_GAME_OUTCOME_NONE)
		return;
	/* the stake was never taken: only the difference moves */
	net = lf_card_game_get_payout(self->cards) - lf_card_game_get_wager(self->cards);
	give_gold(self, net);
	switch (outcome) {
	case LF_CARD_GAME_OUTCOME_NATURAL:
		text = g_strdup_printf("Twenty-one on two cards! You win %d gold.", net);
		break;
	case LF_CARD_GAME_OUTCOME_WIN:
		text = g_strdup_printf("You win %d gold.", net);
		break;
	case LF_CARD_GAME_OUTCOME_PUSH:
		text = g_strdup("A tie: the stakes go back.");
		break;
	case LF_CARD_GAME_OUTCOME_LOSE:
	case LF_CARD_GAME_OUTCOME_NONE:
	default:
		text = g_strdup_printf("The patron takes your %d gold.", -net);
		break;
	}
	message(self, text);
	emit_event(self, LF_ACTIVITY_TAVERN_GAMES, lf_enum_to_nick(LF_TYPE_CARD_GAME_OUTCOME, (gint)outcome), net, text);
}

gboolean
lf_activities_card_deal(
	LfActivities  *self,
	gint           wager,
	GError       **error
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (!may_wager(self, wager, error) || !lf_card_game_deal(self->cards, wager, error))
		return FALSE;
	if (lf_card_game_get_phase(self->cards) == LF_CARD_GAME_PHASE_DONE)
		settle_cards(self);
	changed(self);
	return TRUE;
}

gboolean
lf_activities_card_hit(
	LfActivities  *self,
	GError       **error
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (!lf_card_game_hit(self->cards, error))
		return FALSE;
	if (lf_card_game_get_phase(self->cards) == LF_CARD_GAME_PHASE_DONE)
		settle_cards(self);
	changed(self);
	return TRUE;
}

gboolean
lf_activities_card_stand(
	LfActivities  *self,
	GError       **error
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (!lf_card_game_stand(self->cards, error))
		return FALSE;
	settle_cards(self);
	changed(self);
	return TRUE;
}

gboolean
lf_activities_board_start(
	LfActivities  *self,
	gint           wager,
	GError       **error
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (!may_wager(self, wager, error))
		return FALSE;
	lf_board_game_reset(self->board);
	self->board_wager = wager;
	changed(self);
	return TRUE;
}

/* a finished board game: the stake moves */
static void
settle_board(LfActivities *self)
{
	g_autofree gchar *text = NULL;
	LfBoardGameSide winner;
	gint net;

	winner = lf_board_game_get_winner(self->board);
	net = winner == LF_BOARD_GAME_SIDE_PLAYER ? self->board_wager
	      : winner == LF_BOARD_GAME_SIDE_PATRON ? -self->board_wager : 0;
	give_gold(self, net);
	if (net > 0)
		text = g_strdup_printf("You win the game and %d gold.", net);
	else if (net < 0)
		text = g_strdup_printf("The patron wins the game and your %d gold.", -net);
	else
		text = g_strdup("The game is drawn.");
	self->board_wager = 0;
	message(self, text);
	emit_event(self, LF_ACTIVITY_TAVERN_GAMES, net > 0 ? "board-won" : net < 0 ? "board-lost" : "board-drawn", net, text);
}

gboolean
lf_activities_board_play(
	LfActivities       *self,
	const LfBoardMove  *move,
	GError            **error
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(move != NULL, FALSE);

	if (self->board_wager == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No game is in play: set out the stones first.");
		return FALSE;
	}
	if (lf_board_game_get_turn(self->board) != LF_BOARD_GAME_SIDE_PLAYER) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "It is not your move.");
		return FALSE;
	}
	if (!lf_board_game_play(self->board, move, error))
		return FALSE;
	/* the patron answers at once */
	if (lf_board_game_get_phase(self->board) != LF_BOARD_GAME_PHASE_DONE)
		lf_board_game_patron_turn(self->board, NULL);
	if (lf_board_game_get_phase(self->board) == LF_BOARD_GAME_PHASE_DONE)
		settle_board(self);
	changed(self);
	return TRUE;
}

gboolean
lf_activities_board_forfeit(LfActivities *self)
{
	g_autofree gchar *text = NULL;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (self->board_wager == 0)
		return FALSE;
	give_gold(self, -self->board_wager);
	text = g_strdup_printf("You concede the game and %d gold.", self->board_wager);
	message(self, text);
	emit_event(self, LF_ACTIVITY_TAVERN_GAMES, "board-forfeit", -self->board_wager, text);
	self->board_wager = 0;
	lf_board_game_reset(self->board);
	changed(self);
	return TRUE;
}

/* =========================================================================
 * The arena
 * ========================================================================= */

LfArenaLeague *
lf_activities_get_arena(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);
	return self->arena;
}

guint64
lf_activities_get_arena_fight(LfActivities *self)
{
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);
	return self->arena_fight;
}

guint64
lf_activities_arena_challenge(
	LfActivities  *self,
	GError       **error
){
	g_autoptr(GError) local = NULL;
	g_autofree gchar *text = NULL;
	const LfArenaChampion *opponent;
	LfEntityManager *entities;
	LfPlayer *player;
	LfEnemy *enemy;
	gfloat eye[3];
	gfloat dir[3];
	gfloat feet[3];
	gfloat flat;
	gint level;
	gint health;
	gint fee;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), 0);

	player = player_of(self);
	fee = lf_arena_league_get_entry_fee();
	opponent = lf_arena_league_get_opponent(self->arena);
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_ARENA) || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The arena is closed (activities.arena).");
		return 0;
	}
	if (!lf_activities_in_city(self) && !option_bool(self, "activities-anywhere")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Only the big cities hold an arena.");
		return 0;
	}
	if (self->arena_fight != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "A fight is already under way.");
		return 0;
	}
	if (opponent == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are the champion of the league.");
		return 0;
	}
	if (player_gold(self) < fee) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The entry fee is %d gold.", fee);
		return 0;
	}
	entities = lf_session_get_entities(self->session);
	if (entities == NULL || !lf_session_get_player_ray(self->session, eye, dir)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no ground to fight on.");
		return 0;
	}

	/* --- the champion stands four paces ahead, on the player's ground --- */
	lf_session_get_player_position(self->session, feet);
	flat = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
	if (flat < 0.01f) {
		dir[0] = 0.0f;
		dir[2] = 1.0f;
		flat = 1.0f;
	}
	feet[0] += 4.0f * dir[0] / flat;
	feet[2] += 4.0f * dir[2] / flat;
	enemy = lf_entity_manager_spawn_enemy(entities, opponent->mobile_id, feet, &local);
	if (enemy == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "The champion did not come: %s", local->message);
		return 0;
	}
	level = lf_arena_league_opponent_level(self->arena, lf_entity_get_level(LF_ENTITY(player)));
	health = lf_entity_get_max_health(LF_ENTITY(enemy)) *
	         lf_arena_league_health_percent(level, lf_entity_get_level(LF_ENTITY(enemy))) / 100;
	lf_entity_set_level(LF_ENTITY(enemy), level);
	lf_entity_set_max_health(LF_ENTITY(enemy), MAX(1, health));
	lf_entity_set_health(LF_ENTITY(enemy), MAX(1, health));
	lf_entity_set_name(LF_ENTITY(enemy), opponent->name);
	lf_enemy_set_hostile(enemy, TRUE);
	give_gold(self, -fee);
	self->arena_fight = lf_entity_get_load_id(LF_ENTITY(enemy));
	text = g_strdup_printf("%s, rank %u, steps into the ring.", opponent->name, opponent->rank);
	message(self, text);
	emit_event(self, LF_ACTIVITY_ARENA, "challenge", fee, text);
	changed(self);
	return self->arena_fight;
}

/* the fight is over one way or the other */
static void
arena_lost(
	LfActivities *self,
	const gchar  *how
){
	g_autofree gchar *text = NULL;

	lf_arena_league_record_loss(self->arena);
	self->arena_fight = 0;
	text = g_strdup_printf("You lose the bout (%s).", how);
	message(self, text);
	emit_event(self, LF_ACTIVITY_ARENA, "lost", 0, text);
	changed(self);
}

gboolean
lf_activities_arena_forfeit(LfActivities *self)
{
	LfEntityManager *entities;
	LfEntity *champion;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);

	if (self->arena_fight == 0)
		return FALSE;
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	champion = entities != NULL ? lf_entity_manager_find(entities, self->arena_fight) : NULL;
	if (champion != NULL && LF_IS_ENEMY(champion))
		lf_entity_manager_remove(entities, champion);
	arena_lost(self, "yielded");
	return TRUE;
}

static void
arena_won(LfActivities *self)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *gear_name = NULL;
	gint purse;

	self->arena_fight = 0;
	purse = lf_arena_league_record_win(self->arena);
	give_gold(self, purse);
	gear_name = give_gear_reward(self, (gint)(12u - MIN(12u, lf_arena_league_get_player_rank(self->arena))));
	if (gear_name != NULL)
		text = g_strdup_printf("The crowd roars: you hold rank %u and take %d gold and %s.",
		                       lf_arena_league_get_player_rank(self->arena), purse, gear_name);
	else
		text = g_strdup_printf("The crowd roars: you hold rank %u and take %d gold.",
		                       lf_arena_league_get_player_rank(self->arena), purse);
	message(self, text);
	emit_event(self, LF_ACTIVITY_ARENA, "won", purse, text);
	changed(self);
}

/* =========================================================================
 * Windows for the presentation
 * ========================================================================= */

void
lf_activities_request_window(
	LfActivities   *self,
	LfUiWindowKind  kind
){
	g_return_if_fail(LF_IS_ACTIVITIES(self));
	self->window_pending = TRUE;
	self->window = kind;
}

gboolean
lf_activities_take_window(
	LfActivities   *self,
	LfUiWindowKind *out_kind
){
	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(out_kind != NULL, FALSE);

	if (!self->window_pending)
		return FALSE;
	self->window_pending = FALSE;
	*out_kind = self->window;
	return TRUE;
}

/* =========================================================================
 * State
 * ========================================================================= */

void
lf_activities_reset(LfActivities *self)
{
	g_return_if_fail(LF_IS_ACTIVITIES(self));

	lf_bounty_board_clear(self->bounties);
	g_hash_table_remove_all(self->searched);
	g_ptr_array_set_size(self->items, 0);
	self->next_item = 1;
	g_hash_table_remove_all(self->scattered);
	lf_arena_league_reset(self->arena, self->seed);
	lf_board_game_reset(self->board);
	self->board_wager = 0;
	self->arena_fight = 0;
	self->heir_waits = FALSE;
	g_clear_pointer(&self->death_cause, g_free);
	changed(self);
}

GVariant *
lf_activities_save_state(LfActivities *self)
{
	g_autoptr(GVariant) bounties = NULL;
	g_autoptr(GVariant) arena = NULL;
	GVariantBuilder state;
	GVariantBuilder searched;
	GVariantBuilder items;
	GVariantBuilder scattered;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), NULL);

	g_variant_builder_init(&searched, G_VARIANT_TYPE("a{st}"));
	g_hash_table_iter_init(&iter, self->searched);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *hex = g_strdup_printf("%016" G_GINT64_MODIFIER "x", *(guint64 *)key);

		g_variant_builder_add(&searched, "{st}", hex, (guint64)GPOINTER_TO_UINT(value));
	}
	g_variant_builder_init(&items, G_VARIANT_TYPE("a(sdddv)"));
	for (i = 0; i < self->items->len; i++) {
		const LfWorldItem *w = (const LfWorldItem *)g_ptr_array_index(self->items, i);
		/* lf_item_save_state() is (transfer full): the builder takes its own reference */
		g_autoptr(GVariant) item_state = lf_item_save_state(w->item);

		g_variant_builder_add(&items, "(sdddv)", w->space, (gdouble)w->position[0], (gdouble)w->position[1],
		                      (gdouble)w->position[2], item_state);
	}
	g_variant_builder_init(&scattered, G_VARIANT_TYPE_STRING_ARRAY);
	g_hash_table_iter_init(&iter, self->scattered);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_variant_builder_add(&scattered, "s", (const gchar *)key);

	/* the parts' states are (transfer full): the builder takes its own references */
	bounties = lf_bounty_board_save_state(self->bounties);
	arena = lf_arena_league_save_state(self->arena);
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "bounties", bounties);
	g_variant_builder_add(&state, "{sv}", "searched", g_variant_builder_end(&searched));
	g_variant_builder_add(&state, "{sv}", "items", g_variant_builder_end(&items));
	g_variant_builder_add(&state, "{sv}", "scattered", g_variant_builder_end(&scattered));
	g_variant_builder_add(&state, "{sv}", "arena", arena);
	/* gaps (G10): the games in play, a hand of cards, a mill board, a bout (activities 4) */
	{
		GVariantBuilder games;

		g_variant_builder_init(&games, G_VARIANT_TYPE_VARDICT);
		if (lf_card_game_get_phase(self->cards) == LF_CARD_GAME_PHASE_PLAYER) {
			g_autoptr(GVariant) cards = lf_card_game_save_state(self->cards);

			g_variant_builder_add(&games, "{sv}", "cards", cards);
		}
		if (self->board_wager != 0) {
			g_autoptr(GVariant) board = lf_board_game_save_state(self->board);

			g_variant_builder_add(&games, "{sv}", "board", board);
			g_variant_builder_add(&games, "{sv}", "board-wager", g_variant_new_int32(self->board_wager));
		}
		if (self->arena_fight != 0)
			g_variant_builder_add(&games, "{sv}", "arena-fight", g_variant_new_uint64(self->arena_fight));
		g_variant_builder_add(&state, "{sv}", "games", g_variant_builder_end(&games));
	}
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_activities_restore_state(
	LfActivities  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) bounties = NULL;
	g_autoptr(GVariant) searched = NULL;
	g_autoptr(GVariant) items = NULL;
	g_autoptr(GVariant) scattered = NULL;
	g_autoptr(GVariant) arena = NULL;
	g_autoptr(LfBountyBoard) new_bounties = NULL;
	g_autoptr(LfArenaLeague) new_arena = NULL;
	g_autoptr(LfCardGame) new_cards = NULL;
	g_autoptr(LfBoardGame) new_board = NULL;
	g_autoptr(GVariant) games = NULL;
	gint32 new_board_wager;
	guint64 new_fight;
	g_autoptr(GPtrArray) new_items = NULL;
	g_autoptr(GHashTable) new_searched = NULL;
	LfItemTemplateTable *templates;
	GVariantIter iter;
	const gchar *text;
	guint64 day;
	gdouble x;
	gdouble y;
	gdouble z;
	GVariant *item_state;
	guint next_item;

	g_return_val_if_fail(LF_IS_ACTIVITIES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    (bounties = g_variant_lookup_value(state, "bounties", G_VARIANT_TYPE_VARDICT)) == NULL ||
	    (searched = g_variant_lookup_value(state, "searched", G_VARIANT_TYPE("a{st}"))) == NULL ||
	    (items = g_variant_lookup_value(state, "items", G_VARIANT_TYPE("a(sdddv)"))) == NULL ||
	    (scattered = g_variant_lookup_value(state, "scattered", G_VARIANT_TYPE_STRING_ARRAY)) == NULL ||
	    (arena = g_variant_lookup_value(state, "arena", G_VARIANT_TYPE_VARDICT)) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "activities: \"bounties\", \"searched\", \"items\", \"scattered\" or \"arena\" missing");
		return FALSE;
	}

	/* --- gaps (G10): the games in play (a save of before has none) --- */
	new_board_wager = 0;
	new_fight = 0;
	games = g_variant_lookup_value(state, "games", G_VARIANT_TYPE_VARDICT);
	if (games != NULL) {
		g_autoptr(GVariant) cards_state = NULL;
		g_autoptr(GVariant) board_state = NULL;

		cards_state = g_variant_lookup_value(games, "cards", G_VARIANT_TYPE_VARDICT);
		if (cards_state != NULL) {
			new_cards = lf_card_game_new(lf_activities_mix(self->seed, 0x63617264, 0));
			if (!lf_card_game_restore_state(new_cards, cards_state, error))
				return FALSE;
		}
		board_state = g_variant_lookup_value(games, "board", G_VARIANT_TYPE_VARDICT);
		if (board_state != NULL) {
			new_board = lf_board_game_new(lf_activities_mix(self->seed, 0x626f617264, 0));
			if (!lf_board_game_restore_state(new_board, board_state, error))
				return FALSE;
			if (!g_variant_lookup(games, "board-wager", "i", &new_board_wager) || new_board_wager <= 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "activities: a board game without its wager");
				return FALSE;
			}
		}
		(void)g_variant_lookup(games, "arena-fight", "t", &new_fight);
	}

	/* --- every part into new objects first --- */
	new_bounties = lf_bounty_board_new();
	if (!lf_bounty_board_restore_state(new_bounties, bounties, error))
		return FALSE;
	new_arena = lf_arena_league_new(self->seed);
	if (!lf_arena_league_restore_state(new_arena, arena, error))
		return FALSE;
	new_searched = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_variant_iter_init(&iter, searched);
	while (g_variant_iter_next(&iter, "{&st}", &text, &day)) {
		guint64 *key;
		gchar *end;

		key = g_new(guint64, 1);
		*key = g_ascii_strtoull(text, &end, 16);
		if (end == text || *end != '\0') {
			g_free(key);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "activities: bad searched key \"%s\"", text);
			return FALSE;
		}
		g_hash_table_replace(new_searched, key, GUINT_TO_POINTER((guint)day));
	}
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	new_items = g_ptr_array_new_with_free_func((GDestroyNotify)lf_world_item_unref);
	next_item = 1;
	g_variant_iter_init(&iter, items);
	while (g_variant_iter_next(&iter, "(&sdddv)", &text, &x, &y, &z, &item_state)) {
		g_autoptr(GVariant) owned = item_state;
		LfWorldItem *w;
		LfItem *item;

		item = templates != NULL ? lf_item_new_from_state(templates, owned, error) : NULL;
		if (item == NULL) {
			if (templates == NULL)
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "activities: no item templates for the items");
			return FALSE;
		}
		w = g_new0(LfWorldItem, 1);
		w->ref_count = 1;
		w->id = next_item++;
		w->space = g_strdup(text);
		w->position[0] = (gfloat)x;
		w->position[1] = (gfloat)y;
		w->position[2] = (gfloat)z;
		w->item = item;
		g_ptr_array_add(new_items, w);
	}

	/* --- apply --- */
	g_set_object(&self->bounties, new_bounties);
	g_set_object(&self->arena, new_arena);
	g_hash_table_unref(self->searched);
	self->searched = g_steal_pointer(&new_searched);
	g_ptr_array_unref(self->items);
	self->items = g_steal_pointer(&new_items);
	self->next_item = next_item;
	g_hash_table_remove_all(self->scattered);
	g_variant_iter_init(&iter, scattered);
	while (g_variant_iter_next(&iter, "&s", &text))
		g_hash_table_add(self->scattered, g_strdup(text));
	self->arena_fight = new_fight;
	self->board_wager = new_board_wager;
	/* the games: the saved ones in play, else fresh tables */
	if (new_cards != NULL) {
		g_set_object(&self->cards, new_cards);
	} else {
		g_clear_object(&self->cards);
		self->cards = lf_card_game_new(lf_activities_mix(self->seed, 0x63617264, 0));
	}
	if (new_board != NULL)
		g_set_object(&self->board, new_board);
	else
		lf_board_game_reset(self->board);
	changed(self);
	return TRUE;
}

/* =========================================================================
 * Hooks
 * ========================================================================= */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_activities_save_state(LF_ACTIVITIES(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfActivities *self;

	(void)error;
	self = LF_ACTIVITIES(user_data);
	/* a broken section costs the activities, never the character */
	if (!lf_activities_restore_state(self, state, &local)) {
		g_message("activities: save section skipped: %s", local->message);
		lf_activities_reset(self);
	}
	self->section_seen = TRUE;
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_activities_reset(LF_ACTIVITIES(user_data));
	return FALSE;
}

static gboolean
on_character(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;

	(void)event;
	self = LF_ACTIVITIES(user_data);
	if (lf_activities_is_enabled(self, LF_ACTIVITY_FAMILY_LINE))
		lf_activities_record_family(self);
	return FALSE;
}

/* a save without the section (every save before M13) has no activities */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;

	self = LF_ACTIVITIES(user_data);
	if (!self->section_seen)
		lf_activities_reset(self);
	self->section_seen = FALSE;
	return on_character(event, user_data);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;
	gdouble now;
	guint day;

	(void)event;
	self = LF_ACTIVITIES(user_data);
	self->section_seen = FALSE;
	if (self->session == NULL)
		return FALSE;

	/* --- a new day: old bounties expire --- */
	day = lf_activities_get_day(self);
	if (day != self->last_day) {
		self->last_day = day;
		if (lf_bounty_board_expire(self->bounties, day) > 0) {
			message(self, "A bounty you carried has expired.");
			changed(self);
		}
	}

	/* --- the ambient timer --- */
	now = lf_session_get_time(self->session);
	if (lf_activities_is_enabled(self, LF_ACTIVITY_AMBIENT_TEXT) && now >= self->ambient_next) {
		gboolean first;

		first = self->ambient_next == 0.0;
		self->ambient_next = now + MAX(5, option_int(self, "activities-ambient-text-seconds", 90));
		if (!first && now >= self->ambient_quiet_until)
			lf_activities_ambient_line(self, FALSE);
	}

	/* --- a champion left behind (the player left the space) --- */
	if (self->arena_fight != 0 && lf_session_get_entities(self->session) != NULL &&
	    lf_entity_manager_find(lf_session_get_entities(self->session), self->arena_fight) == NULL)
		arena_lost(self, "left the ring");
	return FALSE;
}

static gboolean
on_place(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;

	self = LF_ACTIVITIES(user_data);
	if (lf_hook_event_get_point(event) == LF_HOOK_INTERIOR_ENTER)
		lf_activities_scatter_items(self);
	ambient_moment(self);
	return FALSE;
}

static gboolean
on_entity_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;
	LfPlayer *player;
	guint64 load_id;
	gint64 killer;

	self = LF_ACTIVITIES(user_data);
	player = player_of(self);
	load_id = (guint64)lf_hook_event_get_int(event, "load-id", 0);
	killer = lf_hook_event_get_int(event, "killer-load-id", -1);
	if (self->arena_fight != 0 && load_id == self->arena_fight) {
		arena_won(self);
		return FALSE;
	}
	if (player == NULL || killer < 0 || (guint64)killer != lf_entity_get_load_id(LF_ENTITY(player)) ||
	    g_strcmp0(lf_hook_event_get_string(event, "kind"), "enemy") != 0)
		return FALSE;
	if (lf_hook_event_has_field(event, "mobile-id")) {
		LfBounty *b;

		b = lf_bounty_board_record_kill_in(self->bounties, (gint)lf_hook_event_get_int(event, "mobile-id", -1),
		                                   option_bool(self, "activities-bounty-region-kills") && self->session != NULL ?
		                                   lf_crime_get_player_region(self->session) : -1);
		if (b != NULL) {
			g_autofree gchar *text = NULL;

			text = b->state == LF_BOUNTY_STATE_DONE ? g_strdup("The bounty is done: claim it at a bounty board.")
			                                        : g_strdup_printf("Bounty: %d of %d.", b->progress, b->count);
			message(self, text);
			emit_event(self, LF_ACTIVITY_BOUNTY_BOARDS, b->state == LF_BOUNTY_STATE_DONE ? "done" : "kill",
			           b->progress, text);
			changed(self);
		}
	}
	return FALSE;
}

static gboolean
on_player_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;
	const gchar *killer;

	self = LF_ACTIVITIES(user_data);
	if (self->arena_fight != 0)
		arena_lost(self, "fell in the ring");
	/* the gaps unit G5: a realm that runs the death (online, death-spirit)
	 * raises the character again: no permadeath of the family line */
	if (self->session != NULL && lf_spirit_get_for_session(self->session) != NULL &&
	    lf_spirit_is_realm(lf_spirit_get_for_session(self->session)))
		return FALSE;
	if (lf_activities_is_enabled(self, LF_ACTIVITY_FAMILY_LINE) && option_bool(self, "activities-permadeath")) {
		killer = lf_hook_event_get_string(event, "killer-name");
		g_free(self->death_cause);
		self->death_cause = killer != NULL && killer[0] != '\0' ? g_strdup_printf("slain by %s", killer)
		                                                       : g_strdup("died");
		self->heir_waits = TRUE;
		lf_activities_record_family(self);
	}
	return FALSE;
}

/* a champion in the ring hears no talk of peace: a language skill that
 * pacified it (on its first sight of the player) is undone */
static gboolean
on_pacified(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;
	LfEntity *champion;
	const gchar *load_id;

	self = LF_ACTIVITIES(user_data);
	load_id = lf_hook_event_get_string(event, "load-id");
	if (self->arena_fight == 0 || load_id == NULL || g_ascii_strtoull(load_id, NULL, 10) != self->arena_fight ||
	    self->session == NULL || lf_session_get_entities(self->session) == NULL)
		return FALSE;
	champion = lf_entity_manager_find(lf_session_get_entities(self->session), self->arena_fight);
	if (champion != NULL && LF_IS_ENEMY(champion)) {
		g_autofree gchar *text = NULL;

		lf_enemy_set_hostile(LF_ENEMY(champion), TRUE);
		text = g_strdup_printf("%s will have none of it: this is a bout.", lf_entity_get_name(champion));
		message(self, text);
	}
	return FALSE;
}

/* the activate key: an item, a bounty board, a gravestone, a searchable */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfActivities *self;
	LfSearchableKind kind;
	const gchar *mode;
	gfloat eye[3];
	gfloat dir[3];
	gfloat point[3];
	guint64 key;
	guint id;

	self = LF_ACTIVITIES(user_data);
	if (self->session == NULL || !lf_session_get_player_ray(self->session, eye, dir))
		return FALSE;
	mode = lf_hook_event_get_string(event, "mode");

	/* --- an item lying in the world --- */
	if (lf_activities_is_enabled(self, LF_ACTIVITY_WORLD_ITEMS) &&
	    (id = lf_activities_find_world_item(self, eye, dir)) != 0)
		return lf_activities_pick_up(self, id, NULL);

	/* --- a bounty board --- */
	point[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	point[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	point[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	if (lf_hook_event_get_boolean(event, "hit", FALSE) && lf_hook_event_get_int(event, "load-id", -1) == -1 &&
	    lf_activities_is_bounty_board(self, point)) {
		if (lf_hook_event_get_double(event, "distance", 1e9) > LF_ACTIVATION_NPC_DISTANCE)
			message(self, LF_BULLETIN_BOARD_TOO_FAR);
		else
			lf_activities_request_window(self, LF_UI_WINDOW_KIND_BOUNTY_BOARD);
		return TRUE;
	}

	/* --- a gravestone or a searchable --- */
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_GRAVESTONES) && !lf_activities_is_enabled(self, LF_ACTIVITY_SEARCHABLES))
		return FALSE;
	if (!lf_activities_find_searchable(self, eye, dir, &kind, &key))
		return FALSE;
	if (kind == LF_SEARCHABLE_KIND_TOMBSTONE && lf_activities_is_enabled(self, LF_ACTIVITY_GRAVESTONES) &&
	    (g_strcmp0(mode, "steal") != 0 || !lf_activities_is_enabled(self, LF_ACTIVITY_SEARCHABLES))) {
		g_autofree gchar *text = lf_activities_read_gravestone(self, key);

		show_text(self, text);
		emit_event(self, LF_ACTIVITY_GRAVESTONES, "read", 0, text);
		return TRUE;
	}
	if (!lf_activities_is_enabled(self, LF_ACTIVITY_SEARCHABLES))
		return FALSE;
	{
		g_autoptr(GError) error = NULL;

		if (!lf_activities_search(self, kind, key, NULL, &error))
			message(self, error->message);
	}
	return TRUE;
}

LfActivities *
lf_activities_attach(LfSession *session)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfActivities *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_activities_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfActivities *)g_object_new(LF_TYPE_ACTIVITIES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ACTIVITIES_DATA_KEY, self, g_object_unref);
	self->seed = (guint64)lf_session_get_seed(session);
	self->random = lf_random_new(lf_activities_mix(self->seed, G_GUINT64_CONSTANT(0x616d6269), 0));
	self->arena = lf_arena_league_new(self->seed);
	self->cards = lf_card_game_new(lf_activities_mix(self->seed, 0x63617264, 0));
	self->board = lf_board_game_new(lf_activities_mix(self->seed, 0x626f617264, 0));

	/* --- the account's family tree --- */
	path = lf_profile_build_data_path(lf_profile_get_active(), LF_FAMILY_LINE_FILE_NAME);
	self->family = lf_family_line_new(path);
	if (!lf_family_line_load(self->family, &error))
		g_warning("activities: the family tree is not read: %s", error->message);

	if (lf_session_get_hooks(session) != NULL) {
		LfHookBus *hooks;

		hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hooks = hooks;
		self->owner = g_strdup_printf("%s:%p", LF_ACTIVITIES_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, self->owner, on_new_game, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_CHARACTER_CREATED, self->owner, on_character, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_LOAD, self->owner, on_load, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_SAVE, self->owner, on_character, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_POST_UPDATE, self->owner, on_post_update, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_LOCATION_ENTER, self->owner, on_place, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_DUNGEON_ENTER, self->owner, on_place, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_INTERIOR_ENTER, self->owner, on_place, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_WEATHER_CHANGED, self->owner, on_place, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_TIME_OF_DAY, self->owner, on_place, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_ENTITY_DIED, self->owner, on_entity_died, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_PLAYER_DIED, self->owner, on_player_died, self, NULL, 0);
		lf_hook_bus_connect_full(hooks, LF_HOOK_ENEMY_PACIFIED, self->owner, on_pacified, self, NULL, 0);
		/* before the bulletin boards (0): a bounty board is not news */
		lf_hook_bus_connect_full(hooks, LF_HOOK_ACTIVATE, self->owner, on_activate, self, NULL, -5);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_ACTIVITIES_SAVE_SECTION, LF_SAVE_VERSION_ACTIVITIES, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfActivities *
lf_activities_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfActivities *)g_object_get_data(G_OBJECT(session), ACTIVITIES_DATA_KEY);
}
