/*
 * lf-server-pvp.c - player against player on the realm
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  Every realm tick, after the shared world ran its
 * rooms (lf_server_world_tick()):
 *
 *   duels      challenges run out; accepted duels count down, then
 *              run until one player yields (the blow that would fell
 *              them leaves one point), gives up, flees the duel's
 *              ground, leaves, or the time runs out (a draw)
 *   wild       players entering a room of pvp-wild-zones are told and
 *              protected for pvp-protect-seconds (again after standing
 *              up); outside each other's group they may fight; a kill
 *              gives honour, never twice for the same victim within
 *              pvp-honor-repeat-seconds
 *   queues     once a second each mode's tickets (whole parties) are
 *              matched into two sides (LrgMmoMatchmaker's team matches;
 *              the rating spread widens while a queue waits); a queue
 *              that waited pvp-bot-fill-seconds is filled with bots
 *   matches    forming (the players enter the match room, the first
 *              arrival anchors the map), the countdown (everyone at full
 *              health at the bases), running (the mode's rules), over
 *              (the scoreboard, honour, ratings, then everyone leaves)
 *   seasons    when the season's end passed: champions, rewards, the
 *              history, the next season
 *
 * A match's map is laid out around its anchor: the first player's
 * arrival, which is every client's own start marker of the map's
 * interior; the server has no geometry, so bases, flags, nodes, gates
 * and the banner are points at fixed offsets from it (the table
 * below).
 *
 * The blows are the shared world's (lf_server_world_strike_player());
 * this file decides who may strike whom and keeps every fight's score.
 */

#include "librefall.h"
#include "online/lf-server-world-private.h"
#include "online/lf-server-pvp-private.h"
#include "online/lf-server-bots-private.h"
#include "online/lf-pvp-map-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* matchmaking runs this often (seconds) */
#define MATCH_EVERY (1.0)

/* a match's players hear its state this often (seconds) */
#define STATE_EVERY (1.0)

/* the record is written this often when it changed (seconds) */
#define SAVE_EVERY (5.0)

/* a queue's rating spread widens by this much per second waited */
#define SPREAD_GROWTH (5u)

/* how near a fighter must stand to a flag, a node or the banner */
#define FLAG_RADIUS (2.5)
#define NODE_RADIUS (4.0)
#define BANNER_RADIUS (3.0)

/* a node changes hands after this long held by one side alone */
#define NODE_CAPTURE_SECONDS (5.0)

/* a dropped flag goes home by itself after this long */
#define FLAG_RETURN_SECONDS (30.0)

/* a duellist further than this many duel ranges from the duel's middle fled */
#define DUEL_FLEE_FACTOR (2.0)

/* the placeholders a bot-filled queue gets before the bots are made */
#define PLACEHOLDER_PREFIX "pvpbot-"

/* the ended seasons the record keeps */
#define MAX_HISTORY (32)

/* the season section of the "pvp" record */
#define SECTION "season"

/* ------------------------------------------------------------------ */
/* The maps                                                           */

typedef struct {
	LfPvpObjectiveKind kind;
	gint               team;      /* whose (-1: nobody's, a node) */
	gdouble            at[3];     /* offset from the anchor */
} MapPoint;

typedef struct {
	const gchar *nick;
	const gchar *name;
	gdouble      spawn[LF_PVP_TEAMS][3];
	MapPoint     points[8];
	guint        n_points;
	gboolean     floor_laid;  /* the gaps unit G5: laid out on the hall's real floor */
} PvpMap;

/*
 * The maps' points, in world units from the anchor (every client's
 * start marker of the map's interior): a small hall's worth.  Side 0
 * attacks in the siege; the gates and the banner are side 1's.
 */
