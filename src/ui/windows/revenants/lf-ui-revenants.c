/*
 * lf-ui-revenants.c - the revenants' words and the kill-or-spare choice
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.3.  Only signal handlers: #LfRevenants decides, this file
 * says it (HUD messages) and asks (the message box).  Daggerfall
 * Online's choice reuses its loot window; ours is the quest message box
 * with two buttons, the classic skin's way of asking.
 */

#include "librefall.h"

#define STATE_KEY "lf-ui-revenants"

/* the choice's context: which revenant, the UI (weak) */
typedef struct {
	GWeakRef ui;
	guint    id;
} Choice;

static void
choice_free(gpointer data)
{
	Choice *choice;

	choice = (Choice *)data;
	g_weak_ref_clear(&choice->ui);
	g_free(choice);
}

/* the session behind @ui, borrowed */
static LfSession *
session_of(LfUiManager *ui)
{
	GWeakRef *ref;
	LfSession *session;

	ref = (GWeakRef *)g_object_get_data(G_OBJECT(ui), STATE_KEY);
	if (ref == NULL)
		return NULL;
	session = (LfSession *)g_weak_ref_get(ref);
	if (session == NULL)
		return NULL;
	g_object_unref(session);    /* the session outlives its UI calls */
	return session;
}

static void
weak_ref_free(gpointer data)
{
	g_weak_ref_clear((GWeakRef *)data);
	g_free(data);
}

static void
on_created(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	gboolean     first,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;

	(void)revenants;
	if (!first)
		text = g_strdup_printf("%s has grown stronger. It will come for you again.", lf_revenant_get_name(revenant));
	else if (lf_revenant_get_deed(revenant) == LF_REVENANT_DEED_SLEW)
		text = g_strdup_printf("The %s that killed you lives on as %s. It will come for you again.",
		                       lf_revenant_get_kind_name(revenant), lf_revenant_get_name(revenant));
	else
		text = g_strdup_printf("The %s got away. It will remember you as %s does.",
		                       lf_revenant_get_kind_name(revenant), lf_revenant_get_name(revenant));
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
}

static void
on_taunted(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	const gchar *line,
	gpointer     user_data
){
	(void)revenants;
	(void)revenant;
	(void)enemy;
	lf_ui_hud_add_message_for(LF_UI_MANAGER(user_data), line, LF_UI_REVENANTS_TAUNT_SECONDS);
}

static void
on_ended(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;

	switch (lf_revenant_get_end(revenant)) {
	case LF_REVENANT_END_SLAIN:
		text = g_strdup_printf("%s has fallen. Your feud is over.", lf_revenant_get_name(revenant));
		break;
	case LF_REVENANT_END_LAIR_CLEARED:
		text = g_strdup_printf("%s has fallen in its own lair. Your feud is over.",
		                       lf_revenant_get_name(revenant));
		break;
	case LF_REVENANT_END_SPARED:
		text = g_strdup_printf("%s swears off the feud and leaves.", lf_revenant_get_name(revenant));
		break;
	case LF_REVENANT_END_DIED:
		text = g_strdup_printf("%s is dead, though not by your hand.", lf_revenant_get_name(revenant));
		break;
	case LF_REVENANT_END_NONE:
	case LF_REVENANT_END_FORGOTTEN:
	default:
		return;
	}
	lf_ui_hud_add_message(LF_UI_MANAGER(user_data), text);
	if (lf_revenant_get_told(revenant) != 0 && lf_revenants_get(revenants, lf_revenant_get_told(revenant)) != NULL) {
		g_autofree gchar *word = NULL;

		/* an ally's word: the lair it told of */
		word = g_strdup_printf("Before it goes, it tells you where %s lairs. The place is marked on your map.",
		                       lf_revenant_get_name(lf_revenants_get(revenants, lf_revenant_get_told(revenant))));
		lf_ui_hud_add_message(LF_UI_MANAGER(user_data), word);
	}
	if (lf_revenant_get_trophy(revenant) != NULL) {
		g_autofree gchar *trophy = NULL;

		trophy = g_strdup_printf("Its body holds %s.", lf_revenant_get_trophy(revenant));
		lf_ui_hud_add_message(LF_UI_MANAGER(user_data), trophy);
	}
}

static void
on_choice(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	LfRevenants *revenants;
	LfSession *session;
	Choice *choice;
	LfRevenantMercy mercy;

	choice = (Choice *)user_data;
	ui = (LfUiManager *)g_weak_ref_get(&choice->ui);
	if (ui == NULL || button < 0)
		return;    /* dismissed: it kneels and asks again */
	session = session_of(ui);
	revenants = session != NULL ? lf_revenants_get_for_session(session) : NULL;
	if (revenants == NULL)
		return;
	if (button == 0) {
		if (!lf_revenants_kill(revenants, choice->id, NULL, &error))
			lf_ui_hud_add_message(ui, error->message);
		return;
	}
	if (!lf_revenants_spare(revenants, choice->id, &mercy, &error)) {
		lf_ui_hud_add_message(ui, error->message);
		return;
	}
	if (mercy == LF_REVENANT_MERCY_NEMESIS)
		lf_ui_hud_add_message(ui, "It slinks away, and you know you will meet again.");
}

static void
on_yielded(
	LfRevenants *revenants,
	LfRevenant  *revenant,
	LfEnemy     *enemy,
	gpointer     user_data
){
	g_autofree gchar *head = NULL;
	g_autofree gchar *plea = NULL;
	g_autofree gchar *plea_line = NULL;
	g_autofree gchar *head_line = NULL;
	const gchar *lines[5];
	static const gchar *const buttons[] = { "Kill", "Spare", NULL };
	Choice *choice;

	(void)revenants;
	(void)enemy;
	head = g_strdup_printf("%s yields.", lf_revenant_get_name(revenant));
	head_line = g_strdup_printf("<ce>%s", head);
	plea = lf_revenant_make_plea(revenant);
	plea_line = g_strdup_printf("<ce>%s", plea);
	lines[0] = head_line;
	lines[1] = plea_line;
	lines[2] = "<ce>Kill it for a trophy, or spare it?";
	lines[3] = NULL;
	choice = g_new0(Choice, 1);
	g_weak_ref_init(&choice->ui, user_data);
	choice->id = lf_revenant_get_id(revenant);
	lf_ui_message_box_show(LF_UI_MANAGER(user_data), lines, buttons, on_choice, choice, choice_free);
}

gboolean
lf_ui_revenants_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	LfRevenants *revenants;
	GWeakRef *ref;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (g_object_get_data(G_OBJECT(ui), STATE_KEY) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the revenants' presentation is installed already");
		return FALSE;
	}
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, session);
	g_object_set_data_full(G_OBJECT(ui), STATE_KEY, ref, weak_ref_free);
	revenants = lf_revenants_get_for_session(session);
	if (revenants == NULL)
		return TRUE;
	g_signal_connect_object(revenants, "created", G_CALLBACK(on_created), ui, 0);
	g_signal_connect_object(revenants, "taunted", G_CALLBACK(on_taunted), ui, 0);
	g_signal_connect_object(revenants, "yielded", G_CALLBACK(on_yielded), ui, 0);
	g_signal_connect_object(revenants, "ended", G_CALLBACK(on_ended), ui, 0);
	return TRUE;
}
