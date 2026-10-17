/*
 * lf-ui-professions.c - the professions, recipes and materials bag windows, the fishing HUD
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.1 (docs/professions/professions.org, "On screen").  Frames:
 *
 *   ProfessionsWindow    rows (a profession each: rank, skill / cap,
 *                        specialisation), details, Learn, Train, the two
 *                        specialisation buttons, Recipes, Bag, Close
 *   RecipesWindow        rows (the profession's recipes in their skill
 *                        colours, unknown ones dimmed), details (reagents
 *                        held / needed, the station, the masterwork
 *                        odds), the timing act bar, Craft / Strike,
 *                        Learn, Back, Close
 *   MaterialsBagWindow   rows (a stack each in its tier's colour), details,
 *                        Eat, Bait, paging, Close
 *   HudFishing           the cast's line and the bite's timing act
 *
 * Each window keeps the text of its rows and details for scripts and
 * tests (lf_ui_professions_get_line()).
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "professions/lf-professions-private.h"

#include <string.h>

#define PROF_UI_STATE_KEY "lf-ui-professions"
#define N_WINDOWS         (3)
#define ROWS              LF_UI_PROFESSIONS_ROWS
#define DETAILS           (9)
#define ROW_H             (9.0f)
#define TOP               (20.0f)
#define LIST_W            (176.0f)
#define DETAIL_X          (190.0f)
#define DETAIL_W          (124.0f)
#define BAR_X             (190.0f)
#define BAR_Y             (110.0f)
#define BAR_W             (124.0f)
#define BAR_H             (8.0f)
#define HUD_W             (170.0f)
#define HUD_H             (24.0f)

/* the windows, by index */
enum {
	WIN_PROFESSIONS,
	WIN_RECIPES,
	WIN_BAG
};

/* what the buttons do (id = window * 1000 + code; rows are codes 0 ..) */
enum {
	CODE_LEARN = 100,
	CODE_TRAIN,
	CODE_SPEC_A,
	CODE_SPEC_B,
	CODE_RECIPES,
	CODE_BAG,
	CODE_CLOSE,
	CODE_CRAFT,
	CODE_LEARN_RECIPE,
	CODE_BACK,
	CODE_EAT,
	CODE_BAIT,
	CODE_PREVIOUS,
	CODE_NEXT
};

typedef struct {
	const gchar *suffix;
	const gchar *label;
	gfloat       x;
	gfloat       y;
	gfloat       width;
	gint         code;
} ButtonSpec;

static const ButtonSpec professions_buttons[] = {
	{ "Learn", "Learn", 190.0f, 154.0f, 60.0f, CODE_LEARN },
	{ "Train", "Train", 254.0f, 154.0f, 60.0f, CODE_TRAIN },
	{ "SpecA", "", 190.0f, 166.0f, 60.0f, CODE_SPEC_A },
	{ "SpecB", "", 254.0f, 166.0f, 60.0f, CODE_SPEC_B },
	{ "Recipes", "Recipes", 190.0f, 186.0f, 40.0f, CODE_RECIPES },
	{ "Bag", "Bag", 232.0f, 186.0f, 40.0f, CODE_BAG },
	{ "Close", "Close", 274.0f, 186.0f, 40.0f, CODE_CLOSE }
};

static const ButtonSpec recipes_buttons[] = {
	{ "Craft", "Craft", 190.0f, 154.0f, 60.0f, CODE_CRAFT },
	{ "Learn", "Learn", 254.0f, 154.0f, 60.0f, CODE_LEARN_RECIPE },
	{ "Back", "Back", 190.0f, 186.0f, 60.0f, CODE_BACK },
	{ "Close", "Close", 254.0f, 186.0f, 60.0f, CODE_CLOSE }
};

static const ButtonSpec bag_buttons[] = {
	{ "Eat", "Eat", 190.0f, 154.0f, 60.0f, CODE_EAT },
	{ "Bait", "Use as bait", 254.0f, 154.0f, 60.0f, CODE_BAIT },
	{ "Previous", "<", 190.0f, 170.0f, 30.0f, CODE_PREVIOUS },
	{ "Next", ">", 222.0f, 170.0f, 30.0f, CODE_NEXT },
	{ "Close", "Close", 254.0f, 186.0f, 60.0f, CODE_CLOSE }
};

static const gchar *const root_names[N_WINDOWS] = {
	LF_UI_PROFESSIONS_WINDOW_NAME, LF_UI_RECIPES_WINDOW_NAME, LF_UI_MATERIALS_BAG_WINDOW_NAME
};

static const LfUiWindowKind kinds[N_WINDOWS] = {
	LF_UI_WINDOW_KIND_PROFESSIONS, LF_UI_WINDOW_KIND_RECIPES, LF_UI_WINDOW_KIND_MATERIALS_BAG
};

typedef struct {
	GWeakRef   session;
	LfHookBus *hooks;                   /* owned, nullable */
	guint      update_id;
	guint      draw_id;
	guint64    last_tick;               /* the session's tick at the last drawn frame */
	gint64     last_time;               /* monotonic microseconds of the last drawn frame */
	gint       selected[N_WINDOWS];     /* the selected row, -1 none */
	gchar     *profession;              /* the recipes window's */
	guint      bag_offset;              /* the bag's first stack shown */
	gchar     *rows[N_WINDOWS][ROWS];
	gchar     *ids[N_WINDOWS][ROWS];    /* what each row stands for */
	gchar     *details[N_WINDOWS][DETAILS];
	gchar     *hud;
	gboolean   was_crafting;
} ProfUiState;

