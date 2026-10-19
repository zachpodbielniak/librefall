/*
 * lf-script-api-activities.c - lf.activities.*: things to do
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One area module of the lf.* script API (M13, U13.9), bound as the
 * nested table lf.activities and as the flat names lf_activities_*.
 * Lists come back as text, one line each ("slot|kind|target|count|gold"
 * for notices).  What the game refuses returns false (or -1, or nil)
 * and posts nothing; bad arguments raise.  The functions:
 *
 *   enabled(name)                 an activity's option ("bounty-boards", ...)
 *   day()                         today's classic day
 *   postings()                    the notices of the town's boards
 *   take(slot) / bounties()       take a notice / the bounties carried
 *   claim(index) / abandon(index) claim (the gold paid, -1) or drop one
 *   search(kind, key)             search an object ("chest", a key number)
 *   search_here()                 search what the player looks at
 *   searched(key)                 searched today?
 *   epitaph(key)                  a gravestone's words
 *   ambient()                     an ambient line now (nil without a match)
 *   place_item(group, index, x, y, z)  an item lying at a point (its id)
 *   items() / pick_up(id)         items lying here / pick one up
 *   deal(wager) / hit() / stand() Twenty-One
 *   hand(patron) / total(patron) / outcome()   the hand
 *   board_start(wager) / board_move(from, to, take) / board_point(i)
 *   board_turn() / board_winner() / board_forfeit()   the mill board
 *   arena_rank() / arena_opponent() / arena_forfeit()
 *   arena_challenge()             the champion's load id (lf.entity's), nil
 *   family() / retire()           the family tree / hand on to an heir
 *   open(kind)                    ask the game window for an activity window
 *
 * See docs/mods/scripting-api.org.
 */

#include "librefall.h"
#include "scripting/lf-script-api-private.h"

#include <string.h>

/* the session's activities after the arity check */
static LfActivities *
act_of(
	gpointer      user_data,
	const gchar  *name,
	guint         n_args,
	guint         min_args,
	guint         max_args,
	GError      **error
){
	LfSession *session;
	LfActivities *act;

	if (!lf_script_check_arity(name, n_args, min_args, max_args, error))
		return NULL;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), name, error);
	if (session == NULL)
		return NULL;
	act = lf_activities_get_for_session(session);
	if (act == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s: no activities", name);
	return act;
}

/* an integer argument */
static gboolean
int_arg(
	const gchar   *name,
	const GValue  *args,
	guint          index,
	gint64        *out,
	GError       **error
){
	gdouble value;

	if (!lf_script_require_number(name, args, index, &value, error))
		return FALSE;
	*out = (gint64)value;
	return TRUE;
}

/* the declaration every host function shares */
#define HOST(fn) \
	static gboolean fn(LrgScripting *scripting, guint n_args, const GValue *args, GValue *return_value, \
	                   gpointer user_data, GError **error)

HOST(host_enabled)
{
	LfActivities *act;
	const gchar *name;
	gint value;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.enabled", n_args, 1, 1, error)) == NULL ||
	    (name = lf_script_require_string("lf.activities.enabled", args, 0, error)) == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_ACTIVITY, name, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.activities.enabled: no activity \"%s\"", name);
		return FALSE;
	}
	lf_script_return_boolean(return_value, lf_activities_is_enabled(act, (LfActivity)value));
	return TRUE;
}

HOST(host_day)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.day", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_activities_get_day(act));
	return TRUE;
}

/* "slot|kind|target|count|gold" lines */
static gchar *
bounty_lines(
	GPtrArray *bounties,
	gboolean   with_progress
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < bounties->len; i++) {
		const LfBounty *b = (const LfBounty *)g_ptr_array_index(bounties, i);

		if (out->len > 0)
			g_string_append_c(out, '\n');
		g_string_append_printf(out, "%u|%s|%s|%d|%d", with_progress ? i : b->slot,
		                       lf_enum_to_nick(LF_TYPE_BOUNTY_KIND, (gint)b->kind),
		                       b->target != NULL ? b->target : "", b->count, b->gold);
		if (with_progress)
			g_string_append_printf(out, "|%d|%s", b->progress, lf_enum_to_nick(LF_TYPE_BOUNTY_STATE, (gint)b->state));
	}
	return g_string_free(out, FALSE);
}

