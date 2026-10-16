/*
 * lf-ui-daedra-window.c - the Daedra summoned window
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (U9.3).  Ported from Daggerfall Unity's
 * DaggerfallDaedraSummonedWindow (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): Setup (the FLC panel, the message label, the
 * text cursor), Update (Y / N on the last chunk of an offer),
 * HandleAnswer, DisplayNextTextChunk (four lines a chunk) and
 * PlayerPanel_OnMouseClick.  DFU chunks tokens (eight tokens: four text
 * lines and their line breaks); librefall chunks the formatted lines,
 * which is the same for TEXT.RSC and quest messages.  See
 * docs/magic/daedra.org.
 */

#include "librefall.h"
#include "ui/windows/daedra/lf-ui-daedra-window.h"

#include <string.h>

/* the UI manager's open window (object data) */
#define OPEN_KEY "lf-ui-daedra-window"

/* the text block: DFU's ExtraLeading 3 on the 7 pixel font, the panel's
 * BottomMargin 13 */
#define TEXT_BOTTOM_MARGIN (13.0f)
#define CURSOR_X           (310.0f)
#define CURSOR_Y           (190.0f)
#define CURSOR_BLINK       (0.5)

/* the longest step one update plays (a hitch must not jump a loop) */
#define MAX_STEP (0.1)

typedef enum {
	PHASE_OFFER,      /* an offer's text, the answer not given */
	PHASE_ANSWER,     /* after the answer (or a text without question) */
	PHASE_CLOSED
} Phase;

struct _LfUiDaedraWindow {
	GObject         parent_instance;

	LfSession      *session;          /* weak */
	LfDaedra       *daedra;
	gint            summoner;         /* the summoner's faction id */
	GStrv           offer;            /* the offer's lines, NULL for a text */
	GStrv           accept;
	GStrv           refuse;
	GStrv           lines;            /* the text shown: borrowed from the above */
	guint           chunk;
	Phase           phase;

	LfVideoPlayer  *video;
	gdouble         blink;

	LfUiManager    *ui;               /* weak, while attached */
	LfUiFrame      *root;             /* borrowed from the manager */
};

enum {
	SIGNAL_ANSWERED,
	SIGNAL_CLOSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_FINAL_TYPE(LfUiDaedraWindow, lf_ui_daedra_window, G_TYPE_OBJECT)

static void detach_frames(LfUiDaedraWindow *self);

static void
lf_ui_daedra_window_dispose(GObject *object)
{
	LfUiDaedraWindow *self;

	self = LF_UI_DAEDRA_WINDOW(object);
	detach_frames(self);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->video);

	G_OBJECT_CLASS(lf_ui_daedra_window_parent_class)->dispose(object);
}

static void
lf_ui_daedra_window_finalize(GObject *object)
{
	LfUiDaedraWindow *self;

	self = LF_UI_DAEDRA_WINDOW(object);
	lf_daedra_free(self->daedra);
	g_strfreev(self->offer);
	g_strfreev(self->accept);
	g_strfreev(self->refuse);

	G_OBJECT_CLASS(lf_ui_daedra_window_parent_class)->finalize(object);
}

static void
lf_ui_daedra_window_class_init(LfUiDaedraWindowClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_daedra_window_dispose;
	object_class->finalize = lf_ui_daedra_window_finalize;

	/**
	 * LfUiDaedraWindow::answered:
	 * @window: the window
	 * @accepted: Y
	 *
	 * The player answered the Daedra's offer.
	 */
	signals[SIGNAL_ANSWERED] = g_signal_new("answered", G_TYPE_FROM_CLASS(klass),
	                                        G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 1, G_TYPE_BOOLEAN);

	/**
	 * LfUiDaedraWindow::closed:
	 * @window: the window
	 *
	 * The window closed (its frames are gone).
	 */
	signals[SIGNAL_CLOSED] = g_signal_new("closed", G_TYPE_FROM_CLASS(klass),
	                                      G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                      G_TYPE_NONE, 0);
}

static void
lf_ui_daedra_window_init(LfUiDaedraWindow *self)
{
	self->phase = PHASE_ANSWER;
}