static void
prof_ui_state_free(gpointer data)
{
	ProfUiState *state;
	guint i;
	guint j;

	state = (ProfUiState *)data;
	if (state->hooks != NULL && state->update_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->update_id);
	if (state->hooks != NULL && state->draw_id != 0)
		lf_hook_bus_disconnect(state->hooks, state->draw_id);
	g_clear_object(&state->hooks);
	g_weak_ref_clear(&state->session);
	for (i = 0; i < N_WINDOWS; i++) {
		for (j = 0; j < ROWS; j++) {
			g_free(state->rows[i][j]);
			g_free(state->ids[i][j]);
		}
		for (j = 0; j < DETAILS; j++)
			g_free(state->details[i][j]);
	}
	g_free(state->profession);
	g_free(state->hud);
	g_free(state);
}

static ProfUiState *
prof_ui_state(LfUiManager *ui)
{
	return (ProfUiState *)g_object_get_data(G_OBJECT(ui), PROF_UI_STATE_KEY);
}

static gint
window_of(LfUiWindowKind kind)
{
	guint i;

	for (i = 0; i < N_WINDOWS; i++)
		if (kinds[i] == kind)
			return (gint)i;
	return -1;
}

/* the session's professions, or NULL */
static LfProfessions *
professions_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	return session != NULL ? lf_professions_get_for_session(session) : NULL;
}

static gboolean
professions_on(LfUiWindows *w)
{
	LfProfessions *professions;

	professions = professions_of(w);
	return professions != NULL && lf_professions_is_enabled(professions);
}

static LfEntity *
player_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	LfPlayer *player;

	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_session_get_player(session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

/* a message on the HUD (refusals, results) */
static void
say(
	LfUiWindows *w,
	const gchar *text
){
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	if (session != NULL && text != NULL)
		lf_session_post_message(session, text);
}

/* =========================================================================
 * Rows and details
 * ========================================================================= */

static void
set_row(
	LfUiWindows *w,
	gint         win,
	guint        row,
	const gchar *id,
	const gchar *text,
	gfloat       r,
	gfloat       g,
	gfloat       b
){
	ProfUiState *state;
	LfUiFrame *frame;

	state = prof_ui_state(w->ui);
	g_free(state->rows[win][row]);
	g_free(state->ids[win][row]);
	state->rows[win][row] = g_strdup(text);
	state->ids[win][row] = g_strdup(id);
	frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%uText", root_names[win], row);
	if (frame == NULL)
		return;
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	if (state->selected[win] == (gint)row && text != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 1.0f, 1.0f, 0.55f, 1.0f);
	else
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), r, g, b, 1.0f);
}

static void
set_detail(
	LfUiWindows *w,
	gint         win,
	guint        line,
	const gchar *text
){
	ProfUiState *state;
	g_autofree gchar *name = NULL;

	state = prof_ui_state(w->ui);
	g_free(state->details[win][line]);
	state->details[win][line] = g_strdup(text);
	name = g_strdup_printf("%sDetail%u", root_names[win], line);
	lf_ui_win_set_text(w, name, text);
}

static void
set_button(
	LfUiWindows *w,
	gint         win,
	const gchar *suffix,
	const gchar *label
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	name = g_strdup_printf("%s%s", root_names[win], suffix);
	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame == NULL)
		return;
	if (label == NULL) {
		lf_ui_frame_hide(frame);
		return;
	}
	lf_ui_button_set_text(LF_UI_BUTTON(frame), label);
	lf_ui_frame_show(frame);
}

/* the selected row's id of window @win, or NULL */
static const gchar *
selected_id(
	LfUiWindows *w,
	gint         win
){
	ProfUiState *state;

	state = prof_ui_state(w->ui);
	if (state->selected[win] < 0 || state->selected[win] >= ROWS)
		return NULL;
	return state->ids[win][state->selected[win]];
}

/* the colour of a recipe by the skill (libregnum's bands) */
static void
difficulty_color(
	LrgSkillDifficulty  difficulty,
	gfloat             *r,
	gfloat             *g,
	gfloat             *b
){
	switch (difficulty) {
	case LRG_SKILL_DIFFICULTY_ORANGE:
		*r = 1.0f; *g = 0.5f; *b = 0.15f;
		return;
	case LRG_SKILL_DIFFICULTY_YELLOW:
		*r = 1.0f; *g = 0.9f; *b = 0.2f;
		return;
	case LRG_SKILL_DIFFICULTY_GREEN:
		*r = 0.3f; *g = 0.95f; *b = 0.3f;
		return;
	case LRG_SKILL_DIFFICULTY_GREY:
		*r = 0.6f; *g = 0.6f; *b = 0.6f;
		return;
	case LRG_SKILL_DIFFICULTY_UNAVAILABLE:
	default:
		*r = 0.85f; *g = 0.25f; *b = 0.2f;
		return;
	}
}

/* --- the professions window --- */

