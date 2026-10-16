/*
 * lf-location-alerts.c - "You are entering ..." and dungeon flavour text
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity's
 * Game/PlayerEnterExit.cs PlayerGPS_OnEnterLocationRect (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): set1StartID 500 and
 * set2StartID 520 plus the dungeon type for labyrinths, keeps, ruins
 * and graveyards; nothing for covens and the player's ships; otherwise
 * "You are entering %s".  The flavour texts are the user's TEXT.RSC;
 * the entering line is librefall's own English.
 *
 * Differences: the subrecord is chosen from the map pixel and the day
 * of the year instead of Unity's random generator (the simulation stays
 * reproducible and the session's random stream is not consumed); the
 * room rental reminder DFU adds is not shown (the economy keeps rooms
 * per building, not per location).
 */

#include "librefall.h"

#include <string.h>

#define ALERTS_DATA_KEY "lf-location-alerts"
#define ALERTS_HOOK_OWNER "location-alerts"

enum {
	SIGNAL_ALERT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfLocationAlerts {
	GObject     parent_instance;

	LfSession  *session;     /* weak pointer: the session owns us */
	LfHookBus  *hooks;       /* owned, for the disconnect */
	guint       hook_id;
	LfTextRsc  *text;        /* TEXT.RSC, loaded on first use */
	gboolean    text_tried;
	guint       count;
};

G_DEFINE_FINAL_TYPE(LfLocationAlerts, lf_location_alerts, G_TYPE_OBJECT)

static void
lf_location_alerts_dispose(GObject *object)
{
	LfLocationAlerts *self;

	self = LF_LOCATION_ALERTS(object);
	if (self->hooks != NULL && self->hook_id != 0)
		lf_hook_bus_disconnect(self->hooks, self->hook_id);
	self->hook_id = 0;
	g_clear_object(&self->hooks);
	g_clear_object(&self->text);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_location_alerts_parent_class)->dispose(object);
}

static void
lf_location_alerts_class_init(LfLocationAlertsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_location_alerts_dispose;

	signals[SIGNAL_ALERT] = g_signal_new("alert", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
		NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_location_alerts_init(LfLocationAlerts *self)
{
	(void)self;
}

/* the user's TEXT.RSC, once */
static LfTextRsc *
text_rsc(LfLocationAlerts *self)
{
	g_autoptr(GBytes) bytes = NULL;

	if (self->text_tried || self->session == NULL)
		return self->text;
	self->text_tried = TRUE;
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(self->session), "TEXT.RSC", NULL);
	if (bytes != NULL)
		self->text = lf_text_rsc_new_from_bytes(bytes, NULL);
	return self->text;
}

/*
 * flavour_line:
 * TextProvider.GetRandomText: one subrecord of the record, its text
 * tokens joined (line breaks become spaces).
 */
static gchar *
flavour_line(
	LfLocationAlerts *self,
	guint             id,
	guint             pick
){
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) options = NULL;
	GString *current;
	LfTextRsc *text;
	guint i;

	text = text_rsc(self);
	if (text == NULL)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, id, NULL);
	if (tokens == NULL)
		return NULL;
	options = g_ptr_array_new_with_free_func(g_free);
	current = g_string_new(NULL);
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR) {
			g_ptr_array_add(options, g_strstrip(g_string_free(current, FALSE)));
			current = g_string_new(NULL);
		} else if (token->type == LF_TEXT_TOKEN_TEXT && token->text != NULL) {
			g_string_append(current, token->text);
		} else if (token->type == LF_TEXT_TOKEN_NEW_LINE && current->len > 0) {
			g_string_append_c(current, ' ');
		}
	}
	g_ptr_array_add(options, g_strstrip(g_string_free(current, FALSE)));
	/* empty pieces (a trailing separator) are no choice */
	i = 0;
	while (i < options->len) {
		if (((const gchar *)g_ptr_array_index(options, i))[0] == '\0')
			g_ptr_array_remove_index(options, i);
		else
			i++;
	}
	if (options->len == 0)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(options, pick % options->len));
}

