/*
 * lf-ui-hud-extras.c - large HUD, mode icon, near-death warning, riding
 *   view and tooltips
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 parity unit (U7.3).  Ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity):
 *
 * - Game/UserInterface/HUDLarge.cs: MAIN00I0.IMG (320 x 46) at the
 *   bottom, MCOL00I0.CIF's colour background (5, 5, 66, 36), the head
 *   (7, 8, 33, 30), the vitals (49 / 57 / 65, 7, 4, 32), the
 *   interaction mode (131, 0, 47, 23) from MAIN01I0.IMG (steal, talk,
 *   grab, info stacked 23 apart), and the buttons: options (71, 0, 12,
 *   46), spellbook (84, 0), inventory (178, 0), sheathe (225, 0), use
 *   magic item (84, 23), transport (131, 23), map (178, 23; right click
 *   the travel map), rest (225, 23), compass (275, 2, 43, 42; the status
 *   line), head (the character sheet); the mode cycles steal, talk,
 *   grab, info (right click backwards); the small compass and vitals
 *   hide while it shows;
 * - Game/UserInterface/HUDInteractionModeIcon.cs: the mode beside the
 *   vitals (the "classic" setting, here MAIN01I0.IMG's art at half
 *   size; DFU ships its own icons);
 * - Game/UserInterface/HUDFlickerController.cs: below 40 % health a hit
 *   flickers the view red, below 20 % it throbs (deterministic waves
 *   here instead of DFU's random reversals);
 * - Game/TransportManager.cs OnGUI: the horse (MRED00I0) or cart
 *   (MRED01I0) at the bottom, 0.8 times as wide as tall, raised over a
 *   docked large HUD (LargeHUDOffsetHorse), bobbing with the riding
 *   frame (the IMG instead of the four CFA frames);
 * - Game/UserInterface/ToolTip.cs: a dark box with the text under the
 *   hovered frame (DFU follows the pointer);
 * - Game/UserInterface/HUDEscortingNPCFaces.cs: the escorted people's
 *   faces (#LfEscortFaces) down the left edge;
 * - Game/UserInterface/HUDBreathBar.cs (M7 integration, the movement
 *   lane's request 10): the breath bar while short of breath.
 *
 * The extras hide while a built-in window is open.  The view state lives on the manager as object
 * data; the root's OnUpdate drives everything.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/lf-ui-private.h"

#include <math.h>
#include <string.h>

#define EXTRAS_STATE_KEY   "lf-ui-hud-extras"
#define LARGE_ART          "classic:MAIN00I0.IMG"
#define LARGE_COLOR_ART    "cif:MCOL00I0.CIF/0/0"
#define MODES_FILE         "MAIN01I0.IMG"
#define HORSE_ART          "classic:MRED00I0.IMG"
#define CART_ART           "classic:MRED01I0.IMG"
#define LARGE_W            (320.0f)
/* the small HUD's vitals: 10 from the corner, 20 wide */
#define ICON_X             (34.0f)
#define ICON_BOTTOM        (10.0f)
#define ICON_W             (24.0f)
#define ICON_H             (12.0f)
/* the riding view without art: MRED00I0.IMG's size */
#define RIDING_W           (100.0f)
#define RIDING_H           (97.0f)
/* TransportManager.ScaleFactorX */
#define RIDING_SCALE_X     (0.8f)
#define TOOLTIP_PAD        (2.0f)

enum {
	LG_OPTIONS,
	LG_SPELLBOOK,
	LG_INVENTORY,
	LG_SHEATHE,
	LG_USE_ITEM,
	LG_TRANSPORT,
	LG_MAP,
	LG_REST,
	LG_COMPASS,
	LG_HEAD,
	LG_MODE
};

typedef struct {
	/* near death */
	gfloat      last_health;     /* share of the last update, -1 none */
	gdouble     flicker;         /* seconds of fast flicker left */
	gdouble     clock;
	gfloat      alpha;
	/* large HUD */
	gboolean    hid_small;       /* the small compass and vitals are ours to show */
	gchar      *head_source;
	/* tooltips: frame name -> text */
	GHashTable *tooltips;
	gchar      *tooltip_shown;
} ExtrasState;

static void
extras_state_free(gpointer data)
{
	ExtrasState *state;

	state = (ExtrasState *)data;
	g_hash_table_unref(state->tooltips);
	g_free(state->tooltip_shown);
	g_free(state->head_source);
	g_free(state);
}

static ExtrasState *
extras_state(LfUiManager *ui)
{
	return (ExtrasState *)g_object_get_data(G_OBJECT(ui), EXTRAS_STATE_KEY);
}

static gboolean
config_bool(
	LfSession   *session,
	const gchar *key
){
	gboolean value;

	value = FALSE;
	g_object_get(lf_session_get_config(session), key, &value, NULL);
	return value;
}

/* MAIN01I0.IMG's rows: steal 0, talk 23, grab 46, info 69 */
static gchar *
mode_source(LfActivationMode mode)
{
	gint y;

	switch (mode) {
	case LF_ACTIVATION_MODE_STEAL:
		y = 0;
		break;
	case LF_ACTIVATION_MODE_TALK:
		y = 23;
		break;
	case LF_ACTIVATION_MODE_INFO:
		y = 69;
		break;
	case LF_ACTIVATION_MODE_GRAB:
	default:
		y = 46;
		break;
	}
	return g_strdup_printf("classic:%s#0,%d,47,23", MODES_FILE, y);
}

