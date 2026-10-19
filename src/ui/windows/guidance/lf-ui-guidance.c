/*
 * lf-ui-guidance.c - the quest guidance on the HUD and its windows
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.2.  The HUD frame tree HudGuidance (stratum low, no clicks,
 * hidden parts while a built-in window is open) over the session's
 * #LfQuestGuidance:
 *
 *   HudQuestTracker      the tracked quests (gold titles, white
 *                        objectives with progress, the focus's distance)
 *                        on the right below the top (ui.quest-tracker)
 *   HudQuestHerald       one announcement at a time in the upper middle
 *                        (ui.quest-herald), queued, faded out
 *   HudQuestBeaconLabel  the waypoint's name and distance where the
 *   HudQuestBeaconArrow  beacon stands on the screen, pinned to the edge
 *                        with an arrow when it is out of view
 *                        (ui.quest-beacon; libregnum's
 *                        LrgWaypointIndicator on the view the game sets)
 *   HudCompassQuestMark  the waypoint's bearing on the compass box
 *                        (lf_ui_hud_marker_lerp(); any tier but journal)
 *
 * and the questions dismissed without an answer, asked again
 * (quests.prompts-ask-again).  The state lives on the manager.
 */

#include "librefall.h"
#include "ui/windows/lf-ui-windows-private.h"
#include "ui/windows/guidance/lf-ui-guidance-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define GUIDANCE_STATE_KEY   "lf-ui-guidance"
#define TRACKER_WIDTH        (118.0f)
#define TRACKER_LINE_H       (8.0f)
#define TRACKER_TOP          (26.0f)
#define TRACKER_PERIOD       (0.25)
#define BEACON_EDGE_MARGIN   (14.0f)
#define COMPASS_BOX_W        (69.0f)
#define MARK_SIZE            (5.0f)
#define HERALD_FADE          (0.5)

/* a dismissed quest question */
typedef struct {
	guint     prompt;
	gchar   **lines;
	gdouble   wait;
} Ask;

typedef struct {
	GWeakRef   session;
	GWeakRef   guidance;
	gulong     herald_id;
	/* M13 (U13.4): the gates' and the world bosses' announcements */
	GWeakRef   gates;
	gulong     gates_id;
	GWeakRef   bosses;
	gulong     bosses_id;
	/* M19 (U19.4): the big content's (gates of the Elite grades, serpents, keepers) */
	GWeakRef   content;
	gulong     content_id;
	/* gaps (G10): the world quests' board and fates (connected once, with the UI as the signal's object) */
	gboolean   quests_hooked;
	/* the view */
	gboolean   view_valid;
	gfloat     eye[3];
	gfloat     target[3];
	gfloat     fovy;
	/* the tracker */
	gdouble    tracker_wait;
	gboolean   tracker_shown;
	GPtrArray *tracker_lines;  /* gchar * */
	/* the herald */
	GQueue    *heralds;        /* gchar * */
	gchar     *herald_text;
	gdouble    herald_left;
	/* the beacon's label */
	gchar     *beacon_text;
	gfloat     beacon_x;
	gfloat     beacon_y;
	gboolean   beacon_on_screen;
	/* the compass */
	gboolean   mark_shown;
	gfloat     mark_lerp;
	/* questions to ask again */
	GArray    *asks;           /* Ask */
} GuidanceState;

static void
ask_clear(gpointer data)
{
	g_strfreev(((Ask *)data)->lines);
}

static void
guidance_state_free(gpointer data)
{
	GuidanceState *state;
	g_autoptr(LfQuestGuidance) guidance = NULL;

	state = (GuidanceState *)data;
	guidance = (LfQuestGuidance *)g_weak_ref_get(&state->guidance);
	if (guidance != NULL && state->herald_id != 0)
		g_signal_handler_disconnect(guidance, state->herald_id);
	g_weak_ref_clear(&state->guidance);
	{
		g_autoptr(GObject) gates = NULL;
		g_autoptr(GObject) bosses = NULL;
		g_autoptr(GObject) content = NULL;

		content = (GObject *)g_weak_ref_get(&state->content);
		if (content != NULL && state->content_id != 0)
			g_signal_handler_disconnect(content, state->content_id);
		g_weak_ref_clear(&state->content);
		gates = (GObject *)g_weak_ref_get(&state->gates);
		if (gates != NULL && state->gates_id != 0)
			g_signal_handler_disconnect(gates, state->gates_id);
		bosses = (GObject *)g_weak_ref_get(&state->bosses);
		if (bosses != NULL && state->bosses_id != 0)
			g_signal_handler_disconnect(bosses, state->bosses_id);
		g_weak_ref_clear(&state->gates);
		g_weak_ref_clear(&state->bosses);
	}
	g_weak_ref_clear(&state->session);
	g_ptr_array_unref(state->tracker_lines);
	g_queue_free_full(state->heralds, g_free);
	g_free(state->herald_text);
	g_free(state->beacon_text);
	g_array_unref(state->asks);
	g_free(state);
}

