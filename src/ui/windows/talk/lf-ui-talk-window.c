/*
 * lf-ui-talk-window.c - the talk window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.4 (m6-talk), porting Daggerfall Unity's DaggerfallTalkWindow (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): the classic 320x200
 * layout on TALK01I0.IMG with its hit areas, the "tell me about" /
 * "where is" options (TALK03I0.IMG highlights) and the location,
 * people, things and work categories (TALK02I0.IMG greys the others),
 * the person's name and portrait (TFAC00I0.RCI, FACES.CIF for persons
 * of an individual faction), what the player says, the topic list with
 * its groups ("Previous List" returns) and arrows (INVE06I0 / INVE07I0),
 * the conversation with its arrows, the three tones and Okay / Goodbye,
 * and the logbook button (M7 parity, DFU ButtonLogbook_OnMouseClick and
 * OnPop): a click on a conversation row selects it, the logbook button
 * marks or unmarks the selected row for copying (a right click marks
 * every row) and closing the window copies the marked rows into the
 * notebook as one note, in order, a blank line between separated runs.
 * A click selects a topic and shows the question; a second click on it
 * (DFU's double click) or Okay asks it.  ui.modern-talk-style is
 * Daggerfall Unity's EnableModernConversationStyleInTalkWindow: smaller
 * text on coloured blocks for questions and answers.
 *
 * Opening the window begins the conversation (lf_talk_manager_begin());
 * a refusal is returned for the HUD; closing it (Goodbye, Escape) ends
 * it.  The
 * view state lives in w->talk_state (TalkState).  See
 * docs/talk/talk-window.org.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"

/* the layout (DFU's rectangles, native pixels) */
#define TALK_TOPIC_X       (6.0f)
#define TALK_TOPIC_Y       (71.0f)
#define TALK_TOPIC_W       (94.0f)
#define TALK_ROW_H         (8.0f)
#define TALK_TOPIC_ROWS    (13)
#define TALK_CONV_X        (189.0f)
#define TALK_CONV_Y        (65.0f)
#define TALK_CONV_W        (114.0f)
#define TALK_CONV_ROWS     (15)
#define TALK_ARROW_W       (9.0f)
#define TALK_ARROW_H       (16.0f)

/* the parts a click acts on */
enum {
	UI_TOPIC = 0,                   /* .. + TALK_TOPIC_ROWS - 1 */
	UI_TELL_ME_ABOUT = 40,
	UI_WHERE_IS,
	UI_LOCATION,
	UI_PEOPLE,
	UI_THINGS,
	UI_WORK,
	UI_OKAY,
	UI_GOODBYE,
	UI_TOPIC_UP,
	UI_TOPIC_DOWN,
	UI_CONV_UP,
	UI_CONV_DOWN,
	UI_TONE_POLITE,
	UI_TONE_NORMAL,
	UI_TONE_BLUNT,
	UI_LOGBOOK,
	UI_LINE = 80                    /* .. + TALK_CONV_ROWS - 1 */
};

/* a row of the topic list: a topic, a group or the way back */
#define ROW_BACK (-2)

/* a row of the conversation */
typedef struct {
	gchar    *text;
	gboolean  question;
	gboolean  copied;     /* marked for the notebook */
} TalkLine;

/* the window's view state (w->talk_state) */
typedef struct {
	gboolean        where_is;
	LfTalkQuestion  category;     /* LOCAL_BUILDING, PERSON, THING, WORK */
	LfTalkTone      tone;
	GPtrArray      *topics;       /* LfTalkTopic *, the whole list */
	GArray         *view;         /* gint: topic index or ROW_BACK */
	gint            group;        /* the open group's header, -1 top */
	guint           topic_scroll;
	gint            selected;     /* topic index, -1 none */
	gchar          *question;     /* what the player says */
	GPtrArray      *lines;        /* TalkLine * */
	guint           line_scroll;
	gint            line_selected; /* conversation row, -1 none */
	gboolean        talking;
} TalkState;

static void
talk_line_free(gpointer data)
{
	TalkLine *line;

	line = (TalkLine *)data;
	g_free(line->text);
	g_free(line);
}

static void
talk_state_free(gpointer data)
{
	TalkState *state;

	state = (TalkState *)data;
	g_clear_pointer(&state->topics, g_ptr_array_unref);
	g_clear_pointer(&state->view, g_array_unref);
	g_clear_pointer(&state->lines, g_ptr_array_unref);
	g_free(state->question);
	g_free(state);
}

static TalkState *
ui_state(LfUiWindows *w)
{
	return (TalkState *)w->talk_state;
}

