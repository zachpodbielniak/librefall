/*
 * lf-ui-hud.c - the classic HUD frame tree
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Builds HudFrame with the compass, the vitals bars, the message queue
 * and the crosshair out of ordinary frames, so addons can hide, move or
 * replace any part by name.  The parts update in OnUpdate scripts that
 * share one reference-counted state.
 *
 * The compass strip scrolling (258-pixel unwrapped strip, 64-pixel
 * window, 2-pixel box outline), the vitals bar layout (4x32 bars two
 * widths apart, 10-pixel margin) and the message queue timing
 * (PopupText: rows, pop delay, rubber-band speed-up) and, since M5, the
 * compass markers of the detect spells (DrawTrackedObjects, DrawMarker)
 * are ported from
 * Daggerfall Unity's HUDCompass, HUDVitals and PopupText (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity).
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <math.h>
#include <string.h>

/* HUDCompass */
#define HUD_COMPASS_FILE        "COMPASS.IMG"
#define HUD_COMPASS_BOX_FILE    "COMPBOX.IMG"
#define HUD_COMPASS_OUTLINE     (2)     /* box outline, pixels */
#define HUD_COMPASS_INTERIOR    (64)    /* strip window, pixels */
#define HUD_COMPASS_UNWRAPPED   (258)   /* non-wrapped part of the strip */
#define HUD_COMPASS_STRIP_W     (322)   /* ARENA2 sizes, used until the */
#define HUD_COMPASS_STRIP_H     (14)    /* skin reports the real ones   */
#define HUD_COMPASS_BOX_W       (69)
#define HUD_COMPASS_BOX_H       (17)
#define HUD_MARKER_POOL         (16)    /* detect markers over the compass */
#define HUD_MARKER_SIZE         (3.0f)  /* DFU ships its own tracking icon */

/* HUDVitals */
#define HUD_VITALS_BAR_W        (4)
#define HUD_VITALS_BAR_H        (32)
#define HUD_VITALS_MARGIN       (10)

/* PopupText */
#define HUD_MESSAGE_TOP         (4.0f)
#define HUD_MESSAGE_SPACING     (1.0f)
#define HUD_MESSAGE_RUBBERBAND  (0.8)
#define HUD_MESSAGE_LINE_H      (7.0f)  /* FONT0003 until measured */
#define HUD_MESSAGE_MARGIN      (8.0f)  /* canvas units kept clear at each side of a row */
#define HUD_MESSAGE_WIDTH       (0.7f)  /* the most of the canvas width a row takes (the banner) */

/* crosshair (drawn with fills; Daggerfall Unity ships its own image) */
#define HUD_CROSSHAIR_SIZE      (9.0f)

#define HUD_STATE_KEY "lf-ui-hud-state"

static const gchar *const vitals_files[3] = { "MAIN03I0.IMG", "MAIN04I0.IMG", "MAIN05I0.IMG" };
static const gchar *const vitals_names[3] = { "HudHealthBar", "HudFatigueBar", "HudMagickaBar" };

/* the state the HUD's scripts share */
typedef struct {
	gint         ref_count;
	LfUiManager *ui;          /* borrowed: scripts never outlive the manager */
	GWeakRef     session;
	gulong       message_id;  /* LfSession::message handler */
	GQueue       messages;    /* gchar * */
	gdouble      timer;
	gdouble      next_pop_delay;
	gfloat       vitals[3];
	gboolean     sizes_known;
	guint        strip_w;
	guint        strip_h;
	guint        bar_h;
	LfTextRsc   *text;        /* owned, lazily loaded */
} LfUiHud;

static LfUiHud *
hud_ref(LfUiHud *hud)
{
	hud->ref_count++;
	return hud;
}

static void
hud_unref(gpointer data)
{
	LfUiHud *hud;
	g_autoptr(LfSession) session = NULL;

	hud = (LfUiHud *)data;
	if (--hud->ref_count > 0)
		return;
	session = (LfSession *)g_weak_ref_get(&hud->session);
	/* the handler is gone already when the manager went first */
	if (session != NULL && hud->message_id != 0 &&
	    g_signal_handler_is_connected(session, hud->message_id))
		g_signal_handler_disconnect(session, hud->message_id);
	g_weak_ref_clear(&hud->session);
	g_queue_clear_full(&hud->messages, g_free);
	g_clear_object(&hud->text);
	g_free(hud);
}

