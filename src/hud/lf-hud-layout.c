/*
 * lf-hud-layout.c - where the HUD's pieces sit, and the file that keeps it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  An LrgHudLayout plus, per piece, its frame name and
 * whether the layout places it.  Every mutator the player reaches saves
 * the file afterwards (learning defaults does not).
 */

#include "librefall.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

typedef struct {
	gchar       *id;          /* the table's key (owned here) */
	gchar       *frame;
	gboolean     placed;
	guint        index;       /* registration order: ties */

	/* the flow (lf_hud_layout_set_flow()) */
	LfHudRegion  region[2];   /* by LfHudArrangement */
	gint         order;
	gint         priority;

	/* this frame's extent (lf_hud_layout_set_extent()) */
	gboolean     has_extent;
	gboolean     shown;
	gfloat       width;
	gfloat       height;
	gfloat       min_height;
	gboolean     at_valid;    /* lf_hud_layout_set_extent_at(): where it is */
	gfloat       at[2];

	/* the last solve */
	gboolean     solved;
	gboolean     dropped;
	gboolean     shrunk;
	gfloat       rect[4];     /* x, y, w, h */
} Piece;

/* a region's box and direction (fractions of the canvas, canvas units) */
typedef struct {
	gfloat box[4];      /* x0, y0, x1, y1 as fractions */
	gint   align;       /* -1 left edge at the edge, 0 centred on it, 1 right edge at it */
	gfloat edge;        /* the x (fraction) the pieces align to */
	gfloat edge_offset; /* plus canvas units (margins) */
	gint   flow;        /* 1 down from the start, -1 up from it */
	gfloat start;       /* the start's y (fraction) */
	gfloat start_offset;
} RegionSpec;

G_DEFINE_ENUM_TYPE(LfHudRegion, lf_hud_region,
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_UNIT, "unit"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_TARGET, "target"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_RIGHT, "right"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_BANNER, "banner"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_CROSSHAIR, "crosshair"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_CROSSHAIR_RIGHT, "crosshair-right"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_BOTTOM, "bottom"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_BOTTOM_LEFT, "bottom-left"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_BOTTOM_RIGHT, "bottom-right"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_LEFT, "left"),
	G_DEFINE_ENUM_VALUE(LF_HUD_REGION_OVERLAY, "overlay"))

G_DEFINE_ENUM_TYPE(LfHudArrangement, lf_hud_arrangement,
	G_DEFINE_ENUM_VALUE(LF_HUD_ARRANGEMENT_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_HUD_ARRANGEMENT_MODERN, "modern"))

#define N_REGIONS ((guint)LF_HUD_REGION_OVERLAY + 1u)

/*
 * The regions, indexed by LfHudRegion (NONE and OVERLAY unused).  The
 * crosshair's regions start a little off the centre so the crosshair
 * itself stays clear (the plaque right of it goes right of the tooltip
 * when the canvas is wide enough); the banner stops short of it; the
 * bottom rows stop short of the crosshair's band.  The target region's
 * edge is the right edge of the unit region's first piece (solve()).
 */
static const RegionSpec region_specs[N_REGIONS] = {
	/* none */            { { 0.0f, 0.0f, 1.0f, 1.0f }, -1, 0.0f, 0.0f, 1, 0.0f, 0.0f },
	/* unit */            { { 0.0f, 0.0f, 0.45f, 0.75f }, -1, 0.0f, LF_HUD_LAYOUT_MARGIN, 1, 0.0f, LF_HUD_LAYOUT_MARGIN },
	/* target */          { { 0.0f, 0.0f, 0.72f, 0.45f }, -1, 0.0f, LF_HUD_LAYOUT_MARGIN, 1, 0.0f, LF_HUD_LAYOUT_MARGIN },
	/* right */           { { 0.40f, 0.0f, 1.0f, 1.0f }, 1, 1.0f, -LF_HUD_LAYOUT_MARGIN, 1, 0.0f, LF_HUD_LAYOUT_MARGIN },
	/* banner */          { { 0.15f, 0.0f, 0.85f, 0.47f }, 0, 0.5f, 0.0f, 1, 0.0f, LF_HUD_LAYOUT_MARGIN },
	/* crosshair */       { { 0.20f, 0.5f, 0.80f, 0.92f }, 0, 0.5f, 0.0f, 1, 0.5f, 7.0f },
	/* crosshair-right */ { { 0.5f, 0.25f, 1.0f, 0.92f }, -1, 0.5f, 10.0f, 1, 0.5f, -10.0f },
	/* bottom */          { { 0.0f, 0.53f, 1.0f, 1.0f }, 0, 0.5f, 0.0f, -1, 1.0f, -LF_HUD_LAYOUT_MARGIN },
	/* bottom-left */     { { 0.0f, 0.30f, 0.55f, 1.0f }, -1, 0.0f, LF_HUD_LAYOUT_MARGIN, -1, 1.0f, -LF_HUD_LAYOUT_MARGIN },
	/* bottom-right */    { { 0.45f, 0.30f, 1.0f, 1.0f }, 1, 1.0f, -LF_HUD_LAYOUT_MARGIN, -1, 1.0f, -LF_HUD_LAYOUT_MARGIN },
	/* left */            { { 0.0f, 0.25f, 0.30f, 0.92f }, -1, 0.0f, LF_HUD_LAYOUT_MARGIN, 1, 0.30f, 0.0f },
	/* overlay */         { { 0.0f, 0.0f, 1.0f, 1.0f }, 0, 0.5f, 0.0f, 1, 0.0f, 0.0f }
};

struct _LfHudLayout {
	GObject       parent_instance;

