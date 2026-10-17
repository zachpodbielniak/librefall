/*
 * lf-chargen-windows.c - the classic character creation windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The CreateChar* windows of Daggerfall Unity (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop) as one LfUiFrame tree over the
 * user's classic art: ChargenWindow > ChargenWindowPanel (320x200) > one
 * pane per step ("ChargenWindowRace", "ChargenWindowBonusStats", ...)
 * plus the overlays every step shares (the message box, the yes/no box,
 * the list picker) and the custom class's special advantage and
 * reputation panes.  Button rectangles, label positions and art names
 * are DFU's.  The windows keep only view state (which stat is selected,
 * the text being typed, the custom class being edited); every rule is
 * an LfChargen call, so a refused choice comes back as the error's
 * message box.  Without a skin, or without the art in ARENA2, the
 * buttons carry text labels so the flow stays usable (and testable).
 * See docs/ui/chargen.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/chargen/lf-chargen-private.h"

#include <string.h>

/* where the windows' view state hangs on the manager */
#define CG_STATE_KEY "lf-chargen-windows"

/* the list picker shows this many rows */
#define CG_PICKER_ROWS (16)
#define CG_PICKER_ROW_H (9.0f)

/* the class questionnaire's visible question lines */
#define CG_QUESTION_ROWS (7)

/* what the list picker is picking */
typedef enum {
	CG_PICK_NONE,
	CG_PICK_CLASS,          /* the class list step */
	CG_PICK_SKILL,          /* a custom class skill slot */
	CG_PICK_ADVANTAGE,      /* the first special advantage picker */
	CG_PICK_OPTION          /* the advantage's option picker */
} CgPick;

/* what the yes/no box confirms */
typedef enum {
	CG_CONFIRM_NONE,
	CG_CONFIRM_RACE,
	CG_CONFIRM_CLASS,
	CG_CONFIRM_SUGGESTED    /* the questionnaire's class (EndQuestions) */
} CgConfirm;

/* click ids */
enum {
	ID_RACE_MAP = 1,
	ID_RACE_BUTTON0 = 10,          /* .. 17 */
	ID_CONFIRM_YES = 20,
	ID_CONFIRM_NO,
	ID_MESSAGE,
	ID_GENDER_MALE = 30,
	ID_GENDER_FEMALE,
	ID_METHOD_LIST = 40,
	ID_METHOD_GENERATE,
	ID_QUESTION_ANSWER0 = 50,      /* .. 52 */
	ID_QUESTION_UP = 55,
	ID_QUESTION_DOWN,
	ID_PICK_ROW0 = 60,             /* .. 75 */
	ID_PICK_UP = 80,
	ID_PICK_DOWN,
	ID_PICK_CANCEL,
	ID_CUSTOM_STAT0 = 100,         /* .. 107 */
	ID_CUSTOM_UP = 110,
	ID_CUSTOM_DOWN,
	ID_CUSTOM_SKILL0 = 120,        /* .. 131 */
	ID_CUSTOM_HP_UP = 140,
	ID_CUSTOM_HP_DOWN,
	ID_CUSTOM_HELP,
	ID_CUSTOM_ADVANTAGES,
	ID_CUSTOM_DISADVANTAGES,
	ID_CUSTOM_REPUTATION,
	ID_CUSTOM_EXIT,
	ID_CUSTOM_NAME,
	ID_ADV_ADD = 150,
	ID_ADV_EXIT,
	ID_ADV_ITEM0 = 160,            /* .. 166 */
	ID_REP_BAR0 = 180,             /* .. 184 (DFU column order) */
	ID_REP_EXIT = 186,
	ID_BIO_RANDOM = 190,
	ID_BIO_QUESTIONS,
	ID_BIO_ANSWER0 = 200,          /* .. 209 */
	ID_NAME_FIELD = 210,
	ID_NAME_RANDOM,
	ID_NAME_OK,
	ID_FACE_PREV = 220,
	ID_FACE_NEXT,
	ID_FACE_OK,
	ID_STATS_STAT0 = 230,          /* .. 237 */
	ID_STATS_UP = 240,
	ID_STATS_DOWN,
	ID_STATS_REROLL,
	ID_STATS_SAVE,
	ID_STATS_LOAD,
	ID_STATS_OK,
	ID_SKILLS_SKILL0 = 250,        /* .. 261 */
	ID_SKILLS_LEFT0 = 270,         /* .. 272 */
	ID_SKILLS_RIGHT0 = 275,        /* .. 277 */
	ID_SKILLS_OK = 279,
	ID_REFLEX_ROW0 = 280,          /* .. 284 */
	ID_REFLEX_OK = 285,
	ID_SUMMARY_OK = 290,
	ID_SUMMARY_RESTART,
	ID_SUMMARY_NAME,
	ID_SUMMARY_STAT0 = 300,        /* .. 307 */
	ID_SUMMARY_UP = 310,
	ID_SUMMARY_DOWN,
	ID_SUMMARY_SKILL0 = 320,       /* .. 331 */
	ID_SUMMARY_LEFT0 = 340,        /* .. 342 */
	ID_SUMMARY_RIGHT0 = 345,       /* .. 347 */
	ID_SUMMARY_REFLEX0 = 350,      /* .. 354 */
	ID_SUMMARY_FACE_PREV = 360,
	ID_SUMMARY_FACE_NEXT,
	/* M11 (U11.4): the path page */
	ID_SUMMARY_PATH = 370,
	ID_PATH_LEVELING,
	ID_PATH_SCHOOL,
	ID_PATH_OK
};

/* the view state of the windows of one manager */
typedef struct {
	LfUiManager  *ui;              /* borrowed: the state hangs on it */
	LfUiWindows  *w;               /* ref */
	LfChargen    *chargen;         /* ref */
	gulong        step_id;
	gulong        message_id;

	/* TAMRIEL2.IMG: the race of every pixel */
	GBytes       *race_map;
	guint         map_width;
	guint         map_height;

	/* overlays */
	gchar        *message;         /* the message box text, NULL when closed */
	CgConfirm     confirm;
	gchar        *confirm_text;
	LfRace        pending_race;
	gint          pending_class;
	CgPick        pick;
	GPtrArray    *pick_labels;     /* gchar* */
	GArray       *pick_values;     /* gint */
	guint         pick_scroll;
	gint          pick_slot;       /* the custom skill slot or advantage kind */
	gchar        *pick_title;

	/* class questionnaire */
	guint         question_scroll;

	/* custom class */
	LfCareer     *custom;          /* the class being edited (owned) */
	GString      *custom_name;
	gint          custom_stat;
	gint          custom_pool;
	GArray       *advantages;      /* LfChargenAdvantage, both sides */
	gboolean      adv_open;
	gboolean      adv_disadvantages;
	gboolean      rep_open;
	gint          reputation[LF_SOCIAL_GROUP_COUNT];

	/* name, face, rollouts */
	GString      *typed;
	gboolean      typing;          /* the summary's name field took keys */
	gint          face;
	LfReflexes    reflex;          /* the reflexes picked, not yet accepted */
	gint          stat;            /* the selected attribute */
	gint          skill[LF_CHARGEN_GROUP_COUNT];   /* selected slot per group */

	/* M11 (U11.4): the path page over the summary, its choices not yet set */
	gboolean          path_open;
	LfLevelingMode    path_leveling;
	LfSpecialisation  path_school;
} CgState;

/* the 18 step panes in LfChargenStep order (DONE has none) */
static const gchar * const step_art[] = {
	"classic:TMAP00I0.IMG",   /* race */
	"classic:TMAP00I0.IMG",   /* gender */
	"classic:TMAP00I0.IMG",   /* class method */
	"classic:CHGN00I0.IMG",   /* class questions */
	"classic:TMAP00I0.IMG",   /* class list */
	"classic:CUST00I0.IMG",   /* custom class */
	"classic:TMAP00I0.IMG",   /* biography method */
	"classic:BIOG00I0.IMG",   /* biography questions */
	"classic:CHAR00I0.IMG",   /* name */
	"classic:CHAR01I0.IMG",   /* face */
	"classic:CHAR02I0.IMG",   /* bonus stats */
	"classic:CHAR03I0.IMG",   /* bonus skills */
	"classic:CHAR05I0.IMG",   /* reflexes */
	"classic:CHAR04I0.IMG"    /* summary */
};

/* DFU's reputation columns: merchants, peasants, scholars, nobility, underworld */
static const LfSocialGroup rep_columns[LF_SOCIAL_GROUP_COUNT] = {
	LF_SOCIAL_GROUP_MERCHANTS, LF_SOCIAL_GROUP_COMMONERS, LF_SOCIAL_GROUP_SCHOLARS,
	LF_SOCIAL_GROUP_NOBILITY, LF_SOCIAL_GROUP_UNDERWORLD
};

static void cg_refresh(CgState *s);

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */

static CgState *
state_of(LfUiWindows *w)
{
	return (CgState *)g_object_get_data(G_OBJECT(w->ui), CG_STATE_KEY);
}

/* a boolean option of the session's configuration (FALSE without one) */
static gboolean
option_on(
	CgState     *s,
	const gchar *name
){
	LfSession *session;
	gboolean value;

	session = lf_chargen_get_session(s->chargen);
	value = FALSE;
	if (session != NULL && lf_session_get_config(session) != NULL)
		g_object_get(lf_session_get_config(session), name, &value, NULL);
	return value;
}

/* M11 (U11.4): opens the path page with the document's choices */
static void
open_path(CgState *s)
{
	LfCharacterDocument *doc;

	doc = lf_chargen_get_document(s->chargen);
	s->path_open = TRUE;
	s->path_leveling = doc->leveling;
	s->path_school = doc->specialisation;
}

/* "class-method" -> "ChargenWindowClassMethod" */
static gchar *
pane_name(LfChargenStep step)
{
	GString *name;
	const gchar *nick;
	gboolean upper;

	name = g_string_new(LF_UI_CHARGEN_WINDOW_NAME);
	nick = lf_enum_to_nick(LF_TYPE_CHARGEN_STEP, (gint)step);
	upper = TRUE;
	for (; nick != NULL && *nick != '\0'; nick++) {
		if (*nick == '-') {
			upper = TRUE;
			continue;
		}
		g_string_append_c(name, upper ? g_ascii_toupper(*nick) : *nick);
		upper = FALSE;
	}
	return g_string_free(name, FALSE);
}

/* "short-blade" -> "Short Blade"; "hand-to-hand" keeps its dashes */
static gchar *
nick_label(
	GType enum_type,
	gint  value
){
	const gchar *nick;
	gchar *label;
	gsize i;

	nick = lf_enum_to_nick(enum_type, value);
	if (nick == NULL)
		return g_strdup("");
	if (strcmp(nick, "hand-to-hand") == 0)
		return g_strdup("Hand-to-Hand");
	label = g_strdup(nick);
	for (i = 0; label[i] != '\0'; i++) {
		if (label[i] == '-')
			label[i] = ' ';
		if (i == 0 || label[i - 1] == ' ')
			label[i] = g_ascii_toupper(label[i]);
	}
	return label;
}

/* whether the active skin has @source (FALSE without a skin) */
static gboolean
have_art(
	CgState     *s,
	const gchar *source
){
	guint width;
	guint height;

	return lf_ui_win_image_size(s->w, source, &width, &height) && width > 0 && height > 0;
}

/* the current step's art is on screen: hotspots need no labels */
static gboolean
step_has_art(CgState *s)
{
	LfChargenStep step;

	step = lf_chargen_get_step(s->chargen);
	if ((guint)step >= G_N_ELEMENTS(step_art))
		return FALSE;
	return have_art(s, step_art[step]);
}

/* text of a font string or a button label; missing frames are skipped */
static void
set_text(
	CgState     *s,
	const gchar *name,
	const gchar *text
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(s->ui, name);
	if (frame == NULL)
		return;
	if (LF_IS_UI_BUTTON(frame))
		lf_ui_button_set_text(LF_UI_BUTTON(frame), text != NULL ? text : "");
	else if (LF_IS_UI_FONT_STRING(frame))
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text != NULL ? text : "");
}

static void
set_textf(
	CgState     *s,
	const gchar *name,
	const gchar *format,
	...
) G_GNUC_PRINTF(3, 4);

static void
set_textf(
	CgState     *s,
	const gchar *name,
	const gchar *format,
	...
){
	g_autofree gchar *text = NULL;
	va_list args;

	va_start(args, format);
	text = g_strdup_vprintf(format, args);
	va_end(args);
	set_text(s, name, text);
}

/* a button label that only shows when the art does not draw one */
static void
set_label(
	CgState     *s,
	const gchar *name,
	const gchar *text
){
	set_text(s, name, step_has_art(s) ? "" : text);
}

static void
shown(
	CgState     *s,
	const gchar *name,
	gboolean     visible
){
	lf_ui_win_set_shown(s->w, name, visible);
}

/* ------------------------------------------------------------------ */
/* frame builders                                                      */
/* ------------------------------------------------------------------ */

static void on_key(LfUiFrame *frame, LfUiScript slot, LfHookEvent *args, gpointer user_data);
static void cg_action(LfUiWindows *w, gint id, LfHookEvent *args);

/* keys reach the windows from every part that can be focused */
static void
take_keys(
	CgState   *s,
	LfUiFrame *frame
){
	if (frame == NULL)
		return;
	lf_ui_frame_set_keyboard_enabled(frame, TRUE);
	lf_ui_frame_set_script(frame, LF_UI_SCRIPT_ON_KEY_DOWN, on_key,
	                       lf_ui_windows_state_ref(s->w), lf_ui_windows_state_unref);
}

/* a pane or panel: a texture over its parent */
static LfUiFrame *
texture(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *name,
	const gchar  *source,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(s->w, "Texture", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
	return frame;
}

/* a solid fill */
static LfUiFrame *
fill(
	CgState      *s,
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

	frame = texture(s, parent, name, NULL, x, y, width, height, error);
	if (frame != NULL)
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), r, g, b, a);
	return frame;
}

/* a font string at (@x, @y) of its parent */
static LfUiFrame *
label(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(s->w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, x, y);
	return frame;
}

/* a centred font string inside a box of @width at (@x, @y) */
static LfUiFrame *
centred(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(s->w, "FontString", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_frame_set_point(frame, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT,
	                      x + width / 2.0f, y);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), LF_UI_JUSTIFY_CENTER);
	return frame;
}

/* a button over the art (its label centred, empty while the art draws one) */
static LfUiFrame *
button(
	CgState      *s,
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
	LfUiFontString *text;

	frame = lf_ui_win_make(s->w, "Button", name, parent, error);
	if (frame == NULL)
		return NULL;
	lf_ui_win_place(frame, x, y, width, height);
	lf_ui_win_on_click(frame, s->w, cg_action, id);
	take_keys(s, frame);
	lf_ui_button_set_text(LF_UI_BUTTON(frame), "");
	text = lf_ui_button_get_font_string(LF_UI_BUTTON(frame));
	if (text != NULL) {
		lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
		lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
		                      0.0f, 0.0f);
		lf_ui_frame_set_level(LF_UI_FRAME(text), lf_ui_frame_get_level(frame) + 2);
	}
	return frame;
}