gchar **
lf_location_alerts_describe(
	LfLocationAlerts *self,
	gint              map_x,
	gint              map_y
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GPtrArray) lines = NULL;
	const LfLocationSummary *summary;
	LfMapsFile *maps;
	guint region;
	guint index;
	guint pick;

	g_return_val_if_fail(LF_IS_LOCATION_ALERTS(self), NULL);

	if (self->session == NULL)
		return NULL;
	maps = lf_world_get_maps(lf_session_get_world(self->session));
	if (maps == NULL ||
	    !lf_maps_file_find_location_at_map_pixel(maps, map_x, map_y, &region, &index, NULL))
		return NULL;
	location = lf_maps_file_get_location(maps, region, index, NULL);
	if (location == NULL)
		return NULL;
	summary = lf_location_get_summary(location);
	lines = g_ptr_array_new_with_free_func(g_free);
	switch (summary->location_type) {
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
	case LF_LOCATION_TYPE_DUNGEON_RUIN:
	case LF_LOCATION_TYPE_GRAVEYARD: {
		gchar *line;

		/* the same pixel on the same day reads the same */
		pick = (guint)(map_x * 31 + map_y * 17);
		if (lf_session_get_world_time(self->session) != NULL)
			pick += (guint)lf_world_time_get_day_of_year(lf_session_get_world_time(self->session));
		line = flavour_line(self, LF_LOCATION_ALERTS_FLAVOUR_FIRST + (guint)summary->dungeon_type,
		                    pick);
		if (line != NULL)
			g_ptr_array_add(lines, line);
		line = flavour_line(self, LF_LOCATION_ALERTS_FLAVOUR_SECOND + (guint)summary->dungeon_type,
		                    pick / 3u);
		if (line != NULL)
			g_ptr_array_add(lines, line);
		break;
	}
	case LF_LOCATION_TYPE_COVEN:
	case LF_LOCATION_TYPE_HOME_YOUR_SHIPS:
		break;
	default:
		g_ptr_array_add(lines, g_strdup_printf("You are entering %s.",
		                                       lf_location_get_name(location)));
		break;
	}
	if (lines->len == 0)
		return NULL;
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(g_steal_pointer(&lines), FALSE);
}

/* the exterior's location-enter (inside, location hooks are not ours) */
static gboolean
on_location_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	LfLocationAlerts *self;
	g_auto(GStrv) lines = NULL;
	gint64 map_x;
	gint64 map_y;
	guint i;

	self = LF_LOCATION_ALERTS(user_data);
	if (self->session == NULL ||
	    lf_world_get_space(lf_session_get_world(self->session)) != LF_SPACE_EXTERIOR)
		return FALSE;
	map_x = lf_hook_event_get_int(event, "map-x", -1);
	map_y = lf_hook_event_get_int(event, "map-y", -1);
	if (map_x < 0 || map_y < 0)
		return FALSE;
	lines = lf_location_alerts_describe(self, (gint)map_x, (gint)map_y);
	for (i = 0; lines != NULL && lines[i] != NULL; i++) {
		self->count++;
		lf_session_post_message_for(self->session, lines[i], LF_LOCATION_ALERTS_SECONDS);
		g_signal_emit(self, signals[SIGNAL_ALERT], 0, lines[i]);
	}
	return FALSE;
}

LfLocationAlerts *
lf_location_alerts_attach(LfSession *session)
{
	LfLocationAlerts *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_location_alerts_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfLocationAlerts *)g_object_new(LF_TYPE_LOCATION_ALERTS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), ALERTS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		/* after the session's own handlers (the quest machine's places) */
		self->hook_id = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER,
		                                         ALERTS_HOOK_OWNER, on_location_enter, self, NULL,
		                                         50);
	}
	return self;
}

LfLocationAlerts *
lf_location_alerts_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfLocationAlerts *)g_object_get_data(G_OBJECT(session), ALERTS_DATA_KEY);
}

guint
lf_location_alerts_get_count(LfLocationAlerts *self)
{
	g_return_val_if_fail(LF_IS_LOCATION_ALERTS(self), 0);

	return self->count;
}
