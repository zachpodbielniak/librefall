/*
 * lf-ui-character-sheet.c - the classic character sheet
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Unity's DaggerfallCharacterSheetWindow (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity) over the user's
 * INFO00I0.IMG: its label positions, attribute rectangles and button
 * rectangles.  The labels show name, race, class, level, gold, fatigue,
 * health and encumbrance; the attribute column the live values; the
 * skill buttons (primary, major, minor, miscellaneous), the level,
 * health, affiliations and history buttons open an info box.
 *
 * Level-up mode (DFU UpdatePlayerValues with ReadyToLevelUp and its
 * StatsRollout): while lf_progression_get_bonus_points() is above 0 the
 * attribute column shows working values; a left click on an attribute
 * adds a point, a right click takes one back; the exit button spends
 * the points through lf_progression_spend_bonus_points() once all are
 * distributed (or every attribute is at the maximum).  Closing the
 * sheet another way keeps the points pending for the next opening.
 * The window opens itself when the progression reports a level up.
 *
 * The view state lives in w->sheet_state (SheetState).  See
 * docs/ui/windows.org and docs/entity/progression.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

#include <string.h>

#define SHEET_ART       "classic:INFO00I0.IMG"
#define SHEET_INFO_W    (220.0f)
#define SHEET_INFO_H    (150.0f)

/* the parts a click acts on; attribute buttons are SHEET_ATTRIBUTE + n */
enum {
	SHEET_EXIT,
	SHEET_INVENTORY,
	SHEET_SPELLBOOK,
	SHEET_LOGBOOK,
	SHEET_HISTORY,
	SHEET_NAME,
	SHEET_LEVEL,
	SHEET_GOLD,
	SHEET_HEALTH,
	SHEET_AFFILIATIONS,
	SHEET_PRIMARY,
	SHEET_MAJOR,
	SHEET_MINOR,
	SHEET_MISC,
	SHEET_INFO_CLOSE,
	SHEET_SKILLS,          /* M8 (U8.5): the character windows */
	SHEET_REPUTATION,
	SHEET_ACHIEVEMENTS,
	SHEET_ATTRIBUTE = 100
};

/* the window's view state (w->sheet_state) */
typedef struct {
	gint            deltas[LF_ATTRIBUTE_COUNT];  /* level-up working points */
	gchar          *info;                        /* the info box text, NULL closed */
	GWeakRef        progression;                 /* for the level-up connection */
	gulong          level_up_id;
} SheetState;

static void
sheet_state_free(gpointer data)
{
	SheetState *state;
	LfProgression *progression;

	state = (SheetState *)data;
	progression = (LfProgression *)g_weak_ref_get(&state->progression);
	if (progression != NULL) {
		if (state->level_up_id != 0)
			g_signal_handler_disconnect(progression, state->level_up_id);
		g_object_unref(progression);
	}
	g_weak_ref_clear(&state->progression);
	g_free(state->info);
	g_free(state);
}

static SheetState *
sheet_state(LfUiWindows *w)
{
	return (SheetState *)w->sheet_state;
}

/* "dark-elf" -> "Dark Elf"; Hand-to-Hand keeps its hyphens */
static gchar *
display_nick(
	GType enum_type,
	gint  value
){
	const gchar *nick;
	gchar *text;
	gboolean start;
	gchar *p;

	nick = lf_enum_to_nick(enum_type, value);
	if (nick == NULL)
		return g_strdup("");
	if (strcmp(nick, "hand-to-hand") == 0)
		return g_strdup(LF_TR("Hand-to-Hand"));
	text = g_strdup(nick);
	start = TRUE;
	for (p = text; *p != '\0'; p++) {
		if (*p == '-') {
			*p = ' ';
			start = TRUE;
		} else if (start) {
			*p = g_ascii_toupper(*p);
			start = FALSE;
		}
	}
	return text;
}