/* the player's head CIF frame, as the paper doll's (or the curse's head) */
static gchar *
head_source(LfSession *session)
{
	g_autoptr(LfRaceTemplate) race = NULL;
	LfPlayer *player;
	const gchar *file;
	gboolean female;

	player = lf_session_get_player(session);
	if (player == NULL)
		return NULL;
	/* M7 (special lane request 8): a vampire's head, the beast's in beast
	 * form (DFU GetCustomHeadImageData) */
	if (lf_entity_get_effects(LF_ENTITY(player)) != NULL) {
		const gchar *curse_file;
		gint record;

		if (lf_curses_get_head_image(lf_entity_get_effects(LF_ENTITY(player)), lf_player_get_race(player),
		                             lf_entity_get_gender(LF_ENTITY(player)), &curse_file, &record))
			return g_str_has_suffix(curse_file, ".CIF")
			       ? g_strdup_printf("cif:%s/%d/0", curse_file, record)
			       : g_strdup_printf("classic:%s", curse_file);
	}
	female = lf_entity_get_gender(LF_ENTITY(player)) == LF_MOBILE_GENDER_FEMALE;
	if (lf_session_get_tables(session) != NULL && lf_player_get_race(player) != LF_RACE_NONE)
		race = lf_race_template_lookup(lf_session_get_tables(session), lf_player_get_race(player),
		                               NULL);
	file = race != NULL ? (female ? race->heads_female : race->heads_male) : NULL;
	if (file == NULL)
		file = female ? "FACE10I0.CIF" : "FACE00I0.CIF";
	return g_strdup_printf("cif:%s/%d/0", file, MAX(lf_player_get_face_index(player), 0));
}

/* N, NE, E ... of a yaw (0 = +Z is north) */
static const gchar *
heading_name(gfloat yaw)
{
	static const gchar *const names[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	gint index;

	index = (gint)lroundf(yaw / 45.0f);
	return names[((index % 8) + 8) % 8];
}

/* a vertical vitals bar: filled from the bottom by @share */
static void
set_bar(
	LfUiWindows *w,
	const gchar *name,
	gfloat       x,
	gfloat       share
){
	LfUiFrame *bar;
	gfloat height;

	bar = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (bar == NULL)
		return;
	share = CLAMP(share, 0.0f, 1.0f);
	height = 32.0f * share;
	lf_ui_win_place(bar, x, 7.0f + 32.0f - height, 4.0f, MAX(height, 0.01f));
	if (share <= 0.0f)
		lf_ui_frame_hide(bar);
	else
		lf_ui_frame_show(bar);
}

static gfloat
share_of(
	gint value,
	gint maximum
){
	return maximum > 0 ? (gfloat)value / (gfloat)maximum : 0.0f;
}

/* --- the parts' updates --- */

/*
 * update_spirit:
 * M21 (U21.6): while the player is a ghost the banner shows the corpse
 * direction and what may be done here; the button beside it resurrects.
 */
static void
update_spirit(
	LfUiWindows *w,
	LfSession   *session
){
	g_autofree gchar *line = NULL;
	LfSpirit *spirit;

	spirit = lf_spirit_get_for_session(session);
	line = spirit != NULL ? lf_spirit_describe(spirit) : NULL;
	lf_ui_win_set_shown(w, "HudSpirit", line != NULL);
	if (line != NULL) {
		LfUiFrame *text;
		LfUiFrame *holder;
		gfloat width;
		gfloat height;

		lf_ui_win_set_text(w, "HudSpiritText", line);
		/* the banner as wide as its line (the HUD layout stacks it) */
		text = lf_ui_win_get(w, "HudSpiritText", LF_TYPE_UI_FONT_STRING);
		holder = lf_ui_win_get(w, "HudSpirit", LF_TYPE_UI_FRAME);
		if (text != NULL && holder != NULL) {
			if (!lf_ui_font_string_measure(LF_UI_FONT_STRING(text), &width, &height))
				width = 6.0f * (gfloat)g_utf8_strlen(line, -1);
			lf_ui_frame_set_size(holder, width + 8.0f, 12.0f);
		}
	}
}

/* the banner's button: resurrect where the ghost may */
static void
spirit_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfSession) session = NULL;
	LfSpirit *spirit;

	(void)id;
	(void)args;
	session = lf_ui_windows_get_session(w);
	spirit = session != NULL ? lf_spirit_get_for_session(session) : NULL;
	if (spirit != NULL && !lf_spirit_resurrect(spirit, &error))
		lf_session_post_message(session, error->message);
}

