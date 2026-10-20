/*
 * lf-world-game.c - the game's side of the shared world
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.1.  What the player's game does with the server's world:
 *
 *   clock     the realm clock becomes the session's world time (and its
 *             time scale): every player sees the same sky; the day's
 *             climate weathers are rolled from the realm (its name and
 *             the day), so every player of the realm sees the same
 *             weather in the same climate;
 *   defer     inside a server-run room (the server publishes foes, doors
 *             or loot there) the session's own foes and containers leave;
 *             a puppet (an LfEnemy of the server's mobile id, not
 *             hostile) stands where each server foe is; the damage hook
 *             cancels every local blow between the player and a puppet
 *             and sends the player's to the server instead; local doors
 *             follow the server's, and a door the player works is sent
 *             to the server;
 *   vitals    the server's hits, deaths, respawns and healing set the
 *             player's health (the server decides death: the local
 *             player never dies of a server foe);
 *   items     granted items and gold join the inventory;
 *   rest      online, asking to rest never skips time: the rest-start
 *             hook is denied and the server heals over real time;
 *   travel    online, a fast journey never skips the realm's time
 *             either: the travel-request hook is denied, the server
 *             makes the player wait in real time, and when it says
 *             "arrived" the journey runs here (the same plan, the
 *             player's own gold) and the session's clock is set back to
 *             the realm's; a group leader's journey takes the members
 *             near along (U19.1 party travel: they are told
 *             "travelling" with the leader's name and arrive with the
 *             leader);
 *   cloud     /cloud lists, stores, fetches and deletes whole save files
 *             on the realm; a fetched save becomes a new local slot,
 *             never overwriting one;
 *   commands  /realm, /renown, /inspect, /loot, /take, /mail, /equip,
 *             /unequip, /cloud, /raids;
 *   feuds     (the gaps unit G5) a realm foe that kills the player is
 *             remembered by the feud ledger (M12's revenants); a due
 *             revenant is stood by the realm in the room the player
 *             enters (world-action revenant), every player there seeing
 *             it, and its fall ends the feud;
 *   ranks     (the gaps unit G5) a realm foe's rank and fire aura on its
 *             puppet (M11's look), a finder delve's darkness from the
 *             week's affixes;
 *   law       (the gaps unit G5) the realm's law (realm-law) saw a crime
 *             of the player's at a realm door: the game's crime system
 *             commits it (the legal reputation, the court);
 *   spirit    (the gaps unit G5) a realm with death-spirit runs the
 *             WoW style death: the session's LfSpirit follows it
 *             (lf_spirit_set_realm()): the realm's death opens the death
 *             screen, its release puts the ghost at the stone or healer it
 *             chose, its stones are the room's, the resurrections are
 *             asked of it and done with its numbers; /spirit raise offers
 *             a resurrection, /spirit rejoin goes back into the instance
 *             the corpse lies in;
 *   raids     (M19) the news as lines; a boss's mount into the stable;
 *             puppets for a raid's foes outside (in the pixel's frame, on
 *             the ground; the town watch's guards as allies nobody
 *             strikes); a gate's portal walked into or activated asks the
 *             realm for its plane, which is built from the player's own
 *             BLOCKS.BSA and entered; the sigil stone there is taken with
 *             the activate key; a plane whose gate closed is left; the
 *             doors of buildings a lost raid wrecked stay shut.
 *
 * The player's own movement stays predicted by the client (M16).
 */

#include "librefall.h"
#include "online/lf-world-game-private.h"
#include "online/lf-party-game-private.h"
#include "save/lf-save-file-private.h"
#include "estate/lf-estate-private.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* seconds between two polls of the shared quest board of the player's region */
#define QUEST_POLL_SECONDS (30.0)

/* the gaps unit G5: a delve's darkness (LfDelves's DARKNESS_SCALE) */
#define DELVE_DARKNESS (0.5f)

/* a local door is the server's when it stands this near */
#define DOOR_MATCH (0.75f)

/* the load ids of the realm's containers in the loot system */
#define PROXY_LOAD_ID_BASE (G_GUINT64_CONSTANT(0xFFFD000000000000))

/* how near a realm container is looked into: as far as the game opens one
 * (G1, U17.1; the realm serves its loot a little farther) */
#define PROXY_REACH ((gdouble)LF_ACTIVATION_DEFAULT_DISTANCE)

/* how far a bash reaches a door in front of the player */
#define BASH_REACH (2.5)

struct _LfWorldGame {
	LfOnlineClient *client;      /* weak */
	LfOnlineWorld  *world;       /* the client's */
	LfSession      *session;     /* weak */
	LfHookBus      *hooks;
	gulong          damage_id;
	gulong          arrow_id;    /* U17.5: arrow-landed */
	gulong          spell_id;    /* U17.5: spell-hit */
	gulong          cast_id;     /* M17 integration: spell-cast at a member */
	gulong          rest_id;
	gulong          door_id;
	gulong          event_id;
	gulong          granted_id;
	gulong          clock_id;
	gulong          changed_id;
	gulong          cloud_id;
	gulong          travel_id;
	gulong          journey_id;
	gulong          activate_id;
	gulong          take_id;     /* on the loot system */
	gulong          miss_id;     /* on the melee */
	LfLootSystem   *loot;        /* weak: the session's */
	LfMelee        *melee;       /* weak: the session's */
	GHashTable     *proxies;     /* guint64* entity -> LfContainer* (ref): the realm's loot */
	GHashTable     *proxy_items; /* GUINT64 item uid -> GUINT64 realm item id (0: gold) */
	guint64         looked_into; /* the realm container last opened */
	guint64         slain;       /* the gaps unit: the foe a "You slay" line was shown for */
	gint64          looked_at_us;
	gboolean        weather_dirty;
	gint64          weather_held; /* G1: the session day the realm's last weather was held for */
	GHashTable     *puppets;     /* guint64* entity -> LfEnemy* (the manager owns it) */
	GHashTable     *echoes;      /* load ids of doors the server's state turned */
	gchar          *cleared;     /* the room whose containers left */
	gboolean        deferring;
	gboolean        clock_dirty;
	gboolean        commands;
	/* the journey the realm makes the player wait for */
	gboolean        travelling;
	gboolean        granted;     /* running the journey the realm allowed */
	gint            travel_x;
	gint            travel_y;
	LfTravelOptions travel_options;
	gchar          *last_download;
	/* M19: raids */
	gulong          locked_id;
	gint64          asked_us;    /* the last plane or sigil asked for (monotonic) */
	gchar          *plane;       /* the gate's plane room the player entered */
	gint            told_key;    /* the wrecked building last told of */
	gchar          *puppet_space; /* the session's space the puppets stand in */
	GHashTable     *allies;      /* guint64* entity -> TRUE: puppets of the town watch */
	/* M19 (U19.4): the big content on the realm */
	gboolean        content_remote;  /* /content and the harpoon go to the realm */
	gboolean        content_synced;  /* the realm's ledger totals were asked for */
	GHashTable     *quest_board;     /* shared quest id -> template id of the region polled */
	gint64          quest_poll_us;
	gint            quest_region;
	gint64          claim_us;
	guint           died_id;
	guint           picked_id;
	/* the gaps unit (G2): the realm's standing people and furniture */
	GHashTable     *figure_npcs;   /* guint64* entity -> LfNpc* (ref) */
	GHashTable     *figure_props;  /* guint64* entity -> GINT model index + 1 */
	gpointer        figure_scene;  /* the scene the props were added to (compared only) */
	/* the gaps unit G5: the realm's WoW style death */
	gboolean        spirit_realm;  /* the session's spirit follows the realm */
	guint           spirit_serial; /* the death the realm named last */
	LfFinderGame   *finder;        /* weak: the instance a ghost goes back into */
	gchar          *revenant_room; /* the room a revenant was asked for last */
	gboolean        darkened;      /* a finder delve's darkness is on */
	/* G1: the session's random encounters were turned off for a realm-run exterior */
	gboolean        encounters_off;
	gulong          opened_id;   /* G1: the session's container-opened */
};

static LfSession *
current_session(LfWorldGame *self)
{
	return self->session;
}

static void
post(
	LfWorldGame *self,
	const gchar *line
){
	if (self->session != NULL && line != NULL)
		lf_session_post_message_for(self->session, line, 4.0);
}

static void fill_proxy(LfWorldGame *self);
static void drop_proxies(LfWorldGame *self);
static void puppet_rank(LfWorldGame *self, LfEnemy *puppet, guint64 entity, guint32 flags);

static LfEntity *
player_entity(LfWorldGame *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/*
 * The engine offset of the room the client is in: outside, the realm's
 * positions are in the map pixel's fixed frame (G1) (as the online
 * feature reports the player's); TRUE there, FALSE (a zero offset) in a
 * dungeon or interior.
 */
static gboolean
room_frame(
	LfWorldGame *self,
	LfSession   *session,
	gfloat      *origin
){
	LfOnlineSpaceKind kind;
	LfWorld *world;
	gint x;
	gint y;

	memset(origin, 0, 3 * sizeof(gfloat));
	if (!lf_online_room_key_parse(lf_online_client_get_room(self->client), &kind, &x, &y) ||
	    kind != LF_ONLINE_SPACE_EXTERIOR)
		return FALSE;
	world = session != NULL ? lf_session_get_world(session) : NULL;
	return world != NULL && lf_world_get_overworld(world) != NULL &&
	       lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), x, y, origin);
}

/* the server governs health: set it, never killing the local player */
static void
set_health(
	LfWorldGame *self,
	gint         health
){
	LfEntity *player;

	player = player_entity(self);
	if (player == NULL)
		return;
	/* the gaps unit G5: the dead and the ghost keep their own (the realm's 0) */
	if (self->spirit_realm && self->session != NULL && lf_spirit_get_for_session(self->session) != NULL &&
	    lf_spirit_get_state(lf_spirit_get_for_session(self->session)) != LF_SPIRIT_STATE_ALIVE)
		return;
	health = CLAMP(health, 1, MAX(lf_entity_get_max_health(player), 1));
	lf_entity_set_health(player, health);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: revenants and a delve's darkness on the realm     */

/* the realm stands the player's first due revenant in its room (once a room) */
static void
revenant_ask(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GPtrArray) list = NULL;
	LfRevenants *revenants;
	LfWorldTime *time;
	const gchar *room;
	guint64 now;
	guint i;

	room = lf_online_client_get_room(self->client);
	if (room == NULL || g_strcmp0(room, self->revenant_room) == 0)
		return;
	g_free(self->revenant_room);
	self->revenant_room = g_strdup(room);
	revenants = lf_revenants_get_for_session(session);
	time = lf_session_get_world_time(session);
	if (revenants == NULL || !lf_revenants_is_enabled(revenants) || time == NULL)
		return;
	now = lf_world_time_to_seconds(time);
	list = lf_revenants_list(revenants);
	for (i = 0; list != NULL && i < list->len; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;
		const LfRevenant *revenant;

		revenant = (const LfRevenant *)g_ptr_array_index(list, i);
		if (!lf_revenant_is_living(revenant) || lf_revenant_get_state(revenant) != LF_REVENANT_STATE_BIDING ||
		    lf_revenant_get_due(revenant) > now)
			continue;
		name = g_strdelimit(g_strdup(lf_revenant_get_name(revenant)), "|", ' ');
		text = g_strdup_printf("%u|%s|%d|%d|%d|%u|%u", lf_revenant_get_id(revenant), name,
		                       lf_revenant_get_mobile_id(revenant), MAX(lf_revenant_get_level(revenant), 1),
		                       (gint)lf_revenant_get_rank(revenant), lf_revenant_get_affixes(revenant),
		                       lf_revenant_get_grade(revenant));
		lf_online_world_request(self->world, LF_WORLD_ACTION_REVENANT, 0, text, 0);
		return;
	}
}

/* what became of the revenant the realm stood */
static gchar *
revenant_event(
	LfWorldGame *self,
	const gchar *name,
	const gchar *text,
	gint         number
){
	LfRevenants *revenants;

	revenants = self->session != NULL ? lf_revenants_get_for_session(self->session) : NULL;
	if (revenants == NULL || number <= 0)
		return NULL;
	if (g_strcmp0(text, "stands") == 0) {
		if (lf_revenants_realm_stood(revenants, (guint)number))
			return g_strdup_printf(LF_TR("%s has found you again."), name);
		return NULL;
	}
	if (g_strcmp0(text, "slain") == 0) {
		if (lf_revenants_realm_ended(revenants, (guint)number, TRUE))
			return g_strdup_printf(LF_TR("%s is slain: the feud is over."), name);
		return NULL;
	}
	if (g_strcmp0(text, "gone") == 0)
		(void)lf_revenants_realm_ended(revenants, (guint)number, FALSE);
	return NULL;
}

/* a foe of the realm killed the player: the feud ledger remembers it */
static void
revenant_slew(
	LfWorldGame *self,
	guint64      entity
){
	g_autoptr(GError) error = NULL;
	LfRevenants *revenants;
	LfEnemy *puppet;

	revenants = self->session != NULL ? lf_revenants_get_for_session(self->session) : NULL;
	puppet = entity != 0 ? (LfEnemy *)g_hash_table_lookup(self->puppets, &entity) : NULL;
	if (revenants == NULL || puppet == NULL || !lf_revenants_is_enabled(revenants))
		return;
	if (lf_revenants_record(revenants, puppet, LF_REVENANT_DEED_SLEW, &error) == NULL)
		g_debug("online world: no revenant: %s", error->message);
}