static LfTalkManager *
talk_of(LfSession *session)
{
	return session != NULL ? lf_session_get_talk(session) : NULL;
}

/* ------------------------------------------------------------------ */
/* Lists                                                                */

static const LfTalkTopic *
topic_at(
	TalkState *state,
	gint       index
){
	if (state->topics == NULL || index < 0 || (guint)index >= state->topics->len)
		return NULL;
	return (const LfTalkTopic *)g_ptr_array_index(state->topics, (guint)index);
}

/*
 * rebuild_view:
 * The rows the list shows: at the top every group header and every
 * topic before the first header; inside a group "Previous List" then
 * its topics (DFU's ListItemType.ItemGroup / NavigationBack).
 */
static void
rebuild_view(TalkState *state)
{
	gboolean in_group;
	gint back;
	guint i;

	g_array_set_size(state->view, 0);
	if (state->topics == NULL)
		return;
	if (state->group >= 0) {
		back = ROW_BACK;
		g_array_append_val(state->view, back);
		for (i = (guint)state->group + 1; i < state->topics->len; i++) {
			gint index;

			if (topic_at(state, (gint)i)->question == LF_TALK_QUESTION_NONE)
				break;
			index = (gint)i;
			g_array_append_val(state->view, index);
		}
		return;
	}
	in_group = FALSE;
	for (i = 0; i < state->topics->len; i++) {
		gint index;

		index = (gint)i;
		if (topic_at(state, index)->question == LF_TALK_QUESTION_NONE) {
			in_group = TRUE;
			g_array_append_val(state->view, index);
		} else if (!in_group) {
			g_array_append_val(state->view, index);
		}
	}
}

/* the category's topics from the talk manager */
static void
reload_topics(
	LfUiWindows *w,
	TalkState   *state
){
	g_autoptr(LfSession) session = NULL;
	LfTalkManager *talk;
	LfTalkQuestion category;

	g_clear_pointer(&state->topics, g_ptr_array_unref);
	state->group = -1;
	state->topic_scroll = 0;
	state->selected = -1;
	g_clear_pointer(&state->question, g_free);
	session = lf_ui_windows_get_session(w);
	talk = talk_of(session);
	category = state->where_is ? state->category : LF_TALK_QUESTION_ORGANIZATION;
	if (talk != NULL && !(state->where_is && state->category == LF_TALK_QUESTION_THING))
		state->topics = lf_talk_manager_get_topics(talk, category);
	else
		state->topics = g_ptr_array_new_with_free_func((GDestroyNotify)lf_talk_topic_free);
	rebuild_view(state);

	/* SetTalkCategoryWork: the work question shows at once */
	if (state->where_is && state->category == LF_TALK_QUESTION_WORK && state->topics->len > 0) {
		state->selected = 0;
		if (talk != NULL)
			state->question = lf_talk_manager_get_question(talk, topic_at(state, 0), state->tone);
	}
}

/* a wrapped text as conversation rows, then a blank row */
static void
add_lines(
	LfUiWindows *w,
	TalkState   *state,
	const gchar *text,
	gboolean     question
){
	g_autofree gchar *wrapped = NULL;
	g_auto(GStrv) rows = NULL;
	guint i;

	if (text == NULL || text[0] == '\0')
		return;
	wrapped = lf_ui_win_wrap(w, text, TALK_CONV_W - 2.0f);
	rows = g_strsplit(wrapped, "\n", -1);
	for (i = 0; rows[i] != NULL; i++) {
		TalkLine *line;

		line = g_new0(TalkLine, 1);
		line->text = g_strdup(rows[i]);
		line->question = question;
		g_ptr_array_add(state->lines, line);
	}
	{
		TalkLine *blank;

		blank = g_new0(TalkLine, 1);
		blank->text = g_strdup("");
		blank->question = question;
		g_ptr_array_add(state->lines, blank);
	}
	/* scrolled to the newest answer */
	state->line_scroll = state->lines->len > TALK_CONV_ROWS ? state->lines->len - TALK_CONV_ROWS : 0;
}

/* ------------------------------------------------------------------ */
/* Refresh                                                              */

static gboolean
modern_style(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	gboolean modern;

	modern = FALSE;
	session = lf_ui_windows_get_session(w);
	if (session != NULL)
		g_object_get(lf_session_get_config(session), "ui-modern-talk-style", &modern, NULL);
	return modern;
}

static void
set_label_color(
	LfUiWindows *w,
	const gchar *name,
	gfloat       red,
	gfloat       green,
	gfloat       blue
){
	LfUiFrame *label;

	label = lf_ui_win_get(w, name, LF_TYPE_UI_FONT_STRING);
	if (label != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(label), red, green, blue, 1.0f);
}

