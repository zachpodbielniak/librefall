/*
 * lf-ui-crafting-window.c - the notice board: crafting orders, writs and
 * the realm professions
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M18 unit U18.2.  A 320x200 panel built the first time it opens, like
 * the auction house window.  It keeps the rows of its tab (what the last
 * board, writs or state reply said), pages them on the client, reloads
 * the tab after every answer that changed something and asks recipes,
 * fees and counts through the input box.  Crafts here are graded "good"
 * (the timing act is the recipes window's, offline).  Posting an order
 * picks its recipe from a list of every recipe of the professions table
 * (the M18 integration's picker); "By id" still asks it by its id.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define CW_CRAFTING_KEY "lf-ui-crafting-window-crafting"
#define CW_STATE_KEY    "lf-ui-crafting-window"

#define ROW_TOP   (28.0f)
#define ROW_H     (12.0f)
#define BUTTON_H  (11.0f)
#define ROW_CHARS (60)

/* how long an order posted from the window runs */
#define POST_HOURS (24)

typedef enum {
	TAB_BOARD,
	TAB_MINE,
	TAB_WRITS,
	TAB_CRAFTER,
	TAB_MATERIALS,
	N_TABS
} CwTab;

enum {
	CW_TAB0,                 /* .. CW_TAB0 + N_TABS - 1 */
	CW_PREV = CW_TAB0 + N_TABS,
	CW_NEXT,
	CW_ACTION0,
	CW_ACTION1,
	CW_ACTION2,
	CW_CLOSE,
	CW_ROW0                  /* .. CW_ROW0 + LF_UI_CRAFTING_WINDOW_ROWS - 1 */
};

typedef struct {
	CwTab     tab;
	guint     page;
	gint      selected;      /* a row of the page, -1 for none */
	GVariant *rows;          /* aa{sv} of the tab */
	guint64   loading;
	gchar    *status;
	gchar    *recipe;        /* an order being posted: its recipe */
	gulong    reply_id;
	gboolean  picking;       /* the Board's recipe picker shows its rows */
} CwState;

static const gchar *const tab_parts[] = { "Board", "Mine", "Writs", "Crafter", "Materials" };
static const gchar *const tab_labels[] = { LF_N("Board"), LF_N("Mine"), LF_N("Writs"), LF_N("Crafter"),
                                           LF_N("Materials") };

/* ------------------------------------------------------------------ */
/* State                                                              */

static void
cw_state_free(gpointer data)
{
	CwState *state;

	state = (CwState *)data;
	g_clear_pointer(&state->rows, g_variant_unref);
	g_free(state->status);
	g_free(state->recipe);
	g_free(state);
}

static CwState *
cw_state(LfUiManager *ui)
{
	CwState *state;

	state = (CwState *)g_object_get_data(G_OBJECT(ui), CW_STATE_KEY);
	if (state == NULL) {
		state = g_new0(CwState, 1);
		state->selected = -1;
		g_object_set_data_full(G_OBJECT(ui), CW_STATE_KEY, state, cw_state_free);
	}
	return state;
}

LfOnlineCrafting *
lf_ui_crafting_window_get_crafting(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	return (LfOnlineCrafting *)g_object_get_data(G_OBJECT(ui), CW_CRAFTING_KEY);
}

static void
set_status(
	LfUiManager *ui,
	const gchar *text
){
	CwState *state;

	state = cw_state(ui);
	g_free(state->status);
	state->status = g_strdup(text);
}

/* the record of a selected row, or NULL */
static GVariant *
selected_record(CwState *state)
{
	guint index;

	if (state->selected < 0 || state->rows == NULL)
		return NULL;
	index = state->page * LF_UI_CRAFTING_WINDOW_ROWS + (guint)state->selected;
	if (index >= g_variant_n_children(state->rows))
		return NULL;
	return g_variant_get_child_value(state->rows, index);
}

static gboolean
flag(
	GVariant    *record,
	const gchar *key
){
	gboolean value;

	return record != NULL && g_variant_lookup(record, key, "b", &value) && value;
}

/* ------------------------------------------------------------------ */
/* Loading                                                            */