/* a finder delve of the week with darkness is darker here too (LfDelves's rule offline) */
static void
delve_darkness(
	LfWorldGame *self,
	LfSession   *session
){
	LfLighting *lighting;
	gboolean dark;
	guint tier;
	guint party;
	guint week;

	dark = FALSE;
	if (lf_online_world_has_clock(self->world) &&
	    lf_finder_parse_delve_tag(lf_online_room_key_get_instance(lf_online_client_get_room(self->client)), &tier,
	                              &party, NULL, NULL)) {
		week = lf_delve_week_of_seconds(lf_online_world_get_world_seconds(self->world));
		dark = (lf_delve_affixes_for_tier(lf_delve_week_affixes(week), week, (gint)tier) &
		        (1u << LF_DELVE_AFFIX_DARKNESS)) != 0;
	}
	if (dark == self->darkened)
		return;
	self->darkened = dark;
	lighting = lf_session_get_lighting(session);
	if (lighting != NULL)
		lf_lighting_set_dungeon_scale(lighting, dark ? DELVE_DARKNESS : 1.0f);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the realm's town damage in the game's own book    */

/* "Town|key,key,...|dead" into the living world's book (saved) */
static void
fold_town(
	LfWorldGame *self,
	const gchar *text
){
	g_auto(GStrv) fields = NULL;
	g_auto(GStrv) keys = NULL;
	g_autoptr(GArray) wrecked = NULL;
	LfLiving *living;
	guint64 dead;
	guint i;

	living = self->session != NULL ? lf_living_get_for_session(self->session) : NULL;
	if (living == NULL || text == NULL)
		return;
	fields = g_strsplit(text, "|", -1);
	if (g_strv_length(fields) != 3 || fields[0][0] == '\0' ||
	    !g_ascii_string_to_unsigned(fields[2], 10, 0, 100000, &dead, NULL))
		return;
	wrecked = g_array_new(FALSE, FALSE, sizeof(gint));
	keys = g_strsplit(fields[1], ",", -1);
	for (i = 0; fields[1][0] != '\0' && keys[i] != NULL && i < 4096; i++) {
		guint64 key;
		gint value;

		if (!g_ascii_string_to_unsigned(keys[i], 10, 0, G_MAXINT32, &key, NULL))
			continue;
		value = (gint)key;
		g_array_append_val(wrecked, value);
	}
	(void)lf_living_fold_town_damage(living, fields[0], (const gint *)(gpointer)wrecked->data, wrecked->len,
	                                 (guint)dead);
}

/* ------------------------------------------------------------------ */
/* The gaps unit G5: the realm's WoW style death                      */

/* the realm runs the death: the spirit's steps go to it */
static gboolean
spirit_ask(
	LfSpirit    *spirit,
	const gchar *request,
	gpointer     user_data
){
	LfWorldGame *self;

	(void)spirit;
	self = (LfWorldGame *)user_data;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	return lf_online_world_request(self->world, LF_WORLD_ACTION_SPIRIT, 0, request, self->spirit_serial);
}

/* the session's spirit, following the realm from now on (NULL without one) */
static LfSpirit *
spirit_follow(LfWorldGame *self)
{
	LfSpirit *spirit;

	spirit = self->session != NULL ? lf_spirit_get_for_session(self->session) : NULL;
	if (spirit == NULL)
		return NULL;
	if (!self->spirit_realm) {
		lf_spirit_set_realm(spirit, spirit_ask, self, NULL);
		self->spirit_realm = TRUE;
	}
	return spirit;
}

/* offline again (or another session): the realm's death stays the realm's */
static void
spirit_leave(LfWorldGame *self)
{
	LfSpirit *spirit;

	if (!self->spirit_realm)
		return;
	self->spirit_realm = FALSE;
	spirit = self->session != NULL ? lf_spirit_get_for_session(self->session) : NULL;
	if (spirit != NULL)
		lf_spirit_set_realm(spirit, NULL, NULL, NULL);
}

/* "x,y,z" of the room's frame as an engine position */
static gboolean
spirit_point(
	LfWorldGame *self,
	const gchar *text,
	gfloat      *out
){
	gfloat origin[3];
	gdouble p[3];
	gchar *end;
	guint i;

	if (text == NULL)
		return FALSE;
	for (i = 0; i < 3; i++) {
		p[i] = g_ascii_strtod(text, &end);
		if (end == text || !isfinite(p[i]))
			return FALSE;
		text = *end == ',' ? end + 1 : end;
	}
	room_frame(self, self->session, origin);
	for (i = 0; i < 3; i++)
		out[i] = (gfloat)p[i] + origin[i];
	return TRUE;
}

static gint
spirit_int(
	const gchar *text,
	const gchar *field,
	gint         fallback
){
	g_autofree gchar *value = NULL;

	value = lf_world_text_get_field(text, field);
	return value != NULL ? (gint)g_ascii_strtoll(value, NULL, 10) : fallback;
}

/* the realm put the ghost somewhere (@move: now; else it stood there already) */
static void
spirit_released(
	LfWorldGame *self,
	LfSpirit    *spirit,
	const gchar *text,
	gboolean     move
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *kind = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *home = NULL;
	g_autofree gchar *home_room = NULL;
	gfloat at[3];
	gboolean has_point;
	gboolean healer;

	kind = lf_world_text_get_field(text, "home-kind");
	name = lf_world_text_get_field(text, "home-name");
	home = lf_world_text_get_field(text, "home");
	home_room = lf_world_text_get_field(text, "home-room");
	healer = g_strcmp0(kind, "healer") == 0;
	/* a stone or a room's start is in the room the client is in */
	has_point = !healer && g_strcmp0(home_room, lf_online_client_get_room(self->client)) == 0 &&
	            spirit_point(self, home, at);
	if (!lf_spirit_realm_released(spirit, g_strcmp0(kind, "stone") == 0, name,
	                              healer ? spirit_int(text, "map-x", -1) : -1,
	                              healer ? spirit_int(text, "map-y", -1) : -1,
	                              has_point ? at : NULL, move, &error))
		g_message("online world: the realm's release: %s", error->message);
}

/* the stones the realm lit in the player's room */
static void
spirit_stones(
	LfWorldGame *self,
	LfSpirit    *spirit,
	const gchar *text
){
	g_autofree gchar *room = NULL;
	g_autofree gchar *list = NULL;
	g_auto(GStrv) points = NULL;
	g_autoptr(GArray) flat = NULL;
	guint i;

	room = lf_world_text_get_field(text, "room");
	list = lf_world_text_get_field(text, "at");
	if (list == NULL || g_strcmp0(room, lf_online_client_get_room(self->client)) != 0)
		return;
	flat = g_array_new(FALSE, FALSE, sizeof(gfloat));
	points = g_strsplit(list, "|", -1);
	for (i = 0; points[i] != NULL; i++) {
		gfloat p[3];

		if (spirit_point(self, points[i], p))
			g_array_append_vals(flat, p, 3);
	}
	lf_spirit_realm_set_stones(spirit, NULL, (const gfloat *)(gpointer)flat->data, flat->len / 3);
}

/*
 * spirit_event:
 * A step of the realm's death: the local spirit follows it (the death
 * screen, the ghost, the stones, the rising with the realm's numbers).
 */
static gchar *
spirit_event(
	LfWorldGame *self,
	guint64      serial,
	const gchar *name,
	const gchar *text,
	gint         number
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *step = NULL;
	g_autofree gchar *state = NULL;
	LfSpirit *spirit;
	const gchar *semi;

	semi = text != NULL ? strchr(text, ';') : NULL;
	step = semi != NULL ? g_strndup(text, (gsize)(semi - text)) : g_strdup(text != NULL ? text : "");
	/* the offerer's own lines carry no fields */
	if (g_strcmp0(step, "offered") == 0)
		return g_strdup_printf(LF_TR("You offer %s a resurrection."), name);
	if (g_strcmp0(step, "declined") == 0 && semi == NULL)
		return g_strdup_printf(LF_TR("%s declines your offer."), name);
	spirit = spirit_follow(self);
	if (spirit == NULL)
		return NULL;
	if (g_strcmp0(step, "stones") == 0) {
		spirit_stones(self, spirit, text);
		return NULL;
	}
	if (g_strcmp0(step, "well") == 0)
		return g_strdup(LF_TR("The sickness of the grave leaves you."));
	if (g_strcmp0(step, "rejoin") == 0) {
		if (self->finder != NULL && !lf_finder_game_enter(self->finder, &error))
			return g_strdup_printf(LF_TR("You cannot go back in: %s"), error->message);
		return g_strdup(LF_TR("You pass back into the place where your body lies."));
	}
	self->spirit_serial = (guint)serial;
	state = lf_world_text_get_field(text, "state");
	if (g_strcmp0(step, "died") == 0 || g_strcmp0(step, "state") == 0) {
		lf_spirit_realm_died(spirit, name);
		if (g_strcmp0(state, "ghost") == 0)
			spirit_released(self, spirit, text, FALSE);
		return NULL;
	}
	if (g_strcmp0(step, "released") == 0) {
		spirit_released(self, spirit, text, TRUE);
		return NULL;
	}
	if (g_strcmp0(step, "risen") == 0) {
		g_autofree gchar *how = NULL;
		gint value;

		how = lf_world_text_get_field(text, "how");
		if (!lf_enum_from_nick(LF_TYPE_SPIRIT_HOW, how, &value))
			value = (gint)LF_SPIRIT_HOW_CORPSE;
		if (lf_spirit_get_state(spirit) != LF_SPIRIT_STATE_ALIVE &&
		    !lf_spirit_realm_risen(spirit, (LfSpiritHow)value, spirit_int(text, "health", 50),
		                           spirit_int(text, "durability", 0), spirit_int(text, "sickness", 0),
		                           spirit_int(text, "attributes", 0), NULL, &error))
			g_message("online world: the realm's resurrection: %s", error->message);
		/* the realm's health, spell points and the rest follow in its character */
		if (number > 0)
			set_health(self, number);
		return NULL;
	}
	if (g_strcmp0(step, "offer") == 0) {
		lf_spirit_offer_resurrection(spirit, name, (gdouble)MAX(number, 0));
		return NULL;
	}
	if (g_strcmp0(step, "declined") == 0) {
		lf_spirit_realm_offer_ended(spirit);
		return NULL;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Server messages                                                    */

/*
 * The realm decided the journey (its plan, price and any ambush): the
 * game makes exactly that journey, paying the realm's price, and its
 * clock is set back to the realm's.
 */
static void
on_journey(
	LfOnlineWorld *world,
	guint64        planned,
	guint64        arrival,
	const gchar   *name,
	guint          minutes,
	guint          gold,
	gboolean       interrupted,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	LfWorldGame *self;
	LfTravelResult decided;
	LfTravelPlan plan;
	LfTravel *travel;

	(void)world;
	self = (LfWorldGame *)user_data;
	if (!self->travelling || self->session == NULL ||
	    lf_world_travel_target_get_x(planned) != self->travel_x ||
	    lf_world_travel_target_get_y(planned) != self->travel_y)
		return;
	self->travelling = FALSE;
	travel = lf_travel_get_for_session(self->session);
	if (travel == NULL)
		return;
	memset(&decided, 0, sizeof(decided));
	decided.to_x = lf_world_travel_target_get_x(arrival);
	decided.to_y = lf_world_travel_target_get_y(arrival);
	decided.minutes = (gint)minutes;
	decided.gold_paid = (gint)gold;
	decided.interrupted = interrupted;
	decided.side = -1;
	self->granted = TRUE;
	if (!lf_travel_plan(travel, self->session, self->travel_x, self->travel_y,
	                    &self->travel_options, &plan, &error) ||
	    !lf_travel_execute_decided(travel, self->session, &plan, &decided, NULL, &error))
		line = g_strdup_printf(LF_TR("You cannot reach %s: %s"), name, error->message);
	self->granted = FALSE;
	/* the journey moved the session's clock: the realm's time is the time */
	self->clock_dirty = TRUE;
	post(self, line);
}

/*
 * A world boss's mount (M19): a horse of the coat the realm names, added
 * to the player's stable.  With steeds off, or a full stable, the line
 * says so and nothing is added (the realm remembers the mount as won).
 */
static void
add_mount(
	LfWorldGame *self,
	const gchar *name,
	const gchar *coat
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSteed) horse = NULL;
	g_autofree gchar *line = NULL;
	LfSteeds *steeds;
	gint coat_value;

	steeds = self->session != NULL ? lf_steeds_get_for_session(self->session) : NULL;
	if (steeds == NULL || !lf_steeds_is_enabled(steeds)) {
		line = g_strdup_printf(LF_TR("%s is yours, but steeds are off in this game: turn on "
		                             "steeds.enabled to keep it."), name);
		post(self, line);
		return;
	}
	if (!lf_enum_from_nick(LF_TYPE_HORSE_COAT, coat != NULL ? coat : "", &coat_value))
		coat_value = LF_HORSE_COAT_WHITE;
	horse = lf_steed_new_horse(name, (LfHorseCoat)coat_value);
	if (lf_steeds_add(steeds, horse, &error) == 0) {
		line = g_strdup_printf(LF_TR("%s is yours, but your stable cannot take it: %s"), name,
		                       error->message);
		post(self, line);
		return;
	}
	line = g_strdup_printf(LF_TR("%s joins your stable."), name);
	post(self, line);
}

/*
 * M19: the realm let the player into a gate's plane ("X,Y,Z#PLANE", the
 * room key in @room): the plane is built from the player's own
 * BLOCKS.BSA at the town's pixel and entered from the street (the way
 * back leads to where the player stood); the game's room is then the
 * plane's, which the realm runs.
 */
static void
enter_plane(
	LfWorldGame *self,
	const gchar *room,
	const gchar *text
){
	g_autoptr(LfCustomDungeon) plane = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *line = NULL;
	const gchar *description;
	LfWorld *world;
	LfLocation *location;
	gint map_x;
	gint map_y;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	description = text != NULL ? strchr(text, '#') : NULL;
	if (world == NULL || description == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    !lf_world_get_map_pixel(world, &map_x, &map_y))
		return;
	plane = lf_custom_dungeon_new_from_text(description + 1, &error);
	if (plane == NULL || !lf_custom_dungeon_validate(plane, lf_world_get_blocks(world), &error)) {
		line = g_strdup_printf(LF_TR("The gate's plane cannot be built here: %s"), error->message);
		post(self, line);
		return;
	}
	/* the room the realm runs must be the one this game will report */
	expected = g_strdup_printf("dungeon:%d,%d:%s", map_x, map_y, lf_custom_dungeon_get_tag(plane));
	location = lf_world_get_location(world);
	if (g_strcmp0(expected, room) != 0 || location == NULL) {
		post(self, LF_TR("The gate's plane belongs to another town."));
		return;
	}
	if (!lf_world_enter_custom_dungeon(world, location, plane, &error)) {
		line = g_strdup_printf(LF_TR("The gate's plane cannot be entered: %s"), error->message);
		post(self, line);
		return;
	}
	g_free(self->plane);
	self->plane = g_strdup(room);
	post(self, LF_TR("You step through the gate into its Oblivion plane."));
}

/* the plane's gate closed (or the player asked): back to the street */
static void
leave_plane(LfWorldGame *self)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *key = NULL;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	key = world != NULL ? lf_world_get_space_key(world) : NULL;
	if (world != NULL && g_strcmp0(key, self->plane) == 0) {
		if (lf_world_exit_interior(world, &error))
			post(self, LF_TR("The plane fades: you stand in the street again."));
		else
			g_message("online: leaving the gate's plane: %s", error->message);
	}
	g_clear_pointer(&self->plane, g_free);
}

static void
on_event(
	LfOnlineWorld *world,
	gint           kind,
	guint64        entity,
	const gchar   *name,
	const gchar   *text,
	gint           number,
	gpointer       user_data
){
	LfWorldGame *self;
	g_autofree gchar *line = NULL;
	LfEntity *player;

	(void)world;
	self = (LfWorldGame *)user_data;
	player = player_entity(self);
	switch ((LfWorldEventKind)kind) {
	case LF_WORLD_EVENT_HIT:
		if (player != NULL)
			set_health(self, lf_entity_get_health(player) - number);
		/* U17.5: "arrow" and "spell" hits name what struck */
		if (g_strcmp0(text, "arrow") == 0)
			line = g_strdup_printf(LF_TR("%s's arrow hits you for %d."), name, number);
		else if (g_strcmp0(text, "spell") == 0)
			line = g_strdup_printf(LF_TR("%s's spell hurts you for %d."), name, number);
		else
			line = g_strdup_printf(LF_TR("%s hits you for %d."), name, number);
		break;
	case LF_WORLD_EVENT_SHOT:
		/* U17.5: an arrow flew (yours: the arrows left; a foe's: look out) */
		line = g_strcmp0(text, "incoming") == 0
		       ? g_strdup_printf(LF_TR("%s looses an arrow at you."), name)
		       : (number == 0 ? g_strdup(LF_TR("That was your last arrow.")) : NULL);
		break;
	case LF_WORLD_EVENT_SPELL:
		/* U17.5: a spell reached its target (number: the health it took) */
		if (entity != 0 && g_strcmp0(text, "resisted") == 0)
			line = g_strdup(LF_TR("The spell is resisted."));
		else if (g_strcmp0(text, "missed") == 0)
			line = g_strdup(LF_TR("The spell misses."));
		break;
	case LF_WORLD_EVENT_SKILL:
		/* the gaps unit: a realm skill rose from the realm's own tally */
		line = g_strdup_printf(LF_TR("Your realm skill %s rises to %d."), name, number);
		break;
	case LF_WORLD_EVENT_DAMAGED:
		line = g_strcmp0(text, "dead") == 0 ? g_strdup_printf(LF_TR("You slay %s."), name) : NULL;
		/* the gaps unit: the room's word of the same kill is not shown again */
		if (line != NULL)
			self->slain = entity;
		break;
	case LF_WORLD_EVENT_KILLED:
		/*
		 * the gaps unit: the killer reads one line, "You slay", the others
		 * "X falls to Y"; a kill the killer heard no "dead" blow of (a
		 * spell still running, an arrow) is still its "You slay"
		 */
		if (self->client != NULL && name != NULL &&
		    g_strcmp0(name, lf_online_client_get_display_name(self->client)) == 0)
			line = entity == self->slain ? NULL : g_strdup_printf(LF_TR("You slay %s."), text);
		else
			line = g_strdup_printf(LF_TR("%s falls to %s."), text, name);
		self->slain = 0;
		break;
	case LF_WORLD_EVENT_DIED:
		/* the gaps unit G5: the foe that killed is remembered by the feud ledger */
		revenant_slew(self, entity);
		/* the gaps unit G5: a realm's spirit death: the death screen and the ghost follow */
		if (g_strcmp0(text, "spirit") == 0) {
			line = number > 0 ? g_strdup_printf(LF_TR("%s has slain you; you lose %d gold."), name, number)
			                  : g_strdup_printf(LF_TR("%s has slain you."), name);
			if (player != NULL && number > 0)
				lf_entity_set_gold(player, MAX(lf_entity_get_gold(player) - number, 0));
			break;
		}
		set_health(self, 1);
		line = number > 0
		       ? g_strdup_printf(LF_TR("%s has slain you; you lose %d gold. You will stand again "
		                               "shortly."), name, number)
		       : g_strdup_printf(LF_TR("%s has slain you. You will stand again shortly."), name);
		if (player != NULL && number > 0)
			lf_entity_set_gold(player, MAX(lf_entity_get_gold(player) - number, 0));
		break;
	case LF_WORLD_EVENT_RESPAWNED:
	case LF_WORLD_EVENT_HEALED:
		set_health(self, number);
		if (kind == LF_WORLD_EVENT_RESPAWNED)
			line = g_strdup(LF_TR("You stand again."));
		break;
	case LF_WORLD_EVENT_RESTING:
		line = g_strdup(number != 0 ? LF_TR("You rest. The realm's time goes on.")
		                            : LF_TR("You stop resting."));
		break;
	case LF_WORLD_EVENT_TAKEN:
		line = g_strdup_printf(LF_TR("%s takes %s."), name, text);
		break;
	case LF_WORLD_EVENT_RENOWN:
		line = g_strdup_printf(LF_TR("Your renown is now %d."), number);
		break;
	case LF_WORLD_EVENT_MAIL:
		line = g_strdup_printf(LF_TR("A letter from %s: %s"), name, text);
		break;
	case LF_WORLD_EVENT_SCHEDULED:
		line = g_strdup_printf(LF_TR("The realm stirs: %s."), name);
		break;
	case LF_WORLD_EVENT_REFUSED:
		line = g_strdup(text);
		break;
	case LF_WORLD_EVENT_IMPORTED:
		line = g_strdup_printf(LF_TR("%s is now your realm character (%d items)."), name, number);
		break;
	case LF_WORLD_EVENT_SENT:
		line = g_strdup_printf(LF_TR("Your letter to %s is on its way."), name);
		break;
	case LF_WORLD_EVENT_TRAVELLING:
		if (number > 0 && text != NULL && text[0] != '\0') {
			/* U19.1 party travel: the leader's journey is this player's too */
			self->travelling = TRUE;
			self->travel_x = lf_world_travel_target_get_x(entity);
			self->travel_y = lf_world_travel_target_get_y(entity);
			lf_travel_options_init(&self->travel_options);
			line = g_strdup_printf(LF_TR("%s takes the party to %s; the journey takes %d seconds "
			                             "(stay near; moving leaves the party's journey)."), text, name,
			                       number);
		} else if (number > 0) {
			line = g_strdup_printf(LF_TR("You set out for %s; the journey takes %d seconds "
			                             "(the realm's time does not skip)."), name, number);
		} else {
			self->travelling = FALSE;
			line = g_strdup_printf(LF_TR("Your journey is off (%s)."), text);
		}
		break;
	case LF_WORLD_EVENT_ARRIVED:
		line = g_strcmp0(text, "interrupted") == 0
		       ? g_strdup_printf(LF_TR("Your journey to %s is cut short."), name)
		       : g_strdup_printf(LF_TR("You reach %s."), name);
		break;
	case LF_WORLD_EVENT_DEPARTED:
		line = g_strdup_printf(LF_TR("%s sets out for %s."), name, text);
		break;
	case LF_WORLD_EVENT_CLOUD:
		line = g_strcmp0(text, "deleted") == 0
		       ? g_strdup_printf(LF_TR("Cloud save %s deleted."), name)
		       : g_strdup_printf(LF_TR("Cloud save %s stored on the realm."), name);
		break;
	case LF_WORLD_EVENT_RAID:
		/* M19: the news of the realm's raids (announced, phases, waves, rewards, lockouts) */
		line = text != NULL && text[0] != '\0' ? g_strdup(text) : NULL;
		break;
	case LF_WORLD_EVENT_MOUNT:
		add_mount(self, name, text);
		break;
	case LF_WORLD_EVENT_PLANE:
		enter_plane(self, name, text);
		break;
	case LF_WORLD_EVENT_RAID_SITE:
		/* a gate closed or collapsed: whoever is in its plane is back in the street */
		if (number == 0 && self->plane != NULL)
			leave_plane(self);
		break;
	case LF_WORLD_EVENT_TOWN:
		/* the gaps unit G5: the realm's town damage goes into the game's own
		 * book too, so the save keeps it offline */
		fold_town(self, text);
		lf_content_game_event(self->session, self->quest_board, name, text, number);
		break;
	case LF_WORLD_EVENT_CONTENT:
		/* M19 (U19.4): the big content speaks (lf-content-game.c posts its own lines) */
		lf_content_game_event(self->session, self->quest_board, name, text, number);
		break;
	case LF_WORLD_EVENT_SPIRIT:
		line = spirit_event(self, entity, name, text, number);
		break;
	case LF_WORLD_EVENT_REVENANT:
		line = revenant_event(self, name, text, number);
		break;
	case LF_WORLD_EVENT_CRIME: {
		gint crime;

		/* the gaps unit G5: the realm's law saw it; the game's own law answers */
		if (!lf_enum_from_nick(LF_TYPE_CRIME, name, &crime))
			break;
		if (number != 0) {
			line = g_strdup_printf(LF_TR("You were seen: %s."), lf_crime_get_name((LfCrime)crime));
			if (self->session != NULL && lf_session_get_crime(self->session) != NULL)
				lf_crime_system_commit(lf_session_get_crime(self->session), self->session, (LfCrime)crime,
				                       TRUE);
		} else {
			line = g_strdup_printf(LF_TR("You see %s commit %s."), text,
			                       lf_crime_get_name((LfCrime)crime));
		}
		break;
	}
	case LF_WORLD_EVENT_MISSED:
	case LF_WORLD_EVENT_DOOR:
	default:
		break;
	}
	post(self, line);
}

static void
on_granted(
	LfOnlineWorld *world,
	guint64        item,
	const gchar   *name,
	gint           tier,
	guint          value,
	GBytes        *state,
	gpointer       user_data
){
	LfWorldGame *self;
	LfSession *session;
	LfEntity *player;
	g_autofree gchar *line = NULL;

	(void)world;
	(void)tier;
	self = (LfWorldGame *)user_data;
	session = current_session(self);
	player = player_entity(self);
	if (session == NULL || player == NULL)
		return;
	if (item == 0) {
		lf_entity_set_gold(player, (gint)MIN((guint64)lf_entity_get_gold(player) + value,
		                                      (guint64)G_MAXINT32));
		line = g_strdup_printf(LF_TR("You receive %u gold."), value);
	} else if (state != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_party_game_receive_item(session, state, &error)) {
			g_warning("online world: %s: %s", name, error->message);
			return;
		}
		line = g_strdup_printf(LF_TR("You receive %s."), name);
	}
	post(self, line);
}

