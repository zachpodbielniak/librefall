/*
 * lf-bulletin-board.c - the towns' bulletin boards
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/interact/bulletin-boards.org).  Ported from
 * Daggerfall Unity (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity):
 * Game/PlayerActivate.cs (ActivateBulletinBoard: the reach of a person,
 * the location's name centred, a blank line and the news) and
 * Utility/RMBLayout.cs (the board model), by way of Daggerfall Online's
 * bulletinBoard.js (MIT).  The news is the rumour mill's
 * (lf_talk_manager_get_bulletin_news()).  See docs/licenses.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define BOARDS_DATA_KEY   "lf-bulletin-boards"
#define BOARDS_HOOK_OWNER "bulletin-boards"

struct _LfBulletinBoards {
	GObject    parent_instance;

	gchar    **last_lines;
	LfSession *session;     /* weak */
	LfHookBus *hooks;       /* owned, nullable */
	gchar     *owner;       /* this instance's hook owner: sessions share a bus */
};

enum {
	SIGNAL_READ,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfBulletinBoards, lf_bulletin_boards, G_TYPE_OBJECT)

gchar **
lf_bulletin_board_compose(
	const gchar *location_name,
	const gchar *news
){
	GPtrArray *lines;

	lines = g_ptr_array_new();
	g_ptr_array_add(lines, g_strdup_printf("<ce>%s", location_name != NULL ? location_name : ""));
	if (news != NULL && news[0] != '\0') {
		g_auto(GStrv) parts = NULL;
		guint i;

		/* "the message is split into two parts": a blank line, then it */
		g_ptr_array_add(lines, g_strdup(""));
		parts = g_strsplit(news, "\n", -1);
		for (i = 0; parts[i] != NULL; i++)
			g_ptr_array_add(lines, g_strdup(parts[i]));
	}
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

gboolean
lf_bulletin_board_find(
	LfSession    *session,
	const gfloat *point,
	gfloat       *out_centre
){
	g_autoptr(GArray) pixels = NULL;
	LfOverworld *overworld;
	LfWorld *world;
	gfloat best;
	gboolean found;
	guint p;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;
	overworld = lf_world_get_overworld(world);
	pixels = overworld != NULL ? lf_overworld_list_pixels(overworld) : NULL;
	found = FALSE;
	best = LF_BULLETIN_BOARD_REACH;
	for (p = 0; pixels != NULL && p < pixels->len; p++) {
		const LfMapPixel *pixel;
		LfScene *scene;
		gfloat origin[3];
		guint i;

		pixel = &g_array_index(pixels, LfMapPixel, p);
		scene = lf_overworld_get_pixel_scene(overworld, pixel->x, pixel->y);
		if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, pixel->x, pixel->y, origin))
			continue;
		for (i = 0; i < lf_scene_get_marker_count(scene, LF_SCENE_MARKER_BULLETIN_BOARD); i++) {
			gfloat at[3];
			gfloat d;

			if (!lf_scene_get_marker(scene, LF_SCENE_MARKER_BULLETIN_BOARD, i, at))
				continue;
			at[0] += origin[0];
			at[1] += origin[1];
			at[2] += origin[2];
			d = sqrtf((at[0] - point[0]) * (at[0] - point[0]) + (at[1] - point[1]) * (at[1] - point[1]) +
			          (at[2] - point[2]) * (at[2] - point[2]));
			if (d <= best) {
				best = d;
				found = TRUE;
				if (out_centre != NULL)
					memcpy(out_centre, at, sizeof(at));
			}
		}
	}
	return found;
}

static void
lf_bulletin_boards_dispose(GObject *object)
{
	LfBulletinBoards *self;

	self = LF_BULLETIN_BOARDS(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	g_clear_pointer(&self->owner, g_free);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_bulletin_boards_parent_class)->dispose(object);
}

static void
lf_bulletin_boards_finalize(GObject *object)
{
	g_strfreev(LF_BULLETIN_BOARDS(object)->last_lines);
	G_OBJECT_CLASS(lf_bulletin_boards_parent_class)->finalize(object);
}

static void
lf_bulletin_boards_class_init(LfBulletinBoardsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_bulletin_boards_dispose;
	object_class->finalize = lf_bulletin_boards_finalize;

	/**
	 * LfBulletinBoards::read:
	 * @self: the boards
	 * @lines: (array zero-terminated=1): the board's lines
	 *
	 * A board in reach was activated.
	 */
	signals[SIGNAL_READ] = g_signal_new("read", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                    NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRV);
}

static void
lf_bulletin_boards_init(LfBulletinBoards *self)
{
	(void)self;
}

gboolean
lf_bulletin_boards_read(
	LfBulletinBoards *self,
	LfSession        *session,
	const gfloat     *point,
	gfloat            distance
){
	g_autofree gchar *news = NULL;
	LfLocation *location;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_BULLETIN_BOARDS(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	if (!lf_bulletin_board_find(session, point, NULL))
		return FALSE;
	/* the board is a separate test from the pick: too far still spends the click */
	if (distance > LF_ACTIVATION_NPC_DISTANCE) {
		lf_session_post_message(session, LF_BULLETIN_BOARD_TOO_FAR);
		return TRUE;
	}
	world = lf_session_get_world(session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	if (lf_session_get_talk(session) != NULL)
		news = lf_talk_manager_get_bulletin_news(lf_session_get_talk(session));
	g_strfreev(self->last_lines);
	self->last_lines = lf_bulletin_board_compose(location != NULL ? lf_location_get_name(location) : NULL,
	                                             news);
	g_signal_emit(self, signals[SIGNAL_READ], 0, self->last_lines);
	return TRUE;
}

const gchar *const *
lf_bulletin_boards_get_last_lines(LfBulletinBoards *self)
{
	g_return_val_if_fail(LF_IS_BULLETIN_BOARDS(self), NULL);
	return (const gchar *const *)self->last_lines;
}

/* a hit on static geometry outside: a board? */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBulletinBoards *self;
	gfloat point[3];

	self = LF_BULLETIN_BOARDS(user_data);
	if (self->session == NULL || !lf_hook_event_get_boolean(event, "hit", FALSE) ||
	    lf_hook_event_get_int(event, "load-id", -1) != -1)
		return FALSE;
	point[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	point[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	point[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	return lf_bulletin_boards_read(self, self->session, point,
	                               (gfloat)lf_hook_event_get_double(event, "distance", 1e9));
}

LfBulletinBoards *
lf_bulletin_boards_attach(LfSession *session)
{
	LfBulletinBoards *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_bulletin_boards_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfBulletinBoards *)g_object_new(LF_TYPE_BULLETIN_BOARDS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), BOARDS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", BOARDS_HOOK_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, self->owner, on_activate, self,
		                         NULL, 0);
	}
	return self;
}

LfBulletinBoards *
lf_bulletin_boards_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfBulletinBoards *)g_object_get_data(G_OBJECT(session), BOARDS_DATA_KEY);
}
