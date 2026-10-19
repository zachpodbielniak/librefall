/*
 * test-hud.c - the modern HUD's models (M8, U8.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Over a started game of the synthetic world: world tooltips resolved
 * from what is put under the crosshair (a pile, a body, a person, a foe,
 * doors, a lever, a building door), walls in between, the activation
 * modes' texts and the world-tooltip hook; the quick-loot plaque's
 * cycling and taking; the target frame's selection rules; the pickup
 * feed from item-picked-up; hit numbers and the damage flash from
 * damage-applied and their lifetimes; the interaction mode wheel's
 * positions and modes; the HUD layout's pieces, persistence (the
 * account's file), resets and refused files; the modern HUD preset.
 * No real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"

typedef struct {
	LfTsWorld  world;
	LfSession *session;
	LfHud     *hud;
	guint64    next_id;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-modern-hud", TRUE,
	             "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->hud = lf_hud_get_for_session(f->session);
	g_assert_nonnull(f->hud);
	f->next_id = G_GUINT64_CONSTANT(0xFFF0000000000000);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* the player's eye and look direction */
static void
ray(
	Fx     *f,
	gfloat *eye,
	gfloat *dir
){
	g_assert_true(lf_session_get_player_ray(f->session, eye, dir));
}

/* turns the player to look at @point */
static void
aim(
	Fx           *f,
	const gfloat *point
){
	gfloat eye[3];
	gfloat dir[3];
	gfloat d[3];
	gfloat len;

	ray(f, eye, dir);
	d[0] = point[0] - eye[0];
	d[1] = point[1] - eye[1];
	d[2] = point[2] - eye[2];
	len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	g_assert_cmpfloat(len, >, 0.01f);
	lf_session_set_player_look(f->session, (gfloat)(atan2((gdouble)d[0], (gdouble)d[2]) * 180.0 / G_PI),
	                           (gfloat)(asin((gdouble)(d[1] / len)) * 180.0 / G_PI));
}

/* a point @distance ahead of the eye, level, along the current yaw; @drop below the eye */
static void
ahead(
	Fx     *f,
	gfloat  distance,
	gfloat  drop,
	gfloat *out
){
	gfloat eye[3];
	gfloat dir[3];
	gfloat yaw;

	ray(f, eye, dir);
	lf_session_get_player_look(f->session, &yaw, NULL);
	out[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f) * distance;
	out[1] = eye[1] - drop;
	out[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f) * distance;
}

/* a pile with @n daggers @distance ahead on the player's feet level */
static LfContainer *
pile_ahead(
	Fx              *f,
	LfContainerKind  kind,
	gfloat           distance,
	guint            n
){
	g_autoptr(LfContainer) container = NULL;
	LfItemTemplateTable *templates;
	gfloat feet[3];
	gfloat at[3];
	guint i;

	lf_session_get_player_position(f->session, feet);
	ahead(f, distance, 0.0f, at);
	at[1] = feet[1];
	container = lf_container_new(kind, f->next_id++, at);
	templates = lf_session_get_item_templates(f->session);
	for (i = 0; i < n; i++) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		item = i == 0 ? lf_item_new_gold(templates, 35) : lf_item_new_weapon(templates, (gint)(i % 3), 1, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_container_get_items(container), item);
	}
	lf_loot_system_add(lf_session_get_loot(f->session), container);
	/* aim at the pile's middle */
	at[1] += 0.2f;
	aim(f, at);
	return container;
}

/* a scene object @distance ahead at eye height, added to the active scene */
static LfSceneObject *
object_ahead(
	Fx                *f,
	LfSceneObjectKind  kind,
	gfloat             distance
){
	static const gfloat min[3] = { -0.5f, -1.0f, -0.5f };
	static const gfloat max[3] = { 0.5f, 1.0f, 0.5f };
	g_autoptr(LfSceneObject) object = NULL;
	LfTransform m;
	LfScene *scene;
	gfloat at[3];

	ahead(f, distance, 0.0f, at);
	lf_transform_identity(&m);
	m.m[12] = at[0];
	m.m[13] = at[1];
	m.m[14] = at[2];
	object = lf_scene_object_new(kind, 1000, f->next_id++, &m);
	lf_scene_object_set_local_bounds(object, min, max);
	scene = lf_action_system_get_scene(lf_session_get_action_system(f->session));
	if (scene == NULL)
		scene = lf_world_get_scene(lf_session_get_world(f->session));
	lf_scene_add_object(scene, object);
	aim(f, at);
	return object;
}

static LfWorldTooltip *
resolve(
	Fx               *f,
	LfActivationMode  mode
){
	gfloat eye[3];
	gfloat dir[3];

	ray(f, eye, dir);
	return lf_world_tooltip_resolve(f->session, eye, dir, mode);
}

/* --- world tooltips --- */

static void
test_tooltip_containers(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldTooltip) pile = NULL;
	g_autoptr(LfWorldTooltip) far = NULL;
	g_autoptr(LfWorldTooltip) body = NULL;
	g_autoptr(LfWorldTooltip) info = NULL;
	LfContainer *container;

	(void)data;
	container = pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 1.5f, 3);
	pile = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(pile);
	g_assert_cmpint(pile->kind, ==, LF_WORLD_TOOLTIP_KIND_LOOT);
	g_assert_cmpstr(pile->title, ==, "Treasure");
	g_assert_cmpstr(pile->action, ==, "Search");
	g_assert_cmpstr(pile->detail, ==, "3 items");
	g_assert_true(pile->in_reach);
	g_assert_cmpuint(pile->load_id, ==, lf_container_get_load_id(container));
	info = resolve(f, LF_ACTIVATION_MODE_INFO);
	g_assert_cmpstr(info->action, ==, "Examine");

	/* far beyond reach: named, not in reach */
	lf_loot_system_clear(lf_session_get_loot(f->session));
	pile_ahead(f, LF_CONTAINER_KIND_DROPPED_LOOT, 5.0f, 0);
	far = resolve(f, LF_ACTIVATION_MODE_GRAB);
	if (far != NULL) {
		g_assert_cmpint(far->kind, ==, LF_WORLD_TOOLTIP_KIND_LOOT);
		g_assert_cmpstr(far->title, ==, "Dropped items");
		g_assert_cmpstr(far->detail, ==, "Empty");
		g_assert_false(far->in_reach);
	} else {
		g_test_message("a wall stands within 5 m of the start");
	}

	/* a body is named after its owner */
	lf_loot_system_clear(lf_session_get_loot(f->session));
	container = pile_ahead(f, LF_CONTAINER_KIND_CORPSE, 1.2f, 1);
	lf_container_set_name(container, "Rat");
	body = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(body);
	g_assert_cmpint(body->kind, ==, LF_WORLD_TOOLTIP_KIND_CORPSE);
	g_assert_cmpstr(body->title, ==, "Rat");
	g_assert_cmpstr(body->detail, ==, "1 item");
}