/* the HUD state of a manager, or NULL */
static LfUiHud *
find_hud(LfUiManager *ui)
{
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME);
	if (frame == NULL)
		return NULL;
	return (LfUiHud *)g_object_get_data(G_OBJECT(frame), HUD_STATE_KEY);
}

/* a named frame of the HUD if it still is of @type */
static LfUiFrame *
hud_frame(
	LfUiHud     *hud,
	const gchar *name,
	GType        type
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(hud->ui, name);
	if (frame == NULL || !G_TYPE_CHECK_INSTANCE_TYPE(frame, type))
		return NULL;
	return frame;
}

/*
 * learn_sizes:
 * Asks a loaded classic skin for the real compass strip and vitals bar
 * sizes once; until then (or with another skin) the ARENA2 sizes are
 * used.
 */
static void
learn_sizes(LfUiHud *hud)
{
	LfUiSkin *skin;
	guint w;
	guint h;

	if (hud->sizes_known)
		return;
	skin = lf_ui_manager_get_skin(hud->ui);
	if (skin == NULL || !LF_IS_UI_SKIN_CLASSIC(skin))
		return;
	if (!lf_ui_skin_classic_get_image_size(LF_UI_SKIN_CLASSIC(skin),
	                                       "classic:" HUD_COMPASS_FILE, &w, &h, NULL))
		return;
	if (w >= HUD_COMPASS_UNWRAPPED + HUD_COMPASS_INTERIOR && h > 0) {
		hud->strip_w = w;
		hud->strip_h = h;
	}
	if (lf_ui_skin_classic_get_image_size(LF_UI_SKIN_CLASSIC(skin),
	                                      "classic:MAIN03I0.IMG", &w, &h, NULL) && h > 0)
		hud->bar_h = h;
	hud->sizes_known = TRUE;
}

/* --- compass --- */

gfloat
lf_ui_hud_heading_from_yaw(gfloat yaw)
{
	gfloat heading;

	heading = fmodf(180.0f - yaw, 360.0f);
	if (heading < 0.0f)
		heading += 360.0f;
	if (heading >= 360.0f)
		heading = 0.0f;
	return heading;
}

/*
 * lf_ui_hud_marker_lerp:
 * HUDCompass.DrawMarker: where over the compass box (0 left .. 1 right)
 * a target at @bearing_yaw is drawn for a player looking along @yaw
 * (engine yaws: 0 = +Z, 90 = +X, increasing to the left).  Straight
 * ahead is the middle; a quarter turn to either side reaches the edge,
 * and anything further stays on that edge (Mathf.Lerp clamps).
 */
gfloat
lf_ui_hud_marker_lerp(
	gfloat yaw,
	gfloat bearing_yaw
){
	gfloat right;

	/* compass headings grow to the right: heading = 180 - yaw */
	right = fmodf(yaw - bearing_yaw, 360.0f);
	if (right > 180.0f)
		right -= 360.0f;
	else if (right < -180.0f)
		right += 360.0f;
	return CLAMP(0.5f + right / 180.0f, 0.0f, 1.0f);
}

/*
 * markers_refresh:
 * HUDCompass.DrawTrackedObjects: one marker over the box per object the
 * player's running detect effects found (lf_effects_get_detected_*);
 * the pool's other markers hide.
 */
static void
markers_refresh(
	LfUiHud   *hud,
	LfSession *session,
	gfloat     yaw
){
	static const gchar *const keys[] = { LF_N("Detect-Enemy"), LF_N("Detect-Magic"), LF_N("Detect-Treasure") };
	LfEffectManager *effects;
	LfPlayer *player;
	gfloat feet[3];
	guint used;
	guint k;

	used = 0;
	player = session != NULL ? lf_session_get_player(session) : NULL;
	effects = player != NULL ? lf_entity_get_effects(LF_ENTITY(player)) : NULL;
	if (effects != NULL)
		lf_session_get_player_position(session, feet);
	for (k = 0; effects != NULL && k < G_N_ELEMENTS(keys); k++) {
		guint count;
		guint i;

		count = lf_effects_get_detected_count(effects, keys[k]);
		for (i = 0; i < count && used < HUD_MARKER_POOL; i++) {
			g_autofree gchar *name = NULL;
			LfUiFrame *marker;
			gfloat position[3];
			gfloat bearing;
			gfloat lerp;

			if (!lf_effects_get_detected_position(effects, keys[k], i, position))
				continue;
			bearing = atan2f(position[0] - feet[0], position[2] - feet[2]) * 180.0f /
			          (gfloat)G_PI;
			lerp = lf_ui_hud_marker_lerp(yaw, bearing);
			name = g_strdup_printf("HudCompassMarker%u", used);
			marker = hud_frame(hud, name, LF_TYPE_UI_TEXTURE);
			used++;
			if (marker == NULL)
				continue;
			lf_ui_frame_set_point(marker, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
			                      lerp * ((gfloat)HUD_COMPASS_BOX_W - HUD_MARKER_SIZE), 0.0f);
			lf_ui_frame_show(marker);
		}
	}
	for (; used < HUD_MARKER_POOL; used++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *marker;

		name = g_strdup_printf("HudCompassMarker%u", used);
		marker = hud_frame(hud, name, LF_TYPE_UI_TEXTURE);
		if (marker != NULL && lf_ui_frame_is_shown(marker))
			lf_ui_frame_hide(marker);
	}
}

