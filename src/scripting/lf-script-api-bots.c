/*
 * lf-script-api-bots.c - lf.bots.*: bot brains and companions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M17 unit U17.2), bound as the
 * nested table lf.bots and the flat names lf_bots_*.  It drives the
 * session's #LfBots (src/bots/lf-bots.h):
 *
 *   spawn(role[, difficulty[, personality[, name]]]) -> id
 *                                       a companion (bots.companions)
 *   attach_player([role]) -> id         a brain on the player (bots.enabled)
 *   remove(id) -> bool, clear()         dismiss one, all
 *   list() -> "1,2", count() -> int
 *   role(id[, role]) -> nick            read or change
 *   difficulty(id[, difficulty]) -> nick
 *   personality(id[, "aggressive,chatty"]) -> flags
 *   loot_rule(id[, rule]) -> nick
 *   command(id, command) -> bool        id 0: every bot
 *   behaviour(id) -> nick, target(id) -> load id | nil
 *   entity(id) -> load id, name(id) -> string
 *   kills(id), heals(id), taunts(id), looted(id), lines(id) -> int
 *   say(id, reason) -> bool             a line for a #LfBotChatReason nick
 *   update_us() -> int, thinks() -> int the last frame's cost
 *
 * Roles, difficulties, commands and loot rules are the enums' nicks
 * (docs/bots/bots.org); personality is a comma separated flag list.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

#define BOTS_HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, \
	                   GValue *return_value, gpointer user_data, GError **error)

/* the session's bots */
static LfBots *
require_bots(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	return session != NULL ? lf_bots_attach(session) : NULL;
}

/* the bot of argument @index (an id) */
static LfBot *
require_bot(
	LfBots        *bots,
	const gchar   *name,
	const GValue  *args,
	guint          index,
	GError       **error
){
	gdouble id;
	LfBot *bot;

	if (!lf_script_require_number(name, args, index, &id, error))
		return NULL;
	bot = id >= 1.0 && id <= (gdouble)G_MAXUINT ? lf_bots_find(bots, (guint)id) : NULL;
	if (bot == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no bot %g", name, id);
	return bot;
}

/* the argument is present and not nil */
static gboolean
has_arg(
	const GValue *args,
	guint         n_args,
	guint         index
){
	return index < n_args && G_IS_VALUE(&args[index]) &&
	       !(G_VALUE_HOLDS_POINTER(&args[index]) && g_value_get_pointer(&args[index]) == NULL);
}

/* "aggressive,chatty" -> flags; unknown words are refused */
static gboolean
parse_personality(
	const gchar       *name,
	const gchar       *text,
	LfBotPersonality  *out,
	GError           **error
){
	g_auto(GStrv) words = NULL;
	GFlagsClass *klass;
	guint i;

	*out = LF_BOT_PERSONALITY_NONE;
	words = g_strsplit_set(text, ", ", -1);
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_BOT_PERSONALITY);
	for (i = 0; words[i] != NULL; i++) {
		GFlagsValue *value;

		if (*words[i] == '\0')
			continue;
		value = g_flags_get_value_by_nick(klass, words[i]);
		if (value == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown personality \"%s\"", name,
			            words[i]);
			g_type_class_unref(klass);
			return FALSE;
		}
		*out |= (LfBotPersonality)value->value;
	}
	g_type_class_unref(klass);
	return TRUE;
}

/* flags -> "aggressive,chatty" ("" for none) */
static gchar *
personality_text(LfBotPersonality personality)
{
	GFlagsClass *klass;
	GString *text;
	guint i;

	text = g_string_new(NULL);
	klass = (GFlagsClass *)g_type_class_ref(LF_TYPE_BOT_PERSONALITY);
	for (i = 0; i < klass->n_values; i++) {
		if (klass->values[i].value == 0 || (personality & (guint)klass->values[i].value) == 0)
			continue;
		if (text->len > 0)
			g_string_append_c(text, ',');
		g_string_append(text, klass->values[i].value_nick);
	}
	g_type_class_unref(klass);
	return g_string_free(text, FALSE);
}

