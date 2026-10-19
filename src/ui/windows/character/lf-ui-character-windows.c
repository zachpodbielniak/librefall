/*
 * lf-ui-character-windows.c - the skills tracker, the reputation window,
 * the achievements window and the achievement toast
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  Our own layout after World of Warcraft's character
 * panes, one engine for the three windows on the classic 320x200 panel
 * (both skins draw it, the modern one at the window's resolution):
 *
 *   NAME > NAMEPanel (320 x 200)
 *     > ...Rim, ...Back, ...Title (top), ...Close (top right)
 *     > the list, 6,16 150 x 140: LF_UI_CHARACTER_WINDOW_ROWS rows of 10
 *       units: headers in gold, rows with their text left, their value
 *       right and a bar behind (the skill's progress to its next point,
 *       the standing, the achievement's progress); the selection on a
 *       lighter band; Up / Down under it
 *     > ...Details (162,16 152 x 150): the selected row
 *     > ...Filter (162,181): the reputation's rows (known, guilds, all),
 *       the achievements' category
 *
 * Every window keeps a Pane (rows, selection, first row, filter) in the
 * state on the manager; the skills and achievements panes follow their
 * models' "changed" signals while open, the reputation reads the
 * factions whenever it shows.  The toast is a HUD frame over the
 * session's #LrgAchievementToasts, shown with `ui.achievement-toasts`.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <libregnum.h>
#include <string.h>

#define CHAR_STATE_KEY   "lf-ui-character-windows"
#define LIST_X           (6.0f)
#define LIST_Y           (16.0f)
#define LIST_W           (150.0f)
#define ROW_H            (10.0f)
#define VALUE_W          (40.0f)
#define DETAILS_X        (162.0f)
#define DETAILS_Y        (16.0f)
#define DETAILS_W        (152.0f)
#define DETAILS_H        (150.0f)
#define DETAILS_LINES    (17)
#define TOAST_W          (160.0f)
#define TOAST_H          (31.0f)
#define TOAST_Y          (26.0f)

#define PANES            (3)
#define PANE_SKILLS      (0)
#define PANE_REPUTATION  (1)
#define PANE_ACHIEVEMENTS (2)

enum {
	ACT_ROW = 0,       /* + row */
	ACT_UP = 100,
	ACT_DOWN,
	ACT_CLOSE,
	ACT_FILTER
};

/* one row of a list */
typedef struct {
	gchar    *key;
	gchar    *text;
	gchar    *value;
	gchar    *joined;     /* "text\tvalue" for scripts */
	gboolean  header;
	gdouble   bar;        /* < 0: no bar */
	gfloat    color[3];   /* the text's */
	gfloat    bar_color[3];
} Row;

typedef struct {
	LfUiWindowKind  kind;
	const gchar    *name;
	GArray         *rows;      /* Row */
	gchar          *selected;  /* key */
	guint           first;
	gint            filter;
	gchar          *details;
	gchar          *title;
} Pane;

typedef struct {
	Pane      panes[PANES];
	GWeakRef  tracker;
	GWeakRef  achievements;
	gulong    tracker_id;
	gulong    achievements_id;
	GWeakRef  session;
	gchar    *toast_text;
} CharState;

static const gchar *const pane_names[PANES] = {
	LF_UI_SKILLS_WINDOW_NAME, LF_UI_REPUTATION_WINDOW_NAME, LF_UI_ACHIEVEMENTS_WINDOW_NAME
};

static const LfUiWindowKind pane_kinds[PANES] = {
	LF_UI_WINDOW_KIND_SKILLS, LF_UI_WINDOW_KIND_REPUTATION, LF_UI_WINDOW_KIND_ACHIEVEMENTS
};

static void
row_clear(gpointer data)
{
	Row *row;

	row = (Row *)data;
	g_free(row->key);
	g_free(row->text);
	g_free(row->value);
	g_free(row->joined);
}

static void
char_state_free(gpointer data)
{
	g_autoptr(LfSkillTracker) tracker = NULL;
	g_autoptr(LfAchievements) achievements = NULL;
	CharState *state;
	guint i;

	state = (CharState *)data;
	tracker = (LfSkillTracker *)g_weak_ref_get(&state->tracker);
	if (tracker != NULL && state->tracker_id != 0)
		g_signal_handler_disconnect(tracker, state->tracker_id);
	achievements = (LfAchievements *)g_weak_ref_get(&state->achievements);
	if (achievements != NULL && state->achievements_id != 0)
		g_signal_handler_disconnect(achievements, state->achievements_id);
	g_weak_ref_clear(&state->tracker);
	g_weak_ref_clear(&state->achievements);
	g_weak_ref_clear(&state->session);
	for (i = 0; i < PANES; i++) {
		g_array_unref(state->panes[i].rows);
		g_free(state->panes[i].selected);
		g_free(state->panes[i].details);
		g_free(state->panes[i].title);
	}
	g_free(state->toast_text);
	g_free(state);
}

static CharState *
char_state(LfUiManager *ui)
{
	return (CharState *)g_object_get_data(G_OBJECT(ui), CHAR_STATE_KEY);
}

static gint
pane_index(LfUiWindowKind kind)
{
	gint i;

	for (i = 0; i < PANES; i++)
		if (pane_kinds[i] == kind)
			return i;
	return -1;
}

static Pane *
pane_for(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	CharState *state;
	gint index;

	state = char_state(ui);
	index = pane_index(kind);
	return state != NULL && index >= 0 ? &state->panes[index] : NULL;
}

/* --- rows --- */

static Row *
add_row(
	Pane        *pane,
	const gchar *key,
	const gchar *text,
	const gchar *value,
	gboolean     header,
	gdouble      bar
){
	Row row;

	memset(&row, 0, sizeof(row));
	row.key = g_strdup(key);
	row.text = g_strdup(text);
	row.value = g_strdup(value != NULL ? value : "");
	row.joined = g_strdup_printf("%s\t%s", text, row.value);
	row.header = header;
	row.bar = bar;
	row.color[0] = header ? 0.95f : 0.95f;
	row.color[1] = header ? 0.78f : 0.95f;
	row.color[2] = header ? 0.25f : 0.9f;
	row.bar_color[0] = 0.35f;
	row.bar_color[1] = 0.3f;
	row.bar_color[2] = 0.2f;
	g_array_append_val(pane->rows, row);
	return &g_array_index(pane->rows, Row, pane->rows->len - 1);
}

static void
set_rgb(
	gfloat *c,
	gfloat  r,
	gfloat  g,
	gfloat  b
){
	c[0] = r;
	c[1] = g;
	c[2] = b;
}

/* --- the skills tracker --- */