	LrgHudLayout *model;    /* owned */
	GHashTable   *pieces;   /* id -> Piece * */
	gchar        *path;
};

G_DEFINE_FINAL_TYPE(LfHudLayout, lf_hud_layout, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/*
 * The built-in pieces, in the editor's order, with their regions in the
 * classic and the modern arrangement, their order in the region and
 * their priority (what stays when space is short: transient things the
 * player is acting on and the vitals rank highest, long lists lowest).
 */
static const struct {
	const gchar  *id;
	const gchar  *label;
	const gchar  *frame;
	gboolean      placed;
	LrgHudAnchor  anchor;
	gfloat        x;
	gfloat        y;
	LfHudRegion   classic_region;
	LfHudRegion   modern_region;
	gint          order;
	gint          priority;
} builtin_pieces[] = {
	/* classic: Daggerfall's own places for its own pieces (the compass,
	 * the vitals, the mode icon, the player's effect icons), kept
	 * exactly; the others flow around them (the others' effect icons too:
	 * Daggerfall Unity's (27, 177) lies over the vitals and mode icon) */
	/* modern: the lower left.  The top right is the quest tracker and
	 * addon panels; the classic corner stays bottom right */
	{ "compass", "Compass", "HudCompass", FALSE, LRG_HUD_ANCHOR_BOTTOM_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_BOTTOM_LEFT, 0, 90 },
	{ "vitals", "Vitals", "HudVitals", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_UNIT, 0, 100 },
	{ "messages", "Messages", "HudMessages", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 10, 89 },
	{ "mode-icon", "Mode icon", "HudModeIcon", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_UNIT, 1, 40 },
	{ "quest-tracker", "Quest tracker", "HudQuestTracker", FALSE, LRG_HUD_ANCHOR_TOP_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_RIGHT, LF_HUD_REGION_RIGHT, 30, 45 },
	{ "quest-herald", "Herald", "HudQuestHerald", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 20, 44 },
	{ "action-bars", "Action bars", "HudActionBars", FALSE, LRG_HUD_ANCHOR_BOTTOM, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM, LF_HUD_REGION_BOTTOM, 10, 86 },
	{ "world-tooltip", "Tooltip", "HudWorldTooltip", TRUE, LRG_HUD_ANCHOR_CENTER, 0.0f, 32.0f,
	  LF_HUD_REGION_CROSSHAIR, LF_HUD_REGION_CROSSHAIR, 0, 84 },
	{ "quick-loot", "Quick loot", "HudQuickLoot", TRUE, LRG_HUD_ANCHOR_CENTER, 100.0f, -8.0f,
	  LF_HUD_REGION_CROSSHAIR_RIGHT, LF_HUD_REGION_CROSSHAIR_RIGHT, 0, 90 },
	{ "target-frame", "Target", "HudTargetFrame", TRUE, LRG_HUD_ANCHOR_TOP, 0.0f, 30.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_TARGET, 12, 88 },
	{ "pickup-feed", "Pickups", "HudPickupFeed", TRUE, LRG_HUD_ANCHOR_BOTTOM_RIGHT, -4.0f, -34.0f,
	  LF_HUD_REGION_BOTTOM_RIGHT, LF_HUD_REGION_BOTTOM_RIGHT, 20, 30 },
	{ "mode-wheel", "Mode wheel", "HudModeWheel", TRUE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_OVERLAY, LF_HUD_REGION_OVERLAY, 0, 100 },
	/* the modern UI pass: every other piece of the HUD, so all of them
	 * flow and none covers another (docs/ui/hud-layout.org) */
	{ "crosshair", "Crosshair", "HudCrosshair", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_NONE, 0, 100 },
	{ "large-hud", "Large HUD", "HudLarge", FALSE, LRG_HUD_ANCHOR_BOTTOM, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_NONE, 0, 100 },
	{ "effects", "Effects", "HudActiveEffectsSelf", FALSE, LRG_HUD_ANCHOR_TOP_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_NONE, LF_HUD_REGION_RIGHT, 10, 65 },
	{ "effects-others", "Other effects", "HudActiveEffectsOthers", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM_LEFT, LF_HUD_REGION_RIGHT, 11, 55 },
	{ "breath", "Breath", "HudBreath", FALSE, LRG_HUD_ANCHOR_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM_RIGHT, LF_HUD_REGION_RIGHT, 5, 95 },
	{ "online-status", "Realm status", "HudOnlineStatus", FALSE, LRG_HUD_ANCHOR_TOP_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_RIGHT, LF_HUD_REGION_RIGHT, 2, 25 },
	{ "hunt-tracker", "Hunt", "HudHuntTracker", FALSE, LRG_HUD_ANCHOR_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_RIGHT, LF_HUD_REGION_RIGHT, 40, 42 },
	/* tab targeting (combat.tab-targeting): drawn by the layout's own
	 * pieces (lf-ui-hud-pieces.c), anchored where no region applies */
	{ "focus-frame", "Focus", "HudFocusFrame", TRUE, LRG_HUD_ANCHOR_TOP_LEFT, 8.0f, 60.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_TARGET, 14, 72 },
	{ "target-of-target", "Target's target", "HudTargetOfTarget", TRUE, LRG_HUD_ANCHOR_TOP, 110.0f, 30.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_TARGET, 13, 68 },
	{ "party-frames", "Party", "HudPartyFrames", FALSE, LRG_HUD_ANCHOR_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_UNIT, LF_HUD_REGION_UNIT, 20, 60 },
	{ "escort-faces", "Escorts", "HudEscortFaces", FALSE, LRG_HUD_ANCHOR_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_LEFT, LF_HUD_REGION_LEFT, 0, 35 },
	{ "debug-line", "Debug line", "HudDebugLine", FALSE, LRG_HUD_ANCHOR_TOP_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_UNIT, LF_HUD_REGION_UNIT, 90, 5 },
	{ "journey", "Journey", "HudJourney", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 0, 74 },
	{ "boss-bar", "Boss health", "HudBossBar", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 5, 76 },
	{ "loot-banner", "Loot banner", "HudLootBanner", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 30, 58 },
	/* G7: the toast's box (its content slides inside it, so the layout's place stays put) */
	{ "achievement-toast", "Achievement", "HudAchievementToastBox", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 40, 54 },
	{ "helm-line", "Helm", "HudHelmLine", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 50, 48 },
	{ "naval-line", "Naval", "HudNavalLine", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 51, 47 },
	{ "captain-line", "Contract", "HudCaptainLine", FALSE, LRG_HUD_ANCHOR_TOP, 0.0f, 0.0f,
	  LF_HUD_REGION_BANNER, LF_HUD_REGION_BANNER, 52, 46 },
	{ "spirit-banner", "Spirit", "HudSpirit", FALSE, LRG_HUD_ANCHOR_BOTTOM, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM, LF_HUD_REGION_BOTTOM, 30, 92 },
	{ "fishing", "Fishing", "HudFishing", FALSE, LRG_HUD_ANCHOR_BOTTOM, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM, LF_HUD_REGION_BOTTOM, 20, 86 },
	{ "chat-lines", "Chat", "HudChatLines", FALSE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM_LEFT, LF_HUD_REGION_BOTTOM_LEFT, 10, 50 },
	{ "condition", "Condition", "HudCondition", FALSE, LRG_HUD_ANCHOR_RIGHT, 0.0f, 0.0f,
	  LF_HUD_REGION_BOTTOM_RIGHT, LF_HUD_REGION_BOTTOM_RIGHT, 30, 20 },
	/* G9: the respawn penalty and the supply cooldown */
	{ "status", "Status", "HudStatus", TRUE, LRG_HUD_ANCHOR_BOTTOM_LEFT, 4.0f, -52.0f,
	  LF_HUD_REGION_BOTTOM_LEFT, LF_HUD_REGION_BOTTOM_LEFT, 20, 60 },
	/* G7: the character windows that open over the view, movable from the
	 * layout editor; drawn over the view (a window, not a HUD row), so the
	 * regions neither lay them out nor keep the HUD clear of them */
	{ "skills-window", "Skills window", "SkillsWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_OVERLAY, LF_HUD_REGION_OVERLAY, 10, 100 },
	{ "reputation-window", "Reputation window", "ReputationWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_OVERLAY, LF_HUD_REGION_OVERLAY, 11, 100 },
	{ "achievements-window", "Achievements window", "AchievementsWindow", FALSE, LRG_HUD_ANCHOR_CENTER, 0.0f, 0.0f,
	  LF_HUD_REGION_OVERLAY, LF_HUD_REGION_OVERLAY, 12, 100 }
};

static void
piece_free(gpointer data)
{
	Piece *piece;

	piece = (Piece *)data;
	g_free(piece->frame);
	g_free(piece->id);
	g_free(piece);
}

static void
on_model_changed(
	LrgHudLayout *model,
	const gchar  *piece_id,
	gpointer      user_data
){
	(void)model;
	g_signal_emit(LF_HUD_LAYOUT(user_data), signals[SIGNAL_CHANGED], 0, piece_id);
}

static void
lf_hud_layout_dispose(GObject *object)
{
	LfHudLayout *self;

	self = LF_HUD_LAYOUT(object);
	if (self->model != NULL)
		g_signal_handlers_disconnect_by_data(self->model, self);
	g_clear_object(&self->model);
	G_OBJECT_CLASS(lf_hud_layout_parent_class)->dispose(object);
}

static void
lf_hud_layout_finalize(GObject *object)
{
	LfHudLayout *self;

	self = LF_HUD_LAYOUT(object);
	g_hash_table_unref(self->pieces);
	g_free(self->path);
	G_OBJECT_CLASS(lf_hud_layout_parent_class)->finalize(object);
}

static void
lf_hud_layout_class_init(LfHudLayoutClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_hud_layout_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_hud_layout_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_hud_layout_init(LfHudLayout *self)
{
	guint i;

	self->model = lrg_hud_layout_new();
	/* the key is the piece's own id (freed with the piece) */
	self->pieces = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, piece_free);
	g_signal_connect(self->model, "changed", G_CALLBACK(on_model_changed), self);
	for (i = 0; i < G_N_ELEMENTS(builtin_pieces); i++) {
		lf_hud_layout_add_piece(self, builtin_pieces[i].id, builtin_pieces[i].label,
		                        builtin_pieces[i].frame, builtin_pieces[i].placed,
		                        builtin_pieces[i].anchor, builtin_pieces[i].x, builtin_pieces[i].y);
		lf_hud_layout_set_flow(self, builtin_pieces[i].id, builtin_pieces[i].classic_region,
		                       builtin_pieces[i].modern_region, builtin_pieces[i].order,
		                       builtin_pieces[i].priority);
	}
}

LfHudLayout *
lf_hud_layout_new(void)
{
	return (LfHudLayout *)g_object_new(LF_TYPE_HUD_LAYOUT, NULL);
}

gpointer
lf_hud_layout_get_model(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return self->model;
}

gboolean
lf_hud_layout_add_piece(
	LfHudLayout  *self,
	const gchar  *piece_id,
	const gchar  *label,
	const gchar  *frame_name,
	gboolean      placed,
	gint          anchor,
	gfloat        x,
	gfloat        y
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (frame_name == NULL || *frame_name == '\0' || piece_id == NULL ||
	    g_hash_table_contains(self->pieces, piece_id))
		return FALSE;
	if (!lrg_hud_layout_add_piece(self->model, piece_id, label, (LrgHudAnchor)anchor, x, y))
		return FALSE;
	piece = g_new0(Piece, 1);
	piece->frame = g_strdup(frame_name);
	piece->placed = placed != FALSE;
	piece->index = g_hash_table_size(self->pieces);
	piece->region[0] = LF_HUD_REGION_NONE;
	piece->region[1] = LF_HUD_REGION_NONE;
	piece->id = g_strdup(piece_id);
	g_hash_table_insert(self->pieces, piece->id, piece);
	return TRUE;
}

gchar **
lf_hud_layout_get_pieces(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return lrg_hud_layout_get_pieces(self->model);
}

const gchar *
lf_hud_layout_get_frame_name(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	piece = piece_id != NULL ? (Piece *)g_hash_table_lookup(self->pieces, piece_id) : NULL;
	return piece != NULL ? piece->frame : NULL;
}

const gchar *
lf_hud_layout_find_by_frame(
	LfHudLayout *self,
	const gchar *frame_name
){
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);

	if (frame_name == NULL)
		return NULL;
	g_hash_table_iter_init(&iter, self->pieces);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		if (g_strcmp0(((Piece *)value)->frame, frame_name) == 0)
			return (const gchar *)key;
	}
	return NULL;
}

gboolean
lf_hud_layout_is_placed(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	piece = piece_id != NULL ? (Piece *)g_hash_table_lookup(self->pieces, piece_id) : NULL;
	return piece != NULL && piece->placed;
}

gboolean
lf_hud_layout_learn_default(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
){
	g_autoptr(LrgHudLayout) scratch = NULL;
	LrgHudAnchor anchor;
	gfloat x;
	gfloat y;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_has_piece(self->model, piece_id))
		return FALSE;
	/* the anchor a drag to this rectangle would choose (a scratch layout) */
	scratch = lrg_hud_layout_new();
	lrg_hud_layout_add_piece(scratch, "piece", NULL, LRG_HUD_ANCHOR_TOP_LEFT, 0.0f, 0.0f);
	if (!lrg_hud_layout_place_rect(scratch, "piece", left, top, width, height, canvas_width, canvas_height))
		return FALSE;
	lrg_hud_layout_get_position(scratch, "piece", &anchor, &x, &y);
	return lrg_hud_layout_set_default(self->model, piece_id, anchor, x, y);
}