/* the progression's pending points, 0 without a session */
static gint
pending_points(LfSession *session)
{
	LfProgression *progression;

	if (session == NULL)
		return 0;
	progression = lf_session_get_progression(session);
	return progression != NULL ? lf_progression_get_bonus_points(progression) : 0;
}

/* the points the working values still have to place */
static gint
points_left(
	SheetState *state,
	LfSession  *session
){
	gint sum;
	gint i;

	sum = 0;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		sum += state->deltas[i];
	return pending_points(session) - sum;
}

/* whether every working attribute is at the maximum (StatsRollout.IsAllMax) */
static gboolean
working_all_max(
	SheetState *state,
	LfEntity   *entity
){
	gint i;

	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		if (lf_entity_get_permanent_attribute(entity, (LfAttribute)i) + state->deltas[i] <
		    LF_FORMULAS_MAX_STAT_VALUE)
			return FALSE;
	return TRUE;
}

/*
 * refresh:
 * Every label from the session's player; the attribute column shows
 * working values in level-up mode.
 */
static void
refresh(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	SheetState *state;
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;
	gboolean leveling;
	guint width;
	guint height;
	LfUiFrame *art;
	gint i;

	state = sheet_state(w);
	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_session_get_player(session) : NULL;

	/* the art takes its own size when the skin knows it */
	art = lf_ui_win_get(w, "CharacterSheetArt", LF_TYPE_UI_TEXTURE);
	if (art != NULL && lf_ui_win_image_size(w, SHEET_ART, &width, &height) && width > 0 &&
	    height > 0) {
		lf_ui_frame_clear_all_points(art);
		lf_ui_win_place(art, 0.0f, 0.0f, (gfloat)width, (gfloat)height);
	}

	/* the portrait follows the race, face and what is worn */
	lf_ui_win_doll_refresh(w, "CharacterSheetDoll", session, player,
	                       player != NULL ? lf_entity_get_equipment(LF_ENTITY(player)) : NULL,
	                       NULL, NULL);

	leveling = pending_points(session) > 0;
	if (player == NULL) {
		lf_ui_win_set_text(w, "CharacterSheetName", NULL);
		lf_ui_win_set_shown(w, "CharacterSheetBonus", FALSE);
		lf_ui_win_set_shown(w, "CharacterSheetInfo", state->info != NULL);
		lf_ui_win_set_text(w, "CharacterSheetInfoText", state->info);
		return;
	}
	entity = LF_ENTITY(player);
	career = lf_entity_get_career(entity);

	/* --- the labels (UpdatePlayerValues) --- */
	{
		g_autofree gchar *race = NULL;
		g_autofree gchar *level = NULL;
		g_autofree gchar *gold = NULL;
		g_autofree gchar *fatigue = NULL;
		g_autofree gchar *health = NULL;
		g_autofree gchar *encumbrance = NULL;
		gint max_fatigue;

		race = display_nick(LF_TYPE_RACE, (gint)lf_player_get_race(player));
		/* M7 (special lane request 8): the compound race of a curse */
		if (lf_entity_get_effects(entity) != NULL &&
		    lf_curses_get_race_name(lf_entity_get_effects(entity)) != NULL) {
			g_free(race);
			race = g_strdup(lf_curses_get_race_name(lf_entity_get_effects(entity)));
		}
		level = g_strdup_printf("%d", lf_entity_get_level(entity));
		gold = g_strdup_printf("%d", lf_entity_get_gold(entity));
		/* level-up mode shows the maximum the working attributes give */
		max_fatigue = lf_entity_get_max_fatigue(entity) / LF_FORMULAS_FATIGUE_MULTIPLIER;
		if (leveling)
			max_fatigue = lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH) +
			              state->deltas[LF_ATTRIBUTE_STRENGTH] +
			              lf_entity_get_attribute(entity, LF_ATTRIBUTE_ENDURANCE) +
			              state->deltas[LF_ATTRIBUTE_ENDURANCE];
		fatigue = g_strdup_printf("%d/%d",
		                          lf_entity_get_fatigue(entity) / LF_FORMULAS_FATIGUE_MULTIPLIER,
		                          max_fatigue);
		health = g_strdup_printf("%d/%d", lf_entity_get_health(entity),
		                         lf_entity_get_max_health(entity));
		encumbrance = g_strdup_printf("%d/%d", (gint)lf_player_get_encumbrance(player),
		                              lf_formulas_max_encumbrance(
		                                  lf_entity_get_attribute(entity, LF_ATTRIBUTE_STRENGTH) +
		                                  (leveling ? state->deltas[LF_ATTRIBUTE_STRENGTH] : 0)));
		lf_ui_win_set_text(w, "CharacterSheetName", lf_entity_get_name(entity));
		lf_ui_win_set_text(w, "CharacterSheetRace", race);
		{
			g_autofree gchar *class_line = NULL;
			const gchar *title;
			LfMastery *mastery;

			/* G9: the softcap title of the best skill, beside the class */
			mastery = session != NULL ? lf_mastery_get_for_session(session) : NULL;
			title = mastery != NULL ? lf_mastery_get_best_title(mastery, NULL) : NULL;
			class_line = title != NULL
			             ? g_strdup_printf("%s (%s)", career != NULL && career->name != NULL ? career->name : "", title)
			             : g_strdup(career != NULL && career->name != NULL ? career->name : "");
			lf_ui_win_set_text(w, "CharacterSheetClass", class_line);
		}
		lf_ui_win_set_text(w, "CharacterSheetLevel", level);
		lf_ui_win_set_text(w, "CharacterSheetGold", gold);
		lf_ui_win_set_text(w, "CharacterSheetFatigue", fatigue);
		lf_ui_win_set_text(w, "CharacterSheetHealth", health);
		lf_ui_win_set_text(w, "CharacterSheetEncumbrance", encumbrance);
	}

	/* --- the attribute column --- */
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *value = NULL;

		name = g_strdup_printf("CharacterSheetAttribute%d", i);
		if (leveling)
			value = g_strdup_printf("%d", lf_entity_get_permanent_attribute(entity, (LfAttribute)i) +
			                              state->deltas[i]);
		else
			value = g_strdup_printf("%d", lf_entity_get_attribute(entity, (LfAttribute)i));
		lf_ui_win_set_text(w, name, value);
	}

	/* --- level-up mode: the pool --- */
	lf_ui_win_set_shown(w, "CharacterSheetBonus", leveling);
	if (leveling) {
		g_autofree gchar *bonus = NULL;

		bonus = g_strdup_printf(LF_TR("Bonus %d"), points_left(state, session));
		lf_ui_win_set_text(w, "CharacterSheetBonus", bonus);
	}

	lf_ui_win_set_shown(w, "CharacterSheetInfo", state->info != NULL);
	lf_ui_win_set_text(w, "CharacterSheetInfoText", state->info);
}