static const gchar *
group_name(LfSkillGroup group)
{
	switch (group) {
	case LF_SKILL_GROUP_PRIMARY: return LF_N("Primary skills");
	case LF_SKILL_GROUP_MAJOR:   return LF_N("Major skills");
	case LF_SKILL_GROUP_MINOR:   return LF_N("Minor skills");
	case LF_SKILL_GROUP_MISCELLANEOUS:
	default:                     return LF_N("Miscellaneous skills");
	}
}

static gchar *
skill_details(
	const LfSkillProgress *row,
	LfSkillTracker        *tracker,
	gboolean               master
){
	GString *text;

	text = g_string_new(NULL);
	g_string_append_printf(text, "%s %d%%\n%s", row->name, row->value, group_name(row->group));
	g_string_truncate(text, text->len - 1);   /* "skills" -> "skill" */
	g_string_append(text, row->levels ? LF_N(", counts towards your level.\n\n") : ".\n\n");
	/* M11 (U11.4): past 100 the permanent value, its title and the ladder */
	if (row->base > LF_SKILL_SOFT_CAP)
		g_string_append_printf(text, "Mastery: %d%s%s (it counts as %d).\n", row->base,
		                       row->title != NULL ? ", " : "", row->title != NULL ? row->title : "",
		                       lf_skill_softcap_effective(row->base));
	if (row->maxed)
		g_string_append(text, row->base >= LF_SKILL_HARD_CAP ? LF_N("It has reached its peak.\n")
		                                                      : LF_N("It rises no further.\n"));
	else if (row->base >= LF_SKILL_SOFT_CAP)
		g_string_append_printf(text, "Past 100 (softcap, x%d uses): next point %d%% earned.\n",
		                       lf_skill_softcap_cost_multiplier(row->base),
		                       (gint)(row->fraction * 100.0));
	else
		g_string_append_printf(text, "Next point: %d of %d uses (%d%%).\nSkill checks come every six hours "
		                       "and after rests.\n", row->uses, row->needed, (gint)(row->fraction * 100.0));
	if (row->base >= LF_SKILL_SOFT_CAP && lf_master_perk_get_name(row->skill) != NULL) {
		g_autofree gchar *perk = NULL;

		perk = lf_master_perk_describe(row->skill);
		g_string_append_printf(text, "Master perk%s: %s. %s\n", master ? "" : " (off)",
		                       lf_master_perk_get_name(row->skill), perk);
	}
	if (row->recent > 0)
		g_string_append_printf(text, LF_TR("Gained lately: +%d.\n"), row->recent);
	(void)tracker;
	return g_string_free(text, FALSE);
}

static void
build_skills(
	Pane      *pane,
	LfSession *session
){
	g_autoptr(GPtrArray) rows = NULL;
	g_autoptr(GPtrArray) gains = NULL;
	LfSkillTracker *tracker;
	LfLevelProgress level;
	LfMastery *mastery;
	LfPlayer *player;
	gboolean master;
	gint group;
	GString *recent;
	guint i;

	player = session != NULL ? lf_session_get_player(session) : NULL;
	if (player == NULL) {
		pane->title = g_strdup(LF_N("Skills"));
		return;
	}
	tracker = lf_skill_tracker_get_for_session(session);
	mastery = lf_mastery_get_for_session(session);
	rows = lf_skill_tracker_collect(tracker, player);
	lf_level_progress_get(player, &level);
	pane->title = g_strdup_printf(LF_TR("Skills - level %d, %d%% to %d"), level.level,
	                              (gint)(level.fraction * 100.0), level.level + 1);
	group = -1;
	for (i = 0; i < rows->len; i++) {
		const LfSkillProgress *p = (const LfSkillProgress *)g_ptr_array_index(rows, i);
		g_autofree gchar *name = NULL;
		g_autofree gchar *value = NULL;
		Row *row;

		if ((gint)p->group != group) {
			group = (gint)p->group;
			add_row(pane, NULL, group_name(p->group), NULL, TRUE, -1.0);
		}
		/* the skills that make the level are marked; M11: a working
		 * master perk "+", a skill climbing past 100 "^" */
		master = mastery != NULL && lf_mastery_is_master(mastery, p->skill) &&
		         lf_master_perk_get_kind(p->skill) != LF_MASTER_PERK_KIND_NONE;
		name = g_strdup_printf("%s%s%s%s", p->name, p->levels ? " *" : "", master ? " +" : "",
		                       p->past_cap && p->base >= LF_SKILL_SOFT_CAP ? " ^" : "");
		/* the permanent value shows past 100 (the effective one below) */
		value = p->recent > 0 ? g_strdup_printf("+%d %d", p->recent, MAX(p->value, p->base))
		                      : g_strdup_printf("%d", MAX(p->value, p->base));
		row = add_row(pane, lf_enum_to_nick(LF_TYPE_SKILL, (gint)p->skill), name, value, FALSE, p->fraction);
		switch (p->group) {
		case LF_SKILL_GROUP_PRIMARY:
			set_rgb(row->bar_color, 0.55f, 0.42f, 0.12f);
			break;
		case LF_SKILL_GROUP_MAJOR:
			set_rgb(row->bar_color, 0.2f, 0.35f, 0.55f);
			break;
		case LF_SKILL_GROUP_MINOR:
			set_rgb(row->bar_color, 0.22f, 0.45f, 0.25f);
			break;
		case LF_SKILL_GROUP_MISCELLANEOUS:
		default:
			set_rgb(row->bar_color, 0.32f, 0.32f, 0.32f);
			break;
		}
		if (pane->selected == NULL)
			pane->selected = g_strdup(row->key);
		if (g_strcmp0(pane->selected, row->key) == 0)
			pane->details = skill_details(p, tracker, mastery != NULL &&
			                              lf_mastery_is_master(mastery, p->skill));
	}

	/* the level and the recent gains under the skill */
	recent = g_string_new(NULL);
	g_string_append_printf(recent, LF_TR("%s\nLevel %d: skill sum %d, the next level at %d.\n* counts towards it.\n"),
	                       pane->details != NULL ? pane->details : "", level.level, level.sum, level.next_sum);
	gains = tracker != NULL ? lf_skill_tracker_get_gains(tracker) : NULL;
	if (gains != NULL && gains->len > 0) {
		g_string_append(recent, LF_N("\nRecent gains:\n"));
		for (i = 0; i < gains->len && i < 5; i++) {
			const LfSkillGain *gain = (const LfSkillGain *)g_ptr_array_index(gains, i);
			g_autofree gchar *name = lf_skill_get_display_name(gain->skill);

			g_string_append_printf(recent, "%s to %d\n", name, gain->value);
		}
	}
	g_free(pane->details);
	pane->details = g_string_free(recent, FALSE);
}

/* --- the reputation window --- */