static const PvpMap maps[] = {
	{ "arena", "The Pit",
	  { { -6.0, 0.0, 0.0 }, { 6.0, 0.0, 0.0 } },
	  { { LF_PVP_OBJECTIVE_BASE, 0, { -6.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_BASE, 1, { 6.0, 0.0, 0.0 } } }, 2, FALSE },
	{ "capture-the-flag", "Two Banners",
	  { { -12.0, 0.0, 0.0 }, { 12.0, 0.0, 0.0 } },
	  { { LF_PVP_OBJECTIVE_BASE, 0, { -12.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_BASE, 1, { 12.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_FLAG, 0, { -13.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_FLAG, 1, { 13.0, 0.0, 0.0 } } }, 4, FALSE },
	{ "resource-control", "The Three Wells",
	  { { -12.0, 0.0, 0.0 }, { 12.0, 0.0, 0.0 } },
	  { { LF_PVP_OBJECTIVE_BASE, 0, { -12.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_BASE, 1, { 12.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_NODE, -1, { 0.0, 0.0, -7.0 } },
	    { LF_PVP_OBJECTIVE_NODE, -1, { 0.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_NODE, -1, { 0.0, 0.0, 7.0 } } }, 5, FALSE },
	{ "iliac-siege", "The Iliac Bay Siege",
	  { { -12.0, 0.0, 0.0 }, { 10.0, 0.0, 0.0 } },
	  { { LF_PVP_OBJECTIVE_BASE, 0, { -12.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_BASE, 1, { 10.0, 0.0, 0.0 } },
	    { LF_PVP_OBJECTIVE_GATE, 1, { -4.0, 0.0, -3.0 } },
	    { LF_PVP_OBJECTIVE_GATE, 1, { -4.0, 0.0, 3.0 } },
	    { LF_PVP_OBJECTIVE_BANNER, 1, { 8.0, 0.0, 0.0 } } }, 5, FALSE }
};

static const PvpMap *
map_find(const gchar *nick)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(maps); i++)
		if (g_strcmp0(maps[i].nick, nick) == 0)
			return &maps[i];
	return NULL;
}

/* ------------------------------------------------------------------ */
/* State                                                              */

static const PvpMap *map_for(LfServerPvp *self, const gchar *nick);

typedef struct {
	LfPvpObjectiveKind kind;
	gint               team;      /* whose; a node's owner (-1: nobody) */
	gdouble            home[3];
	gdouble            pos[3];
	guint              state;     /* a flag's LF_PVP_FLAG_*, a gate's health % */
	gchar             *carrier;   /* a flag's */
	gdouble            timer;     /* a dropped flag's, a node's or the banner's progress */
	gint               claimer;   /* the side taking a node or the banner (-1) */
	guint              health;    /* a gate's */
	guint64            entity;    /* a gate's replicated object */
} Objective;

typedef struct {
	gchar    *account;
	gchar    *name;
	guint     team;
	gboolean  bot;
	gboolean  arrived;
	gboolean  left;
	gint64    gone_us;      /* disconnected at (0: here) */
	gboolean  dead;         /* fell in an arena: waits for the end */
	guint     kills;
	guint     deaths;
	guint     damage;
	guint     healing;
	guint     objectives;
	guint     honor;
	gint      rating_change;
	guint     rating_before;
	guint     level;
	gdouble   swing;        /* a bot's next blow at a gate (seconds) */
	/* the gaps unit G5: a bot's dodges and kiting against players */
	gdouble   dodge_wait;   /* seconds to its next sidestep */
	gdouble   dodge_left;   /* seconds of the sidestep left */
	gint      dodge_side;   /* -1 left, 1 right */
	gboolean  kiting;
} Fighter;

typedef struct {
	guint64       id;
	LfPvpMode     mode;
	const PvpMap *map;
	gchar        *room;
	LfPvpPhase    phase;
	gdouble       phase_left;
	gdouble       elapsed;
	GPtrArray    *fighters;   /* Fighter* */
	guint         score[LF_PVP_TEAMS];
	gboolean      anchored;
	gdouble       anchor[3];
	gdouble       spawn[LF_PVP_TEAMS][3]; /* the gaps unit G5: the bases' offsets as checked */
	Objective     objectives[LF_PVP_MAX_OBJECTIVES];
	guint         n_objectives;
	gint          winner;     /* -1 undecided, 0 or 1, 2 a draw */
	gboolean      rated;
	gboolean      has_bots;
	gdouble       points_clock;
	gdouble       state_clock;
} Match;

typedef struct {
	gchar          *first;    /* the challenger */
	gchar          *second;
	gchar          *room;
	LfPvpDuelPhase  phase;    /* ASKED, COUNTDOWN or FIGHTING */
	gdouble         left;
	gdouble         center[3];
} Duel;

typedef struct {
	gchar      *account;
	gboolean    block_duels;
	gchar      *queue_mode;
	gint64      queued_us;
	guint64     match;
	gint64      protected_until_us;
	gchar      *room;
	gboolean    wild;
	GHashTable *honored;      /* victim -> gint64* (Unix s) */
	GHashTable *declined;     /* player -> gint64* (µs): no new challenge before */
} Player;

struct _LfServerPvp {
	GObject           parent_instance;
	LfServer         *server;      /* borrowed: the server owns its PvP */
	LrgMmoMatchmaker *queue;
	LrgMmoSeason     *seasons;
	GHashTable       *players;     /* account -> Player* */
	GHashTable       *deserters;   /* account -> gint64* (Unix s; stored) */
	GHashTable       *blocks;      /* accounts refusing every duel (stored) */
	GHashTable       *layouts;     /* map nick -> PvpMap* laid out on real floor */
	guint             points_checked; /* the gaps unit G5: fixed points moved or refused */
	guint             dodges;         /* the gaps unit G5: bots' sidesteps against players */
	guint             kites;          /* ... and their backing off */
	guint             detours;        /* ... and their ways round a shut gate */
	GHashTable       *matches;     /* guint64* id -> Match* */
	GPtrArray        *duels;       /* Duel* (challenges too) */
	guint             season;
	gint64            season_started;
	gint64            season_ends;
	guint64           next_match;
	guint64           next_placeholder;
	GVariant         *history;     /* aa{sv} */
	gdouble           match_clock;
	gdouble           save_clock;
	gboolean          dirty;
	gboolean          loaded;
};

G_DEFINE_FINAL_TYPE(LfServerPvp, lf_server_pvp, G_TYPE_OBJECT)

enum {
	SIGNAL_MATCH_STARTED,
	SIGNAL_MATCH_ENDED,
	SIGNAL_DUEL_ENDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void match_finish(LfServerPvp *self, Match *m, gint winner, const gchar *why);
static void send_state(LfServerPvp *self, const gchar *account);
static void fighter_leave(LfServerPvp *self, Match *m, Fighter *f, const gchar *why, gboolean deserter);

/* ------------------------------------------------------------------ */
/* Small things                                                       */

static LfServerConfig *
config(LfServerPvp *self)
{
	return lf_server_get_config(self->server);
}

static LfServerWorld *
world(LfServerPvp *self)
{
	return lf_server_get_world(self->server);
}

static gint64
now_us(LfServerPvp *self)
{
	return lf_server_world_now_us(world(self));
}

static gint64
now_unix(LfServerPvp *self)
{
	return lf_server_world_now_unix(world(self));
}

static gboolean
enabled(LfServerPvp *self)
{
	return lf_server_config_get_pvp_enabled(config(self));
}

static gdouble
flat(
	const gdouble *a,
	const gdouble *b
){
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static const gchar *
display(
	LfServerPvp *self,
	const gchar *account
){
	const gchar *name;

	name = lf_server_get_player_display_name(self->server, account);
	return name != NULL ? name : account;
}

static void
send_event(
	LfServerPvp    *self,
	const gchar    *account,
	LfPvpEventKind  kind,
	const gchar    *name,
	const gchar    *text,
	gint            number
){
	if (account == NULL || lf_server_get_player_display_name(self->server, account) == NULL)
		return;
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_PVP_EVENT,
	               g_variant_new("(yssi)", (guint8)kind, name != NULL ? name : "",
	                             text != NULL ? text : "", (gint32)number));
}

static void
refuse(
	LfServerPvp *self,
	const gchar *account,
	const gchar *why
){
	send_event(self, account, LF_PVP_EVENT_REFUSED, NULL, why, 0);
}

static void
player_free(gpointer data)
{
	Player *p;

	p = (Player *)data;
	g_free(p->account);
	g_free(p->queue_mode);
	g_free(p->room);
	g_hash_table_unref(p->honored);
	g_hash_table_unref(p->declined);
	g_free(p);
}

static Player *
player_get(
	LfServerPvp *self,
	const gchar *account
){
	Player *p;

	p = (Player *)g_hash_table_lookup(self->players, account);
	if (p != NULL)
		return p;
	p = g_new0(Player, 1);
	p->account = g_strdup(account);
	p->honored = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	p->declined = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_hash_table_replace(self->players, g_strdup(account), p);
	return p;
}

static void
fighter_free(gpointer data)
{
	Fighter *f;

	f = (Fighter *)data;
	g_free(f->account);
	g_free(f->name);
	g_free(f);
}

static void
match_free(gpointer data)
{
	Match *m;
	guint i;

	m = (Match *)data;
	for (i = 0; i < m->n_objectives; i++)
		g_free(m->objectives[i].carrier);
	g_ptr_array_unref(m->fighters);
	g_free(m->room);
	g_free(m);
}

static void
duel_free(gpointer data)
{
	Duel *d;

	d = (Duel *)data;
	g_free(d->first);
	g_free(d->second);
	g_free(d->room);
	g_free(d);
}

static Match *
match_get(
	LfServerPvp *self,
	guint64      id
){
	return id != 0 ? (Match *)g_hash_table_lookup(self->matches, &id) : NULL;
}

static Fighter *
fighter_find(
	Match       *m,
	const gchar *account
){
	guint i;

	for (i = 0; m != NULL && account != NULL && i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (g_strcmp0(f->account, account) == 0)
			return f;
	}
	return NULL;
}

/* the match @account plays in (and its fighter); NULL without one */
static Match *
match_of(
	LfServerPvp  *self,
	const gchar  *account,
	Fighter     **out
){
	Player *p;
	Match *m;
	Fighter *f;

	if (out != NULL)
		*out = NULL;
	p = account != NULL ? (Player *)g_hash_table_lookup(self->players, account) : NULL;
	m = p != NULL ? match_get(self, p->match) : NULL;
	f = fighter_find(m, account);
	if (f == NULL || f->left)
		return NULL;
	if (out != NULL)
		*out = f;
	return m;
}

/* the duel or challenge @account is part of */
static Duel *
duel_of(
	LfServerPvp *self,
	const gchar *account
){
	guint i;

	for (i = 0; account != NULL && i < self->duels->len; i++) {
		Duel *d;

		d = (Duel *)g_ptr_array_index(self->duels, i);
		if (g_strcmp0(d->first, account) == 0 || g_strcmp0(d->second, account) == 0)
			return d;
	}
	return NULL;
}

static const gchar *
duel_other(
	Duel        *d,
	const gchar *account
){
	return g_strcmp0(d->first, account) == 0 ? d->second : d->first;
}

/* the point of a map offset from the match's anchor */
static void
map_point(
	Match         *m,
	const gdouble *offset,
	gdouble       *out
){
	out[0] = m->anchor[0] + offset[0];
	out[1] = m->anchor[1] + offset[1];
	out[2] = m->anchor[2] + offset[2];
}

static gboolean
in_wild(
	LfServerPvp *self,
	const gchar *room
){
	g_auto(GStrv) zones = NULL;
	const gchar *list;
	guint i;

	list = lf_server_config_get_pvp_wild_zones(config(self));
	if (room == NULL || list == NULL || list[0] == '\0' || g_str_has_prefix(room, LF_PVP_ROOM_PREFIX))
		return FALSE;
	zones = g_strsplit(list, ";", -1);
	for (i = 0; zones[i] != NULL; i++) {
		gchar *zone;
		gsize len;

		zone = g_strstrip(zones[i]);
		len = strlen(zone);
		if (len == 0)
			continue;
		if (zone[len - 1] == '*') {
			if (strncmp(room, zone, len - 1) == 0)
				return TRUE;
		} else if (g_strcmp0(room, zone) == 0) {
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean
same_group(
	LfServerPvp *self,
	const gchar *a,
	const gchar *b
){
	const gchar *leader;

	leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), a);
	return leader != NULL &&
	       g_strcmp0(leader, lf_server_groups_get_leader(lf_server_get_groups(self->server), b)) == 0;
}

static gboolean
alive(
	LfServerPvp *self,
	const gchar *account
){
	LfServerVitals vitals;

	return lf_server_world_get_vitals(world(self), account, &vitals) && !vitals.dead;
}

/* the tally of one change, added to a character */
static void
add_tally(
	LfServerPvp *self,
	const gchar *account,
	guint        honor,
	guint        kills,
	guint        deaths,
	gint         duel,       /* 1 won, -1 lost, 0 none */
	gint         match,      /* 1 won, 2 lost, 3 drawn, 0 none */
	const gchar *why,        /* the honour's reason (nullable) */
	const gchar *title       /* a title to give (nullable) */
){
	g_autoptr(GError) error = NULL;
	LfServerPvpTally delta;

	if (account == NULL || lf_server_account_is_bot(account))
		return;
	memset(&delta, 0, sizeof(delta));
	delta.honor = honor;
	delta.kills = kills;
	delta.deaths = deaths;
	delta.duels_won = duel > 0 ? 1 : 0;
	delta.duels_lost = duel < 0 ? 1 : 0;
	delta.matches_won = match == 1 ? 1 : 0;
	delta.matches_lost = match == 2 ? 1 : 0;
	delta.matches_drawn = match == 3 ? 1 : 0;
	if (!lf_server_world_add_pvp_tally(world(self), account, &delta, title, &error))
		g_warning("online server: pvp tally of %s: %s", account, error->message);
	if (honor > 0)
		send_event(self, account, LF_PVP_EVENT_HONOR, NULL, why != NULL ? why : "", (gint)honor);
}

/*
 * map_for:
 * The map @nick laid out on its hall's real floor when the realm has
 * world data (the room source is an LfServerSessionSource: the same
 * BLOCKS.BSA the clients build the hall from), once per map; else, or
 * when the hall has too little floor, the table's fixed offsets.
 */
static const PvpMap *
map_for(
	LfServerPvp *self,
	const gchar *nick
){
	g_autoptr(GError) error = NULL;
	LfServerRoomSource *source;
	const PvpMap *fixed;
	LfPvpMapLayout layout;
	PvpMap *laid;
	guint i;

	laid = (PvpMap *)g_hash_table_lookup(self->layouts, nick);
	if (laid != NULL)
		return laid;
	fixed = map_find(nick);
	source = lf_server_world_get_room_source(world(self));
	laid = g_new0(PvpMap, 1);
	*laid = *fixed;
	if (source != NULL && LF_IS_SERVER_SESSION_SOURCE(source) &&
	    lf_pvp_map_layout(lf_server_session_source_get_session(LF_SERVER_SESSION_SOURCE(source)), nick, &layout,
	                      NULL, &error)) {
		memcpy(laid->spawn, layout.spawn, sizeof(laid->spawn));
		laid->n_points = MIN(layout.n_points, (guint)G_N_ELEMENTS(laid->points));
		for (i = 0; i < laid->n_points; i++) {
			laid->points[i].kind = layout.points[i].kind;
			laid->points[i].team = layout.points[i].team;
			memcpy(laid->points[i].at, layout.points[i].at, sizeof(laid->points[i].at));
		}
		laid->floor_laid = TRUE;
		g_message("online server: pvp map %s laid out on its hall's floor (%u points)", nick, laid->n_points);
	} else if (source != NULL && LF_IS_SERVER_SESSION_SOURCE(source)) {
		g_warning("online server: pvp map %s keeps its fixed points: %s", nick,
		          error != NULL ? error->message : "no layout");
	}
	g_hash_table_replace(self->layouts, g_strdup(nick), laid);
	return laid;
}

/* ------------------------------------------------------------------ */
/* Seasons                                                            */

static gchar *
season_id(
	guint     season,
	LfPvpMode mode
){
	return g_strdup_printf("s%u-%s", season, lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode));
}

static gint64
season_length(LfServerPvp *self)
{
	guint days;

	days = lf_server_config_get_pvp_season_days(config(self));
	/* 0: a season that never ends (far beyond any server's life) */
	return days == 0 ? (gint64)G_MAXINT32 * 64 : (gint64)days * 86400;
}

/* the season's rated brackets exist (made when missing) */
static gboolean
season_open(
	LfServerPvp  *self,
	GError      **error
){
	LfPvpMode mode;

	for (mode = LF_PVP_MODE_ARENA_2V2; mode <= LF_PVP_MODE_ARENA_5V5; mode++) {
		g_autofree gchar *id = NULL;
		g_autoptr(GError) local = NULL;

		id = season_id(self->season, mode);
		if (lrg_mmo_season_get_window(self->seasons, id, NULL, NULL, NULL, NULL, &local))
			continue;
		if (!g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_FOUND)) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "pvp: season %s: %s", id, local->message);
			return FALSE;
		}
		g_clear_error(&local);
		if (!lrg_mmo_season_create_rated(self->seasons, id, self->season_started,
		                                 self->season_ends, 1000,
		                                 lf_server_config_get_pvp_base_rating(config(self)),
		                                 lf_server_config_get_pvp_rating_k(config(self)), &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_IO, "pvp: season %s: %s", id, local->message);
			return FALSE;
		}
	}
	return TRUE;
}

gboolean
lf_server_pvp_save(
	LfServerPvp  *self,
	GError      **error
){
	GVariantDict section;
	GVariantDict sections;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	g_variant_dict_init(&section, NULL);
	g_variant_dict_insert(&section, "number", "u", (guint32)self->season);
	g_variant_dict_insert(&section, "started", "x", self->season_started);
	g_variant_dict_insert(&section, "ends", "x", self->season_ends);
	g_variant_dict_insert(&section, "next-match", "t", self->next_match);
	g_variant_dict_insert_value(&section, "history", self->history);
	/* v2: the deserters still waiting and the players refusing duels */
	{
		GVariantBuilder deserters;
		GVariantBuilder blocks;
		GHashTableIter iter;
		gpointer key;
		gpointer value;
		gint64 now;

		now = now_unix(self);
		g_variant_builder_init(&deserters, G_VARIANT_TYPE("a(sx)"));
		g_hash_table_iter_init(&iter, self->deserters);
		while (g_hash_table_iter_next(&iter, &key, &value))
			if (*(gint64 *)value > now)
				g_variant_builder_add(&deserters, "(sx)", (const gchar *)key, *(gint64 *)value);
		g_variant_builder_init(&blocks, G_VARIANT_TYPE("as"));
		g_hash_table_iter_init(&iter, self->blocks);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			g_variant_builder_add(&blocks, "s", (const gchar *)key);
		g_variant_dict_insert_value(&section, "deserters", g_variant_builder_end(&deserters));
		g_variant_dict_insert_value(&section, "duel-blocks", g_variant_builder_end(&blocks));
	}
	g_variant_dict_init(&sections, NULL);
	g_variant_dict_insert_value(&sections, SECTION, g_variant_dict_end(&section));
	if (!lf_server_store_save_record(lf_server_get_store(self->server), LF_SERVER_RECORD_PVP, NULL,
	                                 g_variant_dict_end(&sections), error))
		return FALSE;
	self->dirty = FALSE;
	return TRUE;
}

/* the "pvp" record, or a first season */
static gboolean
load_record(
	LfServerPvp  *self,
	GError      **error
){
	g_autoptr(GVariant) record = NULL;
	g_autoptr(GVariant) section = NULL;
	g_autoptr(GVariant) history = NULL;
	g_autoptr(GError) local = NULL;
	guint32 number;

	record = lf_server_store_load_record(lf_server_get_store(self->server), LF_SERVER_RECORD_PVP,
	                                     NULL, &local);
	if (record == NULL && !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	section = record != NULL ? g_variant_lookup_value(record, SECTION, G_VARIANT_TYPE_VARDICT) : NULL;
	if (section == NULL) {
		/* a new realm: the first season starts now */
		self->season = 1;
		self->season_started = now_unix(self);
		self->season_ends = self->season_started + season_length(self);
		self->next_match = 1;
		self->dirty = TRUE;
		return season_open(self, error);
	}
	if (!g_variant_lookup(section, "number", "u", &number) || number == 0 ||
	    !g_variant_lookup(section, "started", "x", &self->season_started) ||
	    !g_variant_lookup(section, "ends", "x", &self->season_ends) ||
	    !g_variant_lookup(section, "next-match", "t", &self->next_match) || self->next_match == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "pvp: the season record is damaged");
		return FALSE;
	}
	self->season = number;
	{
		g_autoptr(GVariant) deserters = NULL;
		g_autoptr(GVariant) blocks = NULL;
		GVariantIter iter;
		const gchar *account;
		gint64 until;

		deserters = g_variant_lookup_value(section, "deserters", G_VARIANT_TYPE("a(sx)"));
		if (deserters != NULL) {
			g_variant_iter_init(&iter, deserters);
			while (g_variant_iter_next(&iter, "(&sx)", &account, &until)) {
				gint64 *stored;

				if (!lf_online_account_is_valid(account))
					continue;
				stored = g_new(gint64, 1);
				*stored = until;
				g_hash_table_replace(self->deserters, g_strdup(account), stored);
			}
		}
		blocks = g_variant_lookup_value(section, "duel-blocks", G_VARIANT_TYPE_STRING_ARRAY);
		if (blocks != NULL) {
			g_variant_iter_init(&iter, blocks);
			while (g_variant_iter_next(&iter, "&s", &account))
				if (lf_online_account_is_valid(account))
					g_hash_table_add(self->blocks, g_strdup(account));
		}
	}
	history = g_variant_lookup_value(section, "history", G_VARIANT_TYPE("aa{sv}"));
	if (history != NULL) {
		g_clear_pointer(&self->history, g_variant_unref);
		self->history = g_steal_pointer(&history);
	}
	return season_open(self, error);
}

gboolean
lf_server_pvp_end_season(
	LfServerPvp  *self,
	GError      **error
){
	GVariantBuilder champions;
	GVariantBuilder history;
	GVariantDict entry;
	GVariantIter iter;
	GVariant *old;
	GHashTableIter players;
	gpointer key;
	LfPvpMode mode;
	guint ended;
	gint64 now;
	guint kept;
	guint skip;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	ended = self->season;
	now = now_unix(self);
	g_variant_builder_init(&champions, G_VARIANT_TYPE("a(ssu)"));

	/* --- the brackets: champions and the season's honour --- */
	for (mode = LF_PVP_MODE_ARENA_2V2; mode <= LF_PVP_MODE_ARENA_5V5; mode++) {
		g_autofree gchar *id = NULL;
		g_autoptr(GVariant) ratings = NULL;
		g_autoptr(GError) local = NULL;
		GVariantIter rows;
		const gchar *account;
		guint32 rating;
		guint32 games;
		gboolean first;

		id = season_id(ended, mode);
		ratings = lrg_mmo_season_ratings(self->seasons, id, &local);
		if (ratings == NULL) {
			g_warning("online server: pvp season %s: %s", id, local->message);
			continue;
		}
		first = TRUE;
		g_variant_iter_init(&rows, ratings);
		while (g_variant_iter_next(&rows, "(&suu)", &account, &rating, &games)) {
			g_autofree gchar *title = NULL;

			if (games == 0)
				continue;
			if (first) {
				title = g_strdup_printf("Arena Champion, season %u (%s)", ended,
				                        lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode) + strlen("arena-"));
				g_variant_builder_add(&champions, "(ssu)",
				                      lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode), account, rating);
				first = FALSE;
			}
			add_tally(self, account, lf_server_config_get_pvp_season_honor(config(self)), 0, 0, 0, 0,
			          "the season's end", title);
		}
	}

	/* --- the history keeps the newest MAX_HISTORY seasons --- */
	g_variant_builder_init(&history, G_VARIANT_TYPE("aa{sv}"));
	kept = (guint)g_variant_n_children(self->history);
	skip = kept + 1 > MAX_HISTORY ? kept + 1 - MAX_HISTORY : 0;
	g_variant_iter_init(&iter, self->history);
	while ((old = g_variant_iter_next_value(&iter)) != NULL) {
		if (skip > 0)
			skip--;
		else
			g_variant_builder_add_value(&history, old);
		g_variant_unref(old);
	}
	g_variant_dict_init(&entry, NULL);
	g_variant_dict_insert(&entry, "number", "u", (guint32)ended);
	g_variant_dict_insert(&entry, "started", "x", self->season_started);
	g_variant_dict_insert(&entry, "ended", "x", now);
	g_variant_dict_insert_value(&entry, "champions", g_variant_builder_end(&champions));
	g_variant_builder_add_value(&history, g_variant_dict_end(&entry));
	g_clear_pointer(&self->history, g_variant_unref);
	self->history = g_variant_ref_sink(g_variant_builder_end(&history));

	/* --- the next season --- */
	self->season = ended + 1;
	self->season_started = now;
	self->season_ends = now + season_length(self);
	if (!season_open(self, error))
		return FALSE;
	self->dirty = TRUE;
	if (!lf_server_pvp_save(self, error))
		return FALSE;
	g_message("online server: pvp season %u ended; season %u begins", ended, self->season);
	g_hash_table_iter_init(&players, self->players);
	while (g_hash_table_iter_next(&players, &key, NULL))
		send_event(self, (const gchar *)key, LF_PVP_EVENT_SEASON, NULL, "", (gint)self->season);
	return TRUE;
}

/* the rating @account queues with for @mode */
static guint
queue_rating(
	LfServerPvp *self,
	const gchar *account,
	LfPvpMode    mode
){
	g_autoptr(GError) error = NULL;
	guint rating;

	if (!lf_pvp_mode_is_arena(mode))
		return lf_server_config_get_pvp_base_rating(config(self));
	rating = lf_server_pvp_get_rating(self, account, mode, NULL, &error);
	return rating != 0 ? rating : lf_server_config_get_pvp_base_rating(config(self));
}

/* ------------------------------------------------------------------ */
/* The state messages                                                 */

static GVariant *
build_state(
	LfServerPvp *self,
	const gchar *account
){
	GVariantBuilder objectives;
	Player *p;
	Match *m;
	Fighter *f;
	Duel *d;
	LfPvpDuelPhase duel_phase;
	const gchar *opponent;
	guint waited;
	guint i;

	p = (Player *)g_hash_table_lookup(self->players, account);
	m = p != NULL ? match_get(self, p->match) : NULL;
	f = fighter_find(m, account);
	if (f == NULL || f->left)
		m = NULL;
	d = duel_of(self, account);
	duel_phase = LF_PVP_DUEL_NONE;
	opponent = "";
	if (d != NULL) {
		opponent = display(self, duel_other(d, account));
		duel_phase = d->phase == LF_PVP_DUEL_ASKED
		             ? (g_strcmp0(d->first, account) == 0 ? LF_PVP_DUEL_ASKED : LF_PVP_DUEL_CHALLENGED)
		             : d->phase;
	}
	waited = 0;
	if (p != NULL && p->queue_mode != NULL)
		waited = (guint)(MAX(now_us(self) - p->queued_us, (gint64)0) / G_USEC_PER_SEC);
	g_variant_builder_init(&objectives, G_VARIANT_TYPE("a(yyyddd)"));
	for (i = 0; m != NULL && m->anchored && i < m->n_objectives; i++) {
		Objective *o;
		guint state;

		o = &m->objectives[i];
		state = o->state;
		if (o->kind == LF_PVP_OBJECTIVE_NODE)
			state = o->team >= 0 ? (guint)o->team + 1 : 0;
		g_variant_builder_add(&objectives, "(yyyddd)", (guint8)o->kind,
		                      (guint8)(o->team >= 0 ? o->team : LF_PVP_TEAMS), (guint8)MIN(state, 255u),
		                      o->pos[0], o->pos[1], o->pos[2]);
	}
	return g_variant_new("(sut@s@syyuuu@sy@a(yyyddd))",
	                     p != NULL && p->queue_mode != NULL ? p->queue_mode : "", (guint32)waited,
	                     m != NULL ? m->id : (guint64)0,
	                     g_variant_new_string(m != NULL ? lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)m->mode) : ""),
	                     g_variant_new_string(m != NULL ? m->room : ""),
	                     (guint8)(f != NULL && m != NULL ? f->team : 0),
	                     (guint8)(m != NULL ? m->phase : LF_PVP_PHASE_NONE),
	                     (guint32)(m != NULL ? MAX(m->phase_left, 0.0) : 0.0),
	                     (guint32)(m != NULL ? m->score[0] : 0), (guint32)(m != NULL ? m->score[1] : 0),
	                     g_variant_new_string(opponent), (guint8)duel_phase,
	                     g_variant_builder_end(&objectives));
}