/* replaces the info box text (wrapped to the box) */
static void
show_info(
	LfUiWindows *w,
	const gchar *text
){
	SheetState *state;

	state = sheet_state(w);
	g_free(state->info);
	state->info = text != NULL ? lf_ui_win_wrap(w, text, SHEET_INFO_W - 8.0f) : NULL;
}

/* "Long Blade 45%" lines of @skills (LF_SKILL_NONE entries skipped) */
static void
append_skills(
	GString       *text,
	LfEntity      *entity,
	const LfSkill *skills,
	guint          count
){
	guint i;

	for (i = 0; i < count; i++) {
		g_autofree gchar *name = NULL;

		if (skills[i] < 0 || skills[i] >= LF_SKILL_COUNT)
			continue;
		name = display_nick(LF_TYPE_SKILL, (gint)skills[i]);
		g_string_append_printf(text, "%s %d%%\n", name, lf_entity_get_skill(entity, skills[i]));
	}
}

/* whether @skill is one of the career's primary, major or minor skills */
static gboolean
career_has_skill(
	LfCareer *career,
	LfSkill   skill
){
	guint i;

	for (i = 0; i < 3; i++)
		if (career->primary_skills[i] == skill || career->major_skills[i] == skill)
			return TRUE;
	for (i = 0; i < 6; i++)
		if (career->minor_skills[i] == skill)
			return TRUE;
	return FALSE;
}