/* a step pane: the art over the whole panel, hidden */
static LfUiFrame *
pane(
	CgState        *s,
	LfUiFrame      *panel,
	LfChargenStep   step,
	GError        **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;

	name = pane_name(step);
	frame = texture(s, panel, name, step_art[step], 0.0f, 0.0f, LF_UI_WIN_NATIVE_W,
	                LF_UI_WIN_NATIVE_H, error);
	if (frame == NULL)
		return NULL;
	lf_ui_frame_set_mouse_enabled(frame, TRUE);
	take_keys(s, frame);
	lf_ui_frame_hide(frame);
	return frame;
}

/* ------------------------------------------------------------------ */
/* the panes                                                           */
/* ------------------------------------------------------------------ */

/* CreateCharRaceSelect: the map, the prompt; buttons stand in for the map */
static void
build_race(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;
	LfUiFrame *map;
	gint r;

	p = pane(s, panel, LF_CHARGEN_STEP_RACE, error);
	centred(s, p, "ChargenWindowRacePrompt", 0.0f, 16.0f, LF_UI_WIN_NATIVE_W, error);
	map = button(s, p, "ChargenWindowRaceMap", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H,
	             ID_RACE_MAP, error);
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *b;

		name = g_strdup_printf("ChargenWindowRaceButton%d", r);
		b = button(s, map, name, 110.0f, 40.0f + 16.0f * (gfloat)(r - 1), 100.0f, 14.0f,
		           ID_RACE_BUTTON0 + r - 1, error);
		if (b != NULL)
			lf_ui_frame_set_level(b, lf_ui_frame_get_level(map) + 3);
	}
}

/* CreateCharGenderSelect: a message box with Male / Female */
static void
build_gender(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;
	LfUiFrame *box;

	p = pane(s, panel, LF_CHARGEN_STEP_GENDER, error);
	box = fill(s, p, "ChargenWindowGenderBox", 70.0f, 70.0f, 180.0f, 56.0f, 0.10f, 0.08f, 0.20f,
	           0.92f, error);
	centred(s, box, "ChargenWindowGenderText", 0.0f, 6.0f, 180.0f, error);
	button(s, box, "ChargenWindowGenderMale", 20.0f, 34.0f, 60.0f, 14.0f, ID_GENDER_MALE, error);
	button(s, box, "ChargenWindowGenderFemale", 100.0f, 34.0f, 60.0f, 14.0f, ID_GENDER_FEMALE,
	       error);
}

/* CreateCharChooseClassGen and CreateCharChooseBio: BUTN0nI0 centred */
static void
build_method(
	CgState        *s,
	LfUiFrame      *panel,
	LfChargenStep   step,
	GError        **error
){
	g_autofree gchar *base = NULL;
	g_autofree gchar *box_name = NULL;
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	LfUiFrame *p;
	LfUiFrame *box;
	gboolean biography;

	biography = step == LF_CHARGEN_STEP_BIOGRAPHY_METHOD;
	base = pane_name(step);
	p = pane(s, panel, step, error);
	box_name = g_strdup_printf("%sBox", base);
	box = texture(s, p, box_name, biography ? "classic:BUTN02I0.IMG" : "classic:BUTN01I0.IMG",
	              68.0f, biography ? 16.0f : 28.0f, 184.0f, biography ? 168.0f : 144.0f, error);
	if (box == NULL)
		return;
	first = g_strdup_printf("%s%s", base, biography ? "Random" : "List");
	second = g_strdup_printf("%s%s", base, biography ? "Questions" : "Generate");
	if (biography) {
		button(s, box, first, 8.0f, 41.0f, 167.0f, 54.0f, ID_BIO_RANDOM, error);
		button(s, box, second, 8.0f, 113.0f, 167.0f, 46.0f, ID_BIO_QUESTIONS, error);
	} else {
		button(s, box, first, 8.0f, 41.0f, 167.0f, 43.0f, ID_METHOD_LIST, error);
		button(s, box, second, 8.0f, 100.0f, 167.0f, 34.0f, ID_METHOD_GENERATE, error);
	}
}

/* CreateCharClassQuestions: the question on a scroll, a/b/c, the tallies */
static void
build_class_questions(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;
	LfUiFrame *scroll;
	guint i;

	p = pane(s, panel, LF_CHARGEN_STEP_CLASS_QUESTIONS, error);
	scroll = fill(s, p, "ChargenWindowClassQuestionsScroll", 8.0f, 120.0f, 304.0f, 76.0f, 0.85f,
	              0.78f, 0.60f, 0.92f, error);
	for (i = 0; i < CG_QUESTION_ROWS; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *line;

		name = g_strdup_printf("ChargenWindowClassQuestionsLine%u", i);
		line = label(s, scroll, name, 12.0f, 4.0f + 9.0f * (gfloat)i, error);
		if (line != NULL)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), 0.0f, 0.0f, 0.0f, 1.0f);
	}
	button(s, scroll, "ChargenWindowClassQuestionsUp", 290.0f, 2.0f, 12.0f, 10.0f,
	       ID_QUESTION_UP, error);
	button(s, scroll, "ChargenWindowClassQuestionsDown", 290.0f, 64.0f, 12.0f, 10.0f,
	       ID_QUESTION_DOWN, error);
	for (i = 0; i < LF_CHARGEN_CLASS_ANSWERS; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("ChargenWindowClassQuestionsAnswer%c", 'A' + (gchar)i);
		button(s, p, name, 200.0f + 38.0f * (gfloat)i, 100.0f, 34.0f, 14.0f,
		       ID_QUESTION_ANSWER0 + (gint)i, error);
	}
	label(s, p, "ChargenWindowClassQuestionsNumber", 8.0f, 104.0f, error);
	label(s, p, "ChargenWindowClassQuestionsTally", 8.0f, 4.0f, error);
}

/* the shared list picker (DaggerfallListPickerWindow) */
static void
build_picker(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *box;
	guint i;

	box = fill(s, panel, "ChargenWindowPicker", 80.0f, 10.0f, 160.0f, 180.0f, 0.05f, 0.05f, 0.15f,
	           0.95f, error);
	if (box == NULL)
		return;
	lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 40);
	lf_ui_frame_set_mouse_enabled(box, TRUE);
	take_keys(s, box);
	lf_ui_frame_hide(box);
	label(s, box, "ChargenWindowPickerTitle", 4.0f, 3.0f, error);
	for (i = 0; i < CG_PICKER_ROWS; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *row;
		LfUiFontString *text;

		name = g_strdup_printf("ChargenWindowPickerRow%u", i);
		row = button(s, box, name, 4.0f, 14.0f + CG_PICKER_ROW_H * (gfloat)i, 140.0f,
		             CG_PICKER_ROW_H, ID_PICK_ROW0 + (gint)i, error);
		text = row != NULL ? lf_ui_button_get_font_string(LF_UI_BUTTON(row)) : NULL;
		if (text != NULL) {
			lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
			lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT,
			                      2.0f, 0.0f);
		}
	}
	button(s, box, "ChargenWindowPickerUp", 146.0f, 14.0f, 10.0f, 12.0f, ID_PICK_UP, error);
	button(s, box, "ChargenWindowPickerDown", 146.0f, 150.0f, 10.0f, 12.0f, ID_PICK_DOWN, error);
	button(s, box, "ChargenWindowPickerCancel", 50.0f, 164.0f, 60.0f, 12.0f, ID_PICK_CANCEL, error);
}

/* the class list step: the picker over the race map */
static void
build_class_list(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	pane(s, panel, LF_CHARGEN_STEP_CLASS_LIST, error);
}

/* StatsRollout: 8 attribute buttons and values, the up/down spinner */
static void
build_stats(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gint          stat0,
	gint          up,
	gint          down,
	GError      **error
){
	g_autofree gchar *spinner = NULL;
	g_autofree gchar *name = NULL;
	LfUiFrame *spin;
	guint i;

	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		g_autofree gchar *b = NULL;
		g_autofree gchar *v = NULL;

		b = g_strdup_printf("%sStat%u", prefix, i);
		v = g_strdup_printf("%sStatValue%u", prefix, i);
		button(s, parent, b, 7.0f, 20.0f + 22.0f * (gfloat)i, 36.0f, 20.0f, stat0 + (gint)i,
		       error);
		centred(s, parent, v, 8.0f, 33.0f + 22.0f * (gfloat)i, 34.0f, error);
	}
	spinner = g_strdup_printf("%sSpinner", prefix);
	spin = texture(s, parent, spinner, "classic:CHAR02I1.IMG", 44.0f, 21.0f, 15.0f, 20.0f, error);
	if (spin == NULL)
		return;
	lf_ui_frame_set_level(spin, lf_ui_frame_get_level(parent) + 5);
	name = g_strdup_printf("%sSpinnerUp", prefix);
	button(s, spin, name, 0.0f, 0.0f, 15.0f, 7.0f, up, error);
	g_free(name);
	name = g_strdup_printf("%sSpinnerDown", prefix);
	button(s, spin, name, 0.0f, 13.0f, 15.0f, 7.0f, down, error);
	g_free(name);
	name = g_strdup_printf("%sSpinnerValue", prefix);
	centred(s, spin, name, 0.0f, 7.0f, 15.0f, error);
}

/* SkillsRollout: 3 primary, 3 major, 6 minor rows and a spinner per group */
static void
build_skills(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gint          skill0,
	gint          left0,
	gint          right0,
	GError      **error
){
	static const gfloat group_y[LF_CHARGEN_GROUP_COUNT] = { 32.0f, 81.0f, 130.0f };
	static const guint group_rows[LF_CHARGEN_GROUP_COUNT] = { 3, 3, 6 };
	guint group;
	guint slot;
	guint i;

	slot = 0;
	for (group = 0; group < LF_CHARGEN_GROUP_COUNT; group++) {
		g_autofree gchar *spin_name = NULL;
		g_autofree gchar *name = NULL;
		LfUiFrame *spin;

		for (i = 0; i < group_rows[group]; i++) {
			g_autofree gchar *b = NULL;
			g_autofree gchar *v = NULL;
			LfUiFrame *row;
			LfUiFontString *text;

			b = g_strdup_printf("%sSkill%u", prefix, slot);
			v = g_strdup_printf("%sSkillValue%u", prefix, slot);
			row = button(s, parent, b, 68.0f, group_y[group] + 10.0f * (gfloat)i, 106.0f, 7.0f,
			             skill0 + (gint)slot, error);
			text = row != NULL ? lf_ui_button_get_font_string(LF_UI_BUTTON(row)) : NULL;
			if (text != NULL) {
				lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
				lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_LEFT, NULL,
				                      LF_UI_POINT_LEFT, 0.0f, 0.0f);
			}
			label(s, parent, v, 187.0f, group_y[group] + 10.0f * (gfloat)i, error);
			slot++;
		}
		spin_name = g_strdup_printf("%sSpinner%u", prefix, group);
		spin = texture(s, parent, spin_name, "classic:CHAR03I1.IMG", 203.0f, group_y[group] - 1.0f,
		               37.0f, 9.0f, error);
		if (spin == NULL)
			return;
		lf_ui_frame_set_level(spin, lf_ui_frame_get_level(parent) + 5);
		name = g_strdup_printf("%sSpinner%uLeft", prefix, group);
		button(s, spin, name, 0.0f, 0.0f, 11.0f, 9.0f, left0 + (gint)group, error);
		g_free(name);
		name = g_strdup_printf("%sSpinner%uRight", prefix, group);
		button(s, spin, name, 26.0f, 0.0f, 11.0f, 9.0f, right0 + (gint)group, error);
		g_free(name);
		name = g_strdup_printf("%sSpinner%uValue", prefix, group);
		centred(s, spin, name, 11.0f, 2.0f, 15.0f, error);
	}
}

/* ReflexPicker: five rows and the CHAR05I1.IMG highlight */
static void
build_reflexes_picker(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gfloat        x,
	gfloat        y,
	gint          row0,
	GError      **error
){
	g_autofree gchar *highlight = NULL;
	LfUiFrame *frame;
	guint i;

	highlight = g_strdup_printf("%sHighlight", prefix);
	frame = texture(s, parent, highlight, NULL, x, y, 66.0f, 9.0f, error);
	if (frame != NULL)
		lf_ui_frame_set_level(frame, lf_ui_frame_get_level(parent) + 3);
	for (i = 0; i < 5; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("%sRow%u", prefix, i);
		button(s, parent, name, x, y + 9.0f * (gfloat)i, 66.0f, 9.0f, row0 + (gint)i, error);
	}
}

/* FacePicker: the face in its frame, previous / next */
static void
build_face_picker(
	CgState      *s,
	LfUiFrame    *parent,
	const gchar  *prefix,
	gint          prev,
	gint          next,
	GError      **error
){
	g_autofree gchar *face = NULL;
	g_autofree gchar *name = NULL;

	face = g_strdup_printf("%sFace", prefix);
	texture(s, parent, face, NULL, 247.0f, 25.0f, 64.0f, 40.0f, error);
	name = g_strdup_printf("%sFacePrev", prefix);
	button(s, parent, name, 245.0f, 69.0f, 42.0f, 9.0f, prev, error);
	g_free(name);
	name = g_strdup_printf("%sFaceNext", prefix);
	button(s, parent, name, 287.0f, 69.0f, 26.0f, 9.0f, next, error);
}

