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
 *   HudNameplates    names and health over heads (ui.nameplates; V)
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
#include "ui/lf-ui-theme-private.h"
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
#define STATUS_W           (110.0f)
#define WHEEL_SIZE         (100.0f)
#define WHEEL_RADIUS       (32.0f)
#define WHEEL_ITEM_W       (40.0f)
#define WHEEL_ITEM_H       (13.0f)
#define FLASH_STRIPS       (3)
#define FLASH_DEPTH        (7.0f)
#define FLASH_ALPHA        (0.32f)
#define NUMBER_MARGIN      (4.0f)
#define NUMBER_SCALE       (1.5f)   /* numbers read at a glance: larger than text */
#define PLATE_W            (52.0f)  /* wide enough for a short name on 320x200 */
#define PLATE_BAR_H        (4.0f)

/* one layout piece's bookkeeping */
typedef struct {
	gboolean   rect_valid;
	LfUiRect   rect;          /* where the piece is, or was last laid out */
	gboolean   hid;           /* we hid the frame (the layout's hidden flag) */
	gboolean   faded;         /* we set its alpha to 0: dropped for room */
	gfloat     alpha;         /* its alpha before */
	gboolean   has_extent;    /* last measured size (the editor's preview) */
	gfloat     extent[3];     /* width, height, least height */
	gfloat     applied[2];    /* the shift we gave its anchors, in effect */
	gfloat     anchor[2];     /* its first anchor's offset after that shift */
} Piece;

/* a piece drawn outside the frames (lf_ui_hud_pieces_claim()) */
typedef struct {
	guint64    stamp;         /* the layout pass of the last claim */
	gfloat     extent[3];     /* width, height, least height (canvas units) */
} Slot;

typedef struct {
	GWeakRef    session;
	GHashTable *pieces;       /* id -> Piece * */
	gboolean    view_valid;
	gfloat      eye[3];
	gfloat      target[3];
	gfloat      fovy;
	gfloat      flash;
	guint       numbers_shown;
	GHashTable *slots;        /* id -> Slot * */
	guint64     pass;         /* layout passes so far */
	gboolean    preview;      /* every piece with a size laid out */
	gulong      laid_out_id;
	gboolean    in_pass;
	guint       loot_rows;    /* the plaque's rows the layout leaves room for (0: all) */
	gfloat      loot_size[3]; /* its width, full height and least height (2 rows) */
} PiecesState;

static void
piece_free(gpointer data)
{
	Piece *piece;

	piece = (Piece *)data;
	g_free(piece);
}

static void
pieces_state_free(gpointer data)
{
	PiecesState *state;

	state = (PiecesState *)data;
	g_weak_ref_clear(&state->session);
	g_hash_table_unref(state->pieces);
	g_hash_table_unref(state->slots);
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
		const LfUiThemePalette *theme;
		const gchar *key;
		LfUiFrame *action;
		const gfloat *ink;

		/* the activate key's label, as the action bars show keys */
		theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
		keys = lf_key_bindings_get_for_session(session);
		key = keys != NULL ? pad_or_key(ui, keys, "activate") : NULL;
		label = key != NULL ? lf_controller_ui_key_label(ui, key, FALSE) : NULL;
		text = label != NULL ? g_strdup_printf("%s  %s", label, tooltip->action) : g_strdup(tooltip->action);
		action = part(ui, "HudWorldTooltipAction", LF_TYPE_UI_FONT_STRING);
		set_text(action, text, scale);
		if (action != NULL) {
			ink = tooltip->in_reach ? theme->text : theme->text_muted;
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(action), ink[0], ink[1], ink[2], 1.0f);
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
	PiecesState *state;
	guint first;
	guint count;
	guint rows;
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

	/* --- the rows around the selection: as many as the HUD layout
	 * leaves room for (all, or at least two), the selection kept in --- */
	first = lf_quick_loot_get_first_row(loot);
	selected = lf_quick_loot_get_selected(loot);
	state = pieces_state(ui);
	rows = state != NULL && state->loot_rows > 0 ? CLAMP(state->loot_rows, 2u, (guint)LF_QUICK_LOOT_ROWS)
	                                              : (guint)LF_QUICK_LOOT_ROWS;
	if (selected >= 0 && (guint)selected >= first + rows)
		first = (guint)selected - rows + 1u;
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
		if (index >= count || i >= rows) {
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
	/* what the layout is asked for: every row, or two at least */
	if (state != NULL) {
		gfloat lines;

		lines = (gfloat)MIN(count, (guint)LF_QUICK_LOOT_ROWS);
		state->loot_size[0] = width;
		state->loot_size[1] = y + (lines - (gfloat)MIN(MIN(count - first, count), rows)) * LINE_H * scale;
		state->loot_size[2] = MIN(state->loot_size[1], 2.0f + LINE_H * scale + 1.0f + 2.0f * LINE_H * scale +
		                                                LINE_H * scale + 4.0f);
	}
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
		if (part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING) != NULL) {
			const LfUiThemePalette *theme;

			theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(part(ui, "HudTargetFrameName", LF_TYPE_UI_FONT_STRING)),
			                            theme->hostile[0], theme->hostile[1], theme->hostile[2], 1.0f);
		}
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

