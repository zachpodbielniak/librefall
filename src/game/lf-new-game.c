/*
 * lf-new-game.c - start a new game (Daggerfall Unity's StartNewCharacter)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Portions ported from Daggerfall Unity (Copyright (c) Daggerfall
 * Workshop, MIT License): StartGameBehaviour.StartNewCharacter (start
 * time, start cell, the start-in-dungeon rule, the quests a new
 * character starts).  See docs/licenses.org.
 *
 * What M2 keeps of StartNewCharacter: the classic start time, a
 * quick-start character record (entities in M3, character creation in
 * M4), the start cell or named location, the dungeon-or-exterior rule
 * and the quest names (queued on the session until the quest machine
 * of M7).  Equipment, spells, banking, region data and weather follow
 * with their systems.
 */

#include "librefall.h"

/* the quests StartNewCharacter starts: the tutorial and the main quest */
#define LF_NEW_GAME_TUTORIAL_QUEST "_TUTOR__"
#define LF_NEW_GAME_MAIN_QUEST     "_BRISIEN"

G_DEFINE_BOXED_TYPE(LfNewGameOptions, lf_new_game_options,
                    lf_new_game_options_copy, lf_new_game_options_free)

LfNewGameOptions *
lf_new_game_options_new(void)
{
	LfNewGameOptions *options;

	options = g_new0(LfNewGameOptions, 1);
	options->cell_x = LF_NEW_GAME_DEFAULT_CELL_X;
	options->cell_y = LF_NEW_GAME_DEFAULT_CELL_Y;
	options->in_dungeon = TRUE;
	options->quick_character = TRUE;
	options->quick_class = g_strdup("Spellsword");
	options->tutorial = TRUE;
	return options;
}

/*
 * lf_new_game_options_new_from_config:
 * Reads the start.* keys and world.start-region (the region also
 * disambiguates start.location, as for the viewer's --location).
 */
LfNewGameOptions *
lf_new_game_options_new_from_config(LfConfig *config)
{
	LfNewGameOptions *options;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	options = g_new0(LfNewGameOptions, 1);
	g_object_get(config,
	             "start-cell-x", &options->cell_x,
	             "start-cell-y", &options->cell_y,
	             "start-in-dungeon", &options->in_dungeon,
	             "start-location", &options->location,
	             "world-start-region", &options->region,
	             "start-quick-character", &options->quick_character,
	             "start-quick-class", &options->quick_class,
	             "start-tutorial", &options->tutorial,
	             NULL);
	return options;
}

LfNewGameOptions *
lf_new_game_options_copy(const LfNewGameOptions *options)
{
	LfNewGameOptions *copy;

	g_return_val_if_fail(options != NULL, NULL);

	copy = g_new(LfNewGameOptions, 1);
	*copy = *options;
	copy->location = g_strdup(options->location);
	copy->region = g_strdup(options->region);
	copy->quick_class = g_strdup(options->quick_class);
	copy->character_name = g_strdup(options->character_name);
	copy->character = options->character != NULL
	                  ? lf_character_document_ref(options->character) : NULL;
	return copy;
}

void
lf_new_game_options_free(LfNewGameOptions *options)
{
	if (options == NULL)
		return;
	g_free(options->location);
	g_free(options->region);
	g_free(options->quick_class);
	g_free(options->character_name);
	g_clear_pointer(&options->character, lf_character_document_unref);
	g_free(options);
}

void
lf_new_game_options_set_character(
	LfNewGameOptions    *options,
	LfCharacterDocument *character
){
	g_return_if_fail(options != NULL);

	if (character != NULL)
		lf_character_document_ref(character);
	g_clear_pointer(&options->character, lf_character_document_unref);
	options->character = character;
}

/*
 * emit_character_created:
 * M4: the character-created hook, once the player entity of a created
 * character exists and before the start transition.
 */