static void
test_tooltip_people_and_foes(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldTooltip) grab = NULL;
	g_autoptr(LfWorldTooltip) steal = NULL;
	g_autoptr(LfWorldTooltip) foe = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfNpc) npc = NULL;
	LfEnemy *enemy;
	gfloat feet[3];
	gfloat at[3];

	(void)data;
	/* a person 1.5 m ahead (the manager keeps its own reference) */
	npc = lf_npc_new(LF_NPC_KIND_STATIC, f->next_id++);
	lf_npc_set_name(npc, "Brisienna");
	lf_session_get_player_position(f->session, feet);
	ahead(f, 1.5f, 0.0f, at);
	at[1] = feet[1];
	lf_npc_set_position(npc, at);
	lf_npc_manager_add(lf_session_get_npcs(f->session), npc);
	at[1] += 1.0f;
	aim(f, at);
	grab = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(grab);
	g_assert_cmpint(grab->kind, ==, LF_WORLD_TOOLTIP_KIND_PERSON);
	g_assert_cmpstr(grab->title, ==, "Brisienna");
	g_assert_cmpstr(grab->action, ==, "Talk");
	g_assert_true(grab->in_reach);
	steal = resolve(f, LF_ACTIVATION_MODE_STEAL);
	g_assert_cmpstr(steal->action, ==, "Pickpocket");
	lf_npc_manager_remove(lf_session_get_npcs(f->session), npc);

	/* a foe further on */
	lf_session_get_player_position(f->session, feet);
	ahead(f, 2.5f, 0.0f, at);
	at[1] = feet[1];
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, at, &error);
	g_assert_no_error(error);
	at[1] += 0.5f;
	aim(f, at);
	foe = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(foe);
	g_assert_cmpint(foe->kind, ==, LF_WORLD_TOOLTIP_KIND_ENEMY);
	g_assert_cmpstr(foe->title, ==, lf_entity_get_name(LF_ENTITY(enemy)));
	g_assert_null(foe->action);
	g_assert_nonnull(g_strrstr(foe->detail, "Level"));
	g_assert_cmpuint(foe->load_id, ==, lf_entity_get_load_id(LF_ENTITY(enemy)));
}

static void
test_tooltip_objects(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfWorldTooltip) lever = NULL;
	g_autoptr(LfWorldTooltip) door = NULL;
	g_autoptr(LfWorldTooltip) locked = NULL;
	g_autoptr(LfWorldTooltip) pick = NULL;
	g_autoptr(LfWorldTooltip) exit = NULL;
	g_autoptr(LfWorldTooltip) none = NULL;
	LfSceneObjectAction action;
	LfSceneObjectDoor record;
	LfSceneObject *object;
	gfloat eye[3];
	gfloat dir[3];
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };

	(void)data;
	/* a lever */
	object = object_ahead(f, LF_SCENE_OBJECT_KIND_ACTION, 1.2f);
	memset(&action, 0, sizeof(action));
	action.kind = LF_ACTION_KIND_ACTIVATE;
	action.sound_index = -1;
	action.trigger_flags = LF_ACTION_TRIGGER_FLAG_DIRECT;
	lf_scene_object_set_action(object, &action);
	lever = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(lever);
	g_assert_cmpint(lever->kind, ==, LF_WORLD_TOOLTIP_KIND_ACTION);
	g_assert_cmpstr(lever->action, ==, "Use");
	g_assert_cmpuint(lever->load_id, ==, lf_scene_object_get_load_id(object));
	g_assert_cmpstr(lever->title, ==, "Mechanism");
	/* gaps: an action object is named for what it does */
	{
		static const struct {
			LfActionKind kind;
			const gchar *title;
		} named[] = {
			{ LF_ACTION_KIND_ROTATION, "Lever" }, { LF_ACTION_KIND_TELEPORT, "Portal" },
			{ LF_ACTION_KIND_HURT22, "Trap" }, { LF_ACTION_KIND_UNLOCK_DOOR, "Door lever" },
			{ LF_ACTION_KIND_SHOW_TEXT, "Inscription" }, { LF_ACTION_KIND_POSITIVE_Y, "Gate" },
			{ LF_ACTION_KIND_POSITIVE_X, "Sliding panel" }
		};
		guint n;

		for (n = 0; n < G_N_ELEMENTS(named); n++) {
			action.kind = named[n].kind;
			lf_scene_object_set_action(object, &action);
			g_clear_pointer(&lever, lf_world_tooltip_free);
			lever = resolve(f, LF_ACTIVATION_MODE_GRAB);
			g_assert_nonnull(lever);
			g_assert_cmpstr(lever->title, ==, named[n].title);
		}
		action.kind = LF_ACTION_KIND_ACTIVATE;
		lf_scene_object_set_action(object, &action);
	}
	/* a door nearer than the lever, then locked */
	object = object_ahead(f, LF_SCENE_OBJECT_KIND_DOOR, 1.0f);
	memset(&record, 0, sizeof(record));
	record.open_angle = LF_ACTION_DOOR_OPEN_ANGLE;
	record.open_duration = LF_ACTION_DOOR_OPEN_DURATION;
	lf_scene_object_set_door(object, &record);
	door = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(door);
	g_assert_cmpint(door->kind, ==, LF_WORLD_TOOLTIP_KIND_DOOR);
	g_assert_cmpstr(door->title, ==, "Door");
	g_assert_cmpstr(door->action, ==, "Open");
	g_assert_null(door->detail);
	record.lock_level = 6;
	record.start_lock_level = 6;
	lf_scene_object_set_door(object, &record);
	locked = resolve(f, LF_ACTIVATION_MODE_GRAB);
	if (lf_action_system_get_door_lock(lf_session_get_action_system(f->session), object) > 0) {
		g_assert_cmpstr(locked->detail, ==, "Locked");
		pick = resolve(f, LF_ACTIVATION_MODE_STEAL);
		g_assert_cmpstr(pick->action, ==, "Pick the lock");
	}

	/* inside a dungeon a static door (nearer still) is the way out */
	object = object_ahead(f, LF_SCENE_OBJECT_KIND_STATIC_DOOR, 0.8f);
	exit = resolve(f, LF_ACTIVATION_MODE_GRAB);
	g_assert_nonnull(exit);
	g_assert_cmpint(exit->kind, ==, LF_WORLD_TOOLTIP_KIND_EXIT);
	g_assert_cmpstr(exit->action, ==, "Leave");

	/* bad rays give nothing */
	ray(f, eye, dir);
	g_assert_null(lf_world_tooltip_resolve(f->session, eye, (const gfloat[3]){ 0.0f, 0.0f, 0.0f },
	                                       LF_ACTIVATION_MODE_GRAB));
	none = lf_world_tooltip_resolve(f->session, eye, up, LF_ACTIVATION_MODE_GRAB);
	if (none != NULL)
		g_assert_cmpint(none->kind, !=, LF_WORLD_TOOLTIP_KIND_EXIT);
	(void)object;
}