static const gchar *
reputation_filter_label(gint filter)
{
	switch (filter) {
	case LF_REPUTATION_FILTER_GUILDS: return LF_N("Guilds");
	case LF_REPUTATION_FILTER_ALL:    return LF_N("All");
	case LF_REPUTATION_FILTER_KNOWN:
	default:                          return LF_N("Known");
	}
}

static gchar *
reputation_details(const LfReputationRow *r)
{
	GString *text;

	text = g_string_new(NULL);
	g_string_append_printf(text, "%s\n%s (%d)\n\n", r->name, r->standing, r->reputation);
	if (r->guild) {
		if (r->member)
			g_string_append_printf(text, LF_TR("Your rank: %s (%d).\n"), r->rank_title != NULL ? r->rank_title : "?",
			                       r->rank);
		else
			g_string_append(text, LF_N("You are not a member.\n"));
		if (r->next_text != NULL)
			g_string_append_printf(text, "%s\n", r->next_text);
		if (r->next_rank >= 0)
			g_string_append(text, r->next_ready ? LF_N("You qualify now.") : LF_N("You do not qualify yet."));
	}
	return g_string_free(text, FALSE);
}

static void
build_reputation(
	Pane      *pane,
	LfSession *session
){
	g_autoptr(GPtrArray) rows = NULL;
	gint part;
	guint i;

	pane->title = g_strdup(LF_N("Reputation"));
	if (session == NULL)
		return;
	rows = lf_reputation_collect(session, (LfReputationFilter)pane->filter);
	g_free(pane->title);
	pane->title = g_strdup_printf(LF_TR("Reputation (%u)"), rows->len);
	part = -1;
	for (i = 0; i < rows->len; i++) {
		const LfReputationRow *r = (const LfReputationRow *)g_ptr_array_index(rows, i);
		g_autofree gchar *key = g_strdup_printf("%d", r->faction);
		g_autofree gchar *name = NULL;
		Row *row;

		if ((gint)r->guild != part) {
			part = (gint)r->guild;
			add_row(pane, NULL, r->guild ? LF_N("Guilds, temples and orders") : LF_N("Factions"), NULL, TRUE, -1.0);
		}
		name = r->member ? g_strdup_printf("%s +", r->name) : g_strdup(r->name);
		row = add_row(pane, key, name, r->standing, FALSE, r->bar);
		if (r->reputation < 0)
			set_rgb(row->bar_color, 0.55f, 0.15f, 0.12f);
		else
			set_rgb(row->bar_color, 0.2f, 0.45f, 0.2f);
		if (pane->selected == NULL)
			pane->selected = g_strdup(key);
		if (g_strcmp0(pane->selected, key) == 0)
			pane->details = reputation_details(r);
	}
}

/* --- achievement icons (G7) --- */

#define ICON_SIZE (16.0f)

/* the medal colour of a category: stable, taken from its id */
static void
category_colour(
	const gchar *category,
	gfloat      *r,
	gfloat      *g,
	gfloat      *b
){
	static const gfloat palette[][3] = {
		{ 0.62f, 0.20f, 0.16f }, { 0.20f, 0.45f, 0.24f }, { 0.20f, 0.32f, 0.60f }, { 0.52f, 0.36f, 0.14f },
		{ 0.42f, 0.22f, 0.52f }, { 0.16f, 0.46f, 0.50f }, { 0.58f, 0.46f, 0.12f }, { 0.36f, 0.36f, 0.40f }
	};
	guint index;

	index = g_str_hash(category != NULL ? category : "") % G_N_ELEMENTS(palette);
	*r = palette[index][0];
	*g = palette[index][1];
	*b = palette[index][2];
}

/*
 * show_icon:
 * Draws @achievement's icon in the three frames "<prefix>IconRim",
 * "<prefix>IconBack" and "<prefix>IconImage": its own image when the
 * catalogue gave a source (a mod's PNG: "mod:ID/icons/x.png"), else a
 * medal of our own (a gold rim round the category's colour), dim until it
 * is earned.  Nothing is shown for @achievement NULL or a hidden one.
 */
static void
show_icon(
	LfUiManager    *ui,
	const gchar    *prefix,
	LrgAchievement *achievement,
	gboolean        secret
){
	g_autofree gchar *rim_name = g_strdup_printf("%sIconRim", prefix);
	g_autofree gchar *back_name = g_strdup_printf("%sIconBack", prefix);
	g_autofree gchar *image_name = g_strdup_printf("%sIconImage", prefix);
	LfUiFrame *rim;
	LfUiFrame *back;
	LfUiFrame *image;
	gboolean unlocked;
	const gchar *icon;
	gfloat r;
	gfloat g;
	gfloat b;

	rim = lf_ui_manager_get_frame(ui, rim_name);
	back = lf_ui_manager_get_frame(ui, back_name);
	image = lf_ui_manager_get_frame(ui, image_name);
	if (rim == NULL || back == NULL || image == NULL)
		return;
	if (achievement == NULL || secret) {
		lf_ui_frame_hide(rim);
		lf_ui_frame_hide(back);
		lf_ui_frame_hide(image);
		return;
	}
	unlocked = lrg_achievement_is_unlocked(achievement);
	category_colour(lrg_achievement_get_category(achievement), &r, &g, &b);
	lf_ui_texture_set_color(LF_UI_TEXTURE(rim), unlocked ? 0.95f : 0.45f, unlocked ? 0.78f : 0.38f,
	                        unlocked ? 0.25f : 0.20f, 1.0f);
	lf_ui_texture_set_color(LF_UI_TEXTURE(back), unlocked ? r : r * 0.45f, unlocked ? g : g * 0.45f,
	                        unlocked ? b : b * 0.45f, 1.0f);
	icon = lrg_achievement_get_icon(achievement);
	lf_ui_frame_show(rim);
	lf_ui_frame_show(back);
	if (icon != NULL && icon[0] != '\0') {
		lf_ui_texture_set_source(LF_UI_TEXTURE(image), icon);
		lf_ui_frame_set_alpha(image, unlocked ? 1.0f : 0.45f);
		lf_ui_frame_show(image);
	} else {
		lf_ui_frame_hide(image);
	}
}

/* builds the three icon frames of @prefix inside @parent at (@x, @y) */
static void
build_icon(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	g_autofree gchar *rim_name = g_strdup_printf("%sIconRim", prefix);
	g_autofree gchar *back_name = g_strdup_printf("%sIconBack", prefix);
	g_autofree gchar *image_name = g_strdup_printf("%sIconImage", prefix);
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", rim_name, parent, error);
	if (frame != NULL) {
		lf_ui_win_place(frame, x, y, ICON_SIZE + 2.0f, ICON_SIZE + 2.0f);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 2);
		lf_ui_frame_hide(frame);
	}
	frame = lf_ui_win_make(w, "Texture", back_name, parent, error);
	if (frame != NULL) {
		lf_ui_win_place(frame, x + 1.0f, y + 1.0f, ICON_SIZE, ICON_SIZE);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 3);
		lf_ui_frame_hide(frame);
	}
	frame = lf_ui_win_make(w, "Texture", image_name, parent, error);
	if (frame != NULL) {
		lf_ui_win_place(frame, x + 1.0f, y + 1.0f, ICON_SIZE, ICON_SIZE);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 4);
		lf_ui_frame_hide(frame);
	}
}