static void
emit_character_created(
	LfSession                 *session,
	const LfCharacterDocument *character,
	LfPlayer                  *player
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *hooks;

	hooks = lf_session_get_hooks(session);
	if (lf_hook_bus_get_handler_count(hooks, LF_HOOK_CHARACTER_CREATED) == 0)
		return;
	event = lf_hook_event_new(LF_HOOK_CHARACTER_CREATED);
	lf_hook_event_set_string(event, "name", lf_entity_get_name(LF_ENTITY(player)));
	lf_hook_event_set_string(event, "race", lf_enum_to_nick(LF_TYPE_RACE, (gint)character->race));
	lf_hook_event_set_string(event, "gender",
	                         lf_enum_to_nick(LF_TYPE_MOBILE_GENDER, (gint)character->gender));
	if (character->career != NULL && character->career->name != NULL)
		lf_hook_event_set_string(event, "class", character->career->name);
	lf_hook_event_set_int(event, "class-index", character->class_index);
	lf_hook_event_set_boolean(event, "custom-class", character->is_custom);
	lf_hook_event_set_string(event, "reflexes",
	                         lf_enum_to_nick(LF_TYPE_REFLEXES, (gint)character->reflexes));
	lf_hook_event_set_object(event, "player", G_OBJECT(player));
	/* M11 (U11.4): the path page's choices (LfMastery applies them) */
	lf_hook_event_set_string(event, "leveling",
	                         lf_enum_to_nick(LF_TYPE_LEVELING_MODE, (gint)character->leveling));
	lf_hook_event_set_string(event, "specialisation",
	                         lf_enum_to_nick(LF_TYPE_SPECIALISATION, (gint)character->specialisation));
	/* U7.3 (m7-parity): the biography's backstory for the history window */
	if (character->backstory != NULL && character->backstory[0] != NULL) {
		g_autofree gchar *backstory = NULL;

		backstory = g_strjoinv("\n", character->backstory);
		lf_hook_event_set_string(event, "backstory", backstory);
	}
	lf_hook_bus_emit(hooks, event);
}

/*
 * lf_new_game_get_start_space:
 * StartNewCharacter: `hasLocation && startInDungeon && location.HasDungeon`
 * starts in the dungeon, anything else outside.
 */
LfSpace
lf_new_game_get_start_space(
	LfLocation *location,
	gboolean    in_dungeon
){
	if (location != NULL && in_dungeon && lf_location_has_dungeon(location))
		return LF_SPACE_DUNGEON;
	return LF_SPACE_EXTERIOR;
}

/*
 * lf_new_game_resolve_start:
 * A named location wins (StartNewCharacter itself only knows the cell;
 * start.location is librefall's convenience).  Without a name the cell
 * is clamped to the map and its location looked up like
 * ContentReader.HasLocation: no location there is fine (the game then
 * starts on open ground), a malformed region is an error.
 */
gboolean
lf_new_game_resolve_start(
	LfMapsFile              *maps,
	const LfNewGameOptions  *options,
	gint                    *out_map_x,
	gint                    *out_map_y,
	LfLocation             **out_location,
	GError                 **error
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) local = NULL;
	const LfLocationSummary *summary;
	guint region;
	guint index;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), FALSE);
	g_return_val_if_fail(options != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (options->location != NULL && options->location[0] != '\0') {
		/* --- by name: the location's own map pixel --- */
		if (!lf_maps_file_find_location(maps, options->region, options->location,
		                                &region, &index, error))
			return FALSE;
		location = lf_maps_file_get_location(maps, region, index, error);
		if (location == NULL)
			return FALSE;
		summary = lf_location_get_summary(location);
		x = summary->map_pixel_x;
		y = summary->map_pixel_y;
	} else {
		/* --- by cell: whatever stands there, if anything --- */
		x = CLAMP(options->cell_x, 0, LF_MAP_PIXEL_WIDTH - 1);
		y = CLAMP(options->cell_y, 0, LF_MAP_PIXEL_HEIGHT - 1);
		if (lf_maps_file_find_location_at_map_pixel(maps, x, y, &region, &index, &local)) {
			location = lf_maps_file_get_location(maps, region, index, error);
			if (location == NULL)
				return FALSE;
		} else if (!g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			g_propagate_error(error, (GError *)g_steal_pointer(&local));
			return FALSE;
		}
	}

	if (out_map_x != NULL)
		*out_map_x = x;
	if (out_map_y != NULL)
		*out_map_y = y;
	if (out_location != NULL)
		*out_location = (LfLocation *)g_steal_pointer(&location);
	return TRUE;
}