static GuidanceState *
guidance_state(LfUiManager *ui)
{
	return (GuidanceState *)g_object_get_data(G_OBJECT(ui), GUIDANCE_STATE_KEY);
}

static gboolean
config_bool(
	LfSession   *session,
	const gchar *key
){
	gboolean value;

	value = FALSE;
	if (session != NULL)
		g_object_get(lf_session_get_config(session), key, &value, NULL);
	return value;
}

/* M8 (U8.4): a HUD piece's option, or ui.modern-hud */
static gboolean
config_piece(
	LfSession   *session,
	const gchar *key
){
	return session != NULL && lf_config_get_hud_piece(lf_session_get_config(session), key);
}

static LfUiFrame *
hud_part(
	LfUiManager *ui,
	const gchar *name,
	GType        type
){
	LfUiFrame *frame;

	frame = lf_ui_manager_get_frame(ui, name);
	return frame != NULL && G_TYPE_CHECK_INSTANCE_TYPE(frame, type) ? frame : NULL;
}

static void
set_shown(
	LfUiFrame *frame,
	gboolean   shown
){
	if (frame == NULL || lf_ui_frame_is_shown(frame) == shown)
		return;
	if (shown)
		lf_ui_frame_show(frame);
	else
		lf_ui_frame_hide(frame);
}

/* --- the herald --- */

static void
on_herald(
	LfQuestGuidance   *guidance,
	guint64            uid,
	LfQuestHeraldKind  kind,
	const gchar       *text,
	gpointer           user_data
){
	g_autoptr(LfSession) session = NULL;
	LfUiManager *ui;
	GuidanceState *state;

	(void)guidance;
	(void)uid;
	(void)kind;
	ui = LF_UI_MANAGER(user_data);
	state = guidance_state(ui);
	if (state == NULL || text == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (!config_piece(session, "ui-quest-herald"))
		return;
	/* a long backlog keeps only the latest few */
	while (g_queue_get_length(state->heralds) >= 4)
		g_free(g_queue_pop_head(state->heralds));
	g_queue_push_tail(state->heralds, g_strdup(text));
}

/* M13 (U13.4): an Oblivion gate's or a world boss's announcement (M19: the big content's too) */
static void
on_event_announce(
	GObject     *source,
	const gchar *text,
	gpointer     user_data
){
	(void)source;
	lf_ui_guidance_push_herald(LF_UI_MANAGER(user_data), text);
}

/* gaps (G10): the herald announces world quests: one taken up, finished and lapsed */
static void
on_world_quest_started(
	LfWorldQuests *quests,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	g_autofree gchar *text = NULL;

	(void)quests;
	text = g_strdup_printf("World quest: %s (%s)", lf_world_quest_get_title(quest), lf_world_quest_get_region_name(quest));
	lf_ui_guidance_push_herald(LF_UI_MANAGER(user_data), text);
}

static void
on_world_quest_completed(
	LfWorldQuests *quests,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	g_autofree gchar *text = NULL;

	(void)quests;
	text = g_strdup_printf("World quest done: %s", lf_world_quest_get_title(quest));
	lf_ui_guidance_push_herald(LF_UI_MANAGER(user_data), text);
}

static void
on_world_quest_expired(
	LfWorldQuests *quests,
	LfWorldQuest  *quest,
	gpointer       user_data
){
	g_autofree gchar *text = NULL;

	(void)quests;
	text = g_strdup_printf("World quest lapsed: %s", lf_world_quest_get_title(quest));
	lf_ui_guidance_push_herald(LF_UI_MANAGER(user_data), text);
}

void
lf_ui_guidance_push_herald(
	LfUiManager *ui,
	const gchar *text
){
	g_autoptr(LfSession) session = NULL;
	GuidanceState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));

	state = guidance_state(ui);
	if (state == NULL || text == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (!config_piece(session, "ui-quest-herald"))
		return;
	while (g_queue_get_length(state->heralds) >= 4)
		g_free(g_queue_pop_head(state->heralds));
	g_queue_push_tail(state->heralds, g_strdup(text));
}

static void
update_herald(
	LfUiManager   *ui,
	GuidanceState *state,
	gdouble        delta
){
	LfUiFrame *frame;

	frame = hud_part(ui, "HudQuestHerald", LF_TYPE_UI_FONT_STRING);
	if (state->herald_text != NULL) {
		state->herald_left -= delta;
		if (state->herald_left <= 0.0)
			g_clear_pointer(&state->herald_text, g_free);
	}
	if (state->herald_text == NULL && !g_queue_is_empty(state->heralds)) {
		state->herald_text = (gchar *)g_queue_pop_head(state->heralds);
		state->herald_left = LF_UI_GUIDANCE_HERALD_SECONDS;
	}
	if (frame == NULL)
		return;
	if (state->herald_text == NULL) {
		set_shown(frame, FALSE);
		return;
	}
	lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), state->herald_text);
	{
		gdouble text_scale = 1.0;

		/* M8 (U8.4): the HUD's own text size */
		if (lf_ui_manager_get_config(ui) != NULL)
			g_object_get(lf_ui_manager_get_config(ui), "ui-hud-text-scale", &text_scale, NULL);
		lf_ui_font_string_set_text_scale(LF_UI_FONT_STRING(frame), (gfloat)text_scale);
	}
	lf_ui_frame_set_alpha(frame, (gfloat)CLAMP(state->herald_left / HERALD_FADE, 0.0, 1.0));
	set_shown(frame, TRUE);
}

