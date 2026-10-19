/*
 * lf-world-tooltip.c - what the crosshair rests on, named
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The behaviour of jefetienne's World Tooltips mod for
 * Daggerfall Unity (MIT License, Copyright (c) jefetienne), re-derived
 * from its description: no code is ported (docs/licenses.org).  The
 * candidates are the ones lf_session_activate() tries (a container, a
 * person, then the activation ray) plus living foes; the nearest one in
 * front of the first wall wins.  Texts are librefall's own.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* --- the boxed record --- */

LfWorldTooltip *
lf_world_tooltip_new(
	LfWorldTooltipKind  kind,
	const gchar        *title
){
	LfWorldTooltip *tooltip;

	tooltip = g_new0(LfWorldTooltip, 1);
	tooltip->kind = kind;
	tooltip->title = g_strdup(title != NULL ? title : "");
	return tooltip;
}

LfWorldTooltip *
lf_world_tooltip_copy(const LfWorldTooltip *tooltip)
{
	LfWorldTooltip *copy;

	g_return_val_if_fail(tooltip != NULL, NULL);

	copy = g_new(LfWorldTooltip, 1);
	*copy = *tooltip;
	copy->title = g_strdup(tooltip->title);
	copy->action = g_strdup(tooltip->action);
	copy->detail = g_strdup(tooltip->detail);
	return copy;
}

void
lf_world_tooltip_free(LfWorldTooltip *tooltip)
{
	if (tooltip == NULL)
		return;
	g_free(tooltip->title);
	g_free(tooltip->action);
	g_free(tooltip->detail);
	g_free(tooltip);
}

G_DEFINE_BOXED_TYPE(LfWorldTooltip, lf_world_tooltip, lf_world_tooltip_copy, lf_world_tooltip_free)

gboolean
lf_world_tooltip_same_target(
	const LfWorldTooltip *a,
	const LfWorldTooltip *b
){
	if (a == NULL || b == NULL)
		return a == b;
	return a->kind == b->kind && a->load_id == b->load_id && a->in_reach == b->in_reach &&
	       g_strcmp0(a->title, b->title) == 0 && g_strcmp0(a->action, b->action) == 0 &&
	       g_strcmp0(a->detail, b->detail) == 0;
}

/* --- candidates --- */

/* the nearest candidate found so far */
typedef struct {
	LfWorldTooltip *best;
	gfloat          wall;     /* the first wall along the ray */
	const gfloat   *eye;
	const gfloat   *dir;
} Pick;

/* offers a candidate at @distance; the pick takes ownership */
static void
offer(
	Pick           *pick,
	LfWorldTooltip *candidate,
	gfloat          distance,
	gfloat          reach
){
	guint axis;

	if (candidate == NULL)
		return;
	if (distance > pick->wall + 0.01f ||
	    (pick->best != NULL && pick->best->distance <= distance)) {
		lf_world_tooltip_free(candidate);
		return;
	}
	candidate->distance = distance;
	candidate->in_reach = distance <= reach;
	for (axis = 0; axis < 3; axis++)
		candidate->position[axis] = pick->eye[axis] + pick->dir[axis] * distance;
	lf_world_tooltip_free(pick->best);
	pick->best = candidate;
}

static void
set_texts(
	LfWorldTooltip *tooltip,
	const gchar    *action,
	gchar          *detail
){
	g_free(tooltip->action);
	tooltip->action = g_strdup(action);
	g_free(tooltip->detail);
	tooltip->detail = detail;
}

/* "3 items", "1 item", "Empty" */
static gchar *
count_text(guint count)
{
	if (count == 0)
		return g_strdup("Empty");
	return g_strdup_printf(count == 1 ? "%u item" : "%u items", count);
}

static void
offer_container(
	Pick             *pick,
	LfSession        *session,
	LfActivationMode  mode
){
	LfLootSystem *loot;
	LfContainer *container;
	LfWorldTooltip *tooltip;
	LfItemCollection *items;
	const gchar *name;
	gfloat distance;
	guint count;

	loot = lf_session_get_loot(session);
	if (loot == NULL)
		return;
	container = lf_loot_system_pick(loot, pick->eye, pick->dir, LF_WORLD_TOOLTIP_DISTANCE, &distance);
	if (container == NULL)
		return;
	items = lf_container_get_items(container);
	count = items != NULL ? lf_item_collection_get_count(items) : 0;
	name = lf_container_get_name(container);
	switch (lf_container_get_kind(container)) {
	case LF_CONTAINER_KIND_CORPSE:
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_CORPSE, name != NULL ? name : "Body");
		break;
	case LF_CONTAINER_KIND_DROPPED_LOOT:
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_LOOT, name != NULL ? name : "Dropped items");
		break;
	case LF_CONTAINER_KIND_SHOP_SHELVES:
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_LOOT, name != NULL ? name : "Shelves");
		break;
	case LF_CONTAINER_KIND_HOUSE_CONTAINER:
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_LOOT, name != NULL ? name : "Container");
		break;
	case LF_CONTAINER_KIND_RANDOM_TREASURE:
	default:
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_LOOT, name != NULL ? name : "Treasure");
		break;
	}
	tooltip->load_id = lf_container_get_load_id(container);
	set_texts(tooltip, mode == LF_ACTIVATION_MODE_INFO ? "Examine" : "Search", count_text(count));
	offer(pick, tooltip, distance, LF_LOOT_SYSTEM_REACH);
}