static void
load_tab(LfUiManager *ui)
{
	LfOnlineCrafting *crafting;
	CwState *state;
	GVariantDict args;

	state = cw_state(ui);
	crafting = lf_ui_crafting_window_get_crafting(ui);
	if (crafting == NULL)
		return;
	switch (state->tab) {
	case TAB_BOARD:
	case TAB_MINE:
		g_variant_dict_init(&args, NULL);
		g_variant_dict_insert(&args, "mine", "b", state->tab == TAB_MINE);
		state->loading = lf_online_crafting_request(crafting, LF_CRAFT_ACTION_BOARD, g_variant_dict_end(&args));
		break;
	case TAB_WRITS:
		state->loading = lf_online_crafting_request(crafting, LF_CRAFT_ACTION_WRITS, NULL);
		break;
	case TAB_CRAFTER:
	case TAB_MATERIALS:
	case N_TABS:
	default:
		state->loading = lf_online_crafting_request(crafting, LF_CRAFT_ACTION_STATE, NULL);
		break;
	}
}

/* the rows of a state reply for the Crafter tab: the known recipes */
static GVariant *
recipe_rows(GVariant *body)
{
	g_auto(GStrv) recipes = NULL;
	LfProfessionsTable *table;
	GVariantBuilder rows;
	guint i;

	table = lf_professions_table_get_default();
	g_variant_builder_init(&rows, G_VARIANT_TYPE("aa{sv}"));
	if (g_variant_lookup(body, "recipes", "^as", &recipes)) {
		for (i = 0; recipes[i] != NULL; i++) {
			GVariantDict row;

			g_variant_dict_init(&row, NULL);
			g_variant_dict_insert(&row, "recipe", "s", recipes[i]);
			g_variant_dict_insert(&row, "name", "s",
			                      table != NULL ? lf_professions_table_get_name(table, recipes[i]) : recipes[i]);
			g_variant_builder_add_value(&rows, g_variant_dict_end(&row));
		}
	}
	return g_variant_ref_sink(g_variant_builder_end(&rows));
}

/* the picker's rows: every recipe of the table, profession by
 * profession, each by its required skill */
static GVariant *
picker_rows(void)
{
	g_auto(GStrv) professions = NULL;
	LfProfessionsTable *table;
	GVariantBuilder rows;
	guint i;
	guint j;

	table = lf_professions_table_get_default();
	g_variant_builder_init(&rows, G_VARIANT_TYPE("aa{sv}"));
	if (table != NULL) {
		professions = lf_professions_table_get_profession_ids(table);
		for (i = 0; professions[i] != NULL; i++) {
			g_auto(GStrv) recipes = lf_professions_table_get_recipe_ids(table, professions[i]);

			for (j = 0; recipes[j] != NULL; j++) {
				GVariantDict row;

				g_variant_dict_init(&row, NULL);
				g_variant_dict_insert(&row, "recipe", "s", recipes[j]);
				g_variant_dict_insert(&row, "name", "s", lf_professions_table_get_name(table, recipes[j]));
				g_variant_dict_insert(&row, "profession", "s",
				                      lf_professions_table_get_name(table, professions[i]));
				g_variant_builder_add_value(&rows, g_variant_dict_end(&row));
			}
		}
	}
	return g_variant_ref_sink(g_variant_builder_end(&rows));
}

/* the professions of a state reply as one line */
static gchar *
professions_line(GVariant *body)
{
	g_autoptr(GVariant) known = NULL;
	GVariantIter iter;
	GVariant *entry;
	GString *line;

	line = g_string_new(NULL);
	known = g_variant_lookup_value(body, "known", G_VARIANT_TYPE("aa{sv}"));
	if (known != NULL) {
		g_variant_iter_init(&iter, known);
		while ((entry = g_variant_iter_next_value(&iter)) != NULL) {
			const gchar *name;
			guint32 skill;

			if (g_variant_lookup(entry, "name", "&s", &name) && g_variant_lookup(entry, "skill", "u", &skill))
				g_string_append_printf(line, "%s%s %u", line->len > 0 ? ", " : "", name, skill);
			g_variant_unref(entry);
		}
	}
	if (line->len == 0)
		g_string_append(line, LF_TR("No realm professions yet: Learn one."));
	return g_string_free(line, FALSE);
}