static void
update_near_death(
	LfUiWindows *w,
	ExtrasState *state,
	LfSession   *session,
	gboolean     hidden,
	gdouble      elapsed
){
	LfUiFrame *veil;
	LfPlayer *player;
	gfloat share;
	gfloat alpha;

	veil = lf_ui_win_get(w, "HudNearDeath", LF_TYPE_UI_TEXTURE);
	player = lf_session_get_player(session);
	alpha = 0.0f;
	state->clock += elapsed;
	if (player != NULL && config_bool(session, "enhancements-near-death-warning")) {
		share = share_of(lf_entity_get_health(LF_ENTITY(player)),
		                 lf_entity_get_max_health(LF_ENTITY(player)));
		/* a hit starts the fast flicker (vitalsDetector.HealthLost) */
		if (state->last_health >= 0.0f && share < state->last_health)
			state->flicker = LF_UI_HUD_NEAR_DEATH_FLICKER_SECONDS;
		/* healing ends it unless still wounded */
		if (state->last_health >= 0.0f && share > state->last_health &&
		    share >= LF_UI_HUD_NEAR_DEATH_WOUNDED)
			state->flicker = 0.0;
		state->last_health = share;
		if (share > 0.0f && share < LF_UI_HUD_NEAR_DEATH_INJURED) {
			if (state->flicker > 0.0)
				alpha = 0.45f * (gfloat)fabs(sin(state->clock * G_PI * 8.0));
			else if (share < LF_UI_HUD_NEAR_DEATH_WOUNDED)
				alpha = 0.18f + 0.12f * (gfloat)sin(state->clock * G_PI);
		}
	} else {
		state->last_health = -1.0f;
	}
	if (state->flicker > 0.0)
		state->flicker = MAX(state->flicker - elapsed, 0.0);
	state->alpha = hidden ? 0.0f : alpha;
	if (veil == NULL)
		return;
	if (state->alpha <= 0.0f) {
		lf_ui_frame_hide(veil);
		return;
	}
	lf_ui_texture_set_color(LF_UI_TEXTURE(veil), 0.75f, 0.0f, 0.0f, state->alpha);
	lf_ui_frame_show(veil);
}

/*
 * update_breath:
 * M7 (movement lane request 10), Daggerfall Unity HUDBreathBar: a bar 6
 * wide at x 306 whose full height is the live endurance, filled by the
 * breath left, yellow, red below endurance / 8 + 4; shown while the
 * player is short of breath (under water, then until it recovers).
 */
static void
update_breath(
	LfUiWindows *w,
	LfSession   *session,
	gboolean     hidden
){
	LfUiFrame *bar;
	LfUiFrame *holder;
	LfMovement *movement;
	LfPlayer *player;
	gint breath;
	gint max_breath;
	gint endurance;
	gfloat fill;

	bar = lf_ui_win_get(w, "HudBreathBar", LF_TYPE_UI_TEXTURE);
	holder = lf_ui_win_get(w, "HudBreath", LF_TYPE_UI_TEXTURE);
	if (bar == NULL || holder == NULL)
		return;
	movement = lf_session_get_movement(session);
	player = lf_session_get_player(session);
	if (hidden || movement == NULL || player == NULL) {
		lf_ui_frame_hide(holder);
		return;
	}
	breath = lf_movement_get_breath(movement);
	max_breath = lf_movement_get_max_breath(movement);
	if (max_breath <= 0 || breath >= max_breath) {
		lf_ui_frame_hide(holder);
		return;
	}
	endurance = lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_ENDURANCE);
	fill = (gfloat)endurance * CLAMP((gfloat)breath / (gfloat)max_breath, 0.0f, 1.0f);
	if (fill <= 0.0f) {
		lf_ui_frame_hide(holder);
		return;
	}
	/* the holder is the bar's full height (the live endurance), so the
	 * HUD layout keeps one place for it while the breath runs out; the
	 * layout moves the holder (DFU's x 306, y 108 - fill was for 320x200) */
	lf_ui_frame_set_size(holder, 6.0f, (gfloat)MAX(endurance, 1));
	lf_ui_frame_clear_all_points(bar);
	lf_ui_frame_set_point(bar, LF_UI_POINT_BOTTOM, holder, LF_UI_POINT_BOTTOM, 0.0f, 0.0f);
	lf_ui_frame_set_size(bar, 6.0f, fill);
	lf_ui_frame_show(holder);
	if (breath < (endurance >> 3) + 4)
		lf_ui_texture_set_color(LF_UI_TEXTURE(bar), 148.0f / 255.0f, 12.0f / 255.0f, 0.0f, 1.0f);
	else
		lf_ui_texture_set_color(LF_UI_TEXTURE(bar), 247.0f / 255.0f, 239.0f / 255.0f, 41.0f / 255.0f, 1.0f);
	lf_ui_frame_show(bar);
}

static gfloat
large_height(LfUiManager *ui);

static void
update_riding(
	LfUiWindows *w,
	LfSession   *session,
	gboolean     hidden,
	gboolean     large
){
	LfUiFrame *view;
	LfTransport *transport;
	LfTransportMode mode;
	const gchar *art;
	guint width;
	guint height;
	gint frame;
	static const gfloat bob[LF_TRANSPORT_FRAME_COUNT] = { 0.0f, 1.0f, 2.0f, 1.0f };

	view = lf_ui_win_get(w, "HudRidingView", LF_TYPE_UI_TEXTURE);
	if (view == NULL)
		return;
	transport = lf_transport_get_for_session(session);
	mode = transport != NULL ? lf_transport_get_mode(transport) : LF_TRANSPORT_MODE_FOOT;
	if (hidden || (mode != LF_TRANSPORT_MODE_HORSE && mode != LF_TRANSPORT_MODE_CART)) {
		lf_ui_frame_hide(view);
		return;
	}
	art = mode == LF_TRANSPORT_MODE_HORSE ? HORSE_ART : CART_ART;
	lf_ui_win_set_source(w, "HudRidingView", art);
	if (!lf_ui_win_image_size(w, art, &width, &height)) {
		width = (guint)RIDING_W;
		height = (guint)RIDING_H;
	}
	frame = lf_transport_get_frame(transport);
	lf_ui_frame_clear_all_points(view);
	lf_ui_frame_set_size(view, (gfloat)width * RIDING_SCALE_X, (gfloat)height);
	lf_ui_frame_set_point(view, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f,
	                      bob[CLAMP(frame, 0, LF_TRANSPORT_FRAME_COUNT - 1)] -
	                      (large ? large_height(w->ui) : 0.0f));
	lf_ui_frame_show(view);
}