/* HUDCompass.DrawCompass: scroll the strip window by the heading */
static void
compass_refresh(LfUiHud *hud)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *strip;
	gfloat yaw;
	gint scroll;

	strip = hud_frame(hud, "HudCompassStrip", LF_TYPE_UI_TEXTURE);
	if (strip == NULL)
		return;
	learn_sizes(hud);

	yaw = 0.0f;
	session = (LfSession *)g_weak_ref_get(&hud->session);
	if (session != NULL)
		lf_session_get_player_look(session, &yaw, NULL);
	scroll = (gint)((gfloat)HUD_COMPASS_UNWRAPPED * lf_ui_hud_heading_from_yaw(yaw) / 360.0f);
	scroll = CLAMP(scroll, 0, (gint)hud->strip_w - HUD_COMPASS_INTERIOR);

	source = g_strdup_printf("classic:%s#%d,0,%d,%u", HUD_COMPASS_FILE, scroll,
	                         HUD_COMPASS_INTERIOR, hud->strip_h);
	lf_ui_texture_set_source(LF_UI_TEXTURE(strip), source);
	lf_ui_frame_set_size(strip, (gfloat)(HUD_COMPASS_BOX_W - 2 * HUD_COMPASS_OUTLINE),
	                     (gfloat)hud->strip_h);
	markers_refresh(hud, session, yaw);
}

static void
compass_on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	compass_refresh((LfUiHud *)user_data);
}

/* --- vitals --- */

/* HUDVitals: bars grow from the bottom, showing the bottom of the art */
static void
vitals_on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiHud *hud;
	guint i;

	(void)frame;
	(void)slot;
	(void)args;
	hud = (LfUiHud *)user_data;
	learn_sizes(hud);
	for (i = 0; i < 3; i++) {
		g_autofree gchar *source = NULL;
		LfUiFrame *bar;
		gint height;

		bar = hud_frame(hud, vitals_names[i], LF_TYPE_UI_TEXTURE);
		if (bar == NULL)
			continue;
		height = (gint)floorf((gfloat)hud->bar_h * hud->vitals[i] + 0.5f);
		if (height <= 0) {
			lf_ui_frame_hide(bar);
			continue;
		}
		source = g_strdup_printf("classic:%s#0,%d,%d,%d", vitals_files[i],
		                         (gint)hud->bar_h - height, HUD_VITALS_BAR_W, height);
		lf_ui_texture_set_source(LF_UI_TEXTURE(bar), source);
		lf_ui_frame_set_size(bar, (gfloat)HUD_VITALS_BAR_W, (gfloat)height);
		lf_ui_frame_show(bar);
	}
}

/* --- messages --- */

/* the row height of the default font (FONT0003: 7) */
static gfloat
message_line_height(LfUiHud *hud)
{
	LfUiSkin *skin;
	gfloat height;

	skin = lf_ui_manager_get_skin(hud->ui);
	if (skin != NULL && lf_ui_skin_measure_text(skin, NULL, "A", NULL, &height) && height > 0.0f)
		return height;
	return HUD_MESSAGE_LINE_H;
}

/*
 * message_fits:
 * Whether @text drawn in the HUD's text size fits in @room canvas units
 * (TRUE when nothing can measure it: no skin, a headless run).
 */
static gboolean
message_fits(
	LfUiSkin    *skin,
	const gchar *text,
	gdouble      text_scale,
	gfloat       room
){
	gfloat width;
	gboolean measured;

	lf_ui_skin_set_text_scale(skin, (gfloat)text_scale);
	measured = lf_ui_skin_measure_text(skin, NULL, text, &width, NULL);
	lf_ui_skin_set_text_scale(skin, 1.0f);
	return !measured || width <= room;
}

