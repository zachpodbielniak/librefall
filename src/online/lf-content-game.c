/*
 * lf-content-game.c - the game's side of the realm's big content
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/server.org).  What the player's game
 * does with the realm's %LF_WORLD_EVENT_CONTENT events:
 *
 *   lines          the realm's answers and news on the message line;
 *   run-enter      the group's run begins or goes on: the wing's
 *                  custom dungeon is built here exactly as the realm
 *                  built it (lf_big_content_enter_realm_wing()) and
 *                  entered;
 *   serpent        its strikes take hull points off the ship at the
 *                  helm; the harpoon key sends the harpoon;
 *   ledger         the realm ledger's totals become the formula
 *                  effects of the character while it plays there;
 *   shared quests  every half minute the game asks the realm for the
 *                  board of the region it is in, and each kill (or
 *                  pick-up) that fits a quest on it is claimed.
 *
 * It owns nothing but its state; #LfWorldGame calls it.
 */

#include "librefall.h"
#include "online/lf-world-game-private.h"

#include <string.h>

/* seconds between two polls of the board of the player's region */
#define QUEST_POLL_SECONDS (30.0)

/* the fields of an event's "key=value;key=value" text */
static GHashTable *
parse_fields(const gchar *text)
{
	g_auto(GStrv) parts = NULL;
	GHashTable *fields;
	guint i;

	fields = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	parts = g_strsplit(text, ";", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gchar *eq;

		eq = strchr(parts[i], '=');
		if (eq == NULL)
			continue;
		g_hash_table_insert(fields, g_strndup(parts[i], (gsize)(eq - parts[i])), g_strdup(eq + 1));
	}
	return fields;
}

static gint64
field_int(
	GHashTable  *fields,
	const gchar *key,
	gint64       fallback
){
	const gchar *value;

	value = (const gchar *)g_hash_table_lookup(fields, key);
	return value != NULL ? g_ascii_strtoll(value, NULL, 10) : fallback;
}

/* the quest templates the realm's boards roll from (ours are the same data) */
static GPtrArray *
templates(void)
{
	static GPtrArray *parsed = NULL;

	if (g_once_init_enter(&parsed)) {
		g_autoptr(GError) error = NULL;
		GPtrArray *list;

		list = lf_world_quest_templates_parse(lf_world_quest_templates_builtin_text(), -1, NULL, &error);
		if (list == NULL) {
			g_warning("content: the world quest templates: %s", error->message);
			list = g_ptr_array_new();
		}
		g_once_init_leave(&parsed, list);
	}
	return parsed;
}