/* ------------------------------------------------------------------ */
/* Refresh                                                            */

static gchar *
row_text(
	CwTab     tab,
	GVariant *record
){
	const gchar *name;
	gint64 number;

	if (!g_variant_lookup(record, "name", "&s", &name))
		name = "?";
	switch (tab) {
	case TAB_BOARD:
	case TAB_MINE: {
		g_autofree gchar *fee = NULL;
		g_autofree gchar *hours = NULL;
		const gchar *by;
		const gchar *worker;
		gint64 left;

		if (!g_variant_lookup(record, "fee", "x", &number))
			number = 0;
		if (!g_variant_lookup(record, "requester-name", "&s", &by))
			by = "";
		if (!g_variant_lookup(record, "time-left", "x", &left))
			left = 0;
		/* numbers as text: a marked string holds no format macro */
		fee = g_strdup_printf("%" G_GINT64_FORMAT, number);
		hours = g_strdup_printf("%" G_GINT64_FORMAT, left / 3600);
		if (flag(record, "held") && g_variant_lookup(record, "worker-name", "&s", &worker))
			return g_strdup_printf(LF_TR("%s  %s g  for %s, taken by %s"), name, fee, by, worker);
		return g_strdup_printf(LF_TR("%s  %s g  for %s  %s h left"), name, fee, by, hours);
	}
	case TAB_WRITS: {
		g_autofree gchar *reward = NULL;

		if (!g_variant_lookup(record, "reward", "x", &number))
			number = 0;
		reward = g_strdup_printf("%" G_GINT64_FORMAT, number);
		return g_strdup_printf(flag(record, "done") ? LF_TR("%s  %s g, done today") : LF_TR("%s  %s g"), name,
		                       reward);
	}
	case TAB_MATERIALS: {
		const gchar *tier;

		if (!g_variant_lookup(record, "count", "x", &number))
			number = 0;
		if (!g_variant_lookup(record, "tier", "&s", &tier))
			tier = "";
		return g_strdup_printf("%s (%s)  x%" G_GINT64_FORMAT, name, tier, number);
	}
	case TAB_CRAFTER:
	case N_TABS:
	default:
		return g_strdup(name);
	}
}

static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *text,
	gboolean     shown
){
	LfUiFrame *frame;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (frame == NULL)
		return;
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text != NULL ? text : "");
	lf_ui_win_set_shown(w, name, shown);
}