/*
 * message_wrap:
 * A message too wide for the banner (HUD_MESSAGE_WIDTH of the canvas, and
 * HUD_MESSAGE_MARGIN clear of each edge, in the HUD's text size) is
 * broken between words into rows that fit, so no row runs past the
 * screen's edge or into the pieces beside the banner; a single word wider than the room keeps a row of its own
 * (the row is clipped by the layout's band).  The text is translated
 * first, as the row would draw it.  Returns the rows (transfer full).
 */
static GPtrArray *
message_wrap(
	LfUiHud     *hud,
	const gchar *text
){
	g_auto(GStrv) words = NULL;
	g_autoptr(GString) row = NULL;
	GPtrArray *rows;
	LfUiSkin *skin;
	const gchar *translated;
	gdouble text_scale;
	gfloat width;
	gfloat height;
	guint i;

	rows = g_ptr_array_new_with_free_func(g_free);
	skin = lf_ui_manager_get_skin(hud->ui);
	translated = lf_l10n_translate(lf_l10n_get_default(), text);
	text_scale = 1.0;
	if (lf_ui_manager_get_config(hud->ui) != NULL)
		g_object_get(lf_ui_manager_get_config(hud->ui), "ui-hud-text-scale", &text_scale, NULL);
	width = 0.0f;
	height = 0.0f;
	lf_ui_manager_get_canvas_size(hud->ui, &width, &height);
	width = MIN(width - 2.0f * HUD_MESSAGE_MARGIN, width * HUD_MESSAGE_WIDTH);
	if (skin == NULL || width <= 0.0f || message_fits(skin, translated, text_scale, width)) {
		g_ptr_array_add(rows, g_strdup(text));
		return rows;
	}
	words = g_strsplit(translated, " ", -1);
	row = g_string_new(NULL);
	for (i = 0; words[i] != NULL; i++) {
		g_autofree gchar *longer = NULL;

		if (*words[i] == '\0')
			continue;
		if (row->len == 0) {
			g_string_assign(row, words[i]);
			continue;
		}
		longer = g_strdup_printf("%s %s", row->str, words[i]);
		if (message_fits(skin, longer, text_scale, width)) {
			g_string_assign(row, longer);
			continue;
		}
		g_ptr_array_add(rows, g_strdup(row->str));
		g_string_assign(row, words[i]);
	}
	if (row->len > 0)
		g_ptr_array_add(rows, g_strdup(row->str));
	if (rows->len == 0)
		g_ptr_array_add(rows, g_strdup(text));
	return rows;
}

/* PopupText.AddText */
static void
messages_push(
	LfUiHud     *hud,
	const gchar *text,
	gdouble      delay
){
	if (g_queue_is_empty(&hud->messages))
		hud->timer = delay;
	else if (hud->timer >= 0.0)
		hud->timer = MAX(hud->timer, delay);
	else
		hud->next_pop_delay = MAX(hud->next_pop_delay, delay);
	g_queue_push_tail(&hud->messages, g_strdup(text));
}

/*
 * messages_on_update:
 * PopupText.Update and Draw: the oldest message counts down; past zero
 * the rows scroll up over the pop delay and it leaves; more rows than
 * fit speed the countdown up.  Rows are the HudMessageRowN font
 * strings, positioned under the top of HudMessages.
 */