BOTS_HOST(host_bots_spawn)
{
	const gchar *name;
	const gchar *flags;
	LfBotPersonality personality;
	LfBots *bots;
	LfBot *bot;
	gint role;
	gint difficulty;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.spawn", n_args, 1, 4, error);
	if (bots == NULL ||
	    !lf_script_optional_nick("lf.bots.spawn", LF_TYPE_BOT_ROLE, args, n_args, 0, LF_BOT_ROLE_DAMAGE, &role, error) ||
	    !lf_script_optional_nick("lf.bots.spawn", LF_TYPE_BOT_DIFFICULTY, args, n_args, 1, LF_BOT_DIFFICULTY_NORMAL,
	                             &difficulty, error))
		return FALSE;
	personality = LF_BOT_PERSONALITY_NONE;
	if (has_arg(args, n_args, 2)) {
		flags = lf_script_require_string("lf.bots.spawn", args, 2, error);
		if (flags == NULL || !parse_personality("lf.bots.spawn", flags, &personality, error))
			return FALSE;
	}
	name = NULL;
	if (has_arg(args, n_args, 3) && (name = lf_script_require_string("lf.bots.spawn", args, 3, error)) == NULL)
		return FALSE;
	bot = lf_bots_recruit(bots, (LfBotRole)role, (LfBotDifficulty)difficulty, personality, -1, name, error);
	if (bot == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_bot_get_id(bot));
	return TRUE;
}

BOTS_HOST(host_bots_attach_player)
{
	LfBots *bots;
	LfBot *bot;
	gint role;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.attach_player", n_args, 0, 1, error);
	if (bots == NULL ||
	    !lf_script_optional_nick("lf.bots.attach_player", LF_TYPE_BOT_ROLE, args, n_args, 0, LF_BOT_ROLE_DAMAGE,
	                             &role, error))
		return FALSE;
	bot = lf_bots_attach_player(bots, (LfBotRole)role, error);
	if (bot == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_bot_get_id(bot));
	return TRUE;
}

BOTS_HOST(host_bots_remove)
{
	gdouble id;
	LfBots *bots;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.remove", n_args, 1, 1, error);
	if (bots == NULL || !lf_script_require_number("lf.bots.remove", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, id >= 1.0 && id <= (gdouble)G_MAXUINT &&
	                                       lf_bots_remove(bots, (guint)id));
	return TRUE;
}

BOTS_HOST(host_bots_clear)
{
	LfBots *bots;

	(void)scripting;
	(void)args;
	bots = require_bots(user_data, "lf.bots.clear", n_args, 0, 0, error);
	if (bots == NULL)
		return FALSE;
	lf_bots_clear(bots);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BOTS_HOST(host_bots_list)
{
	GString *text;
	LfBots *bots;
	guint i;

	(void)scripting;
	(void)args;
	bots = require_bots(user_data, "lf.bots.list", n_args, 0, 0, error);
	if (bots == NULL)
		return FALSE;
	text = g_string_new(NULL);
	for (i = 0; i < lf_bots_get_count(bots); i++)
		g_string_append_printf(text, "%s%u", i > 0 ? "," : "", lf_bot_get_id(lf_bots_get_bot(bots, i)));
	lf_script_return_string(return_value, text->str);
	g_string_free(text, TRUE);
	return TRUE;
}

BOTS_HOST(host_bots_count)
{
	LfBots *bots;

	(void)scripting;
	(void)args;
	bots = require_bots(user_data, "lf.bots.count", n_args, 0, 0, error);
	if (bots == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_bots_get_count(bots));
	return TRUE;
}

BOTS_HOST(host_bots_role)
{
	LfBots *bots;
	LfBot *bot;
	gint role;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.role", n_args, 1, 2, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.role", args, 0, error)) == NULL)
		return FALSE;
	if (has_arg(args, n_args, 1)) {
		if (!lf_script_optional_nick("lf.bots.role", LF_TYPE_BOT_ROLE, args, n_args, 1, LF_BOT_ROLE_DAMAGE,
		                             &role, error))
			return FALSE;
		lf_bot_set_role(bot, (LfBotRole)role);
	}
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_BOT_ROLE, (gint)lf_bot_get_role(bot)));
	return TRUE;
}

