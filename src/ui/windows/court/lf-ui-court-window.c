/*
 * lf-ui-court-window.c - the court window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.6 (m6-crime).  Daggerfall Unity's DaggerfallCourtWindow (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop; original author
 * Allofich) over the user's art: the court (CORT01I0.IMG) with the
 * court's message box at the bottom of the screen, then the prison
 * (PRIS00I0.IMG) with its "days until freedom" counter at (156, 165)
 * counting a day every 0.3 seconds (a click lets the rest pass at once).
 *
 * The steps are HandleCourtLogic's: the guilds' rescue (TEXT.RSC 550
 * Thieves Guild, 551 Dark Brotherhood), the charge (8050, Guilty / Not
 * Guilty), how to convince the court (8064, Debate / Bribe), the verdict
 * (8055 guilty, 8062 free to go, 8063 banished, 8060 executed) and the
 * prison.  The rules are lf-court.c's (lf_court_try_rescue(),
 * lf_court_charge(), lf_court_plead(), lf_court_apply()); the window
 * only shows them.  Texts come from the user's TEXT.RSC with the court
 * macros (%cri the charge, %pen the penalty, %gtp the fine, %dip the
 * prison days, %ltn the legal standing) and then the session's macros;
 * without TEXT.RSC librefall's own wording stands in.  Closing the
 * window before the verdict (Escape) pleads guilty: the court never
 * leaves a charge open.  Opened without a crime (DFU closes at once) the
 * window says so and closes on a click.
 *
 * The view state lives in w->court_state (CourtState).  See
 * docs/crime/court.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/magic/lf-ui-magic-private.h"
#include "crime/lf-crime-private.h"
#include "ui/lf-ui-private.h"

#include <string.h>

#define COURT_ART            "classic:CORT01I0.IMG"
#define PRISON_ART           "classic:PRIS00I0.IMG"
#define COURT_DAYS_X         (156.0f)
#define COURT_DAYS_Y         (165.0f)
#define COURT_BOX_W          (300.0f)
#define COURT_BOX_H          (74.0f)
#define COURT_BOX_Y          (122.0f)
#define COURT_BUTTON_W       (70.0f)
#define COURT_BUTTON_H       (11.0f)
#define COURT_WRAP           (52)
#define COURT_TEXT_TOP       (5.0f)
#define COURT_LINE_H         (8.0f)
#define COURT_BUTTON_GAP     (4.0f)
#define COURT_DAY_SECONDS    (0.3)

/* TEXT.RSC records of the court (DaggerfallCourtWindow's constants) */
#define TEXT_THIEVES_RESCUE  (550)
#define TEXT_DB_RESCUE       (551)
#define TEXT_START           (8050)
#define TEXT_FOUND_GUILTY    (8055)
#define TEXT_EXECUTED        (8060)
#define TEXT_FREE_TO_GO      (8062)
#define TEXT_BANISHED        (8063)
#define TEXT_HOW_CONVINCE    (8064)

/* librefall's wording when TEXT.RSC is missing */
#define FALLBACK_START       "You stand accused of %cri.\nThe penalty for this crime is %pen.\nHow do you plead?"
#define FALLBACK_CONVINCE    "How will you convince the court\nof your innocence?"
#define FALLBACK_GUILTY      "The court finds you guilty.\nYou are sentenced to %pen."
#define FALLBACK_FREE        "The court finds in your favour.\nYou are free to go."
#define FALLBACK_BANISHED    "You are banished from this region.\nDo not return."
#define FALLBACK_EXECUTED    "The court sentences you to death."
#define FALLBACK_THIEVES     "Friends in the Thieves Guild arrange\nyour release before the trial."
#define FALLBACK_DB          "The Dark Brotherhood arranges your\nrelease before the trial."
#define FALLBACK_NO_CHARGE   "You are not charged with any crime."

/* the parts a click acts on */
enum {
	COURT_BUTTON_LEFT,
	COURT_BUTTON_RIGHT,
	COURT_CONTINUE
};