static void
refresh_professions(LfUiWindows *w)
{
	g_auto(GStrv) ids = NULL;
	LfProfessions *p;
	LfProfessionsTable *table;
	const LfPtProfession *def;
	const gchar *id;
	guint i;

	p = professions_of(w);
	if (p == NULL)
		return;
	table = lf_professions_get_table(p);
	ids = lf_professions_table_get_profession_ids(table);
	for (i = 0; i < ROWS; i++) {
		g_autofree gchar *text = NULL;

		if (ids[0] == NULL || i >= g_strv_length(ids)) {
			set_row(w, WIN_PROFESSIONS, i, NULL, NULL, 1.0f, 1.0f, 1.0f);
			continue;
		}
		if (lf_professions_knows(p, ids[i]))
			text = g_strdup_printf("%-15s %-10s %u/%u", lf_professions_table_get_name(table, ids[i]),
			                       lf_professions_get_rank_name(p, ids[i]), lf_professions_get_skill(p, ids[i]),
			                       lf_professions_get_max_skill(p, ids[i]));
		else
			text = g_strdup_printf("%-15s -", lf_professions_table_get_name(table, ids[i]));
		set_row(w, WIN_PROFESSIONS, i, ids[i], text, lf_professions_knows(p, ids[i]) ? 0.95f : 0.6f,
		        lf_professions_knows(p, ids[i]) ? 0.95f : 0.6f, lf_professions_knows(p, ids[i]) ? 0.9f : 0.6f);
	}

	/* the selection's details and buttons */
	id = selected_id(w, WIN_PROFESSIONS);
	def = lf_professions_table_find_profession(table, id);
	for (i = 0; i < DETAILS; i++)
		set_detail(w, WIN_PROFESSIONS, i, NULL);
	set_button(w, WIN_PROFESSIONS, "SpecA", NULL);
	set_button(w, WIN_PROFESSIONS, "SpecB", NULL);
	if (def == NULL) {
		set_detail(w, WIN_PROFESSIONS, 0, "Choose a profession.");
		return;
	}
	set_detail(w, WIN_PROFESSIONS, 0, def->name);
	set_detail(w, WIN_PROFESSIONS, 1, def->category == LRG_PROFESSION_CATEGORY_GATHERING ? "Gathering"
	           : def->category == LRG_PROFESSION_CATEGORY_CRAFTING ? "Crafting" : "Service");
	if (lf_professions_knows(p, id)) {
		g_autoptr(GError) error = NULL;
		g_autofree gchar *skill = NULL;
		g_autofree gchar *next = NULL;
		gint cost;

		skill = g_strdup_printf("%s, skill %u of %u", lf_professions_get_rank_name(p, id),
		                        lf_professions_get_skill(p, id), lf_professions_get_max_skill(p, id));
		set_detail(w, WIN_PROFESSIONS, 2, skill);
		cost = lf_professions_get_train_cost(p, id, player_of(w) != NULL ? (guint)lf_entity_get_level(player_of(w))
		                                                                 : 1000u, &error);
		next = cost >= 0 ? g_strdup_printf("Next rank: %d gold", cost) : g_strdup("Next rank: not yet");
		set_detail(w, WIN_PROFESSIONS, 3, next);
		if (lf_professions_get_specialisation(p, id) != NULL) {
			g_autofree gchar *key = g_strdup_printf("%s/%s", id, lf_professions_get_specialisation(p, id));
			g_autofree gchar *spec = g_strdup_printf("Specialised: %s", lf_professions_table_get_name(table, key));

			set_detail(w, WIN_PROFESSIONS, 4, spec);
		} else {
			for (i = 0; i < def->specs->len && i < 2; i++)
				set_button(w, WIN_PROFESSIONS, i == 0 ? "SpecA" : "SpecB",
				           ((const LfPtSpec *)g_ptr_array_index(def->specs, i))->name);
		}
	} else {
		set_detail(w, WIN_PROFESSIONS, 2, "Not learned");
	}
	set_detail(w, WIN_PROFESSIONS, 5, def->description);
}

/* --- the recipes window --- */

static void
refresh_act(LfUiWindows *w)
{
	LfProfessions *p;
	LfTimingAct *act;
	LfUiFrame *frame;
	gdouble start;
	gdouble width;
	gdouble perfect;

	p = professions_of(w);
	act = p != NULL ? lf_professions_get_craft_act(p) : NULL;
	lf_ui_win_set_shown(w, LF_UI_RECIPES_WINDOW_NAME "Bar", act != NULL);
	set_button(w, WIN_RECIPES, "Craft", act != NULL ? "Strike!" : "Craft");
	if (act == NULL)
		return;
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	frame = lf_ui_win_get(w, LF_UI_RECIPES_WINDOW_NAME "BarZone", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)(start * BAR_W), 0.0f, (gfloat)(width * BAR_W), BAR_H);
	frame = lf_ui_win_get(w, LF_UI_RECIPES_WINDOW_NAME "BarPerfect", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)((start + (width - perfect) / 2.0) * BAR_W), 0.0f,
		                (gfloat)(perfect * BAR_W), BAR_H);
	frame = lf_ui_win_get(w, LF_UI_RECIPES_WINDOW_NAME "BarCursor", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)(lf_timing_act_get_position(act) * (BAR_W - 2.0f)), -1.0f, 2.0f,
		                BAR_H + 2.0f);
}

