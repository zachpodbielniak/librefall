/*
 * test-hud-overlap.c - every HUD piece laid out at once, none covering another
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The modern UI pass (docs/ui/hud-layout.org).  The HUD layout's regions
 * (lf_hud_layout_solve()) with every piece shown at its usual size, at
 * 1280x720, 1280x800 (Steam Deck), 1920x1080, 2560x1440 and 3840x2160 and
 * at HUD text sizes 1, 1.25, 1.5 and 2, in both arrangements (the classic
 * skin's canvas for the classic one, the plus skin's for the modern one),
 * with and without the classic large HUD: no two laid-out pieces
 * intersect, every one lies on the canvas inside the margin, the pieces
 * that matter most are never dropped and the player's placements win.
 * Then the real frames: a synthetic game with the modern HUD on, the
 * tooltip, the plaque, the target frame, the feed, the messages and the
 * raw pieces' claims shown together, at several canvases: their drawn
 * rectangles do not intersect.  No real game data.
 */

#include <librefall.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-session.h"
#include "fixtures/lf-test-writer.h"

/* --- the regions alone --- */

/* a piece's usual size at HUD text size 1 (canvas units) */
typedef struct {
	const gchar *id;
	gfloat       width;
	gfloat       height;
	gfloat       min_height;   /* 0: cannot shrink */
	gboolean     text;         /* grows with the HUD text size */
} Nominal;

static const Nominal nominal[] = {
	{ "compass", 69.0f, 17.0f, 0.0f, FALSE },
	{ "vitals", 20.0f, 32.0f, 0.0f, FALSE },
	{ "messages", 150.0f, 27.0f, 0.0f, TRUE },
	{ "mode-icon", 24.0f, 12.0f, 0.0f, FALSE },
	{ "quest-tracker", 118.0f, 80.0f, 26.0f, TRUE },
	{ "quest-herald", 160.0f, 10.0f, 0.0f, TRUE },
	{ "action-bars", 192.0f, 32.0f, 0.0f, FALSE },
	{ "world-tooltip", 130.0f, 27.0f, 0.0f, TRUE },
	{ "quick-loot", 132.0f, 81.0f, 43.0f, TRUE },
	{ "target-frame", 120.0f, 30.0f, 0.0f, TRUE },
	{ "pickup-feed", 110.0f, 30.0f, 0.0f, TRUE },
	{ "effects", 88.0f, 16.0f, 0.0f, FALSE },
	{ "effects-others", 40.0f, 16.0f, 0.0f, FALSE },
	{ "breath", 6.0f, 40.0f, 0.0f, FALSE },
	{ "online-status", 100.0f, 8.0f, 0.0f, TRUE },
	{ "hunt-tracker", 170.0f, 36.0f, 0.0f, FALSE },
	{ "focus-frame", 100.0f, 20.0f, 0.0f, TRUE },
	{ "target-of-target", 80.0f, 12.0f, 0.0f, TRUE },
	{ "party-frames", 36.0f, 48.0f, 11.0f, TRUE },
	{ "escort-faces", 48.0f, 88.0f, 0.0f, FALSE },
	{ "debug-line", 120.0f, 14.0f, 0.0f, TRUE },
	{ "journey", 150.0f, 8.0f, 0.0f, TRUE },
	{ "boss-bar", 80.0f, 8.0f, 0.0f, TRUE },
	{ "loot-banner", 200.0f, 14.0f, 0.0f, FALSE },
	{ "achievement-toast", 160.0f, 31.0f, 0.0f, FALSE },
	{ "helm-line", 120.0f, 8.0f, 0.0f, TRUE },
	{ "naval-line", 120.0f, 8.0f, 0.0f, TRUE },
	{ "captain-line", 110.0f, 7.0f, 0.0f, TRUE },
	{ "spirit-banner", 200.0f, 12.0f, 0.0f, FALSE },
	{ "fishing", 170.0f, 24.0f, 0.0f, FALSE },
	{ "chat-lines", 140.0f, 42.0f, 7.0f, TRUE },
	{ "condition", 11.0f, 36.0f, 0.0f, FALSE },
	{ "survival", 66.0f, 28.0f, 0.0f, FALSE }
};

static const gint resolutions[][2] = {
	{ 1280, 720 }, { 1280, 800 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }
};

static const gdouble text_scales[] = { 1.0, 1.25, 1.5, 2.0 };

/* the built-in pieces plus the survival needs, which their module adds */
static LfHudLayout *
new_layout(void)
{
	LfHudLayout *layout;

	layout = lf_hud_layout_new();
	g_assert_true(lf_hud_layout_add_piece(layout, "survival", "Survival", "HudSurvival", TRUE,
	                                      (gint)LRG_HUD_ANCHOR_BOTTOM_LEFT, 4.0f, -60.0f));
	g_assert_true(lf_hud_layout_set_flow(layout, "survival", LF_HUD_REGION_BOTTOM_LEFT, LF_HUD_REGION_BOTTOM_LEFT,
	                                     20, 52));
	return layout;
}

/* the canvas of the arrangement's skin at a window size */
static void
canvas_for(
	LfHudArrangement  arrangement,
	gint              width,
	gint              height,
	gfloat           *canvas_w,
	gfloat           *canvas_h
){
	gfloat scale;

	if (arrangement == LF_HUD_ARRANGEMENT_CLASSIC) {
		g_autoptr(LfUiSkinClassic) skin = lf_ui_skin_classic_new();

		lf_ui_skin_get_canvas(LF_UI_SKIN(skin), width, height, canvas_w, canvas_h, &scale);
	} else {
		g_autoptr(LfUiSkinPlus) skin = lf_ui_skin_plus_new();

		lf_ui_skin_get_canvas(LF_UI_SKIN(skin), width, height, canvas_w, canvas_h, &scale);
	}
}