/*
 * a copy of @lines, an empty vector for NULL.  Quest messages mark
 * centred lines with a "<ce>" prefix (lf_quest_qrc_message_lines());
 * the window centres every line, so the tags are dropped here and
 * never reach the screen (as the guild window and the society popups
 * drop them).
 */
static GStrv
copy_lines(const gchar * const *lines)
{
	GStrv copy;
	guint n;
	guint i;

	n = lines != NULL ? g_strv_length((gchar **)lines) : 0;
	copy = g_new0(gchar *, n + 1);
	for (i = 0; i < n; i++) {
		const gchar *start;

		start = lines[i];
		while (g_str_has_prefix(start, "<ce>"))
			start += strlen("<ce>");
		copy[i] = g_strdup(start);
	}
	return copy;
}

static LfUiDaedraWindow *
window_new(
	LfSession      *session,
	const LfDaedra *daedra
){
	LfUiDaedraWindow *self;

	self = (LfUiDaedraWindow *)g_object_new(LF_TYPE_UI_DAEDRA_WINDOW, NULL);
	g_set_weak_pointer(&self->session, session);
	self->daedra = lf_daedra_copy(daedra);
	return self;
}

LfUiDaedraWindow *
lf_ui_daedra_window_new_offer(
	LfSession           *session,
	const LfDaedra      *daedra,
	gint                 summoner_faction_id,
	const gchar * const *offer,
	const gchar * const *accept,
	const gchar * const *refuse
){
	LfUiDaedraWindow *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(daedra != NULL, NULL);
	g_return_val_if_fail(offer != NULL, NULL);

	self = window_new(session, daedra);
	self->summoner = summoner_faction_id;
	self->offer = copy_lines(offer);
	self->accept = copy_lines(accept);
	self->refuse = copy_lines(refuse);
	self->lines = self->offer;
	self->phase = PHASE_OFFER;
	return self;
}

LfUiDaedraWindow *
lf_ui_daedra_window_new_text(
	LfSession           *session,
	const LfDaedra      *daedra,
	const gchar * const *lines
){
	LfUiDaedraWindow *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(daedra != NULL, NULL);
	g_return_val_if_fail(lines != NULL, NULL);

	self = window_new(session, daedra);
	/* the answer phase: a click after the last chunk closes */
	self->accept = copy_lines(lines);
	self->lines = self->accept;
	self->phase = PHASE_ANSWER;
	return self;
}

/*
 * lf_ui_daedra_window_record_lines:
 * DFU GetRandomTokens: the record's sub-records are separated by 0xff;
 * one is picked at random, then formatted as the HUD formats records.
 */
gchar **
lf_ui_daedra_window_record_lines(
	LfSession  *session,
	guint       record,
	LfRandom   *random,
	GError    **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	g_autoptr(GPtrArray) tokens = NULL;
	g_autoptr(GPtrArray) chosen = NULL;
	LfVfs *vfs;
	guint parts;
	guint wanted;
	guint part;
	guint i;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	vfs = lf_session_get_vfs(session);
	if (vfs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the session has no data files");
		return NULL;
	}
	bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", error);
	if (bytes == NULL)
		return NULL;
	text = lf_text_rsc_new_from_bytes(bytes, error);
	if (text == NULL)
		return NULL;
	tokens = lf_text_rsc_get_tokens(text, record, error);
	if (tokens == NULL)
		return NULL;

	/* --- which sub-record --- */
	parts = 1;
	for (i = 0; i < tokens->len; i++) {
		if (((LfTextToken *)g_ptr_array_index(tokens, i))->type ==
		    LF_TEXT_TOKEN_SUBRECORD_SEPARATOR)
			parts++;
	}
	wanted = random != NULL && parts > 1 ? (guint)lf_random_range(random, 0, (gint)parts) : 0;

	/* --- its tokens --- */
	chosen = g_ptr_array_new_with_free_func((GDestroyNotify)lf_text_token_free);
	part = 0;
	for (i = 0; i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR) {
			part++;
			continue;
		}
		if (part == wanted)
			g_ptr_array_add(chosen, lf_text_token_copy(token));
	}
	return lf_ui_hud_format_text_tokens(chosen, session);
}