static void
update_mode_icon(
	LfUiWindows *w,
	LfSession   *session,
	gboolean     hidden,
	gboolean     large
){
	g_autofree gchar *setting = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *icon;
	LfActivation *activation;

	icon = lf_ui_win_get(w, "HudModeIcon", LF_TYPE_UI_TEXTURE);
	if (icon == NULL)
		return;
	g_object_get(lf_session_get_config(session), "ui-interaction-mode-icon", &setting, NULL);
	activation = lf_session_get_activation(session);
	if (hidden || large || activation == NULL || setting == NULL ||
	    g_ascii_strcasecmp(setting, "none") == 0 || g_ascii_strcasecmp(setting, "off") == 0 ||
	    setting[0] == '\0') {
		lf_ui_frame_hide(icon);
		return;
	}
	source = mode_source(lf_activation_get_mode(activation));
	lf_ui_win_set_source(w, "HudModeIcon", source);
	lf_ui_frame_show(icon);
}

/* the small HUD's compass and vitals give way to the large HUD */
static void
small_hud_shown(
	LfUiWindows *w,
	ExtrasState *state,
	gboolean     shown
){
	if (!shown) {
		LfUiFrame *vitals;

		vitals = lf_ui_manager_get_frame(w->ui, LF_UI_HUD_VITALS_NAME);
		if (vitals != NULL && lf_ui_frame_is_shown(vitals))
			state->hid_small = TRUE;
		lf_ui_win_set_shown(w, LF_UI_HUD_VITALS_NAME, FALSE);
		lf_ui_win_set_shown(w, LF_UI_HUD_COMPASS_NAME, FALSE);
		return;
	}
	if (state->hid_small) {
		lf_ui_win_set_shown(w, LF_UI_HUD_VITALS_NAME, TRUE);
		lf_ui_win_set_shown(w, LF_UI_HUD_COMPASS_NAME, TRUE);
		state->hid_small = FALSE;
	}
}

/*
 * place_large:
 * DaggerfallHUD's large HUD placement: docked, the bar spans the bottom
 * of the canvas (ScaleToFit: scaled to the canvas width); undocked it
 * keeps ui.large-hud-undocked-scale of its own size, at the bottom
 * left, centre or right (LargeHUDUndockedAlignment).
 */
static void
place_large(
	LfUiManager *ui,
	LfUiFrame   *bar,
	LfConfig    *config
){
	LfHudAlignment alignment;
	LfUiPoint point;
	gboolean docked;
	gdouble undocked_scale;
	gfloat canvas_width;
	gfloat canvas_height;
	gfloat scale;

	docked = TRUE;
	undocked_scale = 0.75;
	alignment = LF_HUD_ALIGNMENT_CENTER;
	g_object_get(config, "ui-large-hud-docked", &docked, "ui-large-hud-undocked-scale",
	             &undocked_scale, "ui-large-hud-undocked-alignment", &alignment, NULL);
	lf_ui_manager_get_canvas_size(ui, &canvas_width, &canvas_height);
	point = LF_UI_POINT_BOTTOM;
	if (docked) {
		scale = canvas_width > 0.0f ? canvas_width / LARGE_W : 1.0f;
	} else {
		scale = (gfloat)undocked_scale;
		if (alignment == LF_HUD_ALIGNMENT_LEFT)
			point = LF_UI_POINT_BOTTOM_LEFT;
		else if (alignment == LF_HUD_ALIGNMENT_RIGHT)
			point = LF_UI_POINT_BOTTOM_RIGHT;
	}
	if (!(scale > 0.0f) || !isfinite(scale))
		scale = 1.0f;
	lf_ui_frame_set_scale(bar, scale);
	lf_ui_frame_clear_all_points(bar);
	lf_ui_frame_set_point(bar, point, NULL, point, 0.0f, 0.0f);
}

/* the large bar's height in canvas units while it shows, else 0 */
static gfloat
large_height(LfUiManager *ui)
{
	LfUiFrame *bar;

	bar = lf_ui_manager_get_frame(ui, "HudLarge");
	if (bar == NULL || !lf_ui_frame_is_shown(bar))
		return 0.0f;
	return LF_UI_HUD_LARGE_HEIGHT * lf_ui_frame_get_scale(bar);
}