static void
refresh_recipes(LfUiWindows *w)
{
	ProfUiState *state;
	g_auto(GStrv) ids = NULL;
	g_autofree gchar *title = NULL;
	LfProfessions *p;
	LfProfessionsTable *table;
	const LfPtRecipe *r;
	const gchar *id;
	guint skill;
	guint i;

	p = professions_of(w);
	state = prof_ui_state(w->ui);
	if (p == NULL)
		return;
	table = lf_professions_get_table(p);
	skill = lf_professions_get_skill(p, state->profession);
	title = g_strdup_printf("%s recipes (skill %u)",
	                        state->profession != NULL ? lf_professions_table_get_name(table, state->profession)
	                                                  : "No", skill);
	lf_ui_win_set_text(w, LF_UI_RECIPES_WINDOW_NAME "Title", title);
	ids = state->profession != NULL ? lf_professions_table_get_recipe_ids(table, state->profession) : g_new0(gchar *, 1);
	for (i = 0; i < ROWS; i++) {
		g_autofree gchar *text = NULL;
		gfloat cr;
		gfloat cg;
		gfloat cb;

		if (i >= g_strv_length(ids)) {
			set_row(w, WIN_RECIPES, i, NULL, NULL, 1.0f, 1.0f, 1.0f);
			continue;
		}
		r = lf_professions_table_find_recipe(table, ids[i]);
		if (lf_professions_knows_recipe(p, ids[i])) {
			difficulty_color(lrg_skill_band_get_difficulty(lrg_recipe_def_get_band(r->def), skill), &cr, &cg, &cb);
			text = g_strdup_printf("%-20s %3d", r->name, r->skill);
		} else {
			cr = cg = cb = 0.45f;
			text = g_strdup_printf("%-20s %3d  (%dg)", r->name, r->skill, r->cost);
		}
		set_row(w, WIN_RECIPES, i, ids[i], text, cr, cg, cb);
	}

	/* the selection: reagents held / needed, the station, the odds */
	for (i = 0; i < DETAILS; i++)
		set_detail(w, WIN_RECIPES, i, NULL);
	id = selected_id(w, WIN_RECIPES);
	r = lf_professions_table_find_recipe(table, id);
	if (r == NULL) {
		set_detail(w, WIN_RECIPES, 0, "Choose a recipe.");
	} else {
		g_autofree gchar *station = NULL;
		g_autofree gchar *odds = NULL;
		guint line;

		set_detail(w, WIN_RECIPES, 0, r->name);
		line = 1;
		for (i = 0; i < r->reagents->len && line < DETAILS - 2; i++, line++) {
			const LfPtYield *y = (const LfPtYield *)g_ptr_array_index(r->reagents, i);
			g_autofree gchar *text = g_strdup_printf("%d/%d %s", lf_materials_bag_get_total(lf_professions_get_bag(p),
			                                                                                y->material),
			                                         y->lo, lf_professions_table_get_name(table, y->material));

			set_detail(w, WIN_RECIPES, line, text);
		}
		station = g_strdup_printf("At: %s%s", r->station != NULL ? lf_professions_table_get_name(table, r->station)
		                                                         : "anywhere",
		                          lf_professions_station_available(p, r->station) ? "" : " (not here)");
		set_detail(w, WIN_RECIPES, line++, station);
		odds = g_strdup_printf("Masterwork: %d.%d%%", lf_professions_get_masterwork_chance(p, r->id,
		                                                                                    LF_TIMING_GRADE_GOOD) / 10,
		                       lf_professions_get_masterwork_chance(p, r->id, LF_TIMING_GRADE_GOOD) % 10);
		set_detail(w, WIN_RECIPES, line, odds);
	}
	lf_ui_win_set_text(w, LF_UI_RECIPES_WINDOW_NAME "Result", lf_professions_get_last_result(p));
	refresh_act(w);
}

/* --- the bag window --- */

static void
refresh_bag(LfUiWindows *w)
{
	ProfUiState *state;
	LfProfessions *p;
	LfProfessionsTable *table;
	LfMaterialsBag *bag;
	const LfPtMaterial *m;
	const gchar *id;
	g_autofree gchar *weight = NULL;
	guint count;
	guint i;

	p = professions_of(w);
	state = prof_ui_state(w->ui);
	if (p == NULL)
		return;
	table = lf_professions_get_table(p);
	bag = lf_professions_get_bag(p);
	count = lf_materials_bag_get_stack_count(bag);
	if (state->bag_offset >= count)
		state->bag_offset = count > 0 ? (count - 1) / ROWS * ROWS : 0;
	for (i = 0; i < ROWS; i++) {
		g_autofree gchar *text = NULL;
		g_autofree gchar *key = NULL;
		const gchar *material;
		LfItemTier tier;
		gint units;
		gfloat r;
		gfloat g;
		gfloat b;

		if (!lf_materials_bag_get_stack(bag, state->bag_offset + i, &material, &tier, &units)) {
			set_row(w, WIN_BAG, i, NULL, NULL, 1.0f, 1.0f, 1.0f);
			continue;
		}
		text = g_strdup_printf("%-20s x%d", lf_professions_table_get_name(table, material) != NULL
		                       ? lf_professions_table_get_name(table, material) : material, units);
		key = g_strdup(material);
		lf_item_tier_get_color(tier, &r, &g, &b);
		set_row(w, WIN_BAG, i, key, text, r, g, b);
	}

	for (i = 0; i < DETAILS; i++)
		set_detail(w, WIN_BAG, i, NULL);
	weight = g_strdup_printf("%u stacks, %.1f kg carried", count, lf_professions_get_bag_weight(p));
	set_detail(w, WIN_BAG, 0, weight);
	{
		g_autofree gchar *bait = g_strdup_printf("Bait: %s", lf_professions_get_bait(p) != NULL
		                                         ? lf_professions_table_get_name(table, lf_professions_get_bait(p))
		                                         : "none");

		set_detail(w, WIN_BAG, 1, bait);
	}
	id = selected_id(w, WIN_BAG);
	m = lf_professions_table_find_material(table, id);
	if (m != NULL) {
		g_autofree gchar *kind = g_strdup_printf("%s (%s)", m->name, m->kind);
		g_autofree gchar *held = g_strdup_printf("%d held, %.2f kg each", lf_materials_bag_get_total(bag, m->id),
		                                         m->weight);

		set_detail(w, WIN_BAG, 3, kind);
		set_detail(w, WIN_BAG, 4, held);
		if (m->food) {
			g_autofree gchar *food = g_strdup_printf("Restores %d health, %d fatigue", m->food_health,
			                                         m->food_fatigue);

			set_detail(w, WIN_BAG, 5, food);
		}
	}
	set_button(w, WIN_BAG, "Eat", m != NULL && m->food ? "Eat" : NULL);
	set_button(w, WIN_BAG, "Bait", m != NULL && m->bait ? "Use as bait" : NULL);
}