/* the solved rectangle of @id, FALSE when not laid out */
static gboolean
solved(
	LfHudLayout *layout,
	const gchar *id,
	gfloat      *r
){
	return lf_hud_layout_get_solved(layout, id, &r[0], &r[1], &r[2], &r[3]);
}

static gboolean
overlap(
	const gfloat *a,
	const gfloat *b
){
	return a[0] < b[0] + b[2] - 0.01f && b[0] < a[0] + a[2] - 0.01f &&
	       a[1] < b[1] + b[3] - 0.01f && b[1] < a[1] + a[3] - 0.01f;
}

/* the pieces of an ordinary moment: no fishing, no ghost, no boss, no
 * journey, no ship, no hunt, no escort, no banner or toast */
static const gchar * const rare[] = {
	"fishing", "spirit-banner", "boss-bar", "journey", "helm-line", "naval-line", "captain-line",
	"hunt-tracker", "escort-faces", "loot-banner", "achievement-toast", NULL
};

/* every piece at its usual size (and the crosshair, the large HUD) */
static void
show_all(
	LfHudLayout      *layout,
	LfHudArrangement  arrangement,
	gfloat            canvas_w,
	gfloat            canvas_h,
	gdouble           text_scale,
	gboolean          large_hud,
	gboolean          everyday,
	gboolean          looting
){
	guint i;

	lf_hud_layout_clear_extents(layout);
	for (i = 0; i < G_N_ELEMENTS(nominal); i++) {
		gfloat k;

		if (everyday && g_strv_contains(rare, nominal[i].id))
			continue;
		if (everyday && !looting && (g_strcmp0(nominal[i].id, "quick-loot") == 0 ||
		                             g_strcmp0(nominal[i].id, "world-tooltip") == 0))
			continue;
		/* the large HUD hides the small compass and vitals */
		if (large_hud && (g_strcmp0(nominal[i].id, "compass") == 0 || g_strcmp0(nominal[i].id, "vitals") == 0))
			continue;
		k = nominal[i].text ? (gfloat)text_scale : 1.0f;
		g_assert_true(lf_hud_layout_set_extent(layout, nominal[i].id, TRUE, nominal[i].width * k,
		                                       nominal[i].height * k,
		                                       nominal[i].min_height > 0.0f ? nominal[i].min_height * k
		                                                                    : nominal[i].height * k));
	}
	/* classic: Daggerfall's compass, vitals and mode icon where its
	 * modules keep them */
	if (arrangement == LF_HUD_ARRANGEMENT_CLASSIC && !large_hud) {
		g_assert_true(lf_hud_layout_set_extent_at(layout, "compass", TRUE, canvas_w - 69.0f, canvas_h - 17.0f,
		                                          69.0f, 17.0f));
		g_assert_true(lf_hud_layout_set_extent_at(layout, "vitals", TRUE, 10.0f, canvas_h - 42.0f, 20.0f, 32.0f));
	}
	if (arrangement == LF_HUD_ARRANGEMENT_CLASSIC) {
		g_assert_true(lf_hud_layout_set_extent_at(layout, "mode-icon", !large_hud, 34.0f, canvas_h - 22.0f,
		                                          24.0f, 12.0f));
		/* the player's effect row at (27, 16) */
		g_assert_true(lf_hud_layout_set_extent_at(layout, "effects", TRUE, 27.0f, 16.0f, 88.0f, 16.0f));
	}
	g_assert_true(lf_hud_layout_set_extent_at(layout, "crosshair", TRUE, canvas_w * 0.5f - 4.5f,
	                                          canvas_h * 0.5f - 4.5f, 9.0f, 9.0f));
	if (large_hud) {
		gfloat h;

		/* docked: 320x46 scaled to the canvas's width */
		h = 46.0f * canvas_w / 320.0f;
		g_assert_true(lf_hud_layout_set_extent_at(layout, "large-hud", TRUE, 0.0f, canvas_h - h, canvas_w, h));
	}
}

/* no two laid-out pieces intersect; every flowing one lies on the canvas */
static guint
check_layout(
	LfHudLayout      *layout,
	LfHudArrangement  arrangement,
	gfloat            canvas_w,
	gfloat            canvas_h,
	const gchar      *what
){
	g_auto(GStrv) ids = NULL;
	guint laid;
	guint i;
	guint j;

	ids = lf_hud_layout_get_pieces(layout);
	laid = 0;
	for (i = 0; ids[i] != NULL; i++) {
		gfloat a[4];

		if (!solved(layout, ids[i], a))
			continue;
		laid++;
		if (lf_hud_layout_get_region(layout, ids[i], arrangement) != LF_HUD_REGION_NONE) {
			if (a[0] < LF_HUD_LAYOUT_MARGIN - 0.01f || a[1] < LF_HUD_LAYOUT_MARGIN - 0.01f ||
			    a[0] + a[2] > canvas_w - LF_HUD_LAYOUT_MARGIN + 0.01f ||
			    a[1] + a[3] > canvas_h - LF_HUD_LAYOUT_MARGIN + 0.01f)
				g_error("%s: %s off the canvas %.0fx%.0f: %.1f,%.1f %.1fx%.1f", what, ids[i], canvas_w,
				        canvas_h, a[0], a[1], a[2], a[3]);
		}
		for (j = i + 1; ids[j] != NULL; j++) {
			gfloat b[4];

			if (solved(layout, ids[j], b) && overlap(a, b))
				g_error("%s: %s (%.1f,%.1f %.1fx%.1f) covers %s (%.1f,%.1f %.1fx%.1f)", what, ids[i], a[0],
				        a[1], a[2], a[3], ids[j], b[0], b[1], b[2], b[3]);
		}
	}
	return laid;
}

