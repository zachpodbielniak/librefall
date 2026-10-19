/*
 * lf-ui-loot-filter-window.c - the loot filter editor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.4.  A 320x200 panel built the first time it opens, like
 * the Overhauls picker (no line in lf_ui_windows_install()).  The filter
 * is the session's loot system's: every click edits it live (the loot
 * window behind refreshes), Save writes the profile file and the two
 * loot.filter-* options.  The loot window's items are highlighted by
 * lf_ui_loot_filter_highlight() from here too, so the colour code lives
 * in one place.  See docs/manual/loot-filter.org.
 */

#include "ui/windows/lootfilter/lf-ui-loot-filter-private.h"

#include <string.h>

#define LFW_STATE_KEY "lf-ui-loot-filter-window"

#define ROW_TOP    (22.0f)
#define ROW_H      (13.0f)
#define BUTTON_H   (10.0f)

enum {
	ACT_TOGGLE = 0,
	ACT_ACTION = 100,
	ACT_LESS = 200,
	ACT_MORE = 300,
	ACT_UP = 400,
	ACT_DOWN = 500,
	ACT_REMOVE = 600,
	ACT_PRESET = 700,
	ACT_ENABLED,
	ACT_DEFAULT,
	ACT_ADD,
	ACT_TEMPLATE,
	ACT_SAVE,
	ACT_PROFILE,
	ACT_PREVIOUS,
	ACT_NEXT,
	ACT_CLOSE,
	ACT_FIELD
};

/* gaps (G10): which threshold - and + move: the rule's main one, or one of them by name */
enum {
	FIELD_AUTO = 0,
	FIELD_TIER_MIN,
	FIELD_VALUE_MIN,
	FIELD_PER_WEIGHT_MIN,
	FIELD_WEIGHT_MIN,
	FIELD_TIER_MAX,
	FIELD_VALUE_MAX,
	FIELD_COUNT
};

static const gchar *const field_labels[FIELD_COUNT] = {
	"main threshold", "tier minimum", "value minimum", "gold per kilogram", "weight minimum", "tier maximum",
	"value maximum"
};

typedef struct {
	guint  page;
	gchar *status;
	gchar *profile_dir;    /* nullable: the default */
	guint  preset;         /* the preset the Preset button applies next */
	guint  template_index; /* the quick rule Add appends */
	guint  profile_index;  /* the saved profile the Profile button loads next */
	guint  field;          /* the threshold - and + move (FIELD_*) */
} LfwState;

static void
lfw_state_free(gpointer data)
{
	LfwState *state;

	state = (LfwState *)data;
	g_free(state->status);
	g_free(state->profile_dir);
	g_free(state);
}

static LfwState *
lfw_state(LfUiManager *ui)
{
	return (LfwState *)g_object_get_data(G_OBJECT(ui), LFW_STATE_KEY);
}

/* the session's loot filter, borrowed (the session outlives the call) */
static LfLootFilter *
filter_of(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;

	session = lf_ui_windows_get_session(w);
	if (session == NULL || lf_session_get_loot(session) == NULL)
		return NULL;
	return lf_loot_system_get_filter(lf_session_get_loot(session));
}

/* --- the quick rules Add offers --- */

typedef struct {
	const gchar *label;
	const gchar *yaml;
} QuickRule;