/* the hook's handler: renames people, hides doors */
static gboolean
on_world_tooltip(
	LfHookEvent *event,
	gpointer     user_data
){
	guint *count;

	count = (guint *)user_data;
	(*count)++;
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "loot") == 0) {
		lf_hook_event_set_string(event, "title", "Shiny things");
		lf_hook_event_set_string(event, "detail", "");
	} else if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "corpse") == 0) {
		lf_hook_event_set_boolean(event, "hide", TRUE);
	}
	return FALSE;
}

static void
test_tooltip_hook(
	Fx            *f,
	gconstpointer  data
){
	const LfWorldTooltip *shown;
	guint count;
	guint id;

	(void)data;
	count = 0;
	id = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_WORLD_TOOLTIP, on_world_tooltip,
	                         &count, NULL, 0);
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_WORLD_TOOLTIP), ==, LF_HOOK_REDUCTION_TRANSFORM);
	g_assert_cmpstr(lf_enum_to_nick(LF_TYPE_HOOK_POINT, LF_HOOK_WORLD_TOOLTIP), ==, "world-tooltip");

	pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 1.5f, 2);
	lf_hud_look(f->hud);
	shown = lf_hud_get_tooltip(f->hud);
	g_assert_nonnull(shown);
	g_assert_cmpstr(shown->title, ==, "Shiny things");
	g_assert_null(shown->detail);
	g_assert_cmpstr(shown->action, ==, "Search");
	g_assert_cmpuint(count, ==, 1);
	/* the same target: the hook does not run again */
	lf_hud_look(f->hud);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_cmpuint(count, ==, 1);

	/* a hidden kind shows nothing */
	lf_loot_system_clear(lf_session_get_loot(f->session));
	pile_ahead(f, LF_CONTAINER_KIND_CORPSE, 1.2f, 1);
	lf_hud_look(f->hud);
	g_assert_null(lf_hud_get_tooltip(f->hud));
	g_assert_cmpuint(count, ==, 2);
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), id);
}

/* --- the quick-loot plaque --- */

static void
count_changed(
	gpointer  object,
	gpointer  user_data
){
	(void)object;
	(*(guint *)user_data)++;
}