/* every piece's place, for a failing size */
static void
dump(
	LfHudLayout *layout,
	const gchar *what
){
	g_auto(GStrv) ids = NULL;
	guint i;

	ids = lf_hud_layout_get_pieces(layout);
	for (i = 0; ids[i] != NULL; i++) {
		gfloat r[4];

		if (solved(layout, ids[i], r))
			g_printerr("%s: %-18s %6.1f,%6.1f %6.1fx%6.1f\n", what, ids[i], r[0], r[1], r[2], r[3]);
		else if (lf_hud_layout_is_dropped(layout, ids[i]))
			g_printerr("%s: %-18s dropped\n", what, ids[i]);
	}
}

/* @id is laid out, or the sizes are dumped and the test fails */
static void
require(
	LfHudLayout *layout,
	const gchar *id,
	const gchar *what
){
	gfloat r[4];

	if (solved(layout, id, r))
		return;
	dump(layout, what);
	g_error("%s: %s not laid out", what, id);
}

static void
test_regions(void)
{
	g_autoptr(LfHudLayout) layout = NULL;
	guint arrangement;
	guint variant;
	guint r;
	guint t;

	layout = new_layout();
	for (arrangement = 0; arrangement < 2; arrangement++) {
		for (r = 0; r < G_N_ELEMENTS(resolutions); r++) {
			for (t = 0; t < G_N_ELEMENTS(text_scales); t++) {
				for (variant = 0; variant < 6; variant++) {
					g_autofree gchar *what = NULL;
					gboolean large;
					gboolean everyday;
					gboolean looting;
					gfloat canvas_w;
					gfloat canvas_h;

					/* everything at once; an ordinary moment; looting in one */
					large = (variant & 1u) != 0;
					everyday = variant >= 2u;
					looting = variant >= 4u;
					canvas_for((LfHudArrangement)arrangement, resolutions[r][0], resolutions[r][1],
					           &canvas_w, &canvas_h);
					what = g_strdup_printf("%s %dx%d text %.2f%s%s",
					                       arrangement == 0 ? "classic" : "modern", resolutions[r][0],
					                       resolutions[r][1], text_scales[t], large ? " large HUD" : "",
					                       looting ? " looting" : everyday ? " everyday" : " everything");
					show_all(layout, (LfHudArrangement)arrangement, canvas_w, canvas_h, text_scales[t], large,
					         everyday, looting);
					lf_hud_layout_solve(layout, (LfHudArrangement)arrangement, canvas_w, canvas_h);
					g_test_message("%s: %u laid out", what,
					               check_layout(layout, (LfHudArrangement)arrangement, canvas_w, canvas_h,
					                            what));

					/* whatever else is up, these stay */
					require(layout, "crosshair", what);
					require(layout, "breath", what);
					/* at text size 1 (the larger sizes only promise what is
					 * above: room is made by priority): the target; an
					 * ordinary moment: the bars, the messages, the tracker,
					 * the chat and the party; looting: the plaque and the bars
					 * (the tooltip unless the plaque, naming the same
					 * container, needs its room) */
					if (text_scales[t] > 1.0 || !everyday)
						continue;
					/* text size 1, an ordinary moment.  Modern: the target, the
					 * bars, the messages, the tracker, the chat and the party,
					 * or looting the plaque (the tooltip unless the plaque,
					 * naming the same container, needs its room).  Classic
					 * (Daggerfall's 320x200 to 384x216 canvases, its own pieces
					 * in their corners): without the large HUD the bars and the
					 * messages, the target unless looting, the plaque when
					 * looting */
					if (arrangement == LF_HUD_ARRANGEMENT_MODERN) {
						require(layout, "target-frame", what);
						if (large)
							continue;
						require(layout, "action-bars", what);
						if (looting) {
							require(layout, "quick-loot", what);
							continue;
						}
						require(layout, "messages", what);
						require(layout, "quest-tracker", what);
						require(layout, "chat-lines", what);
						require(layout, "party-frames", what);
						continue;
					}
					if (large)
						continue;
					require(layout, "action-bars", what);
					if (looting) {
						require(layout, "quick-loot", what);
					} else {
						require(layout, "messages", what);
						require(layout, "target-frame", what);
					}
				}
			}
		}
	}
}