static void
messages_on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiHud *hud;
	gdouble delta;
	gdouble text_scale;
	gfloat line;
	gfloat y;
	guint count;
	guint shown;
	guint i;
	GList *link;

	(void)slot;
	hud = (LfUiHud *)user_data;
	delta = args != NULL ? lf_hook_event_get_double(args, "delta", 0.0) : 0.0;

	/* the countdown */
	count = g_queue_get_length(&hud->messages);
	if (count > 0) {
		gint late;

		late = (gint)count - LF_UI_HUD_MESSAGE_ROWS;
		if (late > 0)
			hud->timer -= delta * (1.0 + HUD_MESSAGE_RUBBERBAND * (gdouble)late);
		else
			hud->timer -= delta;
		while (hud->timer < -LF_UI_HUD_MESSAGE_POP_SECONDS && !g_queue_is_empty(&hud->messages)) {
			hud->timer += hud->next_pop_delay;
			g_free(g_queue_pop_head(&hud->messages));
			hud->next_pop_delay = LF_UI_HUD_MESSAGE_POP_SECONDS;
		}
	}

	/* the rows (M8, U8.4: in the HUD's own text size) */
	text_scale = 1.0;
	if (lf_ui_manager_get_config(hud->ui) != NULL)
		g_object_get(lf_ui_manager_get_config(hud->ui), "ui-hud-text-scale", &text_scale, NULL);
	line = message_line_height(hud) * (gfloat)text_scale + HUD_MESSAGE_SPACING;
	count = g_queue_get_length(&hud->messages);
	y = HUD_MESSAGE_TOP;
	if (count > 0 && hud->timer < 0.0)
		y += line * (gfloat)(hud->timer / LF_UI_HUD_MESSAGE_POP_SECONDS);
	shown = MIN(count, (guint)LF_UI_HUD_MESSAGE_ROWS + 1);
	link = hud->messages.head;
	for (i = 0; i < (guint)LF_UI_HUD_MESSAGE_ROWS + 1; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *row;

		name = g_strdup_printf("HudMessageRow%u", i + 1);
		row = hud_frame(hud, name, LF_TYPE_UI_FONT_STRING);
		if (row == NULL) {
			if (link != NULL)
				link = link->next;
			continue;
		}
		if (i >= shown || link == NULL) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(row), NULL);
			lf_ui_frame_hide(row);
			continue;
		}
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(row), (const gchar *)link->data);
		lf_ui_font_string_set_text_scale(LF_UI_FONT_STRING(row), (gfloat)text_scale);
		lf_ui_frame_set_point(row, LF_UI_POINT_TOP, frame, LF_UI_POINT_TOP,
		                      0.0f, y + line * (gfloat)i);
		lf_ui_frame_show(row);
		link = link->next;
	}
}

/* --- HudFrame events --- */

/* PLAYER_ENTERING_WORLD and SPACE_CHANGED: the heading may have jumped */
static void
hud_on_event(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	compass_refresh((LfUiHud *)user_data);
}

/* --- crosshair --- */

static void
apply_crosshair(
	LfUiFrame *crosshair,
	LfConfig  *config
){
	LfUiManager *ui;
	LfUiFrame *bar;
	gboolean enabled;
	gboolean high;
	gfloat size;
	gfloat thick;
	gfloat alpha;

	enabled = TRUE;
	g_object_get(config, "ui-crosshair", &enabled, NULL);
	if (enabled)
		lf_ui_frame_show(crosshair);
	else
		lf_ui_frame_hide(crosshair);

	/* M14 (U14.8): a larger, thicker, opaque crosshair under high contrast */
	ui = lf_ui_frame_get_manager(crosshair);
	if (ui == NULL)
		return;
	high = lf_a11y_get_high_contrast(config);
	size = high ? LF_A11Y_CROSSHAIR_SIZE : HUD_CROSSHAIR_SIZE;
	thick = high ? 2.0f : 1.0f;
	alpha = high ? 1.0f : 0.75f;
	lf_ui_frame_set_size(crosshair, size, size);
	bar = lf_ui_manager_get_frame(ui, "HudCrosshairHorizontal");
	if (bar != NULL) {
		lf_ui_texture_set_color(LF_UI_TEXTURE(bar), 1.0f, 1.0f, 1.0f, alpha);
		lf_ui_frame_set_point(bar, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f,
		                      (size - thick) * 0.5f);
		lf_ui_frame_set_size(bar, size, thick);
	}
	bar = lf_ui_manager_get_frame(ui, "HudCrosshairVertical");
	if (bar != NULL) {
		lf_ui_texture_set_color(LF_UI_TEXTURE(bar), 1.0f, 1.0f, 1.0f, alpha);
		lf_ui_frame_set_point(bar, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      (size - thick) * 0.5f, 0.0f);
		lf_ui_frame_set_size(bar, thick, size);
	}
}

static void
on_crosshair_config(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfUiFrame *crosshair;

	(void)pspec;
	crosshair = LF_UI_FRAME(user_data);
	if (lf_ui_frame_get_manager(crosshair) != NULL)
		apply_crosshair(crosshair, LF_CONFIG(config));
}

/* --- construction --- */

static void
on_session_message(
	LfSession   *session,
	const gchar *text,
	gpointer     user_data
){
	lf_ui_hud_add_message_for(LF_UI_MANAGER(user_data), text, lf_session_get_message_seconds(session));
}

/* creates one HUD frame; the first failure is kept in @error */
static LfUiFrame *
make(
	LfUiManager  *ui,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
){
	if (error != NULL && *error != NULL)
		return NULL;
	return lf_ui_manager_create_frame(ui, type, name, parent, NULL, error);
}