static void
update_large(
	LfUiWindows *w,
	ExtrasState *state,
	LfSession   *session,
	gboolean     hidden,
	gboolean     large
){
	g_autofree gchar *mode = NULL;
	g_autofree gchar *head = NULL;
	LfUiFrame *bar;
	LfPlayer *player;
	LfActivation *activation;
	gfloat yaw;

	bar = lf_ui_manager_get_frame(w->ui, "HudLarge");
	if (bar == NULL)
		return;
	if (!large) {
		lf_ui_frame_hide(bar);
		small_hud_shown(w, state, TRUE);
		return;
	}
	small_hud_shown(w, state, FALSE);
	if (hidden) {
		lf_ui_frame_hide(bar);
		return;
	}
	place_large(w->ui, bar, lf_session_get_config(session));
	lf_ui_frame_show(bar);

	/* --- the portrait, the vitals, the mode, the heading --- */
	player = lf_session_get_player(session);
	head = head_source(session);
	if (head != NULL && g_strcmp0(head, state->head_source) != 0) {
		g_free(state->head_source);
		state->head_source = g_strdup(head);
		lf_ui_win_set_source(w, "HudLargeHead", head);
	}
	if (player != NULL) {
		LfEntity *entity;

		entity = LF_ENTITY(player);
		set_bar(w, "HudLargeHealth", 49.0f,
		        share_of(lf_entity_get_health(entity), lf_entity_get_max_health(entity)));
		set_bar(w, "HudLargeFatigue", 57.0f,
		        share_of(lf_entity_get_fatigue(entity), lf_entity_get_max_fatigue(entity)));
		set_bar(w, "HudLargeMagicka", 65.0f,
		        share_of(lf_entity_get_magicka(entity), lf_entity_get_max_magicka(entity)));
	}
	activation = lf_session_get_activation(session);
	if (activation != NULL) {
		mode = mode_source(lf_activation_get_mode(activation));
		lf_ui_win_set_source(w, "HudLargeMode", mode);
	}
	yaw = 0.0f;
	lf_session_get_player_look(session, &yaw, NULL);
	lf_ui_win_set_text(w, "HudLargeHeading", heading_name(yaw));
}

/*
 * update_faces:
 * EscortingNPCFacePanel.Update: from (8, 36) down, 40 apart (50 for
 * the 48-pixel faction faces), three at most.
 */
static void
update_faces(
	LfUiWindows *w,
	LfSession   *session,
	gboolean     hidden
){
	LfEscortFaces *faces;
	gfloat y;
	guint i;

	faces = lf_escort_faces_get_for_session(session);
	/* relative to HudEscortFaces, which the HUD layout places (DFU's
	 * (8, 36) of the 320x200 screen is its default) */
	y = 0.0f;
	for (i = 0; i < LF_ESCORT_FACES_SHOWN; i++) {
		LfUiFrame *frame;
		const gchar *source;
		guint width;
		guint height;

		frame = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "HudEscortFace%u", i);
		if (frame == NULL)
			continue;
		source = faces != NULL ? lf_escort_faces_get_source(faces, i) : NULL;
		if (hidden || source == NULL) {
			lf_ui_frame_hide(frame);
			continue;
		}
		if (g_strcmp0(lf_ui_texture_get_source(LF_UI_TEXTURE(frame)), source) != 0)
			lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
		if (!lf_ui_win_image_size(w, source, &width, &height)) {
			width = 48;
			height = 48;
		}
		lf_ui_win_place(frame, 0.0f, y, (gfloat)width, (gfloat)height);
		lf_ui_frame_show(frame);
		y += (gfloat)height > 40.0f ? 50.0f : 40.0f;
	}
}

/* the tooltip box follows the text */
static void
update_tooltip(
	LfUiWindows *w,
	ExtrasState *state,
	LfSession   *session,
	gboolean     hidden
){
	LfUiFrame *box;
	LfUiFrame *text;
	LfUiFrame *owner;
	LfUiRect rect;
	LfUiSkin *skin;
	gfloat width;
	gfloat height;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat x;
	gfloat y;

	box = lf_ui_win_get(w, "HudTooltipBack", LF_TYPE_UI_TEXTURE);
	text = lf_ui_win_get(w, "HudTooltip", LF_TYPE_UI_FONT_STRING);
	if (box == NULL || text == NULL)
		return;
	owner = state->tooltip_shown != NULL ? lf_ui_manager_get_frame(w->ui, state->tooltip_shown)
	        : NULL;
	if (hidden || owner == NULL || !lf_ui_frame_is_visible(owner) ||
	    !config_bool(session, "ui-tooltips") || !lf_ui_frame_get_rect(owner, &rect)) {
		lf_ui_frame_hide(box);
		lf_ui_frame_hide(text);
		return;
	}
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(text),
	                           (const gchar *)g_hash_table_lookup(state->tooltips,
	                                                              state->tooltip_shown));
	skin = lf_ui_manager_get_skin(w->ui);
	width = 6.0f * (gfloat)strlen(lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)));
	height = 8.0f;
	if (skin != NULL)
		lf_ui_skin_measure_text(skin, NULL, lf_ui_font_string_get_text(LF_UI_FONT_STRING(text)),
		                        &width, &height);
	canvas_w = 320.0f;
	canvas_h = 200.0f;
	lf_ui_manager_get_canvas_size(w->ui, &canvas_w, &canvas_h);
	x = CLAMP(rect.x, 0.0f, MAX(canvas_w - width - 2.0f * TOOLTIP_PAD, 0.0f));
	y = rect.y + rect.height + 1.0f;
	if (y + height + 2.0f * TOOLTIP_PAD > canvas_h)
		y = MAX(rect.y - height - 2.0f * TOOLTIP_PAD - 1.0f, 0.0f);
	lf_ui_win_place(box, x, y, width + 2.0f * TOOLTIP_PAD, height + 2.0f * TOOLTIP_PAD);
	lf_ui_win_place(text, x + TOOLTIP_PAD, y + TOOLTIP_PAD, width, height);
	lf_ui_frame_show(box);
	lf_ui_frame_show(text);
}