HOST(host_postings)
{
	g_autoptr(GPtrArray) postings = NULL;
	g_autofree gchar *text = NULL;
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.postings", n_args, 0, 0, error)) == NULL)
		return FALSE;
	postings = lf_activities_get_postings(act);
	text = bounty_lines(postings, FALSE);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_take)
{
	LfActivities *act;
	gint64 slot;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.take", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.take", args, 0, &slot, error))
		return FALSE;
	lf_script_return_boolean(return_value, slot >= 0 && lf_activities_take_bounty(act, (guint)slot, NULL) != NULL);
	return TRUE;
}

HOST(host_bounties)
{
	g_autofree gchar *text = NULL;
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.bounties", n_args, 0, 0, error)) == NULL)
		return FALSE;
	text = bounty_lines(lf_bounty_board_get_taken(lf_activities_get_bounties(act)), TRUE);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_claim)
{
	LfActivities *act;
	gint64 index;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.claim", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.claim", args, 0, &index, error))
		return FALSE;
	lf_script_return_int(return_value, index >= 0 ? lf_activities_claim_bounty(act, (guint)index, NULL) : -1);
	return TRUE;
}

HOST(host_abandon)
{
	LfActivities *act;
	gint64 index;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.abandon", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.abandon", args, 0, &index, error))
		return FALSE;
	lf_script_return_boolean(return_value, index >= 0 && lf_activities_abandon_bounty(act, (guint)index));
	return TRUE;
}

HOST(host_search)
{
	LfActivities *act;
	LfSearchFind find;
	const gchar *kind;
	gint value;
	gint64 key;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.search", n_args, 2, 2, error)) == NULL ||
	    (kind = lf_script_require_string("lf.activities.search", args, 0, error)) == NULL ||
	    !int_arg("lf.activities.search", args, 1, &key, error))
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_SEARCHABLE_KIND, kind, &value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.activities.search: no searchable \"%s\"", kind);
		return FALSE;
	}
	/* the gold found, 0 for nothing or an item, -1 when refused */
	if (!lf_activities_search(act, (LfSearchableKind)value, (guint64)key, &find, NULL))
		lf_script_return_int(return_value, -1);
	else
		lf_script_return_int(return_value, find.found ? find.gold : 0);
	return TRUE;
}

HOST(host_search_here)
{
	LfActivities *act;
	LfSession *session;
	LfSearchableKind kind;
	gfloat eye[3];
	gfloat dir[3];
	guint64 key;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.search_here", n_args, 0, 0, error)) == NULL)
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.activities.search_here", error);
	if (session == NULL)
		return FALSE;
	if (!lf_session_get_player_ray(session, eye, dir) || !lf_activities_find_searchable(act, eye, dir, &kind, &key) ||
	    !lf_activities_search(act, kind, key, NULL, NULL)) {
		lf_script_return_boolean(return_value, FALSE);
		return TRUE;
	}
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

HOST(host_searched)
{
	LfActivities *act;
	gint64 key;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.searched", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.searched", args, 0, &key, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_was_searched_today(act, (guint64)key));
	return TRUE;
}

HOST(host_epitaph)
{
	g_autofree gchar *text = NULL;
	LfActivities *act;
	gint64 key;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.epitaph", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.epitaph", args, 0, &key, error))
		return FALSE;
	text = lf_activities_read_gravestone(act, (guint64)key);
	lf_script_return_string(return_value, text);
	return TRUE;
}

HOST(host_ambient)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.ambient", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_activities_ambient_line(act, TRUE));
	return TRUE;
}

HOST(host_place_item)
{
	LfActivities *act;
	LfSession *session;
	LfItem *item;
	gint64 group;
	gint64 index;
	gfloat at[3];

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.place_item", n_args, 5, 5, error)) == NULL ||
	    !int_arg("lf.activities.place_item", args, 0, &group, error) ||
	    !int_arg("lf.activities.place_item", args, 1, &index, error) ||
	    !lf_script_require_position("lf.activities.place_item", args, 2, at, error))
		return FALSE;
	session = lf_script_api_require_session(LF_SCRIPT_API(user_data), "lf.activities.place_item", error);
	if (session == NULL)
		return FALSE;
	item = lf_session_get_item_templates(session) != NULL ?
	       lf_item_new(lf_session_get_item_templates(session), (LfItemGroup)group, (gint)index, NULL) : NULL;
	lf_script_return_int(return_value, item != NULL ? lf_activities_place_item(act, item, at) : 0);
	return TRUE;
}

