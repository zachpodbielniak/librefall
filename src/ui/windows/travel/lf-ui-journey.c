/*
 * lf-ui-journey.c - the Portal Stone's places and the carriage driver's fares
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Both menus are pages of the message box: one place (or fare) a page,
 * its buttons doing what they say and Next turning the page.
 */

#include "librefall.h"

#define JOURNEY_UI_KEY "lf-ui-journey"

typedef struct {
	GWeakRef  session;
	gboolean  installed;
} JourneyUi;

typedef struct {
	LfUiManager *ui;      /* borrowed: the box lives in it */
	guint        page;
	guint        count;
} Answer;

static void
journey_ui_free(gpointer data)
{
	JourneyUi *j;

	j = (JourneyUi *)data;
	g_weak_ref_clear(&j->session);
	g_free(j);
}

static JourneyUi *
state_of(LfUiManager *ui)
{
	return (JourneyUi *)g_object_get_data(G_OBJECT(ui), JOURNEY_UI_KEY);
}

static LfSession *
session_ref(LfUiManager *ui)
{
	JourneyUi *j;

	j = state_of(ui);
	return j != NULL ? (LfSession *)g_weak_ref_get(&j->session) : NULL;
}

/* a one-line box */
static void
say(
	LfUiManager *ui,
	const gchar *text
){
	const gchar *lines[2];

	lines[0] = text;
	lines[1] = NULL;
	lf_ui_message_box_show(ui, lines, NULL, NULL, NULL, NULL);
}

/* --- the Portal Stone --- */

static void
on_portal_answer(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfPortalStone *stone;
	Answer *a;

	a = (Answer *)user_data;
	session = session_ref(a->ui);
	stone = session != NULL ? lf_portal_stone_get_for_session(session) : NULL;
	if (stone == NULL || button < 0)
		return;
	if (a->count == 0) {
		/* Bind here, Close */
		if (button == 0 && lf_portal_stone_bind_here(stone, &error) < 0)
			say(a->ui, error->message);
		return;
	}
	switch (button) {
	case 0:
		if (!lf_portal_stone_travel(stone, a->page, &error))
			say(a->ui, error->message);
		break;
	case 1:
		lf_ui_journey_show_portal(a->ui, (a->page + 1) % a->count);
		break;
	case 2:
		if (lf_portal_stone_bind_here(stone, &error) < 0)
			say(a->ui, error->message);
		break;
	default:
		break;
	}
}

gboolean
lf_ui_journey_show_portal(
	LfUiManager *ui,
	guint        page
){
	static const gchar *const buttons[] = { "Go", "Next", "Bind here", "Close", NULL };
	static const gchar *const empty_buttons[] = { "Bind here", "Close", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *line = NULL;
	LfPortalStone *stone;
	const gchar *lines[4];
	Answer *a;
	guint count;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	session = session_ref(ui);
	stone = session != NULL ? lf_portal_stone_get_for_session(session) : NULL;
	if (stone == NULL)
		return FALSE;
	count = lf_portal_stone_get_count(stone);
	a = g_new0(Answer, 1);
	a->ui = ui;
	a->count = count;
	a->page = count > 0 ? page % count : 0;
	lines[0] = "<ce>The Portal Stone";
	if (count == 0) {
		lines[1] = "<ce>The stone remembers no place yet.";
		lines[2] = NULL;
		return lf_ui_message_box_show(ui, lines, empty_buttons, on_portal_answer, a, g_free);
	}
	line = g_strdup_printf("<ce>%u of %u: %s", a->page + 1, count,
	                       lf_portal_stone_get_bind(stone, a->page, NULL, NULL));
	lines[1] = line;
	lines[2] = NULL;
	return lf_ui_message_box_show(ui, lines, buttons, on_portal_answer, a, g_free);
}

static void
on_use_requested(
	LfPortalStone *stone,
	gpointer       user_data
){
	(void)stone;
	lf_ui_journey_show_portal(LF_UI_MANAGER(user_data), 0);
}

/* --- the carriage driver --- */

static void
on_fare_answer(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) fares = NULL;
	g_autoptr(GError) error = NULL;
	LfCarriages *carriages;
	Answer *a;

	a = (Answer *)user_data;
	session = session_ref(a->ui);
	carriages = session != NULL ? lf_carriages_get_for_session(session) : NULL;
	if (carriages == NULL || button < 0 || button == 3)
		return;
	if (button == 2) {
		lf_ui_journey_show_fares(a->ui, a->page + 1);
		return;
	}
	fares = lf_carriages_list_fares(carriages, &error);
	if (fares == NULL || a->page >= fares->len) {
		say(a->ui, error != NULL ? error->message : "The driver has no such fare.");
		return;
	}
	if (!lf_carriages_ride(carriages, (const LfCarriageFare *)g_ptr_array_index(fares, a->page),
	                       button == 0, &error))
		say(a->ui, error->message);
}

gboolean
lf_ui_journey_show_fares(
	LfUiManager *ui,
	guint        page
){
	static const gchar *const buttons[] = { "Ride", "Fast", "Next", "Close", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) fares = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *where = NULL;
	g_autofree gchar *price = NULL;
	const LfCarriageFare *fare;
	LfCarriages *carriages;
	const gchar *lines[5];
	Answer *a;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	session = session_ref(ui);
	carriages = session != NULL ? lf_carriages_get_for_session(session) : NULL;
	if (carriages == NULL)
		return FALSE;
	fares = lf_carriages_list_fares(carriages, &error);
	if (fares == NULL || fares->len == 0) {
		say(ui, error != NULL ? error->message : "The driver knows no road from here.");
		return TRUE;
	}
	a = g_new0(Answer, 1);
	a->ui = ui;
	a->count = fares->len;
	a->page = page % fares->len;
	fare = (const LfCarriageFare *)g_ptr_array_index(fares, a->page);
	where = g_strdup_printf("<ce>To %s (%u of %u)", fare->name, a->page + 1, a->count);
	price = g_strdup_printf("<ce>%d day%s on the road, %d gold", fare->days, fare->days == 1 ? "" : "s",
	                        fare->gold);
	lines[0] = "<ce>\"Where to?\"";
	lines[1] = where;
	lines[2] = price;
	lines[3] = NULL;
	return lf_ui_message_box_show(ui, lines, buttons, on_fare_answer, a, g_free);
}

static void
on_fare_requested(
	LfCarriages *carriages,
	gpointer     user_data
){
	(void)carriages;
	lf_ui_journey_show_fares(LF_UI_MANAGER(user_data), 0);
}

gboolean
lf_ui_journey_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	JourneyUi *j;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (state_of(ui) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "journey: installed already");
		return FALSE;
	}
	j = g_new0(JourneyUi, 1);
	g_weak_ref_init(&j->session, session);
	g_object_set_data_full(G_OBJECT(ui), JOURNEY_UI_KEY, j, journey_ui_free);
	if (lf_portal_stone_get_for_session(session) != NULL)
		g_signal_connect_object(lf_portal_stone_get_for_session(session), "use-requested",
		                        G_CALLBACK(on_use_requested), ui, (GConnectFlags)0);
	if (lf_carriages_get_for_session(session) != NULL)
		g_signal_connect_object(lf_carriages_get_for_session(session), "fare-requested",
		                        G_CALLBACK(on_fare_requested), ui, (GConnectFlags)0);
	return TRUE;
}