/* where the court is */
typedef enum {
	COURT_STEP_IDLE,
	COURT_STEP_CHARGE,      /* Guilty / Not Guilty */
	COURT_STEP_CONVINCE,    /* Debate / Bribe */
	COURT_STEP_VERDICT,     /* click to continue */
	COURT_STEP_PRISON,      /* the days count down */
	COURT_STEP_SERVICE,     /* M13 (U13.8): prison or community service? */
	COURT_STEP_DONE         /* served: the window closes */
} CourtStep;

/* the window's view state (w->court_state) */
typedef struct {
	CourtStep   step;
	LfCrime     crime;        /* the charge the window was opened with */
	LfSentence  charge;       /* before the plea */
	LfSentence  verdict;      /* after it */
	gboolean    has_verdict;
	gint        days_left;
	gdouble     day_timer;
	gchar      *text;         /* the message shown */
} CourtState;

static void
court_state_free(gpointer data)
{
	CourtState *state;

	state = (CourtState *)data;
	g_free(state->text);
	g_free(state);
}

static CourtState *
court_state(LfUiWindows *w)
{
	return (CourtState *)w->court_state;
}

/* ------------------------------------------------------------------ */
/* text                                                                */
/* ------------------------------------------------------------------ */

/* MacroHelper.Penalty: banishment, execution, or the fine and the days */
static gchar *
penalty_text(const LfSentence *sentence)
{
	switch (sentence->punishment) {
	case LF_PUNISHMENT_BANISHMENT:
		return g_strdup("banishment");
	case LF_PUNISHMENT_EXECUTION:
		return g_strdup("execution");
	case LF_PUNISHMENT_NONE:
	case LF_PUNISHMENT_FINE:
	case LF_PUNISHMENT_PRISON:
	default:
		if (sentence->days > 0 && sentence->fine > 0)
			return g_strdup_printf("a fine of %d gold pieces and %d days in prison",
			                       sentence->fine, sentence->days);
		if (sentence->days > 0)
			return g_strdup_printf("%d days in prison", sentence->days);
		return g_strdup_printf("a fine of %d gold pieces", sentence->fine);
	}
}

/* replaces every @macro of @text */
static gchar *
replace_all(
	gchar       *text,
	const gchar *macro,
	const gchar *value
){
	g_auto(GStrv) parts = NULL;
	gchar *joined;

	if (text == NULL || strstr(text, macro) == NULL)
		return text;
	parts = g_strsplit(text, macro, -1);
	joined = g_strjoinv(value, parts);
	g_free(text);
	return joined;
}

/* appends @words (one line's) to @out, wrapping at @width characters */
static void
wrap_words(
	GString     *out,
	const gchar *line,
	gint         width,
	gint        *column
){
	g_auto(GStrv) words = NULL;
	guint j;

	words = g_strsplit(line, " ", -1);
	for (j = 0; words[j] != NULL; j++) {
		gint len;

		len = (gint)strlen(words[j]);
		if (len == 0)
			continue;
		if (*column > 0 && *column + 1 + len > width) {
			g_string_append_c(out, '\n');
			*column = 0;
		} else if (*column > 0) {
			g_string_append_c(out, ' ');
			(*column)++;
		}
		g_string_append(out, words[j]);
		*column += len;
	}
}

/*
 * wrap_text:
 * A record's own lines are kept when every one fits @width characters
 * (the court's texts are laid out for its box).  When a macro made one
 * too long (%pen expands to a whole clause), each paragraph (lines up to
 * a blank one) is joined and wrapped again on spaces: wrapping the long
 * line alone left a stub of a word or two on a line of its own.
 */
static gchar *
wrap_text(
	const gchar *text,
	gint         width
){
	g_auto(GStrv) lines = NULL;
	GString *out;
	gboolean fits;
	gint column;
	guint i;

	lines = g_strsplit(text != NULL ? text : "", "\n", -1);
	fits = TRUE;
	for (i = 0; lines[i] != NULL; i++) {
		g_strstrip(lines[i]);
		if (g_utf8_strlen(lines[i], -1) > width)
			fits = FALSE;
	}
	if (fits)
		return g_strjoinv("\n", lines);

	out = g_string_new(NULL);
	column = 0;
	for (i = 0; lines[i] != NULL; i++) {
		/* a blank line ends the paragraph and stays */
		if (lines[i][0] == '\0') {
			g_string_append(out, column > 0 ? "\n\n" : "\n");
			column = 0;
			continue;
		}
		wrap_words(out, lines[i], width, &column);
	}
	return g_string_free(out, FALSE);
}