/* the option, category and tone art */
static void
refresh_art(
	LfUiWindows *w,
	TalkState   *state
){
	static const LfTalkQuestion categories[4] = {
		LF_TALK_QUESTION_LOCAL_BUILDING, LF_TALK_QUESTION_PERSON,
		LF_TALK_QUESTION_THING, LF_TALK_QUESTION_WORK
	};
	LfUiFrame *frame;
	guint i;

	frame = lf_ui_win_get(w, "TalkWindowOptionHighlight", LF_TYPE_UI_TEXTURE);
	if (frame != NULL) {
		lf_ui_texture_set_source(LF_UI_TEXTURE(frame), state->where_is ? "classic:TALK03I0.IMG#0,10,107,10"
		                                                                : "classic:TALK03I0.IMG#0,0,107,10");
		lf_ui_win_place(frame, 4.0f, state->where_is ? 14.0f : 4.0f, 107.0f, 10.0f);
	}
	for (i = 0; i < 4; i++) {
		g_autofree gchar *name = NULL;

		name = g_strdup_printf("TalkWindowCategoryGray%u", i);
		lf_ui_win_set_shown(w, name, !state->where_is || state->category != categories[i]);
	}
	frame = lf_ui_win_get(w, "TalkWindowToneMark", LF_TYPE_UI_TEXTURE);
	if (frame != NULL)
		lf_ui_win_place(frame, 258.0f, state->tone == LF_TALK_TONE_POLITE ? 18.0f
		                               : (state->tone == LF_TALK_TONE_BLUNT ? 38.0f : 28.0f), 6.0f, 6.0f);
}

/* the topic rows and their arrows */
static void
refresh_topics(
	LfUiWindows *w,
	TalkState   *state
){
	guint i;

	for (i = 0; i < TALK_TOPIC_ROWS; i++) {
		g_autofree gchar *name = NULL;
		const LfTalkTopic *topic;
		const gchar *text;
		guint row;
		gint index;

		name = g_strdup_printf("TalkWindowTopicText%u", i);
		row = state->topic_scroll + i;
		text = "";
		index = -1;
		if (row < state->view->len) {
			index = g_array_index(state->view, gint, row);
			if (index == ROW_BACK) {
				text = "Previous List";
			} else {
				topic = topic_at(state, index);
				text = topic != NULL && topic->caption != NULL ? topic->caption : "";
			}
		}
		lf_ui_win_set_text(w, name, text);
		if (index == ROW_BACK || (index >= 0 && topic_at(state, index)->question == LF_TALK_QUESTION_NONE))
			set_label_color(w, name, 0.698f, 0.812f, 1.0f);
		else if (index >= 0 && index == state->selected)
			set_label_color(w, name, 1.0f, 1.0f, 1.0f);
		else
			set_label_color(w, name, 0.953f, 0.937f, 0.173f);
	}
	/* green arrows while there is more, red otherwise (DFU) */
	lf_ui_win_set_source(w, "TalkWindowTopicUpArt", state->topic_scroll > 0
	                     ? "classic:INVE06I0.IMG#0,0,9,16" : "classic:INVE07I0.IMG#0,0,9,16");
	lf_ui_win_set_source(w, "TalkWindowTopicDownArt", state->topic_scroll + TALK_TOPIC_ROWS < state->view->len
	                     ? "classic:INVE06I0.IMG#0,136,9,16" : "classic:INVE07I0.IMG#0,136,9,16");
}

