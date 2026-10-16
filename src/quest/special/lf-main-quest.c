/*
 * lf-main-quest.c - the main quest's special systems and the endings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0).  Real here: the object, the ending and completion
 * state with its save section, %LF_HOOK_GAME_COMPLETED, "play video" on
 * the session's cinematics, the story quest names and the endings'
 * global variables.  The functions marked "M7 contract stub: U7.1
 * implements it" are U7.1's.
 *
 * Ported facts from Daggerfall Unity (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop): Game/Questing/QuestMachine.cs
 * (IsProtectedQuest), StreamingAssets/Tables/Quests-GlobalVars.txt (the
 * ending variables 11 .. 18), Game/Questing/Actions/PlayVideo.cs (the
 * ANIM%04d.VID name).  See docs/licenses.org.
 */

#include "librefall.h"

#include <string.h>

struct _LfMainQuest {
	GObject     parent_instance;

	LfSession  *session;    /* weak: the session owns us */
	LfEnding    ending;
	gboolean    completed;
};

G_DEFINE_FINAL_TYPE(LfMainQuest, lf_main_quest, G_TYPE_OBJECT)

enum {
	SIGNAL_COMPLETED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the global quest variable of each ending, by LfEnding value
 * (Quests-GlobalVars.txt: GothrydEnding 11, AkorithiEnding 14,
 * EadwyreEnding 17, GortwogEnding 13, KingOfWormsEnding 12,
 * UnderkingEnding 16, BrisiennaEnding 18) */
static const gint ending_globals[] = {
	-1,  /* none */
	11,  /* daggerfall */
	14,  /* sentinel */
	17,  /* wayrest */
	13,  /* orsinium */
	12,  /* king-of-worms */
	16,  /* underking */
	18   /* blades */
};

static void
lf_main_quest_dispose(GObject *object)
{
	LfMainQuest *self;

	self = LF_MAIN_QUEST(object);
	lf_main_quest_detach(self);

	G_OBJECT_CLASS(lf_main_quest_parent_class)->dispose(object);
}

static void
lf_main_quest_class_init(LfMainQuestClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_main_quest_dispose;

	/*
	 * LfMainQuest::completed:
	 * The game was completed with an ending (after the hook).
	 */
	signals[SIGNAL_COMPLETED] = g_signal_new("completed", G_TYPE_FROM_CLASS(klass),
	                                         G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 1, LF_TYPE_ENDING);
}

static void
lf_main_quest_init(LfMainQuest *self)
{
	self->session = NULL;
	self->ending = LF_ENDING_NONE;
	self->completed = FALSE;
}

LfMainQuest *
lf_main_quest_new(LfSession *session)
{
	LfMainQuest *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMainQuest *)g_object_new(LF_TYPE_MAIN_QUEST, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

void
lf_main_quest_detach(LfMainQuest *self)
{
	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	g_clear_weak_pointer(&self->session);
}

/*
 * lf_main_quest_update:
 * M7 contract stub: U7.1 implements it (ending detection, the story's
 * hard-coded behaviours).
 */
void
lf_main_quest_update(
	LfMainQuest *self,
	gdouble      delta
){
	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	(void)delta;
}

void
lf_main_quest_reset(LfMainQuest *self)
{
	g_return_if_fail(LF_IS_MAIN_QUEST(self));

	self->ending = LF_ENDING_NONE;
	self->completed = FALSE;
}

LfEnding
lf_main_quest_get_ending(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), LF_ENDING_NONE);

	return self->ending;
}

gboolean
lf_main_quest_is_completed(LfMainQuest *self)
{
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);

	return self->completed;
}

/*
 * lf_main_quest_complete:
 * The hook carries quests.after-ending so a mod or a script sees what
 * the presentation will do next.
 */
void
lf_main_quest_complete(
	LfMainQuest *self,
	LfEnding     ending
){
	LfAfterEnding after;

	g_return_if_fail(LF_IS_MAIN_QUEST(self));
	g_return_if_fail(ending > LF_ENDING_NONE && ending <= LF_ENDING_BLADES);

	self->ending = ending;
	self->completed = TRUE;

	after = LF_AFTER_ENDING_CONTINUE;
	if (self->session != NULL) {
		LfHookBus *hooks;

		g_object_get(lf_session_get_config(self->session), "quests-after-ending", &after, NULL);
		hooks = lf_session_get_hooks(self->session);
		if (hooks != NULL && lf_hook_bus_get_handler_count(hooks, LF_HOOK_GAME_COMPLETED) > 0) {
			g_autoptr(LfHookEvent) event = NULL;

			event = lf_hook_event_new(LF_HOOK_GAME_COMPLETED);
			lf_hook_event_set_string(event, "ending", lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending));
			lf_hook_event_set_int(event, "global", lf_ending_get_global_var(ending));
			lf_hook_event_set_string(event, "after",
			                         lf_enum_to_nick(LF_TYPE_AFTER_ENDING, (gint)after));
			lf_hook_bus_emit(hooks, event);
		}
	}
	g_message("main quest: completed with the %s ending",
	          lf_enum_to_nick(LF_TYPE_ENDING, (gint)ending));
	g_signal_emit(self, signals[SIGNAL_COMPLETED], 0, (gint)ending);
}