/* writes the file after a change of the player's (warnings only) */
static void
autosave(LfHudLayout *self)
{
	g_autoptr(GError) error = NULL;

	if (self->path != NULL && !lf_hud_layout_save(self, &error))
		g_warning("HUD layout: %s", error->message);
}

gboolean
lf_hud_layout_get_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint         *anchor,
	gfloat       *x,
	gfloat       *y
){
	LrgHudAnchor value;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_get_position(self->model, piece_id, &value, x, y))
		return FALSE;
	if (anchor != NULL)
		*anchor = (gint)value;
	return TRUE;
}

gboolean
lf_hud_layout_set_position(
	LfHudLayout  *self,
	const gchar  *piece_id,
	gint          anchor,
	gfloat        x,
	gfloat        y
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_position(self->model, piece_id, (LrgHudAnchor)anchor, x, y))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_move_by(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       dx,
	gfloat       dy
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_move_by(self->model, piece_id, dx, dy))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_place_rect(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat       left,
	gfloat       top,
	gfloat       width,
	gfloat       height,
	gfloat       canvas_width,
	gfloat       canvas_height
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_place_rect(self->model, piece_id, left, top, width, height, canvas_width,
	                               canvas_height))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_is_modified(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_is_modified(self->model, piece_id);
}

gboolean
lf_hud_layout_set_locked(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     locked
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_locked(self->model, piece_id, locked))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_get_locked(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_get_locked(self->model, piece_id);
}