static const LfWorldQuestTemplate *
find_template(const gchar *id)
{
	GPtrArray *list;
	guint i;

	list = templates();
	for (i = 0; i < list->len; i++) {
		const LfWorldQuestTemplate *template;

		template = (const LfWorldQuestTemplate *)g_ptr_array_index(list, i);
		if (g_strcmp0(template->id, id) == 0)
			return template;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Events                                                             */

void
lf_content_game_event(
	LfSession   *session,
	GHashTable  *board,
	const gchar *name,
	const gchar *text,
	gint         number
){
	g_autoptr(GHashTable) fields = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	LfBigContent *content;

	if (session == NULL)
		return;
	content = lf_big_content_get_for_session(session);
	fields = parse_fields(text);

	if (g_strcmp0(name, "line") == 0) {
		line = g_strdup(text);
	} else if (g_strcmp0(name, "run-enter") == 0) {
		const gchar *kind;
		const gchar *def;
		const gchar *tag;

		kind = (const gchar *)g_hash_table_lookup(fields, "kind");
		def = (const gchar *)g_hash_table_lookup(fields, "def");
		tag = (const gchar *)g_hash_table_lookup(fields, "tag");
		if (content == NULL || kind == NULL || def == NULL || tag == NULL) {
			line = g_strdup(LF_TR("The realm sent you into a run this game cannot enter."));
		} else if (!lf_big_content_enter_realm_wing(content, kind, def, (guint)field_int(fields, "wing", 0), tag,
		                                           (guint32)field_int(fields, "seed", 0),
		                                           (gint)field_int(fields, "x", 0), (gint)field_int(fields, "y", 0),
		                                           (gint)field_int(fields, "level", 1), &error)) {
			line = g_strdup_printf(LF_TR("You cannot follow the run: %s"), error->message);
		}
	} else if (g_strcmp0(name, "run-ended") == 0) {
		line = g_strdup_printf(LF_TR("The run is over (%s)."), text);
	} else if (g_strcmp0(name, "elite-open") == 0) {
		const gchar *grade;

		grade = (const gchar *)g_hash_table_lookup(fields, "name");
		line = g_strdup_printf(LF_TR("An Elite Gate opens: the %s (level %d and above)."), grade != NULL ? grade : "?",
		                       number);
	} else if (g_strcmp0(name, "elite-closed") == 0) {
		line = g_strdup(LF_TR("An Elite Gate has closed."));
	} else if (g_strcmp0(name, "serpent-risen") == 0) {
		const gchar *serpent;

		serpent = (const gchar *)g_hash_table_lookup(fields, "name");
		line = g_strdup_printf(LF_TR("%s rises from the water beside you!"), serpent != NULL ? serpent : "A serpent");
	} else if (g_strcmp0(name, "serpent-strike") == 0) {
		if (content != NULL && lf_big_content_apply_serpent_strike(content, (guint)MAX(number, 0)))
			line = g_strdup_printf(LF_TR("%s strikes your ship: %d hull lost."), text, number);
		else
			line = g_strdup_printf(LF_TR("%s strikes at you: %d."), text, number);
	} else if (g_strcmp0(name, "serpent-hit") == 0) {
		line = g_strdup_printf(LF_TR("Your harpoon strikes the serpent for %d."), number);
	} else if (g_strcmp0(name, "serpent-over") == 0) {
		line = g_strdup_printf(LF_TR("%s is slain."), text);
	} else if (g_strcmp0(name, "serpent-gone") == 0) {
		line = g_strdup_printf(LF_TR("%s dives and is gone."), text);
	} else if (g_strcmp0(name, "quests") == 0) {
		const gchar *id;
		const gchar *template;

		/* the board of the region the game asked about: kept to claim kills against */
		id = (const gchar *)g_hash_table_lookup(fields, "id");
		template = (const gchar *)g_hash_table_lookup(fields, "template");
		if (board != NULL && id != NULL && template != NULL && field_int(fields, "done", 0) == 0)
			g_hash_table_insert(board, g_strdup(id), g_strdup(template));
	} else if (g_strcmp0(name, "ledger") == 0) {
		gint amounts[LF_CONTENT_EFFECT_COUNT];
		guint i;

		for (i = 0; i < (guint)LF_CONTENT_EFFECT_COUNT; i++)
			amounts[i] = (gint)field_int(fields, lf_enum_to_nick(LF_TYPE_CONTENT_EFFECT_KIND, (gint)i), 0);
		if (content != NULL)
			lf_big_content_set_remote_effects(content, amounts);
	}
	if (line != NULL)
		lf_session_post_message_for(session, line, 4.0);
}

/* ------------------------------------------------------------------ */
/* Shared quest claims                                                */

/* the region the player is in, -1 when unknown */
gint
lf_content_game_region(LfSession *session)
{
	LfWorld *world;
	gint x;
	gint y;

	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_maps(world) == NULL || !lf_world_get_map_pixel(world, &x, &y))
		return -1;
	return lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), x, y);
}

/* the quests of the board a kill or pick-up fits: their ids */
GPtrArray *
lf_content_game_matching_quests(
	GHashTable  *board,
	gboolean     kill,
	gint         mobile,
	gint         group,
	gint         index
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GPtrArray *out;

	out = g_ptr_array_new_with_free_func(g_free);
	if (board == NULL)
		return out;
	g_hash_table_iter_init(&iter, board);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const LfWorldQuestTemplate *template;
		gboolean fits;
		guint i;

		template = find_template((const gchar *)value);
		if (template == NULL)
			continue;
		fits = FALSE;
		if (kill && (template->kind == LF_WORLD_QUEST_KIND_KILL || template->kind == LF_WORLD_QUEST_KIND_CLEAR_CAMP ||
		             template->kind == LF_WORLD_QUEST_KIND_DEFEND)) {
			/* a quest with no listed foes takes any; else the kill's mobile must be one of them */
			fits = template->foes->len == 0;
			for (i = 0; i < template->foes->len; i++)
				if (g_array_index(template->foes, gint, i) == mobile)
					fits = TRUE;
		} else if (!kill && template->kind == LF_WORLD_QUEST_KIND_GATHER && template->item_group >= 0) {
			fits = template->item_group == group && template->item_index == index;
		}
		if (fits)
			g_ptr_array_add(out, g_strdup((const gchar *)key));
	}
	return out;
}