/*
 * court_text:
 * A record with the court's macros (from @sentence), then the session's
 * macros, wrapped for the message box.
 */
static gchar *
court_text(
	LfUiWindows      *w,
	gint              record,
	const gchar      *fallback,
	const LfSentence *sentence
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *penalty = NULL;
	g_autofree gchar *fine = NULL;
	g_autofree gchar *days = NULL;
	g_autofree gchar *expanded = NULL;
	LfCrimeSystem *crime;
	gchar *text;
	gint legal;

	text = lf_ui_magic_text_record(w, record, fallback);
	session = lf_ui_windows_get_session(w);
	penalty = penalty_text(sentence);
	fine = g_strdup_printf("%d", sentence->fine);
	days = g_strdup_printf("%d", sentence->days);
	crime = session != NULL ? lf_session_get_crime(session) : NULL;
	legal = crime != NULL ? lf_crime_system_get_legal_reputation(crime, sentence->region) : 0;
	text = replace_all(text, "%cri", lf_crime_get_name(sentence->crime));
	text = replace_all(text, "%pen", penalty);
	text = replace_all(text, "%gtp", fine);
	text = replace_all(text, "%dip", days);
	text = replace_all(text, "%ltn", lf_crime_get_legal_term(legal));
	if (session != NULL && lf_session_get_macros(session) != NULL) {
		expanded = lf_macros_expand(lf_session_get_macros(session), text, NULL);
		if (expanded != NULL) {
			g_free(text);
			text = g_steal_pointer(&expanded);
		}
	}
	expanded = wrap_text(text, COURT_WRAP);
	g_free(text);
	return g_steal_pointer(&expanded);
}

/* ------------------------------------------------------------------ */
/* view                                                                */
/* ------------------------------------------------------------------ */

/* sizes a part to its art when the skin knows it */
static void
fit_art(
	LfUiWindows *w,
	const gchar *name,
	const gchar *source
){
	LfUiFrame *frame;
	guint width;
	guint height;

	frame = lf_ui_win_get(w, name, LF_TYPE_UI_TEXTURE);
	if (frame != NULL && lf_ui_win_image_size(w, source, &width, &height) && width > 0 && height > 0)
		lf_ui_frame_set_size(frame, (gfloat)width, (gfloat)height);
}

/* sets a button's caption */
static void
set_button(
	LfUiWindows *w,
	const gchar *name,
	const gchar *caption
){
	LfUiFrame *button;

	button = lf_ui_win_get(w, name, LF_TYPE_UI_BUTTON);
	if (button == NULL)
		return;
	if (caption == NULL) {
		lf_ui_frame_hide(button);
		return;
	}
	lf_ui_button_set_text(LF_UI_BUTTON(button), caption);
	lf_ui_frame_show(button);
}

/*
 * layout_box:
 * The message box keeps its bottom edge and grows upwards to hold the
 * text, with the buttons in a row of their own under the last line (the
 * charge runs to six or seven lines once %pen is expanded, and the
 * buttons sat on the last one).  The text's height is the skin's
 * measure, else COURT_LINE_H per line (headless runs have no skin).
 */