static void
cw_refresh(LfUiWindows *w)
{
	g_autoptr(GVariant) record = NULL;
	g_autofree gchar *purse = NULL;
	LfOnlineCrafting *crafting;
	GVariant *state_body;
	CwState *state;
	guint total;
	guint pages;
	guint i;
	gint64 coins;

	state = cw_state(w->ui);
	crafting = lf_ui_crafting_window_get_crafting(w->ui);
	state_body = crafting != NULL ? lf_online_crafting_get_state(crafting) : NULL;
	lf_ui_win_set_text(w, LF_UI_CRAFTING_WINDOW_NAME "Title", LF_TR("The notice board"));
	coins = 0;
	if (state_body != NULL)
		(void)g_variant_lookup(state_body, "coins", "x", &coins);
	{
		g_autofree gchar *amount = g_strdup_printf("%" G_GINT64_FORMAT, MAX(coins, (gint64)0));

		purse = g_strdup_printf(LF_TR("Purse %s g"), amount);
	}
	lf_ui_win_set_text(w, LF_UI_CRAFTING_WINDOW_NAME "Purse", purse);

	total = state->rows != NULL ? (guint)g_variant_n_children(state->rows) : 0;
	pages = MAX(1u, (total + LF_UI_CRAFTING_WINDOW_ROWS - 1) / LF_UI_CRAFTING_WINDOW_ROWS);
	if (state->page >= pages)
		state->page = pages - 1;
	set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Prev", "<", state->page > 0);
	set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Next", ">", state->page + 1 < pages);
	for (i = 0; i < LF_UI_CRAFTING_WINDOW_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *shown = NULL;
		const gchar *profession;
		guint index;

		name = g_strdup_printf(LF_UI_CRAFTING_WINDOW_NAME "Row%u", i);
		index = state->page * LF_UI_CRAFTING_WINDOW_ROWS + i;
		if (index < total) {
			g_autoptr(GVariant) row = g_variant_get_child_value(state->rows, index);
			const gchar *recipe_name;

			if (state->picking && g_variant_lookup(row, "profession", "&s", &profession) &&
			    g_variant_lookup(row, "name", "&s", &recipe_name))
				text = g_strdup_printf("%s  (%s)", recipe_name, profession);
			else
				text = row_text(state->tab, row);
			if (g_utf8_strlen(text, -1) > ROW_CHARS) {
				gchar *cut = g_utf8_substring(text, 0, ROW_CHARS);

				g_free(text);
				text = cut;
			}
			shown = g_strconcat((gint)i == state->selected ? "> " : "  ", text, NULL);
		}
		set_button(w, name, shown, shown != NULL);
	}

	record = selected_record(state);
	if (state->picking) {
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Order it"), record != NULL);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", LF_TR("By id"), TRUE);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", LF_TR("Back"), TRUE);
		lf_ui_win_set_text(w, LF_UI_CRAFTING_WINDOW_NAME "Status", state->status != NULL ? state->status : "");
		return;
	}
	switch (state->tab) {
	case TAB_BOARD:
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Claim"),
		           record != NULL && !flag(record, "mine") && !flag(record, "held"));
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", LF_TR("Post order"), TRUE);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", LF_TR("Refresh"), TRUE);
		break;
	case TAB_MINE:
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Craft it"), flag(record, "holding"));
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", LF_TR("Give up"), flag(record, "holding"));
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", LF_TR("Withdraw"),
		           flag(record, "mine") && !flag(record, "held"));
		break;
	case TAB_WRITS:
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Craft writ"),
		           record != NULL && !flag(record, "done"));
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", NULL, FALSE);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", NULL, FALSE);
		break;
	case TAB_CRAFTER:
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Craft"), record != NULL);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", LF_TR("Learn"), TRUE);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", LF_TR("Train"), TRUE);
		break;
	case TAB_MATERIALS:
	case N_TABS:
	default:
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action0", LF_TR("Withdraw"), record != NULL);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action1", LF_TR("Deposit bag"), TRUE);
		set_button(w, LF_UI_CRAFTING_WINDOW_NAME "Action2", NULL, FALSE);
		break;
	}
	lf_ui_win_set_text(w, LF_UI_CRAFTING_WINDOW_NAME "Status", state->status != NULL ? state->status : "");
}

static void
cw_refresh_open(LfUiManager *ui)
{
	LfUiWindows *w;

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		cw_refresh(w);
}

/* ------------------------------------------------------------------ */
/* Answers                                                            */

static void
on_reply(
	LfOnlineCrafting *crafting,
	guint64           request,
	gint              action,
	gint              status,
	GVariant         *body,
	gpointer          user_data
){
	LfUiManager *ui;
	CwState *state;
	const gchar *text;

	(void)crafting;
	ui = LF_UI_MANAGER(user_data);
	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		return;
	state = cw_state(ui);
	if (!g_variant_lookup(body, "text", "&s", &text) && !g_variant_lookup(body, "message", "&s", &text))
		text = NULL;

	/* the rows of the shown tab (the picker keeps its own) */
	if (request != 0 && request == state->loading && !state->picking) {
		state->loading = 0;
		g_clear_pointer(&state->rows, g_variant_unref);
		if (status != LF_MARKET_STATUS_OK) {
			set_status(ui, text);
		} else if (action == LF_CRAFT_ACTION_BOARD) {
			state->rows = g_variant_lookup_value(body, "orders", G_VARIANT_TYPE("aa{sv}"));
		} else if (action == LF_CRAFT_ACTION_WRITS) {
			state->rows = g_variant_lookup_value(body, "writs", G_VARIANT_TYPE("aa{sv}"));
		} else if (action == LF_CRAFT_ACTION_STATE && state->tab == TAB_CRAFTER) {
			g_autofree gchar *line = professions_line(body);

			state->rows = recipe_rows(body);
			if (state->status == NULL)
				set_status(ui, line);
		} else if (action == LF_CRAFT_ACTION_STATE) {
			state->rows = g_variant_lookup_value(body, "bag", G_VARIANT_TYPE("aa{sv}"));
		}
		cw_refresh_open(ui);
		return;
	}
	switch ((LfCraftAction)action) {
	case LF_CRAFT_ACTION_BOARD:
	case LF_CRAFT_ACTION_WRITS:
	case LF_CRAFT_ACTION_STATE:
	case LF_CRAFT_ACTION_RESOLVE:
		cw_refresh_open(ui);
		return;
	case LF_CRAFT_ACTION_NOTIFY:
	default:
		set_status(ui, text != NULL ? text : (status == LF_MARKET_STATUS_OK ? LF_TR("Done.") : NULL));
		break;
	}
	/* something changed: the tab again (not under the picker) */
	if (!state->picking)
		load_tab(ui);
	cw_refresh_open(ui);
}

