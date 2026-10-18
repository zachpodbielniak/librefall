/*
 * lf-quest-objective-source.c - objectives that are not QBN quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  The interface's dispatchers: a missing method reads
 * as "nothing" (no runs, no row, no target, no marks), so a source only
 * implements what it has.
 */

#include "librefall.h"

G_DEFINE_INTERFACE(LfQuestObjectiveSource, lf_quest_objective_source, G_TYPE_OBJECT)

enum {
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
lf_quest_objective_source_default_init(LfQuestObjectiveSourceInterface *iface)
{
	(void)iface;
	signals[SIGNAL_CHANGED] = g_signal_new("changed", LF_TYPE_QUEST_OBJECTIVE_SOURCE, G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
}

gboolean
lf_quest_objective_source_owns(
	LfQuestObjectiveSource *self,
	guint64                 uid
){
	LfQuestObjectiveSourceInterface *iface;

	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self), FALSE);

	iface = LF_QUEST_OBJECTIVE_SOURCE_GET_IFACE(self);
	return iface->owns != NULL && iface->owns(self, uid);
}

guint64 *
lf_quest_objective_source_list_uids(
	LfQuestObjectiveSource *self,
	guint                  *n_uids
){
	LfQuestObjectiveSourceInterface *iface;

	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self), NULL);
	g_return_val_if_fail(n_uids != NULL, NULL);

	iface = LF_QUEST_OBJECTIVE_SOURCE_GET_IFACE(self);
	*n_uids = 0;
	if (iface->list_uids == NULL)
		return g_new0(guint64, 1);
	return iface->list_uids(self, n_uids);
}

LfQuestLogItem *
lf_quest_objective_source_get_log_item(
	LfQuestObjectiveSource *self,
	guint64                 uid
){
	LfQuestObjectiveSourceInterface *iface;

	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self), NULL);

	iface = LF_QUEST_OBJECTIVE_SOURCE_GET_IFACE(self);
	if (iface->get_log_item == NULL)
		return NULL;
	return iface->get_log_item(self, uid);
}

gboolean
lf_quest_objective_source_get_target(
	LfQuestObjectiveSource *self,
	guint64                 uid,
	const LfQuestObjective *objective,
	gfloat                 *out_position
){
	LfQuestObjectiveSourceInterface *iface;

	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self), FALSE);
	g_return_val_if_fail(objective != NULL, FALSE);
	g_return_val_if_fail(out_position != NULL, FALSE);

	iface = LF_QUEST_OBJECTIVE_SOURCE_GET_IFACE(self);
	return iface->get_target != NULL && iface->get_target(self, uid, objective, out_position);
}

GPtrArray *
lf_quest_objective_source_get_map_marks(LfQuestObjectiveSource *self)
{
	LfQuestObjectiveSourceInterface *iface;
	GPtrArray *marks;

	g_return_val_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self), NULL);

	iface = LF_QUEST_OBJECTIVE_SOURCE_GET_IFACE(self);
	marks = iface->get_map_marks != NULL ? iface->get_map_marks(self) : NULL;
	if (marks == NULL)
		marks = g_ptr_array_new_with_free_func((GDestroyNotify)lf_quest_objective_free);
	return marks;
}

void
lf_quest_objective_source_changed(LfQuestObjectiveSource *self)
{
	g_return_if_fail(LF_IS_QUEST_OBJECTIVE_SOURCE(self));

	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}
