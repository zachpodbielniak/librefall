/*
 * lf-multibox-game.c - the online feature's side of multiboxing
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.4.  The online feature makes one of these for its client:
 *
 *   - with multibox.broadcast, the broadcast link (leader or member, by
 *     multibox.leader, in group multibox.group); a link that cannot open
 *     (the group has a leader, an unsafe directory) says why on the
 *     message line and is tried again every few seconds;
 *   - every frame, the session's #LfMultibox (made on first use) with the
 *     game's input map, the link, multibox.actions and
 *     multibox.follow-distance, then its update.
 *
 * Without the online feature nothing here exists, so offline play never
 * opens a socket.
 */

#include "librefall.h"
#include "online/lf-multibox-game-private.h"

/* a link that failed is tried again this often */
#define RETRY_US (5 * G_USEC_PER_SEC)
/* the options are read again this often (the options window may change them) */
#define OPTIONS_US (G_USEC_PER_SEC)

struct _LfMultiboxGame {
	LfGame         *game;          /* borrowed: the game outlives its features */
	LfOnlineClient *client;        /* owned */
	LfMultiboxLink *link;          /* owned, nullable */
	gint64          next_link;     /* the next attempt to open the link */
	gchar          *link_error;    /* the last failure, posted once */
	gint64          next_options;
	gint64          last_frame;
	gchar          *actions;
	gdouble         distance;
	gboolean        broadcast;
};

LfMultiboxGame *
lf_multibox_game_new(
	LfGame         *game,
	LfOnlineClient *client
){
	LfMultiboxGame *self;

	g_return_val_if_fail(LF_IS_ONLINE_CLIENT(client), NULL);

	self = g_new0(LfMultiboxGame, 1);
	self->game = game;
	self->client = (LfOnlineClient *)g_object_ref(client);
	self->distance = 3.0;
	return self;
}

void
lf_multibox_game_free(LfMultiboxGame *self)
{
	if (self == NULL)
		return;
	/* the session's multiboxing lets go of the link, so its socket closes now */
	if (self->game != NULL && lf_game_get_session(self->game) != NULL &&
	    lf_multibox_get_for_session(lf_game_get_session(self->game)) != NULL)
		lf_multibox_set_link(lf_multibox_get_for_session(lf_game_get_session(self->game)), NULL);
	g_clear_object(&self->link);
	g_clear_object(&self->client);
	g_free(self->link_error);
	g_free(self->actions);
	g_free(self);
}

/* multibox.* as the configuration says now */
static void
read_options(LfMultiboxGame *self)
{
	LfConfig *config;

	config = self->game != NULL ? lf_game_get_config(self->game) : NULL;
	if (config == NULL)
		return;
	g_free(self->actions);
	self->actions = NULL;
	g_object_get(config, "multibox-broadcast", &self->broadcast, "multibox-actions", &self->actions,
	             "multibox-follow-distance", &self->distance, NULL);
}

/* the broadcast link, opened when wanted and not open (or retried) */
static void
ensure_link(
	LfMultiboxGame *self,
	LfSession      *session
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *group = NULL;
	LfConfig *config;
	gboolean leader;

	if (!self->broadcast) {
		g_clear_object(&self->link);
		return;
	}
	if (self->link != NULL || g_get_monotonic_time() < self->next_link)
		return;
	config = lf_game_get_config(self->game);
	g_object_get(config, "multibox-group", &group, "multibox-leader", &leader, NULL);
	self->link = lf_multibox_link_new(leader ? LF_MULTIBOX_ROLE_LEADER : LF_MULTIBOX_ROLE_MEMBER,
	                                  group, NULL, NULL, &error);
	if (self->link != NULL) {
		g_clear_pointer(&self->link_error, g_free);
		return;
	}
	self->next_link = g_get_monotonic_time() + RETRY_US;
	g_message("%s", error->message);
	if (g_strcmp0(self->link_error, error->message) != 0) {
		g_free(self->link_error);
		self->link_error = g_strdup(error->message);
		lf_session_post_message_for(session, error->message, 8.0);
	}
}

void
lf_multibox_game_update(
	LfMultiboxGame *self,
	LfSession      *session
){
	LfMultibox *multibox;
	gint64 now;
	gdouble delta;

	g_return_if_fail(self != NULL);
	g_return_if_fail(LF_IS_SESSION(session));

	now = g_get_monotonic_time();
	delta = self->last_frame > 0 ? (gdouble)(now - self->last_frame) / (gdouble)G_USEC_PER_SEC : 0.0;
	self->last_frame = now;
	if (now >= self->next_options) {
		read_options(self);
		self->next_options = now + OPTIONS_US;
	}
	ensure_link(self, session);

	multibox = lf_multibox_attach(session, self->client);
	lf_multibox_set_input(multibox, self->game != NULL ? lf_game_get_input(self->game) : NULL);
	lf_multibox_set_link(multibox, self->link);
	lf_multibox_set_broadcast_actions(multibox, self->actions);
	lf_multibox_set_follow_distance(multibox, self->distance);
	/* a frame longer than a second is a pause or a load, not walking time */
	lf_multibox_update(multibox, MIN(delta, 1.0));
}