/*
 * person_title:
 * Gaps (G10).  The name of a person nobody named: what the data knows of
 * them, their trade (a shopkeeper, a banker, an innkeeper, a guild member),
 * else their race and gender ("Dark Elf woman"), "Townsperson" when even
 * that is unknown.
 */
static gchar *
person_title(LfNpc *npc)
{
	static const struct {
		LfRace       race;
		const gchar *name;
	} races[] = {
		{ LF_RACE_BRETON, "Breton" }, { LF_RACE_REDGUARD, "Redguard" }, { LF_RACE_NORD, "Nord" },
		{ LF_RACE_DARK_ELF, "Dark Elf" }, { LF_RACE_HIGH_ELF, "High Elf" }, { LF_RACE_WOOD_ELF, "Wood Elf" },
		{ LF_RACE_KHAJIIT, "Khajiit" }, { LF_RACE_ARGONIAN, "Argonian" }
	};
	guint i;

	if (lf_npc_get_kind(npc) == LF_NPC_KIND_GUARD)
		return g_strdup("Guard");
	switch (lf_npc_get_service(npc)) {
	case LF_NPC_SERVICE_MERCHANT:
		return g_strdup("Shopkeeper");
	case LF_NPC_SERVICE_BANK:
		return g_strdup("Banker");
	case LF_NPC_SERVICE_TAVERN:
		return g_strdup("Innkeeper");
	case LF_NPC_SERVICE_GUILD:
		return g_strdup("Guild member");
	default:
		break;
	}
	for (i = 0; i < G_N_ELEMENTS(races); i++)
		if (races[i].race == lf_npc_get_race(npc))
			return g_strdup_printf("%s %s", races[i].name,
			                       lf_npc_get_gender(npc) == LF_MOBILE_GENDER_FEMALE ? "woman" : "man");
	return g_strdup("Townsperson");
}

/*
 * action_title:
 * Gaps (G10).  What an action object is called by what it does (the data
 * has no per-model names): a portal teleports, a trap hurts or casts, a
 * door control locks, an inscription shows text, a lever turns, a gate or
 * a panel slides.
 */
static const gchar *
action_title(LfSceneObject *object)
{
	const LfSceneObjectAction *action;

	action = lf_scene_object_get_action(object);
	if (action == NULL)
		return "Mechanism";
	switch (action->kind) {
	case LF_ACTION_KIND_TELEPORT:
		return "Portal";
	case LF_ACTION_KIND_CAST_SPELL:
	case LF_ACTION_KIND_HURT21:
	case LF_ACTION_KIND_HURT22:
	case LF_ACTION_KIND_HURT23:
	case LF_ACTION_KIND_HURT24:
	case LF_ACTION_KIND_HURT25:
	case LF_ACTION_KIND_POISON:
	case LF_ACTION_KIND_DRAIN_MAGICKA:
		return "Trap";
	case LF_ACTION_KIND_LOCK_DOOR:
	case LF_ACTION_KIND_UNLOCK_DOOR:
	case LF_ACTION_KIND_OPEN_DOOR:
	case LF_ACTION_KIND_CLOSE_DOOR:
		return "Door lever";
	case LF_ACTION_KIND_SHOW_TEXT:
	case LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT:
	case LF_ACTION_KIND_DOOR_TEXT:
	case LF_ACTION_KIND_DIALOGUE:
		return "Inscription";
	case LF_ACTION_KIND_ROTATION:
		return "Lever";
	case LF_ACTION_KIND_POSITIVE_Y:
	case LF_ACTION_KIND_NEGATIVE_Y:
		return "Gate";
	case LF_ACTION_KIND_TRANSLATION:
	case LF_ACTION_KIND_POSITIVE_X:
	case LF_ACTION_KIND_NEGATIVE_X:
	case LF_ACTION_KIND_POSITIVE_Z:
	case LF_ACTION_KIND_NEGATIVE_Z:
		return "Sliding panel";
	default:
		return "Mechanism";
	}
}

