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
 *   serpent        drawn where the realm says it is (it speaks of it
 *                  every second: position, health, phase); its
 *                  strikes take hull points off the ship at the helm;
 *                  the harpoon key sends the harpoon;
 *   herald         a gate opening, a serpent rising or slain, a run
 *                  finished go to the herald (LfBigContent::announce);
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
#include "bigcontent/lf-big-content-private.h"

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

static gdouble
field_double(
	GHashTable  *fields,
	const gchar *key
){
	const gchar *value;

	value = (const gchar *)g_hash_table_lookup(fields, key);
	return value != NULL ? g_ascii_strtod(value, NULL) : 0.0;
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
	} else if (g_strcmp0(name, "run-complete") == 0) {
		/* the herald: the last keeper fell */
		if (content != NULL)
			bc_announce(content, LF_TR("The run is complete: the last keeper has fallen."));
	} else if (g_strcmp0(name, "elite-open") == 0) {
		g_autofree gchar *news = NULL;
		const gchar *grade;

		grade = (const gchar *)g_hash_table_lookup(fields, "name");
		news = g_strdup_printf(LF_TR("An Elite Gate opens: the %s (level %d and above)."), grade != NULL ? grade : "?",
		                       number);
		if (content != NULL)
			bc_announce(content, news);
		else
			line = g_steal_pointer(&news);
	} else if (g_strcmp0(name, "elite-closed") == 0) {
		line = g_strdup(LF_TR("An Elite Gate has closed."));
	} else if (g_strcmp0(name, "serpent-risen") == 0 || g_strcmp0(name, "serpent-state") == 0) {
		const gchar *serpent;
		gint phase;

		/* where to draw it, how hurt: the realm's word, every second */
		serpent = (const gchar *)g_hash_table_lookup(fields, "name");
		if (!lf_enum_from_nick(LF_TYPE_SERPENT_PHASE, (const gchar *)g_hash_table_lookup(fields, "phase"), &phase))
			phase = g_strcmp0(name, "serpent-risen") == 0 ? (gint)LF_SERPENT_PHASE_RISING
			                                                : (gint)LF_SERPENT_PHASE_SURFACED;
		if (content != NULL)
			bc_realm_serpent_set(content, (const gchar *)g_hash_table_lookup(fields, "room"),
			                     (const gchar *)g_hash_table_lookup(fields, "serpent"),
			                     serpent != NULL ? serpent : "", field_double(fields, "x"), field_double(fields, "z"),
			                     (guint)field_int(fields, "health", 1), (guint)field_int(fields, "max", 1),
			                     (LfSerpentPhase)phase);
		if (g_strcmp0(name, "serpent-risen") == 0) {
			g_autofree gchar *news = NULL;

			news = g_strdup_printf(LF_TR("%s rises from the water beside you!"),
			                       serpent != NULL ? serpent : LF_TR("A serpent"));
			if (content != NULL)
				bc_announce(content, news);
			else
				line = g_steal_pointer(&news);
		}
	} else if (g_strcmp0(name, "serpent-strike") == 0) {
		if (content != NULL && lf_big_content_apply_serpent_strike(content, (guint)MAX(number, 0)))
			line = g_strdup_printf(LF_TR("%s strikes your ship: %d hull lost."), text, number);
		else
			line = g_strdup_printf(LF_TR("%s strikes at you: %d."), text, number);
	} else if (g_strcmp0(name, "serpent-hit") == 0) {
		if (content != NULL)
			bc_realm_serpent_set_health(content, (guint)field_int(fields, "health", 0),
			                            (guint)field_int(fields, "max", 1));
		line = g_strdup_printf(LF_TR("Your harpoon strikes the serpent for %d."), number);
	} else if (g_strcmp0(name, "serpent-over") == 0) {
		g_autofree gchar *news = NULL;

		news = g_strdup_printf(LF_TR("%s is slain."), text);
		if (content != NULL) {
			bc_realm_serpent_clear(content);
			bc_announce(content, news);
		} else {
			line = g_steal_pointer(&news);
		}
	} else if (g_strcmp0(name, "serpent-gone") == 0) {
		if (content != NULL)
			bc_realm_serpent_clear(content);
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
		/* the same rule the realm counts its own observed kills with */
		if (bc_world_quest_template_fits(bc_world_quest_template_find((const gchar *)value), kill, mobile, group,
		                                 index))
			g_ptr_array_add(out, g_strdup((const gchar *)key));
	}
	return out;
}