/* --- the achievements window --- */

/* the category the filter shows, NULL for all */
static gchar *
achievement_category(
	LfAchievements *achievements,
	gint            filter
){
	g_auto(GStrv) categories = NULL;

	if (achievements == NULL || filter <= 0)
		return NULL;
	categories = lf_achievements_get_categories(achievements);
	if ((guint)filter > g_strv_length(categories))
		return NULL;
	return g_strdup(categories[filter - 1]);
}

static gchar *
achievement_details(
	LfAchievements *achievements,
	LrgAchievement *a
){
	g_autofree gchar *progress = NULL;
	gboolean secret;
	GString *text;

	secret = lrg_achievement_is_hidden(a) && !lrg_achievement_is_unlocked(a);
	text = g_string_new(NULL);
	if (secret) {
		g_string_append(text, LF_N("Hidden achievement\n\nKeep playing to find out."));
		return g_string_free(text, FALSE);
	}
	g_string_append_printf(text, "%s\n%u points, %s\n\n%s\n\n", lrg_achievement_get_name(a),
	                       lrg_achievement_get_points(a),
	                       lrg_achievement_get_scope(a) == LRG_ACHIEVEMENT_SCOPE_ACCOUNT ? "account" : "this character",
	                       lrg_achievement_get_description(a) != NULL ? lrg_achievement_get_description(a) : "");
	progress = lf_achievements_describe(achievements, lrg_achievement_get_id(a));
	if (progress != NULL)
		g_string_append(text, progress);
	return g_string_free(text, FALSE);
}

static void
build_achievements(
	Pane      *pane,
	LfSession *session
){
	g_autoptr(GPtrArray) list = NULL;
	g_autofree gchar *category = NULL;
	LfAchievements *achievements;
	const gchar *shown_category;
	guint unlocked;
	guint points;
	guint total;
	guint count;
	guint i;

	achievements = session != NULL ? lf_achievements_get_for_session(session) : NULL;
	if (achievements == NULL) {
		pane->title = g_strdup(LF_N("Achievements"));
		return;
	}
	category = achievement_category(achievements, pane->filter);
	count = lf_achievements_count(achievements, category, &unlocked, &points, &total);
	pane->title = g_strdup_printf(LF_TR("Achievements - %u of %u, %u / %u points"), unlocked, count, points, total);
	list = lrg_achievement_manager_list(lf_achievements_get_manager(achievements), category);
	shown_category = NULL;
	for (i = 0; i < list->len; i++) {
		LrgAchievement *a = (LrgAchievement *)g_ptr_array_index(list, i);
		g_autofree gchar *value = NULL;
		gboolean secret;
		Row *row;

		if (g_strcmp0(shown_category, lrg_achievement_get_category(a)) != 0 || i == 0) {
			const gchar *name;

			shown_category = lrg_achievement_get_category(a);
			name = lf_achievements_get_category_name(achievements, shown_category);
			add_row(pane, NULL, name != NULL ? name : LF_N("Other"), NULL, TRUE, -1.0);
		}
		secret = lrg_achievement_is_hidden(a) && !lrg_achievement_is_unlocked(a);
		value = g_strdup_printf("%u", lrg_achievement_get_points(a));
		row = add_row(pane, lrg_achievement_get_id(a), secret ? "Hidden achievement" : lrg_achievement_get_name(a),
		              value, FALSE, secret ? 0.0 : lrg_achievement_get_fraction(a));
		if (lrg_achievement_is_unlocked(a)) {
			set_rgb(row->color, 1.0f, 0.85f, 0.35f);
			set_rgb(row->bar_color, 0.5f, 0.38f, 0.1f);
		} else {
			set_rgb(row->color, secret ? 0.6f : 0.85f, secret ? 0.6f : 0.85f, secret ? 0.6f : 0.85f);
			set_rgb(row->bar_color, 0.2f, 0.3f, 0.5f);
		}
		if (pane->selected == NULL)
			pane->selected = g_strdup(row->key);
		if (g_strcmp0(pane->selected, row->key) == 0)
			pane->details = achievement_details(achievements, a);
	}
}

/* --- reading and drawing a pane --- */

static void
reload(
	LfUiWindows *w,
	Pane        *pane
){
	g_autoptr(LfSession) session = NULL;
	gboolean seen;
	guint i;

	g_array_set_size(pane->rows, 0);
	g_clear_pointer(&pane->details, g_free);
	g_clear_pointer(&pane->title, g_free);
	session = lf_ui_windows_get_session(w);
	switch (pane->kind) {
	case LF_UI_WINDOW_KIND_SKILLS:
		build_skills(pane, session);
		break;
	case LF_UI_WINDOW_KIND_REPUTATION:
		build_reputation(pane, session);
		break;
	case LF_UI_WINDOW_KIND_ACHIEVEMENTS:
	default:
		build_achievements(pane, session);
		break;
	}
	/* the selection left the list (another filter): the first row */
	seen = FALSE;
	for (i = 0; i < pane->rows->len && !seen; i++)
		seen = !g_array_index(pane->rows, Row, i).header &&
		       g_strcmp0(g_array_index(pane->rows, Row, i).key, pane->selected) == 0;
	if (!seen && pane->rows->len > 0) {
		g_clear_pointer(&pane->selected, g_free);
		for (i = 0; i < pane->rows->len && pane->selected == NULL; i++)
			if (!g_array_index(pane->rows, Row, i).header)
				pane->selected = g_strdup(g_array_index(pane->rows, Row, i).key);
		if (pane->selected != NULL) {
			g_array_set_size(pane->rows, 0);
			g_clear_pointer(&pane->details, g_free);
			g_clear_pointer(&pane->title, g_free);
			reload(w, pane);
			return;
		}
	}
	if (pane->first >= pane->rows->len)
		pane->first = pane->rows->len > 0 ? pane->rows->len - 1 : 0;
}

static gchar *
clip_lines(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width,
	guint        max_lines
){
	g_autofree gchar *wrapped = NULL;
	g_auto(GStrv) lines = NULL;
	GString *out;
	guint i;

	wrapped = lf_ui_win_wrap(w, text, width);
	lines = g_strsplit(wrapped != NULL ? wrapped : "", "\n", -1);
	out = g_string_new(NULL);
	for (i = 0; lines[i] != NULL && i < max_lines; i++) {
		if (i > 0)
			g_string_append_c(out, '\n');
		g_string_append(out, lines[i]);
	}
	return g_string_free(out, FALSE);
}