static void
send_state(
	LfServerPvp *self,
	const gchar *account
){
	if (account == NULL || lf_server_get_player_display_name(self->server, account) == NULL)
		return;
	lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_PVP_STATE, build_state(self, account));
}

static GVariant *
build_scoreboard(Match *m)
{
	GVariantBuilder rows;
	guint winner;
	guint i;

	g_variant_builder_init(&rows, G_VARIANT_TYPE("a(ssyuuuuuui)"));
	for (i = 0; i < m->fighters->len && i < 2 * LF_PVP_MAX_TEAM; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		g_variant_builder_add(&rows, "(ssyuuuuuui)", f->account, f->name, (guint8)f->team, f->kills,
		                      f->deaths, f->damage, f->healing, f->objectives, f->honor,
		                      (gint32)f->rating_change);
	}
	winner = m->winner < 0 ? 0u : (m->winner == 2 ? 3u : (guint)m->winner + 1);
	return g_variant_new("(tsyyuu@a(ssyuuuuuui))", m->id, lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)m->mode),
	                     (guint8)m->phase, (guint8)winner, m->score[0], m->score[1],
	                     g_variant_builder_end(&rows));
}

/* every player of @m who is still with it */
static void
match_broadcast(
	LfServerPvp    *self,
	Match          *m,
	LfPvpEventKind  kind,
	const gchar    *name,
	const gchar    *text,
	gint            number
){
	guint i;

	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->left && !f->bot)
			send_event(self, f->account, kind, name, text, number);
	}
}

static void
match_send_states(
	LfServerPvp *self,
	Match       *m
){
	guint i;

	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->left && !f->bot)
			send_state(self, f->account);
	}
}

static GVariant *
build_ratings(
	LfServerPvp *self,
	const gchar *account,
	const gchar *bracket
){
	g_auto(GStrv) titles = NULL;
	g_autofree gchar *name = NULL;
	GVariantBuilder mine;
	GVariantBuilder table;
	GVariantBuilder title_list;
	LfServerPvpTally tally;
	LfPvpMode mode;
	guint rows;
	guint i;

	memset(&tally, 0, sizeof(tally));
	lf_server_world_get_pvp_tally(world(self), account, &tally, &titles);
	g_variant_builder_init(&mine, G_VARIANT_TYPE("a(suu)"));
	g_variant_builder_init(&table, G_VARIANT_TYPE("a(ssuuuu)"));
	rows = 0;
	for (mode = LF_PVP_MODE_ARENA_2V2; mode <= LF_PVP_MODE_ARENA_5V5; mode++) {
		g_autofree gchar *id = NULL;
		g_autoptr(GVariant) ratings = NULL;
		g_autoptr(GVariant) standings = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *nick;
		GVariantIter iter;
		const gchar *who;
		guint32 rating;
		guint32 games;
		guint per;

		nick = lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode);
		if (bracket != NULL && bracket[0] != '\0' && g_strcmp0(bracket, nick) != 0)
			continue;
		/* read first: the games are written by the call */
		rating = (guint32)lf_server_pvp_get_rating(self, account, mode, &games, &error);
		g_variant_builder_add(&mine, "(suu)", nick, rating, (guint32)games);
		g_clear_error(&error);
		id = season_id(self->season, mode);
		ratings = lrg_mmo_season_ratings(self->seasons, id, NULL);
		standings = lrg_mmo_season_standings(self->seasons, id, NULL);
		if (ratings == NULL)
			continue;
		/* each bracket's best, a fair share of the table */
		per = LF_PVP_MAX_STANDINGS / 3;
		g_variant_iter_init(&iter, ratings);
		for (i = 0; i < per && rows < LF_PVP_MAX_STANDINGS &&
		            g_variant_iter_next(&iter, "(&suu)", &who, &rating, &games); i++) {
			guint32 wins;
			guint32 losses;
			guint32 draws;
			GVariantIter results;
			const gchar *entrant;

			if (games == 0)
				continue;
			wins = losses = draws = 0;
			if (standings != NULL) {
				guint32 w;
				guint32 l;
				guint32 dr;

				g_variant_iter_init(&results, standings);
				while (g_variant_iter_next(&results, "(&suuu)", &entrant, &w, &l, &dr))
					if (g_strcmp0(entrant, who) == 0) {
						wins = w;
						losses = l;
						draws = dr;
					}
			}
			g_variant_builder_add(&table, "(ssuuuu)", nick, display(self, who), rating, wins, losses,
			                      draws);
			rows++;
		}
	}
	g_variant_builder_init(&title_list, G_VARIANT_TYPE("as"));
	for (i = 0; titles != NULL && titles[i] != NULL && i < LF_PVP_MAX_TITLES; i++)
		g_variant_builder_add(&title_list, "s", titles[i]);
	name = g_strdup_printf("Season %u", self->season);
	return g_variant_new("(u@sx@a(suu)@a(ssuuuu)(uuuuuuuu)@as)", (guint32)self->season,
	                     g_variant_new_string(name), self->season_ends, g_variant_builder_end(&mine),
	                     g_variant_builder_end(&table), tally.honor, tally.kills, tally.deaths,
	                     tally.duels_won, tally.duels_lost, tally.matches_won, tally.matches_lost,
	                     tally.matches_drawn, g_variant_builder_end(&title_list));
}

/* ------------------------------------------------------------------ */
/* Who may fight whom                                                 */

typedef enum {
	CONTEXT_NONE,
	CONTEXT_DUEL,
	CONTEXT_MATCH,
	CONTEXT_WILD
} Context;

static Context
fight_context(
	LfServerPvp  *self,
	const gchar  *account,
	const gchar  *other,
	const gchar **why
){
	Duel *d;
	Duel *od;
	Match *m;
	Match *om;
	Fighter *f;
	Fighter *of;
	Player *p;
	Player *op;
	const gchar *room;

	*why = "you cannot fight other players here";
	if (!enabled(self)) {
		*why = "this realm has no fights between players";
		return CONTEXT_NONE;
	}
	if (account == NULL || other == NULL || g_strcmp0(account, other) == 0)
		return CONTEXT_NONE;

	/* --- a duel is between its two players alone --- */
	d = duel_of(self, account);
	od = duel_of(self, other);
	if (d != NULL && d == od && d->phase != LF_PVP_DUEL_ASKED) {
		if (d->phase == LF_PVP_DUEL_FIGHTING)
			return CONTEXT_DUEL;
		*why = "the duel has not begun";
		return CONTEXT_NONE;
	}
	if ((d != NULL && d->phase != LF_PVP_DUEL_ASKED) || (od != NULL && od->phase != LF_PVP_DUEL_ASKED)) {
		*why = "a duel is fought by two alone";
		return CONTEXT_NONE;
	}

	/* --- a match: the two sides while it runs --- */
	m = match_of(self, account, &f);
	om = match_of(self, other, &of);
	if (m != NULL || om != NULL) {
		if (m != om) {
			*why = "you are not in the same match";
			return CONTEXT_NONE;
		}
		if (f->team == of->team) {
			*why = "not your own side";
			return CONTEXT_NONE;
		}
		if (m->phase != LF_PVP_PHASE_RUNNING) {
			*why = "the fight has not begun";
			return CONTEXT_NONE;
		}
		if (f->gone_us != 0 || of->gone_us != 0) {
			*why = "they are not here";
			return CONTEXT_NONE;
		}
		return CONTEXT_MATCH;
	}

	/* --- the wild zone: the same wild room, not of one group --- */
	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || g_strcmp0(room, lf_server_get_player_room(self->server, other)) != 0 ||
	    !in_wild(self, room))
		return CONTEXT_NONE;
	if (same_group(self, account, other)) {
		*why = "not your own group";
		return CONTEXT_NONE;
	}
	op = (Player *)g_hash_table_lookup(self->players, other);
	if (op != NULL && op->protected_until_us > now_us(self)) {
		*why = "they are protected for a while";
		return CONTEXT_NONE;
	}
	p = (Player *)g_hash_table_lookup(self->players, account);
	if (p != NULL && p->protected_until_us > now_us(self)) {
		*why = "you are protected for a while (strike to give it up: /pvp unprotect)";
		return CONTEXT_NONE;
	}
	return CONTEXT_WILD;
}

gboolean
lf_server_pvp_are_enemies(
	LfServerPvp *self,
	const gchar *account,
	const gchar *other
){
	const gchar *why;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	return fight_context(self, account, other, &why) != CONTEXT_NONE && alive(self, other);
}

/* ------------------------------------------------------------------ */
/* Duels                                                              */

static void
duel_end(
	LfServerPvp *self,
	Duel        *d,
	const gchar *winner,
	const gchar *why
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	g_autofree gchar *won = NULL;
	guint index;

	first = g_strdup(d->first);
	second = g_strdup(d->second);
	won = g_strdup(winner);
	if (g_ptr_array_find(self->duels, d, &index))
		g_ptr_array_remove_index(self->duels, index);
	if (won == NULL) {
		send_event(self, first, LF_PVP_EVENT_DUEL_DRAW, display(self, second), why, 0);
		send_event(self, second, LF_PVP_EVENT_DUEL_DRAW, display(self, first), why, 0);
	} else {
		const gchar *loser;

		loser = g_strcmp0(won, first) == 0 ? second : first;
		send_event(self, won, LF_PVP_EVENT_DUEL_WON, display(self, loser), why, 0);
		send_event(self, loser, LF_PVP_EVENT_DUEL_LOST, display(self, won), why, 0);
		add_tally(self, won, 0, 0, 0, 1, 0, NULL, NULL);
		add_tally(self, loser, 0, 0, 0, -1, 0, NULL, NULL);
	}
	send_state(self, first);
	send_state(self, second);
	g_signal_emit(self, signals[SIGNAL_DUEL_ENDED], 0, first, second, won, why);
}

static void
duel_withdraw(
	LfServerPvp *self,
	Duel        *d,
	const gchar *why
){
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	guint index;

	first = g_strdup(d->first);
	second = g_strdup(d->second);
	if (g_ptr_array_find(self->duels, d, &index))
		g_ptr_array_remove_index(self->duels, index);
	send_event(self, first, LF_PVP_EVENT_DUEL_DECLINED, display(self, second), why, 0);
	send_event(self, second, LF_PVP_EVENT_DUEL_DECLINED, display(self, first), why, 0);
	send_state(self, first);
	send_state(self, second);
}

static void
cmd_duel(
	LfServerPvp *self,
	const gchar *account,
	const gchar *target
){
	const gchar *other;
	const gchar *room;
	Player *op;
	Player *p;
	Duel *d;
	gdouble at[3];
	gdouble there[3];
	gint64 *until;

	other = target != NULL && target[0] != '\0' ? lf_server_find_player(self->server, target) : NULL;
	if (other == NULL) {
		refuse(self, account, "nobody of that name plays");
		return;
	}
	if (g_strcmp0(other, account) == 0) {
		refuse(self, account, "you cannot duel yourself");
		return;
	}
	if (duel_of(self, account) != NULL) {
		refuse(self, account, "you have a duel or a challenge already");
		return;
	}
	if (duel_of(self, other) != NULL) {
		refuse(self, account, "they have a duel or a challenge already");
		return;
	}
	if (match_of(self, account, NULL) != NULL || match_of(self, other, NULL) != NULL) {
		refuse(self, account, "no duels in a match");
		return;
	}
	room = lf_server_get_player_room(self->server, account);
	if (room == NULL || g_strcmp0(room, lf_server_get_player_room(self->server, other)) != 0 ||
	    g_str_has_prefix(room, LF_PVP_ROOM_PREFIX) ||
	    !lf_server_get_player_position(self->server, account, at) ||
	    !lf_server_get_player_position(self->server, other, there) ||
	    flat(at, there) > lf_server_config_get_pvp_duel_range(config(self))) {
		refuse(self, account, "too far away to challenge");
		return;
	}
	if (!alive(self, account) || !alive(self, other)) {
		refuse(self, account, "the dead do not duel");
		return;
	}
	op = player_get(self, other);
	if (op->block_duels || g_hash_table_contains(self->blocks, other)) {
		refuse(self, account, "they refuse every duel");
		return;
	}
	/* a declined challenger waits before asking the same player again */
	p = player_get(self, account);
	until = (gint64 *)g_hash_table_lookup(p->declined, other);
	if (until != NULL && *until > now_us(self)) {
		refuse(self, account, "they declined you a moment ago");
		return;
	}
	d = g_new0(Duel, 1);
	d->first = g_strdup(account);
	d->second = g_strdup(other);
	d->room = g_strdup(room);
	d->phase = LF_PVP_DUEL_ASKED;
	d->left = LF_PVP_DUEL_ASK_SECONDS;
	g_ptr_array_add(self->duels, d);
	send_event(self, account, LF_PVP_EVENT_DUEL_ASKED, display(self, other), "", LF_PVP_DUEL_ASK_SECONDS);
	send_event(self, other, LF_PVP_EVENT_DUEL_CHALLENGED, display(self, account), "",
	           LF_PVP_DUEL_ASK_SECONDS);
	send_state(self, account);
	send_state(self, other);
}

static void
cmd_duel_answer(
	LfServerPvp *self,
	const gchar *account,
	const gchar *target,
	gboolean     accept
){
	const gchar *named;
	Duel *d;
	gdouble a[3];
	gdouble b[3];

	d = duel_of(self, account);
	named = target != NULL && target[0] != '\0' ? lf_server_find_player(self->server, target) : NULL;
	if (d == NULL || d->phase != LF_PVP_DUEL_ASKED || g_strcmp0(d->second, account) != 0 ||
	    (named != NULL && g_strcmp0(named, d->first) != 0)) {
		refuse(self, account, "nobody challenged you");
		return;
	}
	if (!accept) {
		Player *p;
		gint64 *until;

		p = player_get(self, d->first);
		until = g_new(gint64, 1);
		*until = now_us(self) + (gint64)LF_PVP_DUEL_ASK_SECONDS * G_USEC_PER_SEC;
		g_hash_table_replace(p->declined, g_strdup(account), until);
		duel_withdraw(self, d, "declined");
		return;
	}
	if (!lf_server_get_player_position(self->server, d->first, a) ||
	    !lf_server_get_player_position(self->server, d->second, b) ||
	    g_strcmp0(lf_server_get_player_room(self->server, d->first), d->room) != 0 ||
	    g_strcmp0(lf_server_get_player_room(self->server, d->second), d->room) != 0) {
		duel_withdraw(self, d, "too far apart");
		return;
	}
	d->phase = LF_PVP_DUEL_COUNTDOWN;
	d->left = LF_PVP_DUEL_COUNTDOWN_SECONDS;
	d->center[0] = (a[0] + b[0]) / 2.0;
	d->center[1] = (a[1] + b[1]) / 2.0;
	d->center[2] = (a[2] + b[2]) / 2.0;
	send_event(self, d->first, LF_PVP_EVENT_DUEL_START, display(self, d->second), "",
	           LF_PVP_DUEL_COUNTDOWN_SECONDS);
	send_event(self, d->second, LF_PVP_EVENT_DUEL_START, display(self, d->first), "",
	           LF_PVP_DUEL_COUNTDOWN_SECONDS);
	send_state(self, d->first);
	send_state(self, d->second);
}

static void
duels_tick(
	LfServerPvp *self,
	gdouble      step
){
	guint i;

	for (i = self->duels->len; i > 0; i--) {
		Duel *d;
		gdouble a[3];
		gdouble b[3];
		gdouble flee;

		d = (Duel *)g_ptr_array_index(self->duels, i - 1);
		d->left -= step;
		switch (d->phase) {
		case LF_PVP_DUEL_ASKED:
			if (d->left <= 0.0)
				duel_withdraw(self, d, "no answer");
			break;
		case LF_PVP_DUEL_COUNTDOWN:
			if (d->left <= 0.0) {
				d->phase = LF_PVP_DUEL_FIGHTING;
				d->left = lf_server_config_get_pvp_duel_seconds(config(self));
				send_state(self, d->first);
				send_state(self, d->second);
			}
			break;
		case LF_PVP_DUEL_FIGHTING:
			/* fleeing the duel's ground, or the room, gives it up */
			flee = lf_server_config_get_pvp_duel_range(config(self)) * DUEL_FLEE_FACTOR;
			if (g_strcmp0(lf_server_get_player_room(self->server, d->first), d->room) != 0 ||
			    !lf_server_get_player_position(self->server, d->first, a) || flat(a, d->center) > flee) {
				duel_end(self, d, d->second, "fled");
				break;
			}
			if (g_strcmp0(lf_server_get_player_room(self->server, d->second), d->room) != 0 ||
			    !lf_server_get_player_position(self->server, d->second, b) || flat(b, d->center) > flee) {
				duel_end(self, d, d->first, "fled");
				break;
			}
			if (d->left <= 0.0)
				duel_end(self, d, NULL, "time");
			break;
		case LF_PVP_DUEL_NONE:
		case LF_PVP_DUEL_CHALLENGED:
		default:
			break;
		}
	}
}