/* a solid-colour crosshair bar */
static void
crosshair_bar(
	LfUiManager  *ui,
	LfUiFrame    *crosshair,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *bar;

	bar = make(ui, LF_N("Texture"), name, crosshair, error);
	if (bar == NULL)
		return;
	lf_ui_texture_set_color(LF_UI_TEXTURE(bar), 1.0f, 1.0f, 1.0f, 0.75f);
	lf_ui_frame_set_point(bar, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	lf_ui_frame_set_size(bar, width, height);
}

/*
 * build_hud:
 * The frame tree.  Strata LOW keeps every window (MEDIUM and above)
 * over the HUD; children are created in draw order (strip under box).
 */
static gboolean
build_hud(
	LfUiManager  *ui,
	LfUiHud      *hud,
	GError      **error
){
	LfConfig *config;
	LfUiFrame *root;
	LfUiFrame *compass;
	LfUiFrame *vitals;
	LfUiFrame *messages;
	LfUiFrame *crosshair;
	LfUiFrame *child;
	guint i;

	/* HudFrame covers the canvas and never takes input */
	root = make(ui, LF_N("Frame"), LF_UI_HUD_NAME, NULL, error);
	if (root == NULL)
		return FALSE;
	lf_ui_frame_set_all_points(root, NULL);
	lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
	g_object_set_data_full(G_OBJECT(root), HUD_STATE_KEY, hud_ref(hud), hud_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_EVENT, hud_on_event, hud_ref(hud), hud_unref);
	lf_ui_frame_register_event(root, "PLAYER_ENTERING_WORLD");
	lf_ui_frame_register_event(root, "SPACE_CHANGED");

	/* compass: bottom-right; strip window under the box */
	compass = make(ui, LF_N("Frame"), LF_UI_HUD_COMPASS_NAME, root, error);
	if (compass == NULL)
		return FALSE;
	lf_ui_frame_set_size(compass, (gfloat)HUD_COMPASS_BOX_W, (gfloat)HUD_COMPASS_BOX_H);
	lf_ui_frame_set_point(compass, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT,
	                      0.0f, 0.0f);
	lf_ui_frame_set_script(compass, LF_UI_SCRIPT_ON_UPDATE, compass_on_update,
	                       hud_ref(hud), hud_unref);
	child = make(ui, LF_N("Texture"), "HudCompassStrip", compass, error);
	if (child == NULL)
		return FALSE;
	lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
	                      (gfloat)HUD_COMPASS_OUTLINE, (gfloat)HUD_COMPASS_OUTLINE);
	child = make(ui, LF_N("Texture"), "HudCompassBox", compass, error);
	if (child == NULL)
		return FALSE;
	lf_ui_frame_set_all_points(child, NULL);
	lf_ui_texture_set_source(LF_UI_TEXTURE(child), "classic:" HUD_COMPASS_BOX_FILE);
	/* M5: the detect spells' markers, sitting on the box's top edge */
	for (i = 0; i < HUD_MARKER_POOL; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("HudCompassMarker%u", i);
		child = make(ui, LF_N("Texture"), name, compass, error);
		if (child == NULL)
			return FALSE;
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 1.0f, 0.85f, 0.2f, 0.9f);
		lf_ui_frame_set_size(child, HUD_MARKER_SIZE, HUD_MARKER_SIZE);
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      0.0f, 0.0f);
		lf_ui_frame_hide(child);
	}

	/* vitals: bottom-left, three bars two bar widths apart */
	vitals = make(ui, LF_N("Frame"), LF_UI_HUD_VITALS_NAME, root, error);
	if (vitals == NULL)
		return FALSE;
	lf_ui_frame_set_size(vitals, (gfloat)(HUD_VITALS_BAR_W * 5), (gfloat)HUD_VITALS_BAR_H);
	lf_ui_frame_set_point(vitals, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT,
	                      (gfloat)HUD_VITALS_MARGIN, -(gfloat)HUD_VITALS_MARGIN);
	lf_ui_frame_set_script(vitals, LF_UI_SCRIPT_ON_UPDATE, vitals_on_update,
	                       hud_ref(hud), hud_unref);
	for (i = 0; i < 3; i++) {
		child = make(ui, LF_N("Texture"), vitals_names[i], vitals, error);
		if (child == NULL)
			return FALSE;
		lf_ui_frame_set_point(child, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT,
		                      (gfloat)(HUD_VITALS_BAR_W * 2 * (gint)i), 0.0f);
		lf_ui_frame_set_size(child, (gfloat)HUD_VITALS_BAR_W, (gfloat)HUD_VITALS_BAR_H);
	}

	/* messages: across the top, rows centred */
	messages = make(ui, LF_N("Frame"), LF_UI_HUD_MESSAGES_NAME, root, error);
	if (messages == NULL)
		return FALSE;
	lf_ui_frame_set_point(messages, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	lf_ui_frame_set_point(messages, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0.0f, 0.0f);
	lf_ui_frame_set_size(messages, 0.0f,
		HUD_MESSAGE_TOP + (HUD_MESSAGE_LINE_H + HUD_MESSAGE_SPACING) *
		(gfloat)(LF_UI_HUD_MESSAGE_ROWS + 1));
	lf_ui_frame_set_script(messages, LF_UI_SCRIPT_ON_UPDATE, messages_on_update,
	                       hud_ref(hud), hud_unref);
	for (i = 0; i < (guint)LF_UI_HUD_MESSAGE_ROWS + 1; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("HudMessageRow%u", i + 1);
		child = make(ui, "FontString", name, messages, error);
		if (child == NULL)
			return FALSE;
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f,
		                      HUD_MESSAGE_TOP);
		lf_ui_frame_hide(child);
	}

	/* crosshair: centred plus of two bars, follows ui.crosshair */
	crosshair = make(ui, LF_N("Frame"), LF_UI_HUD_CROSSHAIR_NAME, root, error);
	if (crosshair == NULL)
		return FALSE;
	lf_ui_frame_set_size(crosshair, HUD_CROSSHAIR_SIZE, HUD_CROSSHAIR_SIZE);
	lf_ui_frame_set_point(crosshair, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	crosshair_bar(ui, crosshair, "HudCrosshairHorizontal", 0.0f,
	              (HUD_CROSSHAIR_SIZE - 1.0f) * 0.5f, HUD_CROSSHAIR_SIZE, 1.0f, error);
	crosshair_bar(ui, crosshair, "HudCrosshairVertical", (HUD_CROSSHAIR_SIZE - 1.0f) * 0.5f,
	              0.0f, 1.0f, HUD_CROSSHAIR_SIZE, error);
	if (error != NULL && *error != NULL)
		return FALSE;
	config = lf_ui_manager_get_config(ui);
	apply_crosshair(crosshair, config);
	g_signal_connect_object(config, "notify::ui-crosshair",
	                        G_CALLBACK(on_crosshair_config), crosshair, 0);
	g_signal_connect_object(config, "notify::a11y-high-contrast",
	                        G_CALLBACK(on_crosshair_config), crosshair, 0);

	/* first values before the first update */
	compass_refresh(hud);
	vitals_on_update(vitals, LF_UI_SCRIPT_ON_UPDATE, NULL, hud);
	return TRUE;
}