void
lf_ui_hud_extras_update(
	LfUiManager *ui,
	gdouble      elapsed
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	ExtrasState *state;
	gboolean windows;
	gboolean large;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	w = lf_ui_windows_state_peek(ui);
	state = extras_state(ui);
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (state == NULL || session == NULL)
		return;
	if (!(elapsed >= 0.0) || !isfinite(elapsed))
		elapsed = 0.0;
	windows = lf_ui_windows_any_open(ui);
	large = config_bool(session, "ui-large-hud");
	update_near_death(w, state, session, windows || lf_session_is_player_dead(session), elapsed);
	update_spirit(w, session);
	update_riding(w, session, windows, large);
	update_breath(w, session, windows || lf_session_is_player_dead(session));
	update_mode_icon(w, session, windows, large);
	update_large(w, state, session, windows, large);
	update_faces(w, session, windows);
	update_tooltip(w, state, session, FALSE);
}

gfloat
lf_ui_hud_extras_get_near_death_alpha(LfUiManager *ui)
{
	ExtrasState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0.0f);

	state = extras_state(ui);
	return state != NULL ? state->alpha : 0.0f;
}

/* --- the large HUD's buttons --- */

/* DFU's interaction mode cycle: steal, talk, grab, info */
static LfActivationMode
next_mode(
	LfActivationMode mode,
	gboolean         backwards
){
	static const LfActivationMode cycle[4] = {
		LF_ACTIVATION_MODE_STEAL, LF_ACTIVATION_MODE_TALK, LF_ACTIVATION_MODE_GRAB,
		LF_ACTIVATION_MODE_INFO
	};
	gint i;

	for (i = 0; i < 4; i++)
		if (cycle[i] == mode)
			break;
	if (i == 4)
		i = 2;
	return cycle[(i + (backwards ? 3 : 1)) % 4];
}

static void
large_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	gboolean right;

	right = args != NULL && lf_hook_event_get_int(args, "button", 0) == 1;
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	switch (id) {
	case LG_OPTIONS:
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_PAUSE);
		break;
	case LG_SPELLBOOK:
		lf_ui_windows_handle_action(w->ui, "spellbook");
		break;
	case LG_INVENTORY:
		lf_ui_windows_handle_action(w->ui, "inventory");
		break;
	case LG_SHEATHE:
		if (lf_session_get_melee(session) != NULL)
			lf_melee_toggle_ready(lf_session_get_melee(session));
		break;
	case LG_USE_ITEM:
		lf_ui_windows_handle_action(w->ui, "use-magic-item");
		break;
	case LG_TRANSPORT:
		(void)lf_ui_transport_window_open(w->ui, &error);
		break;
	case LG_MAP:
		lf_ui_windows_handle_action(w->ui, right ? "travel-map" : "automap");
		break;
	case LG_REST:
		lf_ui_windows_handle_action(w->ui, "rest");
		break;
	case LG_COMPASS:
		lf_ui_parity_post_status(w->ui);
		break;
	case LG_HEAD:
		lf_ui_windows_handle_action(w->ui, "character-sheet");
		break;
	case LG_MODE:
		if (lf_session_get_activation(session) != NULL) {
			LfActivation *activation;

			activation = lf_session_get_activation(session);
			lf_activation_set_mode(activation, next_mode(lf_activation_get_mode(activation), right));
		}
		break;
	default:
		break;
	}
}

/* --- tooltips --- */

static void
on_tooltip_enter(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	ExtrasState *state;

	(void)args;
	w = (LfUiWindows *)user_data;
	state = extras_state(w->ui);
	if (state == NULL)
		return;
	if (slot == LF_UI_SCRIPT_ON_ENTER) {
		g_free(state->tooltip_shown);
		state->tooltip_shown = g_strdup(lf_ui_frame_get_name(frame));
	} else if (g_strcmp0(state->tooltip_shown, lf_ui_frame_get_name(frame)) == 0) {
		g_clear_pointer(&state->tooltip_shown, g_free);
	}
}

gboolean
lf_ui_hud_extras_set_tooltip(
	LfUiManager *ui,
	const gchar *frame_name,
	const gchar *text
){
	LfUiWindows *w;
	ExtrasState *state;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(frame_name != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = extras_state(ui);
	frame = lf_ui_manager_get_frame(ui, frame_name);
	if (w == NULL || state == NULL || frame == NULL)
		return FALSE;
	if (text == NULL) {
		g_hash_table_remove(state->tooltips, frame_name);
		return TRUE;
	}
	/* a frame's own hover scripts win */
	if (!g_hash_table_contains(state->tooltips, frame_name) &&
	    (lf_ui_frame_has_script(frame, LF_UI_SCRIPT_ON_ENTER) ||
	     lf_ui_frame_has_script(frame, LF_UI_SCRIPT_ON_LEAVE)))
		return FALSE;
	if (!g_hash_table_contains(state->tooltips, frame_name)) {
		lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_ENTER, on_tooltip_enter,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
		lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_LEAVE, on_tooltip_enter,
		                       lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
	}
	g_hash_table_insert(state->tooltips, g_strdup(frame_name), g_strdup(text));
	return TRUE;
}

const gchar *
lf_ui_hud_extras_get_tooltip(LfUiManager *ui)
{
	ExtrasState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = extras_state(ui);
	if (state == NULL || state->tooltip_shown == NULL)
		return NULL;
	return (const gchar *)g_hash_table_lookup(state->tooltips, state->tooltip_shown);
}

/* --- construction --- */

static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_hud_extras_update(((LfUiWindows *)user_data)->ui,
	                        args != NULL ? lf_hook_event_get_double(args, "elapsed", 0.0) : 0.0);
}