/* CreateCharCustomClass (CUST00I0.IMG) with its two sub panes */
static void
build_custom(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	static const gfloat skill_y[12] = {
		31.0f, 41.0f, 51.0f, 80.0f, 90.0f, 100.0f, 129.0f, 139.0f, 149.0f, 159.0f, 169.0f, 179.0f
	};
	LfUiFrame *p;
	LfUiFrame *adv;
	LfUiFrame *rep;
	LfUiFrame *overlay;
	guint i;

	p = pane(s, panel, LF_CHARGEN_STEP_CUSTOM_CLASS, error);
	button(s, p, "ChargenWindowCustomClassName", 100.0f, 5.0f, 214.0f, 7.0f, ID_CUSTOM_NAME, error);
	label(s, p, "ChargenWindowCustomClassNameText", 100.0f, 5.0f, error);
	build_stats(s, p, "ChargenWindowCustomClass", ID_CUSTOM_STAT0, ID_CUSTOM_UP, ID_CUSTOM_DOWN,
	            error);
	for (i = 0; i < 12; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *b;
		LfUiFontString *text;

		name = g_strdup_printf("ChargenWindowCustomClassSkill%u", i);
		b = button(s, p, name, 66.0f, skill_y[i], 108.0f, 8.0f, ID_CUSTOM_SKILL0 + (gint)i, error);
		text = b != NULL ? lf_ui_button_get_font_string(LF_UI_BUTTON(b)) : NULL;
		if (text != NULL) {
			lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
			lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_LEFT, NULL, LF_UI_POINT_LEFT,
			                      3.0f, 0.0f);
		}
	}
	button(s, p, "ChargenWindowCustomClassHpUp", 252.0f, 46.0f, 8.0f, 10.0f, ID_CUSTOM_HP_UP, error);
	button(s, p, "ChargenWindowCustomClassHpDown", 252.0f, 57.0f, 8.0f, 10.0f, ID_CUSTOM_HP_DOWN,
	       error);
	label(s, p, "ChargenWindowCustomClassHp", 285.0f, 55.0f, error);
	texture(s, p, "ChargenWindowCustomClassDagger", "classic:CUST08I0.IMG", 220.0f, 115.0f, 24.0f,
	        9.0f, error);
	label(s, p, "ChargenWindowCustomClassDifficulty", 196.0f, 190.0f, error);
	button(s, p, "ChargenWindowCustomClassHelp", 249.0f, 74.0f, 66.0f, 22.0f, ID_CUSTOM_HELP, error);
	button(s, p, "ChargenWindowCustomClassAdvantages", 249.0f, 98.0f, 66.0f, 22.0f,
	       ID_CUSTOM_ADVANTAGES, error);
	button(s, p, "ChargenWindowCustomClassDisadvantages", 249.0f, 122.0f, 66.0f, 22.0f,
	       ID_CUSTOM_DISADVANTAGES, error);
	button(s, p, "ChargenWindowCustomClassReputation", 249.0f, 146.0f, 66.0f, 22.0f,
	       ID_CUSTOM_REPUTATION, error);
	button(s, p, "ChargenWindowCustomClassExit", 263.0f, 172.0f, 38.0f, 21.0f, ID_CUSTOM_EXIT,
	       error);

	/* --- CreateCharSpecialAdvantageWindow (CUST01I0, CUST02I0 overlay) --- */
	adv = texture(s, p, "ChargenWindowAdvantages", "classic:CUST01I0.IMG", 0.0f, 0.0f, 168.0f,
	              198.0f, error);
	if (adv != NULL) {
		lf_ui_frame_set_level(adv, lf_ui_frame_get_level(p) + 20);
		lf_ui_frame_set_mouse_enabled(adv, TRUE);
		take_keys(s, adv);
		lf_ui_frame_hide(adv);
	}
	overlay = texture(s, adv, "ChargenWindowAdvantagesOverlay", "classic:CUST02I0.IMG", 0.0f, 0.0f,
	                  168.0f, 31.0f, error);
	if (overlay != NULL)
		lf_ui_frame_set_mouse_enabled(overlay, FALSE);
	button(s, adv, "ChargenWindowAdvantagesAdd", 80.0f, 4.0f, 72.0f, 22.0f, ID_ADV_ADD, error);
	button(s, adv, "ChargenWindowAdvantagesExit", 6.0f, 179.0f, 155.0f, 13.0f, ID_ADV_EXIT, error);
	for (i = 0; i < LF_CHARGEN_CUSTOM_ITEMS_MAX; i++) {
		g_autofree gchar *name = NULL;
		LfUiFrame *b;
		LfUiFontString *text;

		name = g_strdup_printf("ChargenWindowAdvantagesItem%u", i);
		b = button(s, adv, name, 8.0f, 35.0f + 16.0f * (gfloat)i, 150.0f, 15.0f,
		           ID_ADV_ITEM0 + (gint)i, error);
		text = b != NULL ? lf_ui_button_get_font_string(LF_UI_BUTTON(b)) : NULL;
		if (text != NULL) {
			lf_ui_frame_clear_all_points(LF_UI_FRAME(text));
			lf_ui_frame_set_point(LF_UI_FRAME(text), LF_UI_POINT_TOP_LEFT, NULL,
			                      LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
		}
	}

	/* --- CreateCharReputationWindow (CUST03I0), centred --- */
	rep = texture(s, p, "ChargenWindowReputation", "classic:CUST03I0.IMG", 76.0f, 5.0f, 168.0f,
	              189.0f, error);
	if (rep != NULL) {
		lf_ui_frame_set_level(rep, lf_ui_frame_get_level(p) + 20);
		lf_ui_frame_set_mouse_enabled(rep, TRUE);
		take_keys(s, rep);
		lf_ui_frame_hide(rep);
	}
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++) {
		g_autofree gchar *bar = NULL;
		g_autofree gchar *green = NULL;
		g_autofree gchar *red = NULL;
		g_autofree gchar *points = NULL;
		gfloat x;

		x = 3.0f + 33.0f * (gfloat)i;
		bar = g_strdup_printf("ChargenWindowReputationBar%u", i);
		green = g_strdup_printf("ChargenWindowReputationGreen%u", i);
		red = g_strdup_printf("ChargenWindowReputationRed%u", i);
		points = g_strdup_printf("ChargenWindowReputationPoints%u", i);
		button(s, rep, bar, x - 2.0f, 24.0f, 30.0f, 105.0f, ID_REP_BAR0 + (gint)i, error);
		fill(s, rep, green, x, 75.0f, 5.0f, 1.0f, 0.0f, 0.8f, 0.0f, 1.0f, error);
		fill(s, rep, red, x, 77.0f, 5.0f, 1.0f, 0.8f, 0.0f, 0.0f, 1.0f, error);
		label(s, rep, points, 18.0f + 32.0f * (gfloat)i, 143.0f, error);
	}
	label(s, rep, "ChargenWindowReputationDistribute", 64.0f, 173.0f, error);
	button(s, rep, "ChargenWindowReputationExit", 129.0f, 165.0f, 33.0f, 14.0f, ID_REP_EXIT, error);
}

/* CreateCharBiography (BIOG00I0.IMG): two question lines, ten answers */
static void
build_biography_questions(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;
	guint i;

	p = pane(s, panel, LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS, error);
	label(s, p, "ChargenWindowBiographyQuestionsLine0", 30.0f, 23.0f, error);
	label(s, p, "ChargenWindowBiographyQuestionsLine1", 30.0f, 34.0f, error);
	label(s, p, "ChargenWindowBiographyQuestionsNumber", 270.0f, 23.0f, error);
	for (i = 0; i < LF_CHARGEN_BIOGRAPHY_ANSWERS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;
		LfUiFrame *b;

		name = g_strdup_printf("ChargenWindowBiographyQuestionsAnswer%u", i);
		text = g_strdup_printf("ChargenWindowBiographyQuestionsAnswerText%u", i);
		b = button(s, p, name, 10.0f + (i % 2 == 0 ? 0.0f : 149.0f), 71.0f + 24.0f * (gfloat)(i / 2),
		           149.0f, 24.0f, ID_BIO_ANSWER0 + (gint)i, error);
		label(s, b, text, 21.0f, 5.0f, error);
	}
}

/* CreateCharNameSelect (CHAR00I0.IMG) */
static void
build_name(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;

	p = pane(s, panel, LF_CHARGEN_STEP_NAME, error);
	button(s, p, "ChargenWindowNameField", 80.0f, 5.0f, 196.0f, 7.0f, ID_NAME_FIELD, error);
	label(s, p, "ChargenWindowNameText", 80.0f, 5.0f, error);
	button(s, p, "ChargenWindowNameRandom", 279.0f, 3.0f, 36.0f, 10.0f, ID_NAME_RANDOM, error);
	button(s, p, "ChargenWindowNameOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_NAME_OK, error);
}

/* CreateCharFaceSelect (CHAR01I0.IMG) */
static void
build_face(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;

	p = pane(s, panel, LF_CHARGEN_STEP_FACE, error);
	build_face_picker(s, p, "ChargenWindowFace", ID_FACE_PREV, ID_FACE_NEXT, error);
	button(s, p, "ChargenWindowFaceOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_FACE_OK, error);
}

/* CreateCharAddBonusStats (CHAR02I0.IMG) */
static void
build_bonus_stats(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	static const gfloat secondary[7][2] = {
		{ 83.0f, 22.0f }, { 103.0f, 32.0f }, { 112.0f, 49.0f }, { 121.0f, 71.0f },
		{ 97.0f, 93.0f }, { 101.0f, 110.0f }, { 122.0f, 120.0f }
	};
	LfUiFrame *p;
	guint i;

	p = pane(s, panel, LF_CHARGEN_STEP_BONUS_STATS, error);
	build_stats(s, p, "ChargenWindowBonusStats", ID_STATS_STAT0, ID_STATS_UP, ID_STATS_DOWN, error);
	for (i = 0; i < G_N_ELEMENTS(secondary); i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("ChargenWindowBonusStatsSecondary%u", i);
		label(s, p, name, secondary[i][0], secondary[i][1], error);
	}
	button(s, p, "ChargenWindowBonusStatsReroll", 263.0f, 147.0f, 39.0f, 22.0f, ID_STATS_REROLL,
	       error);
	button(s, p, "ChargenWindowBonusStatsSaveRoll", 162.0f, 162.0f, 71.0f, 9.0f, ID_STATS_SAVE,
	       error);
	button(s, p, "ChargenWindowBonusStatsLoadRoll", 162.0f, 171.0f, 71.0f, 9.0f, ID_STATS_LOAD,
	       error);
	button(s, p, "ChargenWindowBonusStatsOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_STATS_OK, error);
}

/* CreateCharAddBonusSkills (CHAR03I0.IMG) */
static void
build_bonus_skills(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;

	p = pane(s, panel, LF_CHARGEN_STEP_BONUS_SKILLS, error);
	build_skills(s, p, "ChargenWindowBonusSkills", ID_SKILLS_SKILL0, ID_SKILLS_LEFT0,
	             ID_SKILLS_RIGHT0, error);
	button(s, p, "ChargenWindowBonusSkillsOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_SKILLS_OK, error);
}

/* CreateCharReflexSelect (CHAR05I0.IMG) */
static void
build_reflexes(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;

	p = pane(s, panel, LF_CHARGEN_STEP_REFLEXES, error);
	label(s, p, "ChargenWindowReflexesInfo", 10.0f, 15.0f, error);
	build_reflexes_picker(s, p, "ChargenWindowReflexes", 127.0f, 148.0f, ID_REFLEX_ROW0, error);
	button(s, p, "ChargenWindowReflexesOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_REFLEX_OK, error);
}

/* CreateCharSummary (CHAR04I0.IMG): everything editable once more */
static void
build_summary(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *p;

	p = pane(s, panel, LF_CHARGEN_STEP_SUMMARY, error);
	button(s, p, "ChargenWindowSummaryName", 100.0f, 5.0f, 214.0f, 7.0f, ID_SUMMARY_NAME, error);
	label(s, p, "ChargenWindowSummaryNameText", 100.0f, 5.0f, error);
	build_stats(s, p, "ChargenWindowSummary", ID_SUMMARY_STAT0, ID_SUMMARY_UP, ID_SUMMARY_DOWN,
	            error);
	build_skills(s, p, "ChargenWindowSummary", ID_SUMMARY_SKILL0, ID_SUMMARY_LEFT0,
	             ID_SUMMARY_RIGHT0, error);
	build_reflexes_picker(s, p, "ChargenWindowSummaryReflexes", 246.0f, 95.0f, ID_SUMMARY_REFLEX0,
	                      error);
	build_face_picker(s, p, "ChargenWindowSummary", ID_SUMMARY_FACE_PREV, ID_SUMMARY_FACE_NEXT,
	                  error);
	button(s, p, "ChargenWindowSummaryRestart", 263.0f, 147.0f, 39.0f, 22.0f, ID_SUMMARY_RESTART,
	       error);
	button(s, p, "ChargenWindowSummaryOk", 263.0f, 172.0f, 39.0f, 22.0f, ID_SUMMARY_OK, error);
	/* M11 (U11.4): the path page, when an option offers one */
	button(s, p, "ChargenWindowSummaryPath", 221.0f, 147.0f, 39.0f, 22.0f, ID_SUMMARY_PATH, error);
}

/*
 * build_path:
 * M11 (U11.4): the path page, a box over the summary like the yes/no
 * box: the leveling mode (a toggle), the arcane specialisation (a cycle
 * through the six schools) and OK.  Our own page and words; no art.
 */
static void
build_path(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *box;

	box = fill(s, panel, "ChargenWindowPath", 16.0f, 16.0f, 288.0f, 168.0f, 0.06f, 0.05f, 0.14f,
	           0.96f, error);
	if (box != NULL) {
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 50);
		lf_ui_frame_set_mouse_enabled(box, TRUE);
		take_keys(s, box);
		lf_ui_frame_hide(box);
	}
	label(s, box, "ChargenWindowPathTitle", 8.0f, 6.0f, error);
	button(s, box, "ChargenWindowPathLeveling", 8.0f, 22.0f, 272.0f, 14.0f, ID_PATH_LEVELING, error);
	label(s, box, "ChargenWindowPathLevelingInfo", 8.0f, 40.0f, error);
	button(s, box, "ChargenWindowPathSchool", 8.0f, 86.0f, 272.0f, 14.0f, ID_PATH_SCHOOL, error);
	label(s, box, "ChargenWindowPathSchoolInfo", 8.0f, 104.0f, error);
	button(s, box, "ChargenWindowPathOk", 119.0f, 148.0f, 50.0f, 14.0f, ID_PATH_OK, error);
}

/* the yes/no box and the message box over every pane */
static void
build_boxes(
	CgState    *s,
	LfUiFrame  *panel,
	GError    **error
){
	LfUiFrame *box;

	box = fill(s, panel, "ChargenWindowConfirm", 20.0f, 30.0f, 280.0f, 140.0f, 0.08f, 0.06f, 0.18f,
	           0.95f, error);
	if (box != NULL) {
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 60);
		lf_ui_frame_set_mouse_enabled(box, TRUE);
		take_keys(s, box);
		lf_ui_frame_hide(box);
	}
	label(s, box, "ChargenWindowConfirmText", 6.0f, 6.0f, error);
	button(s, box, "ChargenWindowConfirmYes", 70.0f, 120.0f, 50.0f, 14.0f, ID_CONFIRM_YES, error);
	button(s, box, "ChargenWindowConfirmNo", 160.0f, 120.0f, 50.0f, 14.0f, ID_CONFIRM_NO, error);

	/* the message box: a click anywhere closes it */
	box = button(s, panel, "ChargenWindowMessage", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W,
	             LF_UI_WIN_NATIVE_H, ID_MESSAGE, error);
	if (box != NULL) {
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 80);
		lf_ui_frame_hide(box);
	}
	fill(s, box, "ChargenWindowMessageBox", 20.0f, 40.0f, 280.0f, 120.0f, 0.08f, 0.06f, 0.18f, 0.95f,
	     error);
	label(s, box, "ChargenWindowMessageText", 26.0f, 46.0f, error);
}

/* ------------------------------------------------------------------ */
/* sounds                                                              */
/* ------------------------------------------------------------------ */

/* a flat DAGGER.SND clip through the session (the game plays it) */
static void
play_clip(
	CgState *s,
	gint     clip
){
	LfSession *session;

	session = lf_chargen_get_session(s->chargen);
	if (session != NULL && clip >= 0)
		lf_session_play_sound(session, clip, NULL, 1.0f);
}

/* the same by SoundClips name ("dice-roll", "ignite") */
static void
play_named(
	CgState     *s,
	const gchar *name
){
	play_clip(s, lf_sound_clip_from_name(name));
}

/* ------------------------------------------------------------------ */
/* overlays                                                            */
/* ------------------------------------------------------------------ */

static void
show_message(
	CgState     *s,
	const gchar *text
){
	g_free(s->message);
	s->message = g_strdup(text);
	cg_refresh(s);
}

/* a refused choice: the GError's message as the message box */
static void
report(
	CgState *s,
	GError  *error
){
	if (error != NULL)
		show_message(s, error->message);
}

static void
close_picker(CgState *s)
{
	s->pick = CG_PICK_NONE;
	g_ptr_array_set_size(s->pick_labels, 0);
	g_array_set_size(s->pick_values, 0);
	s->pick_scroll = 0;
	g_clear_pointer(&s->pick_title, g_free);
}

static void
open_picker(
	CgState     *s,
	CgPick       pick,
	const gchar *title
){
	close_picker(s);
	s->pick = pick;
	s->pick_title = g_strdup(title);
}

static void
picker_add(
	CgState     *s,
	const gchar *text,
	gint         value
){
	g_ptr_array_add(s->pick_labels, g_strdup(text));
	g_array_append_val(s->pick_values, value);
}

/* the class list: every classic class there is, then "Custom" */
static void
open_class_picker(CgState *s)
{
	GPtrArray *classes;
	guint i;

	open_picker(s, CG_PICK_CLASS, "Select your class");
	classes = lf_chargen_get_classes(s->chargen);
	for (i = 0; classes != NULL && i < classes->len && i < LF_CHARGEN_CLASSIC_CLASSES; i++) {
		LfCareer *career;

		career = (LfCareer *)g_ptr_array_index(classes, i);
		if (career != NULL && career->name != NULL)
			picker_add(s, career->name, (gint)i);
	}
	picker_add(s, "Custom", -1);
}

/* the skills a custom slot may take: every skill not in another slot, by name */
static gint
compare_labels(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

static LfSkill *
custom_slot(
	LfCareer *career,
	gint      slot
){
	if (slot < 3)
		return &career->primary_skills[slot];
	if (slot < 6)
		return &career->major_skills[slot - 3];
	return &career->minor_skills[slot - 6];
}

static void
open_skill_picker(
	CgState *s,
	gint     slot
){
	g_autoptr(GPtrArray) names = NULL;
	gboolean used[LF_SKILL_COUNT];
	guint i;
	gint k;

	memset(used, 0, sizeof(used));
	for (k = 0; k < 12; k++) {
		LfSkill skill;

		skill = *custom_slot(s->custom, k);
		if (k != slot && skill >= 0 && skill < LF_SKILL_COUNT)
			used[skill] = TRUE;
	}
	/* sorted by name, as classic lists them */
	names = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < LF_SKILL_COUNT; i++) {
		g_autofree gchar *skill_name = NULL;

		if (used[i])
			continue;
		skill_name = nick_label(LF_TYPE_SKILL, (gint)i);
		g_ptr_array_add(names, g_strdup_printf("%s\t%u", skill_name, i));
	}
	g_ptr_array_sort(names, compare_labels);
	open_picker(s, CG_PICK_SKILL, "Select a skill");
	s->pick_slot = slot;
	for (i = 0; i < names->len; i++) {
		g_auto(GStrv) parts = NULL;

		parts = g_strsplit((const gchar *)g_ptr_array_index(names, i), "\t", 2);
		picker_add(s, parts[0], (gint)g_ascii_strtoll(parts[1], NULL, 10));
	}
}

/* the special advantages or disadvantages for the first picker */
static void
open_advantage_picker(CgState *s)
{
	guint kind;

	open_picker(s, CG_PICK_ADVANTAGE, s->adv_disadvantages ? "Special disadvantages"
	                                                       : "Special advantages");
	for (kind = 0; kind < LF_CHARGEN_ADV_COUNT; kind++) {
		if (lf_chargen_advantage_is_disadvantage((LfChargenAdvantageKind)kind) !=
		    s->adv_disadvantages)
			continue;
		picker_add(s, lf_chargen_advantage_label((LfChargenAdvantageKind)kind), (gint)kind);
	}
}

/* adds an entry when CannotAddAdvantage allows it */
static void
add_advantage(
	CgState                *s,
	LfChargenAdvantageKind  kind,
	gint                    option
){
	g_autoptr(GError) error = NULL;
	LfChargenAdvantage entry;

	entry.kind = kind;
	entry.option = option;
	if (!lf_chargen_advantage_can_add((const LfChargenAdvantage *)(gpointer)s->advantages->data,
	                                  s->advantages->len, &entry, &error)) {
		report(s, error);
		return;
	}
	g_array_append_val(s->advantages, entry);
}

/* the custom class as the exit button builds it: name, attributes, entries */
static LfCareer *
custom_career(CgState *s)
{
	LfCareer *career;
	guint i;

	career = lf_career_copy(s->custom);
	g_free(career->name);
	career->name = g_strdup(s->custom_name->str);
	for (i = 0; i < s->advantages->len; i++)
		lf_chargen_advantage_apply(career, &g_array_index(s->advantages, LfChargenAdvantage, i));
	return career;
}

/* CreateCharCustomClass.Setup: a fresh class */
static void
reset_custom(CgState *s)
{
	g_clear_pointer(&s->custom, lf_career_unref);
	s->custom = lf_chargen_custom_career_new();
	g_string_truncate(s->custom_name, 0);
	s->custom_stat = 0;
	s->custom_pool = 0;
	g_array_set_size(s->advantages, 0);
	s->adv_open = FALSE;
	s->rep_open = FALSE;
	memset(s->reputation, 0, sizeof(s->reputation));
}

/* ------------------------------------------------------------------ */
/* refresh                                                             */
/* ------------------------------------------------------------------ */

static void
refresh_picker(CgState *s)
{
	guint i;

	shown(s, "ChargenWindowPicker", s->pick != CG_PICK_NONE);
	if (s->pick == CG_PICK_NONE)
		return;
	set_text(s, "ChargenWindowPickerTitle", s->pick_title);
	for (i = 0; i < CG_PICKER_ROWS; i++) {
		g_autofree gchar *name = NULL;
		guint index;

		name = g_strdup_printf("ChargenWindowPickerRow%u", i);
		index = s->pick_scroll + i;
		shown(s, name, index < s->pick_labels->len);
		if (index < s->pick_labels->len)
			set_text(s, name, (const gchar *)g_ptr_array_index(s->pick_labels, index));
	}
	set_text(s, "ChargenWindowPickerUp", "-");
	set_text(s, "ChargenWindowPickerDown", "+");
	shown(s, "ChargenWindowPickerCancel", s->pick != CG_PICK_CLASS);
	set_text(s, "ChargenWindowPickerCancel", "Cancel");
}

static void
refresh_race(CgState *s)
{
	gboolean buttons;
	gint r;

	set_text(s, "ChargenWindowRacePrompt", "Select your home province");
	/* the province buttons stand in when the map cannot be shown or read */
	buttons = s->race_map == NULL || !step_has_art(s);
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autofree gchar *name = NULL;
		LfRaceTemplate *race;

		name = g_strdup_printf("ChargenWindowRaceButton%d", r);
		race = lf_chargen_get_race_template(s->chargen, (LfRace)r);
		shown(s, name, buttons && race != NULL);
		set_text(s, name, race != NULL ? race->name : "");
	}
}

static void
refresh_gender(CgState *s)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *wrapped = NULL;

	text = lf_chargen_data_record_text(s->chargen, LF_CHARGEN_TEXT_GENDER);
	wrapped = lf_ui_win_wrap(s->w, text != NULL ? text : "Choose your character's gender.", 170.0f);
	set_text(s, "ChargenWindowGenderText", wrapped);
	set_text(s, "ChargenWindowGenderMale", "Male");
	set_text(s, "ChargenWindowGenderFemale", "Female");
}