/* the text of one skill list button (DFU ShowSkillsDialog) */
static gchar *
skills_text(
	LfEntity *entity,
	gint      which
){
	LfCareer *career;
	GString *text;

	career = lf_entity_get_career(entity);
	if (career == NULL)
		return g_strdup(LF_TR("No class, no skills."));
	text = g_string_new(NULL);
	switch (which) {
	case SHEET_PRIMARY:
		g_string_append(text, "Primary skills\n");
		append_skills(text, entity, career->primary_skills, 3);
		break;
	case SHEET_MAJOR:
		g_string_append(text, "Major skills\n");
		append_skills(text, entity, career->major_skills, 3);
		break;
	case SHEET_MINOR:
		g_string_append(text, "Minor skills\n");
		append_skills(text, entity, career->minor_skills, 6);
		break;
	default:
		{
			LfSkill misc[LF_SKILL_COUNT];
			guint count;
			gint i;

			g_string_append(text, "Miscellaneous skills\n");
			count = 0;
			for (i = 0; i < LF_SKILL_COUNT; i++)
				if (!career_has_skill(career, (LfSkill)i))
					misc[count++] = (LfSkill)i;
			append_skills(text, entity, misc, count);
		}
		break;
	}
	return g_string_free(text, FALSE);
}

/* the level button: how far the level-up skill sum is towards the next level */
static gchar *
level_text(LfPlayer *player)
{
	gdouble current;
	gint percent;

	current = ((gdouble)(lf_player_get_level_up_skill_sum(player) -
	                     lf_player_get_starting_level_up_skill_sum(player)) + 28.0) / 15.0;
	percent = (gint)((current - (gdouble)(gint)current) * 100.0);
	return g_strdup_printf(LF_TR("Level %d\nYou are %d%% of the way to the next level."),
	                       lf_entity_get_level(LF_ENTITY(player)), CLAMP(percent, 0, 99));
}

/* the affiliations button: the reputation with each social group */
static gchar *
affiliations_text(LfPlayer *player)
{
	GString *text;
	gint i;

	text = g_string_new("Reputation\n");
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++) {
		g_autofree gchar *name = NULL;

		name = display_nick(LF_TYPE_SOCIAL_GROUP, i);
		g_string_append_printf(text, "%s %d\n", name,
		                       lf_player_get_reputation(player, (LfSocialGroup)i));
	}
	g_string_append(text, "Guilds and factions arrive with the towns.");
	return g_string_free(text, FALSE);
}

/* the history button: the creation record the player keeps */
static gchar *
history_text(LfPlayer *player)
{
	g_autofree gchar *race = NULL;
	g_autofree gchar *gender = NULL;
	g_autofree gchar *reflexes = NULL;
	GString *text;
	gint i;

	race = display_nick(LF_TYPE_RACE, (gint)lf_player_get_race(player));
	gender = display_nick(LF_TYPE_MOBILE_GENDER, (gint)lf_entity_get_gender(LF_ENTITY(player)));
	reflexes = display_nick(LF_TYPE_REFLEXES, (gint)lf_player_get_reflexes(player));
	text = g_string_new(NULL);
	g_string_append_printf(text, "%s, %s %s\nReflexes: %s\nFace: %d\n",
	                       lf_entity_get_name(LF_ENTITY(player)), gender, race, reflexes,
	                       lf_player_get_face_index(player) + 1);
	for (i = 0; i < LF_BIOGRAPHY_MODIFIER_COUNT; i++) {
		gint value;
		g_autofree gchar *name = NULL;

		value = lf_player_get_biography_modifier(player, (LfBiographyModifier)i);
		if (value == 0)
			continue;
		name = display_nick(LF_TYPE_BIOGRAPHY_MODIFIER, i);
		g_string_append_printf(text, "%s %+d\n", name, value);
	}
	return g_string_free(text, FALSE);
}