const LfDaedra *
lf_ui_daedra_window_get_daedra(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), NULL);

	return self->daedra;
}

guint
lf_ui_daedra_window_get_chunk_count(LfUiDaedraWindow *self)
{
	guint n;

	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), 1);

	n = self->lines != NULL ? g_strv_length(self->lines) : 0;
	return MAX(1u, (n + LF_UI_DAEDRA_WINDOW_LINES - 1) / LF_UI_DAEDRA_WINDOW_LINES);
}

guint
lf_ui_daedra_window_get_chunk_index(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), 0);

	return self->chunk;
}

gchar *
lf_ui_daedra_window_get_text(LfUiDaedraWindow *self)
{
	GString *out;
	guint first;
	guint i;
	guint n;

	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), NULL);

	out = g_string_new(NULL);
	if (self->phase == PHASE_CLOSED || self->lines == NULL)
		return g_string_free(out, FALSE);
	n = g_strv_length(self->lines);
	first = self->chunk * LF_UI_DAEDRA_WINDOW_LINES;
	for (i = first; i < n && i < first + LF_UI_DAEDRA_WINDOW_LINES; i++) {
		if (i > first)
			g_string_append_c(out, '\n');
		g_string_append(out, self->lines[i]);
	}
	return g_string_free(out, FALSE);
}

/* the last chunk of the current text is shown */
static gboolean
on_last_chunk(LfUiDaedraWindow *self)
{
	return self->chunk + 1 >= lf_ui_daedra_window_get_chunk_count(self);
}

gboolean
lf_ui_daedra_window_is_waiting(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	return self->phase == PHASE_OFFER && on_last_chunk(self);
}

gboolean
lf_ui_daedra_window_is_closed(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), TRUE);

	return self->phase == PHASE_CLOSED;
}

/* --- frames --- */

/* the text and the cursor follow the model */
static void
sync_frames(LfUiDaedraWindow *self)
{
	g_autofree gchar *text = NULL;
	LfUiFrame *frame;

	if (self->ui == NULL || self->root == NULL)
		return;
	frame = lf_ui_manager_get_frame(self->ui, LF_UI_DAEDRA_WINDOW_TEXT_NAME);
	if (frame != NULL) {
		text = lf_ui_daedra_window_get_text(self);
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), text);
	}
	frame = lf_ui_manager_get_frame(self->ui, LF_UI_DAEDRA_WINDOW_CURSOR_NAME);
	if (frame != NULL) {
		if (lf_ui_daedra_window_is_waiting(self) && self->blink < CURSOR_BLINK)
			lf_ui_frame_show(frame);
		else
			lf_ui_frame_hide(frame);
	}
}

/* destroys the frames and forgets the manager */
static void
detach_frames(LfUiDaedraWindow *self)
{
	if (self->ui != NULL) {
		LfUiFrame *root;

		root = lf_ui_manager_get_frame(self->ui, LF_UI_DAEDRA_WINDOW_NAME);
		if (root != NULL && root == self->root)
			lf_ui_manager_destroy_frame(self->ui, root);
		if (g_object_get_data(G_OBJECT(self->ui), OPEN_KEY) == self)
			g_object_set_data(G_OBJECT(self->ui), OPEN_KEY, NULL);
	}
	self->root = NULL;
	g_clear_weak_pointer(&self->ui);
}

/* the last click */
static void
close_window(LfUiDaedraWindow *self)
{
	self->phase = PHASE_CLOSED;
	g_object_ref(self);
	detach_frames(self);
	if (self->video != NULL)
		lf_video_player_skip(self->video);
	g_signal_emit(self, signals[SIGNAL_CLOSED], 0);
	g_object_unref(self);
}

gboolean
lf_ui_daedra_window_click(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	if (self->phase == PHASE_CLOSED || lf_ui_daedra_window_is_waiting(self))
		return FALSE;
	if (on_last_chunk(self)) {
		/* the answer (or the text) was read */
		close_window(self);
		return TRUE;
	}
	self->chunk++;
	sync_frames(self);
	return TRUE;
}