gboolean
lf_hud_layout_set_hidden(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     hidden
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!lrg_hud_layout_set_hidden(self->model, piece_id, hidden))
		return FALSE;
	autosave(self);
	return TRUE;
}

gboolean
lf_hud_layout_get_hidden(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	return lrg_hud_layout_get_hidden(self->model, piece_id);
}

gboolean
lf_hud_layout_reset(
	LfHudLayout *self,
	const gchar *piece_id
){
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (piece_id == NULL)
		lrg_hud_layout_reset_all(self->model);
	else if (!lrg_hud_layout_reset(self->model, piece_id))
		return FALSE;
	autosave(self);
	return TRUE;
}

const gchar *
lf_hud_layout_get_path(LfHudLayout *self)
{
	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), NULL);
	return self->path;
}

void
lf_hud_layout_set_path(
	LfHudLayout *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_HUD_LAYOUT(self));

	g_free(self->path);
	self->path = g_strdup(path);
}

gboolean
lf_hud_layout_load(
	LfHudLayout  *self,
	GError      **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->path == NULL)
		return TRUE;
	if (lrg_hud_layout_load_from_file(self->model, self->path, &local))
		return TRUE;
	g_set_error(error, LF_ERROR,
	            g_error_matches(local, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED) ? LF_ERROR_INCOMPATIBLE
	            : g_error_matches(local, G_IO_ERROR, G_IO_ERROR_INVALID_DATA) ? LF_ERROR_INVALID_DATA
	            : LF_ERROR_IO,
	            "%s", local->message);
	return FALSE;
}

gboolean
lf_hud_layout_save(
	LfHudLayout  *self,
	GError      **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->path == NULL)
		return TRUE;
	if (lrg_hud_layout_save_to_file(self->model, self->path, &local))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", self->path, local->message);
	return FALSE;
}

