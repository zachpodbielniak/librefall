/*
 * lf-finder-game.c - the game's side of the group finder
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.1.  What the player's game does with the realm's finder:
 *
 *   messages  the finder's events become message lines (queued, a group
 *             found and how to answer, formed, progress, completion,
 *             members coming and going, quests shared);
 *   rooms     a member of an instance who stands in its dungeon is in
 *             the instance's room on the server (lf_finder_game_room_key():
 *             "dungeon:<x>,<y>" becomes "dungeon:<x>,<y>:f<id>"), so the
 *             group meets its own copy of the dungeon, its foes and loot;
 *   entering  /finder enter (or the window's Enter) emits finder-enter;
 *             unless a handler takes the player in (an M12 delve), the
 *             player goes to the dungeon of the instance's map pixel; the
 *             place the player stood is remembered;
 *   leaving   when the player is no longer a member (quit, the instance
 *             closed, the seat lost) while standing in the instance's
 *             dungeon, the player goes back to the place remembered;
 *   quests    /finder share NAME offers a quest of the player's to the
 *             group; /finder take NAME starts a quest a member offered
 *             (the quest machine loads it by name) and tells the sharer;
 *   commands  /finder.
 */

#include "librefall.h"
#include "online/lf-finder-game-private.h"

#include <stdlib.h>
#include <string.h>

struct _LfFinderGame {
	LfOnlineClient *client;      /* weak */
	LfOnlineFinder *finder;      /* the client's (a reference) */
	LfSession      *session;     /* weak */
	gulong          event_id;
	gulong          changed_id;
	gboolean        commands;
	/* the instance the player belonged to at the last change */
	gchar          *instance_room;
	gint            instance_x;
	gint            instance_y;
	/* where the player stood before going in (-1: unknown) */
	gint            return_x;
	gint            return_y;
	gboolean        leave_pending;
	GPtrArray      *lines;       /* gchar*: message lines for the next update */
};

typedef struct {
	LfFinderGame *game;          /* borrowed: the game outlives its commands' runner */
} Commands;

static void
queue_line(
	LfFinderGame *self,
	gchar        *line
){
	if (line != NULL)
		g_ptr_array_add(self->lines, line);
}

static const gchar *
role_word(gint role)
{
	return lf_enum_to_nick(LF_TYPE_BOT_ROLE, role);
}

/* ------------------------------------------------------------------ */
/* Server messages                                                    */

static void
on_event(
	LfOnlineFinder *finder,
	gint            kind,
	const gchar    *name,
	const gchar    *activity,
	const gchar    *text,
	guint           number,
	gpointer        user_data
){
	LfFinderGame *self;
	gchar *line;

	(void)finder;
	self = (LfFinderGame *)user_data;
	line = NULL;
	switch ((LfFinderEventKind)kind) {
	case LF_FINDER_EVENT_QUEUED:
		line = g_strcmp0(text, "restored") == 0
		       ? g_strdup_printf(LF_TR("Back in the queue for %s (%u waiting)."), activity, number)
		       : g_strdup_printf(LF_TR("Queued for %s (%u waiting)."), activity, number);
		break;
	case LF_FINDER_EVENT_LEFT:
		line = g_strdup_printf(LF_TR("Out of the queue for %s (%s)."), activity, text);
		break;
	case LF_FINDER_EVENT_EXPIRED:
		line = g_strdup_printf(LF_TR("Out of the queue for %s: %s."), activity, text);
		break;
	case LF_FINDER_EVENT_PROPOSED:
		line = g_strdup_printf(LF_TR("A group for %s is found: /finder accept or /finder decline "
		                             "within %u seconds."), activity, number);
		break;
	case LF_FINDER_EVENT_DECLINED:
		line = g_strdup_printf(LF_TR("%s declined the group for %s: you are back in the queue."), name,
		                       activity);
		break;
	case LF_FINDER_EVENT_FORMED:
		line = g_strdup_printf(LF_TR("The group for %s is ready, led by %s: /finder enter."), activity,
		                       name);
		break;
	case LF_FINDER_EVENT_PROGRESS:
		line = g_strdup_printf(LF_TR("%s: %u foes slain."), activity, number);
		break;
	case LF_FINDER_EVENT_COMPLETED:
		line = g_strdup_printf(LF_TR("%s is done: %u gold each."), activity, number);
		break;
	case LF_FINDER_EVENT_JOINED:
		line = g_strdup_printf(LF_TR("%s takes a seat as %s."), name, role_word((gint)number));
		break;
	case LF_FINDER_EVENT_DEPARTED:
		line = g_strdup_printf(LF_TR("%s left the group for %s (%s)."), name, activity, text);
		break;
	case LF_FINDER_EVENT_CLOSED:
		line = g_strdup_printf(LF_TR("The instance of %s closed."), activity);
		break;
	case LF_FINDER_EVENT_REFUSED:
		line = g_strdup_printf(LF_TR("Group finder: %s"), text);
		break;
	case LF_FINDER_EVENT_ROLES: {
		g_autofree gchar *roles = lf_finder_roles_to_string(number);

		line = g_strdup_printf(LF_TR("%s now offers: %s."), name, roles);
		break;
	}
	case LF_FINDER_EVENT_QUEST_OFFER:
		line = g_strdup_printf(LF_TR("%s shares the quest %s: /finder take %s."), name, text, text);
		break;
	case LF_FINDER_EVENT_QUEST_TAKEN:
		line = g_strdup_printf(LF_TR("%s took the quest %s."), name, text);
		break;
	default:
		break;
	}
	queue_line(self, line);
}