static void
refresh_methods(CgState *s)
{
	gboolean art;

	art = have_art(s, "classic:BUTN01I0.IMG");
	set_text(s, "ChargenWindowClassMethodList", art ? "" : "Choose from a list");
	set_text(s, "ChargenWindowClassMethodGenerate", art ? "" : "Answer questions");
	art = have_art(s, "classic:BUTN02I0.IMG");
	set_text(s, "ChargenWindowBiographyMethodRandom", art ? "" : "Generate a biography");
	set_text(s, "ChargenWindowBiographyMethodQuestions", art ? "" : "Answer questions");
}

static void
refresh_class_questions(CgState *s)
{
	g_auto(GStrv) lines = NULL;
	guint position;
	guint count;
	guint i;

	position = lf_chargen_get_class_question(s->chargen);
	if (position < LF_CHARGEN_CLASS_QUESTION_COUNT)
		lines = lf_chargen_data_class_question_lines(s->chargen->text,
		                                             lf_chargen_question_index(s->chargen, position));
	count = lines != NULL ? g_strv_length(lines) : 0;
	if (s->question_scroll + CG_QUESTION_ROWS > count)
		s->question_scroll = count > CG_QUESTION_ROWS ? count - CG_QUESTION_ROWS : 0;
	for (i = 0; i < CG_QUESTION_ROWS; i++) {
		g_autofree gchar *name = NULL;
		guint index;

		name = g_strdup_printf("ChargenWindowClassQuestionsLine%u", i);
		index = s->question_scroll + i;
		/* every question answered: the pane is blank under the Yes / No box */
		if (lines == NULL && i == 0 && position < LF_CHARGEN_CLASS_QUESTION_COUNT)
			set_textf(s, name, "Question %u: answer a, b or c.", position + 1);
		else
			set_text(s, name, index < count ? lines[index] : "");
	}
	set_text(s, "ChargenWindowClassQuestionsUp", "^");
	set_text(s, "ChargenWindowClassQuestionsDown", "v");
	set_text(s, "ChargenWindowClassQuestionsAnswerA", "a)");
	set_text(s, "ChargenWindowClassQuestionsAnswerB", "b)");
	set_text(s, "ChargenWindowClassQuestionsAnswerC", "c)");
	set_textf(s, "ChargenWindowClassQuestionsNumber", "Question %u of %d",
	          MIN(position + 1, (guint)LF_CHARGEN_CLASS_QUESTION_COUNT),
	          LF_CHARGEN_CLASS_QUESTION_COUNT);
	set_textf(s, "ChargenWindowClassQuestionsTally", "Warrior %u  Rogue %u  Mage %u",
	          lf_chargen_get_class_tally(s->chargen, LF_CHARGEN_PATH_WARRIOR),
	          lf_chargen_get_class_tally(s->chargen, LF_CHARGEN_PATH_ROGUE),
	          lf_chargen_get_class_tally(s->chargen, LF_CHARGEN_PATH_MAGE));
}

/* the eight values of a stats rollout and its spinner */
static void
refresh_stats(
	CgState      *s,
	const gchar  *prefix,
	const gint   *values,
	gint          selected,
	gint          pool
){
	g_autofree gchar *spinner = NULL;
	g_autofree gchar *name = NULL;
	LfUiFrame *spin;
	guint i;

	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++) {
		g_autofree gchar *value = NULL;
		g_autofree gchar *b = NULL;
		g_autofree gchar *attr = NULL;

		value = g_strdup_printf("%sStatValue%u", prefix, i);
		set_textf(s, value, "%d", values[i]);
		b = g_strdup_printf("%sStat%u", prefix, i);
		attr = nick_label(LF_TYPE_ATTRIBUTE, (gint)i);
		set_label(s, b, (gint)i == selected ? attr : "");
	}
	spinner = g_strdup_printf("%sSpinner", prefix);
	spin = lf_ui_manager_get_frame(s->ui, spinner);
	if (spin != NULL)
		lf_ui_win_place(spin, 44.0f, 21.0f + 22.0f * (gfloat)selected, 15.0f, 20.0f);
	name = g_strdup_printf("%sSpinnerValue", prefix);
	set_textf(s, name, "%d", pool);
	g_free(name);
	name = g_strdup_printf("%sSpinnerUp", prefix);
	set_label(s, name, "+");
	g_free(name);
	name = g_strdup_printf("%sSpinnerDown", prefix);
	set_label(s, name, "-");
}

/* the career skill of rollout slot @slot (3 primary, 3 major, 6 minor) */
static LfSkill
career_slot(
	LfCareer *career,
	guint     slot
){
	if (career == NULL)
		return LF_SKILL_NONE;
	if (slot < 3)
		return career->primary_skills[slot];
	if (slot < 6)
		return career->major_skills[slot - 3];
	return career->minor_skills[slot - 6];
}

/* the group and the first slot of rollout slot @slot */
static guint
slot_group(guint slot)
{
	return slot < 3 ? LF_CHARGEN_GROUP_PRIMARY : (slot < 6 ? LF_CHARGEN_GROUP_MAJOR
	                                                       : LF_CHARGEN_GROUP_MINOR);
}

static guint
group_first(guint group)
{
	return group == LF_CHARGEN_GROUP_PRIMARY ? 0 : (group == LF_CHARGEN_GROUP_MAJOR ? 3 : 6);
}

/* SkillsRollout's labels: name, value and the biography bonus */
static void
refresh_skills(
	CgState     *s,
	const gchar *prefix
){
	static const gfloat group_y[LF_CHARGEN_GROUP_COUNT] = { 32.0f, 81.0f, 130.0f };
	LfCharacterDocument *doc;
	gint bonus[LF_SKILL_COUNT];
	guint slot;
	guint group;

	doc = lf_chargen_get_document(s->chargen);
	lf_character_document_skill_effects(doc, bonus);
	for (slot = 0; slot < 12; slot++) {
		g_autofree gchar *b = NULL;
		g_autofree gchar *v = NULL;
		g_autofree gchar *skill_name = NULL;
		LfSkill skill;

		b = g_strdup_printf("%sSkill%u", prefix, slot);
		v = g_strdup_printf("%sSkillValue%u", prefix, slot);
		skill = career_slot(doc->career, slot);
		if (skill < 0 || skill >= LF_SKILL_COUNT) {
			set_text(s, b, "");
			set_text(s, v, "");
			continue;
		}
		skill_name = nick_label(LF_TYPE_SKILL, (gint)skill);
		set_text(s, b, skill_name);
		if (bonus[skill] != 0)
			set_textf(s, v, "%d%+d", doc->working_skills[skill], bonus[skill]);
		else
			set_textf(s, v, "%d", doc->working_skills[skill]);
	}
	for (group = 0; group < LF_CHARGEN_GROUP_COUNT; group++) {
		g_autofree gchar *spin_name = NULL;
		g_autofree gchar *name = NULL;
		LfUiFrame *spin;

		spin_name = g_strdup_printf("%sSpinner%u", prefix, group);
		spin = lf_ui_manager_get_frame(s->ui, spin_name);
		if (spin != NULL)
			lf_ui_win_place(spin, 203.0f, group_y[group] - 1.0f + 10.0f * (gfloat)s->skill[group],
			                37.0f, 9.0f);
		name = g_strdup_printf("%sSpinner%uValue", prefix, group);
		set_textf(s, name, "%d", lf_chargen_get_skill_pool(s->chargen, group));
		g_free(name);
		name = g_strdup_printf("%sSpinner%uLeft", prefix, group);
		set_label(s, name, "<");
		g_free(name);
		name = g_strdup_printf("%sSpinner%uRight", prefix, group);
		set_label(s, name, ">");
	}
}