/* the arrangements put the pieces where an MMO and Daggerfall do */
static void
test_arrangements(void)
{
	g_autoptr(LfHudLayout) layout = NULL;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat vitals[4];
	gfloat target[4];
	gfloat compass[4];
	gfloat tracker[4];
	gfloat bars[4];
	gfloat chat[4];
	gfloat messages[4];

	layout = new_layout();
	canvas_for(LF_HUD_ARRANGEMENT_MODERN, 1920, 1080, &canvas_w, &canvas_h);
	show_all(layout, LF_HUD_ARRANGEMENT_MODERN, canvas_w, canvas_h, 1.0, FALSE, TRUE, FALSE);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, canvas_w, canvas_h);
	g_assert_true(solved(layout, "vitals", vitals));
	g_assert_true(solved(layout, "target-frame", target));
	g_assert_true(solved(layout, "compass", compass));
	g_assert_true(solved(layout, "quest-tracker", tracker));
	g_assert_true(solved(layout, "action-bars", bars));
	g_assert_true(solved(layout, "chat-lines", chat));
	g_assert_true(solved(layout, "messages", messages));
	/* the unit frame top left, the target right of it */
	g_assert_cmpfloat(vitals[0], <, canvas_w * 0.1f);
	g_assert_cmpfloat(vitals[1], <, canvas_h * 0.1f);
	g_assert_cmpfloat(target[0], >=, vitals[0] + vitals[2]);
	g_assert_cmpfloat(target[1], <, canvas_h * 0.1f);
	/* the compass lower left, the chat above it, the tracker on the right */
	g_assert_cmpfloat(compass[0], <, canvas_w * 0.15f);
	g_assert_cmpfloat(compass[1] + compass[3], >, canvas_h * 0.9f);
	g_assert_cmpfloat(chat[1] + chat[3], <=, compass[1] + 0.01f);
	g_assert_cmpfloat(tracker[0] + tracker[2], >, canvas_w * 0.9f);
	g_assert_false(overlap(compass, tracker));
	/* the bars bottom centre, the chat bottom left, messages in the upper band */
	g_assert_cmpfloat(fabsf(bars[0] + bars[2] * 0.5f - canvas_w * 0.5f), <, 1.0f);
	g_assert_cmpfloat(bars[1] + bars[3], >, canvas_h * 0.9f);
	g_assert_cmpfloat(chat[0], <, canvas_w * 0.1f);
	g_assert_cmpfloat(chat[1] + chat[3], >, canvas_h * 0.8f);
	g_assert_cmpfloat(messages[1] + messages[3], <, canvas_h * 0.5f);

	/* classic: Daggerfall's corners */
	canvas_for(LF_HUD_ARRANGEMENT_CLASSIC, 1920, 1080, &canvas_w, &canvas_h);
	show_all(layout, LF_HUD_ARRANGEMENT_CLASSIC, canvas_w, canvas_h, 1.0, FALSE, TRUE, FALSE);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_CLASSIC, canvas_w, canvas_h);
	g_assert_true(solved(layout, "vitals", vitals));
	g_assert_true(solved(layout, "compass", compass));
	g_assert_cmpfloat(vitals[0], <, canvas_w * 0.1f);
	g_assert_cmpfloat(vitals[1] + vitals[3], >, canvas_h * 0.9f);
	g_assert_cmpfloat(compass[0] + compass[2], >, canvas_w * 0.9f);
	g_assert_cmpfloat(compass[1] + compass[3], >, canvas_h * 0.9f);
}

/*
 * The shipped example HUD is a top-right panel the layout does not place.
 * In the modern arrangement the quest tracker stacks under it.  The
 * compass sits at the lower left, clear of that column.
 */
static void
test_addon_panel_clears_right_column(void)
{
	g_autoptr(LfHudLayout) layout = NULL;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat panel[4];
	gfloat compass[4];
	gfloat tracker[4];

	layout = new_layout();
	g_assert_true(lf_hud_layout_add_piece(layout, "ExampleHudPanel", "ExampleHudPanel",
	                                      "ExampleHudPanel", FALSE,
	                                      (gint)LRG_HUD_ANCHOR_TOP_RIGHT, -4.0f, 4.0f));
	canvas_for(LF_HUD_ARRANGEMENT_MODERN, 1920, 1080, &canvas_w, &canvas_h);
	g_assert_true(lf_hud_layout_set_extent_at(layout, "ExampleHudPanel", TRUE,
	                                          canvas_w - 4.0f - 96.0f, 4.0f, 96.0f, 34.0f));
	lf_hud_layout_set_extent(layout, "compass", TRUE, 69.0f, 17.0f, 17.0f);
	lf_hud_layout_set_extent(layout, "quest-tracker", TRUE, 118.0f, 40.0f, 26.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, canvas_w, canvas_h);
	g_assert_true(solved(layout, "ExampleHudPanel", panel));
	g_assert_true(solved(layout, "compass", compass));
	g_assert_true(solved(layout, "quest-tracker", tracker));
	g_assert_cmpfloat(panel[0], ==, canvas_w - 4.0f - 96.0f);
	g_assert_cmpfloat(panel[1], ==, 4.0f);
	g_assert_false(overlap(panel, compass));
	g_assert_false(overlap(panel, tracker));
	g_assert_false(overlap(compass, tracker));
	g_assert_cmpfloat(compass[0], <, canvas_w * 0.15f);
	g_assert_cmpfloat(compass[1] + compass[3], >, canvas_h * 0.9f);
	g_assert_cmpfloat(tracker[1], >=, panel[1] + panel[3]);
}

/*
 * The M22 integration (batch 3's window review): in the classic
 * arrangement a banner line too wide to stay centred ("You are entering
 * Daggerfall.") is stepped aside from the quest tracker, and keeps
 * LF_HUD_LAYOUT_ASIDE_GAP clear of it instead of running up to its first
 * line.
 */
static void
test_banner_beside_tracker(void)
{
	g_autoptr(LfHudLayout) layout = NULL;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat messages[4];
	gfloat tracker[4];

	layout = new_layout();
	canvas_for(LF_HUD_ARRANGEMENT_CLASSIC, 1280, 800, &canvas_w, &canvas_h);
	lf_hud_layout_set_extent(layout, "quest-tracker", TRUE, 118.0f, 34.0f, 26.0f);
	lf_hud_layout_set_extent(layout, "messages", TRUE, 130.0f, 9.0f, 9.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_CLASSIC, canvas_w, canvas_h);
	g_assert_true(solved(layout, "messages", messages));
	g_assert_true(solved(layout, "quest-tracker", tracker));
	/* side by side in one row: the gap between them */
	if (messages[1] < tracker[1] + tracker[3] && tracker[1] < messages[1] + messages[3]) {
		if (messages[0] < tracker[0])
			g_assert_cmpfloat(tracker[0] - (messages[0] + messages[2]), >=, LF_HUD_LAYOUT_ASIDE_GAP - 0.01f);
		else
			g_assert_cmpfloat(messages[0] - (tracker[0] + tracker[2]), >=, LF_HUD_LAYOUT_ASIDE_GAP - 0.01f);
	}
	g_assert_false(overlap(messages, tracker));
}

/* short of room: the lowest priority shrinks, then goes; a piece too big
 * for its region gives way itself; the player's placement wins */