/* the standing changed: an instance lost while inside it leads out */
static void
on_changed(
	LfOnlineFinder *finder,
	gpointer        user_data
){
	LfFinderGame *self;
	const gchar *room;

	self = (LfFinderGame *)user_data;
	room = NULL;
	if (lf_online_finder_get_status(finder) == LF_FINDER_STATUS_INSTANCE)
		lf_online_finder_get_instance(finder, &room);
	if (room != NULL) {
		if (g_strcmp0(room, self->instance_room) != 0) {
			LfOnlineSpaceKind kind;

			g_free(self->instance_room);
			self->instance_room = g_strdup(room);
			lf_online_room_key_parse(room, &kind, &self->instance_x, &self->instance_y);
		}
		self->leave_pending = FALSE;
		return;
	}
	if (self->instance_room != NULL)
		self->leave_pending = TRUE;
}

/* ------------------------------------------------------------------ */
/* Rooms, entering and leaving                                        */

gchar *
lf_finder_game_room_key(
	LfFinderGame *self,
	const gchar  *room
){
	g_autofree gchar *base = NULL;
	const gchar *instance;

	g_return_val_if_fail(self != NULL, NULL);

	if (room == NULL)
		return NULL;
	instance = NULL;
	if (lf_online_finder_get_status(self->finder) == LF_FINDER_STATUS_INSTANCE)
		lf_online_finder_get_instance(self->finder, &instance);
	if (instance == NULL || lf_online_room_key_get_instance(room) != NULL)
		return g_strdup(room);
	base = lf_online_room_key_get_base(instance);
	return g_strdup(g_strcmp0(base, room) == 0 ? instance : room);
}

/* whether the player stands in the dungeon of map pixel x, y */
static gboolean
in_dungeon_at(
	LfSession *session,
	gint       x,
	gint       y
){
	LfWorld *world;
	gint wx;
	gint wy;

	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return FALSE;
	lf_world_get_map_pixel(world, &wx, &wy);
	return wx == x && wy == y;
}

gboolean
lf_finder_game_enter(
	LfFinderGame  *self,
	GError       **error
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *room;
	const gchar *activity;
	LfFinderKind kind;
	LfLocation *location;
	LfWorld *world;
	gboolean ok;
	guint tier;
	gint x;
	gint y;

	g_return_val_if_fail(self != NULL, FALSE);

	if (self->session == NULL || lf_session_get_world(self->session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("no game is running"));
		return FALSE;
	}
	room = NULL;
	if (lf_online_finder_get_status(self->finder) == LF_FINDER_STATUS_INSTANCE)
		lf_online_finder_get_instance(self->finder, &room);
	if (room == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("you are in no instance"));
		return FALSE;
	}
	activity = lf_online_finder_get_activity(self->finder, &kind, &x, &y, &tier);
	world = lf_session_get_world(self->session);
	/* already there: the classic dungeon of a dungeon or raid, the
	 * instance's own layout of a delve */
	if (in_dungeon_at(self->session, x, y) &&
	    (kind != LF_FINDER_KIND_DELVE ||
	     g_strcmp0(lf_world_get_instance(world), lf_online_room_key_get_instance(room)) == 0))
		return TRUE;

	/* the place to come back to */
	if (lf_world_get_space(world) != LF_SPACE_NONE)
		lf_world_get_map_pixel(world, &self->return_x, &self->return_y);

	/* a handler (an M12 delve) may take the player in its own way */
	event = lf_hook_event_new(LF_HOOK_FINDER_ENTER);
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_FINDER_KIND, (gint)kind));
	lf_hook_event_set_string(event, "activity", activity != NULL ? activity : "");
	lf_hook_event_set_int(event, "map-x", x);
	lf_hook_event_set_int(event, "map-y", y);
	lf_hook_event_set_int(event, "tier", (gint64)tier);
	lf_hook_event_set_string(event, "instance", lf_online_room_key_get_instance(room));
	lf_hook_event_set_string(event, "room", room);
	lf_hook_event_set_string(event, "role", role_word(lf_online_finder_get_role(self->finder)));
	lf_hook_event_set_int(event, "size", (gint64)g_variant_n_children(lf_online_finder_get_members(self->finder)));
	lf_hook_event_set_subject(event, self->finder);
	if (lf_hook_bus_emit(lf_session_get_hooks(self->session), event))
		return TRUE;

	/* the classic dungeon of the map pixel; the room key makes it the group's */
	if (!lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	location = lf_world_get_location(world);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, LF_TR("there is no dungeon at %d,%d"), x, y);
		return FALSE;
	}
	/* our own reference: entering replaces the world's location */
	location = lf_location_ref(location);
	ok = lf_world_enter_dungeon(world, location, FALSE, error);
	lf_location_unref(location);
	return ok;
}