/* the conversation rows and their arrows */
static void
refresh_conversation(
	LfUiWindows *w,
	TalkState   *state
){
	gboolean modern;
	guint i;

	modern = modern_style(w);
	for (i = 0; i < TALK_CONV_ROWS; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *background = NULL;
		const TalkLine *line;
		LfUiFrame *frame;
		guint row;

		name = g_strdup_printf("TalkWindowLine%u", i);
		background = g_strdup_printf("TalkWindowLineBlock%u", i);
		row = state->line_scroll + i;
		line = row < state->lines->len ? (const TalkLine *)g_ptr_array_index(state->lines, row) : NULL;
		lf_ui_win_set_text(w, name, line != NULL ? line->text : "");
		/* marked rows are white, the selected one a light grey (DFU
		 * marks copied rows with another shadow colour) */
		if (line != NULL && line->copied)
			set_label_color(w, name, 1.0f, 1.0f, 1.0f);
		else if (line != NULL && (gint)row == state->line_selected)
			set_label_color(w, name, 0.8f, 0.8f, 0.8f);
		else if (line != NULL && line->question)
			set_label_color(w, name, 0.698f, 0.812f, 1.0f);
		else
			set_label_color(w, name, 0.953f, 0.937f, 0.173f);
		frame = lf_ui_win_get(w, name, LF_TYPE_UI_FONT_STRING);
		if (frame != NULL)
			lf_ui_frame_set_scale(frame, modern ? 0.8f : 1.0f);
		/* the modern style's blocks: questions blue-grey, answers olive */
		frame = lf_ui_win_get(w, background, LF_TYPE_UI_TEXTURE);
		if (frame != NULL) {
			if (line != NULL && line->question)
				lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.3f, 0.35f, 0.43f, 1.0f);
			else
				lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 0.32f, 0.31f, 0.06f, 1.0f);
			lf_ui_win_set_shown(w, background, modern && line != NULL && line->text[0] != '\0');
		}
	}
	lf_ui_win_set_source(w, "TalkWindowConvUpArt", state->line_scroll > 0
	                     ? "classic:INVE06I0.IMG#0,0,9,16" : "classic:INVE07I0.IMG#0,0,9,16");
	lf_ui_win_set_source(w, "TalkWindowConvDownArt", state->line_scroll + TALK_CONV_ROWS < state->lines->len
	                     ? "classic:INVE06I0.IMG#0,136,9,16" : "classic:INVE07I0.IMG#0,136,9,16");
}

/* the person's name and portrait */
static void
refresh_person(LfUiWindows *w)
{
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *source = NULL;
	const LfFactionData *faction;
	LfTalkManager *talk;
	LfNpc *npc;
	gint face;

	session = lf_ui_windows_get_session(w);
	talk = talk_of(session);
	npc = talk != NULL ? lf_talk_manager_get_npc(talk) : NULL;
	lf_ui_win_set_text(w, "TalkWindowName", npc != NULL && lf_npc_get_name(npc) != NULL ? lf_npc_get_name(npc) : "");
	face = npc != NULL ? lf_npc_get_face(npc) : -1;
	if (face < 0) {
		lf_ui_win_set_shown(w, "TalkWindowPortrait", FALSE);
		return;
	}
	/* DFU GetPortraitIndexFromStaticNPCBillboard: individuals' own faces */
	faction = lf_session_get_factions(session) != NULL
	          ? lf_faction_table_get_faction(lf_session_get_factions(session), lf_npc_get_faction_id(npc)) : NULL;
	if (faction != NULL && faction->type == LF_FACTION_TYPE_INDIVIDUAL && face <= 60)
		source = g_strdup_printf("cif:FACES.CIF/%d/0", face);
	else
		source = g_strdup_printf("cif:TFAC00I0.RCI/%d/0", face);
	lf_ui_win_set_source(w, "TalkWindowPortrait", source);
	lf_ui_win_set_shown(w, "TalkWindowPortrait", TRUE);
}

static void
refresh(LfUiWindows *w)
{
	g_autofree gchar *says = NULL;
	TalkState *state;

	state = ui_state(w);
	if (state == NULL)
		return;
	refresh_art(w, state);
	refresh_topics(w, state);
	refresh_conversation(w, state);
	refresh_person(w);
	says = state->question != NULL ? lf_ui_win_wrap(w, state->question, 122.0f) : NULL;
	lf_ui_win_set_text(w, "TalkWindowPlayerSays", says != NULL ? says : "");
}

/* ------------------------------------------------------------------ */
/* Actions                                                              */

/* asks the selected topic: question then answer into the conversation */
static void
ask_selected(
	LfUiWindows *w,
	TalkState   *state
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *answer = NULL;
	const LfTalkTopic *topic;
	LfTalkManager *talk;

	topic = topic_at(state, state->selected);
	session = lf_ui_windows_get_session(w);
	talk = talk_of(session);
	if (topic == NULL || talk == NULL || topic->question == LF_TALK_QUESTION_NONE)
		return;
	if (state->question == NULL)
		state->question = lf_talk_manager_get_question(talk, topic, state->tone);
	add_lines(w, state, state->question, TRUE);
	answer = lf_talk_manager_ask(talk, topic, state->tone, &error);
	add_lines(w, state, answer != NULL ? answer : (error != NULL ? error->message : ""), FALSE);
	/* DFU: the next question gets new opening words */
	g_clear_pointer(&state->question, g_free);
	state->question = lf_talk_manager_get_question(talk, topic, state->tone);
}

