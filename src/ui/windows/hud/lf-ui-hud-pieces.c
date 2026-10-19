/*
 * lf-ui-hud-pieces.c - the modern HUD pieces on the screen
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The frame tree HudPieces over the session's #LfHud,
 * refreshed by its OnUpdate (which runs after the older HUD modules'
 * own, since the tree is created after theirs):
 *
 *   HudWorldTooltip  under the crosshair: the name (coloured by kind),
 *                    the activate key and what it does, a detail line
 *   HudQuickLoot     right of the crosshair: the container's items, the
 *                    selection, the keys
 *   HudTargetFrame   at the top: the foe's name, level and health bar;
 *                    an elite's or a champion's badge line (M11 U11.2)
 *   HudPickupFeed    at the bottom right: what was taken, fading
 *   HudHitNumbers    numbers projected from the foes' heads (the view
 *                    the game sets), rising, popping and fading
 *   HudDamageFlash   red strips at the four edges, three each so they
 *                    shade from the edge inwards
 *   HudModeWheel     the four activation modes around the centre
 *
 * The HUD layout is applied last: pieces the layout places get its
 * anchor and offset; the older pieces that place themselves are moved
 * by the difference between the player's placement and where their
 * module put them (their own anchors shifted; the action bars through
 * lf_ui_action_bars_set_offset()); hidden pieces are hidden after their
 * module showed them.  Every piece's rectangle is kept for the layout
 * editor.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define PIECES_STATE_KEY   "lf-ui-hud-pieces"
#define LINE_H             (9.0f)
#define TOOLTIP_W          (130.0f)
#define LOOT_W             (132.0f)
#define TARGET_W           (120.0f)
#define FEED_W             (110.0f)
#define WHEEL_SIZE         (100.0f)
#define WHEEL_RADIUS       (32.0f)
#define WHEEL_ITEM_W       (40.0f)
#define WHEEL_ITEM_H       (13.0f)
#define FLASH_STRIPS       (3)
#define FLASH_DEPTH        (7.0f)
#define FLASH_ALPHA        (0.32f)
#define NUMBER_MARGIN      (4.0f)
#define NUMBER_SCALE       (1.5f)   /* numbers read at a glance: larger than text */

/* one layout piece's frame bookkeeping */
typedef struct {
	gboolean   captured;      /* own anchors saved */
	GArray    *anchors;       /* Anchor, the module's own */
	gfloat     applied[2];    /* the shift in effect */
	gboolean   hid;           /* we hid the frame (the layout's hidden flag) */
	gboolean   rect_valid;
	LfUiRect   rect;          /* where the piece is (unshifted: + applied) */
} Piece;

/* a saved anchor (relative frames by name: they may be replaced) */
typedef struct {
	LfUiPoint  point;
	gchar     *relative;
	LfUiPoint  relative_point;
	gfloat     x;
	gfloat     y;
} Anchor;

typedef struct {
	GWeakRef    session;
	GHashTable *pieces;       /* id -> Piece * */
	gboolean    view_valid;
	gfloat      eye[3];
	gfloat      target[3];
	gfloat      fovy;
	gfloat      flash;
	guint       numbers_shown;
} PiecesState;

static void
anchor_clear(gpointer data)
{
	g_free(((Anchor *)data)->relative);
}

static void
piece_free(gpointer data)
{
	Piece *piece;

	piece = (Piece *)data;
	if (piece->anchors != NULL)
		g_array_unref(piece->anchors);
	g_free(piece);
}

static void
pieces_state_free(gpointer data)
{
	PiecesState *state;

	state = (PiecesState *)data;
	g_weak_ref_clear(&state->session);
	g_hash_table_unref(state->pieces);
	g_free(state);
}

static PiecesState *
pieces_state(LfUiManager *ui)
{
	return (PiecesState *)g_object_get_data(G_OBJECT(ui), PIECES_STATE_KEY);
}

static Piece *
piece_for(
	PiecesState *state,
	const gchar *id
){
	Piece *piece;

	piece = (Piece *)g_hash_table_lookup(state->pieces, id);
	if (piece == NULL) {
		piece = g_new0(Piece, 1);
		g_hash_table_insert(state->pieces, g_strdup(id), piece);
	}
	return piece;
}

/* --- small frame helpers --- */

static LfUiFrame *
part(
	LfUiManager *ui,
	const gchar *name,
	GType        type
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	return frame != NULL && G_TYPE_CHECK_INSTANCE_TYPE(frame, type) ? frame : NULL;
}

/* the part named @prefix followed by @index ("HudQuickLootRow" 3) */
static LfUiFrame *
partf(
	LfUiManager *ui,
	GType        type,
	const gchar *prefix,
	guint        index
){
	g_autofree gchar *name = g_strdup_printf("%s%u", prefix, index);

	return part(ui, name, type);
}

static void
set_shown(
	LfUiFrame *frame,
	gboolean   shown
){
	if (frame == NULL)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

static void
set_text(
	LfUiFrame   *frame,
	const gchar *text,
	gfloat       scale
){
	if (frame == NULL)
		return;
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	lf_ui_font_string_set_text_scale(LF_UI_FONT_STRING(frame), scale);
	set_shown(frame, text != NULL && *text != '\0');
}

static LfUiFrame *
make(
	LfUiWindows  *w,
	const gchar  *type,
	const gchar  *name,
	LfUiFrame    *parent,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, type, name, parent, error);
	if (frame != NULL)
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = make(w, LF_N("Texture"), name, parent, error);
	if (frame != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	return frame;
}

static LfUiFrame *
text_line(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	LfUiJustify   justify,
	GError      **error
){
	LfUiFrame *frame;

	frame = make(w, "FontString", name, parent, error);
	if (frame != NULL) {
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), justify);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 3);
	}
	return frame;
}

/* places @frame at (@x, @y) of its parent's top-left, @width wide, one line */
/*
 * pad_or_key:
 * M21 (U21.1): the key a prompt names for @action: the pad's while the pad
 * was the last device used and binds it, else the keyboard's (and the
 * other way round when one device binds nothing).
 */
static const gchar *
pad_or_key(
	LfUiManager   *ui,
	LfKeyBindings *keys,
	const gchar   *action
){
	LfController *controller;
	const gchar *key;
	gboolean pad;

	controller = lf_controller_get_for_ui(ui);
	pad = controller != NULL && lf_controller_get_pad_in_use(controller);
	key = lf_key_bindings_get_key_for_device(keys, action, pad);
	if (key == NULL)
		key = lf_key_bindings_get_key_for_device(keys, action, !pad);
	return key;
}

static void
place_line(
	LfUiFrame *frame,
	gfloat     x,
	gfloat     y,
	gfloat     width,
	gfloat     scale
){
	if (frame != NULL)
		lf_ui_win_place(frame, x, y, width, LINE_H * scale);
}