static void
refresh(
	LfUiWindows *w,
	gint         win
){
	switch (win) {
	case WIN_PROFESSIONS:
		refresh_professions(w);
		break;
	case WIN_RECIPES:
		refresh_recipes(w);
		break;
	case WIN_BAG:
		refresh_bag(w);
		break;
	default:
		break;
	}
}

/* =========================================================================
 * Actions
 * ========================================================================= */

static void
open_window(
	LfUiWindows *w,
	gint         win
);

static void
on_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	ProfUiState *state;
	LfProfessions *p;
	const gchar *selected;
	gint win;
	gint code;

	(void)args;
	state = prof_ui_state(w->ui);
	p = professions_of(w);
	if (state == NULL || p == NULL)
		return;
	win = id / 1000;
	code = id % 1000;
	selected = selected_id(w, win);

	/* a row: select it */
	if (code < ROWS) {
		if (state->rows[win][code] != NULL)
			state->selected[win] = code;
		refresh(w, win);
		return;
	}
	switch (code) {
	case CODE_CLOSE:
		lf_professions_cancel_craft(p);
		lf_ui_windows_close(w->ui, kinds[win]);
		return;
	case CODE_LEARN:
		if (selected != NULL && !lf_professions_learn(p, selected, &error))
			say(w, error->message);
		break;
	case CODE_TRAIN:
		if (selected != NULL && !lf_professions_train(p, selected, player_of(w), &error))
			say(w, error->message);
		break;
	case CODE_SPEC_A:
	case CODE_SPEC_B: {
		const LfPtProfession *def = lf_professions_table_find_profession(lf_professions_get_table(p), selected);
		guint index = code == CODE_SPEC_A ? 0u : 1u;

		if (def != NULL && index < def->specs->len &&
		    !lf_professions_specialise(p, selected, ((const LfPtSpec *)g_ptr_array_index(def->specs, index))->id,
		                               &error))
			say(w, error->message);
		break;
	}
	case CODE_RECIPES:
		if (selected == NULL) {
			say(w, "Choose a profession first.");
			break;
		}
		g_free(state->profession);
		state->profession = g_strdup(selected);
		state->selected[WIN_RECIPES] = -1;
		lf_ui_windows_close(w->ui, kinds[win]);
		open_window(w, WIN_RECIPES);
		return;
	case CODE_BAG:
		lf_ui_windows_close(w->ui, kinds[win]);
		open_window(w, WIN_BAG);
		return;
	case CODE_BACK:
		lf_professions_cancel_craft(p);
		lf_ui_windows_close(w->ui, kinds[win]);
		open_window(w, WIN_PROFESSIONS);
		return;
	case CODE_CRAFT:
		if (lf_professions_get_craft_act(p) != NULL)
			lf_professions_strike(p);
		else if (selected == NULL)
			say(w, "Choose a recipe first.");
		else if (!lf_professions_begin_craft(p, selected, &error))
			say(w, error->message);
		break;
	case CODE_LEARN_RECIPE:
		if (selected != NULL && !lf_professions_learn_recipe(p, selected, player_of(w), &error))
			say(w, error->message);
		break;
	case CODE_EAT:
		if (selected != NULL && player_of(w) != NULL && !lf_professions_eat(p, selected, player_of(w), &error))
			say(w, error->message);
		break;
	case CODE_BAIT:
		if (selected != NULL && !lf_professions_set_bait(p, selected, &error))
			say(w, error->message);
		break;
	case CODE_PREVIOUS:
		state->bag_offset = state->bag_offset >= ROWS ? state->bag_offset - ROWS : 0;
		break;
	case CODE_NEXT:
		if (state->bag_offset + ROWS < lf_materials_bag_get_stack_count(lf_professions_get_bag(p)))
			state->bag_offset += ROWS;
		break;
	default:
		break;
	}
	refresh(w, win);
}

/* =========================================================================
 * Building
 * ========================================================================= */

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	guint i;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	for (i = 0; i < N_WINDOWS; i++)
		if (g_strcmp0(lf_ui_frame_get_name(frame), root_names[i]) == 0)
			refresh(w, (gint)i);
	lf_ui_windows_state_unref(w);
}