static void
on_clock(
	LfOnlineWorld *world,
	guint64        seconds,
	gpointer       user_data
){
	(void)world;
	(void)seconds;
	((LfWorldGame *)user_data)->clock_dirty = TRUE;
}

/* the imported realm character's health governs the player's */
static void
on_changed(
	LfOnlineWorld *world,
	guint          opcode,
	gpointer       user_data
){
	g_autoptr(GVariant) character = NULL;
	gboolean imported;
	guint32 health;

	if (opcode == LF_ONLINE_OPCODE_WEATHER) {
		((LfWorldGame *)user_data)->weather_dirty = TRUE;
		return;
	}
	if (opcode == LF_ONLINE_OPCODE_CONTENTS) {
		fill_proxy((LfWorldGame *)user_data);
		return;
	}
	/* the gaps unit (G4): an inspect card's guilds, told as a line */
	if (opcode == LF_ONLINE_OPCODE_CARD_GUILDS) {
		g_autoptr(GVariant) card = lf_online_world_get_card_guilds(world);
		g_autoptr(GVariant) guilds = NULL;
		g_autofree gchar *line = NULL;
		LfWorldGame *self = (LfWorldGame *)user_data;
		GVariantIter iter;
		GString *text;
		const gchar *who;
		const gchar *name;
		const gchar *title;
		guint32 rank;

		if (card == NULL || self->session == NULL)
			return;
		g_variant_get(card, "(&s@a(sus))", &who, &guilds);
		if (g_variant_n_children(guilds) == 0)
			return;
		text = g_string_new(NULL);
		g_variant_iter_init(&iter, guilds);
		while (g_variant_iter_next(&iter, "(&su&s)", &name, &rank, &title)) {
			if (text->len > 0)
				g_string_append(text, "; ");
			if (title[0] != '\0')
				g_string_append_printf(text, "%s, %s", title, name);
			else
				g_string_append(text, name);
		}
		line = g_strdup_printf(LF_TR("%s's guilds: %s"), who, text->str);
		g_string_free(text, TRUE);
		lf_session_post_message_for(self->session, line, 6.0);
		return;
	}
	if (opcode != LF_ONLINE_OPCODE_CHARACTER)
		return;
	character = lf_online_world_get_character(world);
	if (character == NULL)
		return;
	g_variant_get_child(character, 3, "u", &health);
	g_variant_get_child(character, 9, "b", &imported);
	if (imported)
		set_health((LfWorldGame *)user_data, (gint)health);
}

/* ------------------------------------------------------------------ */
/* Puppets and doors                                                  */

/* the gaps unit: where lf_world_game_find_body() finds the session's world game */
#define LF_WORLD_GAME_SESSION_KEY "lf-world-game"

static guint64
puppet_entity(
	LfWorldGame *self,
	guint64      load_id
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (lf_entity_get_load_id(LF_ENTITY(value)) == load_id)
			return *(guint64 *)key;
	return 0;
}

/*
 * Whether the puppets still stand in the session's space: a space change
 * (a door, a gate's plane, a load) drops the old space's entities in the
 * entity manager, so the puppets of that space are forgotten without
 * being touched (the table keeps a reference, never a dangling pointer).
 */
static void
puppets_check_space(LfWorldGame *self)
{
	g_autofree gchar *key = NULL;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	key = world != NULL ? lf_world_get_space_key(world) : NULL;
	if (g_strcmp0(key, self->puppet_space) == 0)
		return;
	g_hash_table_remove_all(self->puppets);
	g_hash_table_remove_all(self->allies);
	g_free(self->puppet_space);
	self->puppet_space = g_steal_pointer(&key);
}

static void
drop_puppets(LfWorldGame *self)
{
	GHashTableIter iter;
	gpointer value;
	LfEntityManager *entities;

	puppets_check_space(self);
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (entities != NULL)
			lf_entity_manager_remove(entities, LF_ENTITY(value));
	g_hash_table_remove_all(self->puppets);
	g_hash_table_remove_all(self->allies);
}

/*
 * make_corpse:
 * The gaps unit: a puppet whose foe the realm slew lies as its corpse
 * (the mobile's dead picture), as a slain foe does offline, even when
 * the realm's body holds nothing.  Restored from its own state with the
 * dead flag rather than killed: no entity-died hook, no local loot, no
 * kill counted; the realm owns all of that.
 */
static void
make_corpse(LfEntity *puppet)
{
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) dead = NULL;
	g_autoptr(GError) error = NULL;
	GVariantDict dict;

	if (lf_entity_is_dead(puppet))
		return;
	state = lf_entity_save_state(puppet);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "dead", "b", TRUE);
	g_variant_dict_insert(&dict, "health", "i", 0);
	dead = g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!lf_entity_restore_state(puppet, dead, NULL, &error))
		g_debug("online world: a corpse stays standing: %s", error->message);
}

/* the distance from the player's feet to @entity's */
static gdouble
player_distance(
	LfWorldGame *self,
	LfEntity    *entity
){
	gfloat a[3];
	gfloat b[3];

	if (self->session == NULL || entity == NULL)
		return G_MAXDOUBLE;
	lf_session_get_player_position(self->session, a);
	lf_entity_get_position(entity, b);
	return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	            (a[2] - b[2]) * (a[2] - b[2]));
}

/*
 * on_damage:
 * The player's blows on puppets go to the server; puppets hurt nobody.
 * Only a blow within reach is a melee "attack" (U17.5): an arrow's hit
 * is the realm's "shoot" (on_arrow_landed()) and a spell's damage its
 * "cast" (on_spell_hit()), so neither is sent again as a blow.
 */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	LfEnemy *puppet;
	const gchar *source;
	guint64 target;
	guint64 attacker;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring)
		return FALSE;
	target = (guint64)lf_hook_event_get_int(event, "target-load-id", 0);
	attacker = (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0);
	if (attacker != 0 && puppet_entity(self, attacker) != 0) {
		lf_hook_event_set_int(event, "amount", 0);
		return FALSE;
	}
	entity = puppet_entity(self, target);
	if (entity == 0)
		return FALSE;
	lf_hook_event_set_int(event, "amount", 0);
	source = lf_hook_event_get_string(event, "source");
	puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
	/* M19: the town watch fights on the player's side: no blow is sent */
	if (g_hash_table_contains(self->allies, &entity))
		return FALSE;
	if (attacker == LF_ENTITY_PLAYER_LOAD_ID &&
	    (g_strcmp0(source, "melee") == 0 || g_strcmp0(source, "hand-to-hand") == 0) &&
	    player_distance(self, LF_ENTITY(puppet)) <= LF_MELEE_REACH + 1.0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
	return FALSE;
}

/* U17.5: the player's arrow struck a puppet: the realm shoots for real
 * (its bow, its arrows, its dice); the arrow is not recovered locally */
static gboolean
on_arrow_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || !lf_hook_event_get_boolean(event, "hit", FALSE))
		return FALSE;
	entity = puppet_entity(self, (guint64)lf_hook_event_get_int(event, "target-load-id", 0));
	if (entity == 0)
		return FALSE;
	lf_hook_event_set_boolean(event, "recover", FALSE);
	/* the gaps unit: the arrow flew here already; the realm lands it at
	 * once instead of flying it again (hits land when they look) */
	lf_online_world_request(self->world, LF_WORLD_ACTION_SHOOT, entity, NULL, LF_WORLD_ACTION_LANDED);
	return FALSE;
}

/* U17.5: the player's spell reached a puppet: the realm casts it for
 * real (its cost in the realm's spell points, its resistances) */
static gboolean
on_spell_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	LfWorldGame *self;
	LfEffectBundle *last;
	LfEntity *player;
	guint64 entity;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || self->session == NULL ||
	    lf_hook_event_get_int(event, "caster-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	entity = puppet_entity(self, (guint64)lf_hook_event_get_int(event, "target-load-id", 0));
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (entity == 0 || player == NULL)
		return FALSE;
	/* a touch spell hits while it is still the ready spell (the last
	 * spell is set when the release is over); a missile after */
	last = lf_effect_manager_get_ready_spell(lf_entity_get_effects(player));
	if (last == NULL)
		last = lf_effect_manager_get_last_spell(lf_entity_get_effects(player));
	text = last != NULL ? lf_world_spell_to_text(lf_effect_bundle_get_settings(last)) : NULL;
	if (text != NULL)
		lf_online_world_request(self->world, LF_WORLD_ACTION_CAST, entity, text,
		                        LF_WORLD_ACTION_LANDED);
	return FALSE;
}

/* the replicated body of the group member @display_name (0: not seen) */
static guint64
member_body(
	LfWorldGame *self,
	const gchar *display_name
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(self->client);
	for (i = 0; ids != NULL && i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(self->client, id, &kind, &name, NULL, NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_PLAYER && g_strcmp0(name, display_name) == 0)
			return id;
	}
	return 0;
}

