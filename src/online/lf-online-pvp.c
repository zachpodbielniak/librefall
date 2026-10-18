/*
 * lf-online-pvp.c - the PvP messages' checks and the client's PvP view
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  The content checks of the four PvP messages (both
 * directions: the server never acts on a malformed request, the client
 * never shows a malformed answer), the mode table every side shares,
 * the match rooms' keys, and #LfOnlinePvp: what the server last told
 * the client about its duels, queues, matches and ratings.
 */

#include "librefall.h"

#include <math.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfPvpCommand, lf_pvp_command,
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_DUEL, "duel"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_DUEL_ACCEPT, "duel-accept"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_DUEL_DECLINE, "duel-decline"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_DUEL_FORFEIT, "duel-forfeit"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_DUEL_BLOCK, "duel-block"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_QUEUE, "queue"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_LEAVE_QUEUE, "leave-queue"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_LEAVE_MATCH, "leave-match"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_SCOREBOARD, "scoreboard"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_RATINGS, "ratings"),
	G_DEFINE_ENUM_VALUE(LF_PVP_COMMAND_STATE, "state"))

G_DEFINE_ENUM_TYPE(LfPvpMode, lf_pvp_mode,
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_ARENA_2V2, "arena-2v2"),
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_ARENA_3V3, "arena-3v3"),
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_ARENA_5V5, "arena-5v5"),
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_CAPTURE_THE_FLAG, "capture-the-flag"),
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_RESOURCE_CONTROL, "resource-control"),
	G_DEFINE_ENUM_VALUE(LF_PVP_MODE_SIEGE, "siege"))

G_DEFINE_ENUM_TYPE(LfPvpPhase, lf_pvp_phase,
	G_DEFINE_ENUM_VALUE(LF_PVP_PHASE_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_PVP_PHASE_FORMING, "forming"),
	G_DEFINE_ENUM_VALUE(LF_PVP_PHASE_COUNTDOWN, "countdown"),
	G_DEFINE_ENUM_VALUE(LF_PVP_PHASE_RUNNING, "running"),
	G_DEFINE_ENUM_VALUE(LF_PVP_PHASE_OVER, "over"))

G_DEFINE_ENUM_TYPE(LfPvpDuelPhase, lf_pvp_duel_phase,
	G_DEFINE_ENUM_VALUE(LF_PVP_DUEL_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_PVP_DUEL_ASKED, "asked"),
	G_DEFINE_ENUM_VALUE(LF_PVP_DUEL_CHALLENGED, "challenged"),
	G_DEFINE_ENUM_VALUE(LF_PVP_DUEL_COUNTDOWN, "countdown"),
	G_DEFINE_ENUM_VALUE(LF_PVP_DUEL_FIGHTING, "fighting"))

G_DEFINE_ENUM_TYPE(LfPvpObjectiveKind, lf_pvp_objective_kind,
	G_DEFINE_ENUM_VALUE(LF_PVP_OBJECTIVE_BASE, "base"),
	G_DEFINE_ENUM_VALUE(LF_PVP_OBJECTIVE_FLAG, "flag"),
	G_DEFINE_ENUM_VALUE(LF_PVP_OBJECTIVE_NODE, "node"),
	G_DEFINE_ENUM_VALUE(LF_PVP_OBJECTIVE_GATE, "gate"),
	G_DEFINE_ENUM_VALUE(LF_PVP_OBJECTIVE_BANNER, "banner"))

G_DEFINE_ENUM_TYPE(LfPvpEventKind, lf_pvp_event_kind,
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_REFUSED, "refused"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_ASKED, "duel-asked"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_CHALLENGED, "duel-challenged"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_DECLINED, "duel-declined"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_START, "duel-start"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_WON, "duel-won"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_LOST, "duel-lost"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DUEL_DRAW, "duel-draw"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_QUEUED, "queued"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_UNQUEUED, "unqueued"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_MATCH_FOUND, "match-found"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_MATCH_START, "match-start"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_MATCH_OVER, "match-over"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_KILLED, "killed"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_OBJECTIVE, "objective"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_RATING, "rating"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_HONOR, "honor"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_SEASON, "season"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_DESERTER, "deserter"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_PROTECTED, "protected"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_PVP_EVENT_WILD, "wild"))

#define PVP_KEY "lf-online-pvp"

/* ------------------------------------------------------------------ */
/* The shared rules                                                   */

