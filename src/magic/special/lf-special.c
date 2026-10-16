/*
 * lf-special.c - the lane's session wiring for curses, Daedra and artifacts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3, M11 U11.2).  The interim path that needs no
 * shared file: the keeper and the summoning service are object data of
 * the session, their state goes into registered save sections and their
 * tick is a POST_UPDATE handler.  When the next contract lets the session
 * own them (docs/design/lane-requests/special.org), lf_special_attach()
 * becomes the session's call and the getters stay as they are.
 */

#include "librefall.h"
#include "magic/special/lf-special-private.h"

#define ATTACHMENT_KEY "lf-special-attachment"

/* after the session's own end-of-tick work */
#define TICK_PRIORITY (100)

enum {
	HANDLER_TICK,
	HANDLER_NEW_GAME,
	HANDLER_LOAD,
	N_HANDLERS
};

/*
 * Attachment:
 * Object data of the session: the hook handlers (disconnected when the
 * session goes) and a weak pointer back for the handlers.
 */
typedef struct {
	LfSession *session;   /* weak */
	LfHookBus *hooks;     /* owned */
	guint      handlers[N_HANDLERS];
} Attachment;

static void
attachment_free(gpointer data)
{
	Attachment *attachment;
	guint i;

	attachment = (Attachment *)data;
	for (i = 0; i < N_HANDLERS; i++) {
		if (attachment->hooks != NULL && attachment->handlers[i] != 0)
			lf_hook_bus_disconnect(attachment->hooks, attachment->handlers[i]);
	}
	g_clear_object(&attachment->hooks);
	g_clear_weak_pointer(&attachment->session);
	g_free(attachment);
}

gint
lf_special_compare_ints(
	gconstpointer a,
	gconstpointer b
){
	gint x;
	gint y;

	x = GPOINTER_TO_INT(a);
	y = GPOINTER_TO_INT(b);
	return x < y ? -1 : (x > y ? 1 : 0);
}

/* --- hooks --- */

/* the end of a tick: the curses and the Oghma Infinium */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	Attachment *attachment;
	LfCurses *curses;

	(void)event;
	attachment = (Attachment *)user_data;
	if (attachment->session == NULL)
		return FALSE;
	curses = (LfCurses *)g_object_get_data(G_OBJECT(attachment->session), LF_SPECIAL_CURSES_KEY);
	if (curses != NULL)
		lf_curses_update(curses);
	lf_artifacts_take_oghma_level_up(attachment->session);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	Attachment *attachment;
	LfCurses *curses;
	LfDaedraSummoning *summoning;

	(void)event;
	attachment = (Attachment *)user_data;
	if (attachment->session == NULL)
		return FALSE;
	curses = (LfCurses *)g_object_get_data(G_OBJECT(attachment->session), LF_SPECIAL_CURSES_KEY);
	if (curses != NULL)
		lf_curses_session_reset(curses, FALSE);
	summoning = (LfDaedraSummoning *)g_object_get_data(G_OBJECT(attachment->session),
	                                                   LF_SPECIAL_SUMMONING_KEY);
	if (summoning != NULL)
		lf_daedra_summoning_reset(summoning);
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	Attachment *attachment;
	LfCurses *curses;

	(void)event;
	attachment = (Attachment *)user_data;
	if (attachment->session == NULL)
		return FALSE;
	curses = (LfCurses *)g_object_get_data(G_OBJECT(attachment->session), LF_SPECIAL_CURSES_KEY);
	if (curses != NULL)
		lf_curses_session_reset(curses, TRUE);
	return FALSE;
}

/* --- save sections --- */

static GVariant *
save_curses(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_curses_save_state(LF_CURSES(user_data));
}

static gboolean
load_curses(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	return lf_curses_restore_state(LF_CURSES(user_data), state, error);
}

static GVariant *
save_daedra(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_daedra_summoning_save_state(LF_DAEDRA_SUMMONING(user_data));
}

static gboolean
load_daedra(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	return lf_daedra_summoning_restore_state(LF_DAEDRA_SUMMONING(user_data), state, error);
}

/* --- attach --- */

gboolean
lf_special_is_attached(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	return g_object_get_data(G_OBJECT(session), ATTACHMENT_KEY) != NULL;
}

void
lf_special_attach(LfSession *session)
{
	Attachment *attachment;
	LfCurses *curses;
	LfDaedraSummoning *summoning;
	LfSaveGame *saves;
	LfHookBus *hooks;

	g_return_if_fail(LF_IS_SESSION(session));

	if (lf_special_is_attached(session))
		return;

	/* --- 1. the objects --- */
	curses = lf_curses_new(session);
	g_object_set_data_full(G_OBJECT(session), LF_SPECIAL_CURSES_KEY, curses, g_object_unref);
	summoning = lf_daedra_summoning_new(session);
	g_object_set_data_full(G_OBJECT(session), LF_SPECIAL_SUMMONING_KEY, summoning,
	                       g_object_unref);
	lf_curses_session_reset(curses, FALSE);

	/* --- 2. the hooks --- */
	attachment = g_new0(Attachment, 1);
	g_set_weak_pointer(&attachment->session, session);
	hooks = lf_session_get_hooks(session);
	if (hooks != NULL) {
		attachment->hooks = g_object_ref(hooks);
		attachment->handlers[HANDLER_TICK] =
			lf_hook_bus_connect_full(hooks, LF_HOOK_POST_UPDATE, LF_SPECIAL_HOOK_OWNER,
			                         on_post_update, attachment, NULL, TICK_PRIORITY);
		attachment->handlers[HANDLER_NEW_GAME] =
			lf_hook_bus_connect_full(hooks, LF_HOOK_NEW_GAME, LF_SPECIAL_HOOK_OWNER,
			                         on_new_game, attachment, NULL, TICK_PRIORITY);
		attachment->handlers[HANDLER_LOAD] =
			lf_hook_bus_connect_full(hooks, LF_HOOK_LOAD, LF_SPECIAL_HOOK_OWNER, on_load,
			                         attachment, NULL, TICK_PRIORITY);
	}
	g_object_set_data_full(G_OBJECT(session), ATTACHMENT_KEY, attachment, attachment_free);

	/* --- 3. the save sections --- */
	saves = lf_session_get_save_game(session);
	if (saves != NULL) {
		/* a refused registration does not take the reference */
		if (!lf_save_game_register_section(saves, "curses", save_curses, load_curses,
		                                   g_object_ref(curses), g_object_unref)) {
			g_debug("special: the \"curses\" save section is taken");
			g_object_unref(curses);
		}
		if (!lf_save_game_register_section(saves, "daedra", save_daedra, load_daedra,
		                                   g_object_ref(summoning), g_object_unref)) {
			g_debug("special: the \"daedra\" save section is taken");
			g_object_unref(summoning);
		}
	}
}

LfCurses *
lf_curses_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	lf_special_attach(session);
	return (LfCurses *)g_object_get_data(G_OBJECT(session), LF_SPECIAL_CURSES_KEY);
}

LfDaedraSummoning *
lf_daedra_summoning_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	lf_special_attach(session);
	return (LfDaedraSummoning *)g_object_get_data(G_OBJECT(session), LF_SPECIAL_SUMMONING_KEY);
}