/* ------------------------------------------------------------------ */
/* Queues                                                             */

static void
queue_clear(
	LfServerPvp *self,
	Player      *p
){
	(void)self;
	g_clear_pointer(&p->queue_mode, g_free);
	p->queued_us = 0;
}

/* @account (and every account of its ticket: a party) leaves the queue */
static void
queue_leave(
	LfServerPvp *self,
	const gchar *account,
	const gchar *why,
	const gchar *who
){
	GHashTableIter iter;
	gpointer value;
	Player *p;

	p = (Player *)g_hash_table_lookup(self->players, account);
	if (p == NULL || p->queue_mode == NULL)
		return;
	lrg_mmo_matchmaker_cancel(self->queue, account);
	/* everyone marked queued but no longer in a ticket went with it */
	g_hash_table_iter_init(&iter, self->players);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Player *other;

		other = (Player *)value;
		if (other->queue_mode == NULL || lrg_mmo_matchmaker_is_queued(self->queue, other->account))
			continue;
		queue_clear(self, other);
		send_event(self, other->account, LF_PVP_EVENT_UNQUEUED, who, why, 0);
		send_state(self, other->account);
	}
}

static void
cmd_queue(
	LfServerPvp *self,
	const gchar *account,
	const gchar *mode_nick,
	gboolean     party
){
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) members = NULL;
	g_autoptr(GVariant) entry = NULL;
	GVariantBuilder ticket;
	gint64 *until;
	Player *p;
	gint mode;
	guint size;
	guint i;
	gint64 now;

	if (!enabled(self)) {
		refuse(self, account, "this realm has no fights between players");
		return;
	}
	if (!lf_enum_from_nick(LF_TYPE_PVP_MODE, mode_nick, &mode)) {
		refuse(self, account, "no such fight");
		return;
	}
	if (lf_server_is_player_guest(self->server, account) && lf_pvp_mode_is_arena((LfPvpMode)mode)) {
		refuse(self, account, "guests fight in the battlegrounds only");
		return;
	}
	size = lf_pvp_mode_get_team_size((LfPvpMode)mode,
	                                 lf_server_config_get_pvp_battleground_size(config(self)));
	if (party) {
		const gchar *leader;

		leader = lf_server_groups_get_leader(lf_server_get_groups(self->server), account);
		if (g_strcmp0(leader, account) != 0) {
			refuse(self, account, "only the group's leader queues the group");
			return;
		}
		members = lf_server_groups_list_members(lf_server_get_groups(self->server), account);
	}
	if (members == NULL) {
		members = g_new0(gchar *, 2);
		members[0] = g_strdup(account);
	}
	if (g_strv_length(members) > size) {
		refuse(self, account, "the group is larger than a side");
		return;
	}
	now = now_us(self);
	g_variant_builder_init(&ticket, G_VARIANT_TYPE("a(su)"));
	for (i = 0; members[i] != NULL; i++) {
		const gchar *member;

		member = members[i];
		if (lf_server_account_is_bot(member) ||
		    lf_server_get_player_display_name(self->server, member) == NULL) {
			g_variant_builder_clear(&ticket);
			refuse(self, account, "everyone of the group must be here (and no bots)");
			return;
		}
		until = (gint64 *)g_hash_table_lookup(self->deserters, member);
		if (until != NULL && *until > now_unix(self)) {
			g_autofree gchar *line = NULL;

			g_variant_builder_clear(&ticket);
			line = g_strdup_printf("%s deserted a match and waits %d more seconds",
			                       display(self, member), (gint)(*until - now_unix(self)));
			refuse(self, account, line);
			return;
		}
		if (match_of(self, member, NULL) != NULL || duel_of(self, member) != NULL ||
		    player_get(self, member)->queue_mode != NULL) {
			g_variant_builder_clear(&ticket);
			refuse(self, account, "somebody of the group is busy (a match, a duel or a queue)");
			return;
		}
		g_variant_builder_add(&ticket, "(su)", member, (guint32)queue_rating(self, member, (LfPvpMode)mode));
	}
	/* the matchmaker borrows the ticket: hold the only reference here */
	entry = g_variant_ref_sink(g_variant_builder_end(&ticket));
	if (!lrg_mmo_matchmaker_enqueue_party(self->queue, entry, mode_nick, now, &error)) {
		refuse(self, account, error->message);
		return;
	}
	for (i = 0; members[i] != NULL; i++) {
		p = player_get(self, members[i]);
		g_free(p->queue_mode);
		p->queue_mode = g_strdup(mode_nick);
		p->queued_us = now;
		send_event(self, members[i], LF_PVP_EVENT_QUEUED, display(self, account), mode_nick, 0);
		send_state(self, members[i]);
	}
}

/* ------------------------------------------------------------------ */
/* Matches                                                            */

static Objective *
objective_of(
	Match              *m,
	LfPvpObjectiveKind  kind,
	gint                team
){
	guint i;

	for (i = 0; i < m->n_objectives; i++)
		if (m->objectives[i].kind == kind && (team < 0 || m->objectives[i].team == team))
			return &m->objectives[i];
	return NULL;
}

static guint32
objective_flags(Objective *o)
{
	return (guint32)o->kind | ((guint32)(o->team >= 0 ? o->team + 1 : 0) << 8) |
	       ((guint32)MIN(o->state, 255u) << 16);
}

/* a gate is a replicated object: clients see it and strike it */
static void
publish_gate(
	LfServerPvp *self,
	Match       *m,
	guint        index
){
	g_autoptr(GError) error = NULL;
	LfServerRoom *room;
	Objective *o;
	guint64 entity;

	o = &m->objectives[index];
	room = lf_server_get_room(self->server, m->room);
	if (room == NULL)
		room = lf_server_open_room(self->server, m->room, &error);
	if (room == NULL)
		return;
	entity = lf_server_room_publish(room, 1000 + index, LF_ONLINE_ENTITY_OBJECT,
	                                o->health > 0 ? "gate" : "broken gate", o->pos[0], o->pos[1],
	                                o->pos[2], 0.0, objective_flags(o), &error);
	if (entity != 0)
		o->entity = entity;
}

/* the map laid out around the first arrival */
static void
match_anchor(
	LfServerPvp   *self,
	Match         *m,
	const gdouble *at
){
	gdouble checked[(LF_PVP_MAX_OBJECTIVES + LF_PVP_TEAMS) * 3];
	guint n;
	guint i;
	guint t;
	gint changed;

	m->anchored = TRUE;
	memcpy(m->anchor, at, sizeof(m->anchor));
	memcpy(m->spawn, m->map->spawn, sizeof(m->spawn));
	m->n_objectives = 0;
	for (i = 0; i < m->map->n_points && m->n_objectives < LF_PVP_MAX_OBJECTIVES; i++) {
		const MapPoint *point;
		Objective *o;

		point = &m->map->points[i];
		o = &m->objectives[m->n_objectives++];
		memset(o, 0, sizeof(*o));
		o->kind = point->kind;
		o->team = point->team;
		o->claimer = -1;
		map_point(m, point->at, o->home);
	}

	/*
	 * The gaps unit G5: a map that was not laid out on the hall's real
	 * floor (a realm without world data) keeps the table's fixed offsets;
	 * they are checked against the walk mesh of the hall's plan when it
	 * has one (lf_server_world_check_points()): a point off the floor is
	 * moved onto it, one in a wall or out of the arrival's reach refused
	 * (put at the arrival).
	 */
	if (!m->map->floor_laid) {
		n = 0;
		for (i = 0; i < m->n_objectives; i++, n++)
			memcpy(&checked[n * 3], m->objectives[i].home, 3 * sizeof(gdouble));
		for (t = 0; t < LF_PVP_TEAMS; t++, n++)
			map_point(m, m->spawn[t], &checked[n * 3]);
		changed = lf_server_world_check_points(world(self), m->room, m->anchor, checked, n);
		if (changed > 0) {
			g_message("online server: pvp match %" G_GUINT64_FORMAT ": %d of the map's points moved onto "
			          "the hall's floor or refused", m->id, changed);
			self->points_checked += (guint)changed;
			n = 0;
			for (i = 0; i < m->n_objectives; i++, n++)
				memcpy(m->objectives[i].home, &checked[n * 3], 3 * sizeof(gdouble));
			for (t = 0; t < LF_PVP_TEAMS; t++, n++) {
				m->spawn[t][0] = checked[n * 3] - m->anchor[0];
				m->spawn[t][1] = checked[n * 3 + 1] - m->anchor[1];
				m->spawn[t][2] = checked[n * 3 + 2] - m->anchor[2];
			}
		}
	}

	for (i = 0; i < m->n_objectives; i++) {
		Objective *o;

		o = &m->objectives[i];
		memcpy(o->pos, o->home, sizeof(o->pos));
		if (o->kind == LF_PVP_OBJECTIVE_GATE) {
			o->health = lf_server_config_get_pvp_gate_health(config(self));
			o->state = 100;
			publish_gate(self, m, i);
		}
	}
}

/* a fighter at its side's base (bots placed, players moved) */
static void
fighter_place(
	LfServerPvp *self,
	Match       *m,
	Fighter     *f
){
	gdouble at[3];
	gdouble offset[3];
	guint index;

	if (!m->anchored)
		return;
	/* side by side, a unit apart */
	g_ptr_array_find(m->fighters, f, &index);
	memcpy(offset, m->spawn[f->team], sizeof(offset));
	offset[2] += (gdouble)(index % LF_PVP_MAX_TEAM) - (gdouble)LF_PVP_MAX_TEAM / 2.0;
	offset[2] *= 0.5;
	map_point(m, offset, at);
	if (f->bot)
		lf_server_place_bot(self->server, f->account, m->room, at[0], at[1], at[2], f->team == 0 ? 90.0 : 270.0,
		                    NULL);
	else
		lf_server_teleport_player(self->server, f->account, at[0], at[1], at[2]);
}

/*
 * bot_group_of:
 * A side's @count bots are ceil(@count / LF_PARTY_MAX_MEMBERS) groups of
 * sizes as even as possible (7: 4 and 3); *@position and *@size are the
 * place of the bot @index in its group and that group's size.
 */
static void
bot_group_of(
	guint  count,
	guint  index,
	guint *position,
	guint *size
){
	guint groups;
	guint base;
	guint larger;
	guint start;
	guint g;

	groups = MAX((count + LF_PARTY_MAX_MEMBERS - 1) / LF_PARTY_MAX_MEMBERS, 1u);
	base = count / groups;
	larger = count % groups;
	start = 0;
	for (g = 0; g < groups; g++) {
		guint n;

		n = base + (g < larger ? 1u : 0u);
		if (index < start + n) {
			*position = index - start;
			*size = n;
			return;
		}
		start += n;
	}
	*position = 0;
	*size = 1;
}

/*
 * bot_role:
 * A side's bots, by group (bot_group_of()): the last of each group of two
 * or more is a healer, every third a tank, the others damage.
 */
static LfBotRole
bot_role(
	Match   *m,
	Fighter *bot
){
	guint index;
	guint count;
	guint position;
	guint size;
	guint i;

	index = 0;
	count = 0;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->bot || f->team != bot->team)
			continue;
		if (f == bot)
			index = count;
		count++;
	}
	/* M19 integration: a side of more bots than a group holds is several
	 * groups (bot_group_of()); the last of each group of two or more heals */
	bot_group_of(count, index, &position, &size);
	if (size >= 2 && position == size - 1)
		return LF_BOT_ROLE_HEALER;
	return position % 3 == 2 ? LF_BOT_ROLE_TANK : LF_BOT_ROLE_DAMAGE;
}

/* the bots of a match come once its map is laid out */
static void
match_spawn_bots(
	LfServerPvp *self,
	Match       *m
){
	guint level;
	guint humans;
	guint i;

	/* the bots take the mean level of the players */
	level = 0;
	humans = 0;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->bot) {
			level += f->level;
			humans++;
		}
	}
	level = humans > 0 ? MAX(level / humans, 1u) : 1u;
	for (i = 0; i < m->fighters->len; i++) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *account = NULL;
		Fighter *f;
		gdouble at[3];

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->bot || !g_str_has_prefix(f->account, PLACEHOLDER_PREFIX))
			continue;
		map_point(m, m->spawn[f->team], at);
		account = lf_server_bots_spawn(lf_server_get_bots(self->server), bot_role(m, f), m->room, at, level,
		                               &error);
		if (account == NULL) {
			g_warning("online server: pvp match %" G_GUINT64_FORMAT ": no bot: %s", m->id,
			          error->message);
			f->left = TRUE;
			continue;
		}
		g_free(f->account);
		f->account = g_steal_pointer(&account);
		g_free(f->name);
		f->name = g_strdup(display(self, f->account));
		f->arrived = TRUE;
		f->level = level;
		player_get(self, f->account)->match = m->id;
		lf_bot_set_command(lf_server_bots_get_bot(lf_server_get_bots(self->server), f->account),
		                   LF_BOT_COMMAND_ATTACK);
		fighter_place(self, m, f);
	}
	/* each side's bots are groups of at most LF_PARTY_MAX_MEMBERS (M19
	 * integration: a larger side is several groups, bot_group_of()): each
	 * group's healer heals the others of its group */
	{
		guint t;

		for (t = 0; t < LF_PVP_TEAMS; t++) {
			g_autoptr(GPtrArray) side = NULL;
			g_autoptr(GPtrArray) humans = NULL;
			guint start;

			side = g_ptr_array_new();
			humans = g_ptr_array_new();
			for (i = 0; i < m->fighters->len; i++) {
				Fighter *f;

				f = (Fighter *)g_ptr_array_index(m->fighters, i);
				if (f->bot && !f->left && f->team == t && lf_server_account_is_bot(f->account))
					g_ptr_array_add(side, f->account);
				else if (!f->bot && !f->left && f->team == t)
					g_ptr_array_add(humans, f->account);
			}
			g_ptr_array_add(humans, NULL);
			for (start = 0; start < side->len;) {
				g_autoptr(GPtrArray) group = NULL;
				guint position;
				guint size;
				guint j;

				bot_group_of(side->len, start, &position, &size);
				group = g_ptr_array_new();
				for (j = 0; j < size; j++)
					g_ptr_array_add(group, g_ptr_array_index(side, start + j));
				start += size;
				if (group->len < 2)
					continue;
				g_ptr_array_add(group, NULL);
				if (!lf_server_bots_form_group(lf_server_get_bots(self->server),
				                               (const gchar * const *)group->pdata))
					g_debug("online server: pvp match %" G_GUINT64_FORMAT ": side %u's bots are no group",
					        m->id, t);
				/* the gaps unit G5: the group's healer looks after the side's players too */
				lf_server_bots_set_allies(lf_server_get_bots(self->server),
				                          (const gchar *)g_ptr_array_index(group, 0),
				                          (const gchar * const *)humans->pdata);
			}
		}
	}
}