static void
offer_person(
	Pick             *pick,
	LfSession        *session,
	LfActivationMode  mode
){
	LfNpcManager *npcs;
	LfNpc *npc;
	LfWorldTooltip *tooltip;
	g_autofree gchar *title = NULL;
	const gchar *name;
	const gchar *action;
	gfloat distance;

	npcs = lf_session_get_npcs(session);
	if (npcs == NULL)
		return;
	npc = lf_npc_manager_pick(npcs, pick->eye, pick->dir, LF_WORLD_TOOLTIP_DISTANCE, &distance);
	if (npc == NULL)
		return;
	name = lf_npc_get_name(npc);
	if (name == NULL || *name == '\0') {
		g_free(title);
		title = person_title(npc);
		name = title;
	}
	tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_PERSON, name);
	tooltip->load_id = lf_npc_get_load_id(npc);
	switch (mode) {
	case LF_ACTIVATION_MODE_STEAL:
		action = "Pickpocket";
		break;
	case LF_ACTIVATION_MODE_INFO:
		action = "Examine";
		break;
	case LF_ACTIVATION_MODE_GRAB:
	case LF_ACTIVATION_MODE_TALK:
	default:
		action = "Talk";
		break;
	}
	set_texts(tooltip, action, lf_npc_get_kind(npc) == LF_NPC_KIND_GUARD ? g_strdup("Guard") : NULL);
	offer(pick, tooltip, distance, LF_NPC_REACH);
}

static void
offer_foe(
	Pick      *pick,
	LfSession *session
){
	LfEntityManager *entities;
	LfEntity *entity;
	LfWorldTooltip *tooltip;
	LfEntityKind kind;
	const gchar *name;
	gfloat distance;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return;
	entity = lf_entity_manager_raycast(entities, pick->eye, pick->dir, LF_WORLD_TOOLTIP_DISTANCE, TRUE,
	                                   &distance);
	if (entity == NULL)
		return;
	kind = lf_entity_get_kind(entity);
	if (kind != LF_ENTITY_KIND_MONSTER && kind != LF_ENTITY_KIND_CLASS)
		return;
	name = lf_entity_get_name(entity);
	tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_ENEMY, name != NULL ? name : "Foe");
	tooltip->load_id = lf_entity_get_load_id(entity);
	set_texts(tooltip, NULL, g_strdup_printf("Level %d", lf_entity_get_level(entity)));
	offer(pick, tooltip, distance, LF_ACTIVATION_DEFAULT_DISTANCE);
}

/* "general-store" -> "General store" */
static gchar *
readable_nick(const gchar *nick)
{
	gchar *text;

	text = g_strdup(nick);
	g_strdelimit(text, "-", ' ');
	if (text[0] != '\0')
		text[0] = g_ascii_toupper(text[0]);
	return text;
}

/* a building door outside: its name and whether it is shut */
static LfWorldTooltip *
building_tooltip(
	LfSession           *session,
	const LfBuildingKey *key,
	LfActivationMode     mode
){
	LfBuildingDirectory *buildings;
	LfWorldTooltip *tooltip;
	const LfBuildingInfo *info;
	const gchar *name;
	gboolean locked;
	gint packed;

	buildings = lf_session_get_buildings(session);
	packed = lf_building_directory_make_key(key->block_x, key->block_y, key->record);
	name = buildings != NULL ? lf_building_directory_get_display_name(buildings, packed) : NULL;
	info = buildings != NULL ? lf_building_directory_lookup(buildings, packed) : NULL;
	if (name != NULL) {
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_BUILDING, name);
	} else if (info != NULL &&
	           lf_enum_to_nick(LF_TYPE_BUILDING_TYPE, (gint)info->building_type) != NULL) {
		g_autofree gchar *text = readable_nick(lf_enum_to_nick(LF_TYPE_BUILDING_TYPE,
		                                                       (gint)info->building_type));

		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_BUILDING, text);
	} else {
		tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_BUILDING, "Building");
	}
	locked = buildings != NULL && info != NULL &&
	         lf_building_directory_is_door_locked(buildings, lf_session_get_hooks(session), packed,
	                                              lf_world_get_clock(lf_session_get_world(session)));
	if (mode == LF_ACTIVATION_MODE_INFO)
		set_texts(tooltip, "Examine", locked ? g_strdup("Closed") : NULL);
	else if (locked)
		set_texts(tooltip, mode == LF_ACTIVATION_MODE_STEAL ? "Pick the lock" : NULL, g_strdup("Closed"));
	else
		set_texts(tooltip, "Enter", NULL);
	return tooltip;
}