/* --- the flow --- */

static Piece *
lookup(
	LfHudLayout *self,
	const gchar *piece_id
){
	return piece_id != NULL ? (Piece *)g_hash_table_lookup(self->pieces, piece_id) : NULL;
}

gboolean
lf_hud_layout_set_flow(
	LfHudLayout  *self,
	const gchar  *piece_id,
	LfHudRegion   classic_region,
	LfHudRegion   modern_region,
	gint          order,
	gint          priority
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	piece = lookup(self, piece_id);
	if (piece == NULL || (guint)classic_region >= N_REGIONS || (guint)modern_region >= N_REGIONS)
		return FALSE;
	piece->region[LF_HUD_ARRANGEMENT_CLASSIC] = classic_region;
	piece->region[LF_HUD_ARRANGEMENT_MODERN] = modern_region;
	piece->order = order;
	piece->priority = priority;
	return TRUE;
}

LfHudRegion
lf_hud_layout_get_region(
	LfHudLayout      *self,
	const gchar      *piece_id,
	LfHudArrangement  arrangement
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), LF_HUD_REGION_NONE);

	piece = lookup(self, piece_id);
	if (piece == NULL)
		return LF_HUD_REGION_NONE;
	return piece->region[arrangement == LF_HUD_ARRANGEMENT_MODERN ? 1 : 0];
}

gint
lf_hud_layout_get_priority(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), 0);

	piece = lookup(self, piece_id);
	return piece != NULL ? piece->priority : 0;
}

gboolean
lf_hud_layout_set_extent(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     shown,
	gfloat       width,
	gfloat       height,
	gfloat       min_height
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	piece = lookup(self, piece_id);
	if (piece == NULL || !isfinite(width) || !isfinite(height) || !isfinite(min_height))
		return FALSE;
	piece->has_extent = TRUE;
	piece->at_valid = FALSE;
	piece->shown = shown && width > 0.0f && height > 0.0f;
	piece->width = MAX(width, 0.0f);
	piece->height = MAX(height, 0.0f);
	piece->min_height = CLAMP(min_height, 0.0f, piece->height);
	if (!(piece->min_height > 0.0f))
		piece->min_height = piece->height;
	return TRUE;
}

gboolean
lf_hud_layout_set_extent_at(
	LfHudLayout *self,
	const gchar *piece_id,
	gboolean     shown,
	gfloat       x,
	gfloat       y,
	gfloat       width,
	gfloat       height
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	if (!isfinite(x) || !isfinite(y) || !lf_hud_layout_set_extent(self, piece_id, shown, width, height, height))
		return FALSE;
	piece = lookup(self, piece_id);
	piece->at_valid = TRUE;
	piece->at[0] = x;
	piece->at[1] = y;
	return TRUE;
}

void
lf_hud_layout_clear_extents(LfHudLayout *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_HUD_LAYOUT(self));

	g_hash_table_iter_init(&iter, self->pieces);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Piece *piece;

		piece = (Piece *)value;
		piece->has_extent = FALSE;
		piece->at_valid = FALSE;
		piece->shown = FALSE;
	}
}

/* edges that only touch do not overlap */
static gboolean
rects_overlap(
	const gfloat *a,
	const gfloat *b
){
	return a[0] < b[0] + b[2] - 0.01f && b[0] < a[0] + a[2] - 0.01f &&
	       a[1] < b[1] + b[3] - 0.01f && b[1] < a[1] + a[3] - 0.01f;
}

/* regions in the order they claim space: the player's frame, the right
 * column, the target beside the player, the bottom rows, then the crosshair's
 * neighbours and last the banner, which stacks under whatever is there */
static const LfHudRegion region_order[] = {
	LF_HUD_REGION_UNIT, LF_HUD_REGION_RIGHT, LF_HUD_REGION_TARGET, LF_HUD_REGION_BOTTOM,
	LF_HUD_REGION_BOTTOM_LEFT, LF_HUD_REGION_BOTTOM_RIGHT, LF_HUD_REGION_LEFT,
	LF_HUD_REGION_CROSSHAIR, LF_HUD_REGION_CROSSHAIR_RIGHT, LF_HUD_REGION_BANNER
};

/* the stacking order inside a region; registration breaks ties */
static gint
compare_order(
	gconstpointer a,
	gconstpointer b
){
	const Piece *pa;
	const Piece *pb;

	pa = *(Piece * const *)a;
	pb = *(Piece * const *)b;
	if (pa->order != pb->order)
		return pa->order < pb->order ? -1 : 1;
	return pa->index < pb->index ? -1 : pa->index > pb->index ? 1 : 0;
}

/* of @set, the piece that gives way: one that can still shrink (lowest
 * priority first), else the lowest priority, then the latest */
static Piece *
pick_victim(GPtrArray *set)
{
	Piece *victim;
	guint i;

	victim = NULL;
	for (i = 0; i < set->len; i++) {
		Piece *piece;

		piece = (Piece *)g_ptr_array_index(set, i);
		if (piece->shrunk || !(piece->min_height < piece->height - 0.01f))
			continue;
		if (victim == NULL || piece->priority < victim->priority ||
		    (piece->priority == victim->priority && piece->index > victim->index))
			victim = piece;
	}
	if (victim != NULL)
		return victim;
	for (i = 0; i < set->len; i++) {
		Piece *piece;

		piece = (Piece *)g_ptr_array_index(set, i);
		if (victim == NULL || piece->priority < victim->priority ||
		    (piece->priority == victim->priority && piece->index > victim->index))
			victim = piece;
	}
	return victim;
}