/* a texture of the act bar inside @bar */
static void
bar_part(
	LfUiWindows  *w,
	const gchar  *name,
	LfUiFrame    *bar,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gint          level,
	GError      **error
){
	LfUiFrame *part;

	part = lf_ui_win_make(w, "Texture", name, bar, error);
	if (part == NULL)
		return;
	lf_ui_win_place(part, 0.0f, 0.0f, BAR_W, BAR_H);
	lf_ui_texture_set_color(LF_UI_TEXTURE(part), r, g, b, 1.0f);
	lf_ui_frame_set_mouse_enabled(part, FALSE);
	lf_ui_frame_set_level(part, lf_ui_frame_get_level(bar) + level);
}

/* the act bar: a track, the zone, its perfect band and the marker */
static LfUiFrame *
build_bar(
	LfUiWindows  *w,
	const gchar  *prefix,
	LfUiFrame    *parent,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *track = NULL;
	g_autofree gchar *zone = NULL;
	g_autofree gchar *perfect = NULL;
	g_autofree gchar *cursor = NULL;
	LfUiFrame *bar;

	name = g_strdup_printf("%sBar", prefix);
	bar = lf_ui_win_make(w, "Frame", name, parent, error);
	if (bar == NULL)
		return NULL;
	lf_ui_win_place(bar, x, y, BAR_W, BAR_H);
	lf_ui_frame_set_mouse_enabled(bar, FALSE);
	lf_ui_frame_set_level(bar, lf_ui_frame_get_level(parent) + 4);
	track = g_strdup_printf("%sBarTrack", prefix);
	zone = g_strdup_printf("%sBarZone", prefix);
	perfect = g_strdup_printf("%sBarPerfect", prefix);
	cursor = g_strdup_printf("%sBarCursor", prefix);
	bar_part(w, track, bar, 0.18f, 0.16f, 0.14f, 1, error);
	bar_part(w, zone, bar, 0.2f, 0.55f, 0.25f, 2, error);
	bar_part(w, perfect, bar, 0.95f, 0.8f, 0.25f, 3, error);
	bar_part(w, cursor, bar, 1.0f, 1.0f, 1.0f, 4, error);
	lf_ui_frame_hide(bar);
	return bar;
}

static gboolean
build_window(
	LfUiWindows  *w,
	gint          win,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	const ButtonSpec *buttons;
	const gchar *root_name;
	const gchar *title;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint n_buttons;
	guint i;

	root_name = root_names[win];
	switch (win) {
	case WIN_PROFESSIONS:
		buttons = professions_buttons;
		n_buttons = G_N_ELEMENTS(professions_buttons);
		title = "Professions";
		break;
	case WIN_RECIPES:
		buttons = recipes_buttons;
		n_buttons = G_N_ELEMENTS(recipes_buttons);
		title = "Recipes";
		break;
	case WIN_BAG:
	default:
		buttons = bag_buttons;
		n_buttons = G_N_ELEMENTS(bag_buttons);
		title = "Materials Bag";
		break;
	}

	panel = NULL;
	root = lf_ui_win_make_root(w, root_name, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		g_autofree gchar *back = g_strdup_printf("%sBackdrop", root_name);
		g_autofree gchar *title_name = g_strdup_printf("%sTitle", root_name);
		g_autofree gchar *result_name = g_strdup_printf("%sResult", root_name);

		child = lf_ui_win_make(w, "Texture", back, panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.07f, 0.06f, 0.05f, 0.95f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", title_name, panel, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 8.0f, 6.0f, 304.0f, 9.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), title);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		/* the list: a button per row with its coloured text */
		for (i = 0; i < ROWS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("%sRow%u", root_name, i);
			g_autofree gchar *text_name = g_strdup_printf("%sRow%uText", root_name, i);
			LfUiFrame *text;

			child = lf_ui_win_make(w, "Button", name, panel, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, 6.0f, TOP + ROW_H * (gfloat)i, LIST_W, ROW_H);
			lf_ui_button_set_text(LF_UI_BUTTON(child), "");
			lf_ui_win_on_click(child, w, on_action, win * 1000 + (gint)i);
			text = lf_ui_win_make(w, "FontString", text_name, child, &local);
			if (text != NULL) {
				lf_ui_win_place(text, 2.0f, 1.0f, LIST_W - 4.0f, ROW_H - 1.0f);
				lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_LEFT);
				lf_ui_frame_set_mouse_enabled(text, FALSE);
				lf_ui_frame_set_level(text, lf_ui_frame_get_level(child) + 2);
			}
		}
		for (i = 0; i < DETAILS && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("%sDetail%u", root_name, i);

			child = lf_ui_win_make(w, "FontString", name, panel, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, DETAIL_X, TOP + ROW_H * (gfloat)i, DETAIL_W, ROW_H);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
		}
		for (i = 0; i < n_buttons && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("%s%s", root_name, buttons[i].suffix);

			child = lf_ui_win_make(w, "Button", name, panel, &local);
			if (child == NULL)
				break;
			lf_ui_win_place(child, buttons[i].x, buttons[i].y, buttons[i].width, 10.0f);
			lf_ui_button_set_text(LF_UI_BUTTON(child), buttons[i].label);
			lf_ui_win_on_click(child, w, on_action, win * 1000 + buttons[i].code);
		}
		if (win == WIN_RECIPES && local == NULL) {
			build_bar(w, root_name, panel, BAR_X, BAR_Y, &local);
			child = lf_ui_win_make(w, "FontString", result_name, panel, &local);
			if (child != NULL) {
				lf_ui_win_place(child, DETAIL_X, BAR_Y + 12.0f, DETAIL_W, ROW_H * 2.0f);
				lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
				lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.85f, 0.9f, 1.0f, 1.0f);
				lf_ui_frame_set_mouse_enabled(child, FALSE);
				lf_ui_frame_set_level(child, lf_ui_frame_get_level(panel) + 4);
			}
		}
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, root_name);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the %s window was not built", root_name);
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