static void
offer_activation(
	Pick             *pick,
	LfSession        *session,
	LfActivationMode  mode
){
	LfActivationResult result;
	LfActivation *activation;
	LfActionSystem *actions;
	LfSceneObject *object;
	LfWorldTooltip *tooltip;
	LfWorld *world;
	LfLocation *location;
	const LfBuildingKey *key;
	gboolean inside;
	gboolean locked;
	gfloat reach;
	guint32 tag;

	activation = lf_session_get_activation(session);
	world = lf_session_get_world(session);
	actions = lf_session_get_action_system(session);
	if (activation == NULL || world == NULL)
		return;
	object = lf_activation_probe(activation, pick->eye, pick->dir, &result, &tag);
	if (!result.hit || result.distance > LF_WORLD_TOOLTIP_DISTANCE)
		return;
	inside = lf_world_get_space(world) == LF_SPACE_DUNGEON || lf_world_get_space(world) == LF_SPACE_INTERIOR;
	tooltip = NULL;
	reach = LF_ACTIVATION_DEFAULT_DISTANCE;

	if (object == NULL) {
		if (tag == LF_COLLISION_TAG_LADDER) {
			tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_LADDER, "Ladder");
			set_texts(tooltip, mode == LF_ACTIVATION_MODE_INFO ? "Examine" : "Climb", NULL);
		}
	} else {
		switch (lf_scene_object_get_kind(object)) {
		case LF_SCENE_OBJECT_KIND_DOOR:
			reach = LF_ACTIVATION_DOOR_DISTANCE;
			tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_DOOR, "Door");
			locked = actions != NULL && lf_action_system_get_door_lock(actions, object) > 0 &&
			         !lf_action_system_is_open(actions, object);
			if (mode == LF_ACTIVATION_MODE_INFO)
				set_texts(tooltip, "Examine", locked ? g_strdup("Locked") : NULL);
			else if (locked)
				set_texts(tooltip, mode == LF_ACTIVATION_MODE_STEAL ? "Pick the lock" : "Try",
				          g_strdup("Locked"));
			else
				set_texts(tooltip,
				          actions != NULL && lf_action_system_is_open(actions, object) ? "Close" : "Open",
				          NULL);
			break;
		case LF_SCENE_OBJECT_KIND_ACTION:
			tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_ACTION, action_title(object));
			set_texts(tooltip, mode == LF_ACTIVATION_MODE_INFO ? "Examine" : "Use", NULL);
			break;
		case LF_SCENE_OBJECT_KIND_STATIC_DOOR:
			reach = LF_ACTIVATION_DOOR_DISTANCE;
			key = lf_scene_object_get_building(object);
			location = lf_world_get_location(world);
			if (inside) {
				tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_EXIT, "Exit");
				set_texts(tooltip, mode == LF_ACTIVATION_MODE_INFO ? "Examine" : "Leave", NULL);
			} else if (key != NULL) {
				tooltip = building_tooltip(session, key, mode);
			} else if (location != NULL && lf_location_has_dungeon(location)) {
				tooltip = lf_world_tooltip_new(LF_WORLD_TOOLTIP_KIND_ENTRANCE,
				                               lf_location_get_name(location) != NULL
				                                   ? lf_location_get_name(location) : "Entrance");
				set_texts(tooltip, mode == LF_ACTIVATION_MODE_INFO ? "Examine" : "Enter",
				          g_strdup("Dungeon"));
			}
			break;
		case LF_SCENE_OBJECT_KIND_CONTAINER:
		default:
			break;
		}
		if (tooltip != NULL && tooltip->load_id == 0)
			tooltip->load_id = lf_scene_object_get_load_id(object);
	}
	/* the activation ray is its own wall */
	if (tooltip != NULL) {
		pick->wall = MAX(pick->wall, result.distance);
		offer(pick, tooltip, result.distance, reach);
	}
}

LfWorldTooltip *
lf_world_tooltip_resolve(
	LfSession        *session,
	const gfloat     *eye,
	const gfloat     *direction,
	LfActivationMode  mode
){
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	LfWorld *world;
	Pick pick;
	gfloat dir[3];
	gfloat len;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(eye != NULL && direction != NULL, NULL);

	len = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (!(len > 1e-6f) || !isfinite(len) || !isfinite(eye[0]) || !isfinite(eye[1]) || !isfinite(eye[2]))
		return NULL;
	dir[0] = direction[0] / len;
	dir[1] = direction[1] / len;
	dir[2] = direction[2] / len;

	memset(&pick, 0, sizeof(pick));
	pick.eye = eye;
	pick.dir = dir;
	pick.wall = LF_WORLD_TOOLTIP_DISTANCE;
	world = lf_session_get_world(session);
	collision = world != NULL ? lf_world_get_collision(world) : NULL;
	if (collision != NULL && lf_collision_world_raycast(collision, eye, dir, LF_WORLD_TOOLTIP_DISTANCE, &hit))
		pick.wall = hit.distance;

	/* the activation ray first: a door is its own wall */
	offer_activation(&pick, session, mode);
	offer_container(&pick, session, mode);
	offer_person(&pick, session, mode);
	offer_foe(&pick, session);
	return pick.best;
}