/*
 * lf_ui_hud_create:
 * A failure half way destroys what was built, so a retry can succeed.
 */
gboolean
lf_ui_hud_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiHud *hud;
	LfUiFrame *partial;
	gboolean ok;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the HUD (%s) already exists", LF_UI_HUD_NAME);
		return FALSE;
	}

	hud = g_new0(LfUiHud, 1);
	hud->ref_count = 1;
	hud->ui = ui;
	g_weak_ref_init(&hud->session, session);
	g_queue_init(&hud->messages);
	hud->next_pop_delay = LF_UI_HUD_MESSAGE_POP_SECONDS;
	hud->vitals[0] = 1.0f;
	hud->vitals[1] = 1.0f;
	hud->vitals[2] = 1.0f;
	hud->strip_w = HUD_COMPASS_STRIP_W;
	hud->strip_h = HUD_COMPASS_STRIP_H;
	hud->bar_h = HUD_VITALS_BAR_H;

	ok = build_hud(ui, hud, &local);
	if (ok) {
		hud->message_id = g_signal_connect_object(session, "message",
			G_CALLBACK(on_session_message), ui, 0);
	} else {
		partial = lf_ui_manager_get_frame(ui, LF_UI_HUD_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		g_propagate_error(error, g_steal_pointer(&local));
	}
	hud_unref(hud);
	return ok;
}

gboolean
lf_ui_hud_add_message(
	LfUiManager *ui,
	const gchar *text
){
	return lf_ui_hud_add_message_for(ui, text, 0.0);
}