/*
 * answer_now:
 * HandleAnswer without the waiting check (the forced close answers an
 * offer whose last chunk was not reached yet): the summoning runs the
 * answer, the answer's lines replace the offer's.
 */
static void
answer_now(
	LfUiDaedraWindow *self,
	gboolean          accept
){
	LfDaedraSummoning *summoning;

	self->phase = PHASE_ANSWER;
	self->lines = accept ? self->accept : self->refuse;
	self->chunk = 0;
	if (self->session != NULL) {
		summoning = lf_daedra_summoning_get_for_session(self->session);
		lf_daedra_summoning_answer(summoning, self->daedra, self->summoner, accept);
	}
	sync_frames(self);
	g_signal_emit(self, signals[SIGNAL_ANSWERED], 0, accept);
}

gboolean
lf_ui_daedra_window_answer(
	LfUiDaedraWindow *self,
	gboolean          accept
){
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	if (!lf_ui_daedra_window_is_waiting(self))
		return FALSE;
	answer_now(self, accept);
	return TRUE;
}

/*
 * lf_ui_daedra_window_close:
 * The forced close: a waiting offer is answered N (the summoning's
 * refusal runs, so the offer never stays pending behind a window that
 * is gone), then the window closes like after its last click.
 */
gboolean
lf_ui_daedra_window_close(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	if (self->phase == PHASE_CLOSED)
		return FALSE;
	g_object_ref(self);
	if (self->phase == PHASE_OFFER)
		answer_now(self, FALSE);
	close_window(self);
	g_object_unref(self);
	return TRUE;
}

gboolean
lf_ui_daedra_window_key(
	LfUiDaedraWindow *self,
	const gchar      *key
){
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	if (key == NULL)
		return FALSE;
	if (lf_ui_daedra_window_is_waiting(self)) {
		if (g_ascii_strcasecmp(key, "y") == 0)
			return lf_ui_daedra_window_answer(self, TRUE);
		if (g_ascii_strcasecmp(key, "n") == 0)
			return lf_ui_daedra_window_answer(self, FALSE);
		return FALSE;
	}
	if (g_ascii_strcasecmp(key, "Enter") == 0 || g_ascii_strcasecmp(key, "Return") == 0 ||
	    g_ascii_strcasecmp(key, "Escape") == 0 || g_ascii_strcasecmp(key, " ") == 0 ||
	    g_ascii_strcasecmp(key, "Space") == 0)
		return lf_ui_daedra_window_click(self);
	return FALSE;
}

/* --- the animation --- */

gboolean
lf_ui_daedra_window_open_video(
	LfUiDaedraWindow  *self,
	GError           **error
){
	LfVfs *vfs;

	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);

	if (self->daedra->video == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the Daedra has no animation");
		return FALSE;
	}
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	if (vfs == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no data files for %s",
		            self->daedra->video);
		return FALSE;
	}
	g_clear_object(&self->video);
	self->video = lf_video_player_new_from_vfs(vfs, self->daedra->video, error);
	return self->video != NULL;
}

LfVideoPlayer *
lf_ui_daedra_window_get_video(LfUiDaedraWindow *self)
{
	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), NULL);

	return self->video;
}

void
lf_ui_daedra_window_advance(
	LfUiDaedraWindow *self,
	gdouble           delta
){
	g_return_if_fail(LF_IS_UI_DAEDRA_WINDOW(self));

	if (self->phase == PHASE_CLOSED)
		return;
	delta = CLAMP(delta, 0.0, MAX_STEP);

	/* the cursor blinks while it waits */
	self->blink += delta;
	if (self->blink >= 2.0 * CURSOR_BLINK)
		self->blink -= 2.0 * CURSOR_BLINK;

	/* the animation loops: a finished player is opened again */
	if (self->video != NULL) {
		lf_video_player_advance(self->video, delta);
		if (lf_video_player_is_finished(self->video)) {
			g_autoptr(GError) error = NULL;

			if (!lf_ui_daedra_window_open_video(self, &error))
				g_debug("daedra window: the animation stopped: %s", error->message);
		}
	}
	sync_frames(self);
}

/* --- frame scripts --- */