static void
test_room(void)
{
	g_autoptr(LfHudLayout) layout = NULL;
	gfloat rect[4];
	gfloat other[4];

	layout = lf_hud_layout_new();
	/* the right column: a tracker too tall for it */
	lf_hud_layout_set_extent(layout, "compass", TRUE, 69.0f, 17.0f, 17.0f);
	lf_hud_layout_set_extent(layout, "quest-tracker", TRUE, 118.0f, 400.0f, 30.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_true(solved(layout, "compass", rect));
	g_assert_true(solved(layout, "quest-tracker", other));
	g_assert_cmpfloat(other[3], ==, 30.0f);
	g_assert_false(lf_hud_layout_is_dropped(layout, "quest-tracker"));

	/* a piece wider than the canvas is dropped, the others stay */
	lf_hud_layout_set_extent(layout, "quest-herald", TRUE, 400.0f, 10.0f, 10.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_true(lf_hud_layout_is_dropped(layout, "quest-herald"));
	g_assert_false(solved(layout, "quest-herald", rect));
	g_assert_true(solved(layout, "compass", rect));

	/* two pieces of the lower left that cannot both fit: the lower priority goes */
	lf_hud_layout_clear_extents(layout);
	lf_hud_layout_set_extent(layout, "chat-lines", TRUE, 140.0f, 120.0f, 120.0f);
	lf_hud_layout_set_extent(layout, "compass", TRUE, 69.0f, 90.0f, 90.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_true(solved(layout, "compass", rect));
	g_assert_true(lf_hud_layout_is_dropped(layout, "chat-lines"));

	/* the player's placement stays where it is, the flow keeps clear */
	lf_hud_layout_clear_extents(layout);
	lf_hud_layout_set_extent(layout, "vitals", TRUE, 20.0f, 32.0f, 32.0f);
	lf_hud_layout_set_extent(layout, "mode-icon", TRUE, 24.0f, 12.0f, 12.0f);
	g_assert_true(lf_hud_layout_set_position(layout, "vitals", (gint)LRG_HUD_ANCHOR_TOP_LEFT, 2.0f, 2.0f));
	g_assert_true(lf_hud_layout_set_position(layout, "mode-icon", (gint)LRG_HUD_ANCHOR_TOP_LEFT, 10.0f, 10.0f));
	lf_hud_layout_reset(layout, "mode-icon");
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_true(solved(layout, "vitals", rect));
	g_assert_cmpfloat(rect[0], ==, 2.0f);
	g_assert_cmpfloat(rect[1], ==, 2.0f);
	g_assert_true(solved(layout, "mode-icon", other));
	g_assert_false(overlap(rect, other));

	/* hidden by the player: not laid out, takes no room */
	lf_hud_layout_set_hidden(layout, "mode-icon", TRUE);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_false(solved(layout, "mode-icon", other));
	g_assert_false(lf_hud_layout_is_dropped(layout, "mode-icon"));

	/* refused input */
	g_assert_false(lf_hud_layout_set_extent(layout, "no-such-piece", TRUE, 1.0f, 1.0f, 1.0f));
	g_assert_false(lf_hud_layout_set_extent(layout, "vitals", TRUE, NAN, 1.0f, 1.0f));
	g_assert_false(lf_hud_layout_set_flow(layout, "no-such-piece", LF_HUD_REGION_UNIT, LF_HUD_REGION_UNIT, 0, 0));
	g_assert_cmpuint(lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 0.0f, 200.0f), ==, 0);

	/* a piece of another module flows with one registration line */
	g_assert_true(lf_hud_layout_add_piece(layout, "mod-gauge", "Gauge", "ModGauge", FALSE,
	                                      (gint)LRG_HUD_ANCHOR_TOP_LEFT, 0.0f, 0.0f));
	g_assert_true(lf_hud_layout_set_flow(layout, "mod-gauge", LF_HUD_REGION_UNIT, LF_HUD_REGION_UNIT, 5, 30));
	g_assert_cmpint(lf_hud_layout_get_region(layout, "mod-gauge", LF_HUD_ARRANGEMENT_MODERN), ==,
	                LF_HUD_REGION_UNIT);
	lf_hud_layout_set_extent(layout, "mod-gauge", TRUE, 30.0f, 10.0f, 10.0f);
	lf_hud_layout_solve(layout, LF_HUD_ARRANGEMENT_MODERN, 320.0f, 200.0f);
	g_assert_true(solved(layout, "mod-gauge", other));
	g_assert_false(overlap(rect, other));
}

/* --- the real frames --- */

typedef struct {
	LfTsWorld    world;
	LfSession   *session;
	LfHud       *hud;
	LfUiManager *ui;
} Fx;

static void
fx_setup(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;

	(void)data;
	lf_ts_world_setup(&f->world);
	lf_tm_add_m3_data(f->world.arena2);
	saves = g_build_filename(f->world.root, "saves", NULL);
	g_object_set(f->world.config, "debug-seed", 7, "saves-dir", saves, "ui-modern-hud", TRUE,
	             "debug-god-mode", TRUE, NULL);
	f->session = lf_ts_world_new_session(&f->world);
	options = lf_new_game_options_new_from_config(f->world.config);
	g_assert_true(lf_new_game_start(f->session, options, &error));
	g_assert_no_error(error);
	f->hud = lf_hud_get_for_session(f->session);
	f->ui = lf_ui_manager_new(f->world.config, f->world.hooks);
	g_assert_true(lf_ui_hud_create(f->ui, f->session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(f->ui, f->session, &error));
	g_assert_no_error(error);
}

static void
fx_teardown(
	Fx            *f,
	gconstpointer  data
){
	(void)data;
	g_clear_object(&f->ui);
	g_clear_object(&f->session);
	lf_ts_world_teardown(&f->world);
}

/* the raw pieces' claims (as their draws make them every frame) */
static void
claim_raw(Fx *f)
{
	static const struct {
		const gchar *id;
		gfloat       width;
		gfloat       height;
	} raw[] = {
		{ "online-status", 90.0f, 8.0f }, { "chat-lines", 120.0f, 30.0f }, { "party-frames", 36.0f, 34.0f },
		{ "journey", 140.0f, 8.0f }, { "boss-bar", 70.0f, 8.0f }, { "helm-line", 100.0f, 8.0f },
		{ "condition", 11.0f, 36.0f }, { "debug-line", 110.0f, 14.0f }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(raw); i++)
		(void)lf_ui_hud_pieces_claim(f->ui, raw[i].id, raw[i].width, raw[i].height, 0.0f, NULL);
}

/* one UI frame at @w x @h: update, layout (the HUD pass inside) */
static void
tick(
	Fx   *f,
	gint  w,
	gint  h
){
	guint i;

	/* as the game: every frame the raw pieces claim, the UI updates and
	 * lays out (a few frames, so the pieces settle) */
	for (i = 0; i < 3; i++) {
		claim_raw(f);
		lf_ui_manager_update(f->ui, 1.0 / 60.0);
		lf_ui_manager_layout(f->ui, w, h);
	}
}

/* a pile of items 1.5 m ahead, looked at (the tooltip and the plaque) */
static void
pile_ahead(Fx *f)
{
	g_autoptr(LfContainer) container = NULL;
	LfItemTemplateTable *templates;
	gfloat eye[3];
	gfloat dir[3];
	gfloat feet[3];
	gfloat at[3];
	gfloat d[3];
	gfloat yaw;
	gfloat len;
	guint i;

	g_assert_true(lf_session_get_player_ray(f->session, eye, dir));
	lf_session_get_player_look(f->session, &yaw, NULL);
	lf_session_get_player_position(f->session, feet);
	at[0] = eye[0] + sinf(yaw * (gfloat)G_PI / 180.0f) * 1.5f;
	at[1] = feet[1];
	at[2] = eye[2] + cosf(yaw * (gfloat)G_PI / 180.0f) * 1.5f;
	container = lf_container_new(LF_CONTAINER_KIND_RANDOM_TREASURE, G_GUINT64_CONSTANT(0xFFF0000000000001), at);
	templates = lf_session_get_item_templates(f->session);
	for (i = 0; i < 4; i++) {
		g_autoptr(LfItem) item = NULL;
		g_autoptr(GError) error = NULL;

		item = lf_item_new_weapon(templates, (gint)(i % 3), 1, &error);
		g_assert_no_error(error);
		lf_item_collection_add(lf_container_get_items(container), item);
	}
	lf_loot_system_add(lf_session_get_loot(f->session), container);
	d[0] = at[0] - eye[0];
	d[1] = at[1] + 0.2f - eye[1];
	d[2] = at[2] - eye[2];
	len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	lf_session_set_player_look(f->session, (gfloat)(atan2((gdouble)d[0], (gdouble)d[2]) * 180.0 / G_PI),
	                           (gfloat)(asin((gdouble)(d[1] / len)) * 180.0 / G_PI));
	lf_hud_update(f->hud, 1.0 / 60.0);
}

/* what a frame piece draws: the union of its shown drawing descendants */
static void
drawn_walk(
	LfUiFrame *frame,
	gfloat    *acc,
	gboolean  *valid
){
	LfUiRect r;
	guint i;

	if (!lf_ui_frame_is_shown(frame))
		return;
	if ((LF_IS_UI_TEXTURE(frame) || LF_IS_UI_FONT_STRING(frame) || LF_IS_UI_BUTTON(frame)) &&
	    lf_ui_frame_get_rect(frame, &r) && r.width > 0.0f && r.height > 0.0f &&
	    (!LF_IS_UI_FONT_STRING(frame) || lf_ui_font_string_get_text(LF_UI_FONT_STRING(frame)) != NULL)) {
		if (!*valid) {
			acc[0] = r.x;
			acc[1] = r.y;
			acc[2] = r.x + r.width;
			acc[3] = r.y + r.height;
			*valid = TRUE;
		} else {
			acc[0] = MIN(acc[0], r.x);
			acc[1] = MIN(acc[1], r.y);
			acc[2] = MAX(acc[2], r.x + r.width);
			acc[3] = MAX(acc[3], r.y + r.height);
		}
	}
	for (i = 0; i < lf_ui_frame_get_child_count(frame); i++)
		drawn_walk(lf_ui_frame_get_child(frame, i), acc, valid);
}

/* every laid-out piece's real rectangle: frames' drawings, raw pieces' places */
static void
check_frames(
	Fx          *f,
	const gchar *what
){
	g_auto(GStrv) ids = NULL;
	LfHudLayout *layout;
	gfloat rects[96][4];
	const gchar *names[96];
	gfloat canvas_w;
	gfloat canvas_h;
	guint n;
	guint i;
	guint j;

	layout = lf_hud_get_layout(f->hud);
	ids = lf_hud_layout_get_pieces(layout);
	lf_ui_manager_get_canvas_size(f->ui, &canvas_w, &canvas_h);
	n = 0;
	for (i = 0; ids[i] != NULL && n < G_N_ELEMENTS(rects); i++) {
		LfUiFrame *frame;
		gfloat acc[4];
		gboolean valid;

		if (!lf_ui_hud_pieces_is_laid_out(f->ui, ids[i]) ||
		    lf_hud_layout_get_region(layout, ids[i], LF_HUD_ARRANGEMENT_MODERN) == LF_HUD_REGION_NONE)
			continue;
		frame = lf_ui_manager_get_frame(f->ui, lf_hud_layout_get_frame_name(layout, ids[i]));
		valid = FALSE;
		if (frame != NULL) {
			if (g_strcmp0(ids[i], "action-bars") == 0) {
				LfUiRect r;

				valid = lf_ui_action_bars_get_bounds(f->ui, &r);
				acc[0] = r.x;
				acc[1] = r.y;
				acc[2] = r.x + r.width;
				acc[3] = r.y + r.height;
			} else {
				drawn_walk(frame, acc, &valid);
			}
		} else {
			LfUiRect r;

			valid = lf_ui_hud_pieces_get_piece_rect(f->ui, ids[i], &r);
			acc[0] = r.x;
			acc[1] = r.y;
			acc[2] = r.x + r.width;
			acc[3] = r.y + r.height;
		}
		if (!valid)
			continue;
		names[n] = ids[i];
		rects[n][0] = acc[0];
		rects[n][1] = acc[1];
		rects[n][2] = acc[2] - acc[0];
		rects[n][3] = acc[3] - acc[1];
		if (rects[n][0] < -0.01f || rects[n][1] < -0.01f || acc[2] > canvas_w + 0.01f || acc[3] > canvas_h + 0.01f)
			g_error("%s: %s off the canvas: %.1f,%.1f %.1fx%.1f", what, ids[i], rects[n][0], rects[n][1],
			        rects[n][2], rects[n][3]);
		n++;
	}
	for (i = 0; i < n; i++) {
		for (j = i + 1; j < n; j++) {
			if (overlap(rects[i], rects[j]))
				g_error("%s: %s (%.1f,%.1f %.1fx%.1f) covers %s (%.1f,%.1f %.1fx%.1f)", what, names[i],
				        rects[i][0], rects[i][1], rects[i][2], rects[i][3], names[j], rects[j][0],
				        rects[j][1], rects[j][2], rects[j][3]);
		}
	}
	if (n < 4) {
		for (i = 0; i < n; i++)
			g_printerr("%s: %s %.1f,%.1f %.1fx%.1f\n", what, names[i], rects[i][0], rects[i][1], rects[i][2],
			           rects[i][3]);
		g_printerr("%s: dropped %s\n", what, "");
	}
	g_assert_cmpuint(n, >=, 4);
}

/* a classic font of fixed 6x7 cells, every glyph 4 wide (the wrap test) */
static GBytes *
build_wrap_font(void)
{
	GByteArray *b;
	guint i;

	b = g_byte_array_new();
	lf_tw_u16(b, 6);
	lf_tw_u16(b, 7);
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++) {
		lf_tw_u16(b, (guint16)(4 + LF_FNT_GLYPH_COUNT * 4 + i * LF_FNT_GLYPH_DATA_LENGTH));
		lf_tw_u16(b, 4);
	}
	for (i = 0; i < LF_FNT_GLYPH_COUNT; i++)
		lf_tw_zeros(b, LF_FNT_GLYPH_DATA_LENGTH);
	return g_byte_array_free_to_bytes(b);
}

static void
test_frames(
	Fx            *f,
	gconstpointer  data
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfUiSkinPlus) skin = NULL;
	LfEnemy *enemy;
	gfloat feet[3];
	guint r;
	guint t;

	(void)data;
	/* the modern arrangement on the plus skin's canvas (unloaded: the
	 * canvas only; the fixture's fonts are the classic ones) */
	g_object_set(f->world.config, "ui-skin", LF_UI_SKIN_KIND_PLUS, NULL);
	skin = lf_ui_skin_plus_new();
	lf_ui_manager_set_skin(f->ui, LF_UI_SKIN(skin));

	/* the tooltip and the plaque, a target, a pickup, messages */
	pile_ahead(f);
	lf_session_get_player_position(f->session, feet);
	feet[0] += 10.0f;
	enemy = lf_entity_manager_spawn_enemy(lf_session_get_entities(f->session), 0, feet, &error);
	g_assert_no_error(error);
	lf_entity_damage(LF_ENTITY(enemy), 1, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(lf_session_get_player(f->session)));
	lf_hud_update(f->hud, 1.0 / 60.0);
	lf_ui_hud_add_message(f->ui, "A message line across the top");
	lf_ui_hud_add_message(f->ui, "Another one under it");

	for (r = 0; r < G_N_ELEMENTS(resolutions); r++) {
		for (t = 0; t < G_N_ELEMENTS(text_scales); t++) {
			g_autofree gchar *what = NULL;

			what = g_strdup_printf("frames %dx%d text %.2f", resolutions[r][0], resolutions[r][1], text_scales[t]);
			g_object_set(f->world.config, "ui-hud-text-scale", text_scales[t], NULL);
			tick(f, resolutions[r][0], resolutions[r][1]);
			check_frames(f, what);
			/* the pieces shown here are laid out, not dropped, at text 1 */
			if (text_scales[t] == 1.0) {
				g_assert_true(lf_ui_hud_pieces_is_laid_out(f->ui, "world-tooltip"));
				g_assert_true(lf_ui_hud_pieces_is_laid_out(f->ui, "quick-loot"));
				g_assert_true(lf_ui_hud_pieces_is_laid_out(f->ui, "target-frame"));
				g_assert_true(lf_ui_hud_pieces_is_laid_out(f->ui, "vitals"));
				g_assert_true(lf_ui_hud_pieces_is_laid_out(f->ui, "compass"));
			}
		}
	}

	/* the classic skin's arrangement with the modern pieces on */
	g_object_set(f->world.config, "ui-skin", LF_UI_SKIN_KIND_CLASSIC, "ui-hud-text-scale", 1.0, NULL);
	lf_ui_manager_set_skin(f->ui, NULL);
	tick(f, 1280, 800);
	check_frames(f, "classic 1280x800");

	/* the gaps batch 2 integration: a message wider than the banner wraps
	 * between words into rows that fit (none past the screen's edge) */
	{
		g_autoptr(LfUiSkinClassic) classic = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFntFile) fnt = NULL;
		guint before;
		guint i;

		/* a skin that measures text: a classic font of our own */
		bytes = build_wrap_font();
		fnt = lf_fnt_file_new_from_bytes(bytes, &error);
		g_assert_no_error(error);
		classic = lf_ui_skin_classic_new();
		lf_ui_skin_classic_add_font(classic, "FONT0003.FNT", fnt);
		lf_ui_manager_set_skin(f->ui, LF_UI_SKIN(classic));
		before = lf_ui_hud_get_message_count(f->ui);
		lf_ui_hud_add_message(f->ui, "Your crew boards the galleon and fights across its deck while "
		                      "the enemy's hands fall back to the stern and the captain calls for quarter");
		g_assert_cmpuint(lf_ui_hud_get_message_count(f->ui), >, before + 1);
		tick(f, 1280, 800);
		check_frames(f, "classic 1280x800, a long message");
		for (i = 1; i <= 4; i++) {
			g_autofree gchar *name = g_strdup_printf("HudMessageRow%u", i);
			LfUiFrame *row;
			LfUiRect rect;
			gfloat canvas_w;
			gfloat canvas_h;

			row = lf_ui_manager_get_frame(f->ui, name);
			if (row == NULL || !lf_ui_frame_is_shown(row))
				continue;
			lf_ui_manager_get_canvas_size(f->ui, &canvas_w, &canvas_h);
			lf_ui_frame_get_rect(row, &rect);
			g_assert_cmpfloat(rect.x, >=, 0.0f);
			g_assert_cmpfloat(rect.x + rect.width, <=, canvas_w);
		}
	}

	/* a raw piece without a claim for four passes takes no room */
	for (r = 0; r < 5; r++)
		lf_ui_manager_layout(f->ui, 1280, 800);
	g_assert_false(lf_ui_hud_pieces_is_laid_out(f->ui, "journey"));
	g_assert_false(lf_ui_hud_pieces_claim(f->ui, "journey", 0.0f, 8.0f, 0.0f, NULL));
}