static void
match_form(
	LfServerPvp *self,
	LfPvpMode    mode,
	GPtrArray   *teams
){
	g_autoptr(GError) error = NULL;
	Match *m;
	guint64 *key;
	guint t;
	guint i;

	m = g_new0(Match, 1);
	m->id = self->next_match++;
	m->mode = mode;
	m->map = map_for(self, lf_pvp_mode_get_map(mode));
	m->room = lf_pvp_room_key(m->map->nick, m->id);
	m->phase = LF_PVP_PHASE_FORMING;
	m->phase_left = lf_server_config_get_pvp_enter_seconds(config(self));
	m->fighters = g_ptr_array_new_with_free_func(fighter_free);
	m->winner = -1;
	self->dirty = TRUE;
	for (t = 0; t < teams->len && t < LF_PVP_TEAMS; t++) {
		GPtrArray *team;

		team = (GPtrArray *)g_ptr_array_index(teams, t);
		for (i = 0; i < team->len; i++) {
			const gchar *account;
			Fighter *f;

			account = (const gchar *)g_ptr_array_index(team, i);
			f = g_new0(Fighter, 1);
			f->account = g_strdup(account);
			f->team = t;
			f->bot = g_str_has_prefix(account, PLACEHOLDER_PREFIX);
			f->name = g_strdup(f->bot ? "bot" : display(self, account));
			if (f->bot) {
				m->has_bots = TRUE;
			} else {
				LfServerVitals vitals;

				f->level = lf_server_world_get_vitals(world(self), account, &vitals) ? vitals.level : 1;
			}
			g_ptr_array_add(m->fighters, f);
		}
	}
	/* a bot-filled arena is a skirmish: nobody's rating moves */
	m->rated = lf_pvp_mode_is_arena(mode) && !m->has_bots;
	key = g_new(guint64, 1);
	*key = m->id;
	g_hash_table_replace(self->matches, key, m);
	if (lf_server_open_room(self->server, m->room, &error) == NULL)
		g_warning("online server: pvp match room %s: %s", m->room, error->message);

	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;
		Player *p;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->bot)
			continue;
		p = player_get(self, f->account);
		queue_clear(self, p);
		p->match = m->id;
		if (m->rated)
			f->rating_before = queue_rating(self, f->account, mode);
		send_event(self, f->account, LF_PVP_EVENT_MATCH_FOUND, m->map->name, m->room, (gint)f->team);
		send_state(self, f->account);
	}
	g_message("online server: pvp match %" G_GUINT64_FORMAT " (%s) formed in %s", m->id,
	          lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode), m->room);
	g_signal_emit(self, signals[SIGNAL_MATCH_STARTED], 0, m->id,
	              lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode), m->room);
}

/* the side's fighters still with the match (here or within the grace) */
static guint
side_present(
	Match    *m,
	guint     team,
	gboolean  living
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->team == team && !f->left && f->arrived && (!living || !f->dead))
			count++;
	}
	return count;
}

static void
match_set_phase(
	LfServerPvp *self,
	Match       *m,
	LfPvpPhase   phase,
	gdouble      seconds
){
	m->phase = phase;
	m->phase_left = seconds;
	m->state_clock = 0.0;
	match_send_states(self, m);
}

/* everyone at full health at the bases: the countdown */
static void
match_countdown(
	LfServerPvp *self,
	Match       *m
){
	guint i;

	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->left || !f->arrived)
			continue;
		lf_server_world_revive(world(self), f->account, TRUE);
		fighter_place(self, m, f);
	}
	match_set_phase(self, m, LF_PVP_PHASE_COUNTDOWN, lf_server_config_get_pvp_countdown_seconds(config(self)));
	match_broadcast(self, m, LF_PVP_EVENT_MATCH_START, m->map->name, "",
	                (gint)lf_server_config_get_pvp_countdown_seconds(config(self)));
}

static void
fighter_leave(
	LfServerPvp *self,
	Match       *m,
	Fighter     *f,
	const gchar *why,
	gboolean     deserter
){
	Player *p;
	guint i;

	if (f->left)
		return;
	f->left = TRUE;
	/* a carried flag falls where its carrier was */
	for (i = 0; i < m->n_objectives; i++) {
		Objective *o;

		o = &m->objectives[i];
		if (o->kind == LF_PVP_OBJECTIVE_FLAG && g_strcmp0(o->carrier, f->account) == 0) {
			g_clear_pointer(&o->carrier, g_free);
			o->state = LF_PVP_FLAG_DROPPED;
			o->timer = FLAG_RETURN_SECONDS;
			match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, f->name, "flag-dropped", o->team);
		}
	}
	match_broadcast(self, m, LF_PVP_EVENT_LEFT, f->name, why, (gint)f->team);
	if (f->bot) {
		lf_server_bots_remove(lf_server_get_bots(self->server), f->account);
	} else {
		p = player_get(self, f->account);
		p->match = 0;
		if (deserter && m->phase != LF_PVP_PHASE_OVER) {
			gint64 *until;
			guint seconds;

			seconds = lf_server_config_get_pvp_deserter_seconds(config(self));
			until = g_new(gint64, 1);
			*until = now_unix(self) + (gint64)seconds;
			g_hash_table_replace(self->deserters, g_strdup(f->account), until);
			self->dirty = TRUE;
			send_event(self, f->account, LF_PVP_EVENT_DESERTER, m->map->name, why, (gint)seconds);
		}
		send_state(self, f->account);
	}
	/* a side with nobody left loses a running match */
	if (m->phase == LF_PVP_PHASE_COUNTDOWN || m->phase == LF_PVP_PHASE_RUNNING) {
		guint a;
		guint b;

		a = side_present(m, 0, FALSE);
		b = side_present(m, 1, FALSE);
		if (a == 0 && b == 0)
			match_finish(self, m, 2, "everyone left");
		else if (a == 0)
			match_finish(self, m, 1, "the other side left");
		else if (b == 0)
			match_finish(self, m, 0, "the other side left");
	}
}

static void
match_finish(
	LfServerPvp *self,
	Match       *m,
	gint         winner,
	const gchar *why
){
	g_autoptr(GVariant) scoreboard = NULL;
	g_autofree gchar *match_id = NULL;
	g_autofree gchar *season = NULL;
	g_autoptr(GPtrArray) first_side = NULL;
	g_autoptr(GPtrArray) second_side = NULL;
	GPtrArray *sides[LF_PVP_TEAMS];
	guint win_honor;
	guint loss_honor;
	guint i;

	if (m->phase == LF_PVP_PHASE_OVER)
		return;
	m->winner = winner;
	m->phase = LF_PVP_PHASE_OVER;
	m->phase_left = lf_server_config_get_pvp_end_seconds(config(self));
	win_honor = lf_server_config_get_pvp_win_honor(config(self));
	loss_honor = lf_server_config_get_pvp_loss_honor(config(self));

	/* --- a rated arena: every player who started it, leavers too --- */
	first_side = g_ptr_array_new();
	second_side = g_ptr_array_new();
	sides[0] = first_side;
	sides[1] = second_side;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->bot)
			g_ptr_array_add(sides[f->team], f->account);
	}
	if (m->rated && sides[0]->len > 0 && sides[1]->len > 0) {
		g_autoptr(GError) error = NULL;

		g_ptr_array_add(sides[0], NULL);
		g_ptr_array_add(sides[1], NULL);
		season = season_id(self->season, m->mode);
		match_id = g_strdup_printf("librefall-pvp-%" G_GUINT64_FORMAT, m->id);
		if (!lrg_mmo_season_record_teams(self->seasons, season, (const gchar * const *)sides[0]->pdata,
		                                 (const gchar * const *)sides[1]->pdata,
		                                 winner == 2 ? 0u : (guint)winner + 1, match_id, now_unix(self),
		                                 &error))
			g_warning("online server: pvp match %" G_GUINT64_FORMAT " not rated: %s", m->id,
			          error->message);
	}

	/* --- every player: the result, honour, the rating's change --- */
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;
		gint result;
		guint honor;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->bot)
			continue;
		result = winner == 2 ? 3 : ((gint)f->team == winner ? 1 : 2);
		/* a leaver earns nothing but keeps the loss of its side */
		honor = f->left ? 0 : (result == 1 ? win_honor : (result == 2 ? loss_honor : (win_honor + loss_honor) / 2));
		f->honor += honor;
		if (m->rated && season != NULL) {
			g_autoptr(GError) error = NULL;
			guint after;

			after = lf_server_pvp_get_rating(self, f->account, m->mode, NULL, &error);
			if (after != 0) {
				f->rating_change = (gint)after - (gint)f->rating_before;
				send_event(self, f->account, LF_PVP_EVENT_RATING, NULL,
				           lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)m->mode), f->rating_change);
			}
		}
		add_tally(self, f->account, honor, 0, 0, 0, result, "the match", NULL);
		if (!f->left)
			send_event(self, f->account, LF_PVP_EVENT_MATCH_OVER, m->map->name, why,
			           result == 3 ? 0 : result);
	}
	/* --- the fallen of an arena stand again --- */
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->left && f->dead) {
			f->dead = FALSE;
			lf_server_world_revive(world(self), f->account, TRUE);
		}
	}
	scoreboard = g_variant_ref_sink(build_scoreboard(m));
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->left && !f->bot)
			lf_server_send_to(self->server, f->account, LF_ONLINE_OPCODE_PVP_SCOREBOARD,
			               scoreboard);
	}
	match_send_states(self, m);
	g_message("online server: pvp match %" G_GUINT64_FORMAT " over: %s (%s)", m->id,
	          winner == 2 ? "draw" : (winner == 0 ? "first side" : "second side"), why);
	g_signal_emit(self, signals[SIGNAL_MATCH_ENDED], 0, m->id,
	              lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)m->mode), winner == 2 ? 0 : winner + 1);
}

/* the match is over and shown: everyone goes */
static void
match_close(
	LfServerPvp *self,
	Match       *m
){
	g_autoptr(GPtrArray) accounts = NULL;
	LfServerRoom *room;
	guint64 id;
	guint i;

	accounts = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->left)
			continue;
		if (f->bot) {
			lf_server_bots_remove(lf_server_get_bots(self->server), f->account);
			continue;
		}
		player_get(self, f->account)->match = 0;
		g_ptr_array_add(accounts, g_strdup(f->account));
	}
	/* the gates leave the room with the match */
	room = lf_server_get_room(self->server, m->room);
	for (i = 0; room != NULL && i < m->n_objectives; i++)
		if (m->objectives[i].kind == LF_PVP_OBJECTIVE_GATE)
			lf_server_room_remove(room, 1000 + i);
	id = m->id;
	g_hash_table_remove(self->matches, &id);
	for (i = 0; i < accounts->len; i++)
		send_state(self, (const gchar *)g_ptr_array_index(accounts, i));
}

/* --- the modes --- */

static gboolean
fighter_position(
	LfServerPvp *self,
	Fighter     *f,
	gdouble     *at
){
	return !f->left && f->gone_us == 0 && alive(self, f->account) &&
	       lf_server_get_player_position(self->server, f->account, at);
}

static void
ctf_tick(
	LfServerPvp *self,
	Match       *m,
	gdouble      step
){
	guint i;
	guint j;

	for (i = 0; i < m->n_objectives; i++) {
		Objective *flag;

		flag = &m->objectives[i];
		if (flag->kind != LF_PVP_OBJECTIVE_FLAG)
			continue;
		/* a carried flag moves with its carrier */
		if (flag->carrier != NULL) {
			Fighter *carrier;
			gdouble at[3];

			carrier = fighter_find(m, flag->carrier);
			if (carrier != NULL && fighter_position(self, carrier, at))
				memcpy(flag->pos, at, sizeof(flag->pos));
			continue;
		}
		if (flag->state == LF_PVP_FLAG_DROPPED) {
			flag->timer -= step;
			if (flag->timer <= 0.0) {
				flag->state = LF_PVP_FLAG_HOME;
				memcpy(flag->pos, flag->home, sizeof(flag->pos));
				match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, "", "flag-returned", flag->team);
				continue;
			}
		}
		for (j = 0; j < m->fighters->len; j++) {
			Fighter *f;
			gdouble at[3];

			f = (Fighter *)g_ptr_array_index(m->fighters, j);
			if (!fighter_position(self, f, at) || flat(at, flag->pos) > FLAG_RADIUS)
				continue;
			if ((gint)f->team == flag->team) {
				/* the own side's touch brings a dropped flag home */
				if (flag->state == LF_PVP_FLAG_DROPPED) {
					flag->state = LF_PVP_FLAG_HOME;
					memcpy(flag->pos, flag->home, sizeof(flag->pos));
					f->objectives++;
					match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, f->name, "flag-returned", flag->team);
					break;
				}
				continue;
			}
			flag->carrier = g_strdup(f->account);
			flag->state = LF_PVP_FLAG_CARRIED;
			match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, f->name, "flag-taken", flag->team);
			break;
		}
	}
	/* --- a carrier at its own flag's stand, with its flag at home, scores --- */
	for (i = 0; i < m->n_objectives; i++) {
		Objective *flag;
		Objective *own;
		Fighter *carrier;
		gdouble at[3];

		flag = &m->objectives[i];
		if (flag->kind != LF_PVP_OBJECTIVE_FLAG || flag->carrier == NULL)
			continue;
		carrier = fighter_find(m, flag->carrier);
		own = carrier != NULL ? objective_of(m, LF_PVP_OBJECTIVE_FLAG, (gint)carrier->team) : NULL;
		if (own == NULL || own->state != LF_PVP_FLAG_HOME || !fighter_position(self, carrier, at) ||
		    flat(at, own->home) > FLAG_RADIUS)
			continue;
		m->score[carrier->team]++;
		carrier->objectives++;
		g_clear_pointer(&flag->carrier, g_free);
		flag->state = LF_PVP_FLAG_HOME;
		memcpy(flag->pos, flag->home, sizeof(flag->pos));
		match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, carrier->name, "flag-captured", (gint)carrier->team);
		match_send_states(self, m);
		if (m->score[carrier->team] >= lf_server_config_get_pvp_flag_captures(config(self))) {
			match_finish(self, m, (gint)carrier->team, "the flags were taken");
			return;
		}
	}
}

/* who stands within @radius of @point: a bit per side, the first of each */
static guint
sides_near(
	LfServerPvp   *self,
	Match         *m,
	const gdouble *point,
	gdouble        radius,
	Fighter      **first
){
	guint sides;
	guint i;

	sides = 0;
	first[0] = NULL;
	first[1] = NULL;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;
		gdouble at[3];

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!fighter_position(self, f, at) || flat(at, point) > radius)
			continue;
		sides |= 1u << f->team;
		if (first[f->team] == NULL)
			first[f->team] = f;
	}
	return sides;
}

static void
resource_tick(
	LfServerPvp *self,
	Match       *m,
	gdouble      step
){
	guint target;
	guint i;
	gint t;

	for (i = 0; i < m->n_objectives; i++) {
		Objective *node;
		Fighter *first[LF_PVP_TEAMS];
		guint sides;
		gint side;

		node = &m->objectives[i];
		if (node->kind != LF_PVP_OBJECTIVE_NODE)
			continue;
		sides = sides_near(self, m, node->pos, NODE_RADIUS, first);
		/* one side alone near a node it does not hold takes it in time */
		side = sides == 1u ? 0 : (sides == 2u ? 1 : -1);
		if (side < 0 || side == node->team) {
			node->claimer = -1;
			node->timer = 0.0;
			continue;
		}
		if (node->claimer != side) {
			node->claimer = side;
			node->timer = 0.0;
		}
		node->timer += step;
		if (node->timer >= NODE_CAPTURE_SECONDS) {
			node->team = side;
			node->claimer = -1;
			node->timer = 0.0;
			first[side]->objectives++;
			match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, first[side]->name, "node-taken", side);
			match_send_states(self, m);
		}
	}
	/* every whole second each held node gives its side a point */
	m->points_clock += step;
	while (m->points_clock >= 1.0) {
		m->points_clock -= 1.0;
		for (i = 0; i < m->n_objectives; i++)
			if (m->objectives[i].kind == LF_PVP_OBJECTIVE_NODE && m->objectives[i].team >= 0)
				m->score[m->objectives[i].team]++;
	}
	target = lf_server_config_get_pvp_resource_target(config(self));
	for (t = 0; t < LF_PVP_TEAMS; t++) {
		if (m->score[t] < target)
			continue;
		if (m->score[1 - t] >= target)
			match_finish(self, m, 2, "both sides gathered enough");
		else
			match_finish(self, m, t, "enough was gathered");
		return;
	}
}