/* a click on a topic row: select, open a group, go back, or ask */
static void
click_topic(
	LfUiWindows *w,
	TalkState   *state,
	guint        row
){
	g_autoptr(LfSession) session = NULL;
	const LfTalkTopic *topic;
	LfTalkManager *talk;
	gint index;

	row += state->topic_scroll;
	if (row >= state->view->len)
		return;
	index = g_array_index(state->view, gint, row);
	if (index == ROW_BACK) {
		state->topic_scroll = 0;
		state->group = -1;
		state->selected = -1;
		g_clear_pointer(&state->question, g_free);
		rebuild_view(state);
		return;
	}
	topic = topic_at(state, index);
	if (topic == NULL)
		return;
	if (topic->question == LF_TALK_QUESTION_NONE) {
		state->group = index;
		state->topic_scroll = 0;
		state->selected = -1;
		g_clear_pointer(&state->question, g_free);
		rebuild_view(state);
		return;
	}
	if (index == state->selected) {
		ask_selected(w, state);
		return;
	}
	state->selected = index;
	session = lf_ui_windows_get_session(w);
	talk = talk_of(session);
	g_clear_pointer(&state->question, g_free);
	if (talk != NULL)
		state->question = lf_talk_manager_get_question(talk, topic, state->tone);
}

/*
 * copy_click:
 * ButtonLogbook_OnMouseClick toggles the selected row's mark;
 * OnRightMouseClick marks every row.
 */
static void
copy_click(
	TalkState *state,
	gboolean   all
){
	guint i;

	if (all) {
		for (i = 0; i < state->lines->len; i++)
			((TalkLine *)g_ptr_array_index(state->lines, i))->copied = TRUE;
		return;
	}
	if (state->line_selected < 0 || (guint)state->line_selected >= state->lines->len)
		return;
	i = (guint)state->line_selected;
	((TalkLine *)g_ptr_array_index(state->lines, i))->copied =
		!((TalkLine *)g_ptr_array_index(state->lines, i))->copied;
}

/*
 * copy_to_notebook:
 * OnPop: the marked rows in order become one note; a gap between
 * marked runs is a blank line.  Nothing marked, no note.
 */
static void
copy_to_notebook(
	LfSession *session,
	TalkState *state
){
	g_autoptr(GString) note = NULL;
	gint previous;
	guint i;

	if (session == NULL || lf_session_get_quest_world(session) == NULL)
		return;
	note = g_string_new(NULL);
	previous = -1;
	for (i = 0; i < state->lines->len; i++) {
		TalkLine *line;

		line = (TalkLine *)g_ptr_array_index(state->lines, i);
		if (!line->copied)
			continue;
		if (previous >= 0) {
			g_string_append_c(note, '\n');
			if ((gint)i - previous != 1)
				g_string_append_c(note, '\n');
		}
		g_string_append(note, line->text);
		previous = (gint)i;
	}
	if (previous >= 0)
		lf_quest_session_world_add_note(lf_session_get_quest_world(session), note->str);
}

static void
talk_action(
	LfUiWindows *w,
	gint         id,
	LfHookEvent *args
){
	TalkState *state;

	state = ui_state(w);
	if (state == NULL)
		return;
	if (id >= UI_TOPIC && id < UI_TOPIC + TALK_TOPIC_ROWS) {
		click_topic(w, state, (guint)(id - UI_TOPIC));
	} else if (id >= UI_LINE && id < UI_LINE + TALK_CONV_ROWS) {
		guint row;

		/* a conversation row is selected (blank rows too, as DFU's list) */
		row = state->line_scroll + (guint)(id - UI_LINE);
		if (row < state->lines->len)
			state->line_selected = (gint)row;
	} else if (id == UI_LOGBOOK) {
		copy_click(state, args != NULL && lf_hook_event_get_int(args, "button", 0) == 1);
	} else {
		switch (id) {
		case UI_TELL_ME_ABOUT:
			state->where_is = FALSE;
			reload_topics(w, state);
			break;
		case UI_WHERE_IS:
			state->where_is = TRUE;
			reload_topics(w, state);
			break;
		case UI_LOCATION:
		case UI_PEOPLE:
		case UI_THINGS:
		case UI_WORK:
			state->where_is = TRUE;
			state->category = id == UI_LOCATION ? LF_TALK_QUESTION_LOCAL_BUILDING
			                  : (id == UI_PEOPLE ? LF_TALK_QUESTION_PERSON
			                     : (id == UI_THINGS ? LF_TALK_QUESTION_THING : LF_TALK_QUESTION_WORK));
			reload_topics(w, state);
			break;
		case UI_OKAY:
			ask_selected(w, state);
			break;
		case UI_GOODBYE:
			lf_ui_windows_close(w->ui, LF_UI_WINDOW_KIND_TALK);
			return;
		case UI_TOPIC_UP:
			if (state->topic_scroll > 0)
				state->topic_scroll--;
			break;
		case UI_TOPIC_DOWN:
			if (state->topic_scroll + TALK_TOPIC_ROWS < state->view->len)
				state->topic_scroll++;
			break;
		case UI_CONV_UP:
			if (state->line_scroll > 0)
				state->line_scroll--;
			break;
		case UI_CONV_DOWN:
			if (state->line_scroll + TALK_CONV_ROWS < state->lines->len)
				state->line_scroll++;
			break;
		case UI_TONE_POLITE:
		case UI_TONE_NORMAL:
		case UI_TONE_BLUNT:
			state->tone = id == UI_TONE_POLITE ? LF_TALK_TONE_POLITE
			              : (id == UI_TONE_BLUNT ? LF_TALK_TONE_BLUNT : LF_TALK_TONE_NORMAL);
			/* the question follows the tone */
			if (state->selected >= 0) {
				g_autoptr(LfSession) session = NULL;

				session = lf_ui_windows_get_session(w);
				g_clear_pointer(&state->question, g_free);
				if (talk_of(session) != NULL)
					state->question = lf_talk_manager_get_question(talk_of(session),
					                                               topic_at(state, state->selected), state->tone);
			}
			break;
		default:
			break;
		}
	}
	if (lf_ui_windows_is_open(w->ui, LF_UI_WINDOW_KIND_TALK))
		refresh(w);
}