/*
 * slide:
 * Moves @rect along @flow past every obstacle it would cover, recording
 * them in @blockers.  TRUE when it ends inside [@lo, @hi] and the canvas
 * less the margin, covering nothing.
 */
/* TRUE when @rect covers none of @obstacles and lies on the canvas */
static gboolean
clear_of(
	const gfloat *rect,
	gfloat        canvas_w,
	GPtrArray    *obstacles
){
	guint k;

	if (rect[0] < LF_HUD_LAYOUT_MARGIN - 0.01f || rect[0] + rect[2] > canvas_w - LF_HUD_LAYOUT_MARGIN + 0.01f)
		return FALSE;
	for (k = 0; k < obstacles->len; k++) {
		if (rects_overlap(rect, ((Piece *)g_ptr_array_index(obstacles, k))->rect))
			return FALSE;
	}
	return TRUE;
}

static gboolean
slide(
	gfloat     *rect,
	gint        flow,
	gfloat      lo,
	gfloat      hi,
	gfloat      canvas_w,
	GPtrArray  *obstacles,
	GPtrArray  *blockers
){
	gboolean moved;
	guint guard;

	guard = 0;
	do {
		guint k;

		moved = FALSE;
		for (k = 0; k < obstacles->len; k++) {
			Piece *other;

			other = (Piece *)g_ptr_array_index(obstacles, k);
			if (!rects_overlap(rect, other->rect))
				continue;
			if (g_getenv("LF_HUD_LAYOUT_TRACE") != NULL)
				g_printerr("hud layout:     at %.1f,%.1f %.1fx%.1f covers %s %.1f,%.1f %.1fx%.1f\n", rect[0], rect[1],
				           rect[2], rect[3], other->id, other->rect[0], other->rect[1], other->rect[2], other->rect[3]);
			if (!g_ptr_array_find(blockers, other, NULL))
				g_ptr_array_add(blockers, other);
			if (flow > 0)
				rect[1] = other->rect[1] + other->rect[3] + LF_HUD_LAYOUT_GAP;
			else
				rect[1] = other->rect[1] - LF_HUD_LAYOUT_GAP - rect[3];
			moved = TRUE;
		}
		guard++;
	} while (moved && guard < 64 && rect[1] >= lo - 0.01f && rect[1] + rect[3] <= hi + 0.01f);
	return !moved && rect[0] >= LF_HUD_LAYOUT_MARGIN - 0.01f &&
	       rect[0] + rect[2] <= canvas_w - LF_HUD_LAYOUT_MARGIN + 0.01f &&
	       rect[1] >= lo - 0.01f && rect[1] + rect[3] <= hi + 0.01f;
}

/* sorts candidate heights */
static gint
compare_float(
	gconstpointer a,
	gconstpointer b
){
	gfloat fa;
	gfloat fb;

	fa = *(const gfloat *)a;
	fb = *(const gfloat *)b;
	return fa < fb ? -1 : fa > fb ? 1 : 0;
}

/*
 * place_centred:
 * The banner's placement: from the cursor (@rect's top) down, the first
 * height where the piece fits, centred or, failing that, stepped aside
 * as little as possible beside whatever is in its row (the band between
 * the unit frames and the trackers), LF_HUD_LAYOUT_ASIDE_GAP clear of it.  The heights tried are the cursor
 * and the bottom of every obstacle below it.  Everything the centred
 * piece would cover on the way is a blocker.
 */
static gboolean
place_centred(
	gfloat     *rect,
	gfloat      lo,
	gfloat      hi,
	gfloat      canvas_w,
	GPtrArray  *obstacles,
	GPtrArray  *blockers
){
	g_autoptr(GArray) heights = NULL;
	gfloat centred;
	gfloat top;
	guint i;

	centred = rect[0];
	top = rect[1];
	heights = g_array_new(FALSE, FALSE, sizeof(gfloat));
	g_array_append_val(heights, top);
	for (i = 0; i < obstacles->len; i++) {
		const Piece *other;
		gfloat below;

		other = (const Piece *)g_ptr_array_index(obstacles, i);
		below = other->rect[1] + other->rect[3] + LF_HUD_LAYOUT_GAP;
		if (below > top)
			g_array_append_val(heights, below);
	}
	g_array_sort(heights, compare_float);

	for (i = 0; i < heights->len; i++) {
		gfloat y;
		gfloat best;
		gfloat best_distance;
		gfloat try[4];
		guint k;

		y = g_array_index(heights, gfloat, i);
		if (y + rect[3] > hi + 0.01f || y < lo - 0.01f)
			break;
		try[0] = centred;
		try[1] = y;
		try[2] = rect[2];
		try[3] = rect[3];
		if (clear_of(try, canvas_w, obstacles)) {
			rect[1] = y;
			return TRUE;
		}
		/* aside: beside each obstacle of the row, the nearest clear place */
		best = 0.0f;
		best_distance = G_MAXFLOAT;
		for (k = 0; k < obstacles->len; k++) {
			const Piece *other;
			guint side;

			other = (const Piece *)g_ptr_array_index(obstacles, k);
			if (rects_overlap(try, other->rect) && !g_ptr_array_find(blockers, other, NULL))
				g_ptr_array_add(blockers, (gpointer)other);
			for (side = 0; side < 2; side++) {
				gfloat aside[4];

				memcpy(aside, try, sizeof(aside));
				/* the M22 integration: text beside a column keeps a
				 * wider gap (the classic "You are entering ..." line
				 * ran up to the quest tracker's first line) */
				aside[0] = side == 0 ? other->rect[0] - LF_HUD_LAYOUT_ASIDE_GAP - rect[2]
				                     : other->rect[0] + other->rect[2] + LF_HUD_LAYOUT_ASIDE_GAP;
				if (fabsf(aside[0] - centred) < best_distance && clear_of(aside, canvas_w, obstacles)) {
					best = aside[0];
					best_distance = fabsf(aside[0] - centred);
				}
			}
		}
		if (best_distance < G_MAXFLOAT) {
			rect[0] = best;
			rect[1] = y;
			return TRUE;
		}
	}
	/* no room: whatever lies in the band's centred column could make it */
	{
		gfloat column[4];

		column[0] = centred;
		column[1] = lo;
		column[2] = rect[2];
		column[3] = hi - lo;
		for (i = 0; i < obstacles->len; i++) {
			const Piece *other;

			other = (const Piece *)g_ptr_array_index(obstacles, i);
			if (rects_overlap(column, other->rect) && !g_ptr_array_find(blockers, other, NULL))
				g_ptr_array_add(blockers, (gpointer)other);
		}
	}
	return FALSE;
}

