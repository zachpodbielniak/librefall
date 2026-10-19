/*
 * lf-skill-tracker.c - the skills tracker's model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.5.  The rows read the player as the skill checks do
 * (lf_player_get_scaled_skill_uses() against
 * lf_player_get_skill_uses_needed(), lf_player_can_raise_skill()); the
 * level's progress follows lf_formulas_player_level(); the recent gains
 * come from %LF_HOOK_SKILL_RAISED and are saved in "skill-gains".  See
 * docs/ui/character-windows.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <string.h>

#define TRACKER_DATA_KEY   "lf-skill-tracker"
#define TRACKER_HOOK_OWNER "skill-tracker"

/* --- the boxed rows --- */

LfSkillProgress *
lf_skill_progress_copy(const LfSkillProgress *progress)
{
	LfSkillProgress *copy;

	g_return_val_if_fail(progress != NULL, NULL);

	copy = g_new(LfSkillProgress, 1);
	*copy = *progress;
	copy->name = g_strdup(progress->name);
	return copy;
}

void
lf_skill_progress_free(LfSkillProgress *progress)
{
	if (progress == NULL)
		return;
	g_free(progress->name);
	g_free(progress);
}

G_DEFINE_BOXED_TYPE(LfSkillProgress, lf_skill_progress, lf_skill_progress_copy, lf_skill_progress_free)

LfSkillGain *
lf_skill_gain_copy(const LfSkillGain *gain)
{
	g_return_val_if_fail(gain != NULL, NULL);
	return (LfSkillGain *)g_memdup2(gain, sizeof(LfSkillGain));
}

void
lf_skill_gain_free(LfSkillGain *gain)
{
	g_free(gain);
}

G_DEFINE_BOXED_TYPE(LfSkillGain, lf_skill_gain, lf_skill_gain_copy, lf_skill_gain_free)

/* --- names, groups and the level-up sum --- */

/* "short-blade" -> "Short Blade"; Hand-to-Hand keeps its hyphens */
gchar *
lf_skill_get_display_name(LfSkill skill)
{
	const gchar *nick;
	gboolean start;
	gchar *text;
	gchar *p;

	nick = lf_enum_to_nick(LF_TYPE_SKILL, (gint)skill);
	if (nick == NULL)
		return g_strdup("");
	if (strcmp(nick, "hand-to-hand") == 0)
		return g_strdup("Hand-to-Hand");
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

static gboolean
in_list(
	const LfSkill *list,
	guint          count,
	LfSkill        skill
){
	guint i;

	for (i = 0; i < count; i++)
		if (list[i] == skill)
			return TRUE;
	return FALSE;
}

static LfSkillGroup
skill_group(
	LfCareer *career,
	LfSkill   skill
){
	if (career == NULL)
		return LF_SKILL_GROUP_MISCELLANEOUS;
	if (in_list(career->primary_skills, 3, skill))
		return LF_SKILL_GROUP_PRIMARY;
	if (in_list(career->major_skills, 3, skill))
		return LF_SKILL_GROUP_MAJOR;
	if (in_list(career->minor_skills, 6, skill))
		return LF_SKILL_GROUP_MINOR;
	return LF_SKILL_GROUP_MISCELLANEOUS;
}

/*
 * counts_for_level:
 * As lf_player_get_level_up_skill_sum() adds: every primary skill; the
 * major skills but the first of the lowest; the first of the highest
 * minor skills.
 */
static gboolean
counts_for_level(
	LfEntity *entity,
	LfCareer *career,
	LfSkill   skill
){
	LfSkill pick;
	gint best;
	guint i;

	if (career == NULL)
		return FALSE;
	switch (skill_group(career, skill)) {
	case LF_SKILL_GROUP_PRIMARY:
		return TRUE;
	case LF_SKILL_GROUP_MAJOR:
		pick = LF_SKILL_NONE;
		best = 0;
		for (i = 0; i < 3; i++) {
			LfSkill s = career->major_skills[i];

			if (s < 0 || s >= LF_SKILL_COUNT)
				continue;
			if (pick == LF_SKILL_NONE || lf_entity_get_skill(entity, s) < best) {
				pick = s;
				best = lf_entity_get_skill(entity, s);
			}
		}
		return skill != pick;
	case LF_SKILL_GROUP_MINOR:
		pick = LF_SKILL_NONE;
		best = -1;
		for (i = 0; i < 6; i++) {
			LfSkill s = career->minor_skills[i];

			if (s < 0 || s >= LF_SKILL_COUNT)
				continue;
			if (lf_entity_get_skill(entity, s) > best) {
				pick = s;
				best = lf_entity_get_skill(entity, s);
			}
		}
		return skill == pick;
	case LF_SKILL_GROUP_MISCELLANEOUS:
	default:
		return FALSE;
	}
}

LfSkillProgress *
lf_skill_progress_new(
	LfPlayer *player,
	LfSkill   skill
){
	LfSkillProgress *row;
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_PLAYER(player), NULL);
	g_return_val_if_fail(skill >= 0 && skill < LF_SKILL_COUNT, NULL);

	entity = LF_ENTITY(player);
	row = g_new0(LfSkillProgress, 1);
	row->skill = skill;
	row->name = lf_skill_get_display_name(skill);
	row->group = skill_group(lf_entity_get_career(entity), skill);
	row->value = lf_entity_get_skill(entity, skill);
	row->uses = lf_player_get_scaled_skill_uses(player, skill);
	row->needed = MAX(lf_player_get_skill_uses_needed(player, skill), 1);
	row->maxed = !lf_player_can_raise_skill(player, skill);
	row->levels = counts_for_level(entity, lf_entity_get_career(entity), skill);
	/* M11 (U11.4): the permanent value, the climb past 100, its title */
	row->base = lf_entity_get_base_skill(entity, skill);
	row->past_cap = lf_player_get_softcap(player) &&
	                lf_skill_softcap_can_pass(lf_entity_get_career(entity), skill);
	row->title = lf_skill_softcap_title(row->base);
	if (lf_player_get_leveling(player) == LF_LEVELING_MODE_REMASTERED)
		row->levels = TRUE;
	if (row->maxed)
		row->fraction = 1.0;
	else if (row->base >= LF_SKILL_SOFT_CAP)
		row->fraction = CLAMP(lf_player_get_skill_progress(player, skill) +
		                      (gdouble)row->uses / (gdouble)row->needed, 0.0, 1.0);
	else
		row->fraction = CLAMP((gdouble)row->uses / (gdouble)row->needed, 0.0, 1.0);
	return row;
}