/* the health button: the three vitals */
static gchar *
health_text(LfPlayer *player)
{
	LfEntity *entity;

	entity = LF_ENTITY(player);
	return g_strdup_printf(LF_TR("Health %d/%d\nFatigue %d/%d\nMagicka %d/%d"),
	                       lf_entity_get_health(entity), lf_entity_get_max_health(entity),
	                       lf_entity_get_fatigue(entity) / LF_FORMULAS_FATIGUE_MULTIPLIER,
	                       lf_entity_get_max_fatigue(entity) / LF_FORMULAS_FATIGUE_MULTIPLIER,
	                       lf_entity_get_magicka(entity), lf_entity_get_max_magicka(entity));
}

/* an attribute click: info, or in level-up mode a point added or taken back */
static void
attribute_click(
	LfUiWindows *w,
	LfSession   *session,
	LfPlayer    *player,
	LfAttribute  attribute,
	LfHookEvent *args
){
	SheetState *state;
	LfEntity *entity;
	gint button;

	state = sheet_state(w);
	entity = LF_ENTITY(player);
	button = args != NULL ? (gint)lf_hook_event_get_int(args, "button", 0) : 0;
	if (pending_points(session) <= 0) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;

		name = display_nick(LF_TYPE_ATTRIBUTE, (gint)attribute);
		text = g_strdup_printf(LF_TR("%s %d (permanent %d)"), name,
		                       lf_entity_get_attribute(entity, attribute),
		                       lf_entity_get_permanent_attribute(entity, attribute));
		show_info(w, text);
		return;
	}
	if (button == 1) {
		if (state->deltas[attribute] > 0)
			state->deltas[attribute]--;
		return;
	}
	if (points_left(state, session) > 0 &&
	    lf_entity_get_permanent_attribute(entity, attribute) + state->deltas[attribute] <
	    LF_FORMULAS_MAX_STAT_VALUE)
		state->deltas[attribute]++;
}

/*
 * exit_sheet:
 * DFU CheckIfDoneLeveling: in level-up mode every point must be placed
 * (unless every attribute is at the maximum); the points are spent and
 * the window closes.
 */
static void
exit_sheet(
	LfUiWindows *w,
	LfSession   *session,
	LfPlayer    *player
){
	g_autoptr(GError) error = NULL;
	SheetState *state;

	state = sheet_state(w);
	if (session != NULL && player != NULL && pending_points(session) > 0) {
		if (points_left(state, session) > 0 && !working_all_max(state, LF_ENTITY(player))) {
			show_info(w, LF_TR("You must distribute all of your bonus points."));
			return;
		}
		if (!lf_progression_spend_bonus_points(lf_session_get_progression(session),
		                                       state->deltas, &error)) {
			show_info(w, error->message);
			return;
		}
		memset(state->deltas, 0, sizeof(state->deltas));
	}
	lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
}