static void
test_quick_loot(
	Fx            *f,
	gconstpointer  data
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *gold = NULL;
	LfQuickLoot *loot;
	LfContainer *container;
	guint changes;
	gint before;

	(void)data;
	loot = lf_hud_get_quick_loot(f->hud);
	g_assert_cmpint(lf_quick_loot_get_selected(loot), ==, -1);
	g_assert_cmpint(lf_quick_loot_cycle(loot, 1), ==, -1);
	g_assert_false(lf_quick_loot_take(loot));
	changes = 0;
	g_signal_connect(loot, "changed", G_CALLBACK(count_changed), &changes);

	/* looking at a pile in reach shows it */
	container = pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 1.5f, 8);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_true(lf_quick_loot_get_container(loot) == container);
	g_assert_cmpuint(lf_quick_loot_get_count(loot), ==, 8);
	g_assert_cmpint(lf_quick_loot_get_selected(loot), ==, 0);
	g_assert_cmpuint(changes, >, 0);
	gold = lf_quick_loot_describe_item(loot, 0);
	g_assert_nonnull(gold);
	g_assert_nonnull(g_strrstr(gold, "35"));

	/* cycling wraps both ways and scrolls the rows */
	g_assert_cmpint(lf_quick_loot_cycle(loot, -1), ==, 7);
	g_assert_cmpuint(lf_quick_loot_get_first_row(loot), ==, 8 - LF_QUICK_LOOT_ROWS);
	g_assert_cmpint(lf_quick_loot_cycle(loot, 1), ==, 0);
	g_assert_cmpuint(lf_quick_loot_get_first_row(loot), ==, 0);
	g_assert_cmpint(lf_quick_loot_cycle(loot, 3), ==, 3);
	g_assert_true(lf_quick_loot_select(loot, 6));
	g_assert_false(lf_quick_loot_select(loot, 99));
	g_assert_cmpuint(lf_quick_loot_get_first_row(loot), ==, 1);
	/* the same container keeps the selection */
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_cmpint(lf_quick_loot_get_selected(loot), ==, 6);

	/* take one: the next moves up into the row */
	first = lf_quick_loot_describe_item(loot, 7);
	before = lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session)));
	g_assert_true(lf_quick_loot_take(loot));
	g_assert_cmpuint(lf_quick_loot_get_count(loot), ==, 7);
	g_assert_cmpint(lf_quick_loot_get_selected(loot), ==, 6);
	{
		g_autofree gchar *now = lf_quick_loot_describe_item(loot, 6);

		g_assert_cmpstr(now, ==, first);
	}
	/* the gold goes to the purse */
	g_assert_true(lf_quick_loot_select(loot, 0));
	g_assert_true(lf_quick_loot_take(loot));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(lf_session_get_player(f->session))), ==, before + 35);

	/* take all empties it: no longer shown */
	g_assert_cmpuint(lf_quick_loot_take_all(loot), ==, 6);
	g_assert_null(lf_quick_loot_get_container(loot));
	g_assert_cmpint(lf_quick_loot_get_selected(loot), ==, -1);
	g_assert_cmpuint(lf_quick_loot_take_all(loot), ==, 0);

	/* shop shelves keep their window (and its crime rules) */
	lf_loot_system_clear(lf_session_get_loot(f->session));
	pile_ahead(f, LF_CONTAINER_KIND_SHOP_SHELVES, 1.5f, 2);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_nonnull(lf_hud_get_tooltip(f->hud));
	g_assert_null(lf_quick_loot_get_container(loot));

	/* out of reach: no plaque */
	lf_loot_system_clear(lf_session_get_loot(f->session));
	pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 6.0f, 2);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_null(lf_quick_loot_get_container(loot));

	/* the plaque's option off: it follows nothing */
	g_object_set(f->world.config, "ui-modern-hud", FALSE, NULL);
	lf_loot_system_clear(lf_session_get_loot(f->session));
	pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 1.5f, 2);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_null(lf_quick_loot_get_container(loot));
	g_assert_null(lf_hud_get_tooltip(f->hud));
}

/* --- the target frame --- */

static void
test_target_frame(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfTargetFrame) frame = NULL;
	LfEnemy *a;
	LfEnemy *b;
	LfEntity *player;
	gfloat feet[3];
	gint before;

	(void)data;
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_session_get_player_position(f->session, feet);
	feet[0] += 30.0f;
	a = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	feet[2] += 3.0f;
	b = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);

	/* the rules on their own */
	frame = lf_target_frame_new();
	g_assert_null(lf_target_frame_get_target(frame));
	g_assert_cmpfloat(lf_target_frame_get_health(frame), ==, 0.0f);
	lf_target_frame_update(frame, LF_ENTITY(a), 0.1);
	g_assert_true(lf_target_frame_get_target(frame) == LF_ENTITY(a));
	g_assert_true(lf_target_frame_is_looked_at(frame));
	g_assert_cmpfloat(lf_target_frame_get_health(frame), ==, 1.0f);
	/* looked at only: gone a second after looking away */
	lf_target_frame_update(frame, NULL, 0.5);
	g_assert_true(lf_target_frame_get_target(frame) == LF_ENTITY(a));
	lf_target_frame_update(frame, NULL, 0.6);
	g_assert_null(lf_target_frame_get_target(frame));
	/* hit: stays for the hit time */
	lf_target_frame_note_hit(frame, LF_ENTITY(b));
	lf_target_frame_update(frame, NULL, LF_TARGET_FRAME_HIT_SECONDS - 1.0);
	g_assert_true(lf_target_frame_get_target(frame) == LF_ENTITY(b));
	/* looking at another foe takes the frame at once */
	lf_target_frame_update(frame, LF_ENTITY(a), 0.1);
	g_assert_true(lf_target_frame_get_target(frame) == LF_ENTITY(a));
	/* a hit on another while looking at one does not steal it */
	lf_target_frame_note_hit(frame, LF_ENTITY(b));
	g_assert_true(lf_target_frame_get_target(frame) == LF_ENTITY(a));
	lf_target_frame_clear(frame);
	g_assert_null(lf_target_frame_get_target(frame));

	/* through the session: the player's hit makes the HUD's target */
	before = lf_entity_get_health(LF_ENTITY(b));
	g_assert_cmpint(lf_entity_damage(LF_ENTITY(b), 1, LF_DAMAGE_SOURCE_MELEE, player), ==, 1);
	g_assert_true(lf_target_frame_get_target(lf_hud_get_target_frame(f->hud)) == LF_ENTITY(b));
	g_assert_cmpfloat(lf_target_frame_get_health(lf_hud_get_target_frame(f->hud)), <, 1.0f);
	(void)before;
	/* a kill: the bar empties, the frame goes a moment later */
	lf_entity_damage(LF_ENTITY(b), 10000, LF_DAMAGE_SOURCE_MELEE, player);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(b)));
	lf_hud_update(f->hud, 0.1);
	g_assert_cmpfloat(lf_target_frame_get_health(lf_hud_get_target_frame(f->hud)), ==, 0.0f);
	lf_hud_update(f->hud, LF_TARGET_FRAME_DEAD_SECONDS + 0.1);
	g_assert_null(lf_target_frame_get_target(lf_hud_get_target_frame(f->hud)));
}

/* --- the pickup feed --- */

