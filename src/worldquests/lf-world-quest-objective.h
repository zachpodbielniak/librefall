/*
 * lf-world-quest-objective.h - the native objective engine of world quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.2 (docs/quests/world-quests.org, "Objectives").  World
 * quests are not QBN quests: each carries an #LfWorldQuestObjective, an
 * abstract GObject whose subclasses (lf-world-quest-objectives.h) spawn
 * what they need in the active space through the entity, NPC and loot
 * managers when the player comes near their anchor (materialize), watch
 * the session's hook events (deaths, pick-ups, clicks), run their own
 * timers (escorts walking, defence waves) and say where their target is
 * for the waypoint.  Progress is saved with the quest; what stood in the
 * world is spawned again from it after a load or a change of space.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_QUEST_OBJECTIVE_H
#define LF_WORLD_QUEST_OBJECTIVE_H

#include <glib-object.h>

#include "lf-types.h"
#include "hooks/lf-hook-event.h"
#include "worldquests/lf-world-quest-template.h"

G_BEGIN_DECLS

/**
 * LF_WORLD_QUEST_LOAD_ID:
 * @uid: a world quest's uid
 * @slot: the person's or node's slot (0 .. 0xffff)
 *
 * The load id of a person or a node a world quest places: "WQ" in the
 * top 16 bits, the quest's uid in the next 32, the slot in the low 16.
 */
#define LF_WORLD_QUEST_LOAD_ID(uid, slot) \
	((G_GUINT64_CONSTANT(0x5751) << 48) | (((guint64)(uid) & G_GUINT64_CONSTANT(0xffffffff)) << 16) | \
	 ((guint64)(slot) & G_GUINT64_CONSTANT(0xffff)))

/**
 * LF_WORLD_QUEST_LOAD_ID_IS:
 * @load_id: a load id
 *
 * Whether @load_id is one of LF_WORLD_QUEST_LOAD_ID()'s.
 */
#define LF_WORLD_QUEST_LOAD_ID_IS(load_id) (((guint64)(load_id) >> 48) == G_GUINT64_CONSTANT(0x5751))

/**
 * LF_WORLD_QUEST_MATERIALIZE_RANGE:
 *
 * Engine units (about metres) from the anchor within which an
 * objective's foes, people and nodes are placed.
 */
#define LF_WORLD_QUEST_MATERIALIZE_RANGE (220.0f)

#define LF_TYPE_WORLD_QUEST_OBJECTIVE (lf_world_quest_objective_get_type())
G_DECLARE_DERIVABLE_TYPE(LfWorldQuestObjective, lf_world_quest_objective, LF, WORLD_QUEST_OBJECTIVE, GObject)

/**
 * LfWorldQuestObjectiveClass:
 * @parent_class: the parent class
 * @begin: the quest was taken up (a delivery hands its parcel)
 * @materialize: place what is missing in the active space near the
 *   anchor (called again after a load or a change of space; places only
 *   what is not there)
 * @dematerialize: take away what it placed (the quest ended while the
 *   player was there)
 * @update: a session tick while placed
 * @handle_event: a hook event of the session (entity-died,
 *   item-picked-up, npc-clicked); %TRUE consumes a consumable one
 * @get_target: where the target stands in the active space
 * @describe: the objective in words with its progress
 * @save: adds the subclass's state to the quest's dictionary
 * @restore: reads it back (staged: fail before changing anything)
 *
 * An objective kind.  Subclasses call
 * lf_world_quest_objective_set_progress() as they advance; the quest
 * completes when the progress reaches the total.
 */
struct _LfWorldQuestObjectiveClass {
	GObjectClass parent_class;

	void      (*begin)         (LfWorldQuestObjective *self,
	                            LfSession             *session);
	void      (*materialize)   (LfWorldQuestObjective *self,
	                            LfSession             *session);
	void      (*dematerialize) (LfWorldQuestObjective *self,
	                            LfSession             *session);
	void      (*update)        (LfWorldQuestObjective *self,
	                            LfSession             *session,
	                            gdouble                delta);
	gboolean  (*handle_event)  (LfWorldQuestObjective *self,
	                            LfSession             *session,
	                            LfHookEvent           *event);
	gboolean  (*get_target)    (LfWorldQuestObjective *self,
	                            LfSession             *session,
	                            gfloat                *out_position);
	gchar    *(*describe)      (LfWorldQuestObjective *self);
	void      (*save)          (LfWorldQuestObjective *self,
	                            GVariantDict          *dict);
	gboolean  (*restore)       (LfWorldQuestObjective *self,
	                            GVariantDict          *dict,
	                            GError               **error);

	/*< private >*/
	gpointer padding[8];
};

/**
 * lf_world_quest_objective_new_for_kind:
 * @kind: a kind
 * @template: the quest's template
 * @uid: the quest's uid (load ids of its people and nodes)
 * @world_x: the anchor, Daggerfall world X
 * @world_z: the anchor, Daggerfall world Z
 *
 * The objective subclass of @kind (#LfWorldQuestKill for
 * %LF_WORLD_QUEST_KIND_KILL, ...), set up from @template: the total
 * (one elite, the nodes, the camp's foes, the waves; one person to
 * rescue, escort or reach), the foes, the item, the target's name.
 *
 * Returns: (transfer full): the objective
 */
LfWorldQuestObjective *
lf_world_quest_objective_new_for_kind(
	LfWorldQuestKind      kind,
	LfWorldQuestTemplate *template,
	guint64               uid,
	gdouble               world_x,
	gdouble               world_z
);