/* --- the tracker --- */

static void
tracker_line(
	GuidanceState *state,
	const gchar   *text
){
	if (state->tracker_lines->len < LF_UI_GUIDANCE_TRACKER_LINES)
		g_ptr_array_add(state->tracker_lines, g_strdup(text));
}

/*
 * build_tracker:
 * The tracked quests in order: the title, its first two objectives
 * (progress, and the waypoint's distance for the focus), until the
 * lines run out.  Titles are the lines without a leading "- ".
 */
static void
build_tracker(
	GuidanceState   *state,
	LfQuestGuidance *guidance
){
	g_autofree guint64 *tracked = NULL;
	guint64 focus;
	guint n;
	guint i;

	g_ptr_array_set_size(state->tracker_lines, 0);
	tracked = lf_quest_guidance_get_tracked(guidance, &n);
	focus = lf_quest_guidance_get_focus(guidance);
	for (i = 0; i < n && state->tracker_lines->len + 1 < LF_UI_GUIDANCE_TRACKER_LINES; i++) {
		g_autoptr(LfQuestLogItem) item = NULL;
		g_autoptr(LfQuestWaypoint) w = NULL;
		guint j;

		item = lf_quest_guidance_get_log_item(guidance, tracked[i]);
		if (item == NULL)
			continue;
		tracker_line(state, item->title);
		if (tracked[i] == focus)
			w = lf_quest_guidance_get_waypoint(guidance, focus);
		if (item->objectives->len == 0 && item->journal != NULL) {
			g_autofree gchar *line = g_strdup_printf("- %s", lf_quest_journal_without_date(item->journal));

			tracker_line(state, line);
		}
		for (j = 0; j < item->objectives->len && j < 2; j++) {
			const LfQuestObjective *o;
			GString *line;

			o = (const LfQuestObjective *)g_ptr_array_index(item->objectives, j);
			line = g_string_new("- ");
			g_string_append(line, o->text);
			if (o->total > 1)
				g_string_append_printf(line, " %d/%d", MAX(o->count, 0), o->total);
			if (j == 0 && w != NULL && w->has_position && w->distance >= 0.0f) {
				g_autofree gchar *distance = lrg_waypoint_format_distance(w->distance);

				g_string_append_printf(line, " (%s)", distance);
			}
			tracker_line(state, line->str);
			g_string_free(line, TRUE);
		}
	}
}

static void
show_tracker(
	LfUiManager   *ui,
	LfUiWindows   *w,
	GuidanceState *state,
	gboolean       shown
){
	LfUiFrame *root;
	gdouble text_scale;
	gfloat scale;
	guint i;

	/* M8 (U8.4): the HUD's own text size */
	text_scale = 1.0;
	if (lf_ui_manager_get_config(ui) != NULL)
		g_object_get(lf_ui_manager_get_config(ui), "ui-hud-text-scale", &text_scale, NULL);
	scale = (gfloat)text_scale;
	root = hud_part(ui, "HudQuestTracker", LF_TYPE_UI_FRAME);
	shown = shown && state->tracker_lines->len > 0;
	set_shown(root, shown);
	state->tracker_shown = shown;
	if (!shown)
		return;
	for (i = 0; i < LF_UI_GUIDANCE_TRACKER_LINES; i++) {
		g_autofree gchar *wrapped = NULL;
		LfUiFrame *line;
		const gchar *text;

		line = lf_ui_win_getf(w, LF_TYPE_UI_FONT_STRING, "HudQuestTrackerLine%u", i);
		if (line == NULL)
			continue;
		if (i >= state->tracker_lines->len) {
			set_shown(line, FALSE);
			continue;
		}
		text = (const gchar *)g_ptr_array_index(state->tracker_lines, i);
		lf_ui_font_string_set_text_scale(LF_UI_FONT_STRING(line), scale);
		lf_ui_win_place(line, 0.0f, TRACKER_LINE_H * scale * (gfloat)i, TRACKER_WIDTH - 4.0f,
		                TRACKER_LINE_H * scale);
		/* one line each: long ones are cut by the wrap's first line */
		wrapped = lf_ui_win_wrap(w, text, (TRACKER_WIDTH - 4.0f) / scale);
		if (wrapped != NULL && strchr(wrapped, '\n') != NULL)
			*strchr(wrapped, '\n') = '\0';
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(line), wrapped != NULL ? wrapped : text);
		if (g_str_has_prefix(text, "- "))
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), 0.92f, 0.92f, 0.88f, 1.0f);
		else
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(line), 0.98f, 0.80f, 0.20f, 1.0f);
		set_shown(line, TRUE);
	}
	{
		LfUiFrame *back;

		back = hud_part(ui, "HudQuestTrackerBack", LF_TYPE_UI_TEXTURE);
		if (back != NULL)
			lf_ui_frame_set_size(back, TRACKER_WIDTH,
			                     TRACKER_LINE_H * scale * (gfloat)state->tracker_lines->len + 4.0f);
	}
}