static void
test_pickup_feed(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfPickupFeed) feed = NULL;
	g_autofree gchar *line = NULL;
	LfPickupFeed *hud_feed;
	guint i;

	(void)data;
	feed = lf_pickup_feed_new();
	g_assert_false(lf_pickup_feed_push(feed, NULL, 1, LF_ITEM_GROUP_WEAPONS));
	g_assert_false(lf_pickup_feed_push(feed, "x", 0, LF_ITEM_GROUP_CURRENCY));
	g_assert_true(lf_pickup_feed_push(feed, "Iron Dagger", 1, LF_ITEM_GROUP_WEAPONS));
	g_assert_true(lf_pickup_feed_push(feed, "35 Gold Pieces", 35, LF_ITEM_GROUP_CURRENCY));
	g_assert_true(lf_pickup_feed_push(feed, "Arrow", 20, LF_ITEM_GROUP_WEAPONS));
	g_assert_true(lf_pickup_feed_push(feed, "12 Gold Pieces", 12, LF_ITEM_GROUP_CURRENCY));
	g_assert_true(lf_pickup_feed_push(feed, "Arrow", 10, LF_ITEM_GROUP_WEAPONS));
	g_assert_cmpuint(lf_pickup_feed_get_count(feed), ==, 3);
	line = lf_pickup_feed_get_line(feed, 0);
	g_assert_cmpstr(line, ==, "+ Iron Dagger");
	g_clear_pointer(&line, g_free);
	line = lf_pickup_feed_get_line(feed, 1);
	g_assert_cmpstr(line, ==, "+ 47 gold");
	g_clear_pointer(&line, g_free);
	line = lf_pickup_feed_get_line(feed, 2);
	g_assert_cmpstr(line, ==, "+ Arrow x 30");
	/* a full feed drops the oldest */
	for (i = 0; i < LF_PICKUP_FEED_ROWS; i++) {
		g_autofree gchar *name = g_strdup_printf("Ring %u", i);

		lf_pickup_feed_push(feed, name, 1, LF_ITEM_GROUP_JEWELLERY);
	}
	g_assert_cmpuint(lf_pickup_feed_get_count(feed), ==, LF_PICKUP_FEED_ROWS);
	/* rows fade and go */
	lf_pickup_feed_update(feed, LF_PICKUP_FEED_SECONDS - 0.5);
	g_assert_cmpfloat(lf_pickup_feed_get_alpha(feed, 0), <, 1.0f);
	lf_pickup_feed_update(feed, 1.0);
	g_assert_cmpuint(lf_pickup_feed_get_count(feed), ==, 0);

	/* the session's: item-picked-up from a take */
	hud_feed = lf_hud_get_pickup_feed(f->hud);
	pile_ahead(f, LF_CONTAINER_KIND_RANDOM_TREASURE, 1.5f, 2);
	lf_hud_update(f->hud, 1.0 / 60.0);
	g_assert_cmpuint(lf_quick_loot_take_all(lf_hud_get_quick_loot(f->hud)), ==, 2);
	g_assert_cmpuint(lf_pickup_feed_get_count(hud_feed), ==, 2);
	g_clear_pointer(&line, g_free);
	line = lf_pickup_feed_get_line(hud_feed, 0);
	g_assert_cmpstr(line, ==, "+ 35 gold");
	lf_hud_update(f->hud, LF_PICKUP_FEED_SECONDS + 0.1);
	g_assert_cmpuint(lf_pickup_feed_get_count(hud_feed), ==, 0);
}

/* --- hit numbers and the damage flash --- */