/*
 * place_flowing:
 * One pass over the regions.  Returns NULL when every flowing piece
 * fits, else the piece that should give way for the first one that did
 * not (the caller shrinks or drops it and passes again).
 */
static Piece *
place_flowing(
	LfHudLayout *self,
	guint        arrangement,
	GPtrArray   *obstacles,
	gfloat       canvas_w,
	gfloat       canvas_h
){
	gfloat unit_right;
	gfloat crosshair_right;
	guint r;

	unit_right = -1.0f;
	crosshair_right = -1.0f;
	for (r = 0; r < G_N_ELEMENTS(region_order); r++) {
		g_autoptr(GPtrArray) members = NULL;
		g_autoptr(GPtrArray) stacked = NULL;
		const RegionSpec *spec;
		GHashTableIter iter;
		gpointer value;
		gfloat cursor;
		gfloat edge;
		gfloat lo;
		gfloat hi;
		guint i;

		spec = &region_specs[region_order[r]];
		members = g_ptr_array_new();
		g_hash_table_iter_init(&iter, self->pieces);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Piece *piece;

			piece = (Piece *)value;
			if (piece->region[arrangement] == region_order[r] && piece->shown && !piece->dropped &&
			    !piece->solved && !lrg_hud_layout_get_hidden(self->model, piece->id) &&
			    !lrg_hud_layout_is_modified(self->model, piece->id))
				g_ptr_array_add(members, piece);
		}
		g_ptr_array_sort(members, compare_order);

		/* the region's edge, start and vertical bounds on this canvas */
		edge = spec->edge * canvas_w + spec->edge_offset;
		if (region_order[r] == LF_HUD_REGION_TARGET && unit_right >= 0.0f)
			edge = unit_right + LF_HUD_LAYOUT_GAP;
		cursor = spec->start * canvas_h + spec->start_offset;
		lo = MAX(spec->box[1] * canvas_h, LF_HUD_LAYOUT_MARGIN);
		hi = MIN(spec->box[3] * canvas_h, canvas_h - LF_HUD_LAYOUT_MARGIN);
		stacked = g_ptr_array_new();

		for (i = 0; i < members->len; i++) {
			g_autoptr(GPtrArray) blockers = NULL;
			Piece *piece;
			gfloat h;
			gfloat rect[4];
			gboolean ok;

			piece = (Piece *)g_ptr_array_index(members, i);
			h = piece->shrunk ? piece->min_height : piece->height;
			rect[2] = piece->width;
			rect[3] = h;
			rect[0] = spec->align < 0 ? edge : spec->align > 0 ? edge - piece->width : edge - piece->width * 0.5f;
			/* beside the crosshair's pieces when the canvas has the room */
			if (region_order[r] == LF_HUD_REGION_CROSSHAIR_RIGHT && crosshair_right + LF_HUD_LAYOUT_GAP > rect[0] &&
			    crosshair_right + LF_HUD_LAYOUT_GAP + piece->width <= canvas_w - LF_HUD_LAYOUT_MARGIN)
				rect[0] = crosshair_right + LF_HUD_LAYOUT_GAP;
			rect[1] = spec->flow > 0 ? cursor : cursor - h;
			blockers = g_ptr_array_new();

			/* slide along the region past whatever the piece would cover;
			 * the crosshair's regions try upwards next */
			if (region_order[r] == LF_HUD_REGION_BANNER)
				ok = place_centred(rect, lo, hi, canvas_w, obstacles, blockers);
			else
				ok = slide(rect, spec->flow, lo, hi, canvas_w, obstacles, blockers);
			if (!ok && (region_order[r] == LF_HUD_REGION_CROSSHAIR ||
			            region_order[r] == LF_HUD_REGION_CROSSHAIR_RIGHT)) {
				gfloat alt[4];

				/* upwards: the tooltip from above the crosshair, the plaque
				 * from beside it */
				memcpy(alt, rect, sizeof(alt));
				alt[1] = canvas_h * 0.5f + (region_order[r] == LF_HUD_REGION_CROSSHAIR ? -7.0f : 9.0f) - h;
				if (slide(alt, -1, MAX(canvas_h * 0.12f, LF_HUD_LAYOUT_MARGIN), canvas_h * 0.5f + 9.0f, canvas_w,
				          obstacles, blockers)) {
					memcpy(rect, alt, sizeof(alt));
					ok = TRUE;
				}
			}

			/* out of the region or the canvas: someone makes room */
			if (!ok) {
				g_autoptr(GPtrArray) set = NULL;
				guint k;

				set = g_ptr_array_new();
				g_ptr_array_add(set, piece);
				/* a piece too large for the region alone makes room by itself */
				if (rect[2] <= canvas_w - 2.0f * LF_HUD_LAYOUT_MARGIN && h <= hi - lo) {
					for (k = 0; k < stacked->len; k++)
						g_ptr_array_add(set, g_ptr_array_index(stacked, k));
					for (k = 0; k < blockers->len; k++) {
						Piece *other;

						/* the player's placements and anchored pieces stay */
						other = (Piece *)g_ptr_array_index(blockers, k);
						if (other->region[arrangement] != LF_HUD_REGION_NONE &&
						    !lrg_hud_layout_is_modified(self->model, other->id))
							g_ptr_array_add(set, other);
					}
				}
				if (g_getenv("LF_HUD_LAYOUT_TRACE") != NULL) {
					for (k = 0; k < set->len; k++)
						g_printerr("hud layout:   %s can make room for %s (%.1f,%.1f)\n",
						           ((Piece *)g_ptr_array_index(set, k))->id, piece->id, rect[0], rect[1]);
				}
				return pick_victim(set);
			}

			memcpy(piece->rect, rect, sizeof(rect));
			piece->solved = TRUE;
			g_ptr_array_add(obstacles, piece);
			g_ptr_array_add(stacked, piece);
			cursor = spec->flow > 0 ? rect[1] + h + LF_HUD_LAYOUT_GAP : rect[1] - LF_HUD_LAYOUT_GAP;
			if (region_order[r] == LF_HUD_REGION_UNIT && unit_right < 0.0f)
				unit_right = rect[0] + rect[2];
			if (region_order[r] == LF_HUD_REGION_CROSSHAIR)
				crosshair_right = MAX(crosshair_right, rect[0] + rect[2]);
		}
	}
	return NULL;
}