guint
lf_pvp_mode_get_team_size(
	LfPvpMode mode,
	guint     battleground_size
){
	switch (mode) {
	case LF_PVP_MODE_ARENA_2V2:
		return 2;
	case LF_PVP_MODE_ARENA_3V3:
		return 3;
	case LF_PVP_MODE_ARENA_5V5:
		return 5;
	case LF_PVP_MODE_CAPTURE_THE_FLAG:
	case LF_PVP_MODE_RESOURCE_CONTROL:
	case LF_PVP_MODE_SIEGE:
	default:
		return CLAMP(battleground_size, 1u, (guint)LF_PVP_MAX_TEAM);
	}
}

gboolean
lf_pvp_mode_is_arena(LfPvpMode mode)
{
	return mode == LF_PVP_MODE_ARENA_2V2 || mode == LF_PVP_MODE_ARENA_3V3 ||
	       mode == LF_PVP_MODE_ARENA_5V5;
}

const gchar *
lf_pvp_mode_get_map(LfPvpMode mode)
{
	switch (mode) {
	case LF_PVP_MODE_CAPTURE_THE_FLAG:
		return "capture-the-flag";
	case LF_PVP_MODE_RESOURCE_CONTROL:
		return "resource-control";
	case LF_PVP_MODE_SIEGE:
		return "iliac-siege";
	case LF_PVP_MODE_ARENA_2V2:
	case LF_PVP_MODE_ARENA_3V3:
	case LF_PVP_MODE_ARENA_5V5:
	default:
		return "arena";
	}
}

gchar *
lf_pvp_room_key(
	const gchar *map,
	guint64      match
){
	g_return_val_if_fail(map != NULL, NULL);
	return g_strdup_printf(LF_PVP_ROOM_PREFIX "%s:%" G_GUINT64_FORMAT, map, match);
}

gboolean
lf_pvp_room_key_parse(
	const gchar  *key,
	gchar       **out_map,
	guint64      *out_match
){
	const gchar *rest;
	const gchar *colon;
	gchar *end;
	guint64 match;
	gsize i;

	if (out_map != NULL)
		*out_map = NULL;
	if (out_match != NULL)
		*out_match = 0;
	if (key == NULL || !g_str_has_prefix(key, LF_PVP_ROOM_PREFIX) ||
	    !lf_online_room_key_parse(key, NULL, NULL, NULL))
		return FALSE;
	rest = key + strlen(LF_PVP_ROOM_PREFIX);
	colon = strrchr(rest, ':');
	if (colon == NULL || colon == rest || colon[1] == '\0')
		return FALSE;
	for (i = 0; rest + i < colon; i++)
		if (!g_ascii_isalnum(rest[i]) && rest[i] != '-')
			return FALSE;
	if (colon[1] == '0' || !g_ascii_isdigit(colon[1]))
		return FALSE;
	errno = 0;
	match = g_ascii_strtoull(colon + 1, &end, 10);
	if (*end != '\0' || match == 0 || errno != 0)
		return FALSE;
	if (out_map != NULL)
		*out_map = g_strndup(rest, (gsize)(colon - rest));
	if (out_match != NULL)
		*out_match = match;
	return TRUE;
}

guint
lf_pvp_flag_state(guint state)
{
	return MIN(state, LF_PVP_FLAG_DROPPED);
}

/* ------------------------------------------------------------------ */
/* Validation                                                         */

static gboolean
text_ok(
	const gchar *text,
	gsize        limit
){
	return text != NULL && strlen(text) <= limit && g_utf8_validate(text, -1, NULL);
}

static gboolean
mode_ok(const gchar *text)
{
	gint mode;

	return text[0] == '\0' || lf_enum_from_nick(LF_TYPE_PVP_MODE, text, &mode);
}