/* --- the beacon's label and the compass mark --- */

static void
hide_beacon(
	LfUiManager   *ui,
	GuidanceState *state
){
	g_clear_pointer(&state->beacon_text, g_free);
	set_shown(hud_part(ui, "HudQuestBeaconLabel", LF_TYPE_UI_FONT_STRING), FALSE);
	set_shown(hud_part(ui, "HudQuestBeaconArrow", LF_TYPE_UI_TEXTURE), FALSE);
}

static void
update_beacon(
	LfUiManager      *ui,
	GuidanceState    *state,
	LfSession        *session,
	LfQuestWaypoint  *w,
	gboolean          allowed
){
	LrgWaypointIndicator ind;
	g_autofree gchar *distance = NULL;
	LfUiFrame *label;
	LfUiFrame *arrow;
	gfloat canvas_w;
	gfloat canvas_h;
	gfloat point[3];
	const gchar *arrow_text;

	if (!allowed || w == NULL || !w->has_position || !state->view_valid ||
	    !config_piece(session, "ui-quest-beacon") || w->step == LF_QUEST_WAYPOINT_STEP_AREA ||
	    w->step == LF_QUEST_WAYPOINT_STEP_HERE || w->step == LF_QUEST_WAYPOINT_STEP_NONE) {
		hide_beacon(ui, state);
		return;
	}
	lf_ui_manager_get_canvas_size(ui, &canvas_w, &canvas_h);
	/* the label stands over the beacon's marker, two metres up */
	point[0] = w->position[0];
	point[1] = w->position[1] + 2.5f;
	point[2] = w->position[2];
	{
		static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		if (!lrg_waypoint_indicator_compute(&ind, state->eye, state->target, up, state->fovy,
		                                    canvas_w, canvas_h, BEACON_EDGE_MARGIN, point)) {
			hide_beacon(ui, state);
			return;
		}
	}
	distance = lrg_waypoint_format_distance(w->distance);
	/* an arrow in the label when the waypoint is out of view */
	arrow_text = "";
	if (!ind.on_screen) {
		if (fabsf(cosf(ind.angle)) >= fabsf(sinf(ind.angle)))
			arrow_text = cosf(ind.angle) > 0.0f ? " >" : "< ";
		else
			arrow_text = sinf(ind.angle) > 0.0f ? LF_N(" v") : " ^";
	}
	g_free(state->beacon_text);
	if (arrow_text[0] == '<')
		state->beacon_text = g_strdup_printf("%s%s %s", arrow_text, w->label != NULL ? w->label : "", distance);
	else
		state->beacon_text = g_strdup_printf("%s %s%s", w->label != NULL ? w->label : "", distance, arrow_text);
	state->beacon_x = ind.x;
	state->beacon_y = ind.y;
	state->beacon_on_screen = ind.on_screen;

	label = hud_part(ui, "HudQuestBeaconLabel", LF_TYPE_UI_FONT_STRING);
	arrow = hud_part(ui, "HudQuestBeaconArrow", LF_TYPE_UI_TEXTURE);
	if (label != NULL) {
		lf_ui_font_string_set_text(LF_UI_FONT_STRING(label), state->beacon_text);
		lf_ui_frame_clear_all_points(label);
		/* centred over the point, kept inside at the edges */
		lf_ui_frame_set_point(label, ind.on_screen ? LF_UI_POINT_BOTTOM
		                             : (cosf(ind.angle) > 0.5f ? LF_UI_POINT_RIGHT
		                             : (cosf(ind.angle) < -0.5f ? LF_UI_POINT_LEFT
		                             : (sinf(ind.angle) > 0.0f ? LF_UI_POINT_BOTTOM : LF_UI_POINT_TOP))),
		                      NULL, LF_UI_POINT_TOP_LEFT, ind.x, ind.y);
		set_shown(label, TRUE);
	}
	if (arrow != NULL) {
		lf_ui_frame_clear_all_points(arrow);
		lf_ui_frame_set_point(arrow, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_TOP_LEFT, ind.x, ind.y);
		set_shown(arrow, TRUE);
	}
}