HOST(host_items)
{
	g_autoptr(GPtrArray) items = NULL;
	LfActivities *act;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.items", n_args, 0, 0, error)) == NULL)
		return FALSE;
	items = lf_activities_get_world_items(act);
	out = g_string_new(NULL);
	for (i = 0; i < items->len; i++) {
		const LfWorldItem *w = (const LfWorldItem *)g_ptr_array_index(items, i);
		g_autofree gchar *name = lf_item_get_name(w->item);   /* (transfer full) */

		g_string_append_printf(out, "%s%u|%s|%.2f|%.2f|%.2f", out->len > 0 ? "\n" : "", w->id,
		                       name, w->position[0], w->position[1], w->position[2]);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_pick_up)
{
	LfActivities *act;
	gint64 id;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.pick_up", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.pick_up", args, 0, &id, error))
		return FALSE;
	lf_script_return_boolean(return_value, id > 0 && lf_activities_pick_up(act, (guint)id, NULL));
	return TRUE;
}

HOST(host_deal)
{
	LfActivities *act;
	gint64 wager;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.deal", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.deal", args, 0, &wager, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_card_deal(act, (gint)CLAMP(wager, 0, G_MAXINT), NULL));
	return TRUE;
}

HOST(host_hit)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.hit", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_card_hit(act, NULL));
	return TRUE;
}

HOST(host_stand)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.stand", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_card_stand(act, NULL));
	return TRUE;
}

HOST(host_hand)
{
	LfActivities *act;
	GString *out;
	const gint *hand;
	guint n;
	guint i;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.hand", n_args, 0, 1, error)) == NULL)
		return FALSE;
	hand = lf_card_game_get_hand(lf_activities_get_card_game(act), n_args > 0 && lf_script_value_is_truthy(&args[0]),
	                             &n);
	out = g_string_new(NULL);
	for (i = 0; i < n; i++) {
		g_autofree gchar *name = lf_card_name(hand[i]);

		g_string_append_printf(out, "%s%s", i > 0 ? "\n" : "", name);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_total)
{
	LfActivities *act;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.total", n_args, 0, 1, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_card_game_get_total(lf_activities_get_card_game(act),
	                                                          n_args > 0 && lf_script_value_is_truthy(&args[0])));
	return TRUE;
}

HOST(host_outcome)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.outcome", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_CARD_GAME_OUTCOME,
	                        (gint)lf_card_game_get_outcome(lf_activities_get_card_game(act))));
	return TRUE;
}

HOST(host_board_start)
{
	LfActivities *act;
	gint64 wager;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.board_start", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.board_start", args, 0, &wager, error))
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_board_start(act, (gint)CLAMP(wager, 0, G_MAXINT), NULL));
	return TRUE;
}

HOST(host_board_move)
{
	LfActivities *act;
	LfBoardMove move;
	gint64 from;
	gint64 to;
	gint64 take;

	(void)scripting;
	take = -1;
	if ((act = act_of(user_data, "lf.activities.board_move", n_args, 2, 3, error)) == NULL ||
	    !int_arg("lf.activities.board_move", args, 0, &from, error) ||
	    !int_arg("lf.activities.board_move", args, 1, &to, error) ||
	    (n_args > 2 && !int_arg("lf.activities.board_move", args, 2, &take, error)))
		return FALSE;
	move.from = (gint)from;
	move.to = (gint)to;
	move.take = (gint)take;
	lf_script_return_boolean(return_value, lf_activities_board_play(act, &move, NULL));
	return TRUE;
}

HOST(host_board_point)
{
	LfActivities *act;
	gint64 point;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.board_point", n_args, 1, 1, error)) == NULL ||
	    !int_arg("lf.activities.board_point", args, 0, &point, error))
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_BOARD_GAME_SIDE,
	                        (gint)lf_board_game_get_point(lf_activities_get_board_game(act), (gint)point)));
	return TRUE;
}

HOST(host_board_turn)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.board_turn", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_BOARD_GAME_SIDE,
	                        (gint)lf_board_game_get_turn(lf_activities_get_board_game(act))));
	return TRUE;
}

HOST(host_board_winner)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.board_winner", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_string(return_value, lf_enum_to_nick(LF_TYPE_BOARD_GAME_SIDE,
	                        (gint)lf_board_game_get_winner(lf_activities_get_board_game(act))));
	return TRUE;
}

HOST(host_board_forfeit)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.board_forfeit", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_board_forfeit(act));
	return TRUE;
}

HOST(host_arena_rank)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.arena_rank", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_int(return_value, lf_arena_league_get_player_rank(lf_activities_get_arena(act)));
	return TRUE;
}

HOST(host_arena_opponent)
{
	const LfArenaChampion *c;
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.arena_opponent", n_args, 0, 0, error)) == NULL)
		return FALSE;
	c = lf_arena_league_get_opponent(lf_activities_get_arena(act));
	lf_script_return_string(return_value, c != NULL ? c->name : NULL);
	return TRUE;
}

