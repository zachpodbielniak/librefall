/*
 * lf-world-quest-objectives.h - the seven world quest objective kinds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org, "Objectives").  The
 * final subclasses of #LfWorldQuestObjective, one per #LfWorldQuestKind;
 * lf_world_quest_objective_new_for_kind() makes them.
 *
 * - #LfWorldQuestKill: one named elite at the anchor (promoted through
 *   #LfFoes when the session has it); done when it dies.
 * - #LfWorldQuestGather: nodes (piles of one item each) scattered round
 *   the anchor; each one taken counts.
 * - #LfWorldQuestRescue: a captive with guards; free the captive (click)
 *   once the guards are down.
 * - #LfWorldQuestEscort: a traveller walks from the anchor to the end of
 *   its stretch while the player stays near (an ambush halfway).
 * - #LfWorldQuestDeliver: a parcel handed over when the quest is taken
 *   up, for a recipient waiting at the town's anchor (click while
 *   carrying it).
 * - #LfWorldQuestClearCamp: the camp's foes round the anchor; each
 *   defeated counts.
 * - #LfWorldQuestDefend: waves of foes at the town's gate, one after
 *   another; each wave held counts.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_QUEST_OBJECTIVES_H
#define LF_WORLD_QUEST_OBJECTIVES_H

#include <glib-object.h>

#include "worldquests/lf-world-quest-objective.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_QUEST_ESCORT_LENGTH:
 *
 * Metres an escort walks when no road network is known at its anchor
 * (a straight path north east of the anchor, the fallback of
 * %LF_WORLD_QUEST_ESCORT_ROAD_LENGTH's road walk).
 */
#define LF_WORLD_QUEST_ESCORT_LENGTH (90.0f)

/**
 * LF_WORLD_QUEST_ESCORT_ROAD_LENGTH:
 *
 * Metres an escort walks when its anchor lies on one of M10's roads or
 * tracks: that much of the road's arm, from the pixel's centre towards
 * the neighbouring pixel the arm leads to.
 */
#define LF_WORLD_QUEST_ESCORT_ROAD_LENGTH (600.0f)

/**
 * LF_WORLD_QUEST_ESCORT_ROAD_SPEED:
 *
 * Metres per second an escorted traveller walks along a road (a brisk
 * pace; the player keeps within %LF_WORLD_QUEST_ESCORT_LEASH).
 */
#define LF_WORLD_QUEST_ESCORT_ROAD_SPEED (2.4f)

/**
 * LF_WORLD_QUEST_ESCORT_SPEED:
 *
 * Metres per second an escorted traveller walks.
 */
#define LF_WORLD_QUEST_ESCORT_SPEED (1.6f)

/**
 * LF_WORLD_QUEST_ESCORT_LEASH:
 *
 * The traveller walks only while the player is within this many metres.
 */
#define LF_WORLD_QUEST_ESCORT_LEASH (15.0f)

/**
 * LF_WORLD_QUEST_DEFEND_PAUSE:
 *
 * Seconds between a wave's last foe falling and the next wave.
 */
#define LF_WORLD_QUEST_DEFEND_PAUSE (5.0)

#define LF_TYPE_WORLD_QUEST_KILL (lf_world_quest_kill_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestKill, lf_world_quest_kill, LF, WORLD_QUEST_KILL, LfWorldQuestObjective)

/**
 * lf_world_quest_kill_get_foe:
 * @self: a kill objective
 *
 * Returns: the load id of the elite while it stands in the active
 *   space, 0 otherwise
 */
guint64
lf_world_quest_kill_get_foe(LfWorldQuestKill *self);

#define LF_TYPE_WORLD_QUEST_GATHER (lf_world_quest_gather_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestGather, lf_world_quest_gather, LF, WORLD_QUEST_GATHER, LfWorldQuestObjective)

/**
 * lf_world_quest_gather_is_collected:
 * @self: a gather objective
 * @node: a node, below the total
 *
 * Returns: %TRUE when that node was taken
 */