static const QuickRule templates[] = {
	{ "Quest items", "name: \"Quest items\"\naction: take\nwhen:\n  kinds: [quest]\n" },
	{ "Gold", "name: \"Gold\"\naction: take\nwhen:\n  kinds: [gold, currency]\n" },
	{ "Uncommon and better", "name: \"Uncommon and better\"\naction: show\ncolor: \"#1eff00\"\nwhen:\n  tier-min: uncommon\n" },
	{ "Rare and better", "name: \"Rare and better\"\naction: show\ncolor: \"#0070dd\"\nwhen:\n  tier-min: rare\n" },
	{ "Epic and better", "name: \"Epic and better\"\naction: take\ncolor: \"#a335ee\"\nwhen:\n  tier-min: epic\n" },
	{ "Worth 100 gold", "name: \"Worth 100 gold\"\naction: show\nwhen:\n  value-min: 100\n" },
	{ "50 gold per kilogram", "name: \"50 gold per kilogram\"\naction: show\nwhen:\n  value-per-weight-min: 50\n" },
	{ "Junk", "name: \"Junk\"\naction: hide\nwhen:\n  tier-max: poor\n" },
	{ "Weapons", "name: \"Weapons\"\naction: show\nwhen:\n  kinds: [weapon]\n" },
	{ "Armor", "name: \"Armor\"\naction: show\nwhen:\n  kinds: [armor]\n" },
	{ "Ingredients", "name: \"Ingredients\"\naction: take\nwhen:\n  kinds: [ingredient, material]\n" },
	{ "Enchanted", "name: \"Enchanted\"\naction: show\nwhen:\n  enchanted: true\n" },
	{ "New looks", "name: \"New looks\"\naction: take\nwhen:\n  new-appearance: true\n" },
	{ "Usable by me", "name: \"Usable by me\"\naction: show\nwhen:\n  usable: true\n" },
	{ "Heavy and cheap", "name: \"Heavy and cheap\"\naction: hide\nwhen:\n  weight-min: 10\n  value-max: 50\n" }
};

/* the gold ladder "-" and "+" walk along */
static const gint value_ladder[] = {
	1, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000
};

/* the nearest step of the gold ladder in the direction asked */
static gdouble
ladder_step(
	gdouble value,
	gint    dir
){
	gint best;
	gint i;

	best = -1;
	for (i = 0; i < (gint)G_N_ELEMENTS(value_ladder); i++)
		if ((dir > 0 && (gdouble)value_ladder[i] > value && best < 0) ||
		    (dir < 0 && (gdouble)value_ladder[i] < value))
			best = i;
	return best >= 0 ? (gdouble)value_ladder[best] : value;
}