static void
siege_tick(
	LfServerPvp *self,
	Match       *m,
	gdouble      step
){
	Objective *banner;
	Fighter *first[LF_PVP_TEAMS];
	gboolean breach;
	guint sides;
	guint i;

	breach = FALSE;
	for (i = 0; i < m->n_objectives; i++)
		if (m->objectives[i].kind == LF_PVP_OBJECTIVE_GATE && m->objectives[i].health == 0)
			breach = TRUE;
	banner = objective_of(m, LF_PVP_OBJECTIVE_BANNER, -1);
	if (banner == NULL || !breach)
		return;
	/* the attackers hold the banner alone (a defender near stops the clock) */
	sides = sides_near(self, m, banner->pos, BANNER_RADIUS, first);
	if (sides != 1u) {
		banner->timer = MAX(banner->timer - step, 0.0);
	} else {
		banner->timer += step;
	}
	banner->state = (guint)MIN(100.0, banner->timer * 100.0 /
	                                  MAX((gdouble)lf_server_config_get_pvp_siege_hold_seconds(config(self)), 1.0));
	if (banner->timer >= (gdouble)lf_server_config_get_pvp_siege_hold_seconds(config(self)) &&
	    first[0] != NULL) {
		first[0]->objectives++;
		m->score[0]++;
		match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, first[0]->name, "banner-taken", 0);
		match_finish(self, m, 0, "the keep fell");
	}
}

/* the realm's bots of a match: where they go */
/*
 * The gaps unit G5: what a match's bots do against players and gates,
 * as M12's tactics make foes do offline (lf-enemy-tactics: the sidestep
 * and the backing off):
 *
 *   dodge   with a player of the other side within BOT_DODGE_RANGE, a
 *           bot sidesteps BOT_DODGE_STEP units for BOT_DODGE_SECONDS
 *           every 1.5 .. 3 seconds, left or right in turn, then goes on;
 *   kite    a damage dealer or a healer a player of the other side comes
 *           within BOT_KITE_NEAR of backs off (BOT_KITE_STEP units away)
 *           until it stands BOT_KITE_FAR from it, then turns again;
 *   gates   the match's gates are the bots' to see: a bot whose way to
 *           its goal passes a standing gate that is not its goal goes
 *           round it (a broken gate is open ground), and an attacker at
 *           its gate strikes it.
 */

#define BOT_DODGE_RANGE (10.0)
#define BOT_DODGE_STEP (2.5)
#define BOT_DODGE_SECONDS (0.6)
#define BOT_KITE_NEAR (3.0)
#define BOT_KITE_FAR (6.0)
#define BOT_KITE_STEP (5.0)
#define BOT_GATE_RADIUS (2.0)

/* the nearest living, present fighter of the other side of @f; FALSE: none */
static gboolean
nearest_enemy(
	LfServerPvp   *self,
	Match         *m,
	Fighter       *f,
	const gdouble *at,
	gdouble       *out,
	gdouble       *out_distance
){
	gboolean found;
	guint i;

	found = FALSE;
	*out_distance = G_MAXDOUBLE;
	for (i = 0; i < m->fighters->len; i++) {
		LfServerVitals vitals;
		Fighter *other;
		gdouble pos[3];
		gdouble d;

		other = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (other->team == f->team || other->left || !other->arrived || other->dead ||
		    !lf_server_get_player_position(self->server, other->account, pos) ||
		    (lf_server_world_get_vitals(world(self), other->account, &vitals) && vitals.dead))
			continue;
		d = flat(at, pos);
		if (d < *out_distance) {
			*out_distance = d;
			memcpy(out, pos, sizeof(pos));
			found = TRUE;
		}
	}
	return found;
}

/* a dodge or a kite in hand: TRUE when the bot was given its step */
static gboolean
bot_evade(
	LfServerPvp *self,
	Match       *m,
	Fighter     *f,
	LfBot       *bot,
	guint        index,
	gdouble      step
){
	gdouble at[3];
	gdouble enemy[3];
	gdouble d;
	gdouble away[2];
	gfloat point[3];
	LfBotRole role;

	/* set by nearest_enemy(); zeroed for older compilers that cannot see
	 * through the short circuit (the AppImage's Ubuntu gcc) */
	memset(enemy, 0, sizeof(enemy));
	d = 0.0;
	if (!lf_server_get_player_position(self->server, f->account, at) ||
	    !nearest_enemy(self, m, f, at, enemy, &d) || d < 0.01) {
		f->kiting = FALSE;
		return FALSE;
	}
	away[0] = (at[0] - enemy[0]) / d;
	away[1] = (at[2] - enemy[2]) / d;
	role = lf_bot_get_role(bot);

	/* --- kite: a damage dealer or a healer keeps its distance --- */
	if (role != LF_BOT_ROLE_TANK && (d < BOT_KITE_NEAR || (f->kiting && d < BOT_KITE_FAR))) {
		if (!f->kiting)
			self->kites++;
		f->kiting = TRUE;
		point[0] = (gfloat)(at[0] + away[0] * BOT_KITE_STEP);
		point[1] = (gfloat)at[1];
		point[2] = (gfloat)(at[2] + away[1] * BOT_KITE_STEP);
		if (lf_bot_get_command(bot) != LF_BOT_COMMAND_HOLD)
			lf_bot_set_command(bot, LF_BOT_COMMAND_HOLD);
		lf_bot_set_hold_point(bot, point);
		return TRUE;
	}
	f->kiting = FALSE;

	/* --- dodge: a sidestep now and then while a player is near --- */
	if (d > BOT_DODGE_RANGE) {
		f->dodge_left = 0.0;
		return FALSE;
	}
	if (f->dodge_left > 0.0) {
		f->dodge_left -= step;
	} else {
		f->dodge_wait -= step;
		if (f->dodge_wait > 0.0)
			return FALSE;
		/* the next one in 1.5 .. 3 s, the bots of a side out of step */
		f->dodge_wait = 1.5 + 0.5 * (gdouble)((index + self->dodges) % 4);
		f->dodge_left = BOT_DODGE_SECONDS;
		f->dodge_side = f->dodge_side >= 0 ? -1 : 1;
		self->dodges++;
	}
	/* sideways: across the line to the enemy */
	point[0] = (gfloat)(at[0] - away[1] * BOT_DODGE_STEP * (gdouble)f->dodge_side);
	point[1] = (gfloat)at[1];
	point[2] = (gfloat)(at[2] + away[0] * BOT_DODGE_STEP * (gdouble)f->dodge_side);
	if (lf_bot_get_command(bot) != LF_BOT_COMMAND_HOLD)
		lf_bot_set_command(bot, LF_BOT_COMMAND_HOLD);
	lf_bot_set_hold_point(bot, point);
	return TRUE;
}

/* a way to @goal round the standing gates that are not it: @point is
 * changed to the side of the first gate on the way; TRUE when it was */
static gboolean
bot_gate_detour(
	Match         *m,
	const gdouble *at,
	Objective     *goal,
	gfloat        *point
){
	gdouble dir[2];
	gdouble length;
	guint j;

	dir[0] = (gdouble)point[0] - at[0];
	dir[1] = (gdouble)point[2] - at[2];
	length = sqrt(dir[0] * dir[0] + dir[1] * dir[1]);
	if (length < 0.01)
		return FALSE;
	dir[0] /= length;
	dir[1] /= length;
	for (j = 0; j < m->n_objectives; j++) {
		Objective *gate;
		gdouble along;
		gdouble across;
		gdouble rel[2];
		gdouble side;

		gate = &m->objectives[j];
		if (gate == goal || gate->kind != LF_PVP_OBJECTIVE_GATE || gate->health == 0)
			continue;
		rel[0] = gate->pos[0] - at[0];
		rel[1] = gate->pos[2] - at[2];
		along = rel[0] * dir[0] + rel[1] * dir[1];
		across = rel[0] * -dir[1] + rel[1] * dir[0];
		if (along <= 0.0 || along >= length || fabs(across) >= BOT_GATE_RADIUS)
			continue;
		/* round the gate on the side the bot already leans to */
		side = across >= 0.0 ? -1.0 : 1.0;
		point[0] = (gfloat)(gate->pos[0] - dir[1] * side * (BOT_GATE_RADIUS + 1.0));
		point[2] = (gfloat)(gate->pos[2] + dir[0] * side * (BOT_GATE_RADIUS + 1.0));
		return TRUE;
	}
	return FALSE;
}

guint
lf_server_pvp_get_bot_moves(
	LfServerPvp *self,
	guint       *out_kites,
	guint       *out_detours
){
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), 0);
	if (out_kites != NULL)
		*out_kites = self->kites;
	if (out_detours != NULL)
		*out_detours = self->detours;
	return self->dodges;
}

static void
match_steer_bots(
	LfServerPvp *self,
	Match       *m,
	gdouble      step
){
	LfServerBots *bots;
	guint index;
	guint i;

	bots = lf_server_get_bots(self->server);
	index = 0;
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;
		LfBot *bot;
		Objective *goal;
		gfloat point[3];
		gdouble at[3];
		guint j;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->bot || f->left || !f->arrived)
			continue;
		bot = lf_server_bots_get_bot(bots, f->account);
		if (bot == NULL)
			continue;
		/* the gaps unit G5: a player of the other side near: dodge or kite */
		if (m->phase == LF_PVP_PHASE_RUNNING && bot_evade(self, m, f, bot, index, step))
			continue;
		goal = NULL;
		switch (m->mode) {
		case LF_PVP_MODE_CAPTURE_THE_FLAG: {
			Objective *theirs;

			theirs = objective_of(m, LF_PVP_OBJECTIVE_FLAG, 1 - (gint)f->team);
			/* the carrier runs home; every other bot goes for the flag */
			if (theirs != NULL && g_strcmp0(theirs->carrier, f->account) == 0)
				goal = objective_of(m, LF_PVP_OBJECTIVE_FLAG, (gint)f->team);
			else
				goal = theirs;
			break;
		}
		case LF_PVP_MODE_RESOURCE_CONTROL: {
			guint nth;

			nth = index % 3;
			for (j = 0; j < m->n_objectives; j++)
				if (m->objectives[j].kind == LF_PVP_OBJECTIVE_NODE && nth-- == 0)
					goal = &m->objectives[j];
			break;
		}
		case LF_PVP_MODE_SIEGE:
			goal = objective_of(m, LF_PVP_OBJECTIVE_BANNER, -1);
			if (f->team == 0) {
				/* attackers: the first standing gate, then the banner */
				for (j = 0; j < m->n_objectives; j++)
					if (m->objectives[j].kind == LF_PVP_OBJECTIVE_GATE && m->objectives[j].health > 0) {
						goal = &m->objectives[j];
						break;
					}
			}
			break;
		case LF_PVP_MODE_ARENA_2V2:
		case LF_PVP_MODE_ARENA_3V3:
		case LF_PVP_MODE_ARENA_5V5:
		default:
			break;
		}
		index++;
		if (goal == NULL) {
			lf_bot_set_command(bot, LF_BOT_COMMAND_ATTACK);
			continue;
		}
		point[0] = (gfloat)goal->pos[0];
		point[1] = (gfloat)goal->pos[1];
		point[2] = (gfloat)goal->pos[2];
		/* the gaps unit G5: round a standing gate on the way */
		if (lf_server_get_player_position(self->server, f->account, at) && bot_gate_detour(m, at, goal, point))
			self->detours++;
		if (lf_bot_get_command(bot) != LF_BOT_COMMAND_HOLD)
			lf_bot_set_command(bot, LF_BOT_COMMAND_HOLD);
		lf_bot_set_hold_point(bot, point);
		/* an attacker at its standing gate strikes it (the bots see the gates, above) */
		f->swing -= step;
		if (goal->kind == LF_PVP_OBJECTIVE_GATE && goal->health > 0 && f->swing <= 0.0 &&
		    lf_server_get_player_position(self->server, f->account, at) &&
		    flat(at, goal->pos) <= lf_server_config_get_melee_reach(config(self)) * 0.95) {
			f->swing = lf_server_config_get_attack_interval(config(self)) + 0.05;
			lf_server_pvp_attack(self, f->account, goal->entity);
		}
	}
}

static void
match_tick(
	LfServerPvp *self,
	Match       *m,
	gdouble      step
){
	gint64 grace;
	guint i;

	m->phase_left -= step;
	grace = (gint64)lf_server_config_get_pvp_reconnect_seconds(config(self)) * G_USEC_PER_SEC;

	/* --- disconnected fighters past their grace are gone --- */
	for (i = 0; i < m->fighters->len && m->phase != LF_PVP_PHASE_OVER; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (!f->left && f->gone_us != 0 && now_us(self) - f->gone_us >= grace)
			fighter_leave(self, m, f, "disconnected", TRUE);
	}

	/* --- a side with nobody left (it left while the map was gathering) --- */
	if (m->phase == LF_PVP_PHASE_COUNTDOWN || m->phase == LF_PVP_PHASE_RUNNING) {
		guint a;
		guint b;

		a = side_present(m, 0, FALSE);
		b = side_present(m, 1, FALSE);
		if (a == 0 && b == 0)
			match_finish(self, m, 2, "everyone left");
		else if (a == 0)
			match_finish(self, m, 1, "the other side left");
		else if (b == 0)
			match_finish(self, m, 0, "the other side left");
	}

	switch (m->phase) {
	case LF_PVP_PHASE_FORMING: {
		guint waiting;

		waiting = 0;
		for (i = 0; i < m->fighters->len; i++) {
			Fighter *f;

			f = (Fighter *)g_ptr_array_index(m->fighters, i);
			if (!f->left && !f->arrived)
				waiting++;
		}
		if (waiting == 0 && m->anchored) {
			match_countdown(self, m);
			break;
		}
		if (m->phase_left > 0.0)
			break;
		/* the time to come is over: who did not come deserted */
		for (i = 0; i < m->fighters->len; i++) {
			Fighter *f;

			f = (Fighter *)g_ptr_array_index(m->fighters, i);
			if (!f->left && !f->arrived)
				fighter_leave(self, m, f, "never came", TRUE);
		}
		if (side_present(m, 0, FALSE) == 0 && side_present(m, 1, FALSE) == 0) {
			/* nobody came: nothing to decide */
			m->phase = LF_PVP_PHASE_OVER;
			m->winner = 2;
			m->phase_left = 0.0;
		} else if (side_present(m, 0, FALSE) == 0) {
			match_finish(self, m, 1, "the other side never came");
		} else if (side_present(m, 1, FALSE) == 0) {
			match_finish(self, m, 0, "the other side never came");
		} else {
			match_countdown(self, m);
		}
		break;
	}
	case LF_PVP_PHASE_COUNTDOWN:
		if (m->phase_left <= 0.0) {
			match_set_phase(self, m, LF_PVP_PHASE_RUNNING,
			                lf_pvp_mode_is_arena(m->mode)
			                ? lf_server_config_get_pvp_arena_seconds(config(self))
			                : lf_server_config_get_pvp_battleground_seconds(config(self)));
			match_broadcast(self, m, LF_PVP_EVENT_MATCH_START, m->map->name, "", 0);
		}
		break;
	case LF_PVP_PHASE_RUNNING:
		m->elapsed += step;
		switch (m->mode) {
		case LF_PVP_MODE_CAPTURE_THE_FLAG:
			ctf_tick(self, m, step);
			break;
		case LF_PVP_MODE_RESOURCE_CONTROL:
			resource_tick(self, m, step);
			break;
		case LF_PVP_MODE_SIEGE:
			siege_tick(self, m, step);
			break;
		case LF_PVP_MODE_ARENA_2V2:
		case LF_PVP_MODE_ARENA_3V3:
		case LF_PVP_MODE_ARENA_5V5:
		default:
			break;
		}
		if (m->phase != LF_PVP_PHASE_RUNNING)
			break;
		match_steer_bots(self, m, step);
		if (m->phase_left <= 0.0) {
			/* the time ran out: the score decides (the siege: the defenders) */
			if (m->mode == LF_PVP_MODE_SIEGE)
				match_finish(self, m, 1, "the keep held");
			else if (m->score[0] > m->score[1])
				match_finish(self, m, 0, "time");
			else if (m->score[1] > m->score[0])
				match_finish(self, m, 1, "time");
			else
				match_finish(self, m, 2, "time");
		}
		break;
	case LF_PVP_PHASE_OVER:
	case LF_PVP_PHASE_NONE:
	default:
		break;
	}

	/* --- the state now and then (the clocks and the objectives) --- */
	m->state_clock -= step;
	if (m->phase != LF_PVP_PHASE_OVER && m->state_clock <= 0.0) {
		m->state_clock = STATE_EVERY;
		match_send_states(self, m);
	}
}

/* ------------------------------------------------------------------ */
/* Kills                                                              */

