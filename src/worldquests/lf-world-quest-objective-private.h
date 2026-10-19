/*
 * lf-world-quest-objective-private.h - helpers of the objective kinds
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2.  Shared by lf-world-quest-objective.c and the kinds in
 * lf-world-quest-objectives.c: placing foes, people and nodes at offsets
 * from the anchor, finding them again by load id, taking them away.
 * Not installed, not scanned.
 */

#ifndef LF_WORLD_QUEST_OBJECTIVE_PRIVATE_H
#define LF_WORLD_QUEST_OBJECTIVE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the most foes or nodes one objective keeps (the template's count is 1 .. 16) */
#define LF_WQO_MAX_PIECES (16)

/* the kinds' constructors (lf-world-quest-objectives.c) */
G_GNUC_INTERNAL LfWorldQuestObjective *
lf_wqo_new_kind(LfWorldQuestKind kind);

/* the base's setup, before the first use (the factory calls it) */
G_GNUC_INTERNAL void
lf_wqo_setup(
	LfWorldQuestObjective *self,
	LfWorldQuestKind       kind,
	LfWorldQuestTemplate  *template,
	guint64                uid,
	gdouble                world_x,
	gdouble                world_z,
	gint                   total
);

/*
 * lf_wqo_set_dungeon / lf_wqo_get_dungeon:
 * Gaps (G10, worldquests.dungeon-rescues): the objective stands inside the
 * dungeon of map pixel (@map_x, @map_y), not in the wild: its anchor is
 * valid only inside that dungeon, deep in it (lf_world_quest_objective_
 * anchor_point()).
 */
G_GNUC_INTERNAL void
lf_wqo_set_dungeon(
	LfWorldQuestObjective *self,
	gint                   map_x,
	gint                   map_y
);

G_GNUC_INTERNAL gboolean
lf_wqo_get_dungeon(
	LfWorldQuestObjective *self,
	gint                  *map_x,
	gint                  *map_y
);

/* the template's i-th foe (cycling), else @fallback */
G_GNUC_INTERNAL gint
lf_wqo_foe_mobile(
	LfWorldQuestObjective *self,
	guint                  index,
	gint                   fallback
);

/* a living entity of the active space with @load_id, or NULL */
G_GNUC_INTERNAL LfEntity *
lf_wqo_find_alive(
	LfSession *session,
	guint64    load_id
);

/*
 * lf_wqo_spawn_foe:
 * A hostile foe of @mobile_id @east / @north metres from the anchor,
 * named @name when given (an elite with #LfFoes when @elite).  Returns
 * its load id, 0 when it could not be spawned.
 */
G_GNUC_INTERNAL guint64
lf_wqo_spawn_foe(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gint                   mobile_id,
	gfloat                 east,
	gfloat                 north,
	const gchar           *name,
	gboolean               elite
);

/* takes away the entity @load_id (alive or a body); FALSE when absent */
G_GNUC_INTERNAL gboolean
lf_wqo_remove_entity(
	LfSession *session,
	guint64    load_id
);

/*
 * lf_wqo_place_person:
 * The quest's person in slot @slot (LF_WORLD_QUEST_LOAD_ID()), named
 * @name, @east / @north metres from the anchor; the one already there
 * when the NPC manager has it.  NULL without an NPC manager or ground.
 */
G_GNUC_INTERNAL LfNpc *
lf_wqo_place_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot,
	const gchar           *name,
	gfloat                 east,
	gfloat                 north
);

/* the quest's person in @slot standing in the active space, or NULL */
G_GNUC_INTERNAL LfNpc *
lf_wqo_find_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot
);

/* takes the quest's person in @slot away */
G_GNUC_INTERNAL void
lf_wqo_remove_person(
	LfWorldQuestObjective *self,
	LfSession             *session,
	guint                  slot
);

/* the load id of the npc-clicked / entity-died / item-picked-up event */
G_GNUC_INTERNAL guint64
lf_wqo_event_load_id(
	LfHookEvent *event,
	const gchar *field
);

/* the squared horizontal distance between two engine points */
G_GNUC_INTERNAL gfloat
lf_wqo_distance2(
	const gfloat *a,
	const gfloat *b
);

/* the nearest living foe of @ids (n) to the player; FALSE when none */
G_GNUC_INTERNAL gboolean
lf_wqo_nearest_alive(
	LfSession     *session,
	const guint64 *ids,
	guint          n,
	gfloat        *out_position
);

/* the road network an escort follows (living's, else the journey's, built when needed); NULL for none */
G_GNUC_INTERNAL LfRoadNetwork *
lf_wqo_escort_roads(LfSession *session);

G_END_DECLS

#endif /* LF_WORLD_QUEST_OBJECTIVE_PRIVATE_H */