/* leaves the recipe picker for the Board's own rows */
static void
picker_close(LfUiManager *ui)
{
	CwState *state;

	state = cw_state(ui);
	if (!state->picking)
		return;
	state->picking = FALSE;
	state->page = 0;
	state->selected = -1;
	g_clear_pointer(&state->rows, g_variant_unref);
	load_tab(ui);
}

/* ------------------------------------------------------------------ */
/* Input                                                              */

static void
on_post_fee(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	CwState *state;
	gint64 fee;
	gchar *end;

	(void)user_data;
	state = cw_state(ui);
	if (text == NULL || state->recipe == NULL)
		return;
	fee = g_ascii_strtoll(text, &end, 10);
	if (end == text || *end != '\0' || fee < 0) {
		set_status(ui, LF_TR("That is no fee."));
	} else if (lf_online_crafting_post(lf_ui_crafting_window_get_crafting(ui), state->recipe, fee, POST_HOURS,
	                                   NULL, NULL) == 0) {
		set_status(ui, LF_TR("Nothing was asked."));
	} else {
		set_status(ui, LF_TR("Posting the order..."));
	}
	picker_close(ui);
	cw_refresh_open(ui);
}

static void
on_post_recipe(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	CwState *state;

	(void)user_data;
	if (text == NULL || text[0] == '\0')
		return;
	state = cw_state(ui);
	g_free(state->recipe);
	state->recipe = g_strdup(text);
	lf_ui_input_box_open(ui, LF_TR("The crafter's fee in gold"), "10", 12, on_post_fee, NULL, NULL);
}

static void
on_profession(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	LfCraftAction action;

	action = (LfCraftAction)GPOINTER_TO_INT(user_data);
	if (text == NULL || text[0] == '\0')
		return;
	if (lf_online_crafting_simple(lf_ui_crafting_window_get_crafting(ui), action, "profession", text, 0) == 0)
		set_status(ui, LF_TR("Nothing was asked."));
	cw_refresh_open(ui);
}

static void
on_withdraw_count(
	LfUiManager *ui,
	const gchar *text,
	gpointer     user_data
){
	g_autoptr(GVariant) record = NULL;
	CwState *state;
	const gchar *material;
	const gchar *nick;
	gint64 count;
	gint tier;
	gchar *end;

	(void)user_data;
	state = cw_state(ui);
	record = selected_record(state);
	if (text == NULL || record == NULL || !g_variant_lookup(record, "material", "&s", &material) ||
	    !g_variant_lookup(record, "tier", "&s", &nick) || !lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier))
		return;
	count = g_ascii_strtoll(text, &end, 10);
	if (end == text || *end != '\0' || count <= 0 ||
	    lf_online_crafting_withdraw(lf_ui_crafting_window_get_crafting(ui), material, (LfItemTier)tier, count) == 0)
		set_status(ui, LF_TR("Nothing was asked."));
	cw_refresh_open(ui);
}