static void
update_compass(
	LfUiManager      *ui,
	GuidanceState    *state,
	LfSession        *session,
	LfQuestWaypoint  *w,
	gboolean          allowed
){
	LfUiFrame *mark;
	gfloat feet[3];
	gfloat yaw;
	gfloat bearing;

	mark = hud_part(ui, "HudCompassQuestMark", LF_TYPE_UI_TEXTURE);
	/* the HUD may be built after the guidance: the mark joins the compass then */
	if (mark == NULL && lf_ui_manager_get_frame(ui, LF_UI_HUD_COMPASS_NAME) != NULL &&
	    lf_ui_windows_state_peek(ui) != NULL) {
		g_autoptr(GError) error = NULL;

		mark = lf_ui_win_make(lf_ui_windows_state_peek(ui), "Texture", "HudCompassQuestMark",
		                      lf_ui_manager_get_frame(ui, LF_UI_HUD_COMPASS_NAME), &error);
		if (mark != NULL) {
			lf_ui_frame_set_mouse_enabled(mark, FALSE);
			lf_ui_frame_set_size(mark, MARK_SIZE, MARK_SIZE);
			lf_ui_texture_set_color(LF_UI_TEXTURE(mark), 0.98f, 0.78f, 0.12f, 1.0f);
			lf_ui_frame_hide(mark);
		}
	}
	state->mark_shown = FALSE;
	if (allowed && w != NULL && w->has_position && w->step != LF_QUEST_WAYPOINT_STEP_HERE) {
		lf_session_get_player_position(session, feet);
		lf_session_get_player_look(session, &yaw, NULL);
		bearing = atan2f(w->position[0] - feet[0], w->position[2] - feet[2]) * 180.0f / (gfloat)G_PI;
		state->mark_lerp = lf_ui_hud_marker_lerp(yaw, bearing);
		state->mark_shown = TRUE;
	}
	if (mark == NULL)
		return;
	if (state->mark_shown) {
		lf_ui_frame_clear_all_points(mark);
		lf_ui_frame_set_point(mark, LF_UI_POINT_BOTTOM_LEFT, NULL, LF_UI_POINT_TOP_LEFT,
		                      state->mark_lerp * (COMPASS_BOX_W - MARK_SIZE), 0.0f);
	}
	set_shown(mark, state->mark_shown);
}

/* --- questions asked again --- */

typedef struct {
	GWeakRef     machine;
	LfUiManager *ui;       /* borrowed: the box lives in it */
	guint        prompt;
	gchar      **lines;
} Again;

static void
again_free(gpointer data)
{
	Again *again;

	again = (Again *)data;
	g_weak_ref_clear(&again->machine);
	g_strfreev(again->lines);
	g_free(again);
}

static void
on_again_answered(
	gint     button,
	gpointer user_data
){
	g_autoptr(LfQuestMachine) machine = NULL;
	Again *again;

	again = (Again *)user_data;
	machine = (LfQuestMachine *)g_weak_ref_get(&again->machine);
	if (machine == NULL)
		return;
	if (button >= 0)
		lf_quest_machine_answer_prompt(machine, again->prompt, button);
	else
		lf_ui_guidance_prompt_dismissed(again->ui, again->prompt, (const gchar * const *)again->lines);
}

/* the machine still waits for the prompt */
static gboolean
prompt_pending(
	LfQuestMachine *machine,
	guint           prompt
){
	g_autofree guint *pending = NULL;
	guint n;
	guint i;

	pending = lf_quest_machine_get_pending_prompts(machine, &n);
	for (i = 0; i < n; i++) {
		if (pending[i] == prompt)
			return TRUE;
	}
	return FALSE;
}

static void
update_asks(
	LfUiManager   *ui,
	GuidanceState *state,
	LfSession     *session,
	gdouble        delta
){
	static const gchar *const buttons[] = { LF_N("Yes"), LF_N("No"), NULL };
	LfQuestMachine *machine;
	guint i;

	machine = session != NULL ? lf_session_get_quest_machine(session) : NULL;
	i = 0;
	while (i < state->asks->len) {
		Ask *ask;
		Again *again;

		ask = &g_array_index(state->asks, Ask, i);
		if (machine == NULL || !prompt_pending(machine, ask->prompt)) {
			g_array_remove_index(state->asks, i);
			continue;
		}
		ask->wait -= delta;
		/* only over a free view: never on top of another window */
		if (ask->wait > 0.0 || lf_ui_windows_any_open(ui)) {
			i++;
			continue;
		}
		again = g_new0(Again, 1);
		g_weak_ref_init(&again->machine, machine);
		again->ui = ui;
		again->prompt = ask->prompt;
		again->lines = g_strdupv(ask->lines);
		g_array_remove_index(state->asks, i);
		lf_ui_message_box_show(ui, (const gchar * const *)again->lines, buttons, on_again_answered,
		                       again, again_free);
	}
}

void
lf_ui_guidance_prompt_dismissed(
	LfUiManager         *ui,
	guint                prompt,
	const gchar * const *lines
){
	g_autoptr(LfSession) session = NULL;
	GuidanceState *state;
	Ask ask;
	guint i;

	state = guidance_state(ui);
	if (state == NULL || lines == NULL)
		return;
	session = (LfSession *)g_weak_ref_get(&state->session);
	if (!config_bool(session, "quests-prompts-ask-again"))
		return;
	for (i = 0; i < state->asks->len; i++) {
		if (g_array_index(state->asks, Ask, i).prompt == prompt)
			return;
	}
	ask.prompt = prompt;
	ask.lines = g_strdupv((gchar **)lines);
	ask.wait = LF_UI_GUIDANCE_PROMPT_DELAY;
	g_array_append_val(state->asks, ask);
}

/* --- the travel map on a quest's place --- */