gboolean
lf_world_quest_gather_is_collected(
	LfWorldQuestGather *self,
	guint               node
);

#define LF_TYPE_WORLD_QUEST_RESCUE (lf_world_quest_rescue_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestRescue, lf_world_quest_rescue, LF, WORLD_QUEST_RESCUE, LfWorldQuestObjective)

/**
 * lf_world_quest_rescue_get_guards_left:
 * @self: a rescue objective
 *
 * Returns: guards not yet defeated
 */
gint
lf_world_quest_rescue_get_guards_left(LfWorldQuestRescue *self);

#define LF_TYPE_WORLD_QUEST_ESCORT (lf_world_quest_escort_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestEscort, lf_world_quest_escort, LF, WORLD_QUEST_ESCORT, LfWorldQuestObjective)

/**
 * lf_world_quest_escort_get_fraction:
 * @self: an escort objective
 *
 * Returns: the share of the stretch walked, 0 .. 1
 */
gdouble
lf_world_quest_escort_get_fraction(LfWorldQuestEscort *self);

/**
 * lf_world_quest_escort_get_on_road:
 * @self: an escort objective
 *
 * Returns: %TRUE when the escort follows one of M10's roads or tracks
 *   (known once it has stood up in the world), %FALSE for the straight
 *   fallback
 */
gboolean
lf_world_quest_escort_get_on_road(LfWorldQuestEscort *self);

/**
 * lf_world_quest_escort_get_length:
 * @self: an escort objective
 *
 * Returns: the stretch's length in metres (%LF_WORLD_QUEST_ESCORT_ROAD_LENGTH
 *   on a road, %LF_WORLD_QUEST_ESCORT_LENGTH otherwise)
 */
gfloat
lf_world_quest_escort_get_length(LfWorldQuestEscort *self);

/**
 * lf_world_quest_escort_heading:
 * @arms: the compass bits (%LF_ROAD_DIR_N and the others) of the road
 *   arms leaving a map pixel
 * @pick: a number that chooses among several arms (the quest's uid)
 * @east: (out): the arm's unit direction east
 * @north: (out): the arm's unit direction north
 *
 * The direction an escort walks: the @pick-th set arm of the pixel
 * (the arms in clockwise order from north), as a unit vector.
 *
 * Returns: %FALSE when @arms holds no arm
 */
gboolean
lf_world_quest_escort_heading(
	guint    arms,
	guint64  pick,
	gfloat  *east,
	gfloat  *north
);

#define LF_TYPE_WORLD_QUEST_DELIVER (lf_world_quest_deliver_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestDeliver, lf_world_quest_deliver, LF, WORLD_QUEST_DELIVER, LfWorldQuestObjective)

/**
 * lf_world_quest_deliver_get_parcel:
 * @self: a delivery
 *
 * Returns: the uid of the parcel handed over, 0 before
 */
guint64
lf_world_quest_deliver_get_parcel(LfWorldQuestDeliver *self);

#define LF_TYPE_WORLD_QUEST_CLEAR_CAMP (lf_world_quest_clear_camp_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestClearCamp, lf_world_quest_clear_camp, LF, WORLD_QUEST_CLEAR_CAMP,
                     LfWorldQuestObjective)

#define LF_TYPE_WORLD_QUEST_DEFEND (lf_world_quest_defend_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuestDefend, lf_world_quest_defend, LF, WORLD_QUEST_DEFEND, LfWorldQuestObjective)

/**
 * lf_world_quest_defend_get_wave_alive:
 * @self: a defence
 *
 * Returns: the foes of the wave standing (as spawned; the update counts
 *   its deaths), 0 between waves
 */
guint
lf_world_quest_defend_get_wave_alive(LfWorldQuestDefend *self);

G_END_DECLS

#endif /* LF_WORLD_QUEST_OBJECTIVES_H */