/* the first line of @text that fits @width */
static gchar *
one_line(
	LfUiWindows *w,
	const gchar *text,
	gfloat       width
){
	gchar *wrapped;

	wrapped = lf_ui_win_wrap(w, text, width);
	if (wrapped == NULL)
		return g_strdup(text);
	if (strchr(wrapped, '\n') != NULL)
		*strchr(wrapped, '\n') = '\0';
	return wrapped;
}

static void
refresh(
	LfUiWindows *w,
	Pane        *pane
){
	g_autofree gchar *details = NULL;
	guint i;

	for (i = 0; i < LF_UI_CHARACTER_WINDOW_ROWS; i++) {
		LfUiFrame *text_frame;
		LfUiFrame *value_frame;
		LfUiFrame *back;
		LfUiFrame *bar;
		const Row *row;
		guint index;

		index = pane->first + i;
		text_frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%uText", pane->name, i);
		value_frame = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "%sRow%uValue", pane->name, i);
		back = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%sRow%uBack", pane->name, i);
		bar = lf_ui_win_getf(w, LF_TYPE_UI_TEXTURE, "%sRow%uBar", pane->name, i);
		if (text_frame == NULL || value_frame == NULL || back == NULL || bar == NULL)
			continue;
		if (index >= pane->rows->len) {
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), "");
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(value_frame), "");
			lf_ui_frame_hide(back);
			lf_ui_frame_hide(bar);
			continue;
		}
		row = &g_array_index(pane->rows, Row, index);
		{
			g_autofree gchar *shown = one_line(w, row->text, LIST_W - VALUE_W - 4.0f);

			lf_ui_font_string_set_text(LF_UI_FONT_STRING(text_frame), shown);
		}
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(text_frame), row->color[0], row->color[1], row->color[2], 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(value_frame), row->value);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(value_frame), row->color[0], row->color[1], row->color[2],
		                            1.0f);
		if (!row->header && g_strcmp0(row->key, pane->selected) == 0)
			lf_ui_frame_show(back);
		else
			lf_ui_frame_hide(back);
		if (row->bar > 0.0) {
			lf_ui_frame_set_size(bar, (gfloat)(LIST_W * CLAMP(row->bar, 0.0, 1.0)), ROW_H - 2.0f);
			lf_ui_texture_set_color(LF_UI_TEXTURE(bar), row->bar_color[0], row->bar_color[1], row->bar_color[2],
			                        0.85f);
			lf_ui_frame_show(bar);
		} else {
			lf_ui_frame_hide(bar);
		}
	}
	details = clip_lines(w, pane->details != NULL ? pane->details : LF_N("Nothing to show."), DETAILS_W, DETAILS_LINES);
	{
		g_autofree gchar *name = g_strdup_printf("%sDetails", pane->name);
		g_autofree gchar *title = g_strdup_printf("%sTitle", pane->name);

		lf_ui_win_set_text(w, name, details);
		lf_ui_win_set_text(w, title, pane->title);
	}
	/* G7: the icon of the achievement selected */
	if (pane->kind == LF_UI_WINDOW_KIND_ACHIEVEMENTS) {
		g_autoptr(LfSession) icon_session = lf_ui_windows_get_session(w);
		LfAchievements *icon_from;
		LrgAchievement *selected;

		icon_from = icon_session != NULL ? lf_achievements_get_for_session(icon_session) : NULL;
		selected = icon_from != NULL && pane->selected != NULL ? lf_achievements_get(icon_from, pane->selected)
		                                                       : NULL;
		show_icon(w->ui, pane->name, selected,
		          selected != NULL && lrg_achievement_is_hidden(selected) && !lrg_achievement_is_unlocked(selected));
	}
	{
		g_autofree gchar *name = g_strdup_printf("%sFilter", pane->name);
		LfUiFrame *button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);

		if (button != NULL && pane->kind == LF_UI_WINDOW_KIND_REPUTATION) {
			lf_ui_button_set_text(LF_UI_BUTTON(button), reputation_filter_label(pane->filter));
		} else if (button != NULL && pane->kind == LF_UI_WINDOW_KIND_ACHIEVEMENTS) {
			g_autoptr(LfSession) session = lf_ui_windows_get_session(w);
			LfAchievements *achievements = session != NULL ? lf_achievements_get_for_session(session) : NULL;
			g_autofree gchar *category = achievement_category(achievements, pane->filter);
			const gchar *label = category != NULL ? lf_achievements_get_category_name(achievements, category) : NULL;

			lf_ui_button_set_text(LF_UI_BUTTON(button), label != NULL ? label : LF_N("All"));
		}
	}
}

static void
update_pane(
	LfUiWindows *w,
	Pane        *pane
){
	reload(w, pane);
	refresh(w, pane);
}

/* --- actions --- */

static void
char_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	CharState *state;
	Pane *pane;
	gint act;

	(void)args;
	state = char_state(w->ui);
	if (state == NULL || id < 0 || id / 1000 >= PANES)
		return;
	pane = &state->panes[id / 1000];
	act = id % 1000;
	if (act >= ACT_ROW && act < ACT_ROW + LF_UI_CHARACTER_WINDOW_ROWS) {
		guint index = pane->first + (guint)(act - ACT_ROW);

		if (index < pane->rows->len && !g_array_index(pane->rows, Row, index).header) {
			g_free(pane->selected);
			pane->selected = g_strdup(g_array_index(pane->rows, Row, index).key);
		}
	} else {
		switch (act) {
		case ACT_UP:
			if (pane->first > 0)
				pane->first--;
			break;
		case ACT_DOWN:
			if (pane->first + 1 < pane->rows->len)
				pane->first++;
			break;
		case ACT_FILTER:
			if (pane->kind == LF_UI_WINDOW_KIND_REPUTATION) {
				pane->filter = (pane->filter + 1) % 3;
			} else if (pane->kind == LF_UI_WINDOW_KIND_ACHIEVEMENTS) {
				g_autoptr(LfSession) session = lf_ui_windows_get_session(w);
				LfAchievements *achievements = session != NULL ? lf_achievements_get_for_session(session) : NULL;
				g_auto(GStrv) categories = achievements != NULL ? lf_achievements_get_categories(achievements) : NULL;
				gint n = categories != NULL ? (gint)g_strv_length(categories) : 0;

				pane->filter = (pane->filter + 1) % (n + 1);
			}
			pane->first = 0;
			break;
		case ACT_CLOSE:
		default:
			lf_ui_windows_close(w->ui, pane->kind);
			return;
		}
	}
	update_pane(w, pane);
}