gboolean
lf_pvp_validate_payload(
	guint     opcode,
	GVariant *payload
){
	g_return_val_if_fail(payload != NULL, FALSE);

	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_PVP: {
		guint8 command;
		const gchar *target;
		const gchar *text;
		guint32 number;

		g_variant_get(payload, "(y&s&su)", &command, &target, &text, &number);
		if (command > LF_PVP_COMMAND_STATE || !text_ok(target, LF_ONLINE_MAX_DISPLAY_NAME * 2) ||
		    !text_ok(text, 64) || number > 1)
			return FALSE;
		/* a queue names a mode; a ratings request a bracket or nothing */
		if (command == LF_PVP_COMMAND_QUEUE)
			return text[0] != '\0' && mode_ok(text);
		if (command == LF_PVP_COMMAND_RATINGS)
			return mode_ok(text);
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PVP_STATE: {
		g_autoptr(GVariant) objectives = NULL;
		const gchar *queue;
		const gchar *mode;
		const gchar *room;
		const gchar *opponent;
		guint32 waited;
		guint64 match;
		guint8 team;
		guint8 phase;
		guint32 left;
		guint32 first;
		guint32 second;
		guint8 duel;
		GVariantIter iter;
		guint8 kind;
		guint8 side;
		guint8 state;
		gdouble x;
		gdouble y;
		gdouble z;

		g_variant_get(payload, "(&sut&s&syyuuu&sy@a(yyyddd))", &queue, &waited, &match, &mode,
		              &room, &team, &phase, &left, &first, &second, &opponent, &duel, &objectives);
		(void)waited;
		(void)left;
		(void)first;
		(void)second;
		if (!mode_ok(queue) || !mode_ok(mode) || team >= LF_PVP_TEAMS ||
		    phase > LF_PVP_PHASE_OVER || duel > LF_PVP_DUEL_FIGHTING ||
		    !text_ok(opponent, LF_ONLINE_MAX_DISPLAY_NAME * 2) ||
		    (room[0] != '\0' && !lf_pvp_room_key_parse(room, NULL, NULL)) ||
		    (match == 0) != (room[0] == '\0') ||
		    g_variant_n_children(objectives) > LF_PVP_MAX_OBJECTIVES)
			return FALSE;
		g_variant_iter_init(&iter, objectives);
		while (g_variant_iter_next(&iter, "(yyyddd)", &kind, &side, &state, &x, &y, &z)) {
			(void)state;
			if (kind > LF_PVP_OBJECTIVE_BANNER || side >= LF_PVP_TEAMS + 1 || !isfinite(x) ||
			    !isfinite(y) || !isfinite(z) || fabs(x) > 1.0e7 || fabs(y) > 1.0e7 || fabs(z) > 1.0e7)
				return FALSE;
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PVP_EVENT: {
		guint8 kind;
		const gchar *name;
		const gchar *text;
		gint32 number;

		g_variant_get(payload, "(y&s&si)", &kind, &name, &text, &number);
		(void)number;
		return kind <= LF_PVP_EVENT_WILD && text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME * 2) &&
		       text_ok(text, 512);
	}
	case LF_ONLINE_OPCODE_PVP_SCOREBOARD: {
		g_autoptr(GVariant) rows = NULL;
		GVariantIter iter;
		guint64 match;
		const gchar *mode;
		guint8 phase;
		guint8 winner;
		guint32 first;
		guint32 second;
		const gchar *account;
		const gchar *name;
		guint8 team;
		guint32 values[6];
		gint32 change;

		g_variant_get(payload, "(t&syyuu@a(ssyuuuuuui))", &match, &mode, &phase, &winner, &first,
		              &second, &rows);
		(void)first;
		(void)second;
		if (match == 0 || !mode_ok(mode) || mode[0] == '\0' || phase > LF_PVP_PHASE_OVER ||
		    winner > 3 || g_variant_n_children(rows) > 2 * LF_PVP_MAX_TEAM)
			return FALSE;
		g_variant_iter_init(&iter, rows);
		while (g_variant_iter_next(&iter, "(&s&syuuuuuui)", &account, &name, &team, &values[0],
		                           &values[1], &values[2], &values[3], &values[4], &values[5],
		                           &change)) {
			(void)values;
			(void)change;
			if (!text_ok(account, LF_ONLINE_MAX_ACCOUNT) || account[0] == '\0' ||
			    !text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME * 2) || team >= LF_PVP_TEAMS)
				return FALSE;
		}
		return TRUE;
	}
	case LF_ONLINE_OPCODE_PVP_RATINGS: {
		g_autoptr(GVariant) mine = NULL;
		g_autoptr(GVariant) table = NULL;
		g_autoptr(GVariant) tally = NULL;
		g_autoptr(GVariant) titles = NULL;
		GVariantIter iter;
		guint32 number;
		const gchar *season;
		gint64 ends;
		const gchar *bracket;
		const gchar *name;
		const gchar *title;
		guint32 a;
		guint32 b;
		guint32 c;
		guint32 d;

		g_variant_get(payload, "(u&sx@a(suu)@a(ssuuuu)@(uuuuuuuu)@as)", &number, &season, &ends,
		              &mine, &table, &tally, &titles);
		(void)number;
		(void)ends;
		if (!text_ok(season, 64) || g_variant_n_children(mine) > 8 ||
		    g_variant_n_children(table) > LF_PVP_MAX_STANDINGS ||
		    g_variant_n_children(titles) > LF_PVP_MAX_TITLES)
			return FALSE;
		g_variant_iter_init(&iter, mine);
		while (g_variant_iter_next(&iter, "(&suu)", &bracket, &a, &b))
			if (!mode_ok(bracket))
				return FALSE;
		g_variant_iter_init(&iter, table);
		while (g_variant_iter_next(&iter, "(&s&suuuu)", &bracket, &name, &a, &b, &c, &d))
			if (!mode_ok(bracket) || !text_ok(name, LF_ONLINE_MAX_DISPLAY_NAME * 2))
				return FALSE;
		g_variant_iter_init(&iter, titles);
		while (g_variant_iter_next(&iter, "&s", &title))
			if (!text_ok(title, 96) || title[0] == '\0')
				return FALSE;
		return TRUE;
	}
	default:
		return FALSE;
	}
}