/* @victim fell to @killer in context @context */
static void
player_fell(
	LfServerPvp *self,
	const gchar *killer,
	const gchar *victim,
	Context      context
){
	Match *m;
	Fighter *kf;
	Fighter *vf;
	Player *kp;
	guint honor;

	switch (context) {
	case CONTEXT_MATCH:
		m = match_of(self, killer, &kf);
		vf = fighter_find(m, victim);
		if (m == NULL || vf == NULL)
			return;
		kf->kills++;
		vf->deaths++;
		honor = lf_pvp_mode_is_arena(m->mode) ? 0 : lf_server_config_get_pvp_kill_honor(config(self));
		kf->honor += honor;
		add_tally(self, killer, honor, 1, 0, 0, 0, "a kill", NULL);
		add_tally(self, victim, 0, 0, 1, 0, 0, NULL, NULL);
		/* the arena's fallen wait for the end; a battleground's stand again */
		if (lf_pvp_mode_is_arena(m->mode)) {
			vf->dead = TRUE;
			lf_server_world_pvp_died(world(self), victim, killer, -1.0);
		} else {
			lf_server_world_pvp_died(world(self), victim, killer,
			                         (gdouble)lf_server_config_get_pvp_respawn_seconds(config(self)));
		}
		match_broadcast(self, m, LF_PVP_EVENT_KILLED, vf->name, kf->name, (gint)vf->team);
		/* a carrier who falls drops the flag where it fell */
		{
			guint i;

			for (i = 0; i < m->n_objectives; i++) {
				Objective *o;

				o = &m->objectives[i];
				if (o->kind == LF_PVP_OBJECTIVE_FLAG && g_strcmp0(o->carrier, victim) == 0) {
					g_clear_pointer(&o->carrier, g_free);
					o->state = LF_PVP_FLAG_DROPPED;
					o->timer = FLAG_RETURN_SECONDS;
					match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, vf->name, "flag-dropped", o->team);
				}
			}
		}
		if (lf_pvp_mode_is_arena(m->mode)) {
			guint a;
			guint b;

			a = side_present(m, 0, TRUE);
			b = side_present(m, 1, TRUE);
			if (a == 0 && b == 0)
				match_finish(self, m, 2, "both sides fell");
			else if (a == 0)
				match_finish(self, m, 1, "the last of the other side fell");
			else if (b == 0)
				match_finish(self, m, 0, "the last of the other side fell");
		}
		break;
	case CONTEXT_WILD: {
		gint64 *last;
		gint64 now;

		/* the wild's dead stand again as after any death */
		lf_server_world_pvp_died(world(self), victim, killer,
		                         (gdouble)lf_server_config_get_respawn_seconds(config(self)));
		kp = player_get(self, killer);
		now = now_unix(self);
		last = (gint64 *)g_hash_table_lookup(kp->honored, victim);
		honor = 0;
		/* never twice for the same victim within pvp-honor-repeat-seconds */
		if (last == NULL || now - *last >= (gint64)lf_server_config_get_pvp_honor_repeat_seconds(config(self))) {
			honor = lf_server_config_get_pvp_kill_honor(config(self));
			last = g_new(gint64, 1);
			*last = now;
			g_hash_table_replace(kp->honored, g_strdup(victim), last);
		}
		add_tally(self, killer, honor, 1, 0, 0, 0, "a kill in the wild", NULL);
		add_tally(self, victim, 0, 0, 1, 0, 0, NULL, NULL);
		send_event(self, killer, LF_PVP_EVENT_KILLED, display(self, victim), display(self, killer), 0);
		send_event(self, victim, LF_PVP_EVENT_KILLED, display(self, victim), display(self, killer), 0);
		break;
	}
	case CONTEXT_DUEL:
	case CONTEXT_NONE:
	default:
		break;
	}
}

gboolean
lf_server_pvp_attack(
	LfServerPvp *self,
	const gchar *account,
	guint64      entity
){
	const gchar *victim;
	const gchar *why;
	LfServerStrike strike;
	Context context;
	Fighter *f;
	Match *m;
	Player *p;
	guint damage;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	victim = lf_server_find_player_by_entity(self->server, entity);

	/* --- a match's object: a siege gate --- */
	if (victim == NULL) {
		Objective *gate;

		m = match_of(self, account, &f);
		gate = NULL;
		for (i = 0; m != NULL && i < m->n_objectives; i++)
			if (m->objectives[i].kind == LF_PVP_OBJECTIVE_GATE && m->objectives[i].entity == entity)
				gate = &m->objectives[i];
		if (gate == NULL)
			return FALSE;
		if (m->phase != LF_PVP_PHASE_RUNNING) {
			lf_server_world_refuse(world(self), account, "the fight has not begun");
			return TRUE;
		}
		if ((gint)f->team == gate->team) {
			lf_server_world_refuse(world(self), account, "that is your own side's gate");
			return TRUE;
		}
		if (gate->health == 0) {
			lf_server_world_refuse(world(self), account, "the gate is broken already");
			return TRUE;
		}
		strike = lf_server_world_strike_object(world(self), account, gate->pos, "the gate", entity, &damage);
		if (strike != LF_SERVER_STRIKE_HIT)
			return TRUE;
		damage = MIN(damage, gate->health);
		gate->health -= damage;
		f->damage += damage;
		gate->state = (guint)((guint64)gate->health * 100u /
		                      MAX(lf_server_config_get_pvp_gate_health(config(self)), 1u));
		if (gate->health == 0) {
			gate->state = 0;
			f->objectives++;
			match_broadcast(self, m, LF_PVP_EVENT_OBJECTIVE, f->name, "gate-broken", gate->team);
			match_send_states(self, m);
		}
		publish_gate(self, m, (guint)(gate - m->objectives));
		return TRUE;
	}

	/* --- a player: without PvP the world's melee asks the harm guard,
	 * which refuses (U17.5) --- */
	if (!enabled(self))
		return FALSE;
	context = fight_context(self, account, victim, &why);
	if (context == CONTEXT_NONE) {
		lf_server_world_refuse(world(self), account, why);
		return TRUE;
	}
	/* striking in the wild gives one's own protection up */
	p = player_get(self, account);
	if (p->protected_until_us != 0) {
		p->protected_until_us = 0;
		send_event(self, account, LF_PVP_EVENT_PROTECTED, NULL, "", 0);
	}
	strike = lf_server_world_strike_player(world(self), account, victim, context != CONTEXT_DUEL, &damage);
	if (strike == LF_SERVER_STRIKE_REFUSED || strike == LF_SERVER_STRIKE_MISSED)
		return TRUE;
	m = match_of(self, account, &f);
	if (context == CONTEXT_MATCH && f != NULL)
		f->damage += damage;
	if (strike != LF_SERVER_STRIKE_DOWN)
		return TRUE;
	if (context == CONTEXT_DUEL) {
		Duel *d;

		d = duel_of(self, account);
		if (d != NULL)
			duel_end(self, d, account, "yielded");
		return TRUE;
	}
	player_fell(self, account, victim, context);
	return TRUE;
}

/*
 * pvp_harm:
 * U17.5's harm guard (installed by lf_server_pvp_new()): the shots and
 * spells of the world between players (blows come through
 * lf_server_pvp_attack() first) are allowed in a duel's fight (the loser
 * yields), between the sides of a running match and in the wild zone
 * (lethal: the fall is PvP's, see on_player_harmed()); else refused.
 */
static LfServerHarm
pvp_harm(
	LfServerWorld *world,
	const gchar   *attacker,
	const gchar   *victim,
	LfWorldAction  action,
	gpointer       user_data
){
	LfServerPvp *self;
	const gchar *why;
	Context context;
	Player *p;

	(void)world;
	(void)action;
	self = LF_SERVER_PVP(user_data);
	context = fight_context(self, attacker, victim, &why);
	if (context == CONTEXT_NONE)
		return LF_SERVER_HARM_REFUSED;
	/* shooting or casting in the wild gives one's own protection up */
	p = player_get(self, attacker);
	if (p->protected_until_us != 0) {
		p->protected_until_us = 0;
		send_event(self, attacker, LF_PVP_EVENT_PROTECTED, NULL, "", 0);
	}
	return context == CONTEXT_DUEL ? LF_SERVER_HARM_YIELD : LF_SERVER_HARM_LETHAL;
}

/*
 * on_player_harmed:
 * LfServerWorld::player-harmed: what the guard allowed happened.  A
 * match's damage counts; a duel's loser yields; a fall in a match or the
 * wild zone is PvP's (kill credit, honour, the match's respawn or the
 * arena's wait: lf_server_world_pvp_died()), taken before the world's
 * own death.
 */
static void
on_player_harmed(
	LfServerWorld *world,
	const gchar   *attacker,
	const gchar   *victim,
	gint           action,
	guint          damage,
	gboolean       down,
	gpointer       user_data
){
	LfServerPvp *self;
	const gchar *why;
	Context context;
	Fighter *f;
	Match *m;

	(void)world;
	(void)action;
	self = LF_SERVER_PVP(user_data);
	context = fight_context(self, attacker, victim, &why);
	if (context == CONTEXT_MATCH) {
		m = match_of(self, attacker, &f);
		if (m != NULL && f != NULL)
			f->damage += damage;
	}
	if (!down)
		return;
	if (context == CONTEXT_DUEL) {
		Duel *d;

		d = duel_of(self, attacker);
		if (d != NULL)
			duel_end(self, d, attacker, "yielded");
		return;
	}
	if (context != CONTEXT_NONE)
		player_fell(self, attacker, victim, context);
}

/* ------------------------------------------------------------------ */
/* The world's questions                                              */

gboolean
lf_server_pvp_may_enter(
	LfServerPvp  *self,
	const gchar  *account,
	const gchar  *key,
	const gchar **why
){
	guint64 id;
	Match *m;
	Fighter *f;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	*why = NULL;
	if (!lf_pvp_room_key_parse(key, NULL, &id))
		return TRUE;
	m = match_get(self, id);
	f = fighter_find(m, account);
	if (m == NULL || f == NULL || f->left || m->phase == LF_PVP_PHASE_OVER) {
		*why = "that fight is not yours";
		return FALSE;
	}
	return TRUE;
}

void
lf_server_pvp_entered(
	LfServerPvp *self,
	const gchar *account,
	const gchar *key
){
	Player *p;
	Match *m;
	Fighter *f;
	gboolean wild;

	g_return_if_fail(LF_IS_SERVER_PVP(self));

	p = player_get(self, account);
	g_free(p->room);
	p->room = g_strdup(key);

	/* --- the wild zone: told, protected a while --- */
	wild = enabled(self) && in_wild(self, key);
	if (wild != p->wild) {
		p->wild = wild;
		send_event(self, account, LF_PVP_EVENT_WILD, NULL, key, wild ? 1 : 0);
		if (wild) {
			guint seconds;

			seconds = lf_server_config_get_pvp_protect_seconds(config(self));
			p->protected_until_us = now_us(self) + (gint64)seconds * G_USEC_PER_SEC;
			if (seconds > 0)
				send_event(self, account, LF_PVP_EVENT_PROTECTED, NULL, "", (gint)seconds);
		} else {
			p->protected_until_us = 0;
		}
	}

	/* --- a match: arriving, or leaving it --- */
	m = match_get(self, p->match);
	f = fighter_find(m, account);
	if (m == NULL || f == NULL || f->left)
		return;
	if (g_strcmp0(key, m->room) != 0) {
		if (f->arrived && m->phase != LF_PVP_PHASE_OVER)
			fighter_leave(self, m, f, "left the field", TRUE);
		return;
	}
	f->gone_us = 0;
	if (!f->arrived) {
		f->arrived = TRUE;
		if (!m->anchored) {
			gdouble at[3];

			if (lf_server_get_player_position(self->server, account, at)) {
				match_anchor(self, m, at);
				match_spawn_bots(self, m);
			}
		}
	}
	fighter_place(self, m, f);
	send_state(self, account);
}

gboolean
lf_server_pvp_in_fight(
	LfServerPvp *self,
	const gchar *account
){
	Duel *d;
	Match *m;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	d = duel_of(self, account);
	if (d != NULL && d->phase != LF_PVP_DUEL_ASKED)
		return TRUE;
	m = match_of(self, account, NULL);
	return m != NULL && m->phase != LF_PVP_PHASE_OVER;
}

gboolean
lf_server_pvp_may_help(
	LfServerPvp *self,
	const gchar *account,
	const gchar *patient
){
	const gchar *why;
	Context context;
	Match *m;
	Match *pm;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), TRUE);

	if (patient == NULL || g_strcmp0(account, patient) == 0)
		return TRUE;
	context = fight_context(self, account, patient, &why);
	if (context == CONTEXT_DUEL || context == CONTEXT_MATCH)
		return FALSE;
	/* nobody heals into a match from outside, nor out of one */
	m = match_of(self, account, NULL);
	pm = match_of(self, patient, NULL);
	return m == pm;
}

void
lf_server_pvp_note_heal(
	LfServerPvp *self,
	const gchar *account,
	guint        amount
){
	Fighter *f;

	g_return_if_fail(LF_IS_SERVER_PVP(self));

	if (match_of(self, account, &f) != NULL)
		f->healing += amount;
}