static LfUiFrame *
texture(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *source,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static void
large_button(
	LfUiWindows  *w,
	LfUiFrame    *bar,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	const gchar  *tooltip,
	GError      **error
){
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, bar, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, large_action, id);
	g_object_set_data_full(G_OBJECT(button), "lf-tooltip", g_strdup(tooltip), g_free);
}

/* the large bar (MAIN00I0.IMG) and its parts */
static void
build_large(
	LfUiWindows  *w,
	LfUiFrame    *root,
	GError      **error
){
	static const struct {
		const gchar *name;
		gfloat       x;
		gfloat       y;
		gfloat       w;
		gfloat       h;
		gint         id;
		const gchar *tooltip;
	} buttons[] = {
		{ "HudLargeOptions", 71.0f, 0.0f, 12.0f, 46.0f, LG_OPTIONS, LF_N("Options") },
		{ "HudLargeSpellbook", 84.0f, 0.0f, 47.0f, 23.0f, LG_SPELLBOOK, LF_N("Spellbook") },
		{ "HudLargeModeButton", 131.0f, 0.0f, 47.0f, 23.0f, LG_MODE, LF_N("Interaction mode") },
		{ "HudLargeInventory", 178.0f, 0.0f, 47.0f, 23.0f, LG_INVENTORY, LF_N("Inventory") },
		{ "HudLargeSheathe", 225.0f, 0.0f, 47.0f, 23.0f, LG_SHEATHE, LF_N("Ready or sheathe weapon") },
		{ "HudLargeUseMagicItem", 84.0f, 23.0f, 47.0f, 23.0f, LG_USE_ITEM, LF_N("Use magic item") },
		{ "HudLargeTransport", 131.0f, 23.0f, 47.0f, 23.0f, LG_TRANSPORT, LF_N("Transport") },
		{ "HudLargeMap", 178.0f, 23.0f, 47.0f, 23.0f, LG_MAP, LF_N("Map (right click: travel map)") },
		{ "HudLargeRest", 225.0f, 23.0f, 47.0f, 23.0f, LG_REST, LF_N("Rest") },
		{ "HudLargeCompass", 275.0f, 2.0f, 43.0f, 42.0f, LG_COMPASS, LF_N("Status") },
		{ "HudLargeHeadButton", 7.0f, 8.0f, 33.0f, 30.0f, LG_HEAD, LF_N("Character sheet") }
	};
	LfUiFrame *bar;
	LfUiFrame *part;
	guint i;

	bar = texture(w, root, "HudLarge", LARGE_ART, error);
	if (bar == NULL)
		return;
	lf_ui_frame_set_size(bar, LARGE_W, LF_UI_HUD_LARGE_HEIGHT);
	lf_ui_frame_set_point(bar, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, 0.0f);
	lf_ui_frame_set_mouse_enabled(bar, TRUE);
	lf_ui_frame_hide(bar);

	part = texture(w, bar, "HudLargeColor", LARGE_COLOR_ART, error);
	lf_ui_win_place(part, 5.0f, 5.0f, 66.0f, 36.0f);
	part = texture(w, bar, "HudLargeHead", NULL, error);
	lf_ui_win_place(part, 7.0f, 8.0f, 33.0f, 30.0f);
	if (part != NULL)
		lf_ui_frame_set_level(part, lf_ui_frame_get_level(bar) + 2);
	/* HUDVitals' colours: health green, fatigue red, magicka blue */
	part = texture(w, bar, "HudLargeHealth", NULL, error);
	if (part != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.0f, 0.6f, 0.0f, 1.0f);
	part = texture(w, bar, "HudLargeFatigue", NULL, error);
	if (part != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.75f, 0.0f, 0.0f, 1.0f);
	part = texture(w, bar, "HudLargeMagicka", NULL, error);
	if (part != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.1f, 0.2f, 0.85f, 1.0f);
	part = texture(w, bar, "HudLargeMode", NULL, error);
	lf_ui_win_place(part, 131.0f, 0.0f, 47.0f, 23.0f);
	part = lf_ui_win_make(w, "FontString", "HudLargeHeading", bar, error);
	if (part != NULL) {
		lf_ui_win_place(part, 275.0f, 19.0f, 43.0f, 8.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(part), LF_UI_JUSTIFY_CENTER);
	}
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		large_button(w, bar, buttons[i].name, buttons[i].x, buttons[i].y, buttons[i].w,
		             buttons[i].h, buttons[i].id, buttons[i].tooltip, error);
}