gboolean
lf_ui_guidance_show_quest_place(
	LfUiManager *ui,
	guint64      uid
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GPtrArray) objectives = NULL;
	g_autoptr(GError) error = NULL;
	LfQuestGuidance *guidance;
	LfQuestMachine *machine;
	LfQuest *quest;
	GuidanceState *state;
	gint region;
	gint location;
	guint i;

	state = guidance_state(ui);
	session = state != NULL ? (LfSession *)g_weak_ref_get(&state->session) : NULL;
	guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
	machine = session != NULL ? lf_session_get_quest_machine(session) : NULL;
	if (guidance == NULL || machine == NULL)
		return FALSE;
	region = -1;
	location = -1;
	objectives = lf_quest_guidance_get_objectives(guidance, uid);
	for (i = 0; i < objectives->len && region < 0; i++) {
		const LfQuestObjective *o;

		o = (const LfQuestObjective *)g_ptr_array_index(objectives, i);
		if (o->site.site_kind != LF_QUEST_SITE_NONE && o->site.region >= 0 && o->site.location >= 0) {
			region = o->site.region;
			location = o->site.location;
		}
	}
	quest = lf_quest_machine_get_quest(machine, uid);
	for (i = 0; region < 0 && quest != NULL && i < lf_quest_get_resource_count(quest); i++) {
		const LfQuestResource *r;
		const LfQuestBinding *b;

		r = lf_quest_get_resource(quest, i);
		if (r->kind != LF_QUEST_RESOURCE_PLACE)
			continue;
		b = lf_quest_machine_get_binding(machine, uid, r->name);
		if (b != NULL && b->site_kind != LF_QUEST_SITE_NONE && b->region >= 0 && b->location >= 0) {
			region = b->region;
			location = b->location;
		}
	}
	if (region < 0)
		return FALSE;
	if (!lf_ui_travel_map_window_show_place(ui, region, location, &error)) {
		g_debug("guidance: %s", error->message);
		return FALSE;
	}
	return TRUE;
}

/* --- the update --- */

gboolean
lf_ui_guidance_update(
	LfUiManager *ui,
	gdouble      delta
){
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfQuestWaypoint) w = NULL;
	LfQuestGuidance *guidance;
	GuidanceState *state;
	LfUiWindows *win;
	gboolean free_view;
	gboolean allowed;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = guidance_state(ui);
	win = lf_ui_windows_state_peek(ui);
	if (state == NULL || win == NULL)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&state->session);
	guidance = session != NULL ? lf_quest_guidance_get_for_session(session) : NULL;
	if (delta < 0.0)
		delta = 0.0;

	/* M13 (U13.4): follow the gates and the world bosses once they exist */
	if (session != NULL && state->gates_id == 0 && lf_gates_get_for_session(session) != NULL) {
		g_weak_ref_set(&state->gates, lf_gates_get_for_session(session));
		state->gates_id = g_signal_connect(lf_gates_get_for_session(session), "announce",
		                                   G_CALLBACK(on_event_announce), ui);
	}
	if (session != NULL && state->bosses_id == 0 && lf_world_bosses_get_for_session(session) != NULL) {
		g_weak_ref_set(&state->bosses, lf_world_bosses_get_for_session(session));
		state->bosses_id = g_signal_connect(lf_world_bosses_get_for_session(session), "announce",
		                                    G_CALLBACK(on_event_announce), ui);
	}
	/* M19 (U19.4): the big content's news, offline and from the realm */
	if (session != NULL && state->content_id == 0 && lf_big_content_get_for_session(session) != NULL) {
		g_weak_ref_set(&state->content, lf_big_content_get_for_session(session));
		state->content_id = g_signal_connect(lf_big_content_get_for_session(session), "announce",
		                                     G_CALLBACK(on_event_announce), ui);
	}

	/* gaps (G10): the world quests' fates reach the herald */
	if (session != NULL && !state->quests_hooked && lf_world_quests_get_for_session(session) != NULL) {
		LfWorldQuests *quests = lf_world_quests_get_for_session(session);

		state->quests_hooked = TRUE;
		g_signal_connect_object(quests, "started", G_CALLBACK(on_world_quest_started), ui, 0);
		g_signal_connect_object(quests, "completed", G_CALLBACK(on_world_quest_completed), ui, 0);
		g_signal_connect_object(quests, "expired", G_CALLBACK(on_world_quest_expired), ui, 0);
	}

	/* the herald and the questions run with or without the guidance */
	update_herald(ui, state, delta);
	update_asks(ui, state, session, delta);
	if (guidance == NULL)
		return TRUE;

	/* follow the herald once the guidance exists */
	if (state->herald_id == 0) {
		g_weak_ref_set(&state->guidance, guidance);
		state->herald_id = g_signal_connect(guidance, "herald", G_CALLBACK(on_herald), ui);
	}

	free_view = !lf_ui_windows_any_open(ui);
	/* --- the tracker, a few times a second --- */
	state->tracker_wait -= delta;
	if (state->tracker_wait <= 0.0 || !state->tracker_shown) {
		state->tracker_wait = TRACKER_PERIOD;
		if (config_piece(session, "ui-quest-tracker") && free_view)
			build_tracker(state, guidance);
		else
			g_ptr_array_set_size(state->tracker_lines, 0);
	}
	show_tracker(ui, win, state, free_view && config_piece(session, "ui-quest-tracker"));

	/* --- the waypoint: the beacon's label and the compass mark --- */
	allowed = free_view && lf_quest_guidance_get_tier(guidance) != LF_QUEST_GUIDANCE_TIER_JOURNAL;
	w = allowed ? lf_quest_guidance_get_waypoint(guidance, 0) : NULL;
	update_beacon(ui, state, session, w, allowed);
	update_compass(ui, state, session, w, allowed);
	return TRUE;
}