gboolean
lf_server_pvp_get_respawn(
	LfServerPvp *self,
	const gchar *account,
	gdouble     *position,
	gboolean    *full
){
	Player *p;
	Match *m;
	Fighter *f;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	*full = FALSE;
	m = match_of(self, account, &f);
	if (m != NULL && m->anchored) {
		map_point(m, m->spawn[f->team], position);
		*full = TRUE;
		return TRUE;
	}
	/* standing again in the wild: protected a while */
	p = (Player *)g_hash_table_lookup(self->players, account);
	if (p != NULL && p->wild) {
		guint seconds;

		seconds = lf_server_config_get_pvp_protect_seconds(config(self));
		p->protected_until_us = now_us(self) + (gint64)seconds * G_USEC_PER_SEC;
		if (seconds > 0)
			send_event(self, account, LF_PVP_EVENT_PROTECTED, NULL, "", (gint)seconds);
	}
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Messages                                                           */

gboolean
lf_server_pvp_handle(
	LfServerPvp *self,
	const gchar *account,
	guint        opcode,
	GVariant    *payload
){
	guint8 command;
	const gchar *target;
	const gchar *text;
	guint32 number;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);

	if (opcode != LF_ONLINE_OPCODE_PVP)
		return FALSE;
	g_variant_get(payload, "(y&s&su)", &command, &target, &text, &number);
	if (!enabled(self) && command != LF_PVP_COMMAND_STATE && command != LF_PVP_COMMAND_RATINGS) {
		refuse(self, account, "this realm has no fights between players");
		return TRUE;
	}
	switch ((LfPvpCommand)command) {
	case LF_PVP_COMMAND_DUEL:
		cmd_duel(self, account, target);
		break;
	case LF_PVP_COMMAND_DUEL_ACCEPT:
		cmd_duel_answer(self, account, target, TRUE);
		break;
	case LF_PVP_COMMAND_DUEL_DECLINE:
		cmd_duel_answer(self, account, target, FALSE);
		break;
	case LF_PVP_COMMAND_DUEL_FORFEIT: {
		Duel *d;

		d = duel_of(self, account);
		if (d == NULL)
			refuse(self, account, "you have no duel");
		else if (d->phase == LF_PVP_DUEL_ASKED)
			duel_withdraw(self, d, g_strcmp0(d->first, account) == 0 ? "withdrawn" : "declined");
		else
			duel_end(self, d, duel_other(d, account), "forfeit");
		break;
	}
	case LF_PVP_COMMAND_DUEL_BLOCK:
		player_get(self, account)->block_duels = number != 0;
		/* kept across restarts (the "pvp" record) */
		if (number != 0)
			g_hash_table_add(self->blocks, g_strdup(account));
		else
			g_hash_table_remove(self->blocks, account);
		self->dirty = TRUE;
		send_event(self, account, LF_PVP_EVENT_REFUSED, NULL,
		           number != 0 ? "you refuse every duel now" : "you accept challenges again", 0);
		break;
	case LF_PVP_COMMAND_QUEUE:
		cmd_queue(self, account, text, number != 0);
		break;
	case LF_PVP_COMMAND_LEAVE_QUEUE: {
		Player *p;

		p = (Player *)g_hash_table_lookup(self->players, account);
		if (p == NULL || p->queue_mode == NULL)
			refuse(self, account, "you are not queued");
		else
			queue_leave(self, account, "left the queue", display(self, account));
		break;
	}
	case LF_PVP_COMMAND_LEAVE_MATCH: {
		Match *m;
		Fighter *f;

		m = match_of(self, account, &f);
		if (m == NULL)
			refuse(self, account, "you are not in a match");
		else
			fighter_leave(self, m, f, "deserted", m->phase != LF_PVP_PHASE_OVER);
		break;
	}
	case LF_PVP_COMMAND_SCOREBOARD: {
		Player *p;
		Match *m;

		p = (Player *)g_hash_table_lookup(self->players, account);
		m = p != NULL ? match_get(self, p->match) : NULL;
		if (m == NULL)
			refuse(self, account, "you are not in a match");
		else
			lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_PVP_SCOREBOARD, build_scoreboard(m));
		break;
	}
	case LF_PVP_COMMAND_RATINGS:
		lf_server_send_to(self->server, account, LF_ONLINE_OPCODE_PVP_RATINGS,
		               build_ratings(self, account, text));
		break;
	case LF_PVP_COMMAND_STATE:
	default:
		send_state(self, account);
		break;
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

/* one mode's queue: a match, maybe with bots */
static void
match_mode(
	LfServerPvp *self,
	LfPvpMode    mode
){
	g_autoptr(GPtrArray) teams = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *nick;
	guint size;
	guint spread;
	gint64 wait;
	gint64 now;

	nick = lf_enum_to_nick(LF_TYPE_PVP_MODE, (gint)mode);
	if (lrg_mmo_matchmaker_get_queued(self->queue, nick) == 0)
		return;
	now = now_us(self);
	size = lf_pvp_mode_get_team_size(mode, lf_server_config_get_pvp_battleground_size(config(self)));
	wait = lrg_mmo_matchmaker_get_oldest_wait(self->queue, nick, now);
	spread = lf_server_config_get_pvp_rating_spread(config(self)) +
	         SPREAD_GROWTH * (guint)MIN(MAX(wait, (gint64)0) / G_USEC_PER_SEC, (gint64)100000);
	teams = lrg_mmo_matchmaker_take_teams(self->queue, nick, size, LF_PVP_TEAMS, spread, now, &error);
	if (teams == NULL) {
		g_warning("online server: pvp queue %s: %s", nick, error->message);
		return;
	}

	/* --- a queue that waited long enough is filled with bots --- */
	if (teams->len == 0 && lf_server_config_get_bots_enabled(config(self)) &&
	    lf_server_config_get_pvp_bot_fill_seconds(config(self)) > 0 &&
	    wait >= (gint64)lf_server_config_get_pvp_bot_fill_seconds(config(self)) * G_USEC_PER_SEC) {
		g_autoptr(GPtrArray) placeholders = NULL;
		guint queued;
		guint rating;
		guint i;

		queued = lrg_mmo_matchmaker_get_queued(self->queue, nick);
		placeholders = g_ptr_array_new_with_free_func(g_free);
		if (queued < 2 * size && lrg_mmo_matchmaker_get_oldest_rating(self->queue, nick, &rating, NULL)) {
			for (i = queued; i < 2 * size; i++) {
				gchar *account;

				account = g_strdup_printf(PLACEHOLDER_PREFIX "%" G_GUINT64_FORMAT, ++self->next_placeholder);
				if (lrg_mmo_matchmaker_enqueue(self->queue, account, nick, rating, now, NULL))
					g_ptr_array_add(placeholders, account);
				else
					g_free(account);
			}
			g_clear_pointer(&teams, g_ptr_array_unref);
			teams = lrg_mmo_matchmaker_take_teams(self->queue, nick, size, LF_PVP_TEAMS, G_MAXUINT32, now,
			                                      NULL);
			/* placeholders not taken never wait */
			for (i = 0; i < placeholders->len; i++)
				lrg_mmo_matchmaker_cancel(self->queue, (const gchar *)g_ptr_array_index(placeholders, i));
		}
	}
	if (teams != NULL && teams->len == LF_PVP_TEAMS)
		match_form(self, mode, teams);
}

void
lf_server_pvp_tick(
	LfServerPvp *self,
	gdouble      step
){
	g_autoptr(GPtrArray) closing = NULL;
	GHashTableIter iter;
	gpointer value;
	guint i;

	g_return_if_fail(LF_IS_SERVER_PVP(self));

	if (!self->loaded)
		return;

	/* --- the season --- */
	if (now_unix(self) >= self->season_ends) {
		g_autoptr(GError) error = NULL;

		if (!lf_server_pvp_end_season(self, &error)) {
			g_warning("online server: pvp season: %s", error->message);
			/* try again in a minute, not every tick */
			self->season_ends = now_unix(self) + 60;
		}
	}
	if (!enabled(self) && g_hash_table_size(self->matches) == 0 && self->duels->len == 0)
		return;

	duels_tick(self, step);

	/* --- matchmaking, once a second --- */
	self->match_clock -= step;
	if (self->match_clock <= 0.0) {
		LfPvpMode mode;

		self->match_clock = MATCH_EVERY;
		for (mode = LF_PVP_MODE_ARENA_2V2; mode <= LF_PVP_MODE_SIEGE; mode++)
			match_mode(self, mode);
		/* tickets the matchmaker let expire */
		g_hash_table_iter_init(&iter, self->players);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Player *p;

			p = (Player *)value;
			if (p->queue_mode != NULL && !lrg_mmo_matchmaker_is_queued(self->queue, p->account)) {
				queue_clear(self, p);
				send_event(self, p->account, LF_PVP_EVENT_UNQUEUED, NULL, "the queue gave up", 0);
				send_state(self, p->account);
			}
		}
	}

	/* --- the matches --- */
	closing = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->matches);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Match *m;

		m = (Match *)value;
		match_tick(self, m, step);
		if (m->phase == LF_PVP_PHASE_OVER && m->phase_left <= 0.0)
			g_ptr_array_add(closing, m);
	}
	for (i = 0; i < closing->len; i++)
		match_close(self, (Match *)g_ptr_array_index(closing, i));

	/* --- the record --- */
	self->save_clock -= step;
	if (self->dirty && self->save_clock <= 0.0) {
		g_autoptr(GError) error = NULL;

		self->save_clock = SAVE_EVERY;
		if (!lf_server_pvp_save(self, &error))
			g_warning("online server: pvp: %s", error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Players come and go                                                */

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display_name,
	gpointer     user_data
){
	LfServerPvp *self;
	Player *p;
	Match *m;
	Fighter *f;

	(void)server;
	(void)display_name;
	self = LF_SERVER_PVP(user_data);
	p = (Player *)g_hash_table_lookup(self->players, account);
	m = p != NULL ? match_get(self, p->match) : NULL;
	f = fighter_find(m, account);
	/* back within the grace: the match is still yours */
	if (f != NULL && !f->left && f->gone_us != 0) {
		send_event(self, account, LF_PVP_EVENT_MATCH_FOUND, m->map->name, m->room, (gint)f->team);
		send_state(self, account);
	}
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	LfServerPvp *self;
	Player *p;
	Match *m;
	Fighter *f;
	Duel *d;

	(void)server;
	self = LF_SERVER_PVP(user_data);
	p = (Player *)g_hash_table_lookup(self->players, account);
	if (p == NULL)
		return;
	queue_leave(self, account, "left the realm", display(self, account));
	d = duel_of(self, account);
	if (d != NULL) {
		if (d->phase == LF_PVP_DUEL_ASKED)
			duel_withdraw(self, d, "left the realm");
		else
			duel_end(self, d, duel_other(d, account), "left");
	}
	m = match_get(self, p->match);
	f = fighter_find(m, account);
	if (f != NULL && !f->left) {
		if (f->bot || m->phase == LF_PVP_PHASE_OVER) {
			fighter_leave(self, m, f, "left the realm", FALSE);
		} else if (!f->arrived) {
			/* gone before the map was even reached: within the grace too */
			f->gone_us = now_us(self);
		} else {
			f->gone_us = now_us(self);
			match_broadcast(self, m, LF_PVP_EVENT_LEFT, f->name, "disconnected", (gint)f->team);
		}
		return;
	}
	g_hash_table_remove(self->players, account);
}

/* ------------------------------------------------------------------ */
/* Reading                                                            */

gboolean
lf_server_pvp_is_enabled(LfServerPvp *self)
{
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);
	return enabled(self);
}

gboolean
lf_server_pvp_is_wild(
	LfServerPvp *self,
	const gchar *room
){
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);
	return enabled(self) && in_wild(self, room);
}

guint
lf_server_pvp_get_match_count(LfServerPvp *self)
{
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), 0);
	return g_hash_table_size(self->matches);
}

const gchar *
lf_server_pvp_get_match_room(
	LfServerPvp *self,
	const gchar *account
){
	Match *m;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	m = match_of(self, account, NULL);
	return m != NULL ? m->room : NULL;
}

LfPvpPhase
lf_server_pvp_get_match_phase(
	LfServerPvp *self,
	const gchar *account
){
	Match *m;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), LF_PVP_PHASE_NONE);
	m = match_of(self, account, NULL);
	return m != NULL ? m->phase : LF_PVP_PHASE_NONE;
}

gint
lf_server_pvp_get_match_team(
	LfServerPvp *self,
	const gchar *account
){
	Fighter *f;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), -1);
	return match_of(self, account, &f) != NULL ? (gint)f->team : -1;
}

gchar **
lf_server_pvp_list_match(
	LfServerPvp *self,
	const gchar *account,
	guint        team
){
	GPtrArray *list;
	Match *m;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	m = match_of(self, account, NULL);
	if (m == NULL)
		return NULL;
	list = g_ptr_array_new();
	for (i = 0; i < m->fighters->len; i++) {
		Fighter *f;

		f = (Fighter *)g_ptr_array_index(m->fighters, i);
		if (f->team == team && !f->left)
			g_ptr_array_add(list, g_strdup(f->account));
	}
	g_ptr_array_add(list, NULL);
	return (gchar **)g_ptr_array_free(list, FALSE);
}

GVariant *
lf_server_pvp_get_scoreboard(
	LfServerPvp *self,
	const gchar *account
){
	Player *p;
	Match *m;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	p = (Player *)g_hash_table_lookup(self->players, account);
	m = p != NULL ? match_get(self, p->match) : NULL;
	return m != NULL ? g_variant_ref_sink(build_scoreboard(m)) : NULL;
}

const gchar *
lf_server_pvp_get_queue_mode(
	LfServerPvp *self,
	const gchar *account
){
	Player *p;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	p = (Player *)g_hash_table_lookup(self->players, account);
	return p != NULL ? p->queue_mode : NULL;
}

const gchar *
lf_server_pvp_get_duel_opponent(
	LfServerPvp    *self,
	const gchar    *account,
	LfPvpDuelPhase *out_phase
){
	Duel *d;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	d = duel_of(self, account);
	if (out_phase != NULL)
		*out_phase = d == NULL ? LF_PVP_DUEL_NONE
		             : (d->phase == LF_PVP_DUEL_ASKED
		                ? (g_strcmp0(d->first, account) == 0 ? LF_PVP_DUEL_ASKED : LF_PVP_DUEL_CHALLENGED)
		                : d->phase);
	return d != NULL ? duel_other(d, account) : NULL;
}

guint
lf_server_pvp_get_season(
	LfServerPvp *self,
	gint64      *out_ends
){
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), 0);
	if (out_ends != NULL)
		*out_ends = self->season_ends;
	return self->season;
}

guint
lf_server_pvp_get_rating(
	LfServerPvp  *self,
	const gchar  *account,
	LfPvpMode     mode,
	guint        *out_games,
	GError      **error
){
	g_autofree gchar *id = NULL;
	g_autoptr(GError) local = NULL;
	guint rating;
	guint games;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), 0);

	if (out_games != NULL)
		*out_games = 0;
	if (!lf_pvp_mode_is_arena(mode)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "only arenas are rated");
		return 0;
	}
	id = season_id(self->season, mode);
	if (!lrg_mmo_season_get_rating(self->seasons, id, account, &rating, &games, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "pvp: %s", local->message);
		return 0;
	}
	if (out_games != NULL)
		*out_games = games;
	return rating;
}

GVariant *
lf_server_pvp_get_history(LfServerPvp *self)
{
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), NULL);
	return g_variant_ref(self->history);
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_pvp_finalize(GObject *object)
{
	LfServerPvp *self;

	self = LF_SERVER_PVP(object);
	/* the world outlives its services (lf-server.c): take the guard back */
	if (self->server != NULL && lf_server_get_world(self->server) != NULL)
		lf_server_world_set_harm_func(lf_server_get_world(self->server), NULL, NULL, NULL);
	g_clear_object(&self->queue);
	g_clear_object(&self->seasons);
	g_hash_table_unref(self->players);
	g_hash_table_unref(self->deserters);
	g_hash_table_unref(self->blocks);
	g_hash_table_unref(self->layouts);
	g_hash_table_unref(self->matches);
	g_ptr_array_unref(self->duels);
	g_clear_pointer(&self->history, g_variant_unref);
	G_OBJECT_CLASS(lf_server_pvp_parent_class)->finalize(object);
}

static void
lf_server_pvp_class_init(LfServerPvpClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_server_pvp_finalize;

	/* LfServerPvp::match-started (guint64 id, mode, room) */
	signals[SIGNAL_MATCH_STARTED] = g_signal_new("match-started", G_TYPE_FROM_CLASS(klass),
	                                             G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                             G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_STRING);
	/* LfServerPvp::match-ended (guint64 id, mode, winner) */
	signals[SIGNAL_MATCH_ENDED] = g_signal_new("match-ended", G_TYPE_FROM_CLASS(klass),
	                                           G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 3,
	                                           G_TYPE_UINT64, G_TYPE_STRING, G_TYPE_INT);
	/* LfServerPvp::duel-ended (first, second, winner, why) */
	signals[SIGNAL_DUEL_ENDED] = g_signal_new("duel-ended", G_TYPE_FROM_CLASS(klass),
	                                          G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 4,
	                                          G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
}

static void
lf_server_pvp_init(LfServerPvp *self)
{
	self->players = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, player_free);
	self->deserters = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->blocks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->layouts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->matches = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, match_free);
	self->duels = g_ptr_array_new_with_free_func(duel_free);
	self->history = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE_VARDICT, NULL, 0));
}

LfServerPvp *
lf_server_pvp_new(
	LfServer  *server,
	GError   **error
){
	g_autoptr(LfServerPvp) self = NULL;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerPvp *)g_object_new(LF_TYPE_SERVER_PVP, NULL);
	self->server = server;
	self->queue = lrg_mmo_matchmaker_new(4096);
	lrg_mmo_matchmaker_set_ticket_lifetime(self->queue,
	                                       (gint64)lf_server_config_get_pvp_queue_seconds(
	                                           lf_server_get_config(server)) * G_USEC_PER_SEC);
	self->seasons = lrg_mmo_season_new(lf_server_store_get_backend(lf_server_get_store(server)));
	if (!load_record(self, error))
		return NULL;
	self->loaded = TRUE;
	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self, (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self, (GConnectFlags)0);
	/* M19 integration: shots and spells between players through U17.5's
	 * harm guard; the guard is taken away again when PvP goes */
	lf_server_world_set_harm_func(lf_server_get_world(server), pvp_harm, self, NULL);
	g_signal_connect_object(lf_server_get_world(server), "player-harmed", G_CALLBACK(on_player_harmed), self,
	                        (GConnectFlags)0);
	return g_steal_pointer(&self);
}

guint
lf_server_pvp_get_points_checked(LfServerPvp *self)
{
	g_return_val_if_fail(LF_IS_SERVER_PVP(self), 0);
	return self->points_checked;
}

gboolean
lf_server_pvp_get_match_point(
	LfServerPvp *self,
	const gchar *account,
	guint        index,
	gdouble     *out
){
	Match *m;

	g_return_val_if_fail(LF_IS_SERVER_PVP(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	m = match_of(self, account, NULL);
	if (m == NULL || !m->anchored || index >= m->n_objectives)
		return FALSE;
	memcpy(out, m->objectives[index].home, 3 * sizeof(gdouble));
	return TRUE;
}