/* no longer a member: out of the instance's dungeon, back where the player was */
static void
leave_instance(LfFinderGame *self)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	gint x;
	gint y;

	self->leave_pending = FALSE;
	if (self->session != NULL && in_dungeon_at(self->session, self->instance_x, self->instance_y)) {
		LfDelves *delves;

		world = lf_session_get_world(self->session);
		/* a group delve ends with its instance */
		delves = lf_delves_get_for_session(self->session);
		if (delves != NULL && lf_delves_in_run(delves))
			lf_delves_leave(delves, NULL);
		x = self->return_x >= 0 ? self->return_x : self->instance_x;
		y = self->return_y >= 0 ? self->return_y : self->instance_y;
		if (!lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, &error))
			g_message("group finder: back to %d,%d: %s", x, y, error->message);
		else
			queue_line(self, g_strdup(LF_TR("You leave the instance.")));
	}
	g_clear_pointer(&self->instance_room, g_free);
	self->return_x = self->return_y = -1;
}

gboolean
lf_finder_game_take_quest(
	LfFinderGame  *self,
	const gchar   *quest,
	GError       **error
){
	LfQuestMachine *machine;
	guint64 uid;

	g_return_val_if_fail(self != NULL, FALSE);

	machine = self->session != NULL ? lf_session_get_quest_machine(self->session) : NULL;
	if (machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s", LF_TR("no quests run in this game"));
		return FALSE;
	}
	uid = lf_quest_machine_start_quest_by_name(machine, quest, error);
	if (uid == 0)
		return FALSE;
	lf_online_finder_forget_offer(self->finder, quest);
	lf_online_finder_request(self->finder, LF_FINDER_COMMAND_TAKE, LF_FINDER_KIND_DUNGEON, 0, 0, 0, 0, quest);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Slash commands                                                     */

static gboolean
not_online(GError **error)
{
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, LF_TR("You are not online."));
	return FALSE;
}

/* "x,y" or "here" (the player's map pixel) */
static gboolean
parse_place(
	LfFinderGame  *self,
	const gchar   *word,
	gint          *x,
	gint          *y,
	GError       **error
){
	gchar *end;
	gint64 px;
	gint64 py;

	if (word == NULL || g_strcmp0(word, "here") == 0) {
		LfWorld *world;

		world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
		if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("You are nowhere yet."));
			return FALSE;
		}
		lf_world_get_map_pixel(world, x, y);
		return TRUE;
	}
	px = g_ascii_strtoll(word, &end, 10);
	if (end == word || *end != ',')
		goto bad;
	word = end + 1;
	py = g_ascii_strtoll(word, &end, 10);
	if (end == word || *end != '\0' || px < 0 || px >= LF_WORLD_MAP_WIDTH || py < 0 ||
	    py >= LF_WORLD_MAP_HEIGHT)
		goto bad;
	*x = (gint)px;
	*y = (gint)py;
	return TRUE;
bad:
	g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("A place is x,y or here."));
	return FALSE;
}

/* the name of the location at the player's place, for a queue "here" */
static const gchar *
here_name(LfFinderGame *self)
{
	LfWorld *world;
	LfLocation *location;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? lf_location_get_name(location) : NULL;
}