static gint
compare_rows(
	gconstpointer a,
	gconstpointer b
){
	const LfSkillProgress *x = *(const LfSkillProgress * const *)a;
	const LfSkillProgress *y = *(const LfSkillProgress * const *)b;

	if (x->group != y->group)
		return (gint)x->group - (gint)y->group;
	return g_ascii_strcasecmp(x->name, y->name);
}

GPtrArray *
lf_skill_progress_collect(LfPlayer *player)
{
	GPtrArray *rows;
	gint i;

	g_return_val_if_fail(LF_IS_PLAYER(player), NULL);

	rows = g_ptr_array_new_with_free_func((GDestroyNotify)lf_skill_progress_free);
	for (i = 0; i < LF_SKILL_COUNT; i++)
		g_ptr_array_add(rows, lf_skill_progress_new(player, (LfSkill)i));
	g_ptr_array_sort(rows, compare_rows);
	return rows;
}

void
lf_level_progress_get(
	LfPlayer        *player,
	LfLevelProgress *out
){
	gint start;

	g_return_if_fail(LF_IS_PLAYER(player));
	g_return_if_fail(out != NULL);

	/* M11 (U11.4): a remastered level every 10 skill points gained */
	if (lf_player_get_leveling(player) == LF_LEVELING_MODE_REMASTERED) {
		out->level = lf_entity_get_level(LF_ENTITY(player));
		out->sum = lf_player_get_skill_gains(player);
		out->level_sum = (out->level - 1) * LF_REMASTERED_POINTS_PER_LEVEL;
		out->next_sum = out->level_sum + LF_REMASTERED_POINTS_PER_LEVEL;
		out->fraction = CLAMP((gdouble)(out->sum - out->level_sum) /
		                      (gdouble)LF_REMASTERED_POINTS_PER_LEVEL, 0.0, 1.0);
		return;
	}

	/* level L is reached at sum >= start + 15 L - 28 (lf_formulas_player_level) */
	start = lf_player_get_starting_level_up_skill_sum(player);
	out->level = lf_entity_get_level(LF_ENTITY(player));
	out->sum = lf_player_get_level_up_skill_sum(player);
	out->level_sum = start + 15 * out->level - 28;
	out->next_sum = out->level_sum + 15;
	out->fraction = CLAMP((gdouble)(out->sum - out->level_sum) / 15.0, 0.0, 1.0);
}

/* --- the tracker --- */

struct _LfSkillTracker {
	GObject     parent_instance;

	GArray     *gains;      /* LfSkillGain, oldest first */
	LfSession  *session;    /* weak */
	LfHookBus  *hooks;      /* owned, attached trackers only */
	GArray     *hook_ids;   /* guint */
	gint        known[LF_SKILL_COUNT];  /* G7: the base values last seen, -1 unknown */
};

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_TYPE(LfSkillTracker, lf_skill_tracker, G_TYPE_OBJECT)