BOTS_HOST(host_bots_difficulty)
{
	LfBots *bots;
	LfBot *bot;
	gint difficulty;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.difficulty", n_args, 1, 2, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.difficulty", args, 0, error)) == NULL)
		return FALSE;
	if (has_arg(args, n_args, 1)) {
		if (!lf_script_optional_nick("lf.bots.difficulty", LF_TYPE_BOT_DIFFICULTY, args, n_args, 1,
		                             LF_BOT_DIFFICULTY_NORMAL, &difficulty, error))
			return FALSE;
		lf_bot_set_difficulty(bot, (LfBotDifficulty)difficulty);
	}
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_BOT_DIFFICULTY, (gint)lf_bot_get_difficulty(bot)));
	return TRUE;
}

BOTS_HOST(host_bots_personality)
{
	g_autofree gchar *text = NULL;
	const gchar *flags;
	LfBotPersonality personality;
	LfBots *bots;
	LfBot *bot;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.personality", n_args, 1, 2, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.personality", args, 0, error)) == NULL)
		return FALSE;
	if (has_arg(args, n_args, 1)) {
		flags = lf_script_require_string("lf.bots.personality", args, 1, error);
		if (flags == NULL || !parse_personality("lf.bots.personality", flags, &personality, error))
			return FALSE;
		lf_bot_set_personality(bot, personality);
	}
	text = personality_text(lf_bot_get_personality(bot));
	lf_script_return_string(return_value, text);
	return TRUE;
}

BOTS_HOST(host_bots_loot_rule)
{
	LfBots *bots;
	LfBot *bot;
	gint rule;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.loot_rule", n_args, 1, 2, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.loot_rule", args, 0, error)) == NULL)
		return FALSE;
	if (has_arg(args, n_args, 1)) {
		if (!lf_script_optional_nick("lf.bots.loot_rule", LF_TYPE_BOT_LOOT_RULE, args, n_args, 1,
		                             LF_BOT_LOOT_RULE_VALUABLES, &rule, error))
			return FALSE;
		lf_bot_set_loot_rule(bot, (LfBotLootRule)rule);
	}
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_BOT_LOOT_RULE, (gint)lf_bot_get_loot_rule(bot)));
	return TRUE;
}

BOTS_HOST(host_bots_command)
{
	LfBots *bots;
	gdouble id;
	gint command;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.command", n_args, 2, 2, error);
	if (bots == NULL || !lf_script_require_number("lf.bots.command", args, 0, &id, error) ||
	    !lf_script_optional_nick("lf.bots.command", LF_TYPE_BOT_COMMAND, args, n_args, 1, LF_BOT_COMMAND_FOLLOW,
	                             &command, error))
		return FALSE;
	if (id == 0.0) {
		lf_script_return_boolean(return_value, lf_bots_command_all(bots, (LfBotCommand)command) > 0);
		return TRUE;
	}
	if (id < 1.0 || id > (gdouble)G_MAXUINT || lf_bots_find(bots, (guint)id) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.bots.command: no bot %g", id);
		return FALSE;
	}
	lf_bot_set_command(lf_bots_find(bots, (guint)id), (LfBotCommand)command);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

BOTS_HOST(host_bots_behaviour)
{
	LfBots *bots;
	LfBot *bot;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.behaviour", n_args, 1, 1, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.behaviour", args, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value,
	                        lf_enum_to_nick(LF_TYPE_BOT_BEHAVIOUR, (gint)lf_bot_get_behaviour(bot)));
	return TRUE;
}

BOTS_HOST(host_bots_target)
{
	LfBots *bots;
	LfBot *bot;
	LfEntity *target;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.target", n_args, 1, 1, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.target", args, 0, error)) == NULL)
		return FALSE;
	target = lf_bot_get_target(bot);
	if (target != NULL)
		lf_script_return_load_id(return_value, lf_entity_get_load_id(target));
	return TRUE;
}

BOTS_HOST(host_bots_entity)
{
	LfBots *bots;
	LfBot *bot;
	LfEntity *body;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.entity", n_args, 1, 1, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.entity", args, 0, error)) == NULL)
		return FALSE;
	body = lf_actor_get_entity(lf_bot_get_actor(bot));
	if (body != NULL)
		lf_script_return_load_id(return_value, lf_entity_get_load_id(body));
	return TRUE;
}

BOTS_HOST(host_bots_name)
{
	LfBots *bots;
	LfBot *bot;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.name", n_args, 1, 1, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.name", args, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_actor_get_name(lf_bot_get_actor(bot)));
	return TRUE;
}