static void
on_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_daedra_window_advance(LF_UI_DAEDRA_WINDOW(user_data),
	                            args != NULL ? lf_hook_event_get_double(args, "delta", 0.0) : 0.0);
}

static void
on_click(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	(void)args;
	lf_ui_daedra_window_click(LF_UI_DAEDRA_WINDOW(user_data));
}

static void
on_key(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	lf_ui_daedra_window_key(LF_UI_DAEDRA_WINDOW(user_data),
	                        args != NULL ? lf_hook_event_get_string(args, "key") : NULL);
}

gboolean
lf_ui_daedra_window_attach(
	LfUiDaedraWindow  *self,
	LfUiManager       *ui,
	GError           **error
){
	g_autoptr(GError) video_error = NULL;
	LfUiFrame *root;
	LfUiFrame *text;
	LfUiFrame *cursor;

	g_return_val_if_fail(LF_IS_UI_DAEDRA_WINDOW(self), FALSE);
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->phase == PHASE_CLOSED) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the Daedra window was closed");
		return FALSE;
	}
	if (lf_ui_daedra_window_get_open(ui) != NULL ||
	    lf_ui_manager_get_frame(ui, LF_UI_DAEDRA_WINDOW_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a Daedra window is already open");
		return FALSE;
	}

	/* --- the root: the whole screen, takes clicks and keys --- */
	root = lf_ui_manager_create_frame(ui, "Frame", LF_UI_DAEDRA_WINDOW_NAME, NULL, NULL, error);
	if (root == NULL)
		return FALSE;
	lf_ui_frame_set_strata(root, LF_UI_STRATA_FULLSCREEN);
	lf_ui_frame_set_all_points(root, NULL);
	lf_ui_frame_set_mouse_enabled(root, TRUE);
	lf_ui_frame_set_keyboard_enabled(root, TRUE);

	/* --- the text: four lines centred above the bottom margin --- */
	text = lf_ui_manager_create_frame(ui, "FontString", LF_UI_DAEDRA_WINDOW_TEXT_NAME, root, NULL,
	                                  error);
	cursor = text != NULL ? lf_ui_manager_create_frame(ui, "FontString",
	                                                   LF_UI_DAEDRA_WINDOW_CURSOR_NAME, root, NULL,
	                                                   error)
	                      : NULL;
	if (text == NULL || cursor == NULL) {
		lf_ui_manager_destroy_frame(ui, root);
		return FALSE;
	}
	lf_ui_frame_set_point(text, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_BOTTOM, 0.0f,
	                      -TEXT_BOTTOM_MARGIN);
	lf_ui_font_string_set_justify(LF_UI_FONT_STRING(text), LF_UI_JUSTIFY_CENTER);
	lf_ui_frame_set_point(cursor, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, CURSOR_X,
	                      CURSOR_Y);
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(cursor), "_");

	/* --- scripts (each holds a reference to the window) --- */
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_update, g_object_ref(self),
	                       g_object_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_CLICK, on_click, g_object_ref(self),
	                       g_object_unref);
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_KEY_DOWN, on_key, g_object_ref(self),
	                       g_object_unref);

	g_set_weak_pointer(&self->ui, ui);
	self->root = root;
	g_object_set_data_full(G_OBJECT(ui), OPEN_KEY, g_object_ref(self), g_object_unref);
	lf_ui_frame_show(root);
	lf_ui_manager_set_focus(ui, root);

	/* a missing animation leaves a black screen with the words */
	if (self->video == NULL && !lf_ui_daedra_window_open_video(self, &video_error))
		g_message("daedra window: %s", video_error->message);
	sync_frames(self);
	return TRUE;
}

LfUiDaedraWindow *
lf_ui_daedra_window_get_open(LfUiManager *ui)
{
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	return (LfUiDaedraWindow *)g_object_get_data(G_OBJECT(ui), OPEN_KEY);
}

void
lf_ui_daedra_window_draw(
	LfUiDaedraWindow *self,
	gint              screen_width,
	gint              screen_height
){
	g_return_if_fail(LF_IS_UI_DAEDRA_WINDOW(self));

	if (self->phase == PHASE_CLOSED || self->video == NULL)
		return;
	lf_video_player_draw(self->video, screen_width, screen_height);
}