static void
open_window(
	LfUiWindows *w,
	gint         win
){
	g_autoptr(GError) error = NULL;

	if (lf_ui_manager_get_frame(w->ui, root_names[win]) == NULL && !build_window(w, win, &error)) {
		g_warning("professions: %s", error->message);
		return;
	}
	if (lf_ui_windows_is_open(w->ui, kinds[win]))
		refresh(w, win);
	else
		lf_ui_windows_open(w->ui, kinds[win]);
}

/* =========================================================================
 * The fishing HUD and the frame tick
 * ========================================================================= */

static void
refresh_hud(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	ProfUiState *state;
	LfFishing *fishing;
	LfTimingAct *act;
	LfUiFrame *frame;
	gboolean shown;
	gdouble start;
	gdouble width;
	gdouble perfect;

	state = prof_ui_state(w->ui);
	session = lf_ui_windows_get_session(w);
	fishing = session != NULL ? lf_fishing_get_for_session(session) : NULL;
	shown = fishing != NULL && lf_fishing_is_enabled(fishing) &&
	        lf_fishing_get_state(fishing) != LF_FISHING_STATE_IDLE;
	lf_ui_win_set_shown(w, LF_UI_FISHING_HUD_NAME, shown);
	g_clear_pointer(&state->hud, g_free);
	if (!shown)
		return;
	state->hud = g_strdup(lf_fishing_get_status(fishing));
	lf_ui_win_set_text(w, LF_UI_FISHING_HUD_NAME "Text", state->hud);
	act = lf_fishing_get_act(fishing);
	lf_ui_win_set_shown(w, LF_UI_FISHING_HUD_NAME "Bar", act != NULL);
	if (act == NULL)
		return;
	lf_timing_act_get_zone(act, &start, &width, &perfect);
	frame = lf_ui_win_get(w, LF_UI_FISHING_HUD_NAME "BarZone", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)(start * BAR_W), 0.0f, (gfloat)(width * BAR_W), BAR_H);
	frame = lf_ui_win_get(w, LF_UI_FISHING_HUD_NAME "BarPerfect", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)((start + (width - perfect) / 2.0) * BAR_W), 0.0f,
		                (gfloat)(perfect * BAR_W), BAR_H);
	frame = lf_ui_win_get(w, LF_UI_FISHING_HUD_NAME "BarCursor", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, (gfloat)(lf_timing_act_get_position(act) * (BAR_W - 2.0f)), -1.0f, 2.0f,
		                BAR_H + 2.0f);
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfUiManager *ui;
	LfUiWindows *w;

	(void)event;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && prof_ui_state(ui) != NULL)
		refresh_hud(w);
	return FALSE;
}

/*
 * on_draw_hud:
 * Every drawn frame.  An open window holds the simulation, so the
 * session's pre-update (which advances a craft's timing act) does not
 * run while the recipes window shows the act: the act then advances
 * here, by the real time since the last drawn frame, but only when the
 * session did not tick in between (never twice).  The marker is redrawn
 * and a finished craft refreshes the list.
 */
static gboolean
on_draw_hud(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	LfUiWindows *w;
	ProfUiState *state;
	LfProfessions *p;
	gboolean crafting;
	guint64 tick;
	gint64 now;
	gdouble delta;

	(void)event;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	state = prof_ui_state(ui);
	if (w == NULL || state == NULL)
		return FALSE;
	session = lf_ui_windows_get_session(w);
	now = g_get_monotonic_time();
	tick = session != NULL ? lf_session_get_tick_count(session) : 0;
	delta = state->last_time > 0 ? CLAMP((gdouble)(now - state->last_time) / 1000000.0, 0.0, 0.1) : 0.0;
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_RECIPES)) {
		state->last_tick = tick;
		state->last_time = now;
		return FALSE;
	}
	p = professions_of(w);
	if (p != NULL && lf_professions_get_craft_act(p) != NULL && tick == state->last_tick && delta > 0.0)
		lf_professions_update(p, delta);
	state->last_tick = tick;
	state->last_time = now;
	crafting = p != NULL && lf_professions_get_craft_act(p) != NULL;
	/* the marker moves every frame; a finished craft refreshes the list */
	if (crafting)
		refresh_act(w);
	else if (state->was_crafting)
		refresh_recipes(w);
	state->was_crafting = crafting;
	return FALSE;
}

/* =========================================================================
 * Public
 * ========================================================================= */