/*
 * on_spell_cast:
 * M17 integration (M16 left the party target an account: other players
 * had no bodies to aim at): the player casts a touch or single-target
 * spell while a member of the online group is the party target
 * (/target Name, a party frame) and its body is in the realm-run room:
 * the realm casts it at that body (a heal heals the member there; a
 * hostile spell asks the realm's harm guard).  The local cast is called
 * off before any spell point is spent, so the spell stays ready; the
 * realm takes its own spell points and answers with its events.
 */
static gboolean
on_spell_cast(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	LfEffectBundleSettings *settings;
	LfWorldGame *self;
	LfOnlineParty *party;
	LfPartyMember *member;
	LfEffectBundle *ready;
	LfEntity *player;
	const gchar *target;
	guint64 body;

	self = (LfWorldGame *)user_data;
	if (!self->deferring || self->session == NULL || self->client == NULL ||
	    lf_hook_event_get_int(event, "caster-load-id", 0) != (gint64)LF_ENTITY_PLAYER_LOAD_ID)
		return FALSE;
	party = lf_online_party_get_for_client(self->client);
	target = party != NULL ? lf_online_party_get_target(party) : NULL;
	member = target != NULL ? lf_online_party_get_member(party, target) : NULL;
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (member == NULL || player == NULL)
		return FALSE;
	ready = lf_effect_manager_get_ready_spell(lf_entity_get_effects(player));
	settings = ready != NULL ? lf_effect_bundle_get_settings(ready) : NULL;
	if (settings == NULL || (settings->target != LF_EFFECT_TARGET_TOUCH &&
	                         settings->target != LF_EFFECT_TARGET_SINGLE_AT_RANGE))
		return FALSE;
	body = member_body(self, member->display_name);
	text = body != 0 ? lf_world_spell_to_text(settings) : NULL;
	if (text == NULL)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	lf_online_world_request(self->world, LF_WORLD_ACTION_CAST, body, text, 0);
	return FALSE;
}

/* online, rest never skips the realm's time: the server heals instead */
static gboolean
on_rest_start(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;

	self = (LfWorldGame *)user_data;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	lf_online_world_request(self->world, LF_WORLD_ACTION_REST, 0, NULL, 0);
	return FALSE;
}

/* a string field of @event (a copy), @fallback when absent */
static gchar *
field_dup(
	LfHookEvent *event,
	const gchar *key,
	const gchar *fallback
){
	const gchar *value;

	value = lf_hook_event_get_string(event, key);
	return g_strdup(value != NULL ? value : fallback);
}

/* online, a fast journey waits for the realm instead of skipping time */
static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *mode = NULL;
	g_autofree gchar *speed = NULL;
	g_autofree gchar *sleep = NULL;
	g_autofree gchar *transport = NULL;
	g_autofree gchar *destination = NULL;
	LfWorldGame *self;
	gint64 minutes;
	gint x;
	gint y;

	self = (LfWorldGame *)user_data;
	if (self->granted || self->client == NULL ||
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	mode = field_dup(event, "mode", "fast");
	if (g_strcmp0(mode, "fast") != 0)
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	if (self->travelling) {
		post(self, LF_TR("You are already waiting for a journey."));
		return FALSE;
	}
	x = (gint)lf_hook_event_get_int(event, "map-x", -1);
	y = (gint)lf_hook_event_get_int(event, "map-y", -1);
	minutes = lf_hook_event_get_int(event, "minutes", 0);
	if (x < 0 || y < 0 || x >= LF_WORLD_MAP_WIDTH || y >= LF_WORLD_MAP_HEIGHT || minutes <= 0)
		return FALSE;
	speed = field_dup(event, "speed", "cautious");
	sleep = field_dup(event, "sleep", "inn");
	transport = field_dup(event, "transport", "foot");
	destination = field_dup(event, "destination", "");
	lf_travel_options_init(&self->travel_options);
	self->travel_options.speed_cautious = g_strcmp0(speed, "cautious") == 0;
	self->travel_options.sleep_inn = g_strcmp0(sleep, "inn") == 0;
	self->travel_options.travel_ship = g_strcmp0(transport, "ship") == 0;
	self->travel_x = x;
	self->travel_y = y;
	if (destination[0] == '\0') {
		g_free(destination);
		destination = g_strdup_printf("%d,%d", x, y);
	}
	/* the realm's name limit; the name is only what the player is told */
	if (strlen(destination) > LF_ONLINE_MAX_DISPLAY_NAME * 2)
		destination[g_utf8_find_prev_char(destination, destination +
		                                  LF_ONLINE_MAX_DISPLAY_NAME * 2) - destination] = '\0';
	/* the realm plans and prices it again: these are only the choices */
	self->travelling = lf_online_world_request(
		self->world, LF_WORLD_ACTION_TRAVEL, lf_world_travel_target(x, y), destination,
		lf_world_travel_number(MIN(minutes, (gint64)LF_WORLD_TRAVEL_MAX_MINUTES),
		                       (self->travel_options.speed_cautious ? LF_WORLD_TRAVEL_CAUTIOUS : 0u) |
		                       (self->travel_options.sleep_inn ? LF_WORLD_TRAVEL_INN : 0u) |
		                       (self->travel_options.travel_ship ? LF_WORLD_TRAVEL_SHIP : 0u)));
	return FALSE;
}

/* the replicated door standing at @at, 0 for none */
static guint64
server_door_at(
	LfWorldGame  *self,
	const gfloat *at
){
	g_autoptr(GArray) ids = NULL;
	guint i;

	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (lf_online_client_get_entity(self->client, id, &kind, NULL, pos, NULL, NULL) &&
		    kind == LF_ONLINE_ENTITY_DOOR && fabs(pos[0] - at[0]) < DOOR_MATCH &&
		    fabs(pos[1] - at[1]) < DOOR_MATCH && fabs(pos[2] - at[2]) < DOOR_MATCH)
			return id;
	}
	return 0;
}

/* the player worked a door: the server's door turns instead */
static gboolean
on_door(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	gfloat at[3];
	gint64 load_id;
	guint64 door;

	self = (LfWorldGame *)user_data;
	if (!self->deferring)
		return FALSE;
	load_id = lf_hook_event_get_int(event, "load-id", 0);
	if (g_hash_table_remove(self->echoes, GINT_TO_POINTER((gint)load_id)))
		return FALSE;
	at[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	at[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	at[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	door = server_door_at(self, at);
	if (door != 0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_USE, door, NULL, 0);
	return FALSE;
}

/* the session's own doors follow the server's */
static void
follow_doors(
	LfWorldGame *self,
	LfSession   *session
){
	LfActionSystem *actions;
	LfScene *scene;
	guint i;

	actions = lf_session_get_action_system(session);
	scene = lf_world_get_scene(lf_session_get_world(session));
	if (actions == NULL || scene == NULL)
		return;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		LfOnlineEntityKind kind;
		gfloat at[3];
		guint32 flags;
		guint64 door;
		gboolean open;

		object = lf_scene_get_object(scene, i);
		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_action_system_is_moving(actions, object))
			continue;
		lf_scene_object_get_position(object, at);
		door = server_door_at(self, at);
		if (door == 0 ||
		    !lf_online_client_get_entity(self->client, door, &kind, NULL, NULL, NULL, &flags))
			continue;
		open = (flags & LF_WORLD_DOOR_OPEN) != 0;
		if (open != lf_scene_object_get_open(object)) {
			g_autoptr(GError) error = NULL;

			/* the hook this fires is the server's own change: no echo back */
			g_hash_table_add(self->echoes,
			                 GINT_TO_POINTER((gint)lf_scene_object_get_load_id(object)));
			if (!lf_action_system_toggle_door(actions, object, &error))
				g_hash_table_remove(self->echoes,
				                    GINT_TO_POINTER((gint)lf_scene_object_get_load_id(object)));
		}
	}
}

/*
 * tab targeting: a puppet is the realm's foe; the targeting sees it
 * hostile (the town watch's friendly) with the realm's entity id, so the
 * target goes over the wire by id and /assist finds the same foe.
 */
static void
amend_puppet(
	LfTargeting  *targeting,
	LfTargetUnit *unit,
	gpointer      user_data
){
	LfWorldGame *self;
	guint64 realm;

	(void)targeting;
	self = (LfWorldGame *)user_data;
	if (unit->kind != LF_TARGET_KIND_ENTITY || unit->id == LF_ENTITY_PLAYER_LOAD_ID)
		return;
	realm = puppet_entity(self, unit->id);
	if (realm == 0)
		return;
	unit->realm_id = realm;
	unit->reaction = g_hash_table_contains(self->allies, &realm) ? LF_TARGET_REACTION_FRIENDLY
	                                                             : LF_TARGET_REACTION_HOSTILE;
	/* the puppet's own mind is not the realm's: what it fights comes from
	 * the realm (unit-target, lf-targeting-online.c) */
	unit->target_kind = LF_TARGET_KIND_NONE;
	unit->target_id = 0;
}

/* the session's foes leave and puppets stand where the server's are */
static void
follow_foes(
	LfWorldGame *self,
	LfSession   *session,
	gboolean     replace_own
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GPtrArray) gone = NULL;
	g_autoptr(GHashTable) seen = NULL;
	LfEntityManager *entities;
	LfOverworld *overworld;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gfloat origin[3];
	gboolean exterior;
	guint i;

	entities = lf_session_get_entities(session);
	if (entities == NULL)
		return;
	puppets_check_space(self);
	/* the session's own enemies: the server runs this room's foes (an exterior keeps its own:
	 * only the raids' foes are the server's there) */
	gone = g_ptr_array_new();
	for (i = 0; replace_own && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		/* U19.2: a rival player's puppet is PvP's, not the session's */
		if (entity != NULL && LF_IS_ENEMY(entity) &&
		    puppet_entity(self, lf_entity_get_load_id(entity)) == 0 &&
		    g_object_get_data(G_OBJECT(entity), "lf-pvp-rival") == NULL)
			g_ptr_array_add(gone, entity);
	}
	for (i = 0; i < gone->len; i++)
		lf_entity_manager_remove(entities, LF_ENTITY(g_ptr_array_index(gone, i)));

	/* outside, the realm's positions are in the pixel's fixed frame (G1) */
	exterior = room_frame(self, session, origin);
	overworld = exterior ? lf_world_get_overworld(lf_session_get_world(session)) : NULL;
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble yaw;
		guint32 flags;
		guint64 *id;
		LfEnemy *puppet;
		gfloat feet[3];
		gfloat ground;

		id = &g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, *id, &kind, NULL, pos, &yaw, &flags) ||
		    kind != LF_ONLINE_ENTITY_FOE)
			continue;
		feet[0] = (gfloat)pos[0] + origin[0];
		feet[1] = (gfloat)pos[1] + origin[1];
		feet[2] = (gfloat)pos[2] + origin[2];
		/* the realm walks its foes in straight lines: outside they keep to the terrain here */
		if (overworld != NULL && lf_overworld_get_ground_height(overworld, feet[0], feet[2], &ground))
			feet[1] = ground;
		if ((flags & LF_WORLD_FOE_ALLY) != 0)
			g_hash_table_replace(self->allies, g_memdup2(id, sizeof(*id)), GINT_TO_POINTER(TRUE));
		puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, id);
		if (puppet == NULL) {
			g_autoptr(GError) error = NULL;

			if (lf_world_flags_get_mobile(flags) < 0)
				continue;
			puppet = lf_entity_manager_spawn_enemy(entities, lf_world_flags_get_mobile(flags), feet,
			                                       &error);
			if (puppet == NULL)
				continue;
			lf_enemy_set_hostile(puppet, FALSE);
			/* a puppet is never remembered with its space: it stands for the realm's foe only */
			lf_entity_set_saved(LF_ENTITY(puppet), FALSE);
			/* a puppet carries nothing: the loot is the server's */
			lf_item_collection_clear(lf_entity_get_items(LF_ENTITY(puppet)));
			lf_entity_set_gold(LF_ENTITY(puppet), 0);
			g_hash_table_insert(self->puppets, g_memdup2(id, sizeof(*id)), g_object_ref(puppet));
		}
		lf_entity_set_position(LF_ENTITY(puppet), feet);
		/*
		 * the gaps unit: the realm's health (in percent of its own maximum,
		 * bits 8 .. 15 of the flags) on the puppet's own scale, so the
		 * target frame and the health bars show the realm's blows; a
		 * living foe keeps at least 1 (its death is the realm's: it leaves)
		 */
		{
			gint max_health;
			gint health;

			max_health = lf_entity_get_max_health(LF_ENTITY(puppet));
			health = (gint)(((gint64)max_health * (gint64)MIN(lf_world_flags_get_health_percent(flags), 100u)) /
			                100);
			health = CLAMP(health, 1, MAX(max_health, 1));
			if (health != lf_entity_get_health(LF_ENTITY(puppet)))
				lf_entity_set_health(LF_ENTITY(puppet), health);
		}
		puppet_rank(self, puppet, *id, flags);
		g_hash_table_add(seen, id);
	}
	/* foes the server no longer shows as foes leave; the gaps unit: a
	 * slain one (its entity a dead body now) stays as its corpse until
	 * the realm takes the body away */
	g_hash_table_iter_init(&iter, self->puppets);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		LfOnlineEntityKind kind;
		guint32 flags;

		if (g_hash_table_contains(seen, key))
			continue;
		if (lf_online_client_get_entity(self->client, *(guint64 *)key, &kind, NULL, NULL, NULL, &flags) &&
		    kind == LF_ONLINE_ENTITY_LOOT && (flags & LF_WORLD_FOE_DEAD) != 0) {
			make_corpse(LF_ENTITY(value));
			continue;
		}
		g_hash_table_remove(self->allies, key);
		lf_entity_manager_remove(entities, LF_ENTITY(value));
		g_hash_table_iter_remove(&iter);
	}
}

/*
 * puppet_rank:
 * The gaps unit G5: a realm foe's rank (a finder delve's elite or
 * champion, a revenant) and its fire aura on its puppet: M11's look
 * (lf_foes_apply_look(): the size and glow) and the realm's name for it
 * ("Given the Epithet").  The puppet fights nothing (the realm does).
 */
static void
puppet_rank(
	LfWorldGame *self,
	LfEnemy     *puppet,
	guint64      entity,
	guint32      flags
){
	g_autofree gchar *name = NULL;
	LfFoes *foes;
	guint affixes;
	gint rank;

	rank = lf_world_flags_get_rank(flags);
	affixes = (flags & LF_WORLD_FOE_AURA) != 0 ? 1u << LF_FOE_AFFIX_FIRE_AURA : 0u;
	if ((gint)lf_enemy_get_rank(puppet) == rank && lf_enemy_get_affixes(puppet) == affixes)
		return;
	lf_enemy_set_rank(puppet, (LfFoeRank)CLAMP(rank, 0, (gint)LF_FOE_RANK_CHAMPION), affixes, 1.0);
	if (lf_online_client_get_entity(self->client, entity, NULL, &name, NULL, NULL, NULL) && name != NULL &&
	    name[0] != '\0')
		lf_entity_set_name(LF_ENTITY(puppet), name);
	foes = self->session != NULL ? lf_foes_get_for_session(self->session) : NULL;
	if (foes != NULL)
		lf_foes_apply_look(foes, puppet);
}

/* ------------------------------------------------------------------ */
/* G2: the realm's standing people and furniture                      */

/* load ids of the people that stand for the realm's: flag | entity */
#define FIGURE_NPC_LOAD_ID_FLAG (G_GUINT64_CONSTANT(0x5245414c00000000))