/* --- the world tooltip --- */

static void
kind_color(
	LfWorldTooltipKind  kind,
	gfloat             *rgb
){
	switch (kind) {
	case LF_WORLD_TOOLTIP_KIND_ENEMY:
		rgb[0] = 1.0f; rgb[1] = 0.45f; rgb[2] = 0.35f;
		break;
	case LF_WORLD_TOOLTIP_KIND_BUILDING:
	case LF_WORLD_TOOLTIP_KIND_ENTRANCE:
	case LF_WORLD_TOOLTIP_KIND_LOOT:
	case LF_WORLD_TOOLTIP_KIND_CORPSE:
		rgb[0] = 0.98f; rgb[1] = 0.82f; rgb[2] = 0.3f;
		break;
	case LF_WORLD_TOOLTIP_KIND_PERSON:
		rgb[0] = 1.0f; rgb[1] = 1.0f; rgb[2] = 0.95f;
		break;
	default:
		rgb[0] = 0.85f; rgb[1] = 0.85f; rgb[2] = 0.8f;
		break;
	}
}

static void
update_tooltip(
	LfUiManager *ui,
	LfSession   *session,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	const LfWorldTooltip *tooltip;
	LfUiFrame *root;
	LfKeyBindings *keys;
	gfloat rgb[3];
	gfloat width;
	gfloat y;
	guint lines;

	root = part(ui, "HudWorldTooltip", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	width = TOOLTIP_W * scale;
	tooltip = hud != NULL ? lf_hud_get_tooltip(hud) : NULL;
	if (tooltip == NULL || !free_view || !lf_hud_is_enabled(hud, "ui-world-tooltips") ||
	    lf_interaction_wheel_is_open(lf_hud_get_interaction_wheel(hud))) {
		set_shown(root, FALSE);
		return;
	}

	/* --- the lines --- */
	kind_color(tooltip->kind, rgb);
	y = 1.0f;
	lines = 0;
	set_text(part(ui, "HudWorldTooltipTitle", LF_TYPE_UI_FONT_STRING), tooltip->title, scale);
	if (part(ui, "HudWorldTooltipTitle", LF_TYPE_UI_FONT_STRING) != NULL) {
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part(ui, "HudWorldTooltipTitle", LF_TYPE_UI_FONT_STRING)),
		                            rgb[0], rgb[1], rgb[2], 1.0f);
		place_line(part(ui, "HudWorldTooltipTitle", LF_TYPE_UI_FRAME), 0.0f, y, width, scale);
	}
	y += LINE_H * scale;
	lines++;
	if (tooltip->action != NULL) {
		g_autofree gchar *label = NULL;
		g_autofree gchar *text = NULL;
		const gchar *key;
		LfUiFrame *action;

		/* the activate key's label, as the action bars show keys */
		keys = lf_key_bindings_get_for_session(session);
		key = keys != NULL ? pad_or_key(ui, keys, "activate") : NULL;
		label = key != NULL ? lf_controller_ui_key_label(ui, key, FALSE) : NULL;
		text = label != NULL ? g_strdup_printf("%s  %s", label, tooltip->action) : g_strdup(tooltip->action);
		action = part(ui, "HudWorldTooltipAction", LF_TYPE_UI_FONT_STRING);
		set_text(action, text, scale);
		if (action != NULL) {
			if (tooltip->in_reach)
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(action), 0.9f, 0.9f, 0.85f, 1.0f);
			else
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(action), 0.55f, 0.55f, 0.52f, 1.0f);
			place_line(action, 0.0f, y, width, scale);
		}
		y += LINE_H * scale;
		lines++;
	} else {
		set_text(part(ui, "HudWorldTooltipAction", LF_TYPE_UI_FONT_STRING), NULL, scale);
	}
	set_text(part(ui, "HudWorldTooltipDetail", LF_TYPE_UI_FONT_STRING), tooltip->detail, scale);
	if (tooltip->detail != NULL) {
		place_line(part(ui, "HudWorldTooltipDetail", LF_TYPE_UI_FRAME), 0.0f, y, width, scale);
		y += LINE_H * scale;
		lines++;
	}
	lf_ui_frame_set_size(root, width, y + 1.0f);
	if (part(ui, "HudWorldTooltipBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudWorldTooltipBack", LF_TYPE_UI_FRAME), width * 0.15f, 0.0f,
		                width * 0.7f, y + 1.0f);
	(void)lines;
	set_shown(root, TRUE);
}

/* --- the quick-loot plaque --- */

static void
update_quick_loot(
	LfUiManager *ui,
	LfSession   *session,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	g_autofree gchar *hint = NULL;
	LfQuickLoot *loot;
	LfUiFrame *root;
	LfUiFrame *select;
	LfKeyBindings *keys;
	const LfWorldTooltip *tooltip;
	guint first;
	guint count;
	guint i;
	gint selected;
	gfloat width;
	gfloat y;

	root = part(ui, "HudQuickLoot", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	loot = hud != NULL ? lf_hud_get_quick_loot(hud) : NULL;
	count = loot != NULL ? lf_quick_loot_get_count(loot) : 0;
	if (loot == NULL || count == 0 || !free_view || !lf_hud_is_enabled(hud, "ui-quick-loot") ||
	    lf_interaction_wheel_is_open(lf_hud_get_interaction_wheel(hud))) {
		set_shown(root, FALSE);
		return;
	}

	width = LOOT_W * scale;

	/* --- the title: the container's name from the tooltip --- */
	tooltip = lf_hud_get_tooltip(hud);
	set_text(part(ui, "HudQuickLootTitle", LF_TYPE_UI_FONT_STRING),
	         tooltip != NULL && tooltip->title != NULL ? tooltip->title : LF_N("Loot"), scale);
	place_line(part(ui, "HudQuickLootTitle", LF_TYPE_UI_FRAME), 3.0f, 2.0f, width - 6.0f, scale);
	y = 2.0f + LINE_H * scale + 1.0f;

	/* --- the rows around the selection --- */
	first = lf_quick_loot_get_first_row(loot);
	selected = lf_quick_loot_get_selected(loot);
	select = part(ui, "HudQuickLootSelect", LF_TYPE_UI_TEXTURE);
	set_shown(select, FALSE);
	for (i = 0; i < LF_QUICK_LOOT_ROWS; i++) {
		g_autofree gchar *text = NULL;
		LfUiFrame *row;
		guint index;

		row = partf(ui, LF_TYPE_UI_FONT_STRING, "HudQuickLootRow", i);
		index = first + i;
		if (row == NULL)
			continue;
		if (index >= count) {
			set_text(row, NULL, scale);
			continue;
		}
		text = lf_quick_loot_describe_item(loot, index);
		set_text(row, text, scale);
		place_line(row, 6.0f, y, width - 10.0f, scale);
		if ((gint)index == selected) {
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 1.0f, 0.9f, 0.45f, 1.0f);
			if (select != NULL) {
				lf_ui_win_place(select, 2.0f, y - 0.5f, width - 4.0f, LINE_H * scale);
				set_shown(select, TRUE);
			}
		} else {
			gfloat tint[3];

			/* M21 (U21.4): the loot filter's highlight colour */
			if (lf_quick_loot_get_highlight(loot, index, tint))
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), tint[0], tint[1], tint[2], 1.0f);
			else
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.88f, 0.88f, 0.84f, 1.0f);
		}
		y += LINE_H * scale;
	}

	/* --- the keys --- */
	keys = lf_key_bindings_get_for_session(session);
	if (keys != NULL) {
		g_autofree gchar *take = NULL;
		g_autofree gchar *all = NULL;
		const gchar *k1;
		const gchar *k2;

		k1 = pad_or_key(ui, keys, "quick-loot-take");
		k2 = pad_or_key(ui, keys, "quick-loot-take-all");
		take = k1 != NULL ? lf_controller_ui_key_label(ui, k1, FALSE) : NULL;
		all = k2 != NULL ? lf_controller_ui_key_label(ui, k2, FALSE) : NULL;
		hint = g_strdup_printf(LF_TR("%s take  %s all%s"), take != NULL ? take : "-", all != NULL ? all : "-",
		                       count > 1 ? "  wheel: next" : "");
	}
	set_text(part(ui, "HudQuickLootHint", LF_TYPE_UI_FONT_STRING), hint, scale);
	place_line(part(ui, "HudQuickLootHint", LF_TYPE_UI_FRAME), 3.0f, y + 1.0f, width - 6.0f, scale);
	y += LINE_H * scale + 3.0f;
	lf_ui_frame_set_size(root, width, y);
	if (part(ui, "HudQuickLootBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudQuickLootBack", LF_TYPE_UI_FRAME), 0.0f, 0.0f, width, y);
	set_shown(root, TRUE);
}