static void
test_hit_numbers(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHitNumbers) numbers = NULL;
	g_autoptr(GError) error = NULL;
	LfHitNumbers *hud_numbers;
	LfEnemy *enemy;
	LfEntity *player;
	gfloat feet[3] = { 1.0f, 2.0f, 3.0f };
	gfloat position[3];
	gfloat alpha;
	gfloat scale;
	gfloat rgba[4];
	gfloat early;

	(void)data;
	numbers = lf_hit_numbers_new();
	g_assert_cmpuint(lf_hit_numbers_add(numbers, 0, feet, FALSE), ==, 0);
	g_assert_cmpuint(lf_hit_numbers_add(numbers, 12, feet, FALSE), >, 0);
	g_assert_cmpuint(lf_hit_numbers_add(numbers, 30, feet, TRUE), >, 0);
	g_assert_cmpuint(lf_hit_numbers_get_count(numbers), ==, 2);
	g_assert_cmpstr(lf_hit_numbers_get_text(numbers, 0), ==, "12");
	g_assert_true(lf_hit_numbers_get_state(numbers, 0, position, &alpha, &scale, rgba));
	g_assert_cmpfloat_with_epsilon(position[1], 2.0f + LF_HIT_NUMBERS_HEAD_HEIGHT, 1e-4);
	g_assert_cmpfloat(alpha, ==, 1.0f);
	g_assert_true(lf_hit_numbers_get_state(numbers, 1, NULL, NULL, &scale, rgba));
	g_assert_cmpfloat(scale, >, 1.35f);
	g_assert_false(lf_hit_numbers_get_state(numbers, 2, NULL, NULL, NULL, NULL));

	/* they rise and fade over their life, then go */
	lf_hit_numbers_update(numbers, 0.3);
	lf_hit_numbers_get_state(numbers, 0, position, NULL, NULL, NULL);
	early = position[1];
	g_assert_cmpfloat(early, >, 2.0f + LF_HIT_NUMBERS_HEAD_HEIGHT);
	lf_hit_numbers_update(numbers, 0.6);
	lf_hit_numbers_get_state(numbers, 0, position, &alpha, NULL, NULL);
	g_assert_cmpfloat(position[1], >, early);
	g_assert_cmpfloat(alpha, <, 1.0f);
	lf_hit_numbers_update(numbers, LF_HIT_NUMBERS_LIFETIME);
	g_assert_cmpuint(lf_hit_numbers_get_count(numbers), ==, 0);

	/* the flash: stronger hits flash stronger, it fades */
	lf_hit_numbers_flash(numbers, 0.01f);
	g_assert_cmpfloat_with_epsilon(lf_hit_numbers_get_flash(numbers), 0.25f + 0.75f * 0.05f, 1e-4);
	lf_hit_numbers_flash(numbers, 0.5f);
	g_assert_cmpfloat(lf_hit_numbers_get_flash(numbers), ==, 1.0f);
	lf_hit_numbers_flash(numbers, 0.01f);
	g_assert_cmpfloat(lf_hit_numbers_get_flash(numbers), ==, 1.0f);
	lf_hit_numbers_update(numbers, LF_HIT_NUMBERS_FLASH_SECONDS / 2.0);
	g_assert_cmpfloat_with_epsilon(lf_hit_numbers_get_flash(numbers), 0.5f, 1e-4);
	lf_hit_numbers_update(numbers, LF_HIT_NUMBERS_FLASH_SECONDS);
	g_assert_cmpfloat(lf_hit_numbers_get_flash(numbers), ==, 0.0f);

	/* the session's: the player's hit floats a number, a foe's hit flashes */
	hud_numbers = lf_hud_get_hit_numbers(f->hud);
	player = LF_ENTITY(lf_session_get_player(f->session));
	lf_session_get_player_position(f->session, feet);
	feet[0] += 20.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(enemy), 2, LF_DAMAGE_SOURCE_MELEE, player);
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 1);
	g_assert_cmpstr(lf_hit_numbers_get_text(hud_numbers, 0), ==, "2");
	/* a hit by someone else floats nothing */
	lf_entity_damage(LF_ENTITY(enemy), 1, LF_DAMAGE_SOURCE_SCRIPT, NULL);
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 1);
	/* the player hurt (god mode applies nothing: no flash) */
	lf_entity_damage(player, 5, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpfloat(lf_hit_numbers_get_flash(hud_numbers), ==, 0.0f);
	g_object_set(f->world.config, "debug-god-mode", FALSE, NULL);
	lf_entity_damage(player, 5, LF_DAMAGE_SOURCE_HAND_TO_HAND, LF_ENTITY(enemy));
	g_assert_cmpfloat(lf_hit_numbers_get_flash(hud_numbers), >, 0.0f);
	/* a new space clears them */
	lf_hit_numbers_clear(hud_numbers);
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 0);

	/* gaps: misses and heals are numbers of their own */
	g_assert_cmpuint(lf_hit_numbers_add_miss(numbers, feet), >, 0);
	g_assert_cmpstr(lf_hit_numbers_get_text(numbers, 0), ==, "Miss");
	g_assert_cmpuint(lf_hit_numbers_add_heal(numbers, 0, feet), ==, 0);
	g_assert_cmpuint(lf_hit_numbers_add_heal(numbers, 7, feet), >, 0);
	g_assert_cmpstr(lf_hit_numbers_get_text(numbers, 1), ==, "+7");
	/* the session: off by default, a swing that missed and health that came back with the options on */
	g_signal_emit_by_name(lf_session_get_melee(f->session), "miss", LF_ENTITY(enemy));
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 0);
	g_object_set(f->world.config, "ui-hit-number-misses", TRUE, "ui-hit-number-heals", TRUE, NULL);
	g_signal_emit_by_name(lf_session_get_melee(f->session), "miss", LF_ENTITY(enemy));
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 1);
	g_assert_cmpstr(lf_hit_numbers_get_text(hud_numbers, 0), ==, "Miss");
	lf_hit_numbers_clear(hud_numbers);
	lf_entity_set_health(player, 3);
	lf_hud_update(f->hud, 0.016);
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 0);
	lf_entity_set_health(player, 13);
	lf_hud_update(f->hud, 0.016);
	g_assert_cmpuint(lf_hit_numbers_get_count(hud_numbers), ==, 1);
	g_assert_cmpstr(lf_hit_numbers_get_text(hud_numbers, 0), ==, "+10");
}

/* damage-applied carries what the hit did */
static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	g_string_append_printf((GString *)user_data, "%" G_GINT64_FORMAT ":%s:%d;",
	                       lf_hook_event_get_int(event, "amount", -1),
	                       lf_hook_event_get_string(event, "source"),
	                       lf_hook_event_get_boolean(event, "fatal", FALSE));
	return FALSE;
}

static void
test_damage_applied(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) log = NULL;
	LfEnemy *enemy;
	gfloat feet[3];
	guint id;

	(void)data;
	g_assert_cmpint(lf_hook_point_get_reduction(LF_HOOK_DAMAGE_APPLIED), ==, LF_HOOK_REDUCTION_BROADCAST);
	log = g_string_new(NULL);
	id = lf_hook_bus_connect(lf_session_get_hooks(f->session), LF_HOOK_DAMAGE_APPLIED, on_damage_applied,
	                         log, NULL, 0);
	lf_session_get_player_position(f->session, feet);
	feet[0] += 20.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(enemy), 1, LF_DAMAGE_SOURCE_SCRIPT, NULL);
	/* nothing applied, no hook */
	lf_entity_damage(LF_ENTITY(enemy), 0, LF_DAMAGE_SOURCE_SCRIPT, NULL);
	lf_entity_damage(LF_ENTITY(enemy), 100000, LF_DAMAGE_SOURCE_SPELL, NULL);
	g_assert_true(g_str_has_prefix(log->str, "1:script:0;"));
	g_assert_true(g_str_has_suffix(log->str, ":spell:1;"));
	lf_hook_bus_disconnect(lf_session_get_hooks(f->session), id);
}

/* --- the interaction mode wheel --- */