gboolean
lf_ui_professions_open(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *profession
){
	ProfUiState *state;
	LfUiWindows *w;
	gint win;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = prof_ui_state(ui);
	win = window_of(kind);
	if (w == NULL || state == NULL || win < 0 || !professions_on(w))
		return FALSE;
	if (win == WIN_RECIPES) {
		const gchar *chosen = profession != NULL ? profession : selected_id(w, WIN_PROFESSIONS);

		if (lf_professions_table_find_profession(lf_professions_get_table(professions_of(w)), chosen) == NULL)
			return FALSE;
		if (g_strcmp0(state->profession, chosen) != 0) {
			g_free(state->profession);
			state->profession = g_strdup(chosen);
			state->selected[WIN_RECIPES] = -1;
		}
	}
	open_window(w, win);
	return lf_ui_windows_is_open(ui, kind);
}

gboolean
lf_ui_professions_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
){
	ProfUiState *state;
	LfUiWindows *w;
	gint win;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = prof_ui_state(ui);
	win = window_of(kind);
	if (w == NULL || state == NULL || win < 0 || row >= ROWS || state->rows[win][row] == NULL)
		return FALSE;
	state->selected[win] = (gint)row;
	refresh(w, win);
	return TRUE;
}

const gchar *
lf_ui_professions_get_line(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           row
){
	ProfUiState *state;
	gint win;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = prof_ui_state(ui);
	win = window_of(kind);
	if (state == NULL || win < 0 || !lf_ui_windows_is_open(ui, kind))
		return NULL;
	if (row < ROWS)
		return state->rows[win][row];
	if (row >= 100 && row < 100 + DETAILS)
		return state->details[win][row - 100];
	return NULL;
}

const gchar *
lf_ui_professions_get_hud(LfUiManager *ui)
{
	ProfUiState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = prof_ui_state(ui);
	return state != NULL ? state->hud : NULL;
}

gboolean
lf_ui_professions_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	LfUiWindows *w;
	LfProfessions *p;
	LfUiWindowKind kind;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (action == NULL || w == NULL || prof_ui_state(ui) == NULL)
		return FALSE;
	/* the fish key strikes a craft's act while the recipes window shows it */
	if (strcmp(action, "fish") == 0) {
		p = professions_of(w);
		if (p == NULL || lf_professions_get_craft_act(p) == NULL ||
		    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_RECIPES))
			return FALSE;
		lf_professions_strike(p);
		refresh_recipes(w);
		return TRUE;
	}
	if (strcmp(action, "professions") == 0)
		kind = LF_UI_WINDOW_KIND_PROFESSIONS;
	else if (strcmp(action, "materials-bag") == 0)
		kind = LF_UI_WINDOW_KIND_MATERIALS_BAG;
	else
		return FALSE;
	if (!professions_on(w))
		return FALSE;
	if (lf_ui_windows_is_open(ui, kind) ||
	    (kind == LF_UI_WINDOW_KIND_PROFESSIONS && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_RECIPES))) {
		if (professions_of(w) != NULL)
			lf_professions_cancel_craft(professions_of(w));
		lf_ui_windows_close(ui, lf_ui_windows_is_open(ui, kind) ? kind : LF_UI_WINDOW_KIND_RECIPES);
		return TRUE;
	}
	return lf_ui_professions_open(ui, kind, NULL);
}

gboolean
lf_ui_professions_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	ProfUiState *state;
	LfUiWindows *w;
	LfUiFrame *hud;
	LfUiFrame *child;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);

	if (prof_ui_state(ui) != NULL)
		return TRUE;
	w = lf_ui_windows_state_peek(ui);
	if (w == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "professions: the windows are not installed");
		return FALSE;
	}

	/* --- the fishing HUD: bottom centre, above the action bars --- */
	hud = lf_ui_win_make(w, "Frame", LF_UI_FISHING_HUD_NAME, NULL, &local);
	if (hud != NULL) {
		lf_ui_frame_set_point(hud, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f, -48.0f);
		lf_ui_frame_set_size(hud, HUD_W, HUD_H);
		lf_ui_frame_set_mouse_enabled(hud, FALSE);
		child = lf_ui_win_make(w, "Texture", LF_UI_FISHING_HUD_NAME "Back", hud, &local);
		if (child != NULL) {
			lf_ui_frame_set_all_points(child, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 0.65f);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		child = lf_ui_win_make(w, "FontString", LF_UI_FISHING_HUD_NAME "Text", hud, &local);
		if (child != NULL) {
			lf_ui_win_place(child, 4.0f, 2.0f, HUD_W - 8.0f, 9.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
			lf_ui_frame_set_mouse_enabled(child, FALSE);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(hud) + 2);
		}
		if (local == NULL)
			build_bar(w, LF_UI_FISHING_HUD_NAME, hud, (HUD_W - BAR_W) / 2.0f, 13.0f, &local);
		lf_ui_frame_hide(hud);
	}
	if (local != NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	state = g_new0(ProfUiState, 1);
	g_weak_ref_init(&state->session, session);
	for (i = 0; i < N_WINDOWS; i++)
		state->selected[i] = -1;
	g_object_set_data_full(G_OBJECT(ui), PROF_UI_STATE_KEY, state, prof_ui_state_free);
	if (lf_session_get_hooks(session) != NULL) {
		state->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		state->update_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_PRE_UPDATE, "ui-professions",
		                                            on_pre_update, ui, NULL, 0);
		state->draw_id = lf_hook_bus_connect_full(state->hooks, LF_HOOK_DRAW_HUD, "ui-professions", on_draw_hud,
		                                          ui, NULL, 0);
	}
	return TRUE;
}