/* ------------------------------------------------------------------ */
/* Show, hide, build                                                    */

/* OnShow (DFU OnPush): where is / location, normal tone, the greeting */
static void
on_show(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	g_autofree gchar *greeting = NULL;
	LfUiWindows *w;
	TalkState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	if (state != NULL) {
		state->where_is = TRUE;
		state->category = LF_TALK_QUESTION_LOCAL_BUILDING;
		state->tone = LF_TALK_TONE_NORMAL;
		g_ptr_array_set_size(state->lines, 0);
		state->line_scroll = 0;
		state->line_selected = -1;
		session = lf_ui_windows_get_session(w);
		greeting = talk_of(session) != NULL ? lf_talk_manager_get_greeting(talk_of(session)) : NULL;
		add_lines(w, state, greeting, FALSE);
		reload_topics(w, state);
		refresh(w);
	}
	lf_ui_windows_state_unref(w);
}

/* OnHide (DFU OnPop): the conversation ends */
static void
on_hide(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiWindows *w;
	TalkState *state;

	(void)frame;
	(void)slot;
	(void)args;
	w = lf_ui_windows_state_ref((LfUiWindows *)user_data);
	state = ui_state(w);
	session = lf_ui_windows_get_session(w);
	if (state != NULL) {
		copy_to_notebook(session, state);
		g_ptr_array_set_size(state->lines, 0);
		state->line_selected = -1;
	}
	if (state != NULL && state->talking) {
		state->talking = FALSE;
		if (talk_of(session) != NULL)
			lf_talk_manager_end(talk_of(session));
	}
	if (state != NULL)
		g_clear_pointer(&state->topics, g_ptr_array_unref);
	lf_ui_windows_state_unref(w);
}

/* an invisible hit area */
static LfUiFrame *
make_button(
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
	LfUiFrame *button;

	button = lf_ui_win_make(w, "Button", name, parent, error);
	if (button == NULL)
		return NULL;
	lf_ui_win_place(button, x, y, width, height);
	lf_ui_win_on_click(button, w, talk_action, id);
	return button;
}

static LfUiFrame *
make_texture(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	const gchar  *source,
	GError      **error
){
	LfUiFrame *texture;

	texture = lf_ui_win_make(w, "Texture", name, parent, error);
	if (texture == NULL)
		return NULL;
	lf_ui_win_place(texture, x, y, width, height);
	if (source != NULL)
		lf_ui_texture_set_source(LF_UI_TEXTURE(texture), source);
	return texture;
}

static LfUiFrame *
make_label(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	gfloat        x,
	gfloat        y,
	gfloat        width,
	gfloat        height,
	LfUiJustify   justify,
	GError      **error
){
	LfUiFrame *label;

	label = lf_ui_win_make(w, "FontString", name, parent, error);
	if (label == NULL)
		return NULL;
	lf_ui_win_place(label, x, y, width, height);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(label), justify);
	return label;
}