/* ------------------------------------------------------------------ */
/* The client's view                                                  */

struct _LfOnlinePvp {
	GObject         parent_instance;
	LfOnlineClient *client;      /* weak: the client owns its view */
	gulong          message_id;
	gulong          state_id;
	GVariant       *state;
	GVariant       *scoreboard;
	GVariant       *ratings;
	gchar          *queue_mode;
	gchar          *room;
	gchar          *opponent;
	LfPvpPhase      phase;
	LfPvpDuelPhase  duel;
	guint           team;
	guint           scores[LF_PVP_TEAMS];
	gboolean        wild;
};

G_DEFINE_FINAL_TYPE(LfOnlinePvp, lf_online_pvp, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	SIGNAL_EVENT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
clear_view(LfOnlinePvp *self)
{
	g_clear_pointer(&self->state, g_variant_unref);
	g_clear_pointer(&self->scoreboard, g_variant_unref);
	g_clear_pointer(&self->ratings, g_variant_unref);
	g_clear_pointer(&self->queue_mode, g_free);
	g_clear_pointer(&self->room, g_free);
	g_clear_pointer(&self->opponent, g_free);
	self->phase = LF_PVP_PHASE_NONE;
	self->duel = LF_PVP_DUEL_NONE;
	self->team = 0;
	self->scores[0] = 0;
	self->scores[1] = 0;
	self->wild = FALSE;
}

static gchar *
dup_or_null(const gchar *text)
{
	return text != NULL && text[0] != '\0' ? g_strdup(text) : NULL;
}

static void
read_state(
	LfOnlinePvp *self,
	GVariant    *payload
){
	const gchar *queue;
	const gchar *mode;
	const gchar *room;
	const gchar *opponent;
	guint32 waited;
	guint64 match;
	guint8 team;
	guint8 phase;
	guint32 left;
	guint8 duel;

	g_variant_get(payload, "(&sut&s&syyuuu&sy@a(yyyddd))", &queue, &waited, &match, &mode, &room,
	              &team, &phase, &left, &self->scores[0], &self->scores[1], &opponent, &duel, NULL);
	(void)waited;
	(void)match;
	(void)mode;
	(void)left;
	g_free(self->queue_mode);
	self->queue_mode = dup_or_null(queue);
	g_free(self->room);
	self->room = dup_or_null(room);
	g_free(self->opponent);
	self->opponent = dup_or_null(opponent);
	self->team = team;
	self->phase = (LfPvpPhase)phase;
	self->duel = (LfPvpDuelPhase)duel;
	g_clear_pointer(&self->state, g_variant_unref);
	self->state = g_variant_ref(payload);
}

static void
on_message(
	LfOnlineClient *client,
	guint           opcode,
	GVariant       *payload,
	gpointer        user_data
){
	LfOnlinePvp *self;

	(void)client;
	self = LF_ONLINE_PVP(user_data);
	switch ((LfOnlineOpcode)opcode) {
	case LF_ONLINE_OPCODE_PVP_STATE:
		read_state(self, payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_PVP_SCOREBOARD:
		g_clear_pointer(&self->scoreboard, g_variant_unref);
		self->scoreboard = g_variant_ref(payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_PVP_RATINGS:
		g_clear_pointer(&self->ratings, g_variant_unref);
		self->ratings = g_variant_ref(payload);
		g_signal_emit(self, signals[SIGNAL_CHANGED], 0, opcode);
		break;
	case LF_ONLINE_OPCODE_PVP_EVENT: {
		guint8 kind;
		const gchar *name;
		const gchar *text;
		gint32 number;

		g_variant_get(payload, "(y&s&si)", &kind, &name, &text, &number);
		if (kind == LF_PVP_EVENT_WILD)
			self->wild = number != 0;
		g_signal_emit(self, signals[SIGNAL_EVENT], 0, (gint)kind, name, text, (gint)number);
		break;
	}
	default:
		break;
	}
}

static void
on_state(
	LfOnlineClient *client,
	gint            state,
	gpointer        user_data
){
	(void)client;
	/* a new session starts with nothing: the server tells it again */
	if (state != LF_ONLINE_STATE_ONLINE)
		clear_view(LF_ONLINE_PVP(user_data));
}

static void
lf_online_pvp_dispose(GObject *object)
{
	LfOnlinePvp *self;

	self = LF_ONLINE_PVP(object);
	if (self->client != NULL) {
		g_clear_signal_handler(&self->message_id, self->client);
		g_clear_signal_handler(&self->state_id, self->client);
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
		self->client = NULL;
	}
	G_OBJECT_CLASS(lf_online_pvp_parent_class)->dispose(object);
}

static void
lf_online_pvp_finalize(GObject *object)
{
	clear_view(LF_ONLINE_PVP(object));
	G_OBJECT_CLASS(lf_online_pvp_parent_class)->finalize(object);
}

static void
lf_online_pvp_class_init(LfOnlinePvpClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_online_pvp_dispose;
	object_class->finalize = lf_online_pvp_finalize;

	/* LfOnlinePvp::changed (guint opcode) */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
	/* LfOnlinePvp::event (kind, name, text, number) */
	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                     0, NULL, NULL, NULL, G_TYPE_NONE, 4, G_TYPE_INT,
	                                     G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT);
}

static void
lf_online_pvp_init(LfOnlinePvp *self)
{
	self->phase = LF_PVP_PHASE_NONE;
	self->duel = LF_PVP_DUEL_NONE;
}

LfOnlinePvp *
lf_online_pvp_get_for_client(LfOnlineClient *client)
{
	LfOnlinePvp *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = (LfOnlinePvp *)g_object_get_data(G_OBJECT(client), PVP_KEY);
	if (self != NULL)
		return self;
	self = (LfOnlinePvp *)g_object_new(LF_TYPE_ONLINE_PVP, NULL);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->message_id = g_signal_connect(client, "message", G_CALLBACK(on_message), self);
	self->state_id = g_signal_connect(client, "state-changed", G_CALLBACK(on_state), self);
	/* the client owns its view: it goes when the client goes */
	g_object_set_data_full(G_OBJECT(client), PVP_KEY, self, g_object_unref);
	return self;
}

gboolean
lf_online_pvp_command(
	LfOnlinePvp  *self,
	LfPvpCommand  command,
	const gchar  *target,
	const gchar  *text,
	guint         number
){
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), FALSE);

	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	return lf_online_client_send(self->client, LF_ONLINE_OPCODE_PVP,
	                             g_variant_new("(yssu)", (guint8)command, target != NULL ? target : "",
	                                           text != NULL ? text : "", (guint32)number));
}

