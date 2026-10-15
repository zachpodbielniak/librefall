/*
 * lf-new-game.c - start a new game (Daggerfall Unity's StartNewCharacter)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Portions ported from Daggerfall Unity (Copyright (c) Daggerfall
 * Workshop, MIT License): StartGameBehaviour.StartNewCharacter's start
 * rule.  See docs/licenses.org.
 *
 * M2 contract (U2.0): the options record and the start rule are
 * complete; resolving the start and starting the game are stubs that
 * U2.6 implements.
 */

#include "librefall.h"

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
	g_free(options);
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

/* stub: U2.6 */
gboolean
lf_new_game_resolve_start(
	LfMapsFile              *maps,
	const LfNewGameOptions  *options,
	gint                    *out_map_x,
	gint                    *out_map_y,
	LfLocation             **out_location,
	GError                 **error
){
	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), FALSE);
	g_return_val_if_fail(options != NULL, FALSE);

	if (out_map_x != NULL)
		*out_map_x = options->cell_x;
	if (out_map_y != NULL)
		*out_map_y = options->cell_y;
	if (out_location != NULL)
		*out_location = NULL;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.6)", G_STRFUNC);
	return FALSE;
}

/* stub: U2.6 */
gboolean
lf_new_game_start(
	LfSession               *session,
	const LfNewGameOptions  *options,
	GError                 **error
){
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(options != NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "%s is not implemented yet (M2 unit U2.6)", G_STRFUNC);
	return FALSE;
}