/* the models changed: open panes follow */
static void
on_model_changed(
	GObject  *model,
	gpointer  user_data
){
	LfUiManager *ui;
	LfUiWindows *w;
	CharState *state;
	guint i;

	(void)model;
	ui = LF_UI_MANAGER(user_data);
	w = lf_ui_windows_state_peek(ui);
	state = char_state(ui);
	if (w == NULL || state == NULL)
		return;
	for (i = 0; i < PANES; i++)
		if (lf_ui_windows_is_open(ui, pane_kinds[i]))
			update_pane(w, &state->panes[i]);
}

/* follows the session's tracker and achievements (once they exist) */
static void
follow_models(
	LfUiManager *ui,
	CharState   *state,
	LfSession   *session
){
	LfSkillTracker *tracker;
	LfAchievements *achievements;

	if (session == NULL)
		return;
	tracker = lf_skill_tracker_get_for_session(session);
	if (tracker != NULL && state->tracker_id == 0) {
		g_weak_ref_set(&state->tracker, tracker);
		state->tracker_id = g_signal_connect(tracker, "changed", G_CALLBACK(on_model_changed), ui);
	}
	achievements = lf_achievements_get_for_session(session);
	if (achievements != NULL && state->achievements_id == 0) {
		g_weak_ref_set(&state->achievements, achievements);
		state->achievements_id = g_signal_connect(achievements, "changed", G_CALLBACK(on_model_changed), ui);
	}
}

static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	CharState *state;
	guint i;

	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = char_state(w->ui);
	if (state != NULL) {
		session = lf_ui_windows_get_session(w);
		follow_models(w->ui, state, session);
		for (i = 0; i < PANES; i++)
			if (g_strcmp0(lf_ui_frame_get_name(frame), pane_names[i]) == 0)
				update_pane(w, &state->panes[i]);
	}
	lf_ui_windows_state_unref(w);
}

/* --- building a window --- */

static LfUiFrame *
fill(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gfloat        r,
	gfloat        g,
	gfloat        b,
	gfloat        a,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static LfUiFrame *
button(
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
	lf_ui_win_place(frame, x, y, width, 10.0f);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), text);
	lf_ui_win_on_click(frame, w, char_action, id);
	return frame;
}

static void
build_window(
	LfUiWindows  *w,
	gint          index,
	GError      **error
){
	const gchar *name;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	gchar *part;
	guint i;

	name = pane_names[index];
	panel = NULL;
	root = lf_ui_win_make_root(w, name, 0.5f, &panel, error);
	if (root == NULL)
		return;

	/* a dark panel with a gold rim, as the quest log */
#define PART(suffix) (g_free(part), part = g_strdup_printf("%s%s", name, suffix))
	part = NULL;
	fill(w, panel, PART(LF_N("Rim")), 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H, 0.55f, 0.42f, 0.18f, 1.0f, error);
	fill(w, panel, PART(LF_N("Back")), 1.0f, 1.0f, LF_UI_WIN_NATIVE_W - 2.0f, LF_UI_WIN_NATIVE_H - 2.0f,
	     0.13f, 0.10f, 0.07f, 0.97f, error);
	fill(w, panel, PART("ListBack"), LIST_X - 2.0f, LIST_Y - 1.0f, LIST_W + 4.0f,
	     ROW_H * (gfloat)LF_UI_CHARACTER_WINDOW_ROWS + 2.0f, 0.08f, 0.06f, 0.04f, 1.0f, error);
	fill(w, panel, PART("DetailsBack"), DETAILS_X - 2.0f, DETAILS_Y - 1.0f, DETAILS_W + 4.0f, DETAILS_H + 2.0f,
	     0.18f, 0.15f, 0.10f, 1.0f, error);
	child = lf_ui_win_make(w, "FontString", PART("Title"), panel, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 4.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
	}

	/* --- the list: a bar, a selection band, the text and the value --- */
	for (i = 0; i < LF_UI_CHARACTER_WINDOW_ROWS && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *row_name = g_strdup_printf("%sRow%u", name, i);
		g_autofree gchar *bar_name = g_strdup_printf("%sRow%uBar", name, i);
		g_autofree gchar *back_name = g_strdup_printf("%sRow%uBack", name, i);
		g_autofree gchar *text_name = g_strdup_printf("%sRow%uText", name, i);
		g_autofree gchar *value_name = g_strdup_printf("%sRow%uValue", name, i);
		LfUiFrame *row;

		row = lf_ui_win_make(w, "Button", row_name, panel, error);
		if (row == NULL)
			break;
		lf_ui_win_place(row, LIST_X, LIST_Y + ROW_H * (gfloat)i, LIST_W, ROW_H);
		lf_ui_win_on_click(row, w, char_action, index * 1000 + ACT_ROW + (gint)i);
		child = fill(w, row, bar_name, 0.0f, 1.0f, LIST_W, ROW_H - 2.0f, 0.3f, 0.3f, 0.3f, 0.85f, error);
		if (child != NULL)
			lf_ui_frame_hide(child);
		child = fill(w, row, back_name, 0.0f, 0.0f, LIST_W, ROW_H, 0.6f, 0.5f, 0.25f, 0.35f, error);
		if (child != NULL) {
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 2);
			lf_ui_frame_hide(child);
		}
		child = lf_ui_win_make(w, "FontString", text_name, row, error);
		if (child != NULL) {
			lf_ui_win_place(child, 2.0f, 1.0f, LIST_W - VALUE_W - 4.0f, ROW_H - 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 3);
		}
		child = lf_ui_win_make(w, "FontString", value_name, row, error);
		if (child != NULL) {
			lf_ui_win_place(child, LIST_W - VALUE_W - 2.0f, 1.0f, VALUE_W, ROW_H - 1.0f);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_RIGHT);
			lf_ui_frame_set_level(child, lf_ui_frame_get_level(row) + 3);
		}
	}
	button(w, panel, PART(LF_N("Up")), LF_N("Up"), LIST_X, 168.0f, 73.0f, index * 1000 + ACT_UP, error);
	button(w, panel, PART(LF_N("Down")), LF_N("Down"), LIST_X + 77.0f, 168.0f, 73.0f, index * 1000 + ACT_DOWN, error);

	/* --- the details, the filter, Close --- */
	child = lf_ui_win_make(w, "FontString", PART("Details"), panel, error);
	if (child != NULL) {
		lf_ui_win_place(child, DETAILS_X, DETAILS_Y, DETAILS_W, DETAILS_H);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_LEFT);
	}
	/* G7: the selected achievement's icon in the corner of the details */
	if (pane_kinds[index] == LF_UI_WINDOW_KIND_ACHIEVEMENTS)
		build_icon(w, panel, name, DETAILS_X + DETAILS_W - ICON_SIZE - 2.0f, DETAILS_Y, error);
	if (pane_kinds[index] != LF_UI_WINDOW_KIND_SKILLS) {
		child = lf_ui_win_make(w, "FontString", PART("FilterCaption"), panel, error);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, DETAILS_X, 182.0f);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.65f, 0.6f, 0.5f, 1.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Show"));
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
		button(w, panel, PART("Filter"), "", DETAILS_X + 22.0f, 181.0f, 90.0f, index * 1000 + ACT_FILTER, error);
	} else {
		child = lf_ui_win_make(w, "FontString", PART("Legend"), panel, error);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, LIST_X, 182.0f);
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.65f, 0.6f, 0.5f, 1.0f);
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Bars: uses towards the next point"));
			lf_ui_frame_set_mouse_enabled(child, FALSE);
		}
	}
	button(w, panel, PART(LF_N("Close")), LF_N("Close"), 284.0f, 181.0f, 30.0f, index * 1000 + ACT_CLOSE, error);
	g_free(part);