static void
layout_box(
	LfUiWindows *w,
	const gchar *text,
	gboolean     buttons
){
	LfUiFrame *box;
	LfUiFrame *label;
	gfloat text_w;
	gfloat text_h;
	gfloat height;
	gfloat button_y;
	guint lines;
	guint i;

	box = lf_ui_win_get(w, "CourtWindowMessage", LF_TYPE_UI_TEXTURE);
	if (box == NULL)
		return;
	lines = 0;
	for (i = 0; text != NULL && text[i] != '\0'; i++)
		if (text[i] == '\n')
			lines++;
	if (text != NULL && *text != '\0')
		lines++;
	label = lf_ui_win_get(w, "CourtWindowMessageText", LF_TYPE_UI_FONT_STRING);
	if (label == NULL || !lf_ui_font_string_measure(LF_UI_FONT_STRING(label), &text_w, &text_h))
		text_h = (gfloat)lines * COURT_LINE_H;

	button_y = COURT_TEXT_TOP + text_h + COURT_BUTTON_GAP;
	height = buttons ? button_y + COURT_BUTTON_H + COURT_BUTTON_GAP
	                 : COURT_TEXT_TOP + text_h + COURT_TEXT_TOP;
	height = MAX(height, COURT_BOX_H);
	if (buttons)
		button_y = height - COURT_BUTTON_H - COURT_BUTTON_GAP;
	lf_ui_frame_clear_all_points(box);
	lf_ui_frame_set_point(box, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f,
	                      COURT_BOX_Y + COURT_BOX_H - height);
	lf_ui_frame_set_size(box, COURT_BOX_W, height);
	lf_ui_win_place(lf_ui_win_get(w, "CourtWindowLeft", LF_TYPE_UI_BUTTON),
	                COURT_BOX_W / 2.0f - COURT_BUTTON_W - 8.0f, button_y, COURT_BUTTON_W,
	                COURT_BUTTON_H);
	lf_ui_win_place(lf_ui_win_get(w, "CourtWindowRight", LF_TYPE_UI_BUTTON),
	                COURT_BOX_W / 2.0f + 8.0f, button_y, COURT_BUTTON_W, COURT_BUTTON_H);
}

/* the art, the message, the buttons and the counter of the current step */
static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *count = NULL;
	CourtState *state;
	gboolean prison;
	const gchar *left;
	const gchar *right;

	state = court_state(w);
	if (state == NULL)
		return;
	prison = state->step == COURT_STEP_PRISON;
	lf_ui_win_set_source(w, "CourtWindowImage", prison ? PRISON_ART : COURT_ART);
	fit_art(w, "CourtWindowImage", prison ? PRISON_ART : COURT_ART);

	lf_ui_win_set_shown(w, "CourtWindowMessage", !prison && state->text != NULL);
	lf_ui_win_set_text(w, "CourtWindowMessageText", state->text);
	left = NULL;
	right = NULL;
	if (state->step == COURT_STEP_CHARGE) {
		left = "Guilty";
		right = "Not Guilty";
	} else if (state->step == COURT_STEP_CONVINCE) {
		left = "Debate";
		right = "Bribe";
	}
	set_button(w, "CourtWindowLeft", left);
	set_button(w, "CourtWindowRight", right);
	layout_box(w, state->text, left != NULL);

	if (prison)
		count = g_strdup_printf("Days until freedom: %d", MAX(state->days_left, 0));
	lf_ui_win_set_text(w, "CourtWindowDays", count);
}

/* the message of a step */
static void
set_message(
	CourtState *state,
	gchar      *text
){
	g_free(state->text);
	state->text = text;
}

/* ------------------------------------------------------------------ */
/* the court                                                           */
/* ------------------------------------------------------------------ */

/* serves the verdict and closes the window (unless it is closing) */
static void
finish(
	LfUiWindows *w,
	gboolean     close
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	CourtState *state;

	state = court_state(w);
	if (state == NULL || state->step == COURT_STEP_DONE || state->step == COURT_STEP_IDLE)
		return;
	state->step = COURT_STEP_DONE;
	session = lf_ui_windows_get_session(w);
	if (session != NULL && state->has_verdict &&
	    !lf_court_apply(session, &state->verdict, &error))
		g_message("court: %s", error->message);
	if (close && lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_COURT))
		lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_COURT);
}

/* the verdict's message (DFU states 2, 4, 5 and the free-to-go box) */
static void
show_verdict(LfUiWindows *w)
{
	CourtState *state;
	gint record;
	const gchar *fallback;

	state = court_state(w);
	state->has_verdict = TRUE;
	state->step = COURT_STEP_VERDICT;
	if (state->verdict.rescued_by == LF_GUILD_KIND_DARK_BROTHERHOOD) {
		record = TEXT_DB_RESCUE;
		fallback = FALLBACK_DB;
	} else if (state->verdict.rescued_by != LF_GUILD_KIND_NONE) {
		record = TEXT_THIEVES_RESCUE;
		fallback = FALLBACK_THIEVES;
	} else {
		switch (state->verdict.punishment) {
		case LF_PUNISHMENT_BANISHMENT:
			record = TEXT_BANISHED;
			fallback = FALLBACK_BANISHED;
			break;
		case LF_PUNISHMENT_EXECUTION:
			record = TEXT_EXECUTED;
			fallback = FALLBACK_EXECUTED;
			break;
		case LF_PUNISHMENT_NONE:
			record = TEXT_FREE_TO_GO;
			fallback = FALLBACK_FREE;
			break;
		case LF_PUNISHMENT_FINE:
		case LF_PUNISHMENT_PRISON:
		default:
			record = TEXT_FOUND_GUILTY;
			fallback = FALLBACK_GUILTY;
			break;
		}
	}
	set_message(state, court_text(w, record, fallback, &state->verdict));
}