/*
 * emit_new_game:
 * The new-game hook; fields as documented in lf-new-game.h and
 * docs/hooks/reference.org.
 */
static void
emit_new_game(
	LfSession              *session,
	const LfNewGameOptions *options,
	LfLocation             *location,
	gint                    map_x,
	gint                    map_y,
	LfSpace                 space
){
	g_autoptr(LfHookEvent) event = NULL;
	LfHookBus *hooks;
	const gchar *nick;

	hooks = lf_session_get_hooks(session);
	if (lf_hook_bus_get_handler_count(hooks, LF_HOOK_NEW_GAME) == 0)
		return;

	event = lf_hook_event_new(LF_HOOK_NEW_GAME);
	lf_hook_event_set_int(event, "map-x", map_x);
	lf_hook_event_set_int(event, "map-y", map_y);
	nick = lf_enum_to_nick(LF_TYPE_SPACE, (gint)space);
	if (nick != NULL)
		lf_hook_event_set_string(event, "space", nick);
	if (location != NULL) {
		lf_hook_event_set_string(event, "location-name", lf_location_get_name(location));
		lf_hook_event_set_string(event, "region-name", lf_location_get_region_name(location));
	}
	lf_hook_event_set_string(event, "character-name", lf_session_get_player_name(session));
	lf_hook_event_set_string(event, "character-class", lf_session_get_player_class(session));
	/* M4: a quick-start character whenever no created character was given */
	lf_hook_event_set_boolean(event, "quick-character", options->character == NULL);
	lf_hook_event_set_boolean(event, "tutorial", options->tutorial);
	lf_hook_bus_emit(hooks, event);
}

/*
 * lf_new_game_start:
 * StartNewCharacter, in its order, with one change: the start is
 * resolved before anything is touched, so an unknown start.location
 * fails without side effects.  When the world transition fails the
 * clock and the character record are restored (LfWorld itself
 * guarantees a failed transition leaves the space unchanged); the
 * action system, input and quest queue were already reset, which is
 * harmless for the old space.
 */