/* --- the target frame --- */

static void
update_target(
	LfUiManager *ui,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *badge = NULL;
	LfTargetFrame *frame;
	LfEntity *target;
	LfUiFrame *root;
	LfUiFrame *bar;
	LfUiFrame *line;
	gfloat rgb[3];
	gfloat health;
	gfloat width;
	gfloat y;

	root = part(ui, "HudTargetFrame", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	frame = hud != NULL ? lf_hud_get_target_frame(hud) : NULL;
	target = frame != NULL ? lf_target_frame_get_target(frame) : NULL;
	if (target == NULL || !free_view || !lf_hud_is_enabled(hud, "ui-target-frame")) {
		set_shown(root, FALSE);
		return;
	}
	width = TARGET_W * scale;
	name = g_strdup_printf("%s  (%d)", lf_entity_get_name(target) != NULL ? lf_entity_get_name(target) : LF_TR("Foe"),
	                       lf_entity_get_level(target));
	set_text(part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING), name, scale);
	place_line(part(ui, "HudTargetFrameName", LF_TYPE_UI_FRAME), 0.0f, 2.0f, width, scale);
	y = 2.0f + LINE_H * scale + 1.0f;

	/* --- M11 (U11.2): a special foe's badge, its name in the rank's colour --- */
	/* M12 (U12.3): a revenant's badge, in blood red */
	badge = LF_IS_ENEMY(target) ? lf_revenants_describe(LF_ENEMY(target)) : NULL;
	line = part(ui, "HudTargetFrameBadge", LF_TYPE_UI_FONT_STRING);
	if (badge != NULL) {
		if (lf_revenants_find_for_enemy(LF_ENEMY(target)) != NULL)
			lf_revenants_get_badge_color(rgb);
		else
			lf_foe_rank_get_color(lf_enemy_get_rank(LF_ENEMY(target)), rgb);
		if (part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING) != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING)),
			                            rgb[0], rgb[1], rgb[2], 1.0f);
		if (line != NULL) {
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), rgb[0], rgb[1], rgb[2], 0.9f);
			set_text(line, badge, scale * 0.85f);
			place_line(line, 0.0f, y, width, scale * 0.85f);
			set_shown(line, TRUE);
		}
		y += LINE_H * scale * 0.85f + 1.0f;
	} else {
		if (part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING) != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING)),
			                            1.0f, 0.55f, 0.45f, 1.0f);
		if (line != NULL) {
			set_text(line, NULL, scale);
			set_shown(line, FALSE);
		}
	}
	health = lf_target_frame_get_health(frame);
	if (part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_FRAME), 4.0f, y, width - 8.0f, 5.0f);
	bar = part(ui, "HudTargetFrameBar", LF_TYPE_UI_TEXTURE);
	if (bar != NULL) {
		lf_ui_win_place(bar, 4.0f, y, MAX((width - 8.0f) * health, 0.01f), 5.0f);
		set_shown(bar, health > 0.0f);
	}
	lf_ui_frame_set_size(root, width, y + 8.0f);
	if (part(ui, "HudTargetFrameBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudTargetFrameBack", LF_TYPE_UI_FRAME), 0.0f, 0.0f, width, y + 8.0f);
	set_shown(root, TRUE);
}

/* --- tab targeting: the target, its target, the focus --- */

#define SMALL_W (84.0f)

/* the colour of a unit's name: hostile red, neutral gold, friendly green */
static void
unit_color(
	const LfTargetUnit *unit,
	gfloat             *rgb
){
	switch (unit->reaction) {
	case LF_TARGET_REACTION_HOSTILE:
		rgb[0] = 1.0f; rgb[1] = 0.55f; rgb[2] = 0.45f;
		break;
	case LF_TARGET_REACTION_FRIENDLY:
		rgb[0] = 0.55f; rgb[1] = 0.95f; rgb[2] = 0.55f;
		break;
	case LF_TARGET_REACTION_NEUTRAL:
	default:
		rgb[0] = 0.95f; rgb[1] = 0.85f; rgb[2] = 0.4f;
		break;
	}
}

/* "Name  (12)", "Name" when the level is unknown; "Name (dead)" */
static gchar *
unit_title(const LfTargetUnit *unit)
{
	const gchar *name;

	name = unit->name != NULL && *unit->name != '\0' ? unit->name : LF_TR("Unknown");
	if (unit->dead)
		return g_strdup_printf(LF_TR("%s (dead)"), name);
	if (unit->level > 0)
		return g_strdup_printf("%s  (%d)", name, unit->level);
	return g_strdup(name);
}