HOST(host_arena_challenge)
{
	LfActivities *act;
	guint64 load_id;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.arena_challenge", n_args, 0, 0, error)) == NULL)
		return FALSE;
	load_id = lf_activities_arena_challenge(act, NULL);
	/* the champion's load id as lf.entity takes it; nil when refused */
	if (load_id != 0)
		lf_script_return_load_id(return_value, load_id);
	return TRUE;
}

HOST(host_arena_forfeit)
{
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.arena_forfeit", n_args, 0, 0, error)) == NULL)
		return FALSE;
	lf_script_return_boolean(return_value, lf_activities_arena_forfeit(act));
	return TRUE;
}

HOST(host_family)
{
	LfActivities *act;
	LfFamilyLine *line;
	GPtrArray *members;
	GString *out;
	guint i;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.family", n_args, 0, 0, error)) == NULL)
		return FALSE;
	line = lf_activities_get_family_line(act);
	members = lf_family_line_get_members(line);
	out = g_string_new(NULL);
	for (i = 0; i < members->len; i++) {
		g_autofree gchar *text = lf_family_line_describe(line, (const LfFamilyMember *)g_ptr_array_index(members, i));

		g_string_append_printf(out, "%s%s", i > 0 ? "\n" : "", text);
	}
	lf_script_return_string(return_value, out->str);
	g_string_free(out, TRUE);
	return TRUE;
}

HOST(host_retire)
{
	LfFamilyMember *heir;
	LfActivities *act;

	(void)scripting;
	(void)args;
	if ((act = act_of(user_data, "lf.activities.retire", n_args, 0, 0, error)) == NULL)
		return FALSE;
	heir = lf_activities_continue_line(act, LF_FAMILY_FATE_RETIRED, NULL, NULL);
	lf_script_return_string(return_value, heir != NULL ? heir->name : NULL);
	return TRUE;
}

HOST(host_open)
{
	LfActivities *act;
	const gchar *kind;
	gint value;

	(void)scripting;
	if ((act = act_of(user_data, "lf.activities.open", n_args, 1, 1, error)) == NULL ||
	    (kind = lf_script_require_string("lf.activities.open", args, 0, error)) == NULL)
		return FALSE;
	if (!lf_enum_from_nick(LF_TYPE_UI_WINDOW_KIND, kind, &value) || !lf_ui_activities_is_kind((LfUiWindowKind)value)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf.activities.open: no activity window \"%s\"", kind);
		return FALSE;
	}
	lf_activities_request_window(act, (LfUiWindowKind)value);
	lf_script_return_boolean(return_value, TRUE);
	return TRUE;
}

const LfHostFunction lf_script_api_activities_functions[] = {
	{ "lf_activities_enabled", host_enabled },
	{ "lf_activities_day", host_day },
	{ "lf_activities_postings", host_postings },
	{ "lf_activities_take", host_take },
	{ "lf_activities_bounties", host_bounties },
	{ "lf_activities_claim", host_claim },
	{ "lf_activities_abandon", host_abandon },
	{ "lf_activities_search", host_search },
	{ "lf_activities_search_here", host_search_here },
	{ "lf_activities_searched", host_searched },
	{ "lf_activities_epitaph", host_epitaph },
	{ "lf_activities_ambient", host_ambient },
	{ "lf_activities_place_item", host_place_item },
	{ "lf_activities_items", host_items },
	{ "lf_activities_pick_up", host_pick_up },
	{ "lf_activities_deal", host_deal },
	{ "lf_activities_hit", host_hit },
	{ "lf_activities_stand", host_stand },
	{ "lf_activities_hand", host_hand },
	{ "lf_activities_total", host_total },
	{ "lf_activities_outcome", host_outcome },
	{ "lf_activities_board_start", host_board_start },
	{ "lf_activities_board_move", host_board_move },
	{ "lf_activities_board_point", host_board_point },
	{ "lf_activities_board_turn", host_board_turn },
	{ "lf_activities_board_winner", host_board_winner },
	{ "lf_activities_board_forfeit", host_board_forfeit },
	{ "lf_activities_arena_rank", host_arena_rank },
	{ "lf_activities_arena_opponent", host_arena_opponent },
	{ "lf_activities_arena_challenge", host_arena_challenge },
	{ "lf_activities_arena_forfeit", host_arena_forfeit },
	{ "lf_activities_family", host_family },
	{ "lf_activities_retire", host_retire },
	{ "lf_activities_open", host_open },
	{ NULL, NULL }
};