guint
lf_hud_layout_solve(
	LfHudLayout      *self,
	LfHudArrangement  arrangement,
	gfloat            canvas_width,
	gfloat            canvas_height
){
	GHashTableIter iter;
	gpointer value;
	guint arr;
	guint passes;
	guint count;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), 0);

	arr = arrangement == LF_HUD_ARRANGEMENT_MODERN ? 1u : 0u;
	g_hash_table_iter_init(&iter, self->pieces);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		Piece *piece;

		piece = (Piece *)value;
		piece->dropped = FALSE;
		piece->shrunk = FALSE;
		piece->solved = FALSE;
	}
	if (!(canvas_width > 0.0f) || !(canvas_height > 0.0f))
		return 0;

	/* every pass shrinks or drops one piece, so this ends */
	for (passes = 0; passes < 2u * g_hash_table_size(self->pieces) + 2u; passes++) {
		g_autoptr(GPtrArray) obstacles = NULL;
		Piece *victim;

		obstacles = g_ptr_array_new();
		g_hash_table_iter_init(&iter, self->pieces);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			Piece *piece;
			LfHudRegion region;
			LrgHudAnchor anchor;
			gfloat x;
			gfloat y;

			piece = (Piece *)value;
			piece->solved = FALSE;
			region = piece->region[arr];
			if (!piece->shown || piece->dropped || region == LF_HUD_REGION_OVERLAY ||
			    lrg_hud_layout_get_hidden(self->model, piece->id))
				continue;
			/* the player's placements and anchored pieces: where they are */
			if (region == LF_HUD_REGION_NONE && piece->at_valid &&
			    !lrg_hud_layout_is_modified(self->model, piece->id)) {
				piece->rect[0] = piece->at[0];
				piece->rect[1] = piece->at[1];
				piece->rect[2] = piece->width;
				piece->rect[3] = piece->height;
				piece->solved = TRUE;
				g_ptr_array_add(obstacles, piece);
			} else if (region == LF_HUD_REGION_NONE || lrg_hud_layout_is_modified(self->model, piece->id)) {
				lrg_hud_layout_get_position(self->model, piece->id, &anchor, &x, &y);
				lrg_hud_layout_resolve(anchor, x, y, piece->width, piece->height, canvas_width,
				                       canvas_height, &piece->rect[0], &piece->rect[1]);
				piece->rect[2] = piece->width;
				piece->rect[3] = piece->height;
				piece->solved = TRUE;
				g_ptr_array_add(obstacles, piece);
			}
		}

		victim = place_flowing(self, arr, obstacles, canvas_width, canvas_height);
		if (victim == NULL)
			break;
		if (g_getenv("LF_HUD_LAYOUT_TRACE") != NULL)
			g_printerr("hud layout: %s gives way (%s)\n", victim->id,
			           !victim->shrunk && victim->min_height < victim->height - 0.01f ? "shrinks" : "dropped");
		if (!victim->shrunk && victim->min_height < victim->height - 0.01f)
			victim->shrunk = TRUE;
		else
			victim->dropped = TRUE;
	}

	count = 0;
	g_hash_table_iter_init(&iter, self->pieces);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (((Piece *)value)->solved)
			count++;
	}
	return count;
}

gboolean
lf_hud_layout_get_solved(
	LfHudLayout *self,
	const gchar *piece_id,
	gfloat      *x,
	gfloat      *y,
	gfloat      *width,
	gfloat      *height
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	piece = lookup(self, piece_id);
	if (piece == NULL || !piece->solved)
		return FALSE;
	if (x != NULL)
		*x = piece->rect[0];
	if (y != NULL)
		*y = piece->rect[1];
	if (width != NULL)
		*width = piece->rect[2];
	if (height != NULL)
		*height = piece->rect[3];
	return TRUE;
}

gboolean
lf_hud_layout_is_dropped(
	LfHudLayout *self,
	const gchar *piece_id
){
	Piece *piece;

	g_return_val_if_fail(LF_IS_HUD_LAYOUT(self), FALSE);

	piece = lookup(self, piece_id);
	return piece != NULL && piece->dropped;
}