/* PopupText.AddText(text, delay): @seconds <= 0 is the usual time */
gboolean
lf_ui_hud_add_message_for(
	LfUiManager *ui,
	const gchar *text,
	gdouble      seconds
){
	g_autoptr(LfHookEvent) args = NULL;
	LfUiHud *hud;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	hud = find_hud(ui);
	if (hud == NULL)
		return FALSE;
	{
		g_autoptr(GPtrArray) rows = NULL;
		guint i;

		/* the gaps batch 2 integration: a long message wraps to the screen */
		rows = message_wrap(hud, text);
		for (i = 0; i < rows->len; i++)
			messages_push(hud, (const gchar *)g_ptr_array_index(rows, i),
			              seconds > 0.0 ? seconds : LF_UI_HUD_MESSAGE_SECONDS);
	}

	args = lf_ui_args_new();
	lf_hook_event_set_string(args, "text", text);
	lf_ui_manager_fire_event(ui, "PLAYER_MESSAGE", args);
	return TRUE;
}

guint
lf_ui_hud_get_message_count(LfUiManager *ui)
{
	LfUiHud *hud;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	hud = find_hud(ui);
	return hud != NULL ? g_queue_get_length(&hud->messages) : 0;
}

/* --- TEXT.RSC --- */

/*
 * expand_macros:
 * U6.4 (m6-talk): every macro of a HUD line through the session's
 * LfMacros (lf_session_get_macros(): the player, the time, the place,
 * the law, ...); unknown macros stay as written.  A bare session object
 * without subsystems gets a transient expander for its player record;
 * without a session the text is kept unchanged.
 */
static gchar *
expand_macros(
	const gchar *text,
	LfSession   *session
){
	g_autoptr(LfMacros) transient = NULL;
	LfMacros *macros;

	if (session == NULL)
		return g_strdup(text);
	macros = lf_session_get_macros(session);
	if (macros == NULL) {
		transient = lf_macros_new(session);
		macros = transient;
	}
	return lf_macros_expand(macros, text, NULL);
}

gchar **
lf_ui_hud_format_text_tokens(
	GPtrArray *tokens,
	LfSession *session
){
	GPtrArray *lines;
	guint i;

	g_return_val_if_fail(tokens != NULL, NULL);
	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);

	lines = g_ptr_array_new();
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR ||
		    token->type == LF_TEXT_TOKEN_END_OF_RECORD)
			break;
		if (token->type == LF_TEXT_TOKEN_TEXT && token->text != NULL)
			g_ptr_array_add(lines, expand_macros(token->text, session));
	}
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

gboolean
lf_ui_hud_add_text_record(
	LfUiManager  *ui,
	LfTextRsc    *text,
	guint         id,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_auto(GStrv) lines = NULL;
	LfUiHud *hud;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(text == NULL || LF_IS_TEXT_RSC(text), FALSE);

	hud = find_hud(ui);
	if (hud == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "there is no HUD");
		return FALSE;
	}
	session = (LfSession *)g_weak_ref_get(&hud->session);

	/* the session's TEXT.RSC, once */
	if (text == NULL) {
		if (hud->text == NULL) {
			g_autoptr(GBytes) bytes = NULL;
			LfVfs *vfs;

			vfs = session != NULL ? lf_session_get_vfs(session) : NULL;
			if (vfs == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
				            "no TEXT.RSC: the HUD's session has no data");
				return FALSE;
			}
			bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", error);
			if (bytes == NULL)
				return FALSE;
			hud->text = lf_text_rsc_new_from_bytes(bytes, error);
			if (hud->text == NULL)
				return FALSE;
		}
		text = hud->text;
	}

	tokens = lf_text_rsc_get_tokens(text, id, error);
	if (tokens == NULL)
		return FALSE;
	lines = lf_ui_hud_format_text_tokens(tokens, session);
	for (i = 0; lines[i] != NULL; i++)
		lf_ui_hud_add_message(ui, lines[i]);
	return TRUE;
}

gboolean
lf_ui_hud_set_vitals(
	LfUiManager *ui,
	gfloat       health,
	gfloat       fatigue,
	gfloat       magicka
){
	LfUiHud *hud;
	LfUiFrame *vitals;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	hud = find_hud(ui);
	if (hud == NULL)
		return FALSE;
	hud->vitals[0] = CLAMP(health, 0.0f, 1.0f);
	hud->vitals[1] = CLAMP(fatigue, 0.0f, 1.0f);
	hud->vitals[2] = CLAMP(magicka, 0.0f, 1.0f);
	vitals = lf_ui_manager_get_frame(ui, LF_UI_HUD_VITALS_NAME);
	if (vitals != NULL)
		vitals_on_update(vitals, LF_UI_SCRIPT_ON_UPDATE, NULL, hud);
	return TRUE;
}