/* ReflexPicker: the highlight row (CHAR05I1.IMG's row, or a fill) */
static void
refresh_reflex_picker(
	CgState     *s,
	const gchar *prefix,
	gfloat       x,
	gfloat       y,
	LfReflexes   reflexes
){
	g_autofree gchar *highlight = NULL;
	g_autofree gchar *source = NULL;
	LfUiFrame *frame;
	gboolean art;
	guint i;

	art = have_art(s, "classic:CHAR05I1.IMG");
	highlight = g_strdup_printf("%sHighlight", prefix);
	frame = lf_ui_manager_get_frame(s->ui, highlight);
	if (frame != NULL && LF_IS_UI_TEXTURE(frame)) {
		lf_ui_win_place(frame, x, y + 9.0f * (gfloat)reflexes, 66.0f, 9.0f);
		if (art) {
			source = g_strdup_printf("classic:CHAR05I1.IMG#0,%d,66,9", 9 * (gint)reflexes);
			lf_ui_texture_set_source(LF_UI_TEXTURE(frame), source);
		} else {
			lf_ui_texture_set_source(LF_UI_TEXTURE(frame), NULL);
			lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.6f, 0.5f, 0.2f, 0.6f);
		}
	}
	for (i = 0; i < 5; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *text = NULL;

		name = g_strdup_printf("%sRow%u", prefix, i);
		text = nick_label(LF_TYPE_REFLEXES, (gint)i);
		set_text(s, name, art ? "" : text);
	}
}

/* FacePicker: the race's head CIF record */
static void
refresh_face_picker(
	CgState     *s,
	const gchar *prefix,
	gint         face
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *source = NULL;
	LfCharacterDocument *doc;
	LfRaceTemplate *race;
	const gchar *heads;

	doc = lf_chargen_get_document(s->chargen);
	race = lf_chargen_get_race_template(s->chargen, doc->race);
	heads = race == NULL ? NULL
	      : doc->gender == LF_MOBILE_GENDER_FEMALE ? race->heads_female : race->heads_male;
	name = g_strdup_printf("%sFace", prefix);
	if (heads != NULL)
		source = g_strdup_printf("cif:%s/%d/0", heads, face);
	lf_ui_win_set_source(s->w, name, source);
	/* FacePicker centres the head in its 64 x 40 frame at (247, 25) */
	{
		LfUiFrame *frame;
		guint width;
		guint height;

		frame = lf_ui_manager_get_frame(s->ui, name);
		if (frame != NULL && source != NULL &&
		    lf_ui_win_image_size(s->w, source, &width, &height) && width > 0 && height > 0)
			lf_ui_win_place(frame, 247.0f + (64.0f - (gfloat)width) / 2.0f,
			                25.0f + (40.0f - (gfloat)height) / 2.0f, (gfloat)width, (gfloat)height);
		else if (frame != NULL)
			lf_ui_win_place(frame, 247.0f, 25.0f, 64.0f, 40.0f);
	}
	g_free(name);
	name = g_strdup_printf("%sFacePrev", prefix);
	set_label(s, name, "Previous");
	g_free(name);
	name = g_strdup_printf("%sFaceNext", prefix);
	set_label(s, name, "Next");
}

static void
refresh_custom(CgState *s)
{
	g_autoptr(LfCareer) career = NULL;
	gint difficulty;
	LfUiFrame *dagger;
	guint i;

	career = custom_career(s);
	set_textf(s, "ChargenWindowCustomClassNameText", "%s%s", s->custom_name->str,
	          lf_ui_manager_get_focus(s->ui) ==
	          lf_ui_manager_get_frame(s->ui, "ChargenWindowCustomClassName") ? "_" : "");
	refresh_stats(s, "ChargenWindowCustomClass", s->custom->attributes, s->custom_stat,
	              s->custom_pool);
	for (i = 0; i < 12; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *skill_name = NULL;
		LfSkill skill;

		name = g_strdup_printf("ChargenWindowCustomClassSkill%u", i);
		skill = *custom_slot(s->custom, (gint)i);
		skill_name = skill >= 0 && skill < LF_SKILL_COUNT ? nick_label(LF_TYPE_SKILL, (gint)skill)
		                                                  : g_strdup(step_has_art(s) ? "" : "...");
		set_text(s, name, skill_name);
	}
	set_textf(s, "ChargenWindowCustomClassHp", "%d", s->custom->hit_points_per_level);
	set_label(s, "ChargenWindowCustomClassHpUp", "+");
	set_label(s, "ChargenWindowCustomClassHpDown", "-");
	difficulty = lf_chargen_custom_difficulty(career);
	dagger = lf_ui_manager_get_frame(s->ui, "ChargenWindowCustomClassDagger");
	if (dagger != NULL)
		lf_ui_win_place(dagger, 220.0f, (gfloat)lf_chargen_custom_dagger_y(difficulty), 24.0f, 9.0f);
	set_text(s, "ChargenWindowCustomClassDifficulty", NULL);
	if (!step_has_art(s))
		set_textf(s, "ChargenWindowCustomClassDifficulty", "Difficulty %d", difficulty);
	set_label(s, "ChargenWindowCustomClassHelp", "Help");
	set_label(s, "ChargenWindowCustomClassAdvantages", "Advantages");
	set_label(s, "ChargenWindowCustomClassDisadvantages", "Disadvantages");
	set_label(s, "ChargenWindowCustomClassReputation", "Reputation");
	set_label(s, "ChargenWindowCustomClassExit", "Exit");

	/* --- the special advantage pane --- */
	shown(s, "ChargenWindowAdvantages", s->adv_open);
	shown(s, "ChargenWindowAdvantagesOverlay", !s->adv_disadvantages);
	{
		guint shown_items;

		shown_items = 0;
		for (i = 0; i < s->advantages->len; i++) {
			const LfChargenAdvantage *entry;
			g_autofree gchar *name = NULL;
			const gchar *option;

			entry = &g_array_index(s->advantages, LfChargenAdvantage, i);
			if (lf_chargen_advantage_is_disadvantage(entry->kind) != s->adv_disadvantages ||
			    shown_items >= LF_CHARGEN_CUSTOM_ITEMS_MAX)
				continue;
			name = g_strdup_printf("ChargenWindowAdvantagesItem%u", shown_items);
			option = lf_chargen_advantage_option_label(entry->kind, entry->option);
			set_textf(s, name, "%s%s%s", lf_chargen_advantage_label(entry->kind),
			          option != NULL ? "\n  " : "", option != NULL ? option : "");
			shown(s, name, TRUE);
			shown_items++;
		}
		for (i = shown_items; i < LF_CHARGEN_CUSTOM_ITEMS_MAX; i++) {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("ChargenWindowAdvantagesItem%u", i);
			shown(s, name, FALSE);
		}
	}
	set_text(s, "ChargenWindowAdvantagesAdd",
	         have_art(s, "classic:CUST01I0.IMG") ? "" : "Add");
	set_text(s, "ChargenWindowAdvantagesExit",
	         have_art(s, "classic:CUST01I0.IMG") ? "" : "Exit");

	/* --- the reputation pane --- */
	shown(s, "ChargenWindowReputation", s->rep_open);
	{
		gint sum;

		sum = 0;
		for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++) {
			g_autofree gchar *green = NULL;
			g_autofree gchar *red = NULL;
			g_autofree gchar *points = NULL;
			gfloat x;
			gint value;

			value = s->reputation[rep_columns[i]];
			sum += value;
			x = 3.0f + 33.0f * (gfloat)i;
			green = g_strdup_printf("ChargenWindowReputationGreen%u", i);
			red = g_strdup_printf("ChargenWindowReputationRed%u", i);
			points = g_strdup_printf("ChargenWindowReputationPoints%u", i);
			shown(s, green, value > 0);
			shown(s, red, value < 0);
			if (value > 0)
				lf_ui_win_place(lf_ui_manager_get_frame(s->ui, green), x,
				                76.0f - 5.0f * (gfloat)value, 5.0f, 5.0f * (gfloat)value);
			if (value < 0)
				lf_ui_win_place(lf_ui_manager_get_frame(s->ui, red), x, 77.0f, 5.0f,
				                -5.0f * (gfloat)value);
			set_textf(s, points, "%d", value);
		}
		set_textf(s, "ChargenWindowReputationDistribute", "%d", -sum);
	}
	set_text(s, "ChargenWindowReputationExit", have_art(s, "classic:CUST03I0.IMG") ? "" : "Exit");
}

static void
refresh_biography_questions(CgState *s)
{
	LfBiogFile *biog;
	guint question;
	guint count;
	guint i;
	gboolean art;

	biog = s->chargen->biog;
	question = lf_chargen_get_biography_question(s->chargen);
	art = step_has_art(s);
	set_text(s, "ChargenWindowBiographyQuestionsLine0",
	         biog != NULL ? lf_biog_file_get_question_line(biog, question, 0) : "");
	set_text(s, "ChargenWindowBiographyQuestionsLine1",
	         biog != NULL ? lf_biog_file_get_question_line(biog, question, 1) : "");
	set_textf(s, "ChargenWindowBiographyQuestionsNumber", "%u/%u", question + 1,
	          biog != NULL ? lf_biog_file_get_question_count(biog) : 0);
	count = biog != NULL ? lf_biog_file_get_answer_count(biog, question) : 0;
	for (i = 0; i < LF_CHARGEN_BIOGRAPHY_ANSWERS; i++) {
		g_autofree gchar *text = NULL;
		const gchar *answer;

		text = g_strdup_printf("ChargenWindowBiographyQuestionsAnswerText%u", i);
		answer = i < count ? lf_biog_file_get_answer_text(biog, question, i) : NULL;
		if (answer == NULL)
			set_text(s, text, "");
		else if (art)
			set_text(s, text, answer);
		else
			set_textf(s, text, "%c) %s", 'a' + (gchar)i, answer);
	}
}

static void
refresh_name(CgState *s)
{
	set_textf(s, "ChargenWindowNameText", "%s_", s->typed->str);
	shown(s, "ChargenWindowNameRandom", lf_chargen_has_names(s->chargen));
	set_label(s, "ChargenWindowNameRandom", "Random");
	set_label(s, "ChargenWindowNameOk", "OK");
}

static void
refresh_bonus_stats(CgState *s)
{
	LfCharacterDocument *doc;
	gdouble multiplier;
	gint values[7];
	guint i;

	doc = lf_chargen_get_document(s->chargen);
	refresh_stats(s, "ChargenWindowBonusStats", doc->working_attributes, s->stat,
	              doc->bonus_attribute_points);
	/* the secondary values of UpdateSecondaryStatLabels */
	multiplier = doc->career != NULL ? doc->career->spell_point_multiplier_value : 0.5;
	values[0] = lf_formulas_damage_modifier(doc->working_attributes[LF_ATTRIBUTE_STRENGTH]);
	values[1] = lf_formulas_max_encumbrance(doc->working_attributes[LF_ATTRIBUTE_STRENGTH]);
	values[2] = lf_formulas_spell_points(doc->working_attributes[LF_ATTRIBUTE_INTELLIGENCE],
	                                     multiplier);
	values[3] = lf_formulas_magic_resist(doc->working_attributes[LF_ATTRIBUTE_WILLPOWER]);
	values[4] = lf_formulas_to_hit_modifier(doc->working_attributes[LF_ATTRIBUTE_AGILITY]);
	values[5] = lf_formulas_hit_points_modifier(doc->working_attributes[LF_ATTRIBUTE_ENDURANCE]);
	values[6] = lf_formulas_healing_rate_modifier(doc->working_attributes[LF_ATTRIBUTE_ENDURANCE]);
	for (i = 0; i < G_N_ELEMENTS(values); i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("ChargenWindowBonusStatsSecondary%u", i);
		if (i == 0 || i == 4 || i == 5 || i == 6)
			set_textf(s, name, "%+d", values[i]);
		else
			set_textf(s, name, "%d", values[i]);
	}
	set_label(s, "ChargenWindowBonusStatsReroll", "Reroll");
	set_label(s, "ChargenWindowBonusStatsSaveRoll", "Save roll");
	set_label(s, "ChargenWindowBonusStatsLoadRoll", "Load roll");
	set_label(s, "ChargenWindowBonusStatsOk", "OK");
}

static void
refresh_reflexes(CgState *s)
{
	g_autofree gchar *text = NULL;
	g_autofree gchar *wrapped = NULL;

	text = lf_chargen_data_record_text(s->chargen, LF_CHARGEN_TEXT_REFLEXES);
	wrapped = lf_ui_win_wrap(s->w, text != NULL ? text :
	                         "Your reflexes decide how quickly you react to an ambush.", 300.0f);
	set_text(s, "ChargenWindowReflexesInfo", wrapped);
	refresh_reflex_picker(s, "ChargenWindowReflexes", 127.0f, 148.0f, s->reflex);
	set_label(s, "ChargenWindowReflexesOk", "OK");
}

static void
refresh_summary(CgState *s)
{
	LfCharacterDocument *doc;

	doc = lf_chargen_get_document(s->chargen);
	set_textf(s, "ChargenWindowSummaryNameText", "%s%s", s->typed->str, s->typing ? "_" : "");
	refresh_stats(s, "ChargenWindowSummary", doc->working_attributes, s->stat,
	              doc->bonus_attribute_points);
	refresh_skills(s, "ChargenWindowSummary");
	refresh_reflex_picker(s, "ChargenWindowSummaryReflexes", 246.0f, 95.0f, doc->reflexes);
	refresh_face_picker(s, "ChargenWindowSummary", doc->face_index);
	set_label(s, "ChargenWindowSummaryRestart", "Restart");
	set_label(s, "ChargenWindowSummaryOk", "OK");
	shown(s, "ChargenWindowSummaryPath", lf_chargen_has_path_page(s->chargen));
	set_text(s, "ChargenWindowSummaryPath", "Path");
}

/* M11 (U11.4): the path page's lines for the choices being made (the
 * box has no art: every label is text) */