/* every stack of the game's bag into the realm materials */
static void
deposit_bag(LfUiManager *ui)
{
	LfOnlineCrafting *crafting;
	LfProfessions *professions;
	LfMaterialsBag *bag;
	LfSession *session;
	guint sent;
	guint i;

	crafting = lf_ui_crafting_window_get_crafting(ui);
	session = crafting != NULL ? lf_online_crafting_get_session(crafting) : NULL;
	professions = session != NULL ? lf_professions_get_for_session(session) : NULL;
	bag = professions != NULL ? lf_professions_get_bag(professions) : NULL;
	if (bag == NULL) {
		set_status(ui, LF_TR("You carry no materials bag."));
		return;
	}
	sent = 0;
	/* the stacks change as they leave: collect them first */
	{
		g_autoptr(GPtrArray) stacks = g_ptr_array_new_with_free_func(g_free);
		g_auto(GStrv) materials = lf_materials_bag_get_materials(bag);
		gint tier;

		for (i = 0; materials[i] != NULL; i++)
			for (tier = LF_ITEM_TIER_POOR; tier <= LF_ITEM_TIER_LEGENDARY; tier++)
				if (lf_materials_bag_get_count(bag, materials[i], (LfItemTier)tier) > 0)
					g_ptr_array_add(stacks, g_strdup_printf("%d:%s", tier, materials[i]));
		for (i = 0; i < stacks->len; i++) {
			const gchar *entry = (const gchar *)g_ptr_array_index(stacks, i);
			const gchar *colon = strchr(entry, ':');
			gint64 count;

			tier = (gint)g_ascii_strtoll(entry, NULL, 10);
			count = lf_materials_bag_get_count(bag, colon + 1, (LfItemTier)tier);
			if (lf_online_crafting_deposit(crafting, colon + 1, (LfItemTier)tier, count, NULL) != 0)
				sent++;
		}
	}
	set_status(ui, sent > 0 ? LF_TR("The bag goes to the realm...") : LF_TR("The bag is empty."));
}

/* ------------------------------------------------------------------ */
/* Clicks                                                             */