/* takes every person and prop of the realm out of the session */
static void
drop_figures(
	LfWorldGame *self,
	LfSession   *session
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	LfNpcManager *npcs;
	LfScene *scene;

	npcs = session != NULL ? lf_session_get_npcs(session) : NULL;
	g_hash_table_iter_init(&iter, self->figure_npcs);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		if (npcs != NULL)
			(void)lf_npc_manager_remove(npcs, LF_NPC(value));
	g_hash_table_remove_all(self->figure_npcs);
	scene = session != NULL ? lf_world_get_scene(lf_session_get_world(session)) : NULL;
	g_hash_table_iter_init(&iter, self->figure_props);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gint model;

		model = GPOINTER_TO_INT(value) - 1;
		if (scene != NULL && (gpointer)scene == self->figure_scene && model >= 0 &&
		    (guint)model < lf_scene_get_model_count(scene))
			lf_scene_set_model_visible(scene, (guint)model, FALSE);
	}
	g_hash_table_remove_all(self->figure_props);
}

/* a prop's model at the realm's position, turned by its yaw (the estate
 * draws its furniture so: on its lowest point, Unity's Z mirrored) */
static gint
add_prop(
	LfSession    *session,
	LfScene      *scene,
	guint32       model_id,
	const gfloat *feet,
	gdouble       yaw
){
	g_autoptr(GError) error = NULL;
	LfTransform unity;
	LfTransform engine;
	LfMesh *mesh;
	gfloat pos[3];
	gfloat rot[3];
	gfloat min[3];
	gfloat max[3];

	if (lf_session_get_assets(session) == NULL)
		return -1;
	mesh = lf_assets_get_mesh(lf_session_get_assets(session), model_id, &error);
	if (mesh == NULL) {
		g_debug("online: prop model %u: %s", model_id, error != NULL ? error->message : "missing");
		return -1;
	}
	lf_mesh_get_bounds(lf_mesh_get_original(mesh), min, max);
	pos[0] = feet[0];
	pos[1] = feet[1] + max[1] * LF_WORLD_SCALE;
	pos[2] = -feet[2];
	rot[0] = 0.0f;
	rot[1] = (gfloat)yaw;
	rot[2] = 0.0f;
	lf_transform_unity_trs(pos, rot, NULL, &unity);
	lf_transform_from_unity(&unity, &engine);
	return lf_scene_add_model_mesh(scene, mesh, &engine, FALSE, &error);
}

/*
 * follow_figures:
 * The realm's people (LF_ONLINE_ENTITY_NPC: a business's staff, a plan's
 * standing people) stand in the session as static people with the look
 * their flags carry (lf_staff_npc_new()), moved where the realm says;
 * its props (LF_ONLINE_ENTITY_PROP: furniture) are drawn with their
 * models.  What the realm no longer shows leaves; a new space starts
 * afresh (its people and models went with the old one).
 */
static void
follow_figures(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	LfNpcManager *npcs;
	LfScene *scene;
	gfloat origin[3];
	guint i;

	npcs = lf_session_get_npcs(session);
	scene = lf_world_get_scene(lf_session_get_world(session));
	if ((gpointer)scene != self->figure_scene) {
		/* the old space's people and models are gone with it */
		g_hash_table_remove_all(self->figure_npcs);
		g_hash_table_remove_all(self->figure_props);
		self->figure_scene = scene;
	}
	(void)room_frame(self, session, origin);
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		g_autofree gchar *name = NULL;
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble yaw;
		guint32 flags;
		guint64 *id;
		gfloat feet[3];

		id = &g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, *id, &kind, &name, pos, &yaw, &flags) ||
		    (kind != LF_ONLINE_ENTITY_NPC && kind != LF_ONLINE_ENTITY_PROP))
			continue;
		feet[0] = (gfloat)pos[0] + origin[0];
		feet[1] = (gfloat)pos[1] + origin[1];
		feet[2] = (gfloat)pos[2] + origin[2];
		if (kind == LF_ONLINE_ENTITY_NPC) {
			LfNpc *npc;

			if (npcs == NULL)
				continue;
			npc = (LfNpc *)g_hash_table_lookup(self->figure_npcs, id);
			if (npc == NULL) {
				npc = lf_staff_npc_new(FIGURE_NPC_LOAD_ID_FLAG | (*id & G_GUINT64_CONSTANT(0xffffffff)), name,
				                       flags, feet);
				lf_npc_manager_add(npcs, npc);
				g_hash_table_insert(self->figure_npcs, g_memdup2(id, sizeof(*id)), npc);
			} else {
				lf_npc_set_position(npc, feet);
			}
		} else if (!g_hash_table_contains(self->figure_props, id) && scene != NULL) {
			gint model;

			model = add_prop(session, scene, flags, feet, yaw);
			/* a model that does not load is remembered too: it is not asked again */
			g_hash_table_insert(self->figure_props, g_memdup2(id, sizeof(*id)), GINT_TO_POINTER(model + 1));
		}
		g_hash_table_add(seen, id);
	}
	/* what the realm no longer shows leaves */
	g_hash_table_iter_init(&iter, self->figure_npcs);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(seen, key))
			continue;
		if (npcs != NULL)
			(void)lf_npc_manager_remove(npcs, LF_NPC(value));
		g_hash_table_iter_remove(&iter);
	}
	g_hash_table_iter_init(&iter, self->figure_props);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		gint model;

		if (g_hash_table_contains(seen, key))
			continue;
		model = GPOINTER_TO_INT(value) - 1;
		if (scene != NULL && model >= 0 && (guint)model < lf_scene_get_model_count(scene))
			lf_scene_set_model_visible(scene, (guint)model, FALSE);
		g_hash_table_iter_remove(&iter);
	}
}

guint
lf_world_game_get_figure_count(
	LfWorldGame        *self,
	LfOnlineEntityKind  kind
){
	g_return_val_if_fail(self != NULL, 0);

	if (kind == LF_ONLINE_ENTITY_NPC)
		return g_hash_table_size(self->figure_npcs);
	if (kind == LF_ONLINE_ENTITY_PROP)
		return g_hash_table_size(self->figure_props);
	return 0;
}

/* ------------------------------------------------------------------ */
/* The realm's containers in the loot window                          */

/*
 * Every container and body the realm publishes in the room (a replicated
 * "loot" entity) gets a remote LfContainer in the session's loot system
 * (lf_container_set_remote()): drawn as a pile, opened with the normal
 * loot window, never saved.  Coming within reach asks the realm what it
 * holds (open); the answer fills it with the real items (their states,
 * fresh uids here).  Taking from it in the window is a request
 * (LfLootSystem::remote-take -> take): the item leaves the pile at once
 * and arrives through the realm's grant, or the pile is refilled when
 * the realm refused.
 */

static void
drop_proxy(
	LfWorldGame *self,
	LfContainer *container
){
	guint i;
	LfItemCollection *items;

	items = lf_container_get_items(container);
	for (i = 0; i < lf_item_collection_get_count(items); i++)
		g_hash_table_remove(self->proxy_items,
		                    GSIZE_TO_POINTER((gsize)lf_item_get_uid(lf_item_collection_get_item(items, i))));
	if (self->loot != NULL)
		lf_loot_system_remove(self->loot, container);
}

static void
drop_proxies(LfWorldGame *self)
{
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		drop_proxy(self, LF_CONTAINER(value));
	g_hash_table_remove_all(self->proxies);
	g_hash_table_remove_all(self->proxy_items);
	self->looked_into = 0;
}

/* the realm's last contents go into their pile */
static void
fill_proxy(LfWorldGame *self)
{
	g_autoptr(GVariant) contents = NULL;
	g_autoptr(GVariant) items = NULL;
	LfItemTemplateTable *templates;
	LfItemCollection *collection;
	LfContainer *container;
	GVariantIter iter;
	guint64 entity;
	guint64 id;
	guint32 gold;
	guint32 value;
	const gchar *name;
	guint8 tier;
	GVariant *state;
	guint i;

	contents = lf_online_world_get_contents(self->world, &entity);
	container = contents != NULL ? (LfContainer *)g_hash_table_lookup(self->proxies, &entity) : NULL;
	if (container == NULL || self->session == NULL)
		return;
	templates = lf_session_get_item_templates(self->session);
	collection = lf_container_get_items(container);
	for (i = 0; i < lf_item_collection_get_count(collection); i++)
		g_hash_table_remove(self->proxy_items,
		                    GSIZE_TO_POINTER((gsize)lf_item_get_uid(lf_item_collection_get_item(collection, i))));
	lf_item_collection_clear(collection);
	g_variant_get_child(contents, 1, "u", &gold);
	if (gold > 0 && templates != NULL) {
		g_autoptr(LfItem) coins = NULL;

		coins = lf_item_new_gold(templates, (gint)gold);
		if (coins != NULL) {
			g_hash_table_insert(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(coins)),
			                    GSIZE_TO_POINTER((gsize)0));
			lf_item_collection_add(collection, coins);
		}
	}
	items = g_variant_get_child_value(contents, 2);
	g_variant_iter_init(&iter, items);
	while (templates != NULL &&
	       g_variant_iter_next(&iter, "(t&syu@ay)", &id, &name, &tier, &value, &state)) {
		g_autoptr(GVariant) owned = state;
		g_autoptr(GVariant) dict = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfItem) item = NULL;
		g_autoptr(LfItem) fresh = NULL;

		/* the realm's bytes: checked in full like a received item */
		bytes = g_variant_get_data_as_bytes(owned);
		dict = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
		if (!g_variant_is_normal_form(dict))
			continue;
		item = lf_item_new_from_state(templates, dict, NULL);
		if (item == NULL)
			continue;
		fresh = lf_item_new(templates, lf_item_get_group(item), lf_item_get_group_index(item), NULL);
		if (fresh != NULL)
			lf_item_set_uid(item, lf_item_get_uid(fresh));
		g_hash_table_insert(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)),
		                    GSIZE_TO_POINTER((gsize)id));
		lf_item_collection_add(collection, item);
	}
	/* G1 (U17.1): a loot window opened before the contents came shows them now */
	if (self->hooks != NULL && lf_session_get_player(self->session) != NULL) {
		g_autoptr(LfHookEvent) changed = NULL;

		changed = lf_hook_event_new(LF_HOOK_INVENTORY_CHANGED);
		lf_hook_event_set_subject(changed, G_OBJECT(lf_session_get_player(self->session)));
		lf_hook_event_set_string(changed, "reason", "realm-contents");
		lf_hook_bus_emit(self->hooks, changed);
	}
}

/*
 * on_container_opened:
 * G1 (U17.1): the loot window opened a pile of the realm (from as far as
 * the game's activation reaches, or before its contents came): ask the
 * realm what it holds now; fill_proxy() refreshes the window.
 */
static void
on_container_opened(
	LfSession   *session,
	LfContainer *container,
	gpointer     user_data
){
	LfWorldGame *self;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	(void)session;
	self = (LfWorldGame *)user_data;
	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (value != (gpointer)container)
			continue;
		if (lf_online_world_request(self->world, LF_WORLD_ACTION_OPEN, *(guint64 *)key, NULL, 0)) {
			self->looked_into = *(guint64 *)key;
			self->looked_at_us = g_get_monotonic_time();
		}
		return;
	}
}

/* the window takes from a pile of the realm: a request instead */
static gboolean
on_remote_take(
	LfLootSystem *loot,
	LfContainer  *container,
	LfItem       *item,
	gpointer      user_data
){
	LfWorldGame *self;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gpointer realm_id;
	guint64 entity;

	(void)loot;
	self = (LfWorldGame *)user_data;
	entity = 0;
	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, &key, &value))
		if (value == (gpointer)container)
			entity = *(guint64 *)key;
	if (entity == 0 || !g_hash_table_lookup_extended(self->proxy_items,
	                                                  GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)),
	                                                  NULL, &realm_id))
		return FALSE;
	if (!lf_online_world_request(self->world, LF_WORLD_ACTION_TAKE, entity, NULL,
	                             (guint)GPOINTER_TO_SIZE(realm_id)))
		return FALSE;
	/* it leaves the pile now; a refusal brings the realm's contents back */
	g_hash_table_remove(self->proxy_items, GSIZE_TO_POINTER((gsize)lf_item_get_uid(item)));
	lf_item_collection_remove(lf_container_get_items(container), item);
	return TRUE;
}

/* a pile for every container and body the realm shows; open the nearest */
static void
follow_loot(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GArray) ids = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gfloat feet[3];
	gfloat origin[3];
	gdouble best;
	guint64 nearest;
	guint i;

	if (self->loot == NULL)
		return;
	lf_session_get_player_position(session, feet);
	/* G1: outside, the realm's piles stand in the pixel's fixed frame */
	room_frame(self, session, origin);
	feet[0] -= origin[0];
	feet[1] -= origin[1];
	feet[2] -= origin[2];
	seen = g_hash_table_new(g_int64_hash, g_int64_equal);
	ids = lf_online_client_list_entities(self->client);
	best = PROXY_REACH * PROXY_REACH;
	nearest = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		g_autofree gchar *name = NULL;
		LfContainer *container;
		gdouble pos[3];
		gdouble d;
		guint32 flags;
		guint64 *id;
		gfloat at[3];

		id = &g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, *id, &kind, &name, pos, NULL, &flags) ||
		    kind != LF_ONLINE_ENTITY_LOOT)
			continue;
		at[0] = (gfloat)pos[0] + origin[0];
		at[1] = (gfloat)pos[1] + origin[1];
		at[2] = (gfloat)pos[2] + origin[2];
		container = (LfContainer *)g_hash_table_lookup(self->proxies, id);
		if (container == NULL) {
			/* a slain foe's body lies as a pile; a chest is a treasure pile */
			container = lf_container_new((flags & LF_WORLD_FOE_DEAD) != 0
			                             ? LF_CONTAINER_KIND_DROPPED_LOOT
			                             : LF_CONTAINER_KIND_RANDOM_TREASURE,
			                             PROXY_LOAD_ID_BASE | (*id & G_GUINT64_CONSTANT(0xFFFFFFFFFFFF)),
			                             at);
			lf_container_set_remote(container, TRUE);
			if (name != NULL && name[0] != '\0')
				lf_container_set_name(container, name);
			/* G1 (M18): a slain beast's body is skinned through the realm, which checks it */
			if ((flags & LF_WORLD_FOE_DEAD) != 0 && lf_world_flags_get_mobile(flags) >= 0) {
				g_object_set_data(G_OBJECT(container), LF_PROFESSIONS_BODY_MOBILE_KEY,
				                  GINT_TO_POINTER(lf_world_flags_get_mobile(flags) + 1));
				g_object_set_data_full(G_OBJECT(container), LF_WORLD_BODY_ENTITY_KEY,
				                       g_memdup2(id, sizeof(*id)), g_free);
			}
			g_hash_table_insert(self->proxies, g_memdup2(id, sizeof(*id)), container);
			lf_loot_system_add(self->loot, container);
		} else {
			/* a pile outside follows the floating origin (and a moved body) */
			lf_container_set_position(container, at);
		}
		g_hash_table_add(seen, id);
		d = (pos[0] - feet[0]) * (pos[0] - feet[0]) + (pos[1] - feet[1]) * (pos[1] - feet[1]) +
		    (pos[2] - feet[2]) * (pos[2] - feet[2]);
		if (d < best) {
			best = d;
			nearest = *id;
		}
	}
	g_hash_table_iter_init(&iter, self->proxies);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_hash_table_contains(seen, key))
			continue;
		drop_proxy(self, LF_CONTAINER(value));
		g_hash_table_iter_remove(&iter);
	}
	/* the nearest within reach: what it holds, once (again after a second) */
	if (nearest != 0 && (nearest != self->looked_into ||
	                     g_get_monotonic_time() - self->looked_at_us > 5 * G_USEC_PER_SEC)) {
		if (lf_online_world_request(self->world, LF_WORLD_ACTION_OPEN, nearest, NULL, 0)) {
			self->looked_into = nearest;
			self->looked_at_us = g_get_monotonic_time();
		}
	}
}

/* ------------------------------------------------------------------ */
/* Locks and bashing                                                  */

/*
 * The player works a door of a realm room: the activation is the
 * realm's (consumed here): steal mode picks the lock (pick), any other
 * mode opens or shuts it (use).
 */