/**
 * lf_world_quest_objective_get_kind:
 * @self: an objective
 *
 * Returns: its kind
 */
LfWorldQuestKind
lf_world_quest_objective_get_kind(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_get_uid:
 * @self: an objective
 *
 * Returns: the quest's uid
 */
guint64
lf_world_quest_objective_get_uid(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_get_template:
 * @self: an objective
 *
 * Returns: (transfer none): the quest's template
 */
LfWorldQuestTemplate *
lf_world_quest_objective_get_template(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_get_anchor:
 * @self: an objective
 * @world_x: (out) (optional): Daggerfall world X
 * @world_z: (out) (optional): Daggerfall world Z
 */
void
lf_world_quest_objective_get_anchor(
	LfWorldQuestObjective *self,
	gdouble               *world_x,
	gdouble               *world_z
);

/**
 * lf_world_quest_objective_get_progress:
 * @self: an objective
 *
 * Returns: what is done (foes defeated, nodes gathered, waves held, 1
 *   for a person rescued, escorted or reached)
 */
gint
lf_world_quest_objective_get_progress(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_get_total:
 * @self: an objective
 *
 * Returns: what the progress counts to
 */
gint
lf_world_quest_objective_get_total(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_set_progress:
 * @self: an objective
 * @progress: the new progress, clamped to 0 .. total
 *
 * For subclasses (and tests): emits #LfWorldQuestObjective::progressed
 * when it changed.
 */
void
lf_world_quest_objective_set_progress(
	LfWorldQuestObjective *self,
	gint                   progress
);

/**
 * lf_world_quest_objective_is_complete:
 * @self: an objective
 *
 * Returns: %TRUE when the progress reached the total
 */
gboolean
lf_world_quest_objective_is_complete(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_get_target_name:
 * @self: an objective
 *
 * Returns: (transfer none): the elite's, person's or thing's name
 */
const gchar *
lf_world_quest_objective_get_target_name(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_is_materialized:
 * @self: an objective
 *
 * Returns: %TRUE while what it needs stands in the active space
 */
gboolean
lf_world_quest_objective_is_materialized(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_forget_world:
 * @self: an objective
 *
 * The active space changed (or a save was loaded): what it placed is
 * gone or will be looked up again; the next lf_world_quest_objective_materialize()
 * places what is missing.
 */
void
lf_world_quest_objective_forget_world(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_anchor_point:
 * @self: an objective
 * @session: the session
 * @east: metres east of the anchor
 * @north: metres north of the anchor
 * @out_position: (out caller-allocates) (array fixed-size=3): the engine
 *   position on the ground
 *
 * Returns: %FALSE when the session has no overworld (the player is not
 *   outside)
 */
gboolean
lf_world_quest_objective_anchor_point(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gfloat                 east,
	gfloat                 north,
	gfloat                *out_position
);

/**
 * lf_world_quest_objective_begin:
 * @self: an objective
 * @session: (nullable): the session
 */
void
lf_world_quest_objective_begin(
	LfWorldQuestObjective *self,
	LfSession             *session
);

/**
 * lf_world_quest_objective_materialize:
 * @self: an objective
 * @session: the session (outside, near the anchor)
 *
 * Places what is missing (nothing once complete) and marks it placed.
 */
void
lf_world_quest_objective_materialize(
	LfWorldQuestObjective *self,
	LfSession             *session
);

/**
 * lf_world_quest_objective_dematerialize:
 * @self: an objective
 * @session: the session
 */
void
lf_world_quest_objective_dematerialize(
	LfWorldQuestObjective *self,
	LfSession             *session
);

/**
 * lf_world_quest_objective_update:
 * @self: an objective
 * @session: the session
 * @delta: seconds
 */
void
lf_world_quest_objective_update(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gdouble                delta
);

/**
 * lf_world_quest_objective_handle_event:
 * @self: an objective
 * @session: the session
 * @event: a hook event
 *
 * Returns: %TRUE when the objective consumed it
 */
gboolean
lf_world_quest_objective_handle_event(
	LfWorldQuestObjective *self,
	LfSession             *session,
	LfHookEvent           *event
);

/**
 * lf_world_quest_objective_get_target:
 * @self: an objective
 * @session: the session
 * @out_position: (out caller-allocates) (array fixed-size=3): engine
 *   position
 *
 * The live target (the elite, the nearest foe, the person, the next
 * node), else the anchor when the player is outside.
 *
 * Returns: %TRUE with a position
 */
gboolean
lf_world_quest_objective_get_target(
	LfWorldQuestObjective *self,
	LfSession             *session,
	gfloat                *out_position
);

/**
 * lf_world_quest_objective_describe:
 * @self: an objective
 *
 * Returns: (transfer full): the objective in words ("Defeat Grimfang
 *   (0/1)")
 */
gchar *
lf_world_quest_objective_describe(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_save_state:
 * @self: an objective
 *
 * Returns: (transfer floating): a{sv}: "progress" i plus the kind's own
 *   fields
 */
GVariant *
lf_world_quest_objective_save_state(LfWorldQuestObjective *self);

/**
 * lf_world_quest_objective_restore_state:
 * @self: an objective
 * @state: what lf_world_quest_objective_save_state() wrote
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA changes nothing
 */
gboolean
lf_world_quest_objective_restore_state(
	LfWorldQuestObjective  *self,
	GVariant               *state,
	GError                **error
);

G_END_DECLS

#endif /* LF_WORLD_QUEST_OBJECTIVE_H */