GVariant *
lf_online_pvp_get_state(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->state != NULL ? g_variant_ref(self->state) : NULL;
}

GVariant *
lf_online_pvp_get_scoreboard(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->scoreboard != NULL ? g_variant_ref(self->scoreboard) : NULL;
}

GVariant *
lf_online_pvp_get_ratings(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->ratings != NULL ? g_variant_ref(self->ratings) : NULL;
}

const gchar *
lf_online_pvp_get_queue_mode(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->queue_mode;
}

const gchar *
lf_online_pvp_get_match_room(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->room;
}

LfPvpPhase
lf_online_pvp_get_phase(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), LF_PVP_PHASE_NONE);
	return self->phase;
}

LfPvpDuelPhase
lf_online_pvp_get_duel_phase(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), LF_PVP_DUEL_NONE);
	return self->duel;
}

const gchar *
lf_online_pvp_get_duel_opponent(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), NULL);
	return self->opponent;
}

guint
lf_online_pvp_get_team(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), 0);
	return self->team;
}

gboolean
lf_online_pvp_get_scores(
	LfOnlinePvp *self,
	guint       *out_first,
	guint       *out_second
){
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), FALSE);
	g_return_val_if_fail(out_first != NULL && out_second != NULL, FALSE);

	*out_first = self->scores[0];
	*out_second = self->scores[1];
	return self->room != NULL;
}

gboolean
lf_online_pvp_is_wild(LfOnlinePvp *self)
{
	g_return_val_if_fail(LF_IS_ONLINE_PVP(self), FALSE);
	return self->wild;
}