/*
 * lf_main_quest_play_video:
 * Real for every video; U7.1 adds the ending reason.
 */
guint
lf_main_quest_play_video(
	LfMainQuest *self,
	gint         number,
	const gchar *quest
){
	LfCinematics *cinematics;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), 0);

	if (self->session == NULL)
		return 0;
	cinematics = lf_session_get_cinematics(self->session);
	if (cinematics == NULL)
		return 0;
	return lf_cinematics_request_video(cinematics, number, LF_CINEMATIC_REASON_QUEST, quest);
}

/*
 * lf_main_quest_play_song:
 * M7 contract stub: U7.1 implements it.
 */
gboolean
lf_main_quest_play_song(
	LfMainQuest  *self,
	const gchar  *name,
	GError      **error
){
	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "main quest: play song %s: not implemented (M7 U7.1)", name);
	return FALSE;
}

GVariant *
lf_main_quest_save_state(LfMainQuest *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_int32(LF_MAIN_QUEST_STATE_VERSION));
	g_variant_builder_add(&builder, "{sv}", "ending", g_variant_new_int32((gint32)self->ending));
	g_variant_builder_add(&builder, "{sv}", "completed", g_variant_new_boolean(self->completed));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/*
 * lf_main_quest_restore_state:
 * Validates everything before changing anything.
 */
gboolean
lf_main_quest_restore_state(
	LfMainQuest  *self,
	GVariant     *state,
	GError      **error
){
	g_autoptr(GVariant) ending = NULL;
	g_autoptr(GVariant) completed = NULL;
	gint32 value;

	g_return_val_if_fail(LF_IS_MAIN_QUEST(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE("a{sv}"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "main quest: the save state is not a dictionary");
		return FALSE;
	}
	ending = g_variant_lookup_value(state, "ending", G_VARIANT_TYPE_INT32);
	completed = g_variant_lookup_value(state, "completed", G_VARIANT_TYPE_BOOLEAN);
	value = ending != NULL ? g_variant_get_int32(ending) : (gint32)LF_ENDING_NONE;
	if (value < (gint32)LF_ENDING_NONE || value > (gint32)LF_ENDING_BLADES) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "main quest: ending %d is out of range", (gint)value);
		return FALSE;
	}
	self->ending = (LfEnding)value;
	self->completed = completed != NULL && g_variant_get_boolean(completed);
	return TRUE;
}

gboolean
lf_main_quest_is_story_quest(const gchar *name)
{
	if (name == NULL)
		return FALSE;
	return g_ascii_strncasecmp(name, LF_MAIN_QUEST_PREFIX, strlen(LF_MAIN_QUEST_PREFIX)) == 0;
}

gboolean
lf_main_quest_is_protected_quest(const gchar *name)
{
	if (name == NULL)
		return FALSE;
	return g_ascii_strcasecmp(name, "S0000999") == 0 ||
	       g_ascii_strcasecmp(name, "S0000977") == 0 ||
	       g_ascii_strcasecmp(name, "_BRISIEN") == 0;
}

/*
 * lf_main_quest_is_story_dungeon:
 * M7 contract stub: U7.1 implements it (data/tables/main-quest.yaml).
 */
gboolean
lf_main_quest_is_story_dungeon(guint32 location_id)
{
	(void)location_id;
	return FALSE;
}

/*
 * lf_main_quest_is_special_area:
 * M7 contract stub: U7.1 implements it.
 */
gboolean
lf_main_quest_is_special_area(const gchar *block_name)
{
	(void)block_name;
	return FALSE;
}

gint
lf_ending_get_global_var(LfEnding ending)
{
	if ((gint)ending < 0 || (guint)ending >= G_N_ELEMENTS(ending_globals))
		return -1;
	return ending_globals[ending];
}

LfEnding
lf_ending_from_global_var(gint global_var)
{
	guint i;

	for (i = 1; i < G_N_ELEMENTS(ending_globals); i++) {
		if (ending_globals[i] == global_var)
			return (LfEnding)i;
	}
	return LF_ENDING_NONE;
}