#undef PART
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
}

/* --- the toast --- */

static void
toast_update(LfUiManager *ui)
{
	g_autoptr(LfSession) session = NULL;
	LfAchievements *achievements;
	LrgAchievementToasts *toasts;
	LrgAchievementToast *toast;
	LfUiFrame *root;
	CharState *state;
	gboolean shown;

	state = char_state(ui);
	/* the box inside the always shown root (hidden frames get no OnUpdate) */
	root = lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME "Box");
	if (state == NULL || root == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	achievements = session != NULL ? lf_achievements_get_for_session(session) : NULL;
	toasts = achievements != NULL ? lf_achievements_get_toasts(achievements) : NULL;
	toast = toasts != NULL ? lrg_achievement_toasts_get_toast(toasts, 0) : NULL;
	shown = toast != NULL && lf_config_get_hud_piece(lf_ui_manager_get_config(ui), "ui-achievement-toasts");
	if (!shown) {
		g_clear_pointer(&state->toast_text, g_free);
		if (lf_ui_frame_is_shown(root))
			lf_ui_frame_hide(root);
		return;
	}
	{
		g_autofree gchar *points = g_strdup_printf("%u points", lrg_achievement_toast_get_points(toast));
		LfUiFrame *frame;

		g_free(state->toast_text);
		state->toast_text = g_strdup_printf("Achievement earned\n%s\n%s", lrg_achievement_toast_get_name(toast),
		                                    points);
		frame = lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME "Name");
		if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), lrg_achievement_toast_get_name(toast));
		frame = lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME "Points");
		if (frame != NULL && LF_IS_UI_FONT_STRING(frame))
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), points);
	}
	{
		LfAchievements *shown_from;

		shown_from = lf_achievements_get_for_session(session);
		show_icon(ui, LF_UI_ACHIEVEMENT_TOAST_NAME, shown_from != NULL ?
		          lf_achievements_get(shown_from, lrg_achievement_toast_get_id(toast)) : NULL, FALSE);
	}
	/* it slides down into place (inside the box, which the HUD layout places:
	 * G7) and fades at both ends */
	{
		LfUiFrame *slide;

		slide = lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME "Slide");
		if (slide != NULL) {
			lf_ui_frame_clear_all_points(slide);
			lf_ui_frame_set_point(slide, LF_UI_POINT_TOP_LEFT, root, LF_UI_POINT_TOP_LEFT, 0.0f,
			                      -12.0f * (gfloat)(1.0 - lrg_achievement_toasts_get_slide(toasts, 0)));
		}
	}
	lf_ui_frame_set_alpha(root, (gfloat)lrg_achievement_toasts_get_alpha(toasts, 0));
	if (!lf_ui_frame_is_shown(root))
		lf_ui_frame_show(root);
}

static void
on_toast_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	toast_update(LF_UI_MANAGER(user_data));
}

static void
build_toast(
	LfUiWindows  *w,
	GError      **error
){
	LfUiFrame *holder;
	LfUiFrame *root;
	LfUiFrame *slide;
	LfUiFrame *child;

	holder = lf_ui_win_make(w, "Frame", LF_UI_ACHIEVEMENT_TOAST_NAME, NULL, error);
	if (holder == NULL)
		return;
	lf_ui_frame_set_all_points(holder, NULL);
	lf_ui_frame_set_strata(holder, LF_UI_STRATA_HIGH);
	lf_ui_frame_set_mouse_enabled(holder, FALSE);
	root = lf_ui_win_make(w, "Frame", LF_UI_ACHIEVEMENT_TOAST_NAME "Box", holder, error);
	if (root == NULL)
		return;
	lf_ui_frame_set_mouse_enabled(root, FALSE);
	lf_ui_frame_set_size(root, TOAST_W, TOAST_H);
	/* the HUD layout places the box (piece "achievement-toast", default top centre) */
	lf_ui_frame_set_point(root, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, TOAST_Y);
	lf_ui_frame_hide(root);
	/* what slides: the box's content, so the layout's position stays put */
	slide = lf_ui_win_make(w, "Frame", LF_UI_ACHIEVEMENT_TOAST_NAME "Slide", root, error);
	if (slide == NULL)
		return;
	lf_ui_frame_set_mouse_enabled(slide, FALSE);
	lf_ui_frame_set_size(slide, TOAST_W, TOAST_H);
	lf_ui_frame_set_point(slide, LF_UI_POINT_TOP_LEFT, root, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
	child = fill(w, slide, LF_UI_ACHIEVEMENT_TOAST_NAME LF_N("Rim"), 0.0f, 0.0f, TOAST_W, TOAST_H,
	             0.75f, 0.58f, 0.2f, 0.95f, error);
	child = fill(w, slide, LF_UI_ACHIEVEMENT_TOAST_NAME LF_N("Back"), 1.0f, 1.0f, TOAST_W - 2.0f, TOAST_H - 2.0f,
	             0.08f, 0.06f, 0.04f, 0.92f, error);
	(void)child;
	/* G7: the achievement's icon at the left */
	build_icon(w, slide, LF_UI_ACHIEVEMENT_TOAST_NAME, 4.0f, 6.0f, error);
	child = lf_ui_win_make(w, "FontString", LF_UI_ACHIEVEMENT_TOAST_NAME "Title", slide, error);
	if (child != NULL) {
		lf_ui_win_place(child, 0.0f, 2.0f, TOAST_W, 9.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.95f, 0.78f, 0.25f, 1.0f);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(child), LF_N("Achievement earned"));
		lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 3);
	}
	child = lf_ui_win_make(w, "FontString", LF_UI_ACHIEVEMENT_TOAST_NAME "Name", slide, error);
	if (child != NULL) {
		lf_ui_win_place(child, 0.0f, 11.0f, TOAST_W, 9.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 3);
	}
	child = lf_ui_win_make(w, "FontString", LF_UI_ACHIEVEMENT_TOAST_NAME "Points", slide, error);
	if (child != NULL) {
		lf_ui_win_place(child, 0.0f, 20.0f, TOAST_W, 9.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(child), 0.75f, 0.72f, 0.65f, 1.0f);
		lf_ui_frame_set_level(child, lf_ui_frame_get_level(root) + 3);
	}
	if (error == NULL || *error == NULL)
		lf_ui_frame_set_script(holder, LF_UI_SCRIPT_ON_UPDATE, on_toast_update, w->ui, NULL);
}