static void
sheet_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *text = NULL;
	SheetState *state;
	LfPlayer *player;

	state = sheet_state(w);
	if (state == NULL)
		return;
	session = lf_ui_windows_get_session(w);
	player = session != NULL ? lf_session_get_player(session) : NULL;

	/* the info box is modal: a click anywhere on it closes it */
	if (state->info != NULL && id != SHEET_INFO_CLOSE)
		return;

	if (id >= SHEET_ATTRIBUTE && id < SHEET_ATTRIBUTE + LF_ATTRIBUTE_COUNT) {
		if (player != NULL)
			attribute_click(w, session, player, (LfAttribute)(id - SHEET_ATTRIBUTE), args);
		refresh(w);
		return;
	}

	switch (id) {
	case SHEET_EXIT:
		exit_sheet(w, session, player);
		if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET))
			refresh(w);
		return;
	case SHEET_INVENTORY:
		/* the sheet closes first, keeping pending points for later */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_INVENTORY);
		return;
	case SHEET_SPELLBOOK:
		/* DFU dfuiOpenSpellBookWindow: the spellbook over the world,
		 * the sheet closes first (pending points kept, as above) */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
		lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_SPELLBOOK);
		return;
	case SHEET_LOGBOOK: {
		g_autoptr(GError) error = NULL;

		/* DFU dfuiOpenQuestJournalWindow: the quest journal (L) */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
		if (!lf_ui_quest_journal_window_open(w->ui, &error))
			g_message("character sheet: the logbook: %s", error->message);
		return;
	}
	case SHEET_INFO_CLOSE:
		g_clear_pointer(&state->info, g_free);
		break;
	case SHEET_SKILLS:
	case SHEET_REPUTATION:
	case SHEET_ACHIEVEMENTS:
		/* the sheet closes first (pending points kept, as above) */
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
		lf_ui_windows_open(w->ui, id == SHEET_SKILLS ? LF_UI_WINDOW_KIND_SKILLS :
		                          id == SHEET_REPUTATION ? LF_UI_WINDOW_KIND_REPUTATION :
		                          LF_UI_WINDOW_KIND_ACHIEVEMENTS);
		return;
	default:
		if (player == NULL)
			break;
		if (id == SHEET_PRIMARY || id == SHEET_MAJOR || id == SHEET_MINOR || id == SHEET_MISC)
			text = skills_text(LF_ENTITY(player), id);
		else if (id == SHEET_LEVEL)
			text = level_text(player);
		else if (id == SHEET_AFFILIATIONS)
			text = affiliations_text(player);
		else if (id == SHEET_HISTORY || id == SHEET_NAME)
			text = history_text(player);
		else if (id == SHEET_HEALTH)
			text = health_text(player);
		else if (id == SHEET_GOLD)
			text = g_strdup_printf(LF_TR("You carry %d gold pieces."), lf_entity_get_gold(LF_ENTITY(player)));
		if (text != NULL)
			show_info(w, text);
		break;
	}
	refresh(w);
}

/* a label at a DFU text position */
static LfUiFrame *
label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	LfUiFrame *text;

	text = lf_ui_win_make(w, "FontString", name, parent, error);
	if (text != NULL)
		lf_ui_frame_set_point(text, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	return text;
}

/* an invisible button over the art */
static LfUiFrame *
button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	gint          id,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_win_on_click(frame, w, sheet_action, id);
	return frame;
}

/* OnShow: a fresh view (no working points, no info box) */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	SheetState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = sheet_state(w);
	if (state != NULL) {
		memset(state->deltas, 0, sizeof(state->deltas));
		g_clear_pointer(&state->info, g_free);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/*
 * on_level_up:
 * DaggerfallUI.PostMessage(dfuiOpenCharacterSheetWindow): the sheet
 * opens over (and instead of) whatever else is open, in level-up mode.
 */
static void
on_level_up(
	LfProgression *progression,
	gint           level,
	gint           bonus_points,
	gpointer       user_data
){
	LfUiWindows *w;

	(void)progression;
	(void)level;
	(void)bonus_points;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	if (w->installed && lf_ui_win_root_name(LF_UI_WINDOW_KIND_CHARACTER_SHEET) != NULL &&
	    !lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_DEATH)) {
		if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET)) {
			refresh(w);
		} else {
			while (w->stack->len > 0) {
				LfUiWindowKind top;

				top = g_array_index(w->stack, LfUiWindowKind, w->stack->len - 1);
				if (!lf_ui_windows_close(w->ui, top))
					g_array_remove_index(w->stack, w->stack->len - 1);
			}
			lf_ui_windows_open(w->ui, LF_UI_WINDOW_KIND_CHARACTER_SHEET);
		}
	}
	lf_ui_windows_state_unref(w);
}