static void
test_mode_wheel(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfInteractionWheel) wheel = NULL;
	LfActivation *activation;
	LfActivationMode mode;
	gfloat x;
	gfloat y;

	(void)data;
	/* Daggerfall's order clockwise from the top */
	g_assert_cmpint(lf_interaction_wheel_get_mode_at(0), ==, LF_ACTIVATION_MODE_STEAL);
	g_assert_cmpint(lf_interaction_wheel_get_mode_at(1), ==, LF_ACTIVATION_MODE_GRAB);
	g_assert_cmpint(lf_interaction_wheel_get_mode_at(2), ==, LF_ACTIVATION_MODE_INFO);
	g_assert_cmpint(lf_interaction_wheel_get_mode_at(3), ==, LF_ACTIVATION_MODE_TALK);
	g_assert_cmpint(lf_interaction_wheel_get_mode_at(9), ==, LF_ACTIVATION_MODE_GRAB);
	g_assert_cmpint(lf_interaction_wheel_get_index_of(LF_ACTIVATION_MODE_TALK), ==, 3);
	g_assert_cmpstr(lf_interaction_wheel_get_label(2), ==, "Info");
	g_assert_null(lf_interaction_wheel_get_label(4));

	wheel = lf_interaction_wheel_new();
	g_assert_false(lf_interaction_wheel_is_open(wheel));
	g_assert_cmpint(lf_interaction_wheel_point(wheel, 0.0f, -40.0f), ==, -1);
	lf_interaction_wheel_open(wheel, LF_ACTIVATION_MODE_INFO);
	g_assert_cmpint(lf_interaction_wheel_get_selected(wheel), ==, 2);
	/* pointing: up steal, right grab, left talk; a nudge keeps it */
	g_assert_cmpint(lf_interaction_wheel_point(wheel, 0.0f, -40.0f), ==, 0);
	g_assert_cmpint(lf_interaction_wheel_point(wheel, 40.0f, 3.0f), ==, 1);
	g_assert_cmpint(lf_interaction_wheel_point(wheel, -40.0f, 0.0f), ==, 3);
	g_assert_cmpint(lf_interaction_wheel_point(wheel, 2.0f, 2.0f), ==, 3);
	g_assert_cmpint(lf_interaction_wheel_step(wheel, 1), ==, 0);
	g_assert_true(lf_interaction_wheel_get_item_position(wheel, 1, 30.0f, &x, &y));
	g_assert_cmpfloat_with_epsilon(x, 30.0f, 1e-4);
	g_assert_true(lf_interaction_wheel_close(wheel, TRUE, &mode));
	g_assert_cmpint(mode, ==, LF_ACTIVATION_MODE_STEAL);
	lf_interaction_wheel_open(wheel, LF_ACTIVATION_MODE_GRAB);
	g_assert_false(lf_interaction_wheel_close(wheel, FALSE, &mode));

	/* the session's sets the activation's mode when let go */
	activation = lf_session_get_activation(f->session);
	g_assert_cmpint(lf_activation_get_mode(activation), ==, LF_ACTIVATION_MODE_GRAB);
	g_assert_true(lf_hud_open_wheel(f->hud));
	lf_interaction_wheel_point(lf_hud_get_interaction_wheel(f->hud), 0.0f, 40.0f);
	g_assert_true(lf_hud_close_wheel(f->hud, TRUE));
	g_assert_cmpint(lf_activation_get_mode(activation), ==, LF_ACTIVATION_MODE_INFO);
	g_assert_true(lf_hud_open_wheel(f->hud));
	lf_interaction_wheel_point(lf_hud_get_interaction_wheel(f->hud), 0.0f, -40.0f);
	g_assert_false(lf_hud_close_wheel(f->hud, FALSE));
	g_assert_cmpint(lf_activation_get_mode(activation), ==, LF_ACTIVATION_MODE_INFO);
	g_assert_false(lf_hud_close_wheel(f->hud, TRUE));
}

/* --- the layout --- */