/* whether the look ray passes through a standing column at @foot (an offline gate's test) */
static gboolean
ray_hits_column(
	const gfloat *eye,
	const gfloat *direction,
	const gfloat *foot,
	gfloat        radius,
	gfloat        height,
	gfloat        reach
){
	guint step;

	for (step = 0; step <= 40; step++) {
		gfloat t;
		gfloat p[3];
		gfloat dx;
		gfloat dz;

		t = reach * (gfloat)step / 40.0f;
		p[0] = eye[0] + direction[0] * t;
		p[1] = eye[1] + direction[1] * t;
		p[2] = eye[2] + direction[2] * t;
		dx = p[0] - foot[0];
		dz = p[2] - foot[2];
		if (dx * dx + dz * dz <= radius * radius && p[1] >= foot[1] - 0.5f && p[1] <= foot[1] + height)
			return TRUE;
	}
	return FALSE;
}

/*
 * M19: the gate's portal of the player's town (in the realm's news), in
 * engine space, standing on the ground; FALSE when none stands here.
 */
static gboolean
raid_portal(
	LfWorldGame *self,
	gfloat      *out_foot
){
	g_autoptr(LfRaid) raid = NULL;
	gboolean sigil;

	/* the raid mark the compass shows: a gate's portal near the player, in engine space */
	if (self->session == NULL || self->client == NULL ||
	    lf_world_get_space(lf_session_get_world(self->session)) != LF_SPACE_EXTERIOR ||
	    !lf_online_world_get_raid_mark(self->world, self->session, &sigil, out_foot, &raid))
		return FALSE;
	return !sigil && raid != NULL && raid->kind == LF_RAID_KIND_GATE;
}

/* asks the realm for a gate's plane or its sigil, at most once a second */
static void
raid_ask(
	LfWorldGame *self,
	const gchar *what
){
	gint64 now;

	now = g_get_monotonic_time();
	if (self->asked_us != 0 && now - self->asked_us < G_USEC_PER_SEC)
		return;
	self->asked_us = now;
	lf_online_world_request(self->world, LF_WORLD_ACTION_RAID, 0, what, 0);
}

/* the activate key on a gate's portal (step in) or on its plane's sigil stone (take it) */
static gboolean
raid_activate(LfWorldGame *self)
{
	gdouble sigil[3];
	gfloat eye[3];
	gfloat direction[3];
	gfloat foot[3];

	if (self->session == NULL || self->client == NULL ||
	    lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE ||
	    !lf_session_get_player_ray(self->session, eye, direction))
		return FALSE;
	if (lf_online_world_get_sigil(self->world, lf_online_client_get_room(self->client), sigil)) {
		foot[0] = (gfloat)sigil[0];
		foot[1] = (gfloat)sigil[1] - 1.0f;
		foot[2] = (gfloat)sigil[2];
		if (!ray_hits_column(eye, direction, foot, 0.6f, 2.0f, LF_GATES_REACH))
			return FALSE;
		raid_ask(self, "sigil");
		return TRUE;
	}
	if (raid_portal(self, foot) &&
	    ray_hits_column(eye, direction, foot, LF_GATES_PORTAL_RADIUS, LF_GATES_PORTAL_HEIGHT,
	                    LF_GATES_REACH + LF_GATES_PORTAL_RADIUS)) {
		raid_ask(self, "enter");
		return TRUE;
	}
	return FALSE;
}

/* M19: walking into a gate's portal steps through it, as offline */
static void
raid_walk_in(LfWorldGame *self)
{
	gfloat foot[3];
	gfloat feet[3];
	gfloat dx;
	gfloat dz;

	if (self->session == NULL || !raid_portal(self, foot))
		return;
	lf_session_get_player_position(self->session, feet);
	dx = feet[0] - foot[0];
	dz = feet[2] - foot[2];
	if (dx * dx + dz * dz <= LF_GATES_ENTER_RADIUS * LF_GATES_ENTER_RADIUS &&
	    fabsf(feet[1] - foot[1]) < LF_GATES_PORTAL_HEIGHT)
		raid_ask(self, "enter");
}

/*
 * M19: the doors of a building a lost raid wrecked stay shut until the
 * town rebuilt it (the realm's town damage); the first try says why.
 */
static gboolean
on_building_locked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	gint key;

	self = (LfWorldGame *)user_data;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	key = (gint)lf_hook_event_get_int(event, "building-key", -1);
	if (!lf_online_world_is_wrecked(self->world, lf_online_client_get_room(self->client), key))
		return FALSE;
	lf_hook_event_vote(event, LF_HOOK_DECISION_DENY);
	if (self->told_key != key) {
		self->told_key = key;
		post(self, LF_TR("This building was wrecked by raiders; the town is rebuilding it."));
	}
	return FALSE;
}

static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	LfSceneObject *object;
	g_autofree gchar *mode = NULL;
	gfloat at[3];
	guint64 door;

	self = (LfWorldGame *)user_data;
	/* M19: a gate's portal or its plane's sigil stone in front of the player */
	if (raid_activate(self))
		return TRUE;
	if (!self->deferring)
		return FALSE;
	object = LF_IS_SCENE_OBJECT(lf_hook_event_get_subject(event))
	         ? LF_SCENE_OBJECT(lf_hook_event_get_subject(event)) : NULL;
	if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
		return FALSE;
	lf_scene_object_get_position(object, at);
	door = server_door_at(self, at);
	if (door == 0)
		return FALSE;
	mode = field_dup(event, "mode", "grab");
	lf_online_world_request(self->world, g_strcmp0(mode, "steal") == 0 ? LF_WORLD_ACTION_PICK
	                                                                   : LF_WORLD_ACTION_USE,
	                        door, NULL, 0);
	return TRUE;
}

/*
 * A swing that missed a puppet in reach is still the realm's blow: the
 * local to-hit is not the realm's.  A swing that hit nothing may hit a
 * realm door in front: a bash.
 */
static void
on_melee_miss(
	LfMelee  *melee,
	LfEntity *target,
	gpointer  user_data
){
	g_autoptr(GArray) ids = NULL;
	LfWorldGame *self;
	gfloat feet[3];
	gfloat yaw;
	gdouble forward[2];
	gdouble best;
	guint64 door;
	guint i;

	(void)melee;
	self = (LfWorldGame *)user_data;
	if (!self->deferring || self->session == NULL)
		return;
	if (target != NULL) {
		guint64 entity;
		LfEnemy *puppet;

		entity = puppet_entity(self, lf_entity_get_load_id(target));
		if (entity == 0 || g_hash_table_contains(self->allies, &entity))
			return;
		puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
		if (puppet != NULL &&
		    player_distance(self, LF_ENTITY(puppet)) <= LF_MELEE_REACH + 1.0)
			lf_online_world_request(self->world, LF_WORLD_ACTION_ATTACK, entity, NULL, 0);
		return;
	}
	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_look(self->session, &yaw, NULL);
	/* LfCameraRig: 0 degrees looks along +Z */
	forward[0] = sin((gdouble)yaw * G_PI / 180.0);
	forward[1] = cos((gdouble)yaw * G_PI / 180.0);
	ids = lf_online_client_list_entities(self->client);
	best = BASH_REACH;
	door = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble dx;
		gdouble dz;
		gdouble d;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(self->client, id, &kind, NULL, pos, NULL, NULL) ||
		    kind != LF_ONLINE_ENTITY_DOOR)
			continue;
		dx = pos[0] - feet[0];
		dz = pos[2] - feet[2];
		d = sqrt(dx * dx + dz * dz);
		/* in front: within 60 degrees of the look */
		if (d < best && (d < 0.3 || (dx * forward[0] + dz * forward[1]) / d > 0.5)) {
			best = d;
			door = id;
		}
	}
	if (door != 0)
		lf_online_world_request(self->world, LF_WORLD_ACTION_BASH, door, NULL, 0);
}

/*
 * The realm's weather: the server rolls each realm day's six climate
 * weathers and tells every player; they go into the session's weather
 * as a restored state with the realm's day, so the session's own daily
 * roll never runs for a day the realm told, and the next weather update
 * outside applies the realm's slot.
 */
static void
realm_weather(
	LfWorldGame *self,
	LfSession   *session
){
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GVariant) restored = NULL;
	g_autoptr(GError) error = NULL;
	GVariantBuilder slots;
	GVariantDict dict;
	guint8 values[LF_WORLD_WEATHER_SLOTS];
	LfWeather *weather;
	gint64 day;
	gint64 stamp;
	guint i;

	weather = lf_session_get_weather(session);
	if (weather == NULL || !lf_online_world_get_weather(self->world, &day, values))
		return;
	stamp = day;
	if (!self->weather_dirty) {
		LfWorldTime *time;
		gint64 today;

		/*
		 * G1 (U17.1): the session's clock passed midnight before the
		 * realm's weather of the new day arrived: the realm's last
		 * weather holds, stamped with the session's day, so the session
		 * never rolls a day of its own; the realm's message replaces it.
		 */
		time = lf_session_get_world_time(session);
		if (time == NULL)
			return;
		today = (gint64)(lf_world_time_to_classic(time) / (24 * 60));
		if (today <= day || today == self->weather_held)
			return;
		self->weather_held = today;
		stamp = today;
	}
	self->weather_dirty = FALSE;
	state = lf_weather_save_state(weather);
	g_variant_builder_init(&slots, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_WORLD_WEATHER_SLOTS; i++)
		g_variant_builder_add(&slots, "i", (gint32)values[i]);
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert_value(&dict, "slots", g_variant_builder_end(&slots));
	g_variant_dict_insert(&dict, "day", "x", stamp);
	g_variant_dict_insert(&dict, "initialized", "b", TRUE);
	restored = g_variant_ref_sink(g_variant_dict_end(&dict));
	if (!lf_weather_restore_state(weather, restored, &error))
		g_warning("online world: the realm's weather: %s", error->message);
}

/*
 * How much of the room the server runs: 0 nothing (the session's own
 * world), 1 everything (a dungeon or interior with the server's foes,
 * doors or loot) and 2 the foes of a raid in an exterior (M19: the
 * session's own world stays, a puppet stands for each of the server's
 * foes).
 */
static gint
room_mode(LfWorldGame *self)
{
	g_autoptr(GArray) ids = NULL;
	const gchar *room;
	gboolean exterior;
	guint i;

	room = lf_online_client_get_room(self->client);
	if (room == NULL)
		return 0;
	exterior = g_str_has_prefix(room, "exterior:");
	ids = lf_online_client_list_entities(self->client);
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;

		if (!lf_online_client_get_entity(self->client, g_array_index(ids, guint64, i), &kind, NULL,
		                                 NULL, NULL, NULL))
			continue;
		if (exterior) {
			/* the raids (and G1's server-run exteriors) put foes and their bodies here: puppets
			 * and the realm's piles beside the session's own world */
			if (kind == LF_ONLINE_ENTITY_FOE || kind == LF_ONLINE_ENTITY_LOOT)
				return 2;
		} else if (kind != LF_ONLINE_ENTITY_PLAYER && kind != LF_ONLINE_ENTITY_OBJECT &&
		           kind != LF_ONLINE_ENTITY_NPC && kind != LF_ONLINE_ENTITY_PROP) {
			/* G2: standing people and furniture are no fight of the realm's */
			return 1;
		}
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* The session                                                        */

/*
 * realm_encounters:
 * G1: in an exterior the realm runs (LF_WORLD_EVENT_ROOM) the realm rolls
 * the random encounters, so the session's own stay off there; anywhere
 * else (and offline) they run again as they did.
 */
static void
realm_encounters(
	LfWorldGame *self,
	LfSession   *session,
	gboolean     realm_runs
){
	LfEncounters *encounters;

	encounters = session != NULL ? lf_encounters_get_for_session(session) : NULL;
	if (encounters == NULL) {
		self->encounters_off = FALSE;
		return;
	}
	if (realm_runs && !self->encounters_off && lf_encounters_get_enabled(encounters)) {
		lf_encounters_set_enabled(encounters, FALSE);
		self->encounters_off = TRUE;
	} else if (!realm_runs && self->encounters_off) {
		lf_encounters_set_enabled(encounters, TRUE);
		/* the minutes while the realm rolled are not replayed here */
		lf_encounters_prevent_spawns(encounters, session);
		self->encounters_off = FALSE;
	}
}

static void
detach(LfWorldGame *self)
{
	spirit_leave(self);
	g_clear_pointer(&self->revenant_room, g_free);
	if (self->darkened && self->session != NULL && lf_session_get_lighting(self->session) != NULL)
		lf_lighting_set_dungeon_scale(lf_session_get_lighting(self->session), 1.0f);
	self->darkened = FALSE;
	realm_encounters(self, self->session, FALSE);
	if (self->session != NULL)
		g_clear_signal_handler(&self->opened_id, self->session);
	if (self->session != NULL) {
		LfMacroRunner *runner;
		LfBigContent *content;

		drop_puppets(self);
		drop_proxies(self);
		drop_figures(self, self->session);
		self->figure_scene = NULL;
		/* the big content plays offline again */
		content = lf_big_content_get_for_session(self->session);
		if (content != NULL) {
			lf_big_content_set_remote(content, NULL, NULL, NULL);
			lf_big_content_set_remote_effects(content, NULL);
		}
		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_WORLD_SLASH_OWNER);
		/* the gaps unit: the realm id <-> body lookups end with the session */
		if (g_object_get_data(G_OBJECT(self->session), LF_WORLD_GAME_SESSION_KEY) == self)
			g_object_set_data(G_OBJECT(self->session), LF_WORLD_GAME_SESSION_KEY, NULL);
		/* tab targeting: the puppets are plain entities again */
		if (lf_targeting_get_for_session(self->session) != NULL)
			lf_targeting_remove_owner(lf_targeting_get_for_session(self->session), LF_WORLD_SLASH_OWNER);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect(self->hooks, self->damage_id);
		lf_hook_bus_disconnect(self->hooks, self->arrow_id);
		lf_hook_bus_disconnect(self->hooks, self->spell_id);
		lf_hook_bus_disconnect(self->hooks, self->cast_id);
		lf_hook_bus_disconnect(self->hooks, self->rest_id);
		lf_hook_bus_disconnect(self->hooks, self->door_id);
		lf_hook_bus_disconnect(self->hooks, self->travel_id);
		lf_hook_bus_disconnect(self->hooks, self->activate_id);
		lf_hook_bus_disconnect(self->hooks, self->locked_id);
		lf_hook_bus_disconnect(self->hooks, self->died_id);
		lf_hook_bus_disconnect(self->hooks, self->picked_id);
		self->died_id = 0;
		self->picked_id = 0;
		g_clear_object(&self->hooks);
	}
	if (self->loot != NULL) {
		g_clear_signal_handler(&self->take_id, self->loot);
		g_object_remove_weak_pointer(G_OBJECT(self->loot), (gpointer *)&self->loot);
		self->loot = NULL;
	}
	if (self->melee != NULL) {
		g_clear_signal_handler(&self->miss_id, self->melee);
		g_object_remove_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->melee = NULL;
	}
	self->content_remote = FALSE;
	self->content_synced = FALSE;
	g_hash_table_remove_all(self->quest_board);
	self->deferring = FALSE;
	self->commands = FALSE;
	self->travelling = FALSE;
	self->weather_dirty = TRUE;
	g_clear_pointer(&self->cleared, g_free);
}

static gboolean on_content_died(LfHookEvent *event, gpointer user_data);
static void mark_realm_room(LfWorldGame *self);
static gboolean on_content_picked(LfHookEvent *event, gpointer user_data);