/* a plea on the charge */
static void
plead(
	LfUiWindows *w,
	LfCourtPlea  plea
){
	g_autoptr(LfSession) session = NULL;
	CourtState *state;

	state = court_state(w);
	session = lf_ui_windows_get_session(w);
	if (session == NULL)
		return;
	lf_court_plead(session, plea, &state->charge, &state->verdict);
	show_verdict(w);
}

/* the prison's days count down */
static void
start_prison(LfUiWindows *w)
{
	CourtState *state;

	state = court_state(w);
	state->step = COURT_STEP_PRISON;
	state->days_left = state->verdict.days;
	state->day_timer = 0.0;
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_COURT))
		refresh(w);
}

/* M13 (U13.8): the answer to the court's offer of community service */
static void
on_service_answered(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfUiWindows *w;
	CourtState *state;
	LfLaw *law;

	w = (LfUiWindows *)user_data;
	state = court_state(w);
	if (state == NULL || state->step != COURT_STEP_SERVICE)
		return;
	session = lf_ui_windows_get_session(w);
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	if (button == 0 && law != NULL) {
		if (lf_law_serve_by_service(law, session, &state->verdict, &error)) {
			/* the law applied the rest of the sentence */
			state->step = COURT_STEP_DONE;
			if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_COURT))
				lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_COURT);
			return;
		}
		g_message("court: community service: %s", error->message);
	}
	start_prison(w);
}

/* M13 (U13.8): with law.community-service the court offers it for prison */
static gboolean
offer_service(LfUiWindows *w)
{
	static const gchar *const buttons[] = { "Serve the town", "Prison", NULL };
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *line = NULL;
	const gchar *lines[2];
	CourtState *state;
	LfLaw *law;

	state = court_state(w);
	session = lf_ui_windows_get_session(w);
	law = session != NULL ? lf_law_get_for_session(session) : NULL;
	if (law == NULL || !lf_law_offers_service(law, &state->verdict))
		return FALSE;
	line = g_strdup_printf("The court allows %d hours of community service in place of %d days "
	                       "in prison.", state->verdict.days * LF_LAW_SERVICE_HOURS_PER_DAY,
	                       state->verdict.days);
	lines[0] = line;
	lines[1] = NULL;
	state->step = COURT_STEP_SERVICE;
	return lf_ui_message_box_show(w->ui, lines, buttons, on_service_answered,
	                              lf_ui_windows_state_ref(w), lf_ui_windows_state_unref);
}

/* after the verdict: the prison (or community service), or out */
static void
continue_after_verdict(LfUiWindows *w)
{
	CourtState *state;

	state = court_state(w);
	if (state->verdict.days > 0 && state->verdict.punishment == LF_PUNISHMENT_PRISON) {
		if (offer_service(w))
			return;
		state->step = COURT_STEP_PRISON;
		state->days_left = state->verdict.days;
		state->day_timer = 0.0;
		return;
	}
	finish(w, TRUE);
}