/* the layout under the panel (DFU Setup and its Setup* helpers) */
static void
build(
	LfUiWindows  *w,
	LfUiFrame    *panel,
	GError      **error
){
	LfUiFrame *frame;
	guint i;

	make_texture(w, panel, "TalkWindowBackground", 0.0f, 0.0f, LF_UI_WIN_NATIVE_W, LF_UI_WIN_NATIVE_H,
	             "classic:TALK01I0.IMG", error);
	make_texture(w, panel, "TalkWindowOptionHighlight", 4.0f, 14.0f, 107.0f, 10.0f,
	             "classic:TALK03I0.IMG#0,10,107,10", error);
	for (i = 0; i < 4 && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *source = NULL;

		name = g_strdup_printf("TalkWindowCategoryGray%u", i);
		source = g_strdup_printf("classic:TALK02I0.IMG#0,%u,107,10", i * 10);
		make_texture(w, panel, name, 4.0f, 26.0f + 10.0f * (gfloat)i, 107.0f, 10.0f, source, error);
	}
	make_button(w, panel, "TalkWindowTellMeAbout", 4.0f, 4.0f, 107.0f, 10.0f, UI_TELL_ME_ABOUT, error);
	make_button(w, panel, "TalkWindowWhereIs", 4.0f, 14.0f, 107.0f, 10.0f, UI_WHERE_IS, error);
	make_button(w, panel, "TalkWindowLocation", 4.0f, 26.0f, 107.0f, 10.0f, UI_LOCATION, error);
	make_button(w, panel, "TalkWindowPeople", 4.0f, 36.0f, 107.0f, 10.0f, UI_PEOPLE, error);
	make_button(w, panel, "TalkWindowThings", 4.0f, 46.0f, 107.0f, 10.0f, UI_THINGS, error);
	make_button(w, panel, "TalkWindowWork", 4.0f, 56.0f, 107.0f, 10.0f, UI_WORK, error);
	make_button(w, panel, "TalkWindowOkay", 4.0f, 186.0f, 107.0f, 10.0f, UI_OKAY, error);
	make_button(w, panel, "TalkWindowGoodbye", 118.0f, 183.0f, 67.0f, 10.0f, UI_GOODBYE, error);
	make_button(w, panel, "TalkWindowLogbook", 118.0f, 158.0f, 67.0f, 18.0f, UI_LOGBOOK, error);

	/* the person */
	make_label(w, panel, "TalkWindowName", 117.0f, 53.0f, 197.0f, 10.0f, LF_UI_JUSTIFY_CENTER, error);
	make_texture(w, panel, "TalkWindowPortrait", 119.0f, 65.0f, 64.0f, 64.0f, NULL, error);
	frame = make_label(w, panel, "TalkWindowPlayerSays", 123.0f, 8.0f, 124.0f, 38.0f, LF_UI_JUSTIFY_LEFT, error);
	if (frame != NULL)
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), 0.698f, 0.812f, 1.0f, 1.0f);

	/* the topic list */
	for (i = 0; i < TALK_TOPIC_ROWS && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *button = NULL;
		g_autofree gchar *text = NULL;
		gfloat y;

		button = g_strdup_printf("TalkWindowTopic%u", i);
		text = g_strdup_printf("TalkWindowTopicText%u", i);
		y = TALK_TOPIC_Y + TALK_ROW_H * (gfloat)i;
		make_label(w, panel, text, TALK_TOPIC_X, y, TALK_TOPIC_W, TALK_ROW_H, LF_UI_JUSTIFY_LEFT, error);
		make_button(w, panel, button, TALK_TOPIC_X, y, TALK_TOPIC_W, TALK_ROW_H, UI_TOPIC + (gint)i, error);
	}
	make_texture(w, panel, "TalkWindowTopicUpArt", 102.0f, 69.0f, TALK_ARROW_W, TALK_ARROW_H, NULL, error);
	make_texture(w, panel, "TalkWindowTopicDownArt", 102.0f, 161.0f, TALK_ARROW_W, TALK_ARROW_H, NULL, error);
	make_button(w, panel, "TalkWindowTopicUp", 102.0f, 69.0f, TALK_ARROW_W, TALK_ARROW_H, UI_TOPIC_UP, error);
	make_button(w, panel, "TalkWindowTopicDown", 102.0f, 161.0f, TALK_ARROW_W, TALK_ARROW_H, UI_TOPIC_DOWN, error);

	/* the conversation */
	for (i = 0; i < TALK_CONV_ROWS && (error == NULL || *error == NULL); i++) {
		g_autofree gchar *line = NULL;
		g_autofree gchar *block = NULL;
		gfloat y;

		line = g_strdup_printf("TalkWindowLine%u", i);
		block = g_strdup_printf("TalkWindowLineBlock%u", i);
		y = TALK_CONV_Y + TALK_ROW_H * (gfloat)i;
		frame = make_texture(w, panel, block, TALK_CONV_X, y, TALK_CONV_W, TALK_ROW_H, NULL, error);
		if (frame != NULL)
			lf_ui_frame_hide(frame);
		make_label(w, panel, line, TALK_CONV_X, y, TALK_CONV_W, TALK_ROW_H, LF_UI_JUSTIFY_LEFT, error);
		g_free(line);
		line = g_strdup_printf("TalkWindowLineButton%u", i);
		make_button(w, panel, line, TALK_CONV_X, y, TALK_CONV_W, TALK_ROW_H, UI_LINE + (gint)i, error);
	}
	make_texture(w, panel, "TalkWindowConvUpArt", 303.0f, 64.0f, TALK_ARROW_W, TALK_ARROW_H, NULL, error);
	make_texture(w, panel, "TalkWindowConvDownArt", 303.0f, 176.0f, TALK_ARROW_W, TALK_ARROW_H, NULL, error);
	make_button(w, panel, "TalkWindowConvUp", 303.0f, 64.0f, TALK_ARROW_W, TALK_ARROW_H, UI_CONV_UP, error);
	make_button(w, panel, "TalkWindowConvDown", 303.0f, 176.0f, TALK_ARROW_W, TALK_ARROW_H, UI_CONV_DOWN, error);

	/* the tones: three check boxes and the red mark */
	make_button(w, panel, "TalkWindowTonePolite", 258.0f, 18.0f, 6.0f, 6.0f, UI_TONE_POLITE, error);
	make_button(w, panel, "TalkWindowToneNormal", 258.0f, 28.0f, 6.0f, 6.0f, UI_TONE_NORMAL, error);
	make_button(w, panel, "TalkWindowToneBlunt", 258.0f, 38.0f, 6.0f, 6.0f, UI_TONE_BLUNT, error);
	frame = make_texture(w, panel, "TalkWindowToneMark", 258.0f, 28.0f, 6.0f, 6.0f, NULL, error);
	if (frame != NULL) {
		lf_ui_texture_set_color(LF_UI_TEXTURE(frame), 162.0f / 255.0f, 36.0f / 255.0f, 12.0f / 255.0f, 1.0f);
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
	}
}