static void
attach(
	LfWorldGame *self,
	LfSession   *session
){
	detach(self);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data(G_OBJECT(session), LF_WORLD_GAME_SESSION_KEY, self);
	/* tab targeting: the realm's foes by their realm ids */
	lf_targeting_add_source(lf_targeting_attach(session), LF_WORLD_SLASH_OWNER, NULL, amend_puppet, self, NULL);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	/* late: after the rules changed the amount, before it is applied */
	self->damage_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DAMAGE, on_damage, self, NULL,
	                                      LF_HOOK_PRIORITY_LATE);
	self->arrow_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ARROW_LANDED, on_arrow_landed, self,
	                                     NULL, LF_HOOK_PRIORITY_LATE);
	self->spell_id = lf_hook_bus_connect(self->hooks, LF_HOOK_SPELL_HIT, on_spell_hit, self, NULL,
	                                     LF_HOOK_PRIORITY_DEFAULT);
	self->cast_id = lf_hook_bus_connect(self->hooks, LF_HOOK_SPELL_CAST, on_spell_cast, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->rest_id = lf_hook_bus_connect(self->hooks, LF_HOOK_REST_START, on_rest_start, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->door_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DOOR_OPENED, on_door, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->travel_id = lf_hook_bus_connect(self->hooks, LF_HOOK_TRAVEL_REQUEST, on_travel_request,
	                                      self, NULL, LF_HOOK_PRIORITY_DEFAULT);
	/* M19 (U19.4): kills and pick-ups the shared quests of the region count */
	self->died_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ENTITY_DIED, on_content_died, self, NULL,
	                                    LF_HOOK_PRIORITY_DEFAULT);
	self->picked_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ITEM_PICKED_UP, on_content_picked, self, NULL,
	                                      LF_HOOK_PRIORITY_DEFAULT);
	/* early: the realm's doors are worked before anything local runs */
	self->activate_id = lf_hook_bus_connect(self->hooks, LF_HOOK_ACTIVATE, on_activate, self, NULL,
	                                        LF_HOOK_PRIORITY_EARLY);
	/* M19: the doors of wrecked buildings; late: after the classic rules voted */
	self->locked_id = lf_hook_bus_connect(self->hooks, LF_HOOK_BUILDING_LOCKED, on_building_locked, self,
	                                      NULL, LF_HOOK_PRIORITY_LATE);
	self->loot = lf_session_get_loot(session);
	if (self->loot != NULL) {
		g_object_add_weak_pointer(G_OBJECT(self->loot), (gpointer *)&self->loot);
		self->take_id = g_signal_connect(self->loot, "remote-take", G_CALLBACK(on_remote_take), self);
	}
	self->melee = lf_session_get_melee(session);
	if (self->melee != NULL) {
		g_object_add_weak_pointer(G_OBJECT(self->melee), (gpointer *)&self->melee);
		self->miss_id = g_signal_connect(self->melee, "miss", G_CALLBACK(on_melee_miss), self);
	}
	/* G1: a realm pile opened in the loot window asks for its contents at once */
	self->opened_id = g_signal_connect(session, "container-opened", G_CALLBACK(on_container_opened), self);
	self->clock_dirty = TRUE;
}

/* ------------------------------------------------------------------ */
/* The big content                                                    */

/* the /content command of the player's game goes to the realm while it plays there */
static gboolean
content_remote(
	LfBigContent *content,
	const gchar  *command,
	gpointer      user_data
){
	LfWorldGame *self;

	(void)content;
	self = (LfWorldGame *)user_data;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	return lf_online_world_request(self->world, LF_WORLD_ACTION_CONTENT, 0, command, 0);
}

/* a claim of one for each quest of the board the kill or pick-up fits */
static void
claim_quests(
	LfWorldGame *self,
	gboolean     kill,
	gint         mobile,
	gint         group,
	gint         index
){
	g_autoptr(GPtrArray) quests = NULL;
	gint64 now;
	guint i;

	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE ||
	    self->quest_region < 0 || g_hash_table_size(self->quest_board) == 0 || self->deferring)
		return;
	/* the realm limits claims to one a second or so: do not flood it */
	now = g_get_monotonic_time();
	if (now < self->claim_us)
		return;
	quests = lf_content_game_matching_quests(self->quest_board, kill, mobile, group, index);
	for (i = 0; i < quests->len; i++) {
		g_autofree gchar *command = NULL;

		command = g_strdup_printf("claim %s 1 %d", (const gchar *)g_ptr_array_index(quests, i), self->quest_region);
		lf_online_world_request(self->world, LF_WORLD_ACTION_CONTENT, 0, command, 0);
	}
	if (quests->len > 0)
		self->claim_us = now + G_USEC_PER_SEC * 3 / 2;
}

static gboolean
on_content_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	GObject *subject;

	self = (LfWorldGame *)user_data;
	/* in a room whose foes the realm runs, the realm counted the kill when
	 * it fell (and refuses a claim of it): only the game's own foes are claimed */
	if (self->deferring)
		return FALSE;
	subject = (GObject *)lf_hook_event_get_subject(event);
	if (subject != NULL && LF_IS_ENEMY(subject) && lf_enemy_is_hostile(LF_ENEMY(subject)))
		claim_quests(self, TRUE, lf_enemy_get_mobile_id(LF_ENEMY(subject)), -1, -1);
	return FALSE;
}

static gboolean
on_content_picked(
	LfHookEvent *event,
	gpointer     user_data
){
	LfWorldGame *self;
	gint group;

	self = (LfWorldGame *)user_data;
	if (!lf_enum_from_nick(LF_TYPE_ITEM_GROUP, lf_hook_event_get_string(event, "group"), &group))
		return FALSE;
	claim_quests(self, FALSE, -1, group, (gint)lf_hook_event_get_int(event, "group-index", -1));
	return FALSE;
}

/* every frame online: the remote, the ledger's totals once, the board of the region */
static void
update_content(
	LfWorldGame *self,
	LfSession   *session
){
	LfBigContent *content;
	gint64 now;
	gint region;

	content = lf_big_content_get_for_session(session);
	if (content == NULL || !lf_big_content_is_enabled(content))
		return;
	if (!self->content_remote) {
		lf_big_content_set_remote(content, content_remote, self, NULL);
		self->content_remote = TRUE;
	}
	if (!self->content_synced) {
		/* the realm's ledger is the character's: its totals are the effects */
		if (lf_online_world_request(self->world, LF_WORLD_ACTION_CONTENT, 0, "ledger", 0))
			self->content_synced = TRUE;
	}
	now = g_get_monotonic_time();
	if (now < self->quest_poll_us)
		return;
	self->quest_poll_us = now + (gint64)(QUEST_POLL_SECONDS * G_USEC_PER_SEC);
	region = lf_content_game_region(session);
	g_hash_table_remove_all(self->quest_board);
	self->quest_region = region;
	if (region >= 0) {
		g_autofree gchar *command = NULL;

		command = g_strdup_printf("quests %d", region);
		lf_online_world_request(self->world, LF_WORLD_ACTION_CONTENT, 0, command, 0);
	}
}

void
lf_world_game_update(
	LfWorldGame *self,
	LfSession   *session
){
	gint mode;

	g_return_if_fail(self != NULL);

	if (session == NULL) {
		detach(self);
		return;
	}
	if (session != self->session)
		attach(self, session);
	if (!self->commands && lf_macro_runner_get_for_session(session) != NULL) {
		lf_world_game_register_commands(lf_macro_runner_get_for_session(session), self->world);
		self->commands = TRUE;
	}
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE) {
		/* the gaps unit G5: offline the death is the game's again, and the light */
		spirit_leave(self);
		if (self->darkened && lf_session_get_lighting(session) != NULL)
			lf_lighting_set_dungeon_scale(lf_session_get_lighting(session), 1.0f);
		self->darkened = FALSE;
		realm_encounters(self, session, FALSE);
		if (self->deferring)
			drop_puppets(self);
		self->deferring = FALSE;
		mark_realm_room(self);
		self->travelling = FALSE;
		self->weather_dirty = TRUE;
		drop_proxies(self);
		/* offline again: the local ledger's effects, and a fresh ledger on the next join */
		if (self->content_synced) {
			LfBigContent *content;

			content = lf_big_content_get_for_session(session);
			if (content != NULL)
				lf_big_content_set_remote_effects(content, NULL);
			self->content_synced = FALSE;
		}
		g_hash_table_remove_all(self->quest_board);
		self->quest_poll_us = 0;
		drop_figures(self, session);
		return;
	}
	update_content(self, session);

	/* the realm's sky */
	if (self->clock_dirty && lf_online_world_has_clock(self->world) &&
	    lf_session_get_world_time(session) != NULL) {
		LfWorldTime *time;

		time = lf_session_get_world_time(session);
		lf_world_time_set_time_scale(time, lf_online_world_get_time_scale(self->world));
		lf_world_time_from_seconds(time, lf_online_world_get_world_seconds(self->world));
		self->clock_dirty = FALSE;
	}

	realm_weather(self, session);

	/* M19: the gate's portal in the street */
	raid_walk_in(self);

	/* G2: the realm's people and furniture stand in every kind of room */
	follow_figures(self, session);

	/* the gaps unit G5: a finder delve's darkness, the week's */
	delve_darkness(self, session);

	/* G1: a realm-run exterior rolls its encounters on the realm */
	realm_encounters(self, session,
	                 lf_online_world_get_run_exterior(self->world) != NULL &&
	                 g_strcmp0(lf_online_world_get_run_exterior(self->world),
	                           lf_online_client_get_room(self->client)) == 0);

	mode = room_mode(self);
	if (mode == 0) {
		if (self->deferring) {
			drop_puppets(self);
			drop_proxies(self);
		}
		self->deferring = FALSE;
		mark_realm_room(self);
		return;
	}
	self->deferring = TRUE;
	mark_realm_room(self);
	/* the gaps unit G5: a due revenant stands in the realm's room */
	revenant_ask(self, session);
	if (mode == 2) {
		/* a raid in an exterior: puppets for the server's foes beside the session's own world;
		 * G1 (U19.3): their bodies are the realm's piles in the loot window too */
		follow_foes(self, session, FALSE);
		follow_loot(self, session);
		return;
	}
	/* the room's containers are the server's: the session's own leave once */
	if (g_strcmp0(self->cleared, lf_online_client_get_room(self->client)) != 0 &&
	    lf_session_get_loot(session) != NULL) {
		lf_loot_system_clear(lf_session_get_loot(session));
		g_free(self->cleared);
		self->cleared = g_strdup(lf_online_client_get_room(self->client));
	}
	follow_foes(self, session, TRUE);
	follow_doors(self, session);
	follow_loot(self, session);
}

gboolean
lf_world_game_is_travelling(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->travelling;
}

const gchar *
lf_world_game_get_last_download(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->last_download;
}

gchar *
lf_world_game_store_download(
	const gchar  *directory,
	const gchar  *slot,
	GBytes       *file,
	GError      **error
){
	g_autofree gchar *name = NULL;
	guint n;

	g_return_val_if_fail(directory != NULL && slot != NULL && file != NULL, NULL);

	if (g_mkdir_with_parents(directory, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", directory, g_strerror(errno));
		return NULL;
	}
	/* never over a local save: the first free name */
	for (n = 0; n < 1000; n++) {
		g_autofree gchar *path = NULL;

		g_free(name);
		name = n == 0 ? g_strdup(slot)
		       : n == 1 ? g_strconcat(slot, "-cloud", NULL)
		       : g_strdup_printf("%s-cloud-%u", slot, n);
		if (!lf_save_game_is_valid_slot_name(name))
			break;
		path = lf_save_file_slot_path(directory, name);
		if (g_file_test(path, G_FILE_TEST_EXISTS))
			continue;
		if (!g_file_set_contents(path, (const gchar *)g_bytes_get_data(file, NULL),
		                         (gssize)g_bytes_get_size(file), error))
			return NULL;
		return g_steal_pointer(&name);
	}
	g_set_error(error, LF_ERROR, LF_ERROR_IO, LF_TR("no free save name for %s"), slot);
	return NULL;
}

/* a cloud save arrived: it becomes a new local slot */
static void
on_cloud_save(
	LfOnlineWorld *world,
	const gchar   *slot,
	gint64         saved,
	GBytes        *file,
	gpointer       user_data
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *written = NULL;
	LfWorldGame *self;
	LfSaveGame *saves;

	(void)world;
	(void)saved;
	self = (LfWorldGame *)user_data;
	saves = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	if (saves == NULL)
		return;
	written = lf_world_game_store_download(lf_save_game_get_directory(saves), slot, file, &error);
	if (written == NULL) {
		line = g_strdup_printf(LF_TR("Cloud save %s could not be written: %s"), slot,
		                       error->message);
	} else {
		line = g_strdup_printf(LF_TR("Cloud save %s is your save %s now: load it to play it."),
		                       slot, written);
		g_free(self->last_download);
		self->last_download = g_steal_pointer(&written);
	}
	post(self, line);
}

gboolean
lf_world_game_is_deferring(LfWorldGame *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->deferring;
}

LfEnemy *
lf_world_game_get_puppet(
	LfWorldGame *self,
	guint64      entity
){
	g_return_val_if_fail(self != NULL, NULL);
	return (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
}

/* ------------------------------------------------------------------ */
/* Slash commands                                                     */

static gboolean
not_online(GError **error)
{
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
	                    LF_TR("you are not playing on a realm"));
	return FALSE;
}

/* the nearest replicated container (or slain foe's body) */
static guint64
nearest_loot(
	LfOnlineWorld *world,
	LfSession     *session
){
	g_autoptr(GArray) ids = NULL;
	LfOnlineClient *client;
	gfloat feet[3];
	gdouble best;
	guint64 found;
	guint i;

	client = lf_online_world_get_client(world);
	lf_session_get_player_position(session, feet);
	ids = lf_online_client_list_entities(client);
	best = 1.0e9;
	found = 0;
	for (i = 0; i < ids->len; i++) {
		LfOnlineEntityKind kind;
		gdouble pos[3];
		gdouble d;
		guint64 id;

		id = g_array_index(ids, guint64, i);
		if (!lf_online_client_get_entity(client, id, &kind, NULL, pos, NULL, NULL) ||
		    kind != LF_ONLINE_ENTITY_LOOT)
			continue;
		d = (pos[0] - feet[0]) * (pos[0] - feet[0]) + (pos[1] - feet[1]) * (pos[1] - feet[1]) +
		    (pos[2] - feet[2]) * (pos[2] - feet[2]);
		if (d < best) {
			best = d;
			found = id;
		}
	}
	return found;
}

typedef struct {
	LfOnlineWorld *world;
} Commands;

static void
commands_free(gpointer data)
{
	Commands *commands;

	commands = (Commands *)data;
	g_object_unref(commands->world);
	g_free(commands);
}

static gboolean
parse_id(
	const gchar  *text,
	guint64      *out,
	GError      **error
){
	gchar *end;

	*out = g_ascii_strtoull(text != NULL ? text : "", &end, 10);
	if (text == NULL || text[0] == '\0' || *end != '\0' || *out == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("not an id: %s"),
		            text != NULL ? text : "");
		return FALSE;
	}
	return TRUE;
}

/* "/mail send NAME [gold=N] [item=ID]... TEXT" */
static gboolean
mail_send(
	LfOnlineWorld  *world,
	gchar         **words,
	GError        **error
){
	g_autoptr(GString) text = NULL;
	guint64 items[LF_WORLD_MAIL_ITEMS];
	guint n_items;
	guint gold;
	guint i;

	if (words[1] == NULL || words[1][0] == '\0') {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/mail send NAME [gold=N] [item=ID] TEXT"));
		return FALSE;
	}
	gold = 0;
	n_items = 0;
	text = g_string_new(NULL);
	/* the attachments come before the text */
	for (i = 2; words[i] != NULL; i++) {
		const gchar *word;

		word = words[i];
		if (word[0] == '\0')
			continue;
		if (text->len == 0 && g_str_has_prefix(word, "gold=")) {
			gold = (guint)g_ascii_strtoull(word + 5, NULL, 10);
		} else if (text->len == 0 && g_str_has_prefix(word, "item=")) {
			if (n_items >= LF_WORLD_MAIL_ITEMS) {
				g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				                    LF_TR("a letter carries at most four items"));
				return FALSE;
			}
			if (!parse_id(word + 5, &items[n_items], error))
				return FALSE;
			n_items++;
		} else {
			if (text->len > 0)
				g_string_append_c(text, ' ');
			g_string_append(text, word);
		}
	}
	return lf_online_world_send_mail(world, words[1], LF_TR("A letter"), text->str, gold,
	                                 n_items > 0 ? items : NULL, n_items) || not_online(error);
}