/* a small frame (the target-of-target, the focus): its name and bar */
static void
update_small_frame(
	LfUiManager        *ui,
	const gchar        *root_name,
	const gchar        *caption,
	const LfTargetUnit *unit,
	gfloat              scale
){
	g_autofree gchar *name_part = g_strdup_printf("%sName", root_name);
	g_autofree gchar *bar_part = g_strdup_printf("%sBar", root_name);
	g_autofree gchar *bar_back_part = g_strdup_printf("%sBarBack", root_name);
	g_autofree gchar *back_part = g_strdup_printf("%sBack", root_name);
	g_autofree gchar *title = NULL;
	g_autofree gchar *line = NULL;
	LfUiFrame *root;
	LfUiFrame *text;
	LfUiFrame *bar;
	gfloat rgb[3];
	gfloat width;
	gfloat health;
	gfloat y;

	root = part(ui, root_name, LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	if (unit == NULL) {
		set_shown(root, FALSE);
		return;
	}
	width = SMALL_W * scale;
	title = unit_title(unit);
	line = caption != NULL ? g_strdup_printf("%s %s", caption, title) : g_strdup(title);
	text = part(ui, name_part, LF_TYPE_UI_FONT_STRING);
	set_text(text, line, scale * 0.85f);
	place_line(text, 0.0f, 1.0f, width, scale * 0.85f);
	unit_color(unit, rgb);
	if (text != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(text), rgb[0], rgb[1], rgb[2], 1.0f);
	y = 1.0f + LINE_H * scale * 0.85f + 1.0f;
	health = unit->dead ? 0.0f : unit->health < 0.0f ? 1.0f : unit->health;
	if (part(ui, bar_back_part, LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, bar_back_part, LF_TYPE_UI_FRAME), 3.0f, y, width - 6.0f, 3.0f);
	bar = part(ui, bar_part, LF_TYPE_UI_TEXTURE);
	if (bar != NULL) {
		lf_ui_win_place(bar, 3.0f, y, MAX((width - 6.0f) * health, 0.01f), 3.0f);
		set_shown(bar, health > 0.0f);
	}
	lf_ui_frame_set_size(root, width, y + 5.0f);
	if (part(ui, back_part, LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, back_part, LF_TYPE_UI_FRAME), 0.0f, 0.0f, width, y + 5.0f);
	set_shown(root, TRUE);
}

/*
 * update_tab_frames:
 * With combat.tab-targeting the target frame shows the targeting's
 * target (a foe, a person or another player) until it is cleared, its
 * level and rank, a hint line with the targeting keys (the pad's glyphs
 * while the pad is in use) and whether auto-attack is on; the
 * target-of-target and the focus have small frames of their own.
 * Returns TRUE when it drew the target frame (the look rule's frame
 * stays out of it).
 */
static gboolean
update_tab_frames(
	LfUiManager *ui,
	LfSession   *session,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	g_autoptr(LfTargetUnit) target = NULL;
	g_autoptr(LfTargetUnit) of = NULL;
	g_autoptr(LfTargetUnit) focus = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *hint = NULL;
	g_autofree gchar *next_label = NULL;
	g_autofree gchar *attack_label = NULL;
	LfTargeting *targeting;
	LfKeyBindings *keys;
	LfUiFrame *root;
	LfUiFrame *line;
	LfUiFrame *bar;
	const gchar *key;
	gfloat rgb[3];
	gfloat health;
	gfloat width;
	gfloat y;
	gboolean shown;

	targeting = session != NULL ? lf_targeting_get_for_session(session) : NULL;
	shown = targeting != NULL && lf_targeting_is_enabled(targeting) && free_view &&
	        hud != NULL && lf_hud_is_enabled(hud, "ui-target-frame");
	if (targeting == NULL || !lf_targeting_is_enabled(targeting)) {
		set_shown(part(ui, "HudTargetOfTarget", LF_TYPE_UI_FRAME), FALSE);
		set_shown(part(ui, "HudFocusFrame", LF_TYPE_UI_FRAME), FALSE);
		set_shown(part(ui, "HudTargetFrameHint", LF_TYPE_UI_FRAME), FALSE);
		return FALSE;
	}
	if (shown) {
		target = lf_targeting_get_target_unit(targeting);
		of = lf_targeting_get_target_of_target(targeting);
		focus = lf_targeting_get_focus_unit(targeting);
	}
	update_small_frame(ui, "HudTargetOfTarget", LF_TR("Targets"), target != NULL ? of : NULL, scale);
	update_small_frame(ui, "HudFocusFrame", LF_TR("Focus:"), focus, scale);

	root = part(ui, "HudTargetFrame", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return TRUE;
	if (target == NULL) {
		set_shown(root, FALSE);
		return TRUE;
	}
	width = TARGET_W * scale;

	/* --- the name and level, coloured by how it stands --- */
	title = unit_title(target);
	line = part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING);
	set_text(line, title, scale);
	place_line(line, 0.0f, 2.0f, width, scale);
	unit_color(target, rgb);
	if (line != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), rgb[0], rgb[1], rgb[2], 1.0f);
	y = 2.0f + LINE_H * scale + 1.0f;

	/* --- the rank, in its colour --- */
	line = part(ui, "HudTargetFrameBadge", LF_TYPE_UI_FONT_STRING);
	if (line != NULL) {
		if (target->rank != NULL) {
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), 0.98f, 0.82f, 0.3f, 0.95f);
			set_text(line, target->rank, scale * 0.85f);
			place_line(line, 0.0f, y, width, scale * 0.85f);
			set_shown(line, TRUE);
			y += LINE_H * scale * 0.85f + 1.0f;
		} else {
			set_text(line, NULL, scale);
			set_shown(line, FALSE);
		}
	}

	/* --- the health bar (unknown: full) --- */
	health = target->dead ? 0.0f : target->health < 0.0f ? 1.0f : target->health;
	if (part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_FRAME), 4.0f, y, width - 8.0f, 5.0f);
	bar = part(ui, "HudTargetFrameBar", LF_TYPE_UI_TEXTURE);
	if (bar != NULL) {
		lf_ui_win_place(bar, 4.0f, y, MAX((width - 8.0f) * health, 0.01f), 5.0f);
		set_shown(bar, health > 0.0f);
	}
	y += 7.0f;

	/* --- the keys: next target and auto-attack (pad glyphs on a pad) --- */
	keys = lf_key_bindings_get_for_session(session);
	key = keys != NULL ? pad_or_key(ui, keys, "target-next") : NULL;
	next_label = key != NULL ? lf_key_bindings_key_label(key) : NULL;
	key = keys != NULL ? pad_or_key(ui, keys, "auto-attack") : NULL;
	attack_label = key != NULL ? lf_key_bindings_key_label(key) : NULL;
	if (lf_targeting_is_attacking(targeting))
		hint = g_strdup_printf(LF_TR("Attacking  [%s] stop"), attack_label != NULL ? attack_label : "-");
	else if (target->reaction == LF_TARGET_REACTION_HOSTILE && !target->dead)
		hint = g_strdup_printf(LF_TR("[%s] next  [%s] attack"), next_label != NULL ? next_label : "-",
		                       attack_label != NULL ? attack_label : "-");
	else
		hint = g_strdup_printf(LF_TR("[%s] next"), next_label != NULL ? next_label : "-");
	line = part(ui, "HudTargetFrameHint", LF_TYPE_UI_FONT_STRING);
	if (line != NULL) {
		set_text(line, hint, scale * 0.75f);
		place_line(line, 0.0f, y, width, scale * 0.75f);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), lf_targeting_is_attacking(targeting) ? 1.0f : 0.7f,
		                            lf_targeting_is_attacking(targeting) ? 0.45f : 0.68f, 0.4f, 1.0f);
		set_shown(line, TRUE);
		y += LINE_H * scale * 0.75f + 1.0f;
	}

	lf_ui_frame_set_size(root, width, y + 1.0f);
	if (part(ui, "HudTargetFrameBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_win_place(part(ui, "HudTargetFrameBack", LF_TYPE_UI_FRAME), 0.0f, 0.0f, width, y + 1.0f);
	set_shown(root, TRUE);
	return TRUE;
}

/* --- the pickup feed --- */

static void
update_feed(
	LfUiManager *ui,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	LfPickupFeed *feed;
	LfUiFrame *root;
	guint count;
	guint i;

	root = part(ui, "HudPickupFeed", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	feed = hud != NULL ? lf_hud_get_pickup_feed(hud) : NULL;
	count = feed != NULL ? lf_pickup_feed_get_count(feed) : 0;
	if (count == 0 || !free_view || !lf_hud_is_enabled(hud, "ui-pickup-feed")) {
		set_shown(root, FALSE);
		return;
	}
	lf_ui_frame_set_size(root, FEED_W * scale, LINE_H * scale * (gfloat)LF_PICKUP_FEED_ROWS);
	/* newest at the bottom */
	for (i = 0; i < LF_PICKUP_FEED_ROWS; i++) {
		g_autofree gchar *text = NULL;
		LfUiFrame *row;
		guint index;
		guint slot;

		row = partf(ui, LF_TYPE_UI_FONT_STRING, "HudPickupFeedRow", i);
		if (row == NULL)
			continue;
		if (i >= count) {
			set_text(row, NULL, scale);
			continue;
		}
		index = count - 1 - i;
		slot = LF_PICKUP_FEED_ROWS - 1 - i;
		text = lf_pickup_feed_get_line(feed, index);
		set_text(row, text, scale);
		place_line(row, 0.0f, LINE_H * scale * (gfloat)slot, FEED_W * scale, scale);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.75f, 0.95f, 0.6f,
		                            lf_pickup_feed_get_alpha(feed, index));
	}
	set_shown(root, TRUE);
}

/* --- the hit numbers --- */

static void
update_numbers(
	LfUiManager *ui,
	PiecesState *state,
	LfHud       *hud,
	gboolean     free_view,
	gfloat       scale
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LfHitNumbers *numbers;
	LfUiFrame *root;
	gfloat canvas_w;
	gfloat canvas_h;
	guint count;
	guint i;

	state->numbers_shown = 0;
	root = part(ui, "HudHitNumbers", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	numbers = hud != NULL ? lf_hud_get_hit_numbers(hud) : NULL;
	count = numbers != NULL ? lf_hit_numbers_get_count(numbers) : 0;
	if (count == 0 || !free_view || !state->view_valid || !lf_hud_is_enabled(hud, "ui-hit-numbers")) {
		set_shown(root, FALSE);
		return;
	}
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	for (i = 0; i < LF_HIT_NUMBERS_MAX; i++) {
		LrgWaypointIndicator ind;
		LfUiFrame *label;
		gfloat position[3];
		gfloat rgba[4];
		gfloat alpha;
		gfloat size;

		label = partf(ui, LF_TYPE_UI_FONT_STRING, "HudHitNumber", i);
		if (label == NULL)
			continue;
		if (i >= count || !lf_hit_numbers_get_state(numbers, i, position, &alpha, &size, rgba) ||
		    !lrg_waypoint_indicator_compute(&ind, state->eye, state->target, up, state->fovy, canvas_w,
		                                    canvas_h, NUMBER_MARGIN, position) ||
		    !ind.on_screen) {
			set_text(label, NULL, scale);
			continue;
		}
		set_text(label, lf_hit_numbers_get_text(numbers, i), scale * size * NUMBER_SCALE);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(label), rgba[0], rgba[1], rgba[2], rgba[3] * alpha);
		lf_ui_frame_clear_all_points(label);
		lf_ui_frame_set_point(label, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_TOP_LEFT, ind.x, ind.y);
		state->numbers_shown++;
	}
	set_shown(root, TRUE);
}

/* --- the damage flash --- */

static void
update_flash(
	LfUiManager *ui,
	PiecesState *state,
	LfHud       *hud
){
	static const gchar * const edges[4] = { LF_N("Top"), LF_N("Bottom"), LF_N("Left"), LF_N("Right") };
	LfUiFrame *root;
	gfloat alpha;
	guint e;
	guint k;

	root = part(ui, "HudDamageFlash", LF_TYPE_UI_FRAME);
	alpha = hud != NULL && lf_hud_is_enabled(hud, "ui-damage-flash")
	        ? lf_hit_numbers_get_flash(lf_hud_get_hit_numbers(hud)) : 0.0f;
	/* M14 (U14.8): the global flash intensity (a11y.flash-intensity,
	 * a11y.reduced-motion) */
	alpha = lf_a11y_scale_flash(lf_ui_manager_get_config(ui), alpha);
	state->flash = alpha;
	if (root == NULL)
		return;
	if (alpha <= 0.0f) {
		set_shown(root, FALSE);
		return;
	}
	for (e = 0; e < 4; e++) {
		for (k = 0; k < FLASH_STRIPS; k++) {
			g_autofree gchar *name = g_strdup_printf("HudDamageFlash%s%u", edges[e], k);
			LfUiFrame *strip;

			strip = part(ui, name, LF_TYPE_UI_TEXTURE);
			if (strip != NULL)
				lf_ui_texture_set_color(LF_UI_TEXTURE(strip), 0.75f, 0.02f, 0.02f, FLASH_ALPHA * alpha);
		}
	}
	set_shown(root, TRUE);
}

/* --- the mode wheel --- */

static void
update_wheel(
	LfUiManager *ui,
	LfHud       *hud,
	gfloat       scale
){
	LfInteractionWheel *wheel;
	LfUiFrame *root;
	gint selected;
	guint i;

	root = part(ui, "HudModeWheel", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	wheel = hud != NULL ? lf_hud_get_interaction_wheel(hud) : NULL;
	if (wheel == NULL || !lf_interaction_wheel_is_open(wheel) || !lf_hud_is_enabled(hud, "ui-mode-wheel")) {
		set_shown(root, FALSE);
		return;
	}
	selected = lf_interaction_wheel_get_selected(wheel);
	set_text(part(ui, "HudModeWheelTitle", LF_TYPE_UI_FONT_STRING),
	         selected >= 0 ? lf_interaction_wheel_get_label((guint)selected) : LF_N("Mode"), scale);
	for (i = 0; i < LF_INTERACTION_WHEEL_ITEMS; i++) {
		LfUiFrame *item;
		gfloat x;
		gfloat y;

		item = partf(ui, LF_TYPE_UI_TEXTURE, "HudModeWheelItem", i);
		if (item == NULL || !lf_interaction_wheel_get_item_position(wheel, i, WHEEL_RADIUS, &x, &y))
			continue;
		lf_ui_frame_clear_all_points(item);
		lf_ui_frame_set_size(item, WHEEL_ITEM_W, WHEEL_ITEM_H * MAX(scale, 1.0f));
		lf_ui_frame_set_point(item, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, x, y);
		if ((gint)i == selected)
			lf_ui_texture_set_color(LF_UI_TEXTURE(item), 0.62f, 0.46f, 0.12f, 0.92f);
		else
			lf_ui_texture_set_color(LF_UI_TEXTURE(item), 0.08f, 0.07f, 0.06f, 0.78f);
		{
			g_autofree gchar *name = g_strdup_printf("HudModeWheelItem%uText", i);
			LfUiFrame *text;

			text = part(ui, name, LF_TYPE_UI_FONT_STRING);
			set_text(text, lf_interaction_wheel_get_label(i), scale);
			if (text != NULL) {
				lf_ui_frame_clear_all_points(text);
				lf_ui_frame_set_point(text, LF_UI_POINT_CENTER, item, LF_UI_POINT_CENTER, 0.0f, 0.5f);
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(text), 1.0f, (gint)i == selected ? 0.95f : 0.85f,
				                            (gint)i == selected ? 0.7f : 0.8f, 1.0f);
			}
		}
	}
	set_shown(root, TRUE);
}

/* --- the layout --- */

/* the union rectangle of the shown action bars, or the frame's own */
static gboolean
frame_rect(
	LfUiManager *ui,
	const gchar *id,
	LfUiFrame   *frame,
	LfUiRect    *out
){
	if (g_strcmp0(id, "action-bars") == 0)
		return lf_ui_action_bars_get_bounds(ui, out);
	return lf_ui_frame_get_rect(frame, out) && out->width > 0.0f && out->height > 0.0f;
}

/* saves the module's own anchors once */
static void
capture(
	Piece     *piece,
	LfUiFrame *frame
){
	guint n;
	guint i;

	if (piece->captured)
		return;
	piece->anchors = g_array_new(FALSE, TRUE, sizeof(Anchor));
	g_array_set_clear_func(piece->anchors, anchor_clear);
	n = lf_ui_frame_get_point_count(frame);
	for (i = 0; i < n; i++) {
		Anchor a;
		LfUiFrame *relative;

		memset(&a, 0, sizeof(a));
		relative = NULL;
		lf_ui_frame_get_point(frame, i, &a.point, &relative, &a.relative_point, &a.x, &a.y);
		a.relative = relative != NULL ? g_strdup(lf_ui_frame_get_name(relative)) : NULL;
		g_array_append_val(piece->anchors, a);
	}
	piece->captured = TRUE;
}

/* the module's anchors moved by (@dx, @dy) */
static void
reanchor(
	LfUiManager *ui,
	Piece       *piece,
	LfUiFrame   *frame,
	gfloat       dx,
	gfloat       dy
){
	guint i;

	lf_ui_frame_clear_all_points(frame);
	for (i = 0; i < piece->anchors->len; i++) {
		const Anchor *a;
		LfUiFrame *relative;

		a = &g_array_index(piece->anchors, Anchor, i);
		relative = a->relative != NULL ? lf_ui_manager_get_frame(ui, a->relative) : NULL;
		if (a->relative != NULL && relative == NULL)
			continue;
		lf_ui_frame_set_point(frame, a->point, relative, a->relative_point, a->x + dx, a->y + dy);
	}
	piece->applied[0] = dx;
	piece->applied[1] = dy;
}

static void
apply_layout(
	LfUiManager *ui,
	PiecesState *state,
	LfHud       *hud
){
	g_auto(GStrv) ids = NULL;
	LfHudLayout *layout;
	gfloat canvas_w;
	gfloat canvas_h;
	guint i;

	if (hud == NULL)
		return;
	layout = lf_hud_get_layout(hud);
	ids = lf_hud_layout_get_pieces(layout);
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	if (!(canvas_w > 0.0f) || !(canvas_h > 0.0f))
		return;
	for (i = 0; ids[i] != NULL; i++) {
		LfUiFrame *frame;
		Piece *piece;
		gint anchor;
		LfUiRect rect;
		gfloat width;
		gfloat height;
		gfloat left;
		gfloat top;
		gfloat x;
		gfloat y;

		frame = lf_ui_manager_get_frame(ui, lf_hud_layout_get_frame_name(layout, ids[i]));
		if (frame == NULL)
			continue;
		piece = piece_for(state, ids[i]);
		lf_hud_layout_get_position(layout, ids[i], &anchor, &x, &y);

		if (lf_hud_layout_is_placed(layout, ids[i])) {
			/* --- placed by the layout --- */
			lf_ui_frame_get_size(frame, &width, &height);
			lf_ui_frame_clear_all_points(frame);
			lf_ui_frame_set_point(frame, (LfUiPoint)anchor, NULL, (LfUiPoint)anchor, x, y);
			lrg_hud_layout_resolve((LrgHudAnchor)anchor, x, y, width, height, canvas_w, canvas_h, &left, &top);
			piece->rect.x = left;
			piece->rect.y = top;
			piece->rect.width = width;
			piece->rect.height = height;
			piece->rect_valid = width > 0.0f && height > 0.0f;
		} else if (frame_rect(ui, ids[i], frame, &rect)) {
			gfloat base[2];
			gfloat shift[2];

			/* --- placed by its module: learn where, move by the difference --- */
			if (g_strcmp0(ids[i], "action-bars") == 0)
				lf_ui_action_bars_get_offset(ui, &piece->applied[0], &piece->applied[1]);
			base[0] = rect.x - piece->applied[0];
			base[1] = rect.y - piece->applied[1];
			lf_hud_layout_learn_default(layout, ids[i], base[0], base[1], rect.width, rect.height,
			                            canvas_w, canvas_h);
			shift[0] = 0.0f;
			shift[1] = 0.0f;
			if (lf_hud_layout_is_modified(layout, ids[i])) {
				lf_hud_layout_get_position(layout, ids[i], &anchor, &x, &y);
				lrg_hud_layout_resolve((LrgHudAnchor)anchor, x, y, rect.width, rect.height, canvas_w, canvas_h, &left, &top);
				shift[0] = left - base[0];
				shift[1] = top - base[1];
			}
			if (g_strcmp0(ids[i], "action-bars") == 0) {
				lf_ui_action_bars_set_offset(ui, shift[0], shift[1]);
				piece->applied[0] = shift[0];
				piece->applied[1] = shift[1];
			} else if (fabsf(shift[0] - piece->applied[0]) > 0.01f ||
			           fabsf(shift[1] - piece->applied[1]) > 0.01f) {
				capture(piece, frame);
				reanchor(ui, piece, frame, shift[0], shift[1]);
			}
			piece->rect.x = base[0] + shift[0];
			piece->rect.y = base[1] + shift[1];
			piece->rect.width = rect.width;
			piece->rect.height = rect.height;
			piece->rect_valid = TRUE;
		}

		/* --- hidden after the module showed it --- */
		if (lf_hud_layout_get_hidden(layout, ids[i])) {
			lf_ui_frame_hide(frame);
			piece->hid = TRUE;
		} else if (piece->hid) {
			/* the layout's own pieces show themselves in their update */
			if (!lf_hud_layout_is_placed(layout, ids[i]))
				lf_ui_frame_show(frame);
			piece->hid = FALSE;
		}
	}
}

/* --- the update --- */

gboolean
lf_ui_hud_pieces_update(
	LfUiManager *ui,
	gdouble      delta
){
	g_autoptr(LfSession) session = NULL;
	PiecesState *state;
	LfHud *hud;
	gboolean free_view;
	gdouble text_scale;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	(void)delta;

	state = pieces_state(ui);
	if (state == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	hud = session != NULL ? lf_hud_get_for_session(session) : NULL;
	free_view = !lf_ui_windows_any_open(ui);
	text_scale = 1.0;
	g_object_get(lf_ui_manager_get_config(ui), "ui-hud-text-scale", &text_scale, NULL);
	scale = (gfloat)text_scale;

	update_tooltip(ui, session, hud, free_view, scale);
	update_quick_loot(ui, session, hud, free_view, scale);
	/* tab targeting: the targeting's frames, else the look rule's */
	if (!update_tab_frames(ui, session, hud, free_view, scale))
		update_target(ui, hud, free_view, scale);
	update_feed(ui, hud, free_view, scale);
	update_numbers(ui, state, hud, free_view, scale);
	update_flash(ui, state, hud);
	update_wheel(ui, hud, scale);
	apply_layout(ui, state, hud);
	return TRUE;
}

static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_hud_pieces_update(LF_UI_MANAGER(user_data),
	                        args != NULL ? lf_hook_event_get_double(args, "delta", 0.0) : 0.0);
}

/* --- install --- */

static void
build_flash(
	LfUiWindows  *w,
	LfUiFrame    *root,
	GError      **error
){
	guint k;

	for (k = 0; k < FLASH_STRIPS && (error == NULL || *error == NULL); k++) {
		g_autofree gchar *top = g_strdup_printf("HudDamageFlashTop%u", k);
		g_autofree gchar *bottom = g_strdup_printf("HudDamageFlashBottom%u", k);
		g_autofree gchar *left = g_strdup_printf("HudDamageFlashLeft%u", k);
		g_autofree gchar *right = g_strdup_printf("HudDamageFlashRight%u", k);
		gfloat depth = FLASH_DEPTH * (gfloat)(k + 1);
		LfUiFrame *strip;

		strip = fill(w, root, top, 0.75f, 0.02f, 0.02f, 0.0f, error);
		if (strip != NULL) {
			lf_ui_frame_set_point(strip, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, 0.0f, depth);
		}
		strip = fill(w, root, bottom, 0.75f, 0.02f, 0.02f, 0.0f, error);
		if (strip != NULL) {
			lf_ui_frame_set_point(strip, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_BOTTOM_LEFT, 0.0f, -depth);
			lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
		}
		strip = fill(w, root, left, 0.75f, 0.02f, 0.02f, 0.0f, error);
		if (strip != NULL) {
			lf_ui_frame_set_point(strip, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
			lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_LEFT, depth, 0.0f);
		}
		strip = fill(w, root, right, 0.75f, 0.02f, 0.02f, 0.0f, error);
		if (strip != NULL) {
			lf_ui_frame_set_point(strip, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_RIGHT, -depth, 0.0f);
			lf_ui_frame_set_point(strip, LF_UI_POINT_BOTTOM_RIGHT, NULL, LF_UI_POINT_BOTTOM_RIGHT, 0.0f, 0.0f);
		}
	}
}

gboolean
lf_ui_hud_pieces_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	PiecesState *state;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *piece;
	LfUiFrame *child;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (pieces_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_HUD_PIECES_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the HUD pieces are installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(PiecesState, 1);
	g_weak_ref_init(&state->session, session);
	state->pieces = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, piece_free);
	g_object_set_data_full(G_OBJECT(ui), PIECES_STATE_KEY, state, pieces_state_free);

	root = make(w, LF_N("Frame"), LF_UI_HUD_PIECES_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
	}

	/* --- the damage flash, under the rest --- */
	piece = make(w, LF_N("Frame"), "HudDamageFlash", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_all_points(piece, NULL);
		lf_ui_frame_hide(piece);
		build_flash(w, piece, &local);
	}

	/* --- the world tooltip --- */
	piece = make(w, LF_N("Frame"), "HudWorldTooltip", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, TOOLTIP_W, LINE_H * 3.0f);
		lf_ui_frame_hide(piece);
		fill(w, piece, "HudWorldTooltipBack", 0.0f, 0.0f, 0.0f, 0.42f, &local);
		text_line(w, piece, "HudWorldTooltipTitle", LF_UI_JUSTIFY_CENTER, &local);
		text_line(w, piece, "HudWorldTooltipAction", LF_UI_JUSTIFY_CENTER, &local);
		child = text_line(w, piece, "HudWorldTooltipDetail", LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.65f, 1.0f);
	}

	/* --- the quick-loot plaque --- */
	piece = make(w, LF_N("Frame"), "HudQuickLoot", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, LOOT_W, LINE_H * 9.0f);
		lf_ui_frame_hide(piece);
		fill(w, piece, "HudQuickLootBack", 0.06f, 0.05f, 0.04f, 0.78f, &local);
		child = fill(w, piece, "HudQuickLootSelect", 0.55f, 0.42f, 0.12f, 0.55f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(piece) + 1);
		child = text_line(w, piece, "HudQuickLootTitle", LF_UI_JUSTIFY_LEFT, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (i = 0; i < LF_QUICK_LOOT_ROWS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudQuickLootRow%u", i);

			text_line(w, piece, name, LF_UI_JUSTIFY_LEFT, &local);
		}
		child = text_line(w, piece, "HudQuickLootHint", LF_UI_JUSTIFY_LEFT, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.62f, 0.6f, 0.55f, 1.0f);
	}

	/* --- the target frame --- */
	piece = make(w, LF_N("Frame"), "HudTargetFrame", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, TARGET_W, LINE_H + 12.0f);
		lf_ui_frame_hide(piece);
		fill(w, piece, "HudTargetFrameBack", 0.05f, 0.04f, 0.04f, 0.72f, &local);
		child = text_line(w, piece, "HudTargetFrameName", LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 1.0f, 0.55f, 0.45f, 1.0f);
		/* M11 (U11.2): "Elite Orc", "Champion Orc: Swift, Fire aura" */
		child = text_line(w, piece, "HudTargetFrameBadge", LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL)
			lf_ui_frame_hide(child);
		child = fill(w, piece, "HudTargetFrameBarBack", 0.18f, 0.03f, 0.03f, 0.95f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(piece) + 1);
		child = fill(w, piece, "HudTargetFrameBar", 0.82f, 0.1f, 0.08f, 1.0f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(piece) + 2);
		/* tab targeting: the keys and the auto-attack state */
		child = text_line(w, piece, "HudTargetFrameHint", LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL)
			lf_ui_frame_hide(child);
	}

	/* --- tab targeting: the target-of-target and the focus --- */
	for (i = 0; i < 2 && local == NULL; i++) {
		const gchar *base = i == 0 ? "HudTargetOfTarget" : "HudFocusFrame";
		g_autofree gchar *back = g_strdup_printf("%sBack", base);
		g_autofree gchar *name = g_strdup_printf("%sName", base);
		g_autofree gchar *bar_back = g_strdup_printf("%sBarBack", base);
		g_autofree gchar *bar = g_strdup_printf("%sBar", base);

		piece = make(w, LF_N("Frame"), base, root, &local);
		if (piece == NULL)
			break;
		lf_ui_frame_set_size(piece, SMALL_W, LINE_H + 8.0f);
		lf_ui_frame_hide(piece);
		fill(w, piece, back, 0.05f, 0.04f, 0.04f, 0.66f, &local);
		text_line(w, piece, name, LF_UI_JUSTIFY_CENTER, &local);
		child = fill(w, piece, bar_back, 0.18f, 0.03f, 0.03f, 0.95f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(piece) + 1);
		child = fill(w, piece, bar, 0.82f, 0.1f, 0.08f, 1.0f, &local);
		if (child != NULL)
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(piece) + 2);
	}

	/* --- the pickup feed --- */
	piece = make(w, LF_N("Frame"), "HudPickupFeed", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, FEED_W, LINE_H * (gfloat)LF_PICKUP_FEED_ROWS);
		lf_ui_frame_hide(piece);
		for (i = 0; i < LF_PICKUP_FEED_ROWS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudPickupFeedRow%u", i);

			text_line(w, piece, name, LF_UI_JUSTIFY_RIGHT, &local);
		}
	}

	/* --- the hit numbers --- */
	piece = make(w, LF_N("Frame"), "HudHitNumbers", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_all_points(piece, NULL);
		lf_ui_frame_hide(piece);
		for (i = 0; i < LF_HIT_NUMBERS_MAX && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudHitNumber%u", i);

			text_line(w, piece, name, LF_UI_JUSTIFY_CENTER, &local);
		}
	}

	/* --- the mode wheel, above the rest of the HUD --- */
	piece = make(w, LF_N("Frame"), "HudModeWheel", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, WHEEL_SIZE, WHEEL_SIZE);
		lf_ui_frame_set_strata(piece, LF_UI_STRATA_HIGH);
		lf_ui_frame_hide(piece);
		child = text_line(w, piece, "HudModeWheelTitle", LF_UI_JUSTIFY_CENTER, &local);
		if (child != NULL) {
			/* under the wheel: the crosshair keeps the centre */
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_CENTER, 0.0f,
			                      WHEEL_RADIUS + WHEEL_ITEM_H);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		}
		for (i = 0; i < LF_INTERACTION_WHEEL_ITEMS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudModeWheelItem%u", i);
			g_autofree gchar *text = g_strdup_printf("HudModeWheelItem%uText", i);
			LfUiFrame *item;

			item = fill(w, piece, name, 0.08f, 0.07f, 0.06f, 0.78f, &local);
			if (item == NULL)
				break;
			lf_ui_frame_set_size(item, WHEEL_ITEM_W, WHEEL_ITEM_H);
			child = text_line(w, piece, text, LF_UI_JUSTIFY_CENTER, &local);
			if (child != NULL)
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(item) + 2);
		}
	}

	/* --- the layout editor --- */
	if (local == NULL)
		lf_ui_hud_layout_window_create(ui, session, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_HUD_PIECES_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), PIECES_STATE_KEY, NULL);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "HUD pieces: ");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, ui, NULL);
	return TRUE;
}