static void
on_hud_update(
	LfUiFrame   *frame,
	LfUiScript   slot,
	LfHookEvent *args,
	gpointer     user_data
){
	(void)frame;
	(void)slot;
	/* the manager passes "delta" (older docs say "elapsed": both read) */
	lf_ui_guidance_update(LF_UI_MANAGER(user_data),
	                      args != NULL ? lf_hook_event_get_double(args, "delta",
	                                         lf_hook_event_get_double(args, "elapsed", 0.0)) : 0.0);
}

/* --- install --- */

static LfUiFrame *
texture(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "Texture", name, parent, error);
	if (frame != NULL)
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

static LfUiFrame *
font_string(
	LfUiWindows  *w,
	LfUiFrame    *parent,
	const gchar  *name,
	GError      **error
){
	LfUiFrame *frame;

	frame = lf_ui_win_make(w, "FontString", name, parent, error);
	if (frame != NULL)
		lf_ui_frame_set_mouse_enabled(frame, FALSE);
	return frame;
}

gboolean
lf_ui_guidance_install(
	LfUiManager  *ui,
	LfSession    *session,
	GError      **error
){
	g_autoptr(GError) local = NULL;
	LfUiWindows *w;
	LfUiFrame *root;
	LfUiFrame *tracker;
	LfUiFrame *part;
	GuidanceState *state;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (guidance_state(ui) != NULL || lf_ui_manager_get_frame(ui, LF_UI_GUIDANCE_HUD_NAME) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the guidance is installed already");
		return FALSE;
	}
	w = lf_ui_windows_state_ensure(ui, session);
	if (lf_ui_quest_log_window_create(ui, session, error) == NULL)
		return FALSE;

	state = g_new0(GuidanceState, 1);
	g_weak_ref_init(&state->session, session);
	g_weak_ref_init(&state->guidance, NULL);
	g_weak_ref_init(&state->gates, NULL);
	g_weak_ref_init(&state->bosses, NULL);
	g_weak_ref_init(&state->content, NULL);
	state->tracker_lines = g_ptr_array_new_with_free_func(g_free);
	state->heralds = g_queue_new();
	state->asks = g_array_new(FALSE, FALSE, sizeof(Ask));
	g_array_set_clear_func(state->asks, ask_clear);
	g_object_set_data_full(G_OBJECT(ui), GUIDANCE_STATE_KEY, state, guidance_state_free);

	root = lf_ui_win_make(w, "Frame", LF_UI_GUIDANCE_HUD_NAME, NULL, &local);
	if (root != NULL) {
		lf_ui_frame_set_all_points(root, NULL);
		lf_ui_frame_set_strata(root, LF_UI_STRATA_LOW);
		lf_ui_frame_set_mouse_enabled(root, FALSE);
	}

	/* the tracker on the right, under the top messages */
	tracker = lf_ui_win_make(w, "Frame", "HudQuestTracker", root, &local);
	if (tracker != NULL) {
		lf_ui_frame_set_size(tracker, TRACKER_WIDTH, TRACKER_LINE_H * (gfloat)LF_UI_GUIDANCE_TRACKER_LINES);
		lf_ui_frame_set_point(tracker, LF_UI_POINT_TOP_RIGHT, NULL, LF_UI_POINT_TOP_RIGHT, -4.0f,
		                      TRACKER_TOP);
		lf_ui_frame_set_mouse_enabled(tracker, FALSE);
		lf_ui_frame_hide(tracker);
		part = texture(w, tracker, "HudQuestTrackerBack", &local);
		if (part != NULL) {
			lf_ui_frame_set_point(part, LF_UI_POINT_TOP_LEFT, NULL, LF_UI_POINT_TOP_LEFT, -2.0f, -2.0f);
			lf_ui_frame_set_size(part, TRACKER_WIDTH, 4.0f);
			lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.0f, 0.0f, 0.0f, 0.35f);
		}
		for (i = 0; i < LF_UI_GUIDANCE_TRACKER_LINES && local == NULL; i++) {
			g_autofree gchar *name = g_strdup_printf("HudQuestTrackerLine%u", i);

			part = font_string(w, tracker, name, &local);
			if (part == NULL)
				break;
			lf_ui_win_place(part, 0.0f, TRACKER_LINE_H * (gfloat)i, TRACKER_WIDTH - 4.0f, TRACKER_LINE_H);
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(part), LF_UI_JUSTIFY_LEFT);
			lf_ui_frame_set_level(part, 3);
		}
	}

	/* the herald in the upper middle */
	part = font_string(w, root, "HudQuestHerald", &local);
	if (part != NULL) {
		lf_ui_frame_set_point(part, LF_UI_POINT_CENTER, NULL, LF_UI_POINT_CENTER, 0.0f, -40.0f);
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(part), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part), 0.98f, 0.82f, 0.25f, 1.0f);
		lf_ui_frame_hide(part);
	}

	/* the waypoint's label and edge arrow */
	part = texture(w, root, "HudQuestBeaconArrow", &local);
	if (part != NULL) {
		lf_ui_frame_set_size(part, 4.0f, 4.0f);
		lf_ui_texture_set_color(LF_UI_TEXTURE(part), 0.98f, 0.82f, 0.16f, 0.9f);
		lf_ui_frame_hide(part);
	}
	part = font_string(w, root, "HudQuestBeaconLabel", &local);
	if (part != NULL) {
		lf_ui_font_string_set_justify(LF_UI_FONT_STRING(part), LF_UI_JUSTIFY_CENTER);
		lf_ui_font_string_set_color(LF_UI_FONT_STRING(part), 1.0f, 0.88f, 0.35f, 1.0f);
		lf_ui_frame_set_point(part, LF_UI_POINT_BOTTOM, NULL, LF_UI_POINT_TOP_LEFT, 0.0f, 0.0f);
		lf_ui_frame_hide(part);
	}

	/* the compass mark joins HudCompass on the first update (update_compass()) */

	if (local != NULL) {
		root = lf_ui_manager_get_frame(ui, LF_UI_GUIDANCE_HUD_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		root = lf_ui_manager_get_frame(ui, LF_UI_QUEST_LOG_WINDOW_NAME);
		if (root != NULL)
			lf_ui_manager_destroy_frame(ui, root);
		g_object_set_data(G_OBJECT(ui), GUIDANCE_STATE_KEY, NULL);
		g_propagate_prefixed_error(error, g_steal_pointer(&local), "guidance: ");
		return FALSE;
	}
	lf_ui_frame_set_script(root, LF_UI_SCRIPT_ON_UPDATE, on_hud_update, ui, NULL);
	return TRUE;
}