/* --- install --- */

gboolean
lf_ui_character_windows_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	CharState *state;
	LfUiWindows *w;
	gint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (char_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the character windows are installed already");
		return FALSE;
	}
	for (i = 0; i < PANES; i++) {
		if (lf_ui_manager_get_frame(ui, pane_names[i]) != NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", pane_names[i]);
			return FALSE;
		}
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(CharState, 1);
	g_weak_ref_init(&state->tracker, NULL);
	g_weak_ref_init(&state->achievements, NULL);
	g_weak_ref_init(&state->session, session);
	for (i = 0; i < PANES; i++) {
		state->panes[i].kind = pane_kinds[i];
		state->panes[i].name = pane_names[i];
		state->panes[i].rows = g_array_new(FALSE, FALSE, sizeof(Row));
		g_array_set_clear_func(state->panes[i].rows, row_clear);
	}
	g_object_set_data_full(G_OBJECT(ui), CHAR_STATE_KEY, state, char_state_free);

	for (i = 0; i < PANES && local == NULL; i++)
		build_window(w, i, &local);
	if (local == NULL)
		build_toast(w, &local);
	if (local != NULL) {
		LfUiFrame *partial;

		for (i = 0; i < PANES; i++) {
			partial = lf_ui_manager_get_frame(ui, pane_names[i]);
			if (partial != NULL)
				lf_ui_manager_destroy_frame(ui, partial);
		}
		partial = lf_ui_manager_get_frame(ui, LF_UI_ACHIEVEMENT_TOAST_NAME);
		if (partial != NULL)
			lf_ui_manager_destroy_frame(ui, partial);
		g_object_set_data(G_OBJECT(ui), CHAR_STATE_KEY, NULL);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "character windows: ");
		return FALSE;
	}
	follow_models(ui, state, session);
	return TRUE;
}

gboolean
lf_ui_character_windows_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	LfUiWindowKind kind;
	gint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (char_state(ui) == NULL)
		return FALSE;
	if (strcmp(action, "skills") == 0)
		kind = LF_UI_WINDOW_KIND_SKILLS;
	else if (strcmp(action, "reputation") == 0)
		kind = LF_UI_WINDOW_KIND_REPUTATION;
	else if (strcmp(action, "achievements") == 0)
		kind = LF_UI_WINDOW_KIND_ACHIEVEMENTS;
	else
		return FALSE;
	if (lf_ui_windows_is_open(ui, kind))
		return lf_ui_windows_close(ui, kind);
	/* one character window at a time: the key of another switches */
	for (i = 0; i < PANES; i++)
		if (pane_kinds[i] != kind && lf_ui_windows_is_open(ui, pane_kinds[i]))
			lf_ui_windows_close(ui, pane_kinds[i]);
	return lf_ui_windows_open(ui, kind);
}

/* --- script and test entry points --- */

gboolean
lf_ui_character_window_refresh(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	LfUiWindows *w;
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	pane = pane_for(ui, kind);
	if (w == NULL || pane == NULL)
		return FALSE;
	update_pane(w, pane);
	return TRUE;
}

guint
lf_ui_character_window_get_row_count(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	pane = pane_for(ui, kind);
	return pane != NULL ? pane->rows->len : 0;
}

const gchar *
lf_ui_character_window_get_row_text(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	guint           index
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	pane = pane_for(ui, kind);
	if (pane == NULL || index >= pane->rows->len)
		return NULL;
	return g_array_index(pane->rows, Row, index).joined;
}

gboolean
lf_ui_character_window_select(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *key
){
	LfUiWindows *w;
	Pane *pane;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	pane = pane_for(ui, kind);
	if (w == NULL || pane == NULL)
		return FALSE;
	reload(w, pane);
	for (i = 0; i < pane->rows->len; i++) {
		const Row *row = &g_array_index(pane->rows, Row, i);

		if (!row->header && g_strcmp0(row->key, key) == 0) {
			g_free(pane->selected);
			pane->selected = g_strdup(key);
			/* keep the row in view */
			if (i < pane->first || i >= pane->first + LF_UI_CHARACTER_WINDOW_ROWS)
				pane->first = i;
			update_pane(w, pane);
			return TRUE;
		}
	}
	return FALSE;
}

const gchar *
lf_ui_character_window_get_selected(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	pane = pane_for(ui, kind);
	return pane != NULL ? pane->selected : NULL;
}

const gchar *
lf_ui_character_window_get_details(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	pane = pane_for(ui, kind);
	return pane != NULL ? pane->details : NULL;
}

const gchar *
lf_ui_character_window_get_title(
	LfUiManager    *ui,
	LfUiWindowKind  kind
){
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	pane = pane_for(ui, kind);
	return pane != NULL ? pane->title : NULL;
}

gboolean
lf_ui_character_window_click(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	const gchar    *name
){
	g_autofree gchar *full = NULL;
	LfUiFrame *frame;
	gint index;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);

	index = pane_index(kind);
	if (index < 0)
		return FALSE;
	full = g_strdup_printf("%s%s", pane_names[index], name);
	frame = lf_ui_manager_get_frame(ui, full);
	if (frame == NULL || !LF_IS_UI_BUTTON(frame))
		return FALSE;
	lf_ui_button_click(LF_UI_BUTTON(frame), 0);
	return TRUE;
}

gboolean
lf_ui_character_window_set_filter(
	LfUiManager    *ui,
	LfUiWindowKind  kind,
	gint            filter
){
	LfUiWindows *w;
	Pane *pane;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	w = lf_ui_windows_state_peek(ui);
	pane = pane_for(ui, kind);
	if (w == NULL || pane == NULL || kind == LF_UI_WINDOW_KIND_SKILLS || filter < 0)
		return FALSE;
	if (kind == LF_UI_WINDOW_KIND_REPUTATION && filter > (gint)LF_REPUTATION_FILTER_ALL)
		return FALSE;
	pane->filter = filter;
	pane->first = 0;
	update_pane(w, pane);
	return TRUE;
}

const gchar *
lf_ui_achievement_toast_get_text(LfUiManager *ui)
{
	CharState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = char_state(ui);
	if (state == NULL)
		return NULL;
	toast_update(ui);
	return state->toast_text;
}
