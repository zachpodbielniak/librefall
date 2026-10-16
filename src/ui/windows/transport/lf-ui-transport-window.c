/*
 * lf-ui-transport-window.c - foot, horse, cart or ship; the wagon
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 * Game/UserInterfaceWindows/DaggerfallTransportWindow.cs (MOVE00I0.IMG
 * centred 50 units down; foot (5, 5), horse (5, 14), cart (5, 23) and
 * ship (5, 32) buttons of 120 x 7; exit (44, 42, 43, 15); MOVE01I0.IMG's
 * (1, 10), (1, 19), (1, 28) strips of 120 x 7 over a missing horse, cart
 * or ship; the transport key closes it again), DaggerfallUI's
 * dfuiOpenTransportWindow (not indoors, only on the ground) and
 * DaggerfallInventoryWindow's wagon button.
 *
 * Without the classic art (tests, the modern skin) the buttons carry
 * their labels.  The view state is the window's own (no slot in the
 * shared windows state): nothing but the session's transport.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"

#define TRANSPORT_ART       "classic:MOVE00I0.IMG"
#define TRANSPORT_OFF_FILE  "MOVE01I0.IMG"
#define TRANSPORT_Y         (50.0f)
/* MOVE00I0.IMG's size, used without the art */
#define TRANSPORT_W         (131.0f)
#define TRANSPORT_H         (60.0f)

enum {
	TR_FOOT,
	TR_HORSE,
	TR_CART,
	TR_SHIP,
	TR_EXIT
};

/* the session's transport (borrowed) and the session (a reference) */
static LfTransport *
window_transport(
	LfUiWindows  *w,
	LfSession   **out_session
){
	LfSession *session;

	session = lf_ui_windows_get_session(w);
	*out_session = session;
	return session != NULL ? lf_transport_get_for_session(session) : NULL;
}

/* posts a refusal to the HUD */
static void
post(
	LfSession   *session,
	const gchar *message
){
	if (session != NULL && message != NULL)
		lf_session_post_message(session, message);
}

/* the disabled strips and the labels */
static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfTransport *transport;
	gboolean classic;
	guint width;
	guint height;

	transport = window_transport(w, &session);
	classic = lf_ui_win_image_size(w, TRANSPORT_ART, &width, &height);
	if (classic) {
		LfUiFrame *art;

		art = lf_ui_win_get(w, "TransportWindowArt", LF_TYPE_UI_TEXTURE);
		if (art != NULL)
			lf_ui_frame_set_size(art, (gfloat)width, (gfloat)height);
	} else {
		LfUiFrame *art;

		art = lf_ui_win_get(w, "TransportWindowArt", LF_TYPE_UI_TEXTURE);
		if (art != NULL)
			lf_ui_texture_set_color(LF_UI_TEXTURE(art), 0.15f, 0.12f, 0.1f, 0.95f);
	}
	lf_ui_magic_set_button_text(w, "TransportWindowFoot", classic ? NULL : "Foot");
	lf_ui_magic_set_button_text(w, "TransportWindowHorse", classic ? NULL : "Horse");
	lf_ui_magic_set_button_text(w, "TransportWindowCart", classic ? NULL : "Cart");
	lf_ui_magic_set_button_text(w, "TransportWindowShip", classic ? NULL : "Ship");
	lf_ui_magic_set_button_text(w, "TransportWindowExit", classic ? NULL : "Exit");
	lf_ui_win_set_shown(w, "TransportWindowHorseOff",
	                    transport == NULL || !lf_transport_has_horse(transport));
	lf_ui_win_set_shown(w, "TransportWindowCartOff",
	                    transport == NULL || !lf_transport_has_cart(transport));
	lf_ui_win_set_shown(w, "TransportWindowShipOff",
	                    transport == NULL || !lf_transport_has_ship(transport));
}

/* a choice: the mode, then the window closes (a refusal stays open) */
static void
choose(
	LfUiWindows     *w,
	LfTransportMode  mode
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfTransport *transport;

	transport = window_transport(w, &session);
	if (transport == NULL)
		return;
	/* a missing horse, cart or ship is a disabled button: no answer */
	if ((mode == LF_TRANSPORT_MODE_HORSE && !lf_transport_has_horse(transport)) ||
	    (mode == LF_TRANSPORT_MODE_CART && !lf_transport_has_cart(transport)) ||
	    (mode == LF_TRANSPORT_MODE_SHIP && !lf_transport_has_ship(transport)))
		return;
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TRANSPORT);
	if (!lf_transport_set_mode(transport, mode, &error))
		post(session, error->message);
}