static void
refresh_path(CgState *s)
{
	g_autofree gchar *leveling = NULL;
	g_autofree gchar *school = NULL;
	g_autofree gchar *wrapped = NULL;
	const gchar *about;

	set_text(s, "ChargenWindowPathTitle", "Your path");
	leveling = g_strdup_printf("Leveling: %s",
	                           s->path_leveling == LF_LEVELING_MODE_REMASTERED ? "Remastered"
	                                                                          : "Classic");
	set_text(s, "ChargenWindowPathLeveling", leveling);
	about = s->path_leveling == LF_LEVELING_MODE_REMASTERED
	        ? "A level every 10 skill points in any skill. Each level, attributes gain a bonus from "
	          "the skills you used, then you spend 12 points, at most 5 each."
	        : "Daggerfall's leveling: your class's skills make the level, and each level gives 4 "
	          "to 6 attribute points.";
	if (!option_on(s, "progression-leveling-choice"))
		about = "The leveling is set in the options (progression.leveling-choice is off).";
	wrapped = lf_ui_win_wrap(s->w, about, 272.0f);
	set_text(s, "ChargenWindowPathLevelingInfo", wrapped);
	g_clear_pointer(&wrapped, g_free);

	if (s->path_school == LF_SPECIALISATION_NONE)
		school = g_strdup("Specialisation: none");
	else {
		g_autofree gchar *name = NULL;

		name = lf_skill_get_display_name(lf_specialisation_get_skill(s->path_school));
		school = g_strdup_printf("Specialisation: %s", name);
	}
	set_text(s, "ChargenWindowPathSchool", school);
	about = option_on(s, "progression-specialisations")
	        ? "A specialist's school costs 10% less and works 10% stronger, with a perk tree "
	          "that grows with the school's skill."
	        : "Specialisations are off (progression.specialisations).";
	wrapped = lf_ui_win_wrap(s->w, about, 272.0f);
	set_text(s, "ChargenWindowPathSchoolInfo", wrapped);
	set_text(s, "ChargenWindowPathOk", "OK");
}

/*
 * cg_refresh:
 * The pane of the current step, its contents, and the overlays.
 */
static void
cg_refresh(CgState *s)
{
	LfChargenStep step;
	guint i;

	if (lf_ui_manager_get_frame(s->ui, LF_UI_CHARGEN_WINDOW_NAME) == NULL)
		return;
	step = lf_chargen_get_step(s->chargen);
	shown(s, LF_UI_CHARGEN_WINDOW_NAME, step != LF_CHARGEN_STEP_DONE);
	for (i = 0; i < G_N_ELEMENTS(step_art); i++) {
		g_autofree gchar *name = NULL;

		name = pane_name((LfChargenStep)i);
		shown(s, name, (LfChargenStep)i == step);
	}

	switch (step) {
	case LF_CHARGEN_STEP_RACE:
		refresh_race(s);
		break;
	case LF_CHARGEN_STEP_GENDER:
		refresh_gender(s);
		break;
	case LF_CHARGEN_STEP_CLASS_METHOD:
	case LF_CHARGEN_STEP_BIOGRAPHY_METHOD:
		refresh_methods(s);
		break;
	case LF_CHARGEN_STEP_CLASS_QUESTIONS:
		refresh_class_questions(s);
		break;
	case LF_CHARGEN_STEP_CUSTOM_CLASS:
		refresh_custom(s);
		break;
	case LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS:
		refresh_biography_questions(s);
		break;
	case LF_CHARGEN_STEP_NAME:
		refresh_name(s);
		break;
	case LF_CHARGEN_STEP_FACE:
		refresh_face_picker(s, "ChargenWindowFace", s->face);
		set_label(s, "ChargenWindowFaceOk", "OK");
		break;
	case LF_CHARGEN_STEP_BONUS_STATS:
		refresh_bonus_stats(s);
		break;
	case LF_CHARGEN_STEP_BONUS_SKILLS:
		refresh_skills(s, "ChargenWindowBonusSkills");
		set_label(s, "ChargenWindowBonusSkillsOk", "OK");
		break;
	case LF_CHARGEN_STEP_REFLEXES:
		refresh_reflexes(s);
		break;
	case LF_CHARGEN_STEP_SUMMARY:
		refresh_summary(s);
		break;
	case LF_CHARGEN_STEP_CLASS_LIST:
	case LF_CHARGEN_STEP_DONE:
	default:
		break;
	}

	/* --- overlays --- */
	shown(s, "ChargenWindowPath", s->path_open && step == LF_CHARGEN_STEP_SUMMARY);
	if (s->path_open)
		refresh_path(s);
	refresh_picker(s);
	shown(s, "ChargenWindowConfirm", s->confirm != CG_CONFIRM_NONE);
	if (s->confirm != CG_CONFIRM_NONE) {
		g_autofree gchar *wrapped = NULL;

		wrapped = lf_ui_win_wrap(s->w, s->confirm_text, 266.0f);
		set_text(s, "ChargenWindowConfirmText", wrapped);
		set_text(s, "ChargenWindowConfirmYes", "Yes");
		set_text(s, "ChargenWindowConfirmNo", "No");
	}
	shown(s, "ChargenWindowMessage", s->message != NULL);
	if (s->message != NULL) {
		g_autofree gchar *wrapped = NULL;

		wrapped = lf_ui_win_wrap(s->w, s->message, 266.0f);
		set_text(s, "ChargenWindowMessageText", wrapped);
	}
}

/* ------------------------------------------------------------------ */
/* actions                                                             */
/* ------------------------------------------------------------------ */

/* the race whose province is under a click of the map, NONE elsewhere */
static LfRace
race_at(
	CgState     *s,
	LfHookEvent *args
){
	LfUiFrame *map;
	LfUiRect rect;
	const guint8 *pixels;
	gdouble x;
	gdouble y;
	guint px;
	guint py;

	map = lf_ui_manager_get_frame(s->ui, "ChargenWindowRaceMap");
	if (s->race_map == NULL || map == NULL || args == NULL || !lf_ui_frame_get_rect(map, &rect) ||
	    rect.width <= 0.0f || rect.height <= 0.0f)
		return LF_RACE_NONE;
	x = lf_hook_event_get_double(args, "x", -1.0) - (gdouble)rect.x;
	y = lf_hook_event_get_double(args, "y", -1.0) - (gdouble)rect.y;
	if (x < 0.0 || y < 0.0)
		return LF_RACE_NONE;
	px = (guint)(x * (gdouble)s->map_width / (gdouble)rect.width);
	py = (guint)(y * (gdouble)s->map_height / (gdouble)rect.height);
	if (px >= s->map_width || py >= s->map_height)
		return LF_RACE_NONE;
	pixels = (const guint8 *)g_bytes_get_data(s->race_map, NULL);
	return lf_chargen_race_for_map_index(s->chargen, pixels[py * s->map_width + px]);
}

/* CreateCharRaceSelect.ClickHandler: the description and Yes / No */
static void
confirm_race(
	CgState *s,
	LfRace   race
){
	LfRaceTemplate *template;
	g_autofree gchar *text = NULL;

	template = lf_chargen_get_race_template(s->chargen, race);
	if (template == NULL)
		return;
	text = lf_chargen_data_record_text(s->chargen, template->description_record);
	play_clip(s, template->clip);
	s->pending_race = race;
	s->confirm = CG_CONFIRM_RACE;
	g_free(s->confirm_text);
	s->confirm_text = text != NULL ? g_strdup(text)
	                : g_strdup_printf("%s.  Is this your race?", template->name);
}

/* CreateCharClassSelect: the class description and Yes / No */
static void
confirm_class(
	CgState *s,
	gint     class_index
){
	GPtrArray *classes;
	LfCareer *career;
	g_autofree gchar *text = NULL;

	classes = lf_chargen_get_classes(s->chargen);
	career = classes != NULL && (guint)class_index < classes->len
	         ? (LfCareer *)g_ptr_array_index(classes, class_index) : NULL;
	if (career == NULL)
		return;
	text = lf_chargen_data_record_text(s->chargen, LF_CHARGEN_TEXT_CLASS_DESCRIPTION + class_index);
	s->pending_class = class_index;
	s->confirm = CG_CONFIRM_CLASS;
	g_free(s->confirm_text);
	s->confirm_text = text != NULL ? g_strdup(text)
	                : g_strdup_printf("%s.  Is this your class?", career->name);
}

/*
 * confirm_suggested:
 * CreateCharClassQuestions.EndQuestions: the suggested class's
 * description as a Yes / No box.  @text is the flow's message; NULL
 * reads the description again (a window installed while it waits).
 */
static void
confirm_suggested(
	CgState     *s,
	const gchar *text
){
	g_autofree gchar *record = NULL;
	gint class_index;

	class_index = lf_chargen_get_suggested_class(s->chargen);
	if (class_index < 0)
		return;
	if (text == NULL)
		record = lf_chargen_data_record_text(s->chargen,
		                                     LF_CHARGEN_TEXT_CLASS_DESCRIPTION + class_index);
	s->confirm = CG_CONFIRM_SUGGESTED;
	g_free(s->confirm_text);
	if (text != NULL)
		s->confirm_text = g_strdup(text);
	else if (record != NULL)
		s->confirm_text = (gchar *)g_steal_pointer(&record);
	else
		s->confirm_text = g_strdup("Do you accept the class the questions suggest?");
}

/* a chargen call failed: show why unless the flow showed a message itself */
static void
refused(
	CgState *s,
	GError  *error
){
	if (s->message == NULL)
		report(s, error);
}

/* the picker's row @row was clicked */
static void
picker_pick(
	CgState *s,
	guint    row
){
	g_autoptr(GError) error = NULL;
	guint index;
	gint value;
	CgPick pick;

	index = s->pick_scroll + row;
	if (index >= s->pick_values->len)
		return;
	value = g_array_index(s->pick_values, gint, index);
	pick = s->pick;
	switch (pick) {
	case CG_PICK_CLASS:
		if (value == -1) {
			close_picker(s);
			if (!lf_chargen_select_class(s->chargen, -1, &error))
				refused(s, error);
		} else {
			confirm_class(s, value);
		}
		break;
	case CG_PICK_SKILL:
		*custom_slot(s->custom, s->pick_slot) = (LfSkill)value;
		close_picker(s);
		break;
	case CG_PICK_ADVANTAGE:
		close_picker(s);
		if (lf_chargen_advantage_option_count((LfChargenAdvantageKind)value) == 0) {
			add_advantage(s, (LfChargenAdvantageKind)value, -1);
		} else {
			guint i;

			open_picker(s, CG_PICK_OPTION,
			            lf_chargen_advantage_label((LfChargenAdvantageKind)value));
			s->pick_slot = value;
			for (i = 0; i < lf_chargen_advantage_option_count((LfChargenAdvantageKind)value); i++)
				picker_add(s, lf_chargen_advantage_option_label((LfChargenAdvantageKind)value,
				                                               (gint)i), (gint)i);
		}
		break;
	case CG_PICK_OPTION:
		{
			gint kind;

			kind = s->pick_slot;
			close_picker(s);
			add_advantage(s, (LfChargenAdvantageKind)kind, value);
		}
		break;
	case CG_PICK_NONE:
	default:
		break;
	}
}

/* the custom class's exit button: everything goes to the flow's checks */
static void
custom_exit(CgState *s)
{
	g_autoptr(LfCareer) career = NULL;
	g_autoptr(GError) error = NULL;

	career = custom_career(s);
	if (!lf_chargen_set_custom_class(s->chargen, career, s->reputation, &error))
		refused(s, error);
}

/* CreateCharReputationWindow.UpdateRep: the nearest 5-pixel step */
static void
reputation_click(
	CgState     *s,
	guint        column,
	LfHookEvent *args
){
	LfUiFrame *rep;
	LfUiRect rect;
	gdouble y;
	gint height;
	gint value;

	rep = lf_ui_manager_get_frame(s->ui, "ChargenWindowReputation");
	if (rep == NULL || args == NULL || !lf_ui_frame_get_rect(rep, &rect) || rect.height <= 0.0f)
		return;
	y = (lf_hook_event_get_double(args, "y", (gdouble)rect.y + 76.0) - (gdouble)rect.y) *
	    189.0 / (gdouble)rect.height;
	/* RoundNearestBarHeight: up when 4 or more pixels past a step, 50 at most */
	height = (gint)(y < 76.0 ? 76.0 - y : y - 76.0);
	height = height % 5 > 3 ? 5 * ((height + 4) / 5) : 5 * (height / 5);
	height = MIN(height, 5 * LF_CHARGEN_CUSTOM_REPUTATION_MAX);
	value = (y < 76.0 ? 1 : -1) * height / 5;
	s->reputation[rep_columns[column]] = value;
}

/* the reputation pane's exit: the balance must be zero (record 303) */
static void
reputation_exit(CgState *s)
{
	g_autofree gchar *text = NULL;
	gint sum;
	guint i;

	sum = 0;
	for (i = 0; i < LF_SOCIAL_GROUP_COUNT; i++)
		sum += s->reputation[i];
	if (sum != 0) {
		text = lf_chargen_data_record_text(s->chargen, LF_CHARGEN_TEXT_BALANCE_ZERO);
		show_message(s, text != NULL ? text : "The reputation adjustments must balance to zero.");
		return;
	}
	s->rep_open = FALSE;
}

/* the custom class's spinner, free edit: 10 .. 75, the pool may go negative */
static void
custom_spin(
	CgState  *s,
	gboolean  up
){
	gint *value;

	value = &s->custom->attributes[s->custom_stat];
	if (up && *value < LF_CHARGEN_CUSTOM_ATTRIBUTE_MAX) {
		(*value)++;
		s->custom_pool--;
	} else if (!up && *value > LF_CHARGEN_CUSTOM_ATTRIBUTE_MIN) {
		(*value)--;
		s->custom_pool++;
	}
}

/* the name typed into the summary's field, applied */
static gboolean
commit_summary_name(CgState *s)
{
	g_autoptr(GError) error = NULL;
	LfCharacterDocument *doc;

	doc = lf_chargen_get_document(s->chargen);
	s->typing = FALSE;
	if (g_strcmp0(s->typed->str, doc->name) == 0)
		return TRUE;
	if (!lf_chargen_set_name(s->chargen, s->typed->str, &error)) {
		g_string_assign(s->typed, doc->name != NULL ? doc->name : "");
		refused(s, error);
		return FALSE;
	}
	return TRUE;
}

