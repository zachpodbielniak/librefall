/*
 * lf-world-quest.h - one world quest of a region's board
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org).  An #LfWorldQuest is a
 * template rolled onto a region's board: its spot (map pixel and anchor
 * in world coordinates, the town for a delivery or a defence), its
 * clock (game seconds it appeared and expires), its state and its
 * #LfWorldQuestObjective.  #LfWorldQuests owns them.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_QUEST_H
#define LF_WORLD_QUEST_H

#include <glib-object.h>

#include "worldquests/lf-world-quest-template.h"
#include "worldquests/lf-world-quest-objective.h"

G_BEGIN_DECLS

#define LF_TYPE_WORLD_QUEST (lf_world_quest_get_type())
G_DECLARE_FINAL_TYPE(LfWorldQuest, lf_world_quest, LF, WORLD_QUEST, GObject)

/**
 * LfWorldQuestSpot:
 * @region: the region index
 * @slot: the board's slot it fills
 * @generation: how many quests filled the slot before it
 * @map_x: the map pixel X of its spot
 * @map_y: the map pixel Y
 * @location: the town's location index for a delivery or a defence, -1
 * @world_x: the anchor, Daggerfall world X
 * @world_z: the anchor, Daggerfall world Z
 * @climate: the spot's #LfClimate, -1 unknown
 * @faction: the region's people's faction id, -1 unknown
 *
 * Where a world quest stands on the map.
 */
typedef struct {
	gint    region;
	gint    slot;
	guint   generation;
	gint    map_x;
	gint    map_y;
	gint    location;
	gdouble world_x;
	gdouble world_z;
	gint    climate;
	gint    faction;
} LfWorldQuestSpot;

/**
 * lf_world_quest_new:
 * @uid: its uid (at or above %LF_QUEST_OBJECTIVE_SOURCE_UID_BASE)
 * @template: the template it was rolled from
 * @spot: where it stands
 * @region_name: (nullable): the region's name
 * @location_name: (nullable): the town's name (a delivery, a defence)
 * @started: game seconds it appeared
 * @expires: game seconds it leaves the board
 *
 * The quest offered, with the objective of its kind.
 *
 * Returns: (transfer full): the quest
 */
LfWorldQuest *
lf_world_quest_new(
	guint64                 uid,
	LfWorldQuestTemplate   *template,
	const LfWorldQuestSpot *spot,
	const gchar            *region_name,
	const gchar            *location_name,
	guint64                 started,
	guint64                 expires
);

/**
 * lf_world_quest_get_uid:
 * @self: a world quest
 *
 * Returns: its uid
 */
guint64
lf_world_quest_get_uid(LfWorldQuest *self);

/**
 * lf_world_quest_get_template:
 * @self: a world quest
 *
 * Returns: (transfer none): its template
 */
LfWorldQuestTemplate *
lf_world_quest_get_template(LfWorldQuest *self);

/**
 * lf_world_quest_get_spot:
 * @self: a world quest
 *
 * Returns: (transfer none): where it stands
 */
const LfWorldQuestSpot *
lf_world_quest_get_spot(LfWorldQuest *self);

/**
 * lf_world_quest_get_region_name:
 * @self: a world quest
 *
 * Returns: (transfer none): its region's name ("" unknown)
 */
const gchar *
lf_world_quest_get_region_name(LfWorldQuest *self);

/**
 * lf_world_quest_get_location_name:
 * @self: a world quest
 *
 * Returns: (transfer none) (nullable): its town's name
 */
const gchar *
lf_world_quest_get_location_name(LfWorldQuest *self);

/**
 * lf_world_quest_get_title:
 * @self: a world quest
 *
 * Returns: (transfer none): its title
 */
const gchar *
lf_world_quest_get_title(LfWorldQuest *self);

/**
 * lf_world_quest_get_state:
 * @self: a world quest
 *
 * Returns: its state
 */
LfWorldQuestState
lf_world_quest_get_state(LfWorldQuest *self);

/**
 * lf_world_quest_set_state:
 * @self: a world quest
 * @state: the new state
 *
 * For #LfWorldQuests (which runs the hooks and rewards).
 */
void
lf_world_quest_set_state(
	LfWorldQuest      *self,
	LfWorldQuestState  state
);

/**
 * lf_world_quest_get_started:
 * @self: a world quest
 *
 * Returns: game seconds it appeared
 */
guint64
lf_world_quest_get_started(LfWorldQuest *self);

/**
 * lf_world_quest_get_expires:
 * @self: a world quest
 *
 * Returns: game seconds it leaves the board
 */
guint64
lf_world_quest_get_expires(LfWorldQuest *self);

/**
 * lf_world_quest_get_time_left:
 * @self: a world quest
 * @now: game seconds now
 *
 * Returns: game seconds left, 0 once expired
 */
guint64
lf_world_quest_get_time_left(
	LfWorldQuest *self,
	guint64       now
);

/**
 * lf_world_quest_get_objective:
 * @self: a world quest
 *
 * Returns: (transfer none): its objective
 */
LfWorldQuestObjective *
lf_world_quest_get_objective(LfWorldQuest *self);

/**
 * lf_world_quest_get_rewards:
 * @self: a world quest
 *
 * Returns: (transfer none) (element-type LfWorldQuestReward): what it pays
 */
GPtrArray *
lf_world_quest_get_rewards(LfWorldQuest *self);

/**
 * lf_world_quest_describe_rewards:
 * @self: a world quest
 *
 * Returns: (transfer full): its rewards in words, comma separated
 */
gchar *
lf_world_quest_describe_rewards(LfWorldQuest *self);

/**
 * lf_world_quest_format_time_left:
 * @seconds: game seconds
 *
 * Returns: (transfer full): "3h 20m", "45m", "expired"
 */
gchar *
lf_world_quest_format_time_left(guint64 seconds);

G_END_DECLS

#endif /* LF_WORLD_QUEST_H */