/*
 * lf_ui_talk_window_create:
 * TalkWindow > TalkWindowPanel (320x200) > the layout above.
 */
LfUiFrame *
lf_ui_talk_window_create(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *panel;
	TalkState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (lf_ui_manager_get_frame(ui, LF_UI_TALK_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s exists already", LF_UI_TALK_WINDOW_NAME);
		return NULL;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	state = g_new0(TalkState, 1);
	state->where_is = TRUE;
	state->category = LF_TALK_QUESTION_LOCAL_BUILDING;
	state->tone = LF_TALK_TONE_NORMAL;
	state->view = g_array_new(FALSE, FALSE, sizeof(gint));
	state->lines = g_ptr_array_new_with_free_func(talk_line_free);
	state->group = -1;
	state->selected = -1;
	state->line_selected = -1;
	lf_ui_win_set_state(&w->talk_state, &w->talk_state_free, state, talk_state_free);

	panel = NULL;
	root = lf_ui_win_make_root(w, LF_UI_TALK_WINDOW_NAME, 0.0f, &panel, &local);
	if (panel != NULL)
		build(w, panel, &local);
	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_TALK_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_SHOW, on_show, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_HIDE, on_hide, lf_ui_windows_state_ref(w),
	                       lf_ui_windows_state_unref);
	return root;
}

/*
 * lf_ui_talk_window_open:
 * Begins the conversation, then opens the window (its OnShow lists the
 * topics).  A refusal is returned (LF_ERROR_NOT_ALLOWED with the
 * person's words); the windows' NPC routing posts it to the HUD.
 */
gboolean
lf_ui_talk_window_open(
	LfUiManager  *ui,
	LfNpc        *npc,
	GError      **error
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	TalkState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_NPC(npc), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	w = lf_ui_windows_state_peek(ui);
	state = w != NULL ? ui_state(w) : NULL;
	session = w != NULL ? lf_ui_windows_get_session(w) : NULL;
	if (state == NULL || session == NULL || lf_ui_manager_get_frame(ui, LF_UI_TALK_WINDOW_NAME) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "lf_ui_talk_window_open: the window is not installed");
		return FALSE;
	}
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_TALK))
		lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_TALK);
	/* a refusal is the error; the windows' routing posts it to the HUD */
	if (!lf_talk_manager_begin(lf_session_get_talk(session), npc, &local)) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	state->talking = TRUE;
	if (!lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_TALK)) {
		state->talking = FALSE;
		lf_talk_manager_end(lf_session_get_talk(session));
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "lf_ui_talk_window_open: the window did not open");
		return FALSE;
	}
	return TRUE;
}