/* one id of the shared stats / skills / reflex / face controls */
static void
rollout_action(
	CgState *s,
	gint     id,
	GError **error
){
	gboolean summary;
	gint stat0;
	gint skill0;
	gint left0;
	gint right0;
	guint slot;
	LfSkill skill;

	summary = lf_chargen_get_step(s->chargen) == LF_CHARGEN_STEP_SUMMARY;
	stat0 = summary ? ID_SUMMARY_STAT0 : ID_STATS_STAT0;
	skill0 = summary ? ID_SUMMARY_SKILL0 : ID_SKILLS_SKILL0;
	left0 = summary ? ID_SUMMARY_LEFT0 : ID_SKILLS_LEFT0;
	right0 = summary ? ID_SUMMARY_RIGHT0 : ID_SKILLS_RIGHT0;

	if (id >= stat0 && id < stat0 + LF_ATTRIBUTE_COUNT) {
		s->stat = id - stat0;
	} else if (id == ID_STATS_UP || id == ID_SUMMARY_UP) {
		lf_chargen_add_attribute_points(s->chargen, (LfAttribute)s->stat, 1, error);
	} else if (id == ID_STATS_DOWN || id == ID_SUMMARY_DOWN) {
		lf_chargen_add_attribute_points(s->chargen, (LfAttribute)s->stat, -1, error);
	} else if (id >= skill0 && id < skill0 + 12) {
		slot = (guint)(id - skill0);
		s->skill[slot_group(slot)] = (gint)(slot - group_first(slot_group(slot)));
	} else if ((id >= left0 && id < left0 + LF_CHARGEN_GROUP_COUNT) ||
	           (id >= right0 && id < right0 + LF_CHARGEN_GROUP_COUNT)) {
		gboolean right;
		guint group;

		right = id >= right0;
		group = (guint)(id - (right ? right0 : left0));
		skill = career_slot(lf_chargen_get_document(s->chargen)->career,
		                    group_first(group) + (guint)s->skill[group]);
		lf_chargen_add_skill_points(s->chargen, skill, right ? 1 : -1, error);
	}
}

/*
 * cg_action:
 * Every click of the windows.  Overlays are modal: the message box
 * first, then the yes/no box, the picker, the custom class's panes.
 */
static void
cg_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	CgState *s;
	LfChargen *chargen;
	LfCharacterDocument *doc;
	LfRace race;

	s = state_of(w);
	if (s == NULL)
		return;
	chargen = (LfChargen *)g_object_ref(s->chargen);
	doc = lf_chargen_get_document(chargen);

	/* --- modal overlays --- */
	if (s->message != NULL) {
		if (id == ID_MESSAGE)
			g_clear_pointer(&s->message, g_free);
		goto done;
	}
	if (s->confirm != CG_CONFIRM_NONE) {
		CgConfirm confirm;

		if (id != ID_CONFIRM_YES && id != ID_CONFIRM_NO)
			goto done;
		confirm = s->confirm;
		s->confirm = CG_CONFIRM_NONE;
		if (id == ID_CONFIRM_YES && confirm == CG_CONFIRM_RACE) {
			if (!lf_chargen_select_race(chargen, s->pending_race, &error))
				refused(s, error);
		} else if (id == ID_CONFIRM_YES && confirm == CG_CONFIRM_CLASS) {
			close_picker(s);
			if (!lf_chargen_select_class(chargen, s->pending_class, &error))
				refused(s, error);
		} else if (confirm == CG_CONFIRM_SUGGESTED) {
			/* "No" turns the class down: the class list follows */
			if (!lf_chargen_confirm_suggested_class(chargen, id == ID_CONFIRM_YES, &error))
				refused(s, error);
		}
		goto done;
	}
	if (s->path_open) {
		/* M11 (U11.4): the path page is modal over the summary */
		if (id == ID_PATH_LEVELING && option_on(s, "progression-leveling-choice"))
			s->path_leveling = s->path_leveling == LF_LEVELING_MODE_CLASSIC
			                   ? LF_LEVELING_MODE_REMASTERED : LF_LEVELING_MODE_CLASSIC;
		else if (id == ID_PATH_SCHOOL && option_on(s, "progression-specialisations"))
			s->path_school = (LfSpecialisation)(((gint)s->path_school + 1) %
			                                    (LF_SPECIALISATION_THAUMATURGY + 1));
		else if (id == ID_PATH_OK) {
			if (!lf_chargen_set_path(chargen, s->path_leveling, s->path_school, &error))
				refused(s, error);
			else
				s->path_open = FALSE;
		}
		goto done;
	}
	if (s->pick != CG_PICK_NONE) {
		if (id >= ID_PICK_ROW0 && id < ID_PICK_ROW0 + CG_PICKER_ROWS)
			picker_pick(s, (guint)(id - ID_PICK_ROW0));
		else if (id == ID_PICK_UP && s->pick_scroll > 0)
			s->pick_scroll--;
		else if (id == ID_PICK_DOWN && s->pick_scroll + CG_PICKER_ROWS < s->pick_labels->len)
			s->pick_scroll++;
		else if (id == ID_PICK_CANCEL && s->pick != CG_PICK_CLASS)
			close_picker(s);
		goto done;
	}
	if (s->adv_open && (id < ID_ADV_ADD || id > ID_ADV_ITEM0 + LF_CHARGEN_CUSTOM_ITEMS_MAX))
		goto done;
	if (s->rep_open && (id < ID_REP_BAR0 || id > ID_REP_EXIT))
		goto done;

	/* --- the panes --- */
	switch (id) {
	case ID_RACE_MAP:
		race = race_at(s, args);
		if (race != LF_RACE_NONE)
			confirm_race(s, race);
		break;
	case ID_GENDER_MALE:
	case ID_GENDER_FEMALE:
		if (!lf_chargen_select_gender(chargen, id == ID_GENDER_MALE ? LF_MOBILE_GENDER_MALE
		                                                            : LF_MOBILE_GENDER_FEMALE,
		                              &error))
			refused(s, error);
		break;
	case ID_METHOD_LIST:
	case ID_METHOD_GENERATE:
		if (!lf_chargen_choose_class_method(chargen, id == ID_METHOD_GENERATE, &error))
			refused(s, error);
		break;
	case ID_QUESTION_UP:
		if (s->question_scroll > 0)
			s->question_scroll--;
		break;
	case ID_QUESTION_DOWN:
		s->question_scroll++;
		break;
	case ID_CUSTOM_UP:
	case ID_CUSTOM_DOWN:
		custom_spin(s, id == ID_CUSTOM_UP);
		break;
	case ID_CUSTOM_HP_UP:
		if (s->custom->hit_points_per_level < LF_CHARGEN_CUSTOM_HP_MAX)
			s->custom->hit_points_per_level++;
		break;
	case ID_CUSTOM_HP_DOWN:
		if (s->custom->hit_points_per_level > LF_CHARGEN_CUSTOM_HP_MIN)
			s->custom->hit_points_per_level--;
		break;
	case ID_CUSTOM_HELP:
		{
			g_autofree gchar *text = NULL;

			text = lf_chargen_data_record_text(chargen, LF_CHARGEN_TEXT_CUSTOM_HELP);
			g_free(s->message);
			s->message = g_strdup(text != NULL ? text :
				"Name the class, pick its skills, spread the attribute points and keep the "
				"dagger out of the red.");
		}
		break;
	case ID_CUSTOM_ADVANTAGES:
	case ID_CUSTOM_DISADVANTAGES:
		s->adv_open = TRUE;
		s->adv_disadvantages = id == ID_CUSTOM_DISADVANTAGES;
		break;
	case ID_CUSTOM_REPUTATION:
		s->rep_open = TRUE;
		break;
	case ID_CUSTOM_EXIT:
		custom_exit(s);
		break;
	case ID_CUSTOM_NAME:
	case ID_NAME_FIELD:
	case ID_SUMMARY_NAME:
		lf_ui_manager_set_focus(s->ui, lf_ui_manager_get_frame(s->ui,
			id == ID_CUSTOM_NAME ? "ChargenWindowCustomClassName" :
			id == ID_NAME_FIELD ? "ChargenWindowNameField" : "ChargenWindowSummaryName"));
		s->typing = id == ID_SUMMARY_NAME;
		break;
	case ID_ADV_ADD:
		open_advantage_picker(s);
		break;
	case ID_ADV_EXIT:
		s->adv_open = FALSE;
		break;
	case ID_REP_EXIT:
		reputation_exit(s);
		break;
	case ID_BIO_RANDOM:
	case ID_BIO_QUESTIONS:
		if (!lf_chargen_choose_biography_method(chargen, id == ID_BIO_QUESTIONS, &error))
			refused(s, error);
		break;
	case ID_NAME_RANDOM:
		name = lf_chargen_random_name(chargen);
		if (name != NULL)
			g_string_assign(s->typed, name);
		break;
	case ID_NAME_OK:
		if (!lf_chargen_set_name(chargen, s->typed->str, &error))
			refused(s, error);
		break;
	case ID_FACE_PREV:
	case ID_FACE_NEXT:
		s->face = (s->face + (id == ID_FACE_NEXT ? 1 : LF_CHARGEN_FACE_COUNT - 1)) %
		          LF_CHARGEN_FACE_COUNT;
		break;
	case ID_FACE_OK:
		if (!lf_chargen_set_face(chargen, s->face, &error))
			refused(s, error);
		else
			play_named(s, "dice-roll");
		break;
	case ID_STATS_REROLL:
		if (!lf_chargen_reroll_attributes(chargen, &error))
			refused(s, error);
		else
			play_named(s, "dice-roll");
		break;
	case ID_STATS_SAVE:
		lf_chargen_save_roll(chargen, NULL);
		break;
	case ID_STATS_LOAD:
		lf_chargen_load_roll(chargen, NULL);
		break;
	case ID_STATS_OK:
	case ID_SKILLS_OK:
		if (!lf_chargen_next(chargen, &error))
			refused(s, error);
		break;
	case ID_REFLEX_OK:
		if (!lf_chargen_select_reflexes(chargen, s->reflex, &error))
			refused(s, error);
		else if (lf_chargen_get_step(chargen) == LF_CHARGEN_STEP_SUMMARY &&
		         lf_chargen_has_path_page(chargen))
			open_path(s);
		break;
	case ID_SUMMARY_PATH:
		if (lf_chargen_has_path_page(chargen))
			open_path(s);
		break;
	case ID_SUMMARY_FACE_PREV:
	case ID_SUMMARY_FACE_NEXT:
		if (!lf_chargen_set_face(chargen, (doc->face_index + (id == ID_SUMMARY_FACE_NEXT ? 1 :
		                         LF_CHARGEN_FACE_COUNT - 1)) % LF_CHARGEN_FACE_COUNT, &error))
			refused(s, error);
		break;
	case ID_SUMMARY_RESTART:
		lf_chargen_back(chargen);
		break;
	case ID_SUMMARY_OK:
		if (commit_summary_name(s) && !lf_chargen_accept(chargen, &error))
			refused(s, error);
		break;
	default:
		if (id >= ID_RACE_BUTTON0 && id < ID_RACE_BUTTON0 + LF_RACE_COUNT)
			confirm_race(s, (LfRace)(LF_RACE_BRETON + id - ID_RACE_BUTTON0));
		else if (id >= ID_QUESTION_ANSWER0 && id < ID_QUESTION_ANSWER0 + LF_CHARGEN_CLASS_ANSWERS) {
			s->question_scroll = 0;
			if (!lf_chargen_answer_class_question(chargen, (guint)(id - ID_QUESTION_ANSWER0),
			                                      &error))
				refused(s, error);
			else
				play_named(s, "ignite");
		} else if (id >= ID_CUSTOM_STAT0 && id < ID_CUSTOM_STAT0 + LF_ATTRIBUTE_COUNT)
			s->custom_stat = id - ID_CUSTOM_STAT0;
		else if (id >= ID_CUSTOM_SKILL0 && id < ID_CUSTOM_SKILL0 + 12)
			open_skill_picker(s, id - ID_CUSTOM_SKILL0);
		else if (id >= ID_ADV_ITEM0 && id < ID_ADV_ITEM0 + LF_CHARGEN_CUSTOM_ITEMS_MAX) {
			/* the n-th entry of the side shown is removed */
			guint n;
			guint i;

			n = 0;
			for (i = 0; i < s->advantages->len; i++) {
				const LfChargenAdvantage *entry;

				entry = &g_array_index(s->advantages, LfChargenAdvantage, i);
				if (lf_chargen_advantage_is_disadvantage(entry->kind) != s->adv_disadvantages)
					continue;
				if (n++ == (guint)(id - ID_ADV_ITEM0)) {
					g_array_remove_index(s->advantages, i);
					break;
				}
			}
		} else if (id >= ID_REP_BAR0 && id < ID_REP_BAR0 + LF_SOCIAL_GROUP_COUNT)
			reputation_click(s, (guint)(id - ID_REP_BAR0), args);
		else if (id >= ID_BIO_ANSWER0 && id < ID_BIO_ANSWER0 + LF_CHARGEN_BIOGRAPHY_ANSWERS) {
			if (!lf_chargen_answer_biography_question(chargen, (guint)(id - ID_BIO_ANSWER0),
			                                          &error))
				refused(s, error);
		} else if (id >= ID_REFLEX_ROW0 && id < ID_REFLEX_ROW0 + 5)
			s->reflex = (LfReflexes)(id - ID_REFLEX_ROW0);
		else if (id >= ID_SUMMARY_REFLEX0 && id < ID_SUMMARY_REFLEX0 + 5) {
			if (!lf_chargen_select_reflexes(chargen, (LfReflexes)(id - ID_SUMMARY_REFLEX0),
			                                &error))
				refused(s, error);
		} else {
			rollout_action(s, id, &error);
			if (error != NULL)
				g_debug("chargen windows: %s", error->message);
		}
		break;
	}

done:
	/* the flow may have finished (and the front end uninstalled us) */
	if (state_of(w) == s)
		cg_refresh(s);
	g_object_unref(chargen);
}

/* ------------------------------------------------------------------ */
/* keys                                                                */
/* ------------------------------------------------------------------ */

/*
 * typed_char:
 * The character a key name stands for while typing a name: a single
 * letter (capital at the start of a word, small inside one: key names
 * carry no shift state), a digit or punctuation as named, Space, Minus,
 * Apostrophe, Period; 0 for anything else.
 */
static gunichar
typed_char(
	const gchar *key,
	GString     *typed
){
	gunichar c;

	if (g_ascii_strcasecmp(key, "Space") == 0)
		return ' ';
	if (g_ascii_strcasecmp(key, "Minus") == 0)
		return '-';
	if (g_ascii_strcasecmp(key, "Apostrophe") == 0)
		return '\'';
	if (g_ascii_strcasecmp(key, "Period") == 0)
		return '.';
	if (g_utf8_strlen(key, -1) != 1)
		return 0;
	c = g_utf8_get_char(key);
	if (!g_unichar_isprint(c))
		return 0;
	if (g_unichar_isalpha(c)) {
		gboolean word_start;

		word_start = typed->len == 0 || typed->str[typed->len - 1] == ' ' ||
		             typed->str[typed->len - 1] == '-';
		c = word_start ? g_unichar_toupper(c) : g_unichar_tolower(c);
	}
	return c;
}

/* typing into @typed; TRUE when the key was text editing */
static gboolean
edit_text(
	GString     *typed,
	const gchar *key,
	glong        max_length
){
	gunichar c;

	if (g_ascii_strcasecmp(key, "Backspace") == 0) {
		if (typed->len > 0) {
			const gchar *last;

			last = g_utf8_find_prev_char(typed->str, typed->str + typed->len);
			g_string_truncate(typed, last != NULL ? (gsize)(last - typed->str) : 0);
		}
		return TRUE;
	}
	c = typed_char(key, typed);
	if (c == 0)
		return FALSE;
	if (g_utf8_strlen(typed->str, -1) < max_length)
		g_string_append_unichar(typed, c);
	return TRUE;
}

