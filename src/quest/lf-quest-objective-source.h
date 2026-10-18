/*
 * lf-quest-objective-source.h - objectives that are not QBN quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/guidance.org, "Other objective sources").
 * #LfQuestGuidance reads the quest log, the tracker, the map marks and
 * the 3D waypoint from the quest machine's runs; an
 * #LfQuestObjectiveSource adds runs of its own (world quests, later
 * hunts and events) under uids at or above
 * %LF_QUEST_OBJECTIVE_SOURCE_UID_BASE, so the log lists them, the
 * tracker follows them and the waypoint points at their targets with
 * the same steps as a quest's (travel, the exit, the target).
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_QUEST_OBJECTIVE_SOURCE_H
#define LF_QUEST_OBJECTIVE_SOURCE_H

#include <glib-object.h>

#include "quest/lf-quest-guidance.h"

G_BEGIN_DECLS

/**
 * LF_QUEST_OBJECTIVE_SOURCE_UID_BASE:
 *
 * The first uid an objective source may hand out; the quest machine's
 * runs stay below it.
 */
#define LF_QUEST_OBJECTIVE_SOURCE_UID_BASE (G_GUINT64_CONSTANT(1) << 62)

#define LF_TYPE_QUEST_OBJECTIVE_SOURCE (lf_quest_objective_source_get_type())
G_DECLARE_INTERFACE(LfQuestObjectiveSource, lf_quest_objective_source, LF, QUEST_OBJECTIVE_SOURCE, GObject)

/**
 * LfQuestObjectiveSourceInterface:
 * @parent_iface: the parent interface
 * @owns: whether a uid is one of the source's runs that is still going
 * @list_uids: the source's runs for the log, in any order
 * @get_log_item: a run's log row with its objectives (the guidance
 *   fills @tracked and @abandoned)
 * @get_target: where an objective's target is in the active space
 *   (engine position), when it is there
 * @get_map_marks: (nullable): objectives to mark on the maps whether
 *   tracked or not (a board's offers); %NULL: only the tracked ones
 *
 * A provider of objectives for the quest log and the guidance.  Emit
 * #LfQuestObjectiveSource::changed when runs come, go or progress.
 */
struct _LfQuestObjectiveSourceInterface {
	GTypeInterface parent_iface;

	gboolean         (*owns)          (LfQuestObjectiveSource *self,
	                                   guint64                 uid);
	guint64         *(*list_uids)     (LfQuestObjectiveSource *self,
	                                   guint                  *n_uids);
	LfQuestLogItem  *(*get_log_item)  (LfQuestObjectiveSource *self,
	                                   guint64                 uid);
	gboolean         (*get_target)    (LfQuestObjectiveSource *self,
	                                   guint64                 uid,
	                                   const LfQuestObjective *objective,
	                                   gfloat                 *out_position);
	GPtrArray       *(*get_map_marks) (LfQuestObjectiveSource *self);

	/*< private >*/
	gpointer padding[8];
};

/**
 * LfQuestObjectiveSource::changed:
 * @source: the source
 *
 * Its runs changed (one came, went or progressed); the guidance
 * re-reads its log.
 */

/**
 * lf_quest_objective_source_owns:
 * @self: an #LfQuestObjectiveSource
 * @uid: a uid
 *
 * Returns: %TRUE when @uid is one of the source's runs still going
 */
gboolean
lf_quest_objective_source_owns(
	LfQuestObjectiveSource *self,
	guint64                 uid
);

/**
 * lf_quest_objective_source_list_uids:
 * @self: an #LfQuestObjectiveSource
 * @n_uids: (out): the count
 *
 * Returns: (transfer full) (array length=n_uids): the runs for the log
 */
guint64 *
lf_quest_objective_source_list_uids(
	LfQuestObjectiveSource *self,
	guint                  *n_uids
);

/**
 * lf_quest_objective_source_get_log_item:
 * @self: an #LfQuestObjectiveSource
 * @uid: one of its runs
 *
 * Returns: (transfer full) (nullable): the run's log row, %NULL when
 *   the source does not own @uid
 */
LfQuestLogItem *
lf_quest_objective_source_get_log_item(
	LfQuestObjectiveSource *self,
	guint64                 uid
);

/**
 * lf_quest_objective_source_get_target:
 * @self: an #LfQuestObjectiveSource
 * @uid: one of its runs
 * @objective: one of the run's objectives
 * @out_position: (out caller-allocates) (array fixed-size=3): the
 *   target's engine position
 *
 * Returns: %TRUE when the target is in the active space
 */
gboolean
lf_quest_objective_source_get_target(
	LfQuestObjectiveSource *self,
	guint64                 uid,
	const LfQuestObjective *objective,
	gfloat                 *out_position
);

/**
 * lf_quest_objective_source_get_map_marks:
 * @self: an #LfQuestObjectiveSource
 *
 * Returns: (transfer container) (element-type LfQuestObjective): the
 *   objectives the source marks on the maps untracked (empty when the
 *   source marks only tracked runs)
 */
GPtrArray *
lf_quest_objective_source_get_map_marks(LfQuestObjectiveSource *self);

/**
 * lf_quest_objective_source_changed:
 * @self: an #LfQuestObjectiveSource
 *
 * Emits #LfQuestObjectiveSource::changed (for implementations).
 */
void
lf_quest_objective_source_changed(LfQuestObjectiveSource *self);

/* --- the guidance's sources (lf-quest-guidance.c) --- */

/**
 * lf_quest_guidance_add_source:
 * @self: an #LfQuestGuidance
 * @source: (type LfQuestObjectiveSource): an objective source (a
 *   reference is kept)
 *
 * Adds the runs of @source (uids from
 * %LF_QUEST_OBJECTIVE_SOURCE_UID_BASE) to the log, the tracker, the
 * marks and the waypoint; its "changed" signal emits
 * #LfQuestGuidance::changed.  Such runs cannot be abandoned.
 *
 * Returns: %FALSE when @source was added already
 */
gboolean
lf_quest_guidance_add_source(
	LfQuestGuidance        *self,
	LfQuestObjectiveSource *source
);

/**
 * lf_quest_guidance_remove_source:
 * @self: an #LfQuestGuidance
 * @source: (type LfQuestObjectiveSource): a source added before
 *
 * Its tracked runs are untracked first.
 *
 * Returns: %TRUE when @source was there
 */
gboolean
lf_quest_guidance_remove_source(
	LfQuestGuidance        *self,
	LfQuestObjectiveSource *source
);

/**
 * lf_quest_guidance_get_source_count:
 * @self: an #LfQuestGuidance
 *
 * Returns: the objective sources added
 */
guint
lf_quest_guidance_get_source_count(LfQuestGuidance *self);

/**
 * lf_quest_guidance_find_source:
 * @self: an #LfQuestGuidance
 * @uid: a uid
 *
 * Returns: (transfer none) (nullable) (type LfQuestObjectiveSource): the
 *   source that owns @uid (a run still going)
 */
LfQuestObjectiveSource *
lf_quest_guidance_find_source(
	LfQuestGuidance *self,
	guint64          uid
);

G_END_DECLS

#endif /* LF_QUEST_OBJECTIVE_SOURCE_H */