static gboolean
cmd_world(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	Commands *commands;
	LfOnlineWorld *world;
	LfOnlineClient *client;
	g_auto(GStrv) words = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *trimmed = NULL;
	guint64 id;

	commands = (Commands *)user_data;
	world = commands->world;
	client = lf_online_world_get_client(world);
	if (client == NULL || lf_online_client_get_state(client) != LF_ONLINE_STATE_ONLINE)
		return not_online(error);
	trimmed = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	words = g_strsplit(trimmed, " ", -1);

	if (g_strcmp0(command, "realm") == 0) {
		if (g_strcmp0(words[0], "import") == 0) {
			g_autoptr(GVariant) payload = NULL;
			LfSession *session;

			session = lf_macro_runner_get_session(runner);
			payload = session != NULL ? lf_online_world_build_import(session, error) : NULL;
			if (payload == NULL)
				return session != NULL ? FALSE : not_online(error);
			/* a full reference: the import takes its own */
			if (!lf_online_world_import(world, payload))
				return not_online(error);
			/* the gaps unit (G4): the guilds come along (once per layout) */
			{
				g_autoptr(GVariant) guilds = lf_online_world_build_guilds(session);

				lf_online_world_import_guilds(world, guilds);
			}
			return TRUE;
		}
		/* the gaps unit (G4): the guilds alone (a character imported before) */
		if (g_strcmp0(words[0], "guilds") == 0) {
			g_autoptr(GVariant) guilds = NULL;
			LfSession *session;

			session = lf_macro_runner_get_session(runner);
			if (session == NULL)
				return not_online(error);
			guilds = lf_online_world_build_guilds(session);
			return lf_online_world_import_guilds(world, guilds) || not_online(error);
		}
		if (g_strcmp0(words[0], "rest") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_REST, 0, NULL, 0);
		/* G1 (U17.1): the game's owned ship comes to the realm character, once */
		if (g_strcmp0(words[0], "ship") == 0) {
			LfSession *session;
			LfTravel *travel;

			session = lf_macro_runner_get_session(runner);
			travel = session != NULL ? lf_travel_get_for_session(session) : NULL;
			return lf_online_world_request(world, LF_WORLD_ACTION_SHIP, 0, NULL,
			                               travel != NULL && lf_travel_get_owns_ship(travel) ? 1u : 0u);
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_CHARACTER, 0, NULL, 0);
	}
	if (g_strcmp0(command, "renown") == 0) {
		LfSession *session;

		session = lf_macro_runner_get_session(runner);
		line = g_strdup_printf(LF_TR("Your renown: %d."), lf_online_world_get_renown(world));
		if (session != NULL)
			lf_session_post_message_for(session, line, 4.0);
		return TRUE;
	}
	if (g_strcmp0(command, "inspect") == 0) {
		if (words[0] == NULL || words[0][0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/inspect NAME"));
			return FALSE;
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_INSPECT, 0, trimmed, 0);
	}
	if (g_strcmp0(command, "loot") == 0) {
		LfSession *session;

		session = lf_macro_runner_get_session(runner);
		id = session != NULL ? nearest_loot(world, session) : 0;
		if (id == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("nothing to loot here"));
			return FALSE;
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_OPEN, id, NULL, 0);
	}
	if (g_strcmp0(command, "take") == 0) {
		guint64 container;
		g_autoptr(GVariant) contents = NULL;

		contents = lf_online_world_get_contents(world, &container);
		if (contents == NULL) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("/loot first"));
			return FALSE;
		}
		if (g_strcmp0(words[0], "gold") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_TAKE, container, NULL, 0);
		if (!parse_id(words[0], &id, error))
			return FALSE;
		return lf_online_world_request(world, LF_WORLD_ACTION_TAKE, container, NULL, (guint)id);
	}
	if (g_strcmp0(command, "equip") == 0 || g_strcmp0(command, "unequip") == 0) {
		if (!parse_id(words[0], &id, error))
			return FALSE;
		return lf_online_world_request(world, g_strcmp0(command, "equip") == 0
		                                      ? LF_WORLD_ACTION_EQUIP : LF_WORLD_ACTION_UNEQUIP,
		                               0, NULL, (guint)id);
	}
	if (g_strcmp0(command, "cloud") == 0) {
		LfSession *session;
		LfSaveGame *saves;

		if (words[0] == NULL || words[0][0] == '\0' || g_strcmp0(words[0], "list") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_LIST, NULL, NULL, error);
		if (words[1] == NULL || words[1][0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    LF_TR("/cloud [list | save SLOT | load SLOT | delete SLOT]"));
			return FALSE;
		}
		if (g_strcmp0(words[0], "load") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_GET, words[1], NULL, error);
		if (g_strcmp0(words[0], "delete") == 0)
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_DELETE, words[1], NULL, error);
		if (g_strcmp0(words[0], "save") == 0) {
			g_autoptr(GBytes) file = NULL;
			g_autofree gchar *path = NULL;
			g_autofree gchar *contents = NULL;
			gsize length;

			session = lf_macro_runner_get_session(runner);
			saves = session != NULL ? lf_session_get_save_game(session) : NULL;
			if (saves == NULL || !lf_save_game_is_valid_slot_name(words[1])) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("not a save name: %s"),
				            words[1]);
				return FALSE;
			}
			/* the slot as it is on disk: save first to send the game now */
			path = lf_save_file_slot_path(lf_save_game_get_directory(saves), words[1]);
			if (!g_file_get_contents(path, &contents, &length, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("no save %s"), words[1]);
				return FALSE;
			}
			file = g_bytes_new_take(g_steal_pointer(&contents), length);
			return lf_online_world_cloud(world, LF_WORLD_CLOUD_PUT, words[1], file, error);
		}
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/cloud [list | save SLOT | load SLOT | delete SLOT]"));
		return FALSE;
	}
	if (g_strcmp0(command, "mail") == 0) {
		if (g_strcmp0(words[0], "send") == 0)
			return mail_send(world, words, error);
		if (g_strcmp0(words[0], "take") == 0) {
			if (!parse_id(words[1], &id, error))
				return FALSE;
			return lf_online_world_request(world, LF_WORLD_ACTION_MAIL_TAKE, id, NULL, 0);
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_MAIL_LIST, 0, NULL, 0);
	}
	if (g_strcmp0(command, "raids") == 0) {
		const gchar *what;

		/* M19: the realm's raids; the server answers with notices */
		what = words[0] == NULL || words[0][0] == '\0' ? "list" : words[0];
		if (g_strcmp0(what, "list") != 0 && g_strcmp0(what, "status") != 0 &&
		    g_strcmp0(what, "lockouts") != 0 && g_strcmp0(what, "enter") != 0 &&
		    g_strcmp0(what, "sigil") != 0 && g_strcmp0(what, "towns") != 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    LF_TR("/raids [list | status | lockouts | enter | sigil | towns]"));
			return FALSE;
		}
		return lf_online_world_request(world, LF_WORLD_ACTION_RAID, 0, what, 0);
	}
	if (g_strcmp0(command, "bots") == 0) {
		g_autoptr(GString) roles = NULL;
		guint64 count;
		guint i;

		/* U17.3: the realm's bots; the server answers with a notice */
		if (words[0] == NULL || words[0][0] == '\0' || g_strcmp0(words[0], "list") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, "list", 0);
		if (g_strcmp0(words[0], "dismiss") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, "dismiss", 0);
		if (g_strcmp0(words[0], "fill") == 0) {
			count = 1;
			i = 1;
			if (words[1] != NULL && g_ascii_isdigit(words[1][0])) {
				if (!g_ascii_string_to_unsigned(words[1], 10, 1, LF_PARTY_MAX_MEMBERS, &count, NULL)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/bots fill 1 .. %d"),
					            LF_PARTY_MAX_MEMBERS);
					return FALSE;
				}
				i = 2;
			}
			roles = g_string_new("fill");
			for (; words[i] != NULL; i++) {
				gint role;

				if (words[i][0] == '\0')
					continue;
				/* the gaps unit: a word that is no role is refused here, not by the realm */
				if (!lf_enum_from_nick(LF_TYPE_BOT_ROLE, words[i], &role)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            LF_TR("/bots fill: %s is not a role (tank, healer, damage)"), words[i]);
					return FALSE;
				}
				g_string_append_printf(roles, " %s", words[i]);
			}
			return lf_online_world_request(world, LF_WORLD_ACTION_BOTS, 0, roles->str, (guint)count);
		}
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/bots [fill [N] [tank|healer|damage ...] | dismiss | list]"));
		return FALSE;
	}
	if (g_strcmp0(command, "spirit") == 0) {
		/* the gaps unit G5: the realm's death; the release and the
		 * rising are the death screen's, the banner's and the spirit
		 * action's */
		if (g_strcmp0(words[0], "raise") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_SPIRIT, 0, "offer", 0);
		if (g_strcmp0(words[0], "rejoin") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_SPIRIT, 0, "rejoin", 0);
		if (words[0] == NULL || words[0][0] == '\0' || g_strcmp0(words[0], "state") == 0)
			return lf_online_world_request(world, LF_WORLD_ACTION_SPIRIT, 0, "state", 0);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/spirit [raise | rejoin | state]"));
		return FALSE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "/%s", command);
	return FALSE;
}

static const struct {
	const gchar *name;
	const gchar *help;
} world_commands[] = {
	{ "realm", "/realm [import|rest]: your realm character; import this character once; rest" },
	{ "renown", "/renown: your realm-wide renown" },
	{ "inspect", "/inspect NAME: another player's level, renown and worn gear" },
	{ "loot", "/loot: look into the nearest container or body the realm holds" },
	{ "take", "/take ID|gold: take an item (or the gold) of the container you looked into" },
	{ "equip", "/equip ID: wear a realm item (inspect cards show it)" },
	{ "unequip", "/unequip ID: take a realm item off" },
	{ "mail", "/mail [send NAME [gold=N] [item=ID] TEXT | take ID]: your letters" },
	{ "cloud", "/cloud [list | save SLOT | load SLOT | delete SLOT]: your saves on the realm" },
	{ "bots", "/bots [fill [N] [ROLE ...] | dismiss | list]: bots for your party" },
	/* M19: "/raid" is the party's (U16.3: a party becomes a raid group); the world's raids are /raids */
	{ "raids", "/raids [list | status | lockouts | enter | sigil | towns]: the realm's world raids, the one "
	           "you are at, your lockouts, a gate's plane, its sigil stone, the wrecked towns" },
	/* the gaps unit G5 */
	{ "spirit", "/spirit [raise | rejoin | state]: offer a resurrection to the nearest body; go back into the "
	            "instance your corpse lies in; your death on the realm" },
};

/* the gaps unit: the client's rules ask nothing while the realm runs the room */
static void
mark_realm_room(LfWorldGame *self)
{
	if (self->client != NULL)
		g_object_set_data(G_OBJECT(self->client), LF_ONLINE_REALM_ROOM_KEY, GINT_TO_POINTER(self->deferring));
}

LfEntity *
lf_world_game_find_body(
	LfSession *session,
	guint64    entity
){
	LfWorldGame *self;
	LfEnemy *puppet;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfWorldGame *)g_object_get_data(G_OBJECT(session), LF_WORLD_GAME_SESSION_KEY);
	if (self == NULL || entity == 0 || !self->deferring)
		return NULL;
	puppet = (LfEnemy *)g_hash_table_lookup(self->puppets, &entity);
	return puppet != NULL ? LF_ENTITY(puppet) : NULL;
}

guint64
lf_world_game_find_entity(
	LfSession *session,
	LfEntity  *body
){
	LfWorldGame *self;

	g_return_val_if_fail(LF_IS_SESSION(session), 0);

	self = (LfWorldGame *)g_object_get_data(G_OBJECT(session), LF_WORLD_GAME_SESSION_KEY);
	if (self == NULL || body == NULL || !self->deferring)
		return 0;
	return puppet_entity(self, lf_entity_get_load_id(body));
}

gboolean
lf_world_game_run_command(
	LfMacroRunner  *runner,
	LfOnlineWorld  *world,
	const gchar    *command,
	const gchar    *argument,
	GError        **error
){
	Commands commands;

	g_return_val_if_fail(LF_IS_MACRO_RUNNER(runner), FALSE);
	g_return_val_if_fail(LF_IS_ONLINE_WORLD(world), FALSE);
	g_return_val_if_fail(command != NULL, FALSE);

	/* a borrowed world: cmd_world() takes no reference of its own */
	commands.world = world;
	return cmd_world(runner, command, argument, &commands, error);
}

void
lf_world_game_register_commands(
	LfMacroRunner *runner,
	LfOnlineWorld *world
){
	guint i;

	g_return_if_fail(LF_IS_MACRO_RUNNER(runner));
	g_return_if_fail(LF_IS_ONLINE_WORLD(world));

	lf_macro_runner_unregister_owner(runner, LF_WORLD_SLASH_OWNER);
	for (i = 0; i < G_N_ELEMENTS(world_commands); i++) {
		g_autoptr(GError) error = NULL;
		Commands *commands;

		commands = g_new0(Commands, 1);
		commands->world = (LfOnlineWorld *)g_object_ref(world);
		if (!lf_macro_runner_register_command(runner, world_commands[i].name, world_commands[i].help,
		                                      LF_WORLD_SLASH_OWNER, cmd_world, commands,
		                                      commands_free, &error))
			g_debug("online world: /%s: %s", world_commands[i].name, error->message);
	}
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

LfWorldGame *
lf_world_game_new(LfOnlineClient *client)
{
	LfWorldGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfWorldGame, 1);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->world = (LfOnlineWorld *)g_object_ref(lf_online_world_get_for_client(client));
	self->puppets = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->quest_board = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->quest_region = -1;
	self->echoes = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->proxies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->proxy_items = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->allies = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->figure_npcs = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_object_unref);
	self->figure_props = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	self->told_key = -1;
	self->weather_dirty = TRUE;
	self->event_id = g_signal_connect(self->world, "event", G_CALLBACK(on_event), self);
	self->granted_id = g_signal_connect(self->world, "granted", G_CALLBACK(on_granted), self);
	self->clock_id = g_signal_connect(self->world, "clock", G_CALLBACK(on_clock), self);
	self->changed_id = g_signal_connect(self->world, "changed", G_CALLBACK(on_changed), self);
	self->cloud_id = g_signal_connect(self->world, "cloud-save", G_CALLBACK(on_cloud_save), self);
	self->journey_id = g_signal_connect(self->world, "journey", G_CALLBACK(on_journey), self);
	return self;
}

void
lf_world_game_set_finder(
	LfWorldGame  *self,
	LfFinderGame *finder
){
	g_return_if_fail(self != NULL);

	self->finder = finder;
}

void
lf_world_game_free(LfWorldGame *self)
{
	if (self == NULL)
		return;
	detach(self);
	g_clear_signal_handler(&self->event_id, self->world);
	g_clear_signal_handler(&self->granted_id, self->world);
	g_clear_signal_handler(&self->clock_id, self->world);
	g_clear_signal_handler(&self->changed_id, self->world);
	g_clear_signal_handler(&self->cloud_id, self->world);
	g_clear_signal_handler(&self->journey_id, self->world);
	g_free(self->last_download);
	g_clear_object(&self->world);
	if (self->client != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
	g_hash_table_unref(self->puppets);
	g_hash_table_unref(self->echoes);
	g_hash_table_unref(self->quest_board);
	g_hash_table_unref(self->proxies);
	g_hash_table_unref(self->proxy_items);
	g_hash_table_unref(self->allies);
	g_hash_table_unref(self->figure_npcs);
	g_hash_table_unref(self->figure_props);
	g_free(self->plane);
	g_free(self->puppet_space);
	g_free(self->revenant_room);
	g_free(self);
}