/* the counters share one shape */
typedef guint (*BotCounter)(LfBot *bot);

static gboolean
return_counter(
	gpointer      user_data,
	const gchar  *name,
	BotCounter    counter,
	guint         n_args,
	const GValue *args,
	GValue       *return_value,
	GError      **error
){
	LfBots *bots;
	LfBot *bot;

	bots = require_bots(user_data, name, n_args, 1, 1, error);
	if (bots == NULL || (bot = require_bot(bots, name, args, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)counter(bot));
	return TRUE;
}

BOTS_HOST(host_bots_kills)
{
	(void)scripting;
	return return_counter(user_data, "lf.bots.kills", lf_bot_get_kills, n_args, args, return_value, error);
}

BOTS_HOST(host_bots_heals)
{
	(void)scripting;
	return return_counter(user_data, "lf.bots.heals", lf_bot_get_heals, n_args, args, return_value, error);
}

BOTS_HOST(host_bots_taunts)
{
	(void)scripting;
	return return_counter(user_data, "lf.bots.taunts", lf_bot_get_taunts, n_args, args, return_value, error);
}

BOTS_HOST(host_bots_looted)
{
	(void)scripting;
	return return_counter(user_data, "lf.bots.looted", lf_bot_get_looted, n_args, args, return_value, error);
}

BOTS_HOST(host_bots_lines)
{
	(void)scripting;
	return return_counter(user_data, "lf.bots.lines", lf_bot_get_lines, n_args, args, return_value, error);
}

BOTS_HOST(host_bots_say)
{
	LfBots *bots;
	LfBot *bot;
	gint reason;

	(void)scripting;
	bots = require_bots(user_data, "lf.bots.say", n_args, 2, 2, error);
	if (bots == NULL || (bot = require_bot(bots, "lf.bots.say", args, 0, error)) == NULL ||
	    !lf_script_optional_nick("lf.bots.say", LF_TYPE_BOT_CHAT_REASON, args, n_args, 1,
	                             LF_BOT_CHAT_REASON_COMMAND, &reason, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_bot_chat(bot, (LfBotChatReason)reason, TRUE));
	return TRUE;
}

BOTS_HOST(host_bots_update_us)
{
	LfBots *bots;

	(void)scripting;
	(void)args;
	bots = require_bots(user_data, "lf.bots.update_us", n_args, 0, 0, error);
	if (bots == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_bots_get_last_update_us(bots));
	return TRUE;
}

BOTS_HOST(host_bots_thinks)
{
	LfBots *bots;

	(void)scripting;
	(void)args;
	bots = require_bots(user_data, "lf.bots.thinks", n_args, 0, 0, error);
	if (bots == NULL)
		return FALSE;
	lf_script_return_int(return_value, (gint64)lf_bots_get_last_thinks(bots));
	return TRUE;
}

const LfHostFunction lf_script_api_bots_functions[] = {
	{ "lf_bots_spawn", host_bots_spawn },
	{ "lf_bots_attach_player", host_bots_attach_player },
	{ "lf_bots_remove", host_bots_remove },
	{ "lf_bots_clear", host_bots_clear },
	{ "lf_bots_list", host_bots_list },
	{ "lf_bots_count", host_bots_count },
	{ "lf_bots_role", host_bots_role },
	{ "lf_bots_difficulty", host_bots_difficulty },
	{ "lf_bots_personality", host_bots_personality },
	{ "lf_bots_loot_rule", host_bots_loot_rule },
	{ "lf_bots_command", host_bots_command },
	{ "lf_bots_behaviour", host_bots_behaviour },
	{ "lf_bots_target", host_bots_target },
	{ "lf_bots_entity", host_bots_entity },
	{ "lf_bots_name", host_bots_name },
	{ "lf_bots_kills", host_bots_kills },
	{ "lf_bots_heals", host_bots_heals },
	{ "lf_bots_taunts", host_bots_taunts },
	{ "lf_bots_looted", host_bots_looted },
	{ "lf_bots_lines", host_bots_lines },
	{ "lf_bots_say", host_bots_say },
	{ "lf_bots_update_us", host_bots_update_us },
	{ "lf_bots_thinks", host_bots_thinks },
	{ NULL, NULL }
};
