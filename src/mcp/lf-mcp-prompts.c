/*
 * lf-mcp-prompts.c - the MCP prompts: play my character, explore a dungeon, grind safely
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.2.  Each prompt is one user message: the plan for the
 * agent, ending with where the character stands right now (name, level,
 * health, place), read from the session when the prompt is asked for.
 * The plans name the MCP-only tools ("resource", "events") and the
 * command families of the registry (observe, act, control) rather than
 * every command, so they stay right as commands are added.
 */

#include "librefall.h"
#include "mcp/lf-mcp-private.h"

#include <string.h>

const gchar * const lf_mcp_prompt_names[] = {
	"play-my-character", "explore-dungeon", "grind-safely", NULL
};

/* the rules every plan shares */
#define SAFETY_RULES \
	"Safety rules, always: read librefall://character before and after every fight; below " \
	"half health stop attacking and rest (or drink a potion) somewhere no foe is near; below " \
	"a quarter, flee: walk away from the nearest hostile creature and leave the dungeon if " \
	"you must.  Do not rest with a hostile creature within 20 metres.  Sell or drop junk " \
	"when encumbrance passes 80%% of max_encumbrance.  Save after every quest step, every " \
	"level and before anything risky.  Never attack townspeople, guards or other players' " \
	"characters, never steal: crimes end in prison or death.  Online you are one player on " \
	"a shared realm: follow its rules, no exploits, be polite in chat.\n"

/* the loop every plan shares */
#define PLAY_LOOP \
	"Play in a loop: observe (call the tool \"resource\" with character, location and nearby, " \
	"or read the librefall:// resources), decide one step, act with one command tool, then " \
	"call \"events\" with the last sequence number you saw to learn what happened (deaths, " \
	"loot, quest steps, messages).  Commands that take time (walking, fighting, resting) run " \
	"in the game after they return: poll \"events\" and the resources until they are done.\n"

/* "Name, level 3 Battlemage, 40/52 health, in Daggerfall (exterior)." */
static gchar *
status_line(LfMcpServer *self)
{
	LfSession *session;
	LfPlayer *player;
	LfWorld *world;
	LfLocation *location;
	const gchar *place;
	const gchar *space;
	LfCareer *career;

	session = lf_mcp_server_get_session(self);
	player = lf_session_get_player(session);
	if (player == NULL)
		return g_strdup("The game has no character yet.");
	career = lf_entity_get_career(LF_ENTITY(player));
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	place = location != NULL ? lf_location_get_name(location) : NULL;
	space = world != NULL ? lf_enum_to_nick(LF_TYPE_SPACE, (gint)lf_world_get_space(world)) : NULL;
	return g_strdup_printf("Right now: %s, level %d %s, %d/%d health, %d gold, %s%s%s%s.",
	                       lf_entity_get_name(LF_ENTITY(player)) != NULL ? lf_entity_get_name(LF_ENTITY(player))
	                                                                    : "the character",
	                       lf_entity_get_level(LF_ENTITY(player)),
	                       career != NULL && career->name != NULL ? career->name : "adventurer",
	                       lf_entity_get_health(LF_ENTITY(player)), lf_entity_get_max_health(LF_ENTITY(player)),
	                       lf_entity_get_gold(LF_ENTITY(player)),
	                       place != NULL ? "at " : "in the wilderness", place != NULL ? place : "",
	                       space != NULL ? ", " : "", space != NULL ? space : "");
}

/* an argument, or @fallback when the client gave none */
static const gchar *
argument(
	GHashTable  *arguments,
	const gchar *name,
	const gchar *fallback
){
	const gchar *value;

	value = arguments != NULL ? (const gchar *)g_hash_table_lookup(arguments, name) : NULL;
	return value != NULL && *value != '\0' ? value : fallback;
}

static gchar *
text_play(
	LfMcpServer *self,
	GHashTable  *arguments
){
	g_autofree gchar *status = NULL;

	status = status_line(self);
	return g_strdup_printf(
		"You are playing my character in librefall (Daggerfall) for me.  Goal: %s.  Style: %s.\n"
		PLAY_LOOP
		"Between fights follow the active quest: read librefall://quests; the journal says "
		"where to go and whom to see.  Talk to people for directions, buy what the character "
		"needs (potions, repairs), and keep the main quest's deadlines in mind.  When nothing "
		"is pending, explore the nearest dungeon at the character's level.\n"
		SAFETY_RULES
		"Report back in a few lines every time something important happens: a level, a quest "
		"step, a rare item, a near death.\n%s",
		argument(arguments, "goal", "advance the character: quests first, then experience and gear"),
		argument(arguments, "style", "careful, like a human player who wants to keep this character"),
		status);
}