LfUiFrame *
lf_ui_hud_extras_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *part;
	LfUiFrame *holder;
	ExtrasState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_HUD_EXTRAS_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_HUD_EXTRAS_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(ExtrasState, 1);
	state->last_health = -1.0f;
	state->tooltips = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_object_set_data_full(G_OBJECT(ui), EXTRAS_STATE_KEY, state, extras_state_free);

	root = lf_ui_win_make(w, "Frame", LF_UI_HUD_EXTRAS_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
		lf_ui_frame_set_mouse_enabled(root, FALSE);
	}

	/* the veil under everything else of the HUD */
	part = texture(w, root, "HudNearDeath", NULL, &local);
	if (part != NULL) {
		lf_ui_frame_set_all_points(part, NULL);
		lf_ui_frame_hide(part);
	}
	/* M21 (U21.6): the ghost's banner under the veil, in a holder as wide
	 * as its line that the HUD layout stacks with the bottom pieces */
	holder = lf_ui_win_make(w, "Frame", "HudSpirit", root, &local);
	if (holder != NULL) {
		lf_ui_frame_set_size(holder, 200.0f, 12.0f);
		lf_ui_frame_set_point(holder, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, -38.0f);
		lf_ui_frame_hide(holder);
	}
	part = texture(w, holder, "HudSpiritBack", NULL, &local);
	if (part != NULL) {
		lf_ui_frame_set_all_points(part, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.05f, 0.05f, 0.1f, 0.7f);
	}
	part = lf_ui_win_make(w, "FontString", "HudSpiritText", holder, &local);
	if (part != NULL) {
		lf_ui_frame_set_point(part, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part), 0.7f, 0.85f, 1.0f, 1.0f);
	}
	part = lf_ui_win_make(w, "Button", "HudSpiritButton", holder, &local);
	if (part != NULL) {
		lf_ui_frame_set_all_points(part, NULL);
		lf_ui_win_on_click(part, w, spirit_action, 0);
	}
	part = texture(w, root, "HudRidingView", HORSE_ART, &local);
	if (part != NULL) {
		lf_ui_frame_set_size(part, RIDING_W * RIDING_SCALE_X, RIDING_H);
		lf_ui_frame_set_point(part, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, 0.0f);
		lf_ui_frame_hide(part);
	}
	/* the breath bar in a dim holder of its full height (the layout's piece) */
	holder = texture(w, root, "HudBreath", NULL, &local);
	if (holder != NULL) {
		lf_ui_frame_set_size(holder, 6.0f, 40.0f);
		lf_ui_frame_set_point(holder, LF_UI_POINT_RIGHT, NULL, LF_UI_POINT_RIGHT, -8.0f, 0.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(holder), 0.0f, 0.0f, 0.0f, 0.35f);
		lf_ui_frame_hide(holder);
	}
	part = texture(w, holder, "HudBreathBar", NULL, &local);
	if (part != NULL)
		lf_ui_frame_set_size(part, 6.0f, 1.0f);
	part = texture(w, root, "HudModeIcon", NULL, &local);
	if (part != NULL) {
		lf_ui_frame_set_size(part, ICON_W, ICON_H);
		lf_ui_frame_set_point(part, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, ICON_X,
		                      -ICON_BOTTOM);
		lf_ui_frame_hide(part);
	}
	if (root != NULL && local == NULL)
		build_large(w, root, &local);
	{
		guint i;

		/* the faces' column, which the HUD layout places */
		holder = local == NULL ? lf_ui_win_make(w, "Frame", "HudEscortFaces", root, &local) : NULL;
		if (holder != NULL) {
			lf_ui_frame_set_size(holder, 1.0f, 1.0f);
			lf_ui_frame_set_point(holder, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 8.0f, 36.0f);
		}
		for (i = 0; i < LF_ESCORT_FACES_SHOWN && local == NULL; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("HudEscortFace%u", i);
			part = texture(w, holder, name, NULL, &local);
			if (part != NULL) {
				lf_ui_win_place(part, 0.0f, 40.0f * (gfloat)i, 48.0f, 48.0f);
				lf_ui_frame_hide(part);
			}
		}
	}

	/* the tooltip above everything */
	part = texture(w, root, "HudTooltipBack", NULL, &local);
	if (part != NULL) {
		lf_ui_frame_set_strata(part, LF_UI_STRATA_TOOLTIP);
		/* ToolTip's default colours: 404040D2 */
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.25f, 0.25f, 0.25f, 0.82f);
		lf_ui_frame_hide(part);
	}
	part = lf_ui_win_make(w, "FontString", "HudTooltip", root, &local);
	if (part != NULL) {
		lf_ui_frame_set_strata(part, LF_UI_STRATA_TOOLTIP);
		lf_ui_frame_set_level(part, 5);
		/* E6E6C8FF */
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part), 0.9f, 0.9f, 0.78f, 1.0f);
		lf_ui_frame_hide(part);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_HUD_EXTRAS_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), EXTRAS_STATE_KEY, NULL);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* the large HUD's buttons carry their tooltips */
	{
		static const gchar *const named[] = {
			"HudLargeOptions", "HudLargeSpellbook", "HudLargeModeButton", "HudLargeInventory",
			"HudLargeSheathe", "HudLargeUseMagicItem", "HudLargeTransport", "HudLargeMap",
			"HudLargeRest", "HudLargeCompass", "HudLargeHeadButton"
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS(named); i++) {
			LfUiFrame *button;

			button = lf_ui_manager_get_frame(ui, named[i]);
			if (button != NULL)
				lf_ui_hud_extras_set_tooltip(ui, named[i],
				                             (const gchar *)g_object_get_data(G_OBJECT(button),
				                                                              "lf-tooltip"));
		}
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_hud_extras_update(ui, 0.0);
	return root;
}

gfloat
lf_ui_hud_extras_get_weapon_offset(LfUiManager *ui)
{
	LfConfig *config;
	gboolean docked;
	gboolean offset;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0.0f);

	/* FPSWeapon: above a docked large HUD always, an undocked one when asked */
	config = lf_ui_manager_get_config(ui);
	docked = TRUE;
	offset = FALSE;
	if (config != NULL)
		g_object_get(config, "ui-large-hud-docked", &docked, "ui-large-hud-undocked-offset-weapon",
		             &offset, NULL);
	if (!docked && !offset)
		return 0.0f;
	return large_height(ui) * lf_ui_manager_get_canvas_scale(ui);
}