/* --- the view and queries --- */

void
lf_ui_hud_pieces_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
){
	PiecesState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(eye != NULL && target != NULL);

	state = pieces_state(ui);
	if (state == NULL)
		return;
	memcpy(state->eye, eye, sizeof(state->eye));
	memcpy(state->target, target, sizeof(state->target));
	state->fovy = fovy;
	state->view_valid = fovy > 0.0f;
}

gboolean
lf_ui_hud_pieces_get_piece_rect(
	LfUiManager *ui,
	const gchar *piece_id,
	LfUiRect    *out
){
	PiecesState *state;
	Piece *piece;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	state = pieces_state(ui);
	piece = state != NULL && piece_id != NULL ? (Piece *)g_hash_table_lookup(state->pieces, piece_id) : NULL;
	if (piece == NULL || !piece->rect_valid)
		return FALSE;
	*out = piece->rect;
	return TRUE;
}

gfloat
lf_ui_hud_pieces_get_flash_alpha(LfUiManager *ui)
{
	PiecesState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0.0f);
	state = pieces_state(ui);
	return state != NULL ? state->flash : 0.0f;
}

guint
lf_ui_hud_pieces_get_hit_numbers_shown(LfUiManager *ui)
{
	PiecesState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);
	state = pieces_state(ui);
	return state != NULL ? state->numbers_shown : 0;
}