static gchar *
text_explore(
	LfMcpServer *self,
	GHashTable  *arguments
){
	g_autofree gchar *status = NULL;

	status = status_line(self);
	return g_strdup_printf(
		"Explore a dungeon with my character: %s.\n"
		PLAY_LOOP
		"Plan: get there (travel or walk), go in, then sweep it room by room: fight what is "
		"hostile one foe at a time, loot bodies and treasure (librefall://nearby lists them), "
		"open doors, take stairs and lifts.  Keep a mental map of the way back (the automap "
		"commands help); when the quest target or the deepest room is reached, or after %s "
		"minutes, walk out the way you came and sell the loot in town.\n"
		SAFETY_RULES
		"Leave at once, however close the goal, when health stays under half after resting "
		"twice or the potions are gone.\n%s",
		argument(arguments, "dungeon", "the quest's dungeon if the journal names one, else the nearest"),
		argument(arguments, "minutes", "30"),
		status);
}

static gchar *
text_grind(
	LfMcpServer *self,
	GHashTable  *arguments
){
	g_autofree gchar *status = NULL;

	status = status_line(self);
	return g_strdup_printf(
		"Grind experience and gold with my character, safely, for %s minutes of play while I "
		"am away.\n"
		PLAY_LOOP
		"Plan: stay where the foes are a little weaker than the character (outside a town at "
		"night, or the first rooms of a known dungeon).  Fight only foes at or below the "
		"character's level, one at a time; loot every body; rest to full between fights.  "
		"Retreat earlier than usual: stop fighting below %s%% health.  The game's own "
		"autoplay behaviours may do the walking and fighting: start one, then watch "
		"\"events\" and stop it the moment the rules below are at risk.\n"
		SAFETY_RULES
		"When the time is up: go to town, sell the loot, repair, save, and write me a short "
		"report (levels, gold, items, close calls).\n%s",
		argument(arguments, "minutes", "60"),
		argument(arguments, "min_health_percent", "60"),
		status);
}

static McpPromptResult *
on_prompt(
	McpServer   *server,
	const gchar *name,
	GHashTable  *arguments,
	gpointer     user_data
){
	LfMcpServer *self;
	g_autoptr(McpPromptMessage) message = NULL;
	g_autofree gchar *text = NULL;
	McpPromptResult *result;

	(void)server;
	self = LF_MCP_SERVER(user_data);
	if (g_str_equal(name, "explore-dungeon"))
		text = text_explore(self, arguments);
	else if (g_str_equal(name, "grind-safely"))
		text = text_grind(self, arguments);
	else
		text = text_play(self, arguments);
	result = mcp_prompt_result_new(name);
	message = mcp_prompt_message_new(MCP_ROLE_USER);
	mcp_prompt_message_add_text(message, text);
	mcp_prompt_result_add_message(result, message);
	return result;
}

void
lf_mcp_prompts_register(
	LfMcpServer *self,
	McpServer   *server
){
	g_autoptr(McpPrompt) play = NULL;
	g_autoptr(McpPrompt) explore = NULL;
	g_autoptr(McpPrompt) grind = NULL;

	play = mcp_prompt_new("play-my-character", "Play the character in this game for me: quests, "
	                      "fights, shopping, saving, with the safety rules");
	mcp_prompt_set_title(play, "Play my character");
	mcp_prompt_add_argument_full(play, "goal", "What to work towards (default: quests, then experience)",
	                             FALSE);
	mcp_prompt_add_argument_full(play, "style", "How to play (default: careful)", FALSE);
	mcp_server_add_prompt(server, play, on_prompt, self, NULL);

	explore = mcp_prompt_new("explore-dungeon", "Take the character through a dungeon: travel, "
	                         "sweep it room by room, loot, get out alive, sell");
	mcp_prompt_set_title(explore, "Explore a dungeon");
	mcp_prompt_add_argument_full(explore, "dungeon", "Which dungeon (default: the quest's, or the nearest)",
	                             FALSE);
	mcp_prompt_add_argument_full(explore, "minutes", "Play minutes before heading out (default 30)", FALSE);
	mcp_server_add_prompt(server, explore, on_prompt, self, NULL);

	grind = mcp_prompt_new("grind-safely", "Gain experience and gold while the player is away, "
	                       "never risking the character");
	mcp_prompt_set_title(grind, "Grind safely");
	mcp_prompt_add_argument_full(grind, "minutes", "How long to play (default 60)", FALSE);
	mcp_prompt_add_argument_full(grind, "min_health_percent", "Stop fighting below this health (default 60)",
	                             FALSE);
	mcp_server_add_prompt(server, grind, on_prompt, self, NULL);
}