static void
court_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	CourtState *state;

	(void)args;
	state = court_state(w);
	if (state == NULL)
		return;
	switch (state->step) {
	case COURT_STEP_CHARGE:
		if (id == COURT_BUTTON_LEFT) {
			plead(w, LF_COURT_PLEA_GUILTY);
		} else if (id == COURT_BUTTON_RIGHT) {
			state->step = COURT_STEP_CONVINCE;
			set_message(state, court_text(w, TEXT_HOW_CONVINCE, FALLBACK_CONVINCE, &state->charge));
		}
		break;
	case COURT_STEP_CONVINCE:
		if (id == COURT_BUTTON_LEFT)
			plead(w, LF_COURT_PLEA_NOT_GUILTY_DEBATE);
		else if (id == COURT_BUTTON_RIGHT)
			plead(w, LF_COURT_PLEA_NOT_GUILTY_BRIBE);
		break;
	case COURT_STEP_VERDICT:
		if (id == COURT_CONTINUE)
			continue_after_verdict(w);
		break;
	case COURT_STEP_PRISON:
		/* not in classic: a click lets the remaining days pass */
		if (id == COURT_CONTINUE) {
			state->days_left = 0;
			finish(w, TRUE);
		}
		break;
	case COURT_STEP_IDLE:
	case COURT_STEP_DONE:
	default:
		break;
	}
	if (state->step != COURT_STEP_DONE && lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_COURT))
		refresh(w);
}

/*
 * on_show:
 * HandleCourtLogic's state 0: no crime closes the window; the guilds'
 * rescue, else the charge.
 */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfCrimeSystem *crime;
	LfUiWindows *w;
	CourtState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = court_state(w);
	session = lf_ui_windows_get_session(w);
	crime = session != NULL ? lf_session_get_crime(session) : NULL;
	if (state == NULL) {
		lf_ui_windows_state_unref(w);
		return;
	}
	state->step = COURT_STEP_IDLE;
	state->has_verdict = FALSE;
	state->days_left = 0;
	set_message(state, NULL);
	if (crime == NULL || lf_crime_system_get_crime(crime) == LF_CRIME_NONE) {
		/* DFU closes at once; a note and a click keep the stack simple */
		state->step = COURT_STEP_VERDICT;
		set_message(state, g_strdup(FALLBACK_NO_CHARGE));
		refresh(w);
		lf_ui_windows_state_unref(w);
		return;
	}
	state->crime = lf_crime_system_get_crime(crime);

	if (lf_court_try_rescue(session, &state->verdict)) {
		show_verdict(w);
	} else if (lf_court_charge(session, &state->charge, &error)) {
		state->step = COURT_STEP_CHARGE;
		set_message(state, court_text(w, TEXT_START, FALLBACK_START, &state->charge));
	} else {
		g_message("court: %s", error->message);
		state->step = COURT_STEP_VERDICT;
		set_message(state, g_strdup(FALLBACK_NO_CHARGE));
	}
	refresh(w);
	lf_ui_windows_state_unref(w);
}

/* OnHide: a court left open pleads guilty and serves its sentence */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	CourtState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = court_state(w);
	if (state != NULL && state->step != COURT_STEP_DONE && state->step != COURT_STEP_IDLE) {
		if (state->step == COURT_STEP_CHARGE || state->step == COURT_STEP_CONVINCE) {
			g_autoptr(LfSession) session = NULL;

			session = lf_ui_windows_get_session(w);
			if (session != NULL) {
				lf_court_plead(session, LF_COURT_PLEA_GUILTY, &state->charge, &state->verdict);
				state->has_verdict = TRUE;
			}
		}
		finish(w, FALSE);
	}
	if (state != NULL)
		state->step = COURT_STEP_IDLE;
	lf_ui_windows_state_unref(w);
}