static gboolean
cmd_queue(
	LfFinderGame  *self,
	gchar        **words,
	GError       **error
){
	g_autoptr(GString) roles_text = NULL;
	const gchar *name;
	gint kind;
	guint64 tier;
	guint roles;
	gint x;
	gint y;
	guint i;

	/* /finder queue KIND [x,y|here] [TIER] [ROLE ...] */
	if (words[1] == NULL || !lf_enum_from_nick(LF_TYPE_FINDER_KIND, words[1], &kind)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    LF_TR("/finder queue dungeon|delve|raid [x,y|here] [TIER] [tank healer damage]"));
		return FALSE;
	}
	i = 2;
	name = NULL;
	if (words[i] != NULL && (strchr(words[i], ',') != NULL || g_strcmp0(words[i], "here") == 0)) {
		if (!parse_place(self, words[i], &x, &y, error))
			return FALSE;
		if (g_strcmp0(words[i], "here") == 0)
			name = here_name(self);
		i++;
	} else {
		if (!parse_place(self, NULL, &x, &y, error))
			return FALSE;
		name = here_name(self);
	}
	tier = 0;
	if (kind == LF_FINDER_KIND_DELVE) {
		tier = 1;
		if (words[i] != NULL && g_ascii_isdigit(words[i][0])) {
			if (!g_ascii_string_to_unsigned(words[i], 10, 1, LF_FINDER_DELVE_TIERS, &tier, NULL)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("Delve tiers are 1 .. %d."),
				            LF_FINDER_DELVE_TIERS);
				return FALSE;
			}
			i++;
		}
	}
	roles_text = g_string_new(NULL);
	for (; words[i] != NULL; i++) {
		g_string_append(roles_text, words[i]);
		g_string_append_c(roles_text, ' ');
	}
	if (!lf_finder_roles_from_string(roles_text->str, &roles)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("Roles are tank, healer and damage."));
		return FALSE;
	}
	if (roles == 0)
		roles = LF_FINDER_ROLES_ALL;
	return lf_online_finder_request(self->finder, LF_FINDER_COMMAND_QUEUE, (LfFinderKind)kind, x, y,
	                                (guint)tier, roles, name) || not_online(error);
}

static gboolean
cmd_finder(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	LfFinderGame *self;
	g_auto(GStrv) words = NULL;
	g_autofree gchar *trimmed = NULL;
	const gchar *what;

	(void)runner;
	(void)command;
	self = ((Commands *)user_data)->game;
	if (self->client == NULL || lf_online_client_get_state(self->client) != LF_ONLINE_STATE_ONLINE)
		return not_online(error);
	trimmed = g_strstrip(g_strdup(argument != NULL ? argument : ""));
	words = g_strsplit_set(trimmed, " \t", -1);
	{
		/* drop empty words (several spaces) */
		guint from;
		guint to;

		for (from = 0, to = 0; words[from] != NULL; from++) {
			if (words[from][0] == '\0') {
				g_free(words[from]);
				continue;
			}
			words[to++] = words[from];
		}
		words[to] = NULL;
	}
	what = words[0] != NULL ? words[0] : "status";

	if (g_strcmp0(what, "queue") == 0)
		return cmd_queue(self, words, error);
	if (g_strcmp0(what, "leave") == 0 || g_strcmp0(what, "accept") == 0 ||
	    g_strcmp0(what, "decline") == 0 || g_strcmp0(what, "quit") == 0 || g_strcmp0(what, "status") == 0) {
		gint value;

		lf_enum_from_nick(LF_TYPE_FINDER_COMMAND, what, &value);
		return lf_online_finder_request(self->finder, (LfFinderCommand)value, LF_FINDER_KIND_DUNGEON, 0, 0,
		                                0, 0, NULL) || not_online(error);
	}
	if (g_strcmp0(what, "roles") == 0) {
		g_autofree gchar *text = NULL;
		guint roles;

		text = words[1] != NULL ? g_strjoinv(" ", words + 1) : g_strdup("");
		if (!lf_finder_roles_from_string(text, &roles) || roles == 0) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			                    LF_TR("/finder roles tank|healer|damage ..."));
			return FALSE;
		}
		return lf_online_finder_request(self->finder, LF_FINDER_COMMAND_ROLES, LF_FINDER_KIND_DUNGEON, 0, 0,
		                                0, roles, NULL) || not_online(error);
	}
	if (g_strcmp0(what, "enter") == 0)
		return lf_finder_game_enter(self, error);
	if (g_strcmp0(what, "share") == 0 || g_strcmp0(what, "take") == 0) {
		if (words[1] == NULL) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, LF_TR("/finder share|take QUEST"));
			return FALSE;
		}
		if (g_strcmp0(what, "take") == 0)
			return lf_finder_game_take_quest(self, words[1], error);
		return lf_online_finder_request(self->finder, LF_FINDER_COMMAND_SHARE, LF_FINDER_KIND_DUNGEON, 0, 0,
		                                0, 0, words[1]) || not_online(error);
	}
	if (g_strcmp0(what, "quests") == 0) {
		GVariantIter iter;
		const gchar *from;
		const gchar *quest;
		guint n;

		n = 0;
		g_variant_iter_init(&iter, lf_online_finder_get_offers(self->finder));
		while (g_variant_iter_next(&iter, "(&s&s)", &from, &quest)) {
			queue_line(self, g_strdup_printf(LF_TR("%s offers %s."), from, quest));
			n++;
		}
		if (n == 0)
			queue_line(self, g_strdup(LF_TR("Nobody offered you a quest.")));
		return TRUE;
	}
	g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	                    LF_TR("/finder [queue KIND [x,y|here] [TIER] [ROLE ...] | leave | accept | decline | "
	                          "roles ROLE ... | enter | quit | status | share QUEST | take QUEST | quests]"));
	return FALSE;
}