/* moves one named threshold; FALSE when the rule does not use it */
static gboolean
adjust_field(
	LfLootRule *rule,
	guint       field,
	gint        dir
){
	switch (field) {
	case FIELD_TIER_MIN:
		if ((rule->conditions & LF_LOOT_COND_TIER_MIN) == 0)
			return FALSE;
		rule->tier_min = CLAMP(rule->tier_min + dir, (gint)LF_ITEM_TIER_POOR, (gint)LF_ITEM_TIER_ARTIFACT);
		return TRUE;
	case FIELD_VALUE_MIN:
		if ((rule->conditions & LF_LOOT_COND_VALUE_MIN) == 0)
			return FALSE;
		rule->value_min = ladder_step(rule->value_min, dir);
		return TRUE;
	case FIELD_PER_WEIGHT_MIN:
		if ((rule->conditions & LF_LOOT_COND_PER_WEIGHT_MIN) == 0)
			return FALSE;
		rule->per_weight_min = MAX(rule->per_weight_min + 5.0 * (gdouble)dir, 1.0);
		return TRUE;
	case FIELD_WEIGHT_MIN:
		if ((rule->conditions & LF_LOOT_COND_WEIGHT_MIN) == 0)
			return FALSE;
		rule->weight_min = MAX(rule->weight_min + (gdouble)dir, 1.0);
		return TRUE;
	case FIELD_TIER_MAX:
		if ((rule->conditions & LF_LOOT_COND_TIER_MAX) == 0)
			return FALSE;
		rule->tier_max = CLAMP(rule->tier_max + dir, (gint)LF_ITEM_TIER_POOR, (gint)LF_ITEM_TIER_ARTIFACT);
		return TRUE;
	case FIELD_VALUE_MAX:
		if ((rule->conditions & LF_LOOT_COND_VALUE_MAX) == 0)
			return FALSE;
		rule->value_max = MAX(rule->value_max + 10.0 * (gdouble)dir, 0.0);
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * adjust_rule:
 * Moves a threshold one step.  With FIELD_AUTO the rule's main one: the
 * tier minimum, else the value minimum, the gold-per-kilogram minimum, the
 * weight minimum, the tier maximum, the value maximum; with a field named
 * (the Field button, gaps) that one, so a rule with two thresholds ("heavy
 * and cheap": weight minimum and value maximum) edits both.  FALSE when the
 * rule has none.
 */
static gboolean
adjust_rule(
	LfLootRule *rule,
	guint       field,
	gint        dir
){
	guint f;

	if (field != FIELD_AUTO)
		return adjust_field(rule, field, dir);
	for (f = FIELD_TIER_MIN; f < FIELD_COUNT; f++)
		if (adjust_field(rule, f, dir))
			return TRUE;
	return FALSE;
}

/* --- text --- */

/* "1. Gold: gold" or "2. (off) Junk: tier <= poor" */
static gchar *
row_text(
	LfLootRule *rule,
	guint       index
){
	g_autofree gchar *what = NULL;

	what = lf_loot_rule_describe(rule);
	return g_strdup_printf("%u. %s%s: %s", index + 1, rule->enabled ? "" : "(off) ", rule->name, what);
}

static void
set_status(
	LfwState    *state,
	const gchar *text
){
	g_free(state->status);
	state->status = g_strdup(text);
}

/* --- refresh --- */

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *page_text = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *line = NULL;
	LfLootFilter *filter;
	LfwState *state;
	guint pages;
	guint count;
	guint row;
	LfUiFrame *button;

	state = lfw_state(w->ui);
	filter = filter_of(w);
	if (state == NULL || filter == NULL)
		return;
	count = lf_loot_filter_get_rule_count(filter);
	pages = MAX(1u, (count + LF_UI_LOOT_FILTER_WINDOW_ROWS - 1) / LF_UI_LOOT_FILTER_WINDOW_ROWS);
	state->page = MIN(state->page, pages - 1);
	page_text = pages > 1 ? g_strdup_printf("  %u/%u", state->page + 1, pages) : g_strdup("");
	title = g_strdup_printf("Loot filter: %s (%s)%s", lf_loot_filter_get_name(filter),
	                        lf_loot_filter_get_enabled(filter) ? "on" : "off", page_text);
	lf_ui_win_set_text(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Title", title);

	for (row = 0; row < LF_UI_LOOT_FILTER_WINDOW_ROWS; row++) {
		g_autofree gchar *base = g_strdup_printf("%sRow%u", LF_UI_LOOT_FILTER_WINDOW_NAME, row);
		LfLootRule *rule;
		guint index;
		guint k;
		static const gchar *const parts[] = { "Label", "Toggle", "Action", "Less", "More", "Up", "Down", "Remove" };

		index = state->page * LF_UI_LOOT_FILTER_WINDOW_ROWS + row;
		rule = lf_loot_filter_get_rule(filter, index);
		for (k = 0; k < G_N_ELEMENTS(parts); k++) {
			g_autofree gchar *name = g_strconcat(base, parts[k], NULL);

			lf_ui_win_set_shown(w, name, rule != NULL &&
			                    !(k == 5 && index == 0) && !(k == 6 && index + 1 >= count));
		}
		if (rule == NULL)
			continue;
		line = row_text(rule, index);
		{
			g_autofree gchar *label = g_strconcat(base, "Label", NULL);
			/* gaps (G10): a rule with several conditions is cut short of the On button (166 units) */
			g_autofree gchar *fitted = lf_ui_win_ellipsize(w, line, 164.0f);

			lf_ui_win_set_text(w, label, fitted);
		}
		g_clear_pointer(&line, g_free);
		button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sToggle", base);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), rule->enabled ? "On" : "Off");
		button = lf_ui_win_getf(w, LF_TYPE_UI_BUTTON, "%sAction", base);
		if (button != NULL)
			lf_ui_button_set_text(LF_UI_BUTTON(button), lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)rule->action));
	}

	/* --- the buttons below --- */
	line = g_strdup_printf("Preset: %s", lf_loot_filter_preset_label(lf_loot_filter_preset_names()[state->preset]));
	button = lf_ui_win_get(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Preset", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), line);
	g_clear_pointer(&line, g_free);
	button = lf_ui_win_get(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Enabled", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), lf_loot_filter_get_enabled(filter) ? "Filter: on" : "Filter: off");
	line = g_strdup_printf("Else: %s", lf_enum_to_nick(LF_TYPE_LOOT_ACTION, (gint)lf_loot_filter_get_default_action(filter)));
	button = lf_ui_win_get(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Default", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), line);
	g_clear_pointer(&line, g_free);
	line = g_strdup_printf("- and + move: %s", field_labels[state->field]);
	button = lf_ui_win_get(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Field", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), line);
	g_clear_pointer(&line, g_free);
	line = g_strdup_printf("New: %s", templates[state->template_index].label);
	button = lf_ui_win_get(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Template", LF_TYPE_UI_BUTTON);
	if (button != NULL)
		lf_ui_button_set_text(LF_UI_BUTTON(button), line);

	if (state->status == NULL)
		/* one line of the panel's width (about 78 letters) */
		set_status(state, "The first rule that matches decides; gold and quest items always show.");
	lf_ui_win_set_text(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Status", state->status);
	lf_ui_win_set_shown(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Previous", state->page > 0);
	lf_ui_win_set_shown(w, LF_UI_LOOT_FILTER_WINDOW_NAME "Next", state->page + 1 < pages);
}

/* the loot window behind shows what the edit changed */
static void
refresh_loot_window(LfUiWindows *w)
{
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_LOOT))
		lf_ui_inventory_window_refresh(w, TRUE);
}

/* --- clicks --- */

/* the next action in the cycle take, show, hide, leave */
static LfLootAction
next_action(LfLootAction action)
{
	return (LfLootAction)(((gint)action + 1) % 4);
}

static void
lfw_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfLootRule) rule_new = NULL;
	LfLootFilter *filter;
	LfLootRule *rule;
	LfwState *state;
	g_autofree gchar *text = NULL;
	g_auto(GStrv) profiles = NULL;
	guint index;
	guint count;

	(void)args;
	state = lfw_state(w->ui);
	filter = filter_of(w);
	if (state == NULL || filter == NULL)
		return;
	set_status(state, NULL);

	/* --- the buttons below the rows --- */
	switch (id) {
	case ACT_PREVIOUS:
		if (state->page > 0)
			state->page--;
		refresh(w);
		return;
	case ACT_NEXT:
		state->page++;
		refresh(w);
		return;
	case ACT_CLOSE:
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_LOOT_FILTER);
		refresh_loot_window(w);
		return;
	case ACT_PRESET:
		/* the next preset replaces the rules (Off also switches the filter off) */
		state->preset = (state->preset + 1) % g_strv_length((gchar **)lf_loot_filter_preset_names());
		lf_loot_filter_apply_preset(filter, lf_loot_filter_preset_names()[state->preset]);
		text = g_strdup_printf("Preset %s applied.", lf_loot_filter_preset_label(lf_loot_filter_preset_names()[state->preset]));
		set_status(state, text);
		break;
	case ACT_ENABLED:
		lf_loot_filter_set_enabled(filter, !lf_loot_filter_get_enabled(filter));
		break;
	case ACT_DEFAULT:
		lf_loot_filter_set_default_action(filter, next_action(lf_loot_filter_get_default_action(filter)));
		break;
	case ACT_TEMPLATE:
		state->template_index = (state->template_index + 1) % G_N_ELEMENTS(templates);
		break;
	case ACT_FIELD:
		state->field = (state->field + 1) % FIELD_COUNT;
		break;
	case ACT_ADD:
		rule_new = lf_loot_rule_new_from_yaml(templates[state->template_index].yaml, &error);
		if (rule_new == NULL) {
			g_warning("loot filter editor: %s", error->message);
			set_status(state, "Could not add the rule.");
			break;
		}
		index = lf_loot_filter_add_rule(filter, rule_new);
		state->page = index / LF_UI_LOOT_FILTER_WINDOW_ROWS;
		set_status(state, "Rule added at the end; move it up to make it win sooner.");
		break;
	case ACT_SAVE:
		if (!lf_loot_filter_save_profile(filter, state->profile_dir, &error)) {
			text = g_strdup_printf("Not saved: %s", error->message);
			set_status(state, text);
			break;
		}
		{
			g_autoptr(LfSession) session = lf_ui_windows_get_session(w);

			/* the options follow: the profile and whether it acts */
			if (session != NULL && lf_session_get_config(session) != NULL)
				g_object_set(lf_session_get_config(session), "loot-filter-profile",
				             lf_loot_filter_get_name(filter), "loot-filter-enabled",
				             lf_loot_filter_get_enabled(filter), NULL);
		}
		if (!lf_loot_filter_save_options(NULL, lf_loot_filter_get_enabled(filter),
		                                 lf_loot_filter_get_name(filter), &error)) {
			text = g_strdup_printf("Profile saved, options not: %s", error->message);
			set_status(state, text);
			break;
		}
		text = g_strdup_printf("Saved as profile \"%s\".", lf_loot_filter_get_name(filter));
		set_status(state, text);
		break;
	case ACT_PROFILE:
		/* loads the next saved profile (round robin) */
		profiles = lf_loot_filter_list_profiles(state->profile_dir);
		count = g_strv_length(profiles);
		if (count == 0) {
			set_status(state, "No saved profiles yet: Save one first.");
			break;
		}
		state->profile_index = state->profile_index % count;
		if (!lf_loot_filter_load_profile(filter, state->profile_dir, profiles[state->profile_index], &error)) {
			text = g_strdup_printf("Not loaded: %s", error->message);
		} else {
			text = g_strdup_printf("Loaded profile \"%s\".", profiles[state->profile_index]);
			state->profile_index++;
		}
		set_status(state, text);
		break;
	default:
		/* --- a row: toggle, action, less, more, up, down, remove --- */
		index = state->page * LF_UI_LOOT_FILTER_WINDOW_ROWS + (guint)(id % 100);
		rule = lf_loot_filter_get_rule(filter, index);
		if (rule == NULL)
			break;
		if (id >= ACT_REMOVE) {
			lf_loot_filter_remove_rule(filter, index);
		} else if (id >= ACT_DOWN) {
			if (lf_loot_filter_move_rule(filter, index, 1) && (index + 1) % LF_UI_LOOT_FILTER_WINDOW_ROWS == 0)
				state->page++;
		} else if (id >= ACT_UP) {
			if (lf_loot_filter_move_rule(filter, index, -1) && index % LF_UI_LOOT_FILTER_WINDOW_ROWS == 0 &&
			    state->page > 0)
				state->page--;
		} else if (id >= ACT_MORE || id >= ACT_LESS) {
			if (adjust_rule(rule, state->field, id >= ACT_MORE ? 1 : -1)) {
				g_autofree gchar *what = lf_loot_rule_describe(rule);

				lf_loot_filter_rule_changed(filter);
				text = g_strdup_printf("%s: %s", rule->name, what);
				set_status(state, text);
			} else {
				text = state->field == FIELD_AUTO ? g_strdup("This rule has no threshold to move.")
				                                  : g_strdup_printf("This rule has no %s to move.",
				                                                    field_labels[state->field]);
				set_status(state, text);
			}
		} else if (id >= ACT_ACTION) {
			rule->action = next_action(rule->action);
			lf_loot_filter_rule_changed(filter);
		} else {
			lf_loot_filter_set_rule_enabled(filter, index, !rule->enabled);
		}
		break;
	}
	refresh(w);
	refresh_loot_window(w);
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
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* --- building --- */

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
	lf_ui_win_on_click(frame, w, lfw_action, id);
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

/* builds the window on @w; FALSE with @error when a part fails */
static gboolean
build(
	LfUiWindows  *w,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *back;
	LfUiFrame *child;
	guint row;

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_LOOT_FILTER_WINDOW_NAME, 0.5f, &panel, &local);
	if (root != NULL && panel != NULL) {
		back = lf_ui_win_make(w, "Texture", LF_UI_LOOT_FILTER_WINDOW_NAME "Back", panel, &local);
		if (back != NULL) {
			lf_ui_frame_set_all_points(back, NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(back), 0.09f, 0.07f, 0.06f, 0.95f);
			lf_ui_frame_set_mouse_enabled(back, FALSE);
		}
		child = make_label(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Title", 8.0f, 7.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.98f, 0.82f, 0.3f, 1.0f);
		for (row = 0; row < LF_UI_LOOT_FILTER_WINDOW_ROWS && local == NULL; row++) {
			g_autofree gchar *base = g_strdup_printf("%sRow%u", LF_UI_LOOT_FILTER_WINDOW_NAME, row);
			g_autofree gchar *n_label = g_strconcat(base, "Label", NULL);
			g_autofree gchar *n_toggle = g_strconcat(base, "Toggle", NULL);
			g_autofree gchar *n_action = g_strconcat(base, "Action", NULL);
			g_autofree gchar *n_less = g_strconcat(base, "Less", NULL);
			g_autofree gchar *n_more = g_strconcat(base, "More", NULL);
			g_autofree gchar *n_up = g_strconcat(base, "Up", NULL);
			g_autofree gchar *n_down = g_strconcat(base, "Down", NULL);
			g_autofree gchar *n_remove = g_strconcat(base, "Remove", NULL);
			gfloat y;
			gint r;

			y = ROW_TOP + ROW_H * (gfloat)row;
			r = (gint)row;
			make_label(w, panel, n_label, 8.0f, y + 1.0f, 166.0f, &local);
			make_button(w, panel, n_toggle, "On", 176.0f, y, 22.0f, ACT_TOGGLE + r, &local);
			make_button(w, panel, n_action, "show", 200.0f, y, 28.0f, ACT_ACTION + r, &local);
			make_button(w, panel, n_less, "-", 230.0f, y, 12.0f, ACT_LESS + r, &local);
			make_button(w, panel, n_more, "+", 244.0f, y, 12.0f, ACT_MORE + r, &local);
			make_button(w, panel, n_up, "^", 258.0f, y, 12.0f, ACT_UP + r, &local);
			make_button(w, panel, n_down, "v", 272.0f, y, 12.0f, ACT_DOWN + r, &local);
			make_button(w, panel, n_remove, "x", 286.0f, y, 12.0f, ACT_REMOVE + r, &local);
		}
		child = make_label(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Status", 8.0f, 128.0f, 304.0f, &local);
		if (child != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.64f, 1.0f);
		/* the preset's label is the longest ("Preset: Off (show everything)",
		 * 29 letters): the row gives it the room (M21 integration's window
		 * check) */
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Preset", "Preset", 8.0f, 142.0f, 140.0f,
		            ACT_PRESET, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Enabled", "Filter", 152.0f, 142.0f, 56.0f,
		            ACT_ENABLED, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Default", "Else", 212.0f, 142.0f, 60.0f,
		            ACT_DEFAULT, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Add", "Add", 8.0f, 155.0f, 30.0f, ACT_ADD,
		            &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Template", "New", 42.0f, 155.0f, 134.0f,
		            ACT_TEMPLATE, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Save", "Save", 180.0f, 155.0f, 36.0f,
		            ACT_SAVE, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Profile", "Profile", 220.0f, 155.0f, 44.0f,
		            ACT_PROFILE, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Field", "Field", 8.0f, 169.0f, 140.0f,
		            ACT_FIELD, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Previous", "Previous", 8.0f, 183.0f, 52.0f,
		            ACT_PREVIOUS, &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Next", "Next", 64.0f, 183.0f, 52.0f, ACT_NEXT,
		            &local);
		make_button(w, panel, LF_UI_LOOT_FILTER_WINDOW_NAME "Close", "Close", 260.0f, 183.0f, 52.0f,
		            ACT_CLOSE, &local);
	}
	if (local != NULL || root == NULL) {
		root = lf_ui_manager_get_frame(w->ui, LF_UI_LOOT_FILTER_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(w->ui, root);
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the loot filter window was not built");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return TRUE;
}

/* --- entry points --- */

static LfwState *
state_ensure(LfUiManager *ui)
{
	LfwState *state;

	state = lfw_state(ui);
	if (state == NULL) {
		state = g_new0(LfwState, 1);
		g_object_set_data_full(G_OBJECT(ui), LFW_STATE_KEY, state, lfw_state_free);
	}
	return state;
}

void
lf_ui_loot_filter_window_set_profile_dir(
	LfUiManager *ui,
	const gchar *dir
){
	LfwState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = state_ensure(ui);
	g_free(state->profile_dir);
	state->profile_dir = g_strdup(dir);
}

gboolean
lf_ui_loot_filter_window_open(LfUiManager *ui)
{
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	LfwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w == NULL || filter_of(w) == NULL)
		return FALSE;

	/* --- built on first use --- */
	if (lf_ui_manager_get_frame(ui, LF_UI_LOOT_FILTER_WINDOW_NAME) == NULL && !build(w, &error)) {
		g_warning("loot filter window: %s", error->message);
		return FALSE;
	}
	state = state_ensure(ui);
	state->page = 0;
	set_status(state, NULL);
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_FILTER)) {
		refresh(w);
		return TRUE;
	}
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LOOT_FILTER);
}

gboolean
lf_ui_loot_filter_window_click(
	LfUiManager *ui,
	const gchar *part
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(part != NULL, FALSE);

	if (!lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_FILTER))
		return FALSE;
	full = g_strconcat(LF_UI_LOOT_FILTER_WINDOW_NAME, part, NULL);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame) || !lf_ui_frame_is_shown(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gchar *
lf_ui_loot_filter_window_get_row(
	LfUiManager *ui,
	guint        row
){
	LfUiWindows *w;
	LfLootFilter *filter;
	LfLootRule *rule;
	LfwState *state;
	guint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	w = lf_ui_windows_state_peek(ui);
	state = lfw_state(ui);
	if (w == NULL || state == NULL || row >= LF_UI_LOOT_FILTER_WINDOW_ROWS ||
	    !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_FILTER))
		return NULL;
	filter = filter_of(w);
	if (filter == NULL)
		return NULL;
	index = state->page * LF_UI_LOOT_FILTER_WINDOW_ROWS + row;
	rule = lf_loot_filter_get_rule(filter, index);
	return rule != NULL ? row_text(rule, index) : NULL;
}

const gchar *
lf_ui_loot_filter_window_get_status(LfUiManager *ui)
{
	LfwState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = lfw_state(ui);
	if (state == NULL || !lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOOT_FILTER))
		return NULL;
	return state->status;
}

/* --- the loot window's highlight --- */

void
lf_ui_loot_filter_highlight(
	LfUiWindows  *w,
	const gchar  *name,
	LfLootSystem *loot,
	LfContainer  *container,
	LfItem       *item
){
	g_autoptr(LfLootDecision) decision = NULL;
	guint i;

	if (loot == NULL || container == NULL || item == NULL || !lf_loot_system_filter_active(loot, container))
		return;
	decision = lf_loot_system_get_decision(loot, container, item);
	if (!decision->has_color)
		return;
	for (i = 0; i < 4; i++) {
		LfUiFrame *edge;

		edge = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%sEdge%u", name, i);
		if (edge == NULL)
			continue;
		lf_ui_texture_set_color(LF_UI_TEXTURE(edge), decision->color[0], decision->color[1],
		                        decision->color[2], 1.0f);
		if (!lf_ui_frame_is_shown(edge))
			lf_ui_frame_show(edge);
	}
}