gboolean
lf_new_game_start(
	LfSession               *session,
	const LfNewGameOptions  *options,
	GError                 **error
){
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *old_name = NULL;
	g_autofree gchar *old_class = NULL;
	g_autoptr(LfPlayer) old_player = NULL;
	LfWorld *world;
	LfWorldTime *clock;
	LfArrivalPoint arrival;
	const gchar *name;
	const gchar *class_name;
	LfSpace space;
	LfSpace reached;
	guint64 old_time;
	gboolean ok;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(options != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	world = lf_session_get_world(session);
	clock = lf_session_get_world_time(session);

	/* --- 1. where: the cell or named location, and the start rule --- */
	if (!lf_new_game_resolve_start(lf_world_get_maps(world), options,
	                               &map_x, &map_y, &location, error))
		return FALSE;
	space = lf_new_game_get_start_space(location, options->in_dungeon);

	/* --- 2. NewCharacterCleanup: nothing of the old game survives --- */
	lf_session_set_player_input(session, NULL);
	lf_session_clear_pending_quests(session);
	lf_action_system_reset(lf_session_get_action_system(session));
	{
		g_autoptr(GVariant) none = NULL;
		g_autofree gchar *key = NULL;
		g_autoptr(GError) local = NULL;

		/* the old game's remembered doors and actions are forgotten too */
		none = g_variant_ref_sink(g_variant_new("a{sv}", NULL));
		key = lf_world_get_space_key(world);
		if (!lf_action_system_restore_state(lf_session_get_action_system(session), none, key,
		                                    &local))
			g_debug("new game: action records not cleared: %s", local->message);
	}
	if (lf_session_get_entities(session) != NULL)
		lf_entity_manager_clear(lf_session_get_entities(session));
	if (lf_session_get_loot(session) != NULL)
		lf_loot_system_clear(lf_session_get_loot(session));

	/* --- 3. the classic start time, 13:30 4 Morning Star 3E 405 --- */
	old_time = lf_world_time_to_seconds(clock);
	lf_world_time_set_classic_start(clock);
	lf_world_time_poll_changes(clock);

	/* --- 4. the character: created (M4) or quick start --- */
	old_name = g_strdup(lf_session_get_player_name(session));
	old_class = g_strdup(lf_session_get_player_class(session));
	old_player = lf_session_get_player(session) != NULL
	             ? (LfPlayer *)g_object_ref(lf_session_get_player(session)) : NULL;
	if (options->character != NULL) {
		g_autoptr(LfPlayer) created = NULL;
		LfCareer *career;

		created = lf_character_document_create_player(options->character, session, error);
		if (created == NULL) {
			lf_world_time_from_seconds(clock, old_time);
			lf_world_time_poll_changes(clock);
			return FALSE;
		}
		lf_session_set_player(session, created);
		/* M5: the class's starting spells (a custom class: -1) */
		if (lf_session_get_magic(session) != NULL)
			lf_magic_assign_starting_spells(lf_session_get_magic(session), LF_ENTITY(created),
			                                options->character->is_custom
			                                ? -1 : options->character->class_index);
		career = lf_entity_get_career(LF_ENTITY(created));
		name = lf_entity_get_name(LF_ENTITY(created));
		class_name = career != NULL && career->name != NULL ? career->name : "";
		lf_session_set_player_character(session, name, class_name);
		name = lf_session_get_player_name(session);
		class_name = lf_session_get_player_class(session);
		emit_character_created(session, options->character, created);
	} else {
		name = options->character_name != NULL && options->character_name[0] != '\0'
		       ? options->character_name : LF_NEW_GAME_QUICK_NAME;
		class_name = options->quick_class != NULL && options->quick_class[0] != '\0'
		             ? options->quick_class : "Spellsword";
		lf_session_set_player_character(session, name, class_name);

		/* M3: the player entity, a quick-start character of the class
		 * (CLASS*.CFG; without the files a plain entity) */
		if (lf_session_get_random(session) != NULL) {
			g_autoptr(LfPlayer) player = NULL;
			GPtrArray *classes;
			LfCareer *career;
			gint class_index;

			classes = lf_session_get_classes(session);
			class_index = lf_class_file_find_class(classes, class_name);
			career = class_index >= 0 ? (LfCareer *)g_ptr_array_index(classes, class_index) : NULL;
			if (career == NULL && classes != NULL)
				g_debug("new game: class '%s' is not in CLASS*.CFG", class_name);
			player = lf_player_new_quick(name, career, lf_session_get_item_templates(session),
			                             lf_session_get_random(session));
			lf_session_set_player(session, player);
			/* M5: the quick-start class's starting spells */
			if (lf_session_get_magic(session) != NULL && class_index >= 0)
				lf_magic_assign_starting_spells(lf_session_get_magic(session),
				                                LF_ENTITY(player), class_index);
		}
	}

	/* --- 5. the world: dungeon start marker, or the exterior origin --- */
	if (space == LF_SPACE_DUNGEON)
		ok = lf_world_enter_dungeon(world, location, FALSE, error);
	else
		ok = lf_world_teleport_map_pixel(world, map_x, map_y, LF_ARRIVAL_ORIGIN, error);
	if (!ok) {
		lf_world_time_from_seconds(clock, old_time);
		lf_world_time_poll_changes(clock);
		lf_session_set_player_character(session, old_name, old_class);
		if (old_player != NULL)
			lf_session_set_player(session, old_player);
		return FALSE;
	}

	/* --- 6. the player at the arrival point, facing its heading --- */
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(session, arrival.position);
		lf_session_set_player_look(session, arrival.yaw, 0.0f);
	}

	/* --- 7. the quests StartNewCharacter starts (run from M7) --- */
	if (options->tutorial)
		lf_session_add_pending_quest(session, LF_NEW_GAME_TUTORIAL_QUEST);
	lf_session_add_pending_quest(session, LF_NEW_GAME_MAIN_QUEST);

	/* --- 8. tell everyone --- */
	reached = lf_world_get_space(world);
	if (reached == LF_SPACE_NONE)
		reached = space;
	g_debug("new game: %s at map pixel %d,%d (%s) as %s the %s",
	        lf_enum_to_nick(LF_TYPE_SPACE, (gint)reached), map_x, map_y,
	        location != NULL ? lf_location_get_name(location) : "no location",
	        name, class_name);
	emit_new_game(session, options, location, map_x, map_y, reached);
	return TRUE;
}