static void
transport_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	(void)args;
	switch (id) {
	case TR_FOOT:
		choose(w, LF_TRANSPORT_MODE_FOOT);
		break;
	case TR_HORSE:
		choose(w, LF_TRANSPORT_MODE_HORSE);
		break;
	case TR_CART:
		choose(w, LF_TRANSPORT_MODE_CART);
		break;
	case TR_SHIP:
		choose(w, LF_TRANSPORT_MODE_SHIP);
		break;
	case TR_EXIT:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TRANSPORT);
		break;
	}
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	refresh((LfUiWindows *)user_data);
}

/* a disabled strip of MOVE01I0.IMG over a button */
static void
off_strip(
	LfUiWindows  *w,
	LfUiFrame    *art,
	const gchar  *name,
	gfloat        y,
	gint          source_y,
	GError      **error
){
	g_autofree gchar *source = NULL;
	LfUiFrame *strip;

	strip = lf_ui_win_make(w, "Texture", name, art, error);
	if (strip == NULL)
		return;
	lf_ui_win_place(strip, 5.0f, y, 120.0f, 7.0f);
	source = g_strdup_printf("classic:%s#1,%d,120,7", TRANSPORT_OFF_FILE, source_y);
	lf_ui_texture_set_source(LF_UI_TEXTURE(strip), source);
	lf_ui_frame_set_level(strip, lf_ui_frame_get_level(art) + 5);
	lf_ui_frame_hide(strip);
}

LfUiFrame *
lf_ui_transport_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *art;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TRANSPORT_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_TRANSPORT_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TRANSPORT_WINDOW_NAME, 0.0f, &panel, &local);
	art = NULL;
	if (panel != NULL)
		art = lf_ui_win_make(w, "Texture", "TransportWindowArt", panel, &local);
	if (art != NULL) {
		lf_ui_frame_set_point(art, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TRANSPORT_Y);
		lf_ui_frame_set_size(art, TRANSPORT_W, TRANSPORT_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(art), TRANSPORT_ART);
		lf_ui_frame_set_mouse_enabled(art, TRUE);
	}
	lf_ui_magic_button(w, art, "TransportWindowFoot", 5.0f, 5.0f, 120.0f, 7.0f, transport_action,
	                   TR_FOOT, &local);
	lf_ui_magic_button(w, art, "TransportWindowHorse", 5.0f, 14.0f, 120.0f, 7.0f, transport_action,
	                   TR_HORSE, &local);
	lf_ui_magic_button(w, art, "TransportWindowCart", 5.0f, 23.0f, 120.0f, 7.0f, transport_action,
	                   TR_CART, &local);
	lf_ui_magic_button(w, art, "TransportWindowShip", 5.0f, 32.0f, 120.0f, 7.0f, transport_action,
	                   TR_SHIP, &local);
	lf_ui_magic_button(w, art, "TransportWindowExit", 44.0f, 42.0f, 43.0f, 15.0f, transport_action,
	                   TR_EXIT, &local);
	if (art != NULL && local == NULL) {
		off_strip(w, art, "TransportWindowHorseOff", 14.0f, 10, &local);
		off_strip(w, art, "TransportWindowCartOff", 23.0f, 19, &local);
		off_strip(w, art, "TransportWindowShipOff", 32.0f, 28, &local);
	}
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TRANSPORT_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	refresh(w);
	return root;
}

gboolean
lf_ui_transport_window_open(
	LfUiManager  *ui,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfTransport *transport;
	LfPlayerMotor *motor;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	transport = w != NULL ? window_transport(w, &session) : NULL;
	if (transport == NULL || lf_ui_manager_get_frame(ui, LF_UI_TRANSPORT_WINDOW_NAME) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "transport: no window or no transport");
		return FALSE;
	}
	if (lf_world_get_space(lf_session_get_world(session)) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "You cannot change your transportation indoors.");
		post(session, (*error)->message);
		return FALSE;
	}
	motor = lf_session_get_player_motor(session);
	if (motor != NULL && !lf_player_motor_is_grounded(motor)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You must be on the ground.");
		return FALSE;
	}
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TRANSPORT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "transport: the window did not open");
		return FALSE;
	}
	refresh(w);
	return TRUE;
}

gboolean
lf_ui_transport_window_open_wagon(
	LfUiManager  *ui,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	LfTransport *transport;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	transport = w != NULL ? window_transport(w, &session) : NULL;
	if (transport == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "wagon: no transport");
		return FALSE;
	}
	if (!lf_transport_can_access_wagon(transport, error)) {
		post(session, (*error)->message);
		return FALSE;
	}
	if (!lf_ui_windows_open_loot(ui, lf_transport_get_wagon(transport))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "wagon: the windows are not installed");
		return FALSE;
	}
	return TRUE;
}