/* the prison's countdown (UpdatePrisonScreen every 0.3 seconds) */
static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	LfUiWindows *w;
	CourtState *state;
	gdouble delta;

	(void)frame;
	(void)slot;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = court_state(w);
	delta = 0.0;
	if (args != NULL)
		delta = lf_hook_event_get_double(args, "delta", lf_hook_event_get_double(args, "elapsed", 0.0));
	if (state != NULL && state->step == COURT_STEP_PRISON &&
	    lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_COURT)) {
		state->day_timer += delta;
		while (state->day_timer >= COURT_DAY_SECONDS && state->days_left > 0) {
			state->day_timer -= COURT_DAY_SECONDS;
			state->days_left--;
		}
		if (state->days_left <= 0)
			finish(w, TRUE);
		else
			refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* ------------------------------------------------------------------ */
/* building                                                            */
/* ------------------------------------------------------------------ */

/* a captioned button of the message box */
static void
court_button(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gint          id,
	GError      **error
){
	LfUiFrame *button;
	LfUiFontString *label;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return;
	lf_ui_win_place(button, x, COURT_BOX_H - COURT_BUTTON_H - COURT_BUTTON_GAP, COURT_BUTTON_W,
	                COURT_BUTTON_H);
	lf_ui_win_on_click(button, w, court_action, id);
	label = lf_ui_button_get_font_string(LF_UI_BUTTON(button));
	if (label != NULL) {
		lf_ui_frame_clear_all_points(LF_UI_FRAME(label));
		lf_ui_frame_set_point(LF_UI_FRAME(label), LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER,
		                      0.0f, 0.0f);
	}
	lf_ui_frame_hide(button);
}

/*
 * lf_ui_court_window_create:
 * CourtWindow (black) > CourtWindowPanel (320x200) > CourtWindowImage
 * (the court or prison art, centred at the top), CourtWindowDays (the
 * prison counter), CourtWindowMessage (the message box: its text
 * CourtWindowMessageText and the buttons CourtWindowLeft /
 * CourtWindowRight; a click on the box continues).
 */
LfUiFrame *
lf_ui_court_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	LfUiFrame *image;
	LfUiFrame *box;
	LfUiFrame *child;
	CourtState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_COURT_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_COURT_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_COURT_WINDOW_NAME, 1.0f, &panel, &local);

	/* --- the art and the prison counter --- */
	image = lf_ui_win_make(w, "Texture", "CourtWindowImage", panel, &local);
	if (image != NULL) {
		lf_ui_frame_set_point(image, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, 0.0f);
		lf_ui_frame_set_size(image, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H);
		lf_ui_texture_set_source(LF_UI_TEXTURE(image), COURT_ART);
	}
	child = lf_ui_win_make(w, "FontString", "CourtWindowDays", panel, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP_LEFT, COURT_DAYS_X,
		                      COURT_DAYS_Y);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}

	/* --- the message box --- */
	box = lf_ui_win_make(w, "Texture", "CourtWindowMessage", panel, &local);
	if (box != NULL) {
		lf_ui_frame_set_point(box, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, COURT_BOX_Y);
		lf_ui_frame_set_size(box, COURT_BOX_W, COURT_BOX_H);
		lf_ui_texture_set_color(LF_UI_TEXTURE(box), 0.08f, 0.08f, 0.12f, 0.92f);
		lf_ui_frame_set_level(box, lf_ui_frame_get_level(panel) + 10);
		lf_ui_win_on_click(box, w, court_action, COURT_CONTINUE);
		lf_ui_frame_hide(box);
	}
	child = lf_ui_win_make(w, "FontString", "CourtWindowMessageText", box, &local);
	if (child != NULL) {
		lf_ui_frame_set_point(child, LF_UI_POINT_TOP, NULL, LF_UI_POINT_TOP, 0.0f, COURT_TEXT_TOP);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(child), LF_UI_JUSTIFY_CENTER);
	}
	if (box != NULL) {
		court_button(w, box, "CourtWindowLeft", COURT_BOX_W / 2.0f - COURT_BUTTON_W - 8.0f,
		             COURT_BUTTON_LEFT, &local);
		court_button(w, box, "CourtWindowRight", COURT_BOX_W / 2.0f + 8.0f, COURT_BUTTON_RIGHT,
		             &local);
	}

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_COURT_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}

	/* --- the view state and the scripts --- */
	state = g_new0(CourtState, 1);
	state->step = COURT_STEP_IDLE;
	lf_ui_win_set_state(&w->court_state, &w->court_state_free, state, court_state_free);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/*
 * lf_ui_court_window_open:
 * Shows the window through the stack; OnShow starts the court on the
 * crime the session's crime system pursues (@crime names it for the
 * caller's records).
 */
gboolean
lf_ui_court_window_open(
	LfUiManager  *ui,
	LfCrime       crime,
	GError      **error
){
	LfUiWindows *w;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	if (w != NULL && court_state(w) != NULL)
		court_state(w)->crime = crime;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_COURT))
		return TRUE;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_COURT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_court_window_open: the window is not installed");
		return FALSE;
	}
	return TRUE;
}