/* --- actions --- */

gboolean
lf_ui_guidance_handle_action(
	LfUiManager *ui,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);
	g_return_val_if_fail(action != NULL, FALSE);

	if (guidance_state(ui) == NULL)
		return FALSE;
	if (strcmp(action, "quest-log") != 0)
		return FALSE;
	if (lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG))
		return lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_QUEST_LOG);
	return lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_QUEST_LOG);
}

void
lf_ui_guidance_set_view(
	LfUiManager  *ui,
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy
){
	GuidanceState *state;

	g_return_if_fail(LF_IS_UI_MANAGER(ui));
	g_return_if_fail(eye != NULL && target != NULL);

	state = guidance_state(ui);
	if (state == NULL)
		return;
	memcpy(state->eye, eye, sizeof(state->eye));
	memcpy(state->target, target, sizeof(state->target));
	state->fovy = fovy;
	state->view_valid = fovy > 0.0f;
}

/* --- queries --- */

gchar *
lf_ui_guidance_get_tracker_text(LfUiManager *ui)
{
	GuidanceState *state;
	GString *text;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = guidance_state(ui);
	if (state == NULL || !state->tracker_shown)
		return NULL;
	text = g_string_new(NULL);
	for (i = 0; i < state->tracker_lines->len; i++)
		g_string_append_printf(text, "%s%s", i > 0 ? "\n" : "",
		                       (const gchar *)g_ptr_array_index(state->tracker_lines, i));
	return g_string_free(text, FALSE);
}

const gchar *
lf_ui_guidance_get_herald_text(LfUiManager *ui)
{
	GuidanceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = guidance_state(ui);
	return state != NULL ? state->herald_text : NULL;
}

const gchar *
lf_ui_guidance_get_beacon_label(
	LfUiManager *ui,
	gfloat      *out_x,
	gfloat      *out_y,
	gboolean    *out_on_screen
){
	GuidanceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	state = guidance_state(ui);
	if (state == NULL || state->beacon_text == NULL)
		return NULL;
	if (out_x != NULL)
		*out_x = state->beacon_x;
	if (out_y != NULL)
		*out_y = state->beacon_y;
	if (out_on_screen != NULL)
		*out_on_screen = state->beacon_on_screen;
	return state->beacon_text;
}

gboolean
lf_ui_guidance_get_compass_mark(
	LfUiManager *ui,
	gfloat      *out_lerp
){
	GuidanceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), FALSE);

	state = guidance_state(ui);
	if (state == NULL || !state->mark_shown)
		return FALSE;
	if (out_lerp != NULL)
		*out_lerp = state->mark_lerp;
	return TRUE;
}

guint
lf_ui_guidance_get_pending_asks(LfUiManager *ui)
{
	GuidanceState *state;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), 0);

	state = guidance_state(ui);
	return state != NULL ? state->asks->len : 0;
}