/* --- the modern UI preset (--modern-ui, the options window's row) --- */

static void
test_modern_ui_preset(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *manual = NULL;
	g_autofree gchar *page = NULL;
	g_autofree gchar *main_c = NULL;
	g_autofree gchar *source = NULL;
	const gchar * const *settings;
	gboolean on;
	gint skin;
	guint i;

	config = lf_config_new();
	g_assert_false(lf_config_is_modern_ui(config));
	g_assert_true(lf_config_apply_modern_ui(config, &error));
	g_assert_no_error(error);
	g_assert_true(lf_config_is_modern_ui(config));
	g_object_get(config, "ui-skin", &skin, "ui-modern-hud", &on, NULL);
	g_assert_cmpint(skin, ==, LF_UI_SKIN_KIND_PLUS);
	g_assert_true(on);
	g_object_get(config, "ui-item-tooltips", &on, NULL);
	g_assert_true(on);
	g_object_get(config, "ui-modern-talk-style", &on, NULL);
	g_assert_true(on);
	/* the modern HUD's pieces follow (lf_config_get_hud_piece()) */
	g_assert_true(lf_config_get_hud_piece(config, "ui-target-frame"));

	/* a -s after it still overrides one option; the preset is then off */
	g_assert_true(lf_config_set_from_string(config, "ui.skin", "modern", &error));
	g_assert_no_error(error);
	g_assert_false(lf_config_is_modern_ui(config));

	/* the row's off: every option back to its default */
	lf_config_clear_modern_ui(config);
	g_object_get(config, "ui-skin", &skin, "ui-modern-hud", &on, NULL);
	g_assert_cmpint(skin, ==, LF_UI_SKIN_KIND_CLASSIC);
	g_assert_false(on);
	g_assert_false(lf_config_get_hud_piece(config, "ui-target-frame"));

	/* every setting is a real option and named in the manual and --help */
	manual = g_build_filename(LF_DEV_PROJECT_DIR, "docs", "manual", "command-line.org", NULL);
	g_assert_true(g_file_get_contents(manual, &page, NULL, &error));
	g_assert_no_error(error);
	main_c = g_build_filename(LF_DEV_PROJECT_DIR, "src", "main.c", NULL);
	g_assert_true(g_file_get_contents(main_c, &source, NULL, &error));
	g_assert_no_error(error);
	g_assert_nonnull(strstr(page, "=--modern-ui="));
	g_assert_nonnull(strstr(source, "\"modern-ui\""));
	settings = lf_config_get_modern_ui_settings();
	g_assert_cmpuint(g_strv_length((gchar **)settings), >=, 4);
	for (i = 0; settings[i] != NULL; i++) {
		g_auto(GStrv) kv = NULL;
		g_autofree gchar *mention = NULL;

		kv = g_strsplit(settings[i], "=", 2);
		g_assert_true(lf_config_set_from_string(config, kv[0], kv[1], &error));
		g_assert_no_error(error);
		mention = g_strdup_printf("=%s", kv[0]);
		g_assert_nonnull(strstr(page, mention));
		g_assert_nonnull(strstr(source, kv[0]));
	}
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/hud-overlap/regions", test_regions);
	g_test_add_func("/hud-overlap/arrangements", test_arrangements);
	g_test_add_func("/hud-overlap/addon-panel", test_addon_panel_clears_right_column);
	g_test_add_func("/hud-overlap/banner-beside-tracker", test_banner_beside_tracker);
	g_test_add_func("/hud-overlap/room", test_room);
	g_test_add_func("/hud-overlap/modern-ui-preset", test_modern_ui_preset);
	g_test_add("/hud-overlap/frames", Fx, NULL, fx_setup, test_frames, fx_teardown);
	return g_test_run();
}