void
lf_finder_game_register_commands(
	LfMacroRunner *runner,
	LfFinderGame  *self
){
	g_autoptr(GError) error = NULL;
	Commands *commands;

	g_return_if_fail(LF_IS_MACRO_RUNNER(runner));
	g_return_if_fail(self != NULL);

	lf_macro_runner_unregister_owner(runner, LF_FINDER_SLASH_OWNER);
	commands = g_new0(Commands, 1);
	commands->game = self;
	if (!lf_macro_runner_register_command(runner, "finder",
	                                      "/finder [queue KIND [x,y|here] [TIER] [ROLE ...] | leave | accept | "
	                                      "decline | roles ROLE ... | enter | quit | status | share QUEST | "
	                                      "take QUEST | quests]: the group finder",
	                                      LF_FINDER_SLASH_OWNER, cmd_finder, commands, g_free, &error))
		g_debug("group finder: /finder: %s", error->message);
}

/* ------------------------------------------------------------------ */
/* The session                                                        */

static void
detach(LfFinderGame *self)
{
	if (self->session != NULL) {
		LfMacroRunner *runner;

		runner = lf_macro_runner_get_for_session(self->session);
		if (runner != NULL)
			lf_macro_runner_unregister_owner(runner, LF_FINDER_SLASH_OWNER);
		if (g_object_get_data(G_OBJECT(self->session), LF_FINDER_GAME_KEY) == self)
			g_object_set_data(G_OBJECT(self->session), LF_FINDER_GAME_KEY, NULL);
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	self->commands = FALSE;
}

void
lf_finder_game_update(
	LfFinderGame *self,
	LfSession    *session
){
	guint i;

	g_return_if_fail(self != NULL);

	if (session != self->session) {
		detach(self);
		if (session == NULL)
			return;
		self->session = session;
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
		/* lf.finder reaches the game's side through the session */
		g_object_set_data(G_OBJECT(session), LF_FINDER_GAME_KEY, self);
	}
	if (session == NULL)
		return;
	if (!self->commands && lf_macro_runner_get_for_session(session) != NULL) {
		lf_finder_game_register_commands(lf_macro_runner_get_for_session(session), self);
		self->commands = TRUE;
	}
	if (self->leave_pending)
		leave_instance(self);
	for (i = 0; i < self->lines->len; i++)
		lf_session_post_message_for(session, (const gchar *)g_ptr_array_index(self->lines, i), 5.0);
	g_ptr_array_set_size(self->lines, 0);
}

LfOnlineFinder *
lf_finder_game_get_finder(LfFinderGame *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->finder;
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

LfFinderGame *
lf_finder_game_new(LfOnlineClient *client)
{
	LfFinderGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfFinderGame, 1);
	self->client = client;
	g_object_add_weak_pointer(G_OBJECT(client), (gpointer *)&self->client);
	self->finder = (LfOnlineFinder *)g_object_ref(lf_online_finder_get_for_client(client));
	self->event_id = g_signal_connect(self->finder, "event", G_CALLBACK(on_event), self);
	self->changed_id = g_signal_connect(self->finder, "changed", G_CALLBACK(on_changed), self);
	self->lines = g_ptr_array_new_with_free_func(g_free);
	self->return_x = self->return_y = -1;
	return self;
}

void
lf_finder_game_free(LfFinderGame *self)
{
	if (self == NULL)
		return;
	detach(self);
	g_clear_signal_handler(&self->event_id, self->finder);
	g_clear_signal_handler(&self->changed_id, self->finder);
	g_clear_object(&self->finder);
	if (self->client != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->client), (gpointer *)&self->client);
	g_free(self->instance_room);
	g_ptr_array_unref(self->lines);
	g_free(self);
}