/* the colour of a unit's name, from the active UI theme */
static void
unit_color(
	const LfTargetUnit *unit,
	gfloat             *rgb
){
	const LfUiThemePalette *theme;
	const gfloat *src;

	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	switch (unit->reaction) {
	case LF_TARGET_REACTION_HOSTILE:
		src = theme->hostile;
		break;
	case LF_TARGET_REACTION_FRIENDLY:
		src = theme->friendly;
		break;
	case LF_TARGET_REACTION_NEUTRAL:
	default:
		src = theme->neutral;
		break;
	}
	memcpy(rgb, src, sizeof(gfloat) * 3);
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

/* --- the status: the respawn penalty and the supply cooldown (G9) --- */

static void
update_status(
	LfUiManager *ui,
	LfSession   *session,
	gboolean     free_view,
	gfloat       scale
){
	g_autofree gchar *penalty = NULL;
	g_autofree gchar *supply = NULL;
	LfCombatFeel *feel;
	LfUiFrame *root;
	LfUiFrame *row;
	gdouble left;
	gint attributes;

	root = part(ui, "HudStatus", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	feel = session != NULL ? lf_combat_feel_get_for_session(session) : NULL;
	if (feel == NULL || !free_view) {
		set_shown(root, FALSE);
		return;
	}

	/* --- the respawn penalty: "Weakened 4:12 (-8)" --- */
	attributes = 0;
	left = lf_combat_feel_get_debuff_remaining(feel, &attributes);
	if (left > 0.0)
		penalty = g_strdup_printf(LF_TR("Weakened %d:%02d (-%d)"), (gint)left / 60, (gint)left % 60, attributes);

	/* --- the supply cooldown: "Supplies in 9s" --- */
	left = lf_combat_feel_get_cooldown(feel, NULL);
	if (left > 0.0)
		supply = g_strdup_printf(LF_TR("Supplies in %ds"), (gint)ceil(left));

	if (penalty == NULL && supply == NULL) {
		set_shown(root, FALSE);
		return;
	}
	lf_ui_frame_set_size(root, STATUS_W * scale, LINE_H * scale * 2.0f);
	row = partf(ui, LF_TYPE_UI_FONT_STRING, "HudStatusRow", 0);
	set_text(row, penalty, scale);
	place_line(row, 0.0f, 0.0f, STATUS_W * scale, scale);
	if (row != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.95f, 0.5f, 0.45f, 1.0f);
	row = partf(ui, LF_TYPE_UI_FONT_STRING, "HudStatusRow", 1);
	set_text(row, supply, scale);
	place_line(row, 0.0f, LINE_H * scale, STATUS_W * scale, scale);
	if (row != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(row), 0.6f, 0.85f, 0.95f, 1.0f);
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

/* --- nameplates: a name and a health bar over each head --- */

static void
update_nameplates(
	LfUiManager *ui,
	PiecesState *state,
	LfSession   *session,
	gboolean     free_view,
	gfloat       scale
){
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LfNameplate plates[LF_NAMEPLATES_MAX];
	const LfUiThemePalette *theme;
	LfUiFrame *root;
	LfNameplateMode mode;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat width;
	guint count;
	guint shown;
	guint i;

	root = part(ui, "HudNameplates", LF_TYPE_UI_FRAME);
	if (root == NULL)
		return;
	mode = LF_NAMEPLATE_MODE_OFF;
	g_object_get(lf_ui_manager_get_config(ui), "ui-nameplates", &mode, NULL);
	/* a window, a missing view or off: the pool stays hidden */
	if (mode == LF_NAMEPLATE_MODE_OFF || session == NULL || !free_view || !state->view_valid) {
		set_shown(root, FALSE);
		return;
	}
	count = lf_nameplates_collect(lf_session_get_entities(session), lf_session_get_npcs(session),
	                              state->eye, mode, plates, LF_NAMEPLATES_MAX);
	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	width = PLATE_W * scale;
	shown = 0;
	for (i = 0; i < LF_NAMEPLATES_MAX; i++) {
		g_autofree gchar *name_id = NULL;
		g_autofree gchar *back_id = NULL;
		g_autofree gchar *bar_id = NULL;
		LrgWaypointIndicator ind;
		LfUiFrame *plate;
		LfUiFrame *name;
		LfUiFrame *back;
		LfUiFrame *bar;
		const gchar *label;
		const gfloat *rgb;
		gfloat head[3];
		gfloat bar_w;

		name_id = g_strdup_printf("HudNameplate%uName", i);
		back_id = g_strdup_printf("HudNameplate%uBarBack", i);
		bar_id = g_strdup_printf("HudNameplate%uBar", i);
		plate = partf(ui, LF_TYPE_UI_FRAME, "HudNameplate", i);
		name = part(ui, name_id, LF_TYPE_UI_FONT_STRING);
		back = part(ui, back_id, LF_TYPE_UI_TEXTURE);
		bar = part(ui, bar_id, LF_TYPE_UI_TEXTURE);
		if (i >= count || plate == NULL) {
			set_shown(plate, FALSE);
			set_text(name, NULL, scale);
			continue;
		}
		/* the plate's bottom sits on the head, above the hit numbers */
		head[0] = plates[i].feet[0];
		head[1] = plates[i].feet[1] + LF_NAMEPLATES_HEAD_HEIGHT;
		head[2] = plates[i].feet[2];
		if (!lrg_waypoint_indicator_compute(&ind, state->eye, state->target, up, state->fovy,
		                                    canvas_w, canvas_h, NUMBER_MARGIN, head) ||
		    !ind.on_screen) {
			set_shown(plate, FALSE);
			set_text(name, NULL, scale);
			continue;
		}
		if (plates[i].name != NULL && plates[i].name[0] != '\0')
			label = plates[i].name;
		else if (plates[i].health < 0.0f)
			label = LF_TR("Person");
		else if (plates[i].hostile)
			label = LF_TR("Foe");
		else
			label = LF_TR("Ally");
		lf_ui_frame_clear_all_points(plate);
		lf_ui_frame_set_size(plate, width, LINE_H * scale + PLATE_BAR_H);
		lf_ui_frame_set_point(plate, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_TOP_LEFT, ind.x, ind.y);
		set_text(name, label, scale);
		place_line(name, 0.0f, 0.0f, width, scale);
		rgb = plates[i].hostile ? theme->hostile : theme->friendly;
		if (name != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(name), rgb[0], rgb[1], rgb[2], 1.0f);
		/* a townsperson has no combat health: the name alone */
		if (plates[i].health < 0.0f) {
			set_shown(back, FALSE);
			set_shown(bar, FALSE);
		} else {
			lf_ui_win_place(back, 2.0f, LINE_H * scale, width - 4.0f, PLATE_BAR_H);
			if (back != NULL)
				lf_ui_texture_set_color(LF_UI_TEXTURE(back), theme->health[0] * 0.25f,
				                        theme->health[1] * 0.25f, theme->health[2] * 0.25f, 0.95f);
			set_shown(back, TRUE);
			bar_w = (width - 4.0f) * CLAMP(plates[i].health, 0.0f, 1.0f);
			if (bar_w < 1.0f) {
				set_shown(bar, FALSE);
			} else {
				lf_ui_win_place(bar, 2.0f, LINE_H * scale, bar_w, PLATE_BAR_H);
				if (bar != NULL)
					lf_ui_texture_set_color(LF_UI_TEXTURE(bar), theme->health[0], theme->health[1],
					                        theme->health[2], 1.0f);
				set_shown(bar, TRUE);
			}
		}
		set_shown(plate, TRUE);
		shown++;
	}
	lf_nameplates_clear(plates, count);
	set_shown(root, shown > 0);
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
		if ((gint)i == selected) {
			const LfUiThemePalette *theme;

			theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
			lf_ui_texture_set_color(LF_UI_TEXTURE(item), theme->accent[0], theme->accent[1],
			                        theme->accent[2], 0.92f);
		} else {
			const LfUiThemePalette *theme;

			theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
			lf_ui_texture_set_color(LF_UI_TEXTURE(item), theme->body_bottom[0], theme->body_bottom[1],
			                        theme->body_bottom[2], 0.78f);
		}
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

/* the classic skin keeps Daggerfall's places; modern and plus are an MMO's */
static LfHudArrangement
arrangement_for(LfUiManager *ui)
{
	gint skin;

	skin = LF_UI_SKIN_KIND_CLASSIC;
	if (lf_ui_manager_get_config(ui) != NULL)
		g_object_get(lf_ui_manager_get_config(ui), "ui-skin", &skin, NULL);
	return skin == LF_UI_SKIN_KIND_CLASSIC ? LF_HUD_ARRANGEMENT_CLASSIC : LF_HUD_ARRANGEMENT_MODERN;
}

/* grows @acc (valid or not yet) by @r */
static void
rect_union(
	LfUiRect       *acc,
	gboolean       *valid,
	const LfUiRect *r
){
	gfloat right;
	gfloat bottom;

	if (!*valid) {
		*acc = *r;
		*valid = TRUE;
		return;
	}
	right = MAX(acc->x + acc->width, r->x + r->width);
	bottom = MAX(acc->y + acc->height, r->y + r->height);
	acc->x = MIN(acc->x, r->x);
	acc->y = MIN(acc->y, r->y);
	acc->width = right - acc->x;
	acc->height = bottom - acc->y;
}

/* what @frame and its shown descendants draw (plain frames draw nothing) */
static void
content_walk(
	LfUiFrame *frame,
	LfUiRect  *acc,
	gboolean  *valid
){
	LfUiRect rect;
	guint n;
	guint i;

	if (!lf_ui_frame_is_shown(frame))
		return;
	if ((LF_IS_UI_TEXTURE(frame) || LF_IS_UI_FONT_STRING(frame) || LF_IS_UI_BUTTON(frame)) &&
	    lf_ui_frame_get_rect(frame, &rect) && rect.width > 0.0f && rect.height > 0.0f) {
		if (!LF_IS_UI_FONT_STRING(frame) || lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame)) != NULL)
			rect_union(acc, valid, &rect);
	}
	n = lf_ui_frame_get_child_count(frame);
	for (i = 0; i < n; i++)
		content_walk(lf_ui_frame_get_child(frame, i), acc, valid);
}

/*
 * piece_content:
 * The rectangle a shown piece covers: the action bars' union, else
 * whatever its frame tree draws.  FALSE for a hidden or empty piece.
 */
static gboolean
piece_content(
	LfUiManager *ui,
	const gchar *id,
	LfUiFrame   *frame,
	LfUiRect    *out
){
	gboolean valid;

	if (!lf_ui_frame_is_visible(frame))
		return FALSE;
	if (g_strcmp0(id, "action-bars") == 0)
		return lf_ui_action_bars_get_bounds(ui, out);
	valid = FALSE;
	content_walk(frame, out, &valid);
	return valid && out->width > 0.0f && out->height > 0.0f;
}

/*
 * shift_in_effect:
 * Whether the shift this pass gave @frame's anchors is still there (its
 * module did not place it again since); forgets it otherwise.
 */
static void
shift_in_effect(
	Piece     *piece,
	LfUiFrame *frame
){
	gfloat x;
	gfloat y;

	if (piece->applied[0] == 0.0f && piece->applied[1] == 0.0f)
		return;
	if (lf_ui_frame_get_point_count(frame) > 0) {
		lf_ui_frame_get_point(frame, 0, NULL, NULL, NULL, &x, &y);
		if (fabsf(x - piece->anchor[0]) < 0.01f && fabsf(y - piece->anchor[1]) < 0.01f)
			return;
	}
	piece->applied[0] = 0.0f;
	piece->applied[1] = 0.0f;
}

/* moves every anchor of @frame by (@dx, @dy) */
static void
shift_anchors(
	LfUiFrame *frame,
	gfloat     dx,
	gfloat     dy
){
	guint n;
	guint i;

	n = lf_ui_frame_get_point_count(frame);
	for (i = 0; i < n; i++) {
		LfUiFrame *relative;
		LfUiPoint point;
		LfUiPoint relative_point;
		gfloat x;
		gfloat y;

		relative = NULL;
		lf_ui_frame_get_point(frame, i, &point, &relative, &relative_point, &x, &y);
		lf_ui_frame_set_point(frame, point, relative, relative_point, x + dx, y + dy);
	}
}

/* a piece dropped for room is faded out (its module keeps showing it,
 * so its own updates run); it comes back with the alpha it had */
static void
set_faded(
	Piece     *piece,
	LfUiFrame *frame,
	gboolean   faded
){
	if (frame == NULL || piece->faded == faded)
		return;
	if (faded) {
		piece->alpha = lf_ui_frame_get_alpha(frame);
		lf_ui_frame_set_alpha(frame, 0.0f);
	} else if (lf_ui_frame_get_alpha(frame) <= 0.0f) {
		lf_ui_frame_set_alpha(frame, piece->alpha);
	}
	piece->faded = faded;
}

/*
 * measure:
 * Hands every piece's extent to the layout: a raw piece's last claim
 * (fresh: claimed this pass or the one before), a frame piece's drawn
 * rectangle.  In preview (the editor, tests) a piece not shown now
 * takes its last measured size.
 */
static void
measure(
	LfUiManager      *ui,
	PiecesState      *state,
	LfHudLayout      *layout,
	LfHudArrangement  arrangement,
	gchar           **ids
){
	guint i;

	lf_hud_layout_clear_extents(layout);
	for (i = 0; ids[i] != NULL; i++) {
		LfUiFrame *frame;
		Piece *piece;
		Slot *slot;
		LfUiRect rect;

		piece = piece_for(state, ids[i]);
		if (lf_hud_layout_get_region(layout, ids[i], arrangement) == LF_HUD_REGION_OVERLAY)
			continue;
		slot = (Slot *)g_hash_table_lookup(state->slots, ids[i]);
		frame = lf_ui_manager_get_frame(ui, lf_hud_layout_get_frame_name(layout, ids[i]));
		if (slot != NULL && frame == NULL) {
			if (slot->stamp + 4u > state->pass || state->preview)
				lf_hud_layout_set_extent(layout, ids[i], TRUE, slot->extent[0], slot->extent[1],
				                         slot->extent[2]);
			continue;
		}
		if (frame == NULL)
			continue;
		if (piece_content(ui, ids[i], frame, &rect)) {
			piece->has_extent = TRUE;
			piece->extent[0] = rect.width;
			piece->extent[1] = rect.height;
			piece->extent[2] = rect.height;
			/* the plaque asks for all its rows and can do with two */
			if (g_strcmp0(ids[i], "quick-loot") == 0 && state->loot_size[1] > 0.0f) {
				piece->extent[0] = state->loot_size[0];
				piece->extent[1] = state->loot_size[1];
				piece->extent[2] = state->loot_size[2];
				lf_hud_layout_set_extent(layout, ids[i], TRUE, piece->extent[0], piece->extent[1],
				                         piece->extent[2]);
				continue;
			}
			/* a piece its module keeps in place: where the module has it
			 * (less any shift a placement of the player's gave it, so a
			 * reset brings it back); the others keep clear */
			if (lf_hud_layout_get_region(layout, ids[i], arrangement) == LF_HUD_REGION_NONE &&
			    !lf_hud_layout_is_placed(layout, ids[i])) {
				if (g_strcmp0(ids[i], "action-bars") != 0)
					shift_in_effect(piece, frame);
				lf_hud_layout_set_extent_at(layout, ids[i], TRUE, rect.x - piece->applied[0],
				                            rect.y - piece->applied[1], rect.width, rect.height);
			}
			else
				lf_hud_layout_set_extent(layout, ids[i], TRUE, rect.width, rect.height, rect.height);
		} else if (state->preview && piece->has_extent) {
			lf_hud_layout_set_extent(layout, ids[i], TRUE, piece->extent[0], piece->extent[1],
			                         piece->extent[2]);
		}
	}
}

/*
 * apply_layout:
 * The HUD layout's pass, run when the manager has laid out every frame
 * (LfUiManager::laid-out, so after every module's update): measure the
 * pieces, solve the regions (lf_hud_layout_solve()), move each shown
 * piece by the difference between where it drew and where it belongs
 * (its own anchors shifted; the action bars by their offset), fade the
 * ones dropped for room, then resolve again when anything moved.  The
 * mode wheel, an overlay, keeps its anchor.  The editor's boxes are the
 * solved rectangles (in the editor every piece known is laid out, as a
 * preview).
 */
static void
apply_layout(
	LfUiManager *ui,
	PiecesState *state,
	LfHud       *hud
){
	g_auto(GStrv) ids = NULL;
	LfHudArrangement arrangement;
	LfHudLayout *layout;
	gboolean moved;
	gboolean editing;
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
	state->pass++;
	arrangement = arrangement_for(ui);
	editing = lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_HUD_LAYOUT);
	{
		gboolean saved;

		saved = state->preview;
		state->preview = saved || editing;
		measure(ui, state, layout, arrangement, ids);
		state->preview = saved;
	}
	lf_hud_layout_solve(layout, arrangement, canvas_w, canvas_h);
	/* the plaque's rows for its next update: what fits the height it got */
	{
		gfloat h;
		gfloat text_scale;

		text_scale = lf_ui_hud_pieces_get_text_pixels(ui) / MAX(lf_ui_manager_get_canvas_scale(ui), 0.01f);
		state->loot_rows = 0;
		if (lf_hud_layout_get_solved(layout, "quick-loot", NULL, NULL, NULL, &h) &&
		    state->loot_size[1] > 0.0f && h < state->loot_size[1] - 0.01f)
			state->loot_rows = (guint)MAX(2.0f, floorf((h - 2.0f - 1.0f - 4.0f) / (LINE_H * text_scale)) - 2.0f);
	}

	moved = FALSE;
	for (i = 0; ids[i] != NULL; i++) {
		LfUiFrame *frame;
		Piece *piece;
		LfUiRect rect;
		gfloat x;
		gfloat y;
		gfloat width;
		gfloat height;

		frame = lf_ui_manager_get_frame(ui, lf_hud_layout_get_frame_name(layout, ids[i]));
		piece = piece_for(state, ids[i]);

		if (lf_hud_layout_get_solved(layout, ids[i], &x, &y, &width, &height)) {
			piece->rect.x = x;
			piece->rect.y = y;
			piece->rect.width = width;
			piece->rect.height = height;
			piece->rect_valid = TRUE;
			if (!lf_hud_layout_is_modified(layout, ids[i]))
				lf_hud_layout_learn_default(layout, ids[i], x, y, width, height, canvas_w, canvas_h);
			set_faded(piece, frame, FALSE);
			if (frame != NULL && piece_content(ui, ids[i], frame, &rect) &&
			    (fabsf(x - rect.x) > 0.01f || fabsf(y - rect.y) > 0.01f)) {
				if (g_strcmp0(ids[i], "action-bars") == 0) {
					gfloat dx;
					gfloat dy;

					lf_ui_action_bars_get_offset(ui, &dx, &dy);
					lf_ui_action_bars_set_offset(ui, dx + x - rect.x, dy + y - rect.y);
				} else {
					/* the shift in effect, kept to find the module's own place */
					shift_in_effect(piece, frame);
					shift_anchors(frame, x - rect.x, y - rect.y);
					piece->applied[0] += x - rect.x;
					piece->applied[1] += y - rect.y;
					if (lf_ui_frame_get_point_count(frame) > 0)
						lf_ui_frame_get_point(frame, 0, NULL, NULL, NULL, &piece->anchor[0], &piece->anchor[1]);
				}
				moved = TRUE;
			}
		} else if (lf_hud_layout_is_dropped(layout, ids[i]) && !editing) {
			set_faded(piece, frame, TRUE);
		} else if (lf_hud_layout_get_region(layout, ids[i], arrangement) == LF_HUD_REGION_OVERLAY &&
		           frame != NULL && lf_ui_frame_get_rect(frame, &rect)) {
			piece->rect = rect;
			piece->rect_valid = TRUE;
		}

		/* --- hidden by the player, after the module showed it --- */
		if (frame == NULL)
			continue;
		if (lf_hud_layout_get_hidden(layout, ids[i])) {
			if (lf_ui_frame_is_shown(frame)) {
				lf_ui_frame_hide(frame);
				moved = TRUE;
			}
			piece->hid = TRUE;
		} else if (piece->hid) {
			/* the layout's own pieces show themselves in their update */
			if (!lf_hud_layout_is_placed(layout, ids[i]))
				lf_ui_frame_show(frame);
			piece->hid = FALSE;
		}
	}
	if (moved)
		lf_ui_manager_resolve(ui);
}

/* LfUiManager::laid-out: the HUD layout's pass */
static void
on_laid_out(
	LfUiManager *ui,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	PiecesState *state;

	(void)user_data;
	state = pieces_state(ui);
	if (state == NULL || state->in_pass)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (session == NULL)
		return;
	state->in_pass = TRUE;
	apply_layout(ui, state, lf_hud_get_for_session(session));
	state->in_pass = FALSE;
}

/* the layout's own pieces without an anchor yet get their default one;
 * the mode wheel (an overlay) is placed by its anchor every frame */
static void
anchor_placed(
	LfUiManager *ui,
	LfHud       *hud
){
	g_auto(GStrv) ids = NULL;
	LfHudLayout *layout;
	guint i;

	if (hud == NULL)
		return;
	layout = lf_hud_get_layout(hud);
	ids = lf_hud_layout_get_pieces(layout);
	for (i = 0; ids[i] != NULL; i++) {
		LfUiFrame *frame;
		gint anchor;
		gfloat x;
		gfloat y;

		if (!lf_hud_layout_is_placed(layout, ids[i]))
			continue;
		frame = lf_ui_manager_get_frame(ui, lf_hud_layout_get_frame_name(layout, ids[i]));
		if (frame == NULL)
			continue;
		if (lf_ui_frame_get_point_count(frame) > 0 &&
		    lf_hud_layout_get_region(layout, ids[i], arrangement_for(ui)) != LF_HUD_REGION_OVERLAY &&
		    lf_hud_layout_get_region(layout, ids[i], arrangement_for(ui)) != LF_HUD_REGION_NONE)
			continue;
		lf_hud_layout_get_position(layout, ids[i], &anchor, &x, &y);
		lf_ui_frame_clear_all_points(frame);
		lf_ui_frame_set_point(frame, (LfUiPoint)anchor, NULL, (LfUiPoint)anchor, x, y);
	}
}

/* backs, bars and titles follow ui.theme; later updates override names */
static void
paint_theme_chrome(LfUiManager *ui)
{
	const LfUiThemePalette *theme;

	theme = lf_ui_theme_get_palette(lf_ui_theme_get_active());
	if (part(ui, "HudQuickLootSelect", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part(ui, "HudQuickLootSelect", LF_TYPE_UI_TEXTURE)),
		                        theme->accent[0], theme->accent[1], theme->accent[2], 0.55f);
	if (part(ui, "HudQuickLootTitle", LF_TYPE_UI_FONT_STRING) != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part(ui, "HudQuickLootTitle", LF_TYPE_UI_FONT_STRING)),
		                            theme->accent[0], theme->accent[1], theme->accent[2], 1.0f);
	if (part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part(ui, "HudTargetFrameBarBack", LF_TYPE_UI_TEXTURE)),
		                        theme->health[0] * 0.25f, theme->health[1] * 0.25f,
		                        theme->health[2] * 0.25f, 0.95f);
	if (part(ui, "HudTargetFrameBar", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part(ui, "HudTargetFrameBar", LF_TYPE_UI_TEXTURE)),
		                        theme->health[0], theme->health[1], theme->health[2], 1.0f);
	if (part(ui, "HudTargetOfTargetBar", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part(ui, "HudTargetOfTargetBar", LF_TYPE_UI_TEXTURE)),
		                        theme->health[0], theme->health[1], theme->health[2], 1.0f);
	if (part(ui, "HudFocusFrameBar", LF_TYPE_UI_TEXTURE) != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(part(ui, "HudFocusFrameBar", LF_TYPE_UI_TEXTURE)),
		                        theme->health[0], theme->health[1], theme->health[2], 1.0f);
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

	paint_theme_chrome(ui);
	update_tooltip(ui, session, hud, free_view, scale);
	update_quick_loot(ui, session, hud, free_view, scale);
	/* tab targeting: the targeting's frames, else the look rule's */
	if (!update_tab_frames(ui, session, hud, free_view, scale))
		update_target(ui, hud, free_view, scale);
	update_feed(ui, hud, free_view, scale);
	update_status(ui, session, free_view, scale);
	update_numbers(ui, state, hud, free_view, scale);
	update_nameplates(ui, state, session, free_view, scale);
	update_flash(ui, state, hud);
	update_wheel(ui, hud, scale);
	anchor_placed(ui, hud);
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
	state->slots = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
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

	/* --- the status: the respawn penalty and the supply cooldown (G9) --- */
	piece = make(w, LF_N("Frame"), "HudStatus", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_size(piece, STATUS_W, LINE_H * 2.0f);
		lf_ui_frame_hide(piece);
		for (i = 0; i < 2 && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudStatusRow%u", i);

			text_line(w, piece, name, LF_UI_JUSTIFY_LEFT, &local);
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

	/* --- nameplates: one slot per plate, hidden until V asks for them --- */
	piece = make(w, LF_N("Frame"), "HudNameplates", root, &local);
	if (piece != NULL) {
		lf_ui_frame_set_all_points(piece, NULL);
		lf_ui_frame_hide(piece);
		for (i = 0; i < LF_NAMEPLATES_MAX && local == NULL; i++) {
			g_autofree gchar *slot = NULL;
			g_autofree gchar *name = NULL;
			g_autofree gchar *back = NULL;
			g_autofree gchar *bar = NULL;
			LfUiFrame *slot_frame;
			LfUiFrame *child;

			slot = g_strdup_printf("HudNameplate%u", i);
			name = g_strdup_printf("HudNameplate%uName", i);
			back = g_strdup_printf("HudNameplate%uBarBack", i);
			bar = g_strdup_printf("HudNameplate%uBar", i);
			slot_frame = make(w, LF_N("Frame"), slot, piece, &local);
			if (slot_frame == NULL)
				break;
			lf_ui_frame_hide(slot_frame);
			text_line(w, slot_frame, name, LF_UI_JUSTIFY_CENTER, &local);
			child = fill(w, slot_frame, back, 0.18f, 0.03f, 0.03f, 0.95f, &local);
			if (child != NULL)
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(slot_frame) + 1);
			child = fill(w, slot_frame, bar, 0.82f, 0.1f, 0.08f, 1.0f, &local);
			if (child != NULL)
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(slot_frame) + 2);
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
	/* the HUD layout's pass runs once the manager laid every frame out */
	state->laid_out_id = g_signal_connect(ui, "laid-out", G_CALLBACK(on_laid_out), NULL);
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

gboolean
lf_ui_hud_pieces_claim(
	LfUiManager *ui,
	const gchar *piece_id,
	gfloat       width,
	gfloat       height,
	gfloat       min_height,
	LfUiRect    *out
){
	PiecesState *state;
	Slot *slot;
	Piece *piece;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(piece_id != NULL, FALSE);

	state = pieces_state(ui);
	if (state == NULL || !(width > 0.0f) || !(height > 0.0f))
		return FALSE;
	slot = (Slot *)g_hash_table_lookup(state->slots, piece_id);
	if (slot == NULL) {
		slot = g_new0(Slot, 1);
		g_hash_table_insert(state->slots, g_strdup(piece_id), slot);
	}
	slot->stamp = state->pass;
	slot->extent[0] = width;
	slot->extent[1] = height;
	slot->extent[2] = min_height > 0.0f ? MIN(min_height, height) : height;
	piece = (Piece *)g_hash_table_lookup(state->pieces, piece_id);
	/* laid out by the last pass, at this size or shrunk */
	{
		g_autoptr(LfSession) session = NULL;
		LfHud *hud;

		session = (LfSession *)g_weak_ref_get(&state->session);
		hud = session != NULL ? lf_hud_get_for_session(session) : NULL;
		if (hud == NULL || piece == NULL || !piece->rect_valid ||
		    !lf_hud_layout_get_solved(lf_hud_get_layout(hud), piece_id, NULL, NULL, NULL, NULL))
			return FALSE;
	}
	if (out != NULL)
		*out = piece->rect;
	return TRUE;
}

void
lf_ui_hud_pieces_set_preview(
	LfUiManager *ui,
	gboolean     preview
){
	PiecesState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	state = pieces_state(ui);
	if (state != NULL)
		state->preview = preview != FALSE;
}

gboolean
lf_ui_hud_pieces_is_laid_out(
	LfUiManager *ui,
	const gchar *piece_id
){
	g_autoptr(LfSession) session = NULL;
	PiecesState *state;
	LfHud *hud;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	state = pieces_state(ui);
	if (state == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	hud = session != NULL ? lf_hud_get_for_session(session) : NULL;
	return hud != NULL && lf_hud_layout_get_solved(lf_hud_get_layout(hud), piece_id, NULL, NULL, NULL, NULL);
}

gfloat
lf_ui_hud_pieces_get_text_pixels(LfUiManager *ui)
{
	gdouble text_scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 1.0f);

	text_scale = 1.0;
	if (lf_ui_manager_get_config(ui) != NULL)
		g_object_get(lf_ui_manager_get_config(ui), "ui-hud-text-scale", &text_scale, NULL);
	return lf_ui_manager_get_canvas_scale(ui) * (gfloat)text_scale;
}

gboolean
lf_ui_hud_pieces_claim_pixels(
	LfUiManager *ui,
	const gchar *piece_id,
	gint         width,
	gint         height,
	gint         min_height,
	gint        *x,
	gint        *y,
	gint        *out_height
){
	LfUiRect rect;
	gfloat scale;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	scale = lf_ui_manager_get_canvas_scale(ui);
	if (!(scale > 0.0f) ||
	    !lf_ui_hud_pieces_claim(ui, piece_id, (gfloat)width / scale, (gfloat)height / scale,
	                            (gfloat)MAX(min_height, 0) / scale, &rect))
		return FALSE;
	if (x != NULL)
		*x = (gint)floorf(rect.x * scale + 0.5f);
	if (y != NULL)
		*y = (gint)floorf(rect.y * scale + 0.5f);
	if (out_height != NULL)
		*out_height = MIN(height, (gint)floorf(rect.height * scale + 0.5f));
	return TRUE;
}

gboolean
lf_ui_hud_pieces_draw_line(
	LfUiManager    *ui,
	const gchar    *piece_id,
	const gchar    *text,
	gfloat          size,
	guint32         back,
	guint32         ink
){
	GrlColor shadow = { 0, 0, 0, 200 };
	GrlColor back_colour;
	GrlColor ink_colour;
	gint font;
	gint pad;
	gint text_w;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	back_colour.r = (guint8)(back >> 24);
	back_colour.g = (guint8)(back >> 16);
	back_colour.b = (guint8)(back >> 8);
	back_colour.a = (guint8)back;
	ink_colour.r = (guint8)(ink >> 24);
	ink_colour.g = (guint8)(ink >> 16);
	ink_colour.b = (guint8)(ink >> 8);
	ink_colour.a = (guint8)ink;
	if (text == NULL || *text == '\0')
		return FALSE;
	font = MAX(10, (gint)(size * lf_ui_hud_pieces_get_text_pixels(ui) + 0.5f));
	pad = MAX(2, font / 4);
	text_w = grl_measure_text(text, font);
	if (!lf_ui_hud_pieces_claim_pixels(ui, piece_id, text_w + 2 * pad, font + 2 * pad, 0, &x, &y, NULL))
		return FALSE;
	if (back != 0)
		grl_draw_rectangle(x, y, text_w + 2 * pad, font + 2 * pad, &back_colour);
	grl_draw_text(text, x + pad + 1, y + pad + 1, font, &shadow);
	grl_draw_text(text, x + pad, y + pad, font, &ink_colour);
	return TRUE;
}