static void
lf_skill_tracker_dispose(GObject *object)
{
	LfSkillTracker *self;
	guint i;

	self = LF_SKILL_TRACKER(object);
	if (self->hooks != NULL) {
		for (i = 0; i < self->hook_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->hook_ids, guint, i));
		g_array_set_size(self->hook_ids, 0);
		g_clear_object(&self->hooks);
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_skill_tracker_parent_class)->dispose(object);
}

static void
lf_skill_tracker_finalize(GObject *object)
{
	LfSkillTracker *self;

	self = LF_SKILL_TRACKER(object);
	g_array_unref(self->gains);
	g_array_unref(self->hook_ids);
	G_OBJECT_CLASS(lf_skill_tracker_parent_class)->finalize(object);
}

static void
lf_skill_tracker_class_init(LfSkillTrackerClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_skill_tracker_dispose;
	object_class->finalize = lf_skill_tracker_finalize;

	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

/* the base values are read afresh on the next tick (a new game, a load) */
static void
forget_known(LfSkillTracker *self)
{
	gint i;

	for (i = 0; i < LF_SKILL_COUNT; i++)
		self->known[i] = -1;
}

static void
lf_skill_tracker_init(LfSkillTracker *self)
{
	self->gains = g_array_new(FALSE, FALSE, sizeof(LfSkillGain));
	self->hook_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	forget_known(self);
}

LfSkillTracker *
lf_skill_tracker_new(void)
{
	return (LfSkillTracker *)g_object_new(LF_TYPE_SKILL_TRACKER, NULL);
}

void
lf_skill_tracker_record(
	LfSkillTracker *self,
	LfSkill         skill,
	gint            value,
	guint64         when
){
	LfSkillGain gain;

	g_return_if_fail(LF_IS_SKILL_TRACKER(self));
	g_return_if_fail(skill >= 0 && skill < LF_SKILL_COUNT);

	gain.skill = skill;
	gain.value = value;
	gain.when = when;
	g_array_append_val(self->gains, gain);
	if (self->gains->len > LF_SKILL_TRACKER_RECENT_GAINS)
		g_array_remove_range(self->gains, 0, self->gains->len - LF_SKILL_TRACKER_RECENT_GAINS);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

GPtrArray *
lf_skill_tracker_get_gains(LfSkillTracker *self)
{
	GPtrArray *gains;
	guint i;

	g_return_val_if_fail(LF_IS_SKILL_TRACKER(self), NULL);

	gains = g_ptr_array_new_with_free_func((GDestroyNotify)lf_skill_gain_free);
	for (i = self->gains->len; i > 0; i--)
		g_ptr_array_add(gains, lf_skill_gain_copy(&g_array_index(self->gains, LfSkillGain, i - 1)));
	return gains;
}

gint
lf_skill_tracker_count_recent(
	LfSkillTracker *self,
	LfSkill         skill
){
	gint count;
	guint i;

	g_return_val_if_fail(LF_IS_SKILL_TRACKER(self), 0);

	count = 0;
	for (i = 0; i < self->gains->len; i++)
		if (g_array_index(self->gains, LfSkillGain, i).skill == skill)
			count++;
	return count;
}

GPtrArray *
lf_skill_tracker_collect(
	LfSkillTracker *self,
	LfPlayer       *player
){
	GPtrArray *rows;
	guint i;

	g_return_val_if_fail(self == NULL || LF_IS_SKILL_TRACKER(self), NULL);
	g_return_val_if_fail(LF_IS_PLAYER(player), NULL);

	rows = lf_skill_progress_collect(player);
	for (i = 0; self != NULL && i < rows->len; i++) {
		LfSkillProgress *row = (LfSkillProgress *)g_ptr_array_index(rows, i);

		row->recent = lf_skill_tracker_count_recent(self, row->skill);
	}
	return rows;
}

void
lf_skill_tracker_reset(LfSkillTracker *self)
{
	g_return_if_fail(LF_IS_SKILL_TRACKER(self));

	g_array_set_size(self->gains, 0);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

GVariant *
lf_skill_tracker_save_state(LfSkillTracker *self)
{
	GVariantBuilder builder;
	guint i;

	g_return_val_if_fail(LF_IS_SKILL_TRACKER(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a(sit)"));
	for (i = 0; i < self->gains->len; i++) {
		const LfSkillGain *gain = &g_array_index(self->gains, LfSkillGain, i);

		g_variant_builder_add(&builder, "(sit)", lf_enum_to_nick(LF_TYPE_SKILL, (gint)gain->skill),
		                      (gint32)gain->value, (guint64)gain->when);
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

gboolean
lf_skill_tracker_restore_state(
	LfSkillTracker  *self,
	GVariant        *state,
	GError         **error
){
	GVariantIter iter;
	const gchar *nick;
	gint32 value;
	guint64 when;

	g_return_val_if_fail(LF_IS_SKILL_TRACKER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a(sit)"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "skill gains of type %s, expected a(sit)",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	g_array_set_size(self->gains, 0);
	g_variant_iter_init(&iter, state);
	while (g_variant_iter_next(&iter, "(&sit)", &nick, &value, &when)) {
		LfSkillGain gain;
		gint skill;

		/* a skill a later version renamed is dropped, not the section */
		if (!lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill) || skill < 0 || skill >= LF_SKILL_COUNT)
			continue;
		gain.skill = (LfSkill)skill;
		gain.value = value;
		gain.when = when;
		g_array_append_val(self->gains, gain);
	}
	if (self->gains->len > LF_SKILL_TRACKER_RECENT_GAINS)
		g_array_remove_range(self->gains, 0, self->gains->len - LF_SKILL_TRACKER_RECENT_GAINS);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

/* --- attached to a session --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_skill_tracker_save_state(LF_SKILL_TRACKER(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the gains list, never the character */
	if (!lf_skill_tracker_restore_state(LF_SKILL_TRACKER(user_data), state, &local))
		g_message("skill tracker: save section skipped: %s", local->message);
	return TRUE;
}

static gboolean
on_skill_raised(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSkillTracker *self;
	const gchar *nick;
	guint64 when;
	gint skill;

	self = LF_SKILL_TRACKER(user_data);
	if (!LF_IS_PLAYER(lf_hook_event_get_subject(event)))
		return FALSE;
	nick = lf_hook_event_get_string(event, "skill");
	if (nick == NULL || !lf_enum_from_nick(LF_TYPE_SKILL, nick, &skill))
		return FALSE;
	when = self->session != NULL && lf_session_get_world_time(self->session) != NULL ?
	       lf_world_time_to_seconds(lf_session_get_world_time(self->session)) : 0;
	lf_skill_tracker_record(self, (LfSkill)skill, (gint)lf_hook_event_get_int(event, "value", 0), when);
	/* the poll below must not count the same point again */
	self->known[skill] = MAX(self->known[skill], (gint)lf_hook_event_get_int(event, "value", 0));
	return FALSE;
}

/*
 * on_post_update:
 * G7: gains beyond the skill checks.  Every tick the player's base skills
 * are compared with the values last seen; a skill that rose without a
 * %LF_HOOK_SKILL_RAISED (a script's lf.progression.set_base_skill(), a
 * quest's or a mod's reward, a potion) is a gain too.  The first sight of
 * a game (new, loaded) only takes the values.
 */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSkillTracker *self;
	LfPlayer *player;
	guint64 when;
	gint skill;

	(void)event;
	self = LF_SKILL_TRACKER(user_data);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	if (player == NULL)
		return FALSE;
	when = lf_session_get_world_time(self->session) != NULL ?
	       lf_world_time_to_seconds(lf_session_get_world_time(self->session)) : 0;
	for (skill = 0; skill < LF_SKILL_COUNT; skill++) {
		gint value;

		value = lf_entity_get_base_skill(LF_ENTITY(player), (LfSkill)skill);
		if (self->known[skill] >= 0 && value > self->known[skill])
			lf_skill_tracker_record(self, (LfSkill)skill, value, when);
		self->known[skill] = value;
	}
	return FALSE;
}

/* a loaded game's skills are the new baseline */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	forget_known(LF_SKILL_TRACKER(user_data));
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_skill_tracker_reset(LF_SKILL_TRACKER(user_data));
	forget_known(LF_SKILL_TRACKER(user_data));
	return FALSE;
}

static void
connect_hook(
	LfSkillTracker *self,
	LfHookPoint     point,
	LfHookFunc      func,
	gint            priority
){
	guint id;

	id = lf_hook_bus_connect_full(self->hooks, point, TRACKER_HOOK_OWNER, func, self, NULL, priority);
	g_array_append_val(self->hook_ids, id);
}

LfSkillTracker *
lf_skill_tracker_attach(LfSession *session)
{
	LfSkillTracker *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_skill_tracker_get_for_session(session);
	if (self != NULL)
		return self;
	self = lf_skill_tracker_new();
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), TRACKER_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_SKILL_RAISED, on_skill_raised, 0);
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -95);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, LF_HOOK_PRIORITY_LATE);
		connect_hook(self, LF_HOOK_LOAD, on_load, LF_HOOK_PRIORITY_LATE);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_SKILL_TRACKER_SAVE_SECTION, LF_SAVE_VERSION_SKILL_GAINS,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfSkillTracker *
lf_skill_tracker_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfSkillTracker *)g_object_get_data(G_OBJECT(session), TRACKER_DATA_KEY);
}