/* the modal info box: click to close */
static void
build_info(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *box;
	LfUiFrame *child;

	box = button(w, panel, "CharacterSheetInfo", 0.0f, 0.0f, SHEET_INFO_W, SHEET_INFO_H,
	             SHEET_INFO_CLOSE, error);
	if (box == NULL)
		return;
	lf_ui_frame_clear_all_points(box);
	lf_ui_frame_set_point(box, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 20);
	lf_ui_frame_hide(box);
	child = lf_ui_win_make(w, "Texture", "CharacterSheetInfoBackground", box, error);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_color(LF_UI_TEXTURE(child), 0.0f, 0.0f, 0.0f, 0.85f);
	}
	child = lf_ui_win_make(w, "FontString", "CharacterSheetInfoText", box, error);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, 0.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
}

/*
 * lf_ui_character_sheet_create:
 * CharacterSheetWindow > CharacterSheetWindowPanel (320x200) >
 * CharacterSheetArt and the parts over it at DFU's native coordinates.
 */
LfUiFrame *
lf_ui_character_sheet_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	static const struct {
		const gchar *name;
		gfloat       x;
		gfloat       y;
	} labels[] = {
		{ "CharacterSheetName", 41.0f, 4.0f },
		{ "CharacterSheetRace", 41.0f, 14.0f },
		{ "CharacterSheetClass", 46.0f, 24.0f },
		{ "CharacterSheetLevel", 45.0f, 34.0f },
		{ "CharacterSheetGold", 39.0f, 44.0f },
		{ "CharacterSheetFatigue", 57.0f, 54.0f },
		{ "CharacterSheetHealth", 52.0f, 64.0f },
		{ "CharacterSheetEncumbrance", 90.0f, 74.0f }
	};
	static const struct {
		const gchar *name;
		gfloat       x;
		gfloat       y;
		gfloat       width;
		gfloat       height;
		gint         id;
	} buttons[] = {
		{ "CharacterSheetNameButton", 4.0f, 3.0f, 132.0f, 8.0f, SHEET_NAME },
		{ "CharacterSheetLevelButton", 4.0f, 33.0f, 132.0f, 8.0f, SHEET_LEVEL },
		{ "CharacterSheetGoldButton", 4.0f, 43.0f, 132.0f, 8.0f, SHEET_GOLD },
		{ "CharacterSheetHealthButton", 4.0f, 63.0f, 128.0f, 8.0f, SHEET_HEALTH },
		{ "CharacterSheetAffiliations", 3.0f, 84.0f, 130.0f, 8.0f, SHEET_AFFILIATIONS },
		{ "CharacterSheetPrimarySkills", 11.0f, 106.0f, 115.0f, 8.0f, SHEET_PRIMARY },
		{ "CharacterSheetMajorSkills", 11.0f, 116.0f, 115.0f, 8.0f, SHEET_MAJOR },
		{ "CharacterSheetMinorSkills", 11.0f, 126.0f, 115.0f, 8.0f, SHEET_MINOR },
		{ "CharacterSheetMiscSkills", 11.0f, 136.0f, 115.0f, 8.0f, SHEET_MISC },
		{ "CharacterSheetInventory", 3.0f, 151.0f, 65.0f, 12.0f, SHEET_INVENTORY },
		{ "CharacterSheetSpellbook", 69.0f, 151.0f, 65.0f, 12.0f, SHEET_SPELLBOOK },
		{ "CharacterSheetLogbook", 3.0f, 165.0f, 65.0f, 12.0f, SHEET_LOGBOOK },
		{ "CharacterSheetHistory", 69.0f, 165.0f, 65.0f, 12.0f, SHEET_HISTORY },
		{ "CharacterSheetExit", 50.0f, 179.0f, 39.0f, 19.0f, SHEET_EXIT }
	};
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *child;
	SheetState *state;
	LfProgression *progression;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_CHARACTER_SHEET_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already",
		            LF_UI_CHARACTER_SHEET_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_CHARACTER_SHEET_NAME, 0.5f, &panel, &local);

	/* --- the art and its labels --- */
	child = lf_ui_win_make(w, "Texture", "CharacterSheetArt", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_all_points(child, NULL);
		lf_ui_texture_set_source(LF_UI_TEXTURE(child), SHEET_ART);
	}
	for (i = 0; i < G_N_ELEMENTS(labels); i++)
		label(w, panel, labels[i].name, labels[i].x, labels[i].y, &local);

	/* --- the portrait: DFU's PaperDoll at 200,8 (no armour values) --- */
	child = lf_ui_win_make(w, "Frame", "CharacterSheetPaperDoll", panel, &local);
	if (child != NULL) {
		lf_ui_win_place(child, 200.0f, 8.0f, 110.0f, 184.0f);
		lf_ui_win_doll_build(w, "CharacterSheetDoll", child, &local);
	}

	/* --- attributes: value panels (141, 17 + 24 n) and click rectangles (141, 6 + 24 n) --- */
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *value = NULL;

		name = g_strdup_printf("CharacterSheetAttributeButton%u", i);
		button(w, panel, name, 141.0f, 6.0f + 24.0f * (gfloat)i, 28.0f, 20.0f,
		       SHEET_ATTRIBUTE + (gint)i, &local);
		value = g_strdup_printf("CharacterSheetAttribute%u", i);
		child = lf_ui_win_make(w, "FontString", value, panel, &local);
		if (child != NULL) {
			lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT,
			                      155.0f, 17.0f + 24.0f * (gfloat)i);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
		}
	}
	child = label(w, panel, "CharacterSheetBonus", 172.0f, 17.0f, &local);
	if (child != NULL)
		lf_ui_frame_hide(child);

	/* --- buttons --- */
	for (i = 0; i < G_N_ELEMENTS(buttons); i++)
		button(w, panel, buttons[i].name, buttons[i].x, buttons[i].y, buttons[i].width,
		       buttons[i].height, buttons[i].id, &local);
	/* --- M8 (U8.5): links to the skills, reputation and achievements
	 *     windows on the strip under the portrait --- */
	{
		static const struct {
			const gchar *name;
			const gchar *text;
			gfloat       x;
			gfloat       width;
			gint         id;
		} links[] = {
			{ "CharacterSheetSkillsLink", "Skills", 172.0f, 30.0f, SHEET_SKILLS },
			{ "CharacterSheetReputationLink", "Reputation", 204.0f, 50.0f, SHEET_REPUTATION },
			{ "CharacterSheetAchievementsLink", "Achievements", 256.0f, 60.0f, SHEET_ACHIEVEMENTS }
		};

		for (i = 0; i < G_N_ELEMENTS(links); i++) {
			child = button(w, panel, links[i].name, links[i].x, 191.0f, links[i].width, 9.0f, links[i].id,
			               &local);
			if (child != NULL)
				lf_ui_button_set_text(LF_UI_BUTTON(child), links[i].text);
		}
	}
	if (panel != NULL)
		build_info(w, panel, &local);

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_CHARACTER_SHEET_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the view state, the refresh on show and the level-up opening --- */
	state = g_new0(SheetState, 1);
	g_weak_ref_init(&state->progression, NULL);
	lf_ui_win_set_state(&w->sheet_state, &w->sheet_state_free, state, sheet_state_free);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	progression = lf_session_get_progression(session);
	if (progression != NULL) {
		g_weak_ref_set(&state->progression, progression);
		/* no reference on the windows state: the state's notify disconnects */
		state->level_up_id = g_signal_connect(progression, "level-up", G_CALLBACK(on_level_up), w);
	}
	refresh(w);
	return root;
}