static void
cw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GVariant) record = NULL;
	LfOnlineCrafting *crafting;
	CwState *state;
	const gchar *key;
	const gchar *value;

	(void)args;
	state = cw_state(w->ui);
	crafting = lf_ui_crafting_window_get_crafting(w->ui);
	if (id >= CW_ROW0 && id < CW_ROW0 + LF_UI_CRAFTING_WINDOW_ROWS) {
		state->selected = id - CW_ROW0;
		cw_refresh(w);
		return;
	}
	if (id >= CW_TAB0 && id < CW_TAB0 + N_TABS) {
		state->picking = FALSE;
		state->tab = (CwTab)(id - CW_TAB0);
		state->page = 0;
		state->selected = -1;
		g_clear_pointer(&state->rows, g_variant_unref);
		set_status(w->ui, NULL);
		load_tab(w->ui);
		cw_refresh(w);
		return;
	}
	record = selected_record(state);
	/* the recipe picker: order the row's recipe, ask an id, or go back */
	if (state->picking && (id == CW_ACTION0 || id == CW_ACTION1 || id == CW_ACTION2)) {
		if (id == CW_ACTION0) {
			if (record == NULL || !g_variant_lookup(record, "recipe", "&s", &value))
				return;
			g_free(state->recipe);
			state->recipe = g_strdup(value);
			lf_ui_input_box_open(w->ui, LF_TR("The crafter's fee in gold"), "10", 12, on_post_fee, NULL, NULL);
			return;
		}
		if (id == CW_ACTION1) {
			lf_ui_input_box_open(w->ui, LF_TR("The recipe to order (its id)"), NULL, 64, on_post_recipe, NULL,
			                     NULL);
			return;
		}
		picker_close(w->ui);
		set_status(w->ui, NULL);
		cw_refresh(w);
		return;
	}
	switch (id) {
	case CW_PREV:
		if (state->page > 0)
			state->page--;
		state->selected = -1;
		break;
	case CW_NEXT:
		state->page++;
		state->selected = -1;
		break;
	case CW_ACTION0:
		key = NULL;
		value = NULL;
		switch (state->tab) {
		case TAB_BOARD:
			if (record != NULL && g_variant_lookup(record, "order", "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_CLAIM, "order", value, 0);
			break;
		case TAB_MINE:
			if (record != NULL && g_variant_lookup(record, "order", "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_FULFIL, "order", value, LF_TIMING_GRADE_GOOD);
			break;
		case TAB_WRITS:
			if (record != NULL && g_variant_lookup(record, "writ", "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_WRIT, "writ", value, LF_TIMING_GRADE_GOOD);
			break;
		case TAB_CRAFTER:
			key = "recipe";
			if (record != NULL && g_variant_lookup(record, key, "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_CRAFT, key, value, LF_TIMING_GRADE_GOOD);
			break;
		case TAB_MATERIALS:
		case N_TABS:
		default: {
			gint64 count;
			g_autofree gchar *suggestion = NULL;

			if (record == NULL || !g_variant_lookup(record, "count", "x", &count))
				break;
			suggestion = g_strdup_printf("%" G_GINT64_FORMAT, count);
			lf_ui_input_box_open(w->ui, LF_TR("Units to take into the bag"), suggestion, 8, on_withdraw_count,
			                     NULL, NULL);
			return;
		}
		}
		break;
	case CW_ACTION1:
		switch (state->tab) {
		case TAB_BOARD:
			/* the picker: every recipe, paged like the board */
			state->picking = TRUE;
			state->loading = 0;
			state->page = 0;
			state->selected = -1;
			g_clear_pointer(&state->rows, g_variant_unref);
			state->rows = picker_rows();
			set_status(w->ui, LF_TR("Pick the recipe to order."));
			break;
		case TAB_MINE:
			if (record != NULL && g_variant_lookup(record, "order", "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_RELEASE, "order", value, 0);
			break;
		case TAB_CRAFTER:
			lf_ui_input_box_open(w->ui, LF_TR("The profession to learn (its id)"), NULL, 32, on_profession,
			                     GINT_TO_POINTER(LF_CRAFT_ACTION_LEARN), NULL);
			return;
		case TAB_MATERIALS:
			deposit_bag(w->ui);
			break;
		case TAB_WRITS:
		case N_TABS:
		default:
			break;
		}
		break;
	case CW_ACTION2:
		switch (state->tab) {
		case TAB_BOARD:
			load_tab(w->ui);
			break;
		case TAB_MINE:
			if (record != NULL && g_variant_lookup(record, "order", "&s", &value))
				lf_online_crafting_simple(crafting, LF_CRAFT_ACTION_CANCEL, "order", value, 0);
			break;
		case TAB_CRAFTER:
			lf_ui_input_box_open(w->ui, LF_TR("The profession to train (its id)"), NULL, 32, on_profession,
			                     GINT_TO_POINTER(LF_CRAFT_ACTION_TRAIN), NULL);
			return;
		case TAB_WRITS:
		case TAB_MATERIALS:
		case N_TABS:
		default:
			break;
		}
		break;
	case CW_CLOSE:
	default:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS);
		return;
	}
	cw_refresh(w);
}

/* ------------------------------------------------------------------ */
/* Building                                                           */

static LfUiFrame *
make_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *text,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, BUTTON_H);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, cw_action, id);
	return frame;
}

static LfUiFrame *
make_label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, 9.0f);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_LEFT);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
	return frame;
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	cw_refresh(w);
	lf_ui_windows_state_unref(w);
}

static gboolean
build_window(
	LfUiWindows  *w,
	GError      **error
){
	GError *local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	guint i;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_CRAFTING_WINDOW_NAME, 0.5f, &panel, &local);
	if (root == NULL || panel == NULL)
		goto failed;
	child = lf_ui_win_make(w, "Texture", LF_UI_CRAFTING_WINDOW_NAME "Back", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.07f, 0.06f, 0.05f, 0.95f);
		lf_ui_frame_set_mouse_enabled(child, FALSE);
	}
	child = make_label(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Title", 8.0f, 5.0f, 200.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
	make_label(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Purse", 220.0f, 5.0f, 96.0f, &local);
	for (i = 0; i < N_TABS; i++) {
		g_autofree gchar *name = g_strconcat(LF_UI_CRAFTING_WINDOW_NAME, tab_parts[i], NULL);

		make_button(w, panel, name, lf_tr(tab_labels[i]), 8.0f + 61.0f * (gfloat)i, 15.0f, 57.0f,
		            CW_TAB0 + (gint)i, &local);
	}
	for (i = 0; i < LF_UI_CRAFTING_WINDOW_ROWS; i++) {
		g_autofree gchar *name = g_strdup_printf(LF_UI_CRAFTING_WINDOW_NAME "Row%u", i);

		make_button(w, panel, name, "", 8.0f, ROW_TOP + 3.0f + ROW_H * (gfloat)i, 304.0f, CW_ROW0 + (gint)i,
		            &local);
	}
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Prev", "<", 8.0f, 130.0f, 20.0f, CW_PREV, &local);
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Next", ">", 292.0f, 130.0f, 20.0f, CW_NEXT, &local);
	child = make_label(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Status", 32.0f, 131.0f, 256.0f, &local);
	if (child != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.80f, 0.78f, 0.70f, 1.0f);
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Action0", "", 8.0f, 150.0f, 96.0f, CW_ACTION0, &local);
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Action1", "", 112.0f, 150.0f, 96.0f, CW_ACTION1, &local);
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Action2", "", 216.0f, 150.0f, 96.0f, CW_ACTION2, &local);
	make_button(w, panel, LF_UI_CRAFTING_WINDOW_NAME "Close", LF_TR("Close"), 242.0f, 180.0f, 70.0f, CW_CLOSE,
	            &local);
	if (local != NULL)
		goto failed;
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;

failed:
	root = lf_ui_manager_get_frame(w->ui, LF_UI_CRAFTING_WINDOW_NAME);
	if (root != NULL)
		lf_ui_manager_destroy_frame(w->ui, root);
	if (local != NULL)
		g_propagate_error(error, local);
	else
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s was not built", LF_UI_CRAFTING_WINDOW_NAME);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Entry points                                                       */

void
lf_ui_crafting_window_set_crafting(
	LfUiManager      *ui,
	LfOnlineCrafting *crafting
){
	LfOnlineCrafting *old;
	CwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(crafting == NULL || LF_IS_ONLINE_CRAFTING(crafting));

	old = lf_ui_crafting_window_get_crafting(ui);
	if (old == crafting)
		return;
	state = cw_state(ui);
	if (old != NULL && state->reply_id != 0)
		g_signal_handler_disconnect(old, state->reply_id);
	state->reply_id = 0;
	if (crafting == NULL && lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS);
	g_object_set_data_full(G_OBJECT(ui), CW_CRAFTING_KEY, crafting != NULL ? g_object_ref(crafting) : NULL,
	                       g_object_unref);
	if (crafting != NULL)
		state->reply_id = g_signal_connect_object(crafting, "reply", G_CALLBACK(on_reply), ui, (GConnectFlags)0);
}

gboolean
lf_ui_crafting_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfOnlineCrafting *crafting;
	LfUiWindows *w;
	CwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	crafting = lf_ui_crafting_window_get_crafting(ui);
	if (w == NULL || crafting == NULL ||
	    lf_online_client_get_state(lf_online_crafting_get_client(crafting)) != LF_ONLINE_STATE_ONLINE)
		return FALSE;
	if (lf_ui_manager_get_frame(ui, LF_UI_CRAFTING_WINDOW_NAME) == NULL && !build_window(w, &error)) {
		g_warning("crafting window: %s", error->message);
		return FALSE;
	}
	state = cw_state(ui);
	state->tab = TAB_BOARD;
	state->picking = FALSE;
	state->page = 0;
	state->selected = -1;
	g_clear_pointer(&state->rows, g_variant_unref);
	set_status(ui, NULL);
	load_tab(ui);
	/* the purse and professions for the title line */
	lf_online_crafting_request(crafting, LF_CRAFT_ACTION_STATE, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS)) {
		cw_refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS);
}

gboolean
lf_ui_crafting_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		return FALSE;
	full = g_strconcat(LF_UI_CRAFTING_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

const gchar *
lf_ui_crafting_window_get_row(
	LfUiManager *ui,
	guint        row
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (row >= LF_UI_CRAFTING_WINDOW_ROWS || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		return NULL;
	name = g_strdup_printf(LF_UI_CRAFTING_WINDOW_NAME "Row%u", row);
	frame = lf_ui_manager_get_frame(ui, name);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return NULL;
	return lf_ui_button_get_text(LF_UI_BUTTON(frame));
}

const gchar *
lf_ui_crafting_window_get_status(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_CRAFTING_ORDERS))
		return NULL;
	return cw_state(ui)->status != NULL ? cw_state(ui)->status : "";
}