static gboolean
is_key(
	const gchar *key,
	const gchar *name
){
	return g_ascii_strcasecmp(key, name) == 0;
}

/*
 * cg_key:
 * Escape closes the top overlay or goes back a step; Enter accepts the
 * step's OK; letters answer the questionnaires and type names.
 */
static void
cg_key(
	CgState     *s,
	const gchar *key
){
	g_autoptr(GError) error = NULL;
	LfChargenStep step;
	gboolean enter;

	enter = is_key(key, "Enter") || is_key(key, "Return");
	step = lf_chargen_get_step(s->chargen);

	/* --- overlays first --- */
	if (s->message != NULL) {
		if (enter || is_key(key, "Escape") || is_key(key, "Space"))
			g_clear_pointer(&s->message, g_free);
		return;
	}
	if (s->confirm != CG_CONFIRM_NONE) {
		if (is_key(key, "Y") || enter)
			cg_action(s->w, ID_CONFIRM_YES, NULL);
		else if (is_key(key, "N") || is_key(key, "Escape"))
			cg_action(s->w, ID_CONFIRM_NO, NULL);
		return;
	}
	if (s->path_open) {
		if (enter || is_key(key, "Escape"))
			cg_action(s->w, ID_PATH_OK, NULL);
		return;
	}
	if (s->pick != CG_PICK_NONE) {
		if (is_key(key, "Escape") && s->pick != CG_PICK_CLASS)
			close_picker(s);
		else if (is_key(key, "Escape"))
			lf_chargen_back(s->chargen);
		else if (is_key(key, "Up"))
			cg_action(s->w, ID_PICK_UP, NULL);
		else if (is_key(key, "Down"))
			cg_action(s->w, ID_PICK_DOWN, NULL);
		return;
	}
	if (s->adv_open || s->rep_open) {
		if (is_key(key, "Escape") && s->adv_open)
			s->adv_open = FALSE;
		else if (is_key(key, "Escape"))
			reputation_exit(s);
		return;
	}

	/* --- the step's own keys --- */
	switch (step) {
	case LF_CHARGEN_STEP_GENDER:
		if (is_key(key, "M"))
			cg_action(s->w, ID_GENDER_MALE, NULL);
		else if (is_key(key, "F"))
			cg_action(s->w, ID_GENDER_FEMALE, NULL);
		break;
	case LF_CHARGEN_STEP_CLASS_QUESTIONS:
		if (is_key(key, "A") || is_key(key, "B") || is_key(key, "C"))
			cg_action(s->w, ID_QUESTION_ANSWER0 + (g_ascii_toupper(key[0]) - 'A'), NULL);
		else if (is_key(key, "Up"))
			cg_action(s->w, ID_QUESTION_UP, NULL);
		else if (is_key(key, "Down"))
			cg_action(s->w, ID_QUESTION_DOWN, NULL);
		break;
	case LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS:
		if (strlen(key) == 1 && g_ascii_toupper(key[0]) >= 'A' &&
		    g_ascii_toupper(key[0]) < 'A' + LF_CHARGEN_BIOGRAPHY_ANSWERS)
			cg_action(s->w, ID_BIO_ANSWER0 + (g_ascii_toupper(key[0]) - 'A'), NULL);
		break;
	case LF_CHARGEN_STEP_CUSTOM_CLASS:
		if (enter)
			cg_action(s->w, ID_CUSTOM_EXIT, NULL);
		else if (!is_key(key, "Escape"))
			edit_text(s->custom_name, key, LF_CHARGEN_CUSTOM_NAME_MAX);
		break;
	case LF_CHARGEN_STEP_NAME:
		if (enter)
			cg_action(s->w, ID_NAME_OK, NULL);
		else if (!is_key(key, "Escape"))
			edit_text(s->typed, key, LF_CHARGEN_MAX_NAME_LENGTH);
		break;
	case LF_CHARGEN_STEP_SUMMARY:
		if (s->typing && !is_key(key, "Escape")) {
			if (enter)
				commit_summary_name(s);
			else
				edit_text(s->typed, key, LF_CHARGEN_MAX_NAME_LENGTH);
			break;
		}
		if (enter)
			cg_action(s->w, ID_SUMMARY_OK, NULL);
		break;
	case LF_CHARGEN_STEP_FACE:
		if (enter)
			cg_action(s->w, ID_FACE_OK, NULL);
		else if (is_key(key, "Left"))
			cg_action(s->w, ID_FACE_PREV, NULL);
		else if (is_key(key, "Right"))
			cg_action(s->w, ID_FACE_NEXT, NULL);
		break;
	case LF_CHARGEN_STEP_BONUS_STATS:
	case LF_CHARGEN_STEP_BONUS_SKILLS:
		if (enter)
			cg_action(s->w, step == LF_CHARGEN_STEP_BONUS_STATS ? ID_STATS_OK : ID_SKILLS_OK, NULL);
		break;
	case LF_CHARGEN_STEP_REFLEXES:
		if (enter)
			cg_action(s->w, ID_REFLEX_OK, NULL);
		break;
	case LF_CHARGEN_STEP_RACE:
	case LF_CHARGEN_STEP_CLASS_METHOD:
	case LF_CHARGEN_STEP_CLASS_LIST:
	case LF_CHARGEN_STEP_BIOGRAPHY_METHOD:
	case LF_CHARGEN_STEP_DONE:
	default:
		break;
	}
	if (is_key(key, "Escape") && lf_chargen_get_step(s->chargen) == step)
		lf_chargen_back(s->chargen);
}

static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	CgState *s;
	const gchar *key;

	(void)frame;
	(void)slot;
	s = state_of((LfUiWindows *)user_data);
	key = args != NULL ? lf_hook_event_get_string(args, "key") : NULL;
	if (s == NULL || key == NULL)
		return;
	g_object_ref(s->chargen);
	{
		LfChargen *chargen;
		LfUiWindows *w;

		chargen = s->chargen;
		w = (LfUiWindows *)user_data;
		cg_key(s, key);
		if (state_of(w) == s)
			cg_refresh(s);
		g_object_unref(chargen);
	}
}

/* ------------------------------------------------------------------ */
/* following the flow                                                  */
/* ------------------------------------------------------------------ */

/* the keyboard goes to the step's pane (or its text field) */
static void
focus_step(CgState *s)
{
	g_autofree gchar *name = NULL;
	LfChargenStep step;

	step = lf_chargen_get_step(s->chargen);
	if (step == LF_CHARGEN_STEP_NAME)
		name = g_strdup("ChargenWindowNameField");
	else if (step == LF_CHARGEN_STEP_CUSTOM_CLASS)
		name = g_strdup("ChargenWindowCustomClassName");
	else if ((guint)step < G_N_ELEMENTS(step_art))
		name = pane_name(step);
	if (name != NULL)
		lf_ui_manager_set_focus(s->ui, lf_ui_manager_get_frame(s->ui, name));
}

/* the view state a step starts with */
static void
enter_step(CgState *s)
{
	LfCharacterDocument *doc;

	doc = lf_chargen_get_document(s->chargen);
	s->confirm = CG_CONFIRM_NONE;
	/*
	 * A message box belongs to the step it was shown in: the flow emits
	 * the notes that announce a step (the reputation change, "choose a
	 * class") after the step changed, so they come after this.
	 */
	g_clear_pointer(&s->message, g_free);
	close_picker(s);
	switch (lf_chargen_get_step(s->chargen)) {
	case LF_CHARGEN_STEP_RACE:
		s->pending_race = LF_RACE_NONE;
		break;
	case LF_CHARGEN_STEP_CLASS_LIST:
		open_class_picker(s);
		break;
	case LF_CHARGEN_STEP_CLASS_QUESTIONS:
		s->question_scroll = 0;
		confirm_suggested(s, NULL);
		break;
	case LF_CHARGEN_STEP_CUSTOM_CLASS:
		reset_custom(s);
		break;
	case LF_CHARGEN_STEP_NAME:
	case LF_CHARGEN_STEP_SUMMARY:
		g_string_assign(s->typed, doc->name != NULL ? doc->name : "");
		s->typing = FALSE;
		break;
	case LF_CHARGEN_STEP_FACE:
		s->face = doc->face_index;
		break;
	case LF_CHARGEN_STEP_BONUS_STATS:
		s->stat = 0;
		break;
	case LF_CHARGEN_STEP_BONUS_SKILLS:
		memset(s->skill, 0, sizeof(s->skill));
		break;
	case LF_CHARGEN_STEP_REFLEXES:
		s->reflex = doc->reflexes;
		break;
	case LF_CHARGEN_STEP_GENDER:
	case LF_CHARGEN_STEP_CLASS_METHOD:
	case LF_CHARGEN_STEP_BIOGRAPHY_METHOD:
	case LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS:
	case LF_CHARGEN_STEP_DONE:
	default:
		break;
	}
}

static void
on_step_changed(
	LfChargen     *chargen,
	LfChargenStep  step,
	gpointer       user_data
){
	CgState *s;

	(void)chargen;
	(void)step;
	s = (CgState *)user_data;
	enter_step(s);
	cg_refresh(s);
	focus_step(s);
}

static void
on_message(
	LfChargen   *chargen,
	const gchar *text,
	gpointer     user_data
){
	CgState *s;

	s = (CgState *)user_data;
	/* the questionnaire's suggestion is a question: Yes / No */
	if (lf_chargen_get_suggested_class(chargen) >= 0 && s->confirm == CG_CONFIRM_NONE) {
		confirm_suggested(s, text);
		cg_refresh(s);
		return;
	}
	show_message(s, text);
}

/* ------------------------------------------------------------------ */
/* install / uninstall                                                 */
/* ------------------------------------------------------------------ */

static void
cg_state_free(gpointer data)
{
	CgState *s;

	s = (CgState *)data;
	if (s->step_id != 0)
		g_signal_handler_disconnect(s->chargen, s->step_id);
	if (s->message_id != 0)
		g_signal_handler_disconnect(s->chargen, s->message_id);
	g_clear_object(&s->chargen);
	lf_ui_windows_state_unref(s->w);
	g_clear_pointer(&s->race_map, g_bytes_unref);
	g_free(s->message);
	g_free(s->confirm_text);
	g_ptr_array_unref(s->pick_labels);
	g_array_unref(s->pick_values);
	g_free(s->pick_title);
	g_clear_pointer(&s->custom, lf_career_unref);
	g_string_free(s->custom_name, TRUE);
	g_array_unref(s->advantages);
	g_string_free(s->typed, TRUE);
	g_free(s);
}

/* TAMRIEL2.IMG's indices: the race map (NULL without the file) */
static void
load_race_map(
	CgState   *s,
	LfSession *session
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;

	if (session == NULL || lf_session_get_vfs(session) == NULL)
		return;
	bytes = lf_vfs_map_arena2(lf_session_get_vfs(session), "TAMRIEL2.IMG", NULL);
	if (bytes == NULL)
		return;
	img = lf_img_file_new_from_bytes(bytes, "TAMRIEL2.IMG", NULL);
	image = img != NULL ? lf_img_file_get_image(img) : NULL;
	if (image == NULL)
		return;
	s->map_width = lf_indexed_image_get_width(image);
	s->map_height = lf_indexed_image_get_height(image);
	if (s->map_width == 0 || s->map_height == 0)
		return;
	s->race_map = g_bytes_ref(lf_indexed_image_get_pixels(image));
}

/*
 * lf_chargen_windows_install:
 * The state hangs on the manager before the frames exist (their clicks
 * look it up); a failed build removes both again.
 */
LfUiFrame *
lf_chargen_windows_install(
	LfUiManager  *ui,
	LfChargen    *chargen,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfSession *session;
	CgState *s;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_CHARGEN(chargen), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_CHARGEN_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the creation windows (%s) already exist",
		            LF_UI_CHARGEN_WINDOW_NAME);
		return NULL;
	}
	session = lf_chargen_get_session(chargen);
	w = lf_ui_windows_state_ensure(ui, session);

	/* --- the view state --- */
	s = g_new0(CgState, 1);
	s->ui = ui;
	s->w = lf_ui_windows_state_ref(w);
	s->chargen = (LfChargen *)g_object_ref(chargen);
	s->pick_labels = g_ptr_array_new_with_free_func(g_free);
	s->pick_values = g_array_new(FALSE, FALSE, sizeof(gint));
	s->custom_name = g_string_new(NULL);
	s->advantages = g_array_new(FALSE, FALSE, sizeof(LfChargenAdvantage));
	s->typed = g_string_new(NULL);
	s->pending_race = LF_RACE_NONE;
	s->pending_class = -1;
	s->custom = lf_chargen_custom_career_new();
	s->reflex = LF_REFLEXES_AVERAGE;
	if (!lf_chargen_ensure_data(chargen, &local)) {
		g_debug("chargen windows: %s", local->message);
		g_clear_error(&local);
	}
	load_race_map(s, session);
	g_object_set_data_full(G_OBJECT(ui), CG_STATE_KEY, s, cg_state_free);

	/* --- the frames --- */
	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_CHARGEN_WINDOW_NAME, 1.0f, &panel, &local);
	if (panel != NULL) {
		build_race(s, panel, &local);
		build_gender(s, panel, &local);
		build_method(s, panel, LF_CHARGEN_STEP_CLASS_METHOD, &local);
		build_class_questions(s, panel, &local);
		build_class_list(s, panel, &local);
		build_custom(s, panel, &local);
		build_method(s, panel, LF_CHARGEN_STEP_BIOGRAPHY_METHOD, &local);
		build_biography_questions(s, panel, &local);
		build_name(s, panel, &local);
		build_face(s, panel, &local);
		build_bonus_stats(s, panel, &local);
		build_bonus_skills(s, panel, &local);
		build_reflexes(s, panel, &local);
		build_summary(s, panel, &local);
		build_path(s, panel, &local);
		build_picker(s, panel, &local);
		build_boxes(s, panel, &local);
	}
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_CHARGEN_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), CG_STATE_KEY, NULL);
		g_propagate_error(error, (GError *)g_steal_pointer(&local));
		return NULL;
	}

	/* --- follow the flow --- */
	s->step_id = g_signal_connect(chargen, "step-changed", G_CALLBACK(on_step_changed), s);
	s->message_id = g_signal_connect(chargen, "message", G_CALLBACK(on_message), s);
	enter_step(s);
	cg_refresh(s);
	focus_step(s);
	return root;
}

void
lf_chargen_windows_uninstall(LfUiManager *ui)
{
	LfUiFrame *root;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	root = lf_ui_manager_get_frame(ui, LF_UI_CHARGEN_WINDOW_NAME);
	if (root != NULL)
		lf_ui_manager_destroy_frame(ui, root);
	g_object_set_data(G_OBJECT(ui), CG_STATE_KEY, NULL);
}