static void
test_layout(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfHudLayout) other = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *text = NULL;
	LfHudLayout *layout;
	gint anchor;
	const gchar *path;
	gfloat x;
	gfloat y;

	(void)data;
	layout = lf_hud_get_layout(f->hud);
	/* the account's file, in the (isolated) configuration directory */
	path = lf_hud_layout_get_path(layout);
	g_assert_nonnull(path);
	g_assert_true(g_str_has_prefix(path, g_get_user_config_dir()));
	g_assert_true(g_str_has_suffix(path, LF_HUD_LAYOUT_FILE_NAME));

	/* every piece, the older ones included */
	ids = lf_hud_layout_get_pieces(layout);
	g_assert_true(g_strv_contains((const gchar * const *)ids, "compass"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "quest-tracker"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "action-bars"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "world-tooltip"));
	g_assert_true(g_strv_contains((const gchar * const *)ids, "mode-wheel"));
	g_assert_cmpstr(lf_hud_layout_get_frame_name(layout, "quick-loot"), ==, "HudQuickLoot");
	g_assert_cmpstr(lf_hud_layout_find_by_frame(layout, "HudQuestTracker"), ==, "quest-tracker");
	g_assert_true(lf_hud_layout_is_placed(layout, "target-frame"));
	g_assert_false(lf_hud_layout_is_placed(layout, "compass"));
	g_assert_false(lf_hud_layout_add_piece(layout, "compass", NULL, "X", TRUE, LRG_HUD_ANCHOR_TOP, 0, 0));
	g_assert_true(lf_hud_layout_add_piece(layout, "mod-clock", "Clock", "ModClock", TRUE,
	                                      LRG_HUD_ANCHOR_TOP_LEFT, 4.0f, 4.0f));

	/* learning where a piece places itself is no change of the player's */
	g_assert_true(lf_hud_layout_learn_default(layout, "compass", 250.0f, 180.0f, 69.0f, 17.0f, 320.0f, 200.0f));
	/* the modern UI pass: every piece learns where the regions put it */
	g_assert_true(lf_hud_layout_learn_default(layout, "target-frame", 0.0f, 0.0f, 9.0f, 9.0f, 320.0f, 200.0f));
	g_assert_false(lf_hud_layout_learn_default(layout, "no-such-piece", 0.0f, 0.0f, 9.0f, 9.0f, 320.0f, 200.0f));
	g_assert_false(lf_hud_layout_is_modified(layout, "target-frame"));
	g_assert_true(lf_hud_layout_get_position(layout, "compass", &anchor, &x, &y));
	g_assert_cmpint(anchor, ==, LRG_HUD_ANCHOR_BOTTOM_RIGHT);
	g_assert_false(lf_hud_layout_is_modified(layout, "compass"));
	g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

	/* the player's changes are written at once */
	g_assert_true(lf_hud_layout_set_position(layout, "target-frame", LRG_HUD_ANCHOR_TOP_LEFT, 10.0f, 50.0f));
	g_assert_true(lf_hud_layout_place_rect(layout, "compass", 0.0f, 0.0f, 69.0f, 17.0f, 320.0f, 200.0f));
	g_assert_true(lf_hud_layout_set_locked(layout, "compass", TRUE));
	g_assert_false(lf_hud_layout_move_by(layout, "compass", 1.0f, 1.0f));
	g_assert_true(lf_hud_layout_set_hidden(layout, "mode-icon", TRUE));
	g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
	g_assert_nonnull(strstr(text, "target-frame"));
	g_assert_nonnull(strstr(text, "mode-icon"));

	/* a fresh layout (another session) reads it */
	other = lf_hud_layout_new();
	lf_hud_layout_set_path(other, path);
	g_assert_true(lf_hud_layout_load(other, &error));
	g_assert_no_error(error);
	g_assert_true(lf_hud_layout_is_modified(other, "target-frame"));
	g_assert_true(lf_hud_layout_get_position(other, "target-frame", &anchor, &x, &y));
	g_assert_cmpint(anchor, ==, LRG_HUD_ANCHOR_TOP_LEFT);
	g_assert_cmpfloat(y, ==, 50.0f);
	g_assert_true(lf_hud_layout_get_locked(other, "compass"));
	g_assert_true(lf_hud_layout_get_hidden(other, "mode-icon"));

	/* reset one, then all: the file follows */
	g_assert_true(lf_hud_layout_reset(layout, "target-frame"));
	g_assert_false(lf_hud_layout_is_modified(layout, "target-frame"));
	g_assert_false(lf_hud_layout_reset(layout, "nothing"));
	g_assert_true(lf_hud_layout_reset(layout, NULL));
	g_assert_false(lf_hud_layout_get_locked(layout, "compass"));
	g_assert_true(lf_hud_layout_load(other, &error));
	g_assert_false(lf_hud_layout_get_locked(other, "compass"));
	g_assert_false(lf_hud_layout_get_hidden(other, "mode-icon"));

	/* a bad or newer file is refused and changes nothing */
	g_assert_true(lf_hud_layout_set_hidden(other, "feed", FALSE) == FALSE);
	g_assert_true(lf_hud_layout_set_hidden(other, "pickup-feed", TRUE));
	g_assert_true(g_file_set_contents(path, "version: 1\npieces:\n  compass: [1, 2]\n", -1, NULL));
	g_assert_false(lf_hud_layout_load(other, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_true(lf_hud_layout_get_hidden(other, "pickup-feed"));
	g_assert_true(g_file_set_contents(path, "version: 2\n", -1, NULL));
	g_assert_false(lf_hud_layout_load(other, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INCOMPATIBLE);
	g_clear_error(&error);
	/* an unwritable path warns but the layout keeps working */
	g_unlink(path);
	lf_hud_layout_set_path(other, NULL);
	g_assert_true(lf_hud_layout_save(other, &error));
	g_assert_true(lf_hud_layout_load(other, &error));
}

/* --- the preset and the options --- */

static void
test_preset(
	Fx            *f,
	gconstpointer  data
){
	const gchar * const *pieces;
	LfConfig *config;
	gboolean value;
	gdouble scale;

	(void)data;
	config = f->world.config;
	pieces = lf_config_get_modern_hud_pieces();
	g_assert_true(g_strv_contains(pieces, "ui-quick-loot"));
	g_assert_true(g_strv_contains(pieces, "ui-action-bars"));
	g_assert_true(g_strv_contains(pieces, "ui-quest-tracker"));

	/* every piece is off by default: the fixture turned the preset on */
	g_object_get(config, "ui-quick-loot", &value, NULL);
	g_assert_false(value);
	g_assert_true(lf_config_get_hud_piece(config, "ui-quick-loot"));
	g_assert_true(lf_config_get_hud_piece(config, "ui-action-bars"));
	g_assert_true(lf_action_bars_get_enabled(lf_action_bars_get_for_session(f->session)));
	/* booleans outside the preset are their own */
	g_assert_false(lf_config_get_hud_piece(config, "ui-large-hud"));
	g_assert_false(lf_config_get_hud_piece(config, "ui-hud-text-scale"));
	g_assert_false(lf_config_get_hud_piece(config, "no-such-option"));
	g_object_set(config, "ui-modern-hud", FALSE, NULL);
	g_assert_false(lf_config_get_hud_piece(config, "ui-quick-loot"));
	g_object_set(config, "ui-hit-numbers", TRUE, NULL);
	g_assert_true(lf_hud_is_enabled(f->hud, "ui-hit-numbers"));
	g_assert_false(lf_hud_is_enabled(f->hud, "ui-target-frame"));
	g_object_get(config, "ui-hud-text-scale", &scale, NULL);
	g_assert_cmpfloat(scale, ==, 1.0);
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add("/hud/tooltip/containers", Fx, NULL, fx_setup, test_tooltip_containers, fx_teardown);
	g_test_add("/hud/tooltip/people-and-foes", Fx, NULL, fx_setup, test_tooltip_people_and_foes, fx_teardown);
	g_test_add("/hud/tooltip/objects", Fx, NULL, fx_setup, test_tooltip_objects, fx_teardown);
	g_test_add("/hud/tooltip/hook", Fx, NULL, fx_setup, test_tooltip_hook, fx_teardown);
	g_test_add("/hud/quick-loot", Fx, NULL, fx_setup, test_quick_loot, fx_teardown);
	g_test_add("/hud/target-frame", Fx, NULL, fx_setup, test_target_frame, fx_teardown);
	g_test_add("/hud/pickup-feed", Fx, NULL, fx_setup, test_pickup_feed, fx_teardown);
	g_test_add("/hud/hit-numbers", Fx, NULL, fx_setup, test_hit_numbers, fx_teardown);
	g_test_add("/hud/damage-applied", Fx, NULL, fx_setup, test_damage_applied, fx_teardown);
	g_test_add("/hud/mode-wheel", Fx, NULL, fx_setup, test_mode_wheel, fx_teardown);
	g_test_add("/hud/layout", Fx, NULL, fx_setup, test_layout, fx_teardown);
	g_test_add("/hud/preset", Fx, NULL, fx_setup, test_preset, fx_teardown);
	return g_test_run();
}
