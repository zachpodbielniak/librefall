/*
 * lf-targeting.h - the player's target, focus and auto-attack (tab targeting)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tab-targeting unit.  With `combat.tab-targeting` (or the
 * `--tab-targeting` flag) the player has a World of Warcraft style
 * target: a left click on a foe, a person, a party member or another
 * player under the crosshair selects it, Tab cycles the hostile foes in
 * front (Shift+Tab backwards, Control+Tab the friendly units), a focus
 * stays set across target changes, and auto-attack keeps swinging at the
 * target with Daggerfall's own swing rules and timing while it is in
 * reach and in front.  Spells and arrows are aimed at the target.
 *
 * The model is id based: a unit is a kind (an entity of the session's
 * entity manager, a townsperson of the NPC manager, another player's
 * body online) and an id (the entity's or person's load id, the realm's
 * entity id of a player), so a target survives the entity objects being
 * replaced and goes over the wire as a realm id.  Sources add units the
 * session cannot see itself (the online feature adds the other players'
 * bodies and marks the realm's foes with their realm ids).  Object data
 * of the session (lf_targeting_attach()); nothing is saved.  See
 * docs/combat/targeting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TARGETING_H
#define LF_TARGETING_H

#include <glib-object.h>

#include "lf-types.h"
#include "session/lf-session.h"
#include "entity/lf-entity.h"

G_BEGIN_DECLS

/**
 * LF_TARGETING_TAB_RANGE:
 *
 * Metres within which Tab finds units.
 */
#define LF_TARGETING_TAB_RANGE (40.0)

/**
 * LF_TARGETING_PICK_RANGE:
 *
 * Metres along the crosshair within which a click selects a unit.
 */
#define LF_TARGETING_PICK_RANGE (60.0)

/**
 * LF_TARGETING_TAB_CONE_DEGREES:
 *
 * Half the horizontal angle in front of the player in which Tab looks
 * first (units behind come after every unit in front).
 */
#define LF_TARGETING_TAB_CONE_DEGREES (60.0)

/**
 * LF_TARGETING_ANGLE_WEIGHT:
 *
 * Metres a degree off the view direction counts as in the Tab order's
 * score (distance + angle * weight; the lowest comes first).
 */
#define LF_TARGETING_ANGLE_WEIGHT (0.15)

/**
 * LF_TARGETING_FACING_DEGREES:
 *
 * Half the horizontal angle in which the target counts as faced: an
 * auto-attack swing only starts at a target this far off the view, and
 * a swing's hit prefers the target within it.
 */
#define LF_TARGETING_FACING_DEGREES (60.0)

/**
 * LF_TARGETING_SHOOT_RANGE:
 *
 * Metres within which auto-shot looses arrows at the target.
 */
#define LF_TARGETING_SHOOT_RANGE (40.0)

/**
 * LF_TARGETING_SPELL_RANGE:
 *
 * Metres within which spells are aimed at the target (beyond it they
 * fly along the view as before).
 */
#define LF_TARGETING_SPELL_RANGE (60.0)

/**
 * LF_TARGETING_CAST_UNIT_SECONDS:
 *
 * How long a `/cast [@unit]` keeps aiming at that unit.
 */
#define LF_TARGETING_CAST_UNIT_SECONDS (3.0)

/**
 * LF_TARGETING_OWNER:
 *
 * The owner tag of the slash commands and hook handlers of the
 * targeting.
 */
#define LF_TARGETING_OWNER "targeting"

/**
 * LfTargetKind:
 * @LF_TARGET_KIND_NONE: nothing (nick "none")
 * @LF_TARGET_KIND_ENTITY: an entity of the session's entity manager by
 *   load id: a foe, a summoned ally, a realm foe's puppet, the player
 *   itself (%LF_ENTITY_PLAYER_LOAD_ID) (nick "entity")
 * @LF_TARGET_KIND_NPC: a person of the NPC manager by load id (nick
 *   "npc")
 * @LF_TARGET_KIND_PEER: another player's body online, by the realm's
 *   entity id (nick "peer")
 *
 * What a unit id names.
 */
typedef enum {
	LF_TARGET_KIND_NONE,
	LF_TARGET_KIND_ENTITY,
	LF_TARGET_KIND_NPC,
	LF_TARGET_KIND_PEER
} LfTargetKind;

GType lf_target_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TARGET_KIND (lf_target_kind_get_type())

/**
 * LfTargetReaction:
 * @LF_TARGET_REACTION_HOSTILE: it fights the player (nick "hostile")
 * @LF_TARGET_REACTION_NEUTRAL: neither (a passive creature, a
 *   townsperson, another player outside the player's group) (nick
 *   "neutral")
 * @LF_TARGET_REACTION_FRIENDLY: on the player's side (the player, a
 *   member of its group, a summoned ally, the town watch) (nick
 *   "friendly")
 *
 * How a unit stands toward the player.
 */
typedef enum {
	LF_TARGET_REACTION_HOSTILE,
	LF_TARGET_REACTION_NEUTRAL,
	LF_TARGET_REACTION_FRIENDLY
} LfTargetReaction;

GType lf_target_reaction_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TARGET_REACTION (lf_target_reaction_get_type())

/**
 * LfTargetFilter:
 * @LF_TARGET_FILTER_ANY: every living unit (nick "any")
 * @LF_TARGET_FILTER_HOSTILE: hostile units (nick "hostile")
 * @LF_TARGET_FILTER_FRIENDLY: friendly units but the player (nick
 *   "friendly")
 *
 * Which units Tab and the macro commands look at.
 */
typedef enum {
	LF_TARGET_FILTER_ANY,
	LF_TARGET_FILTER_HOSTILE,
	LF_TARGET_FILTER_FRIENDLY
} LfTargetFilter;

GType lf_target_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TARGET_FILTER (lf_target_filter_get_type())

/**
 * LfTargetUnit:
 * @kind: what @id names
 * @id: the entity's or person's load id; a peer's realm entity id
 * @realm_id: the realm's entity id of the unit online (a realm foe's or a
 *   player's), 0 offline
 * @name: (nullable): its name
 * @position: its feet, engine space
 * @radius: its body's radius, metres
 * @height: its body's height, metres
 * @reaction: how it stands toward the player
 * @dead: it is dead
 * @member: it is the player or a member of the player's group
 * @party_slot: its place among the other members of the player's group,
 *   1 .. 4 for `@party1` .. `@party4` (0: none)
 * @health: its health as a share of its maximum, 0 .. 1 (-1 unknown)
 * @level: its level (0 unknown)
 * @rank: (nullable): its rank's name ("Elite", "Champion"), %NULL for
 *   none
 * @target_kind: what it targets (target-of-target; %LF_TARGET_KIND_NONE
 *   when nothing or unknown)
 * @target_id: the id of what it targets
 * @target_realm_id: what it targets by the realm's id when the kind and
 *   id are not known here (another player's target online), 0 for none
 *
 * One unit the player can target, as the targeting saw it when it was
 * asked.
 */
typedef struct {
	LfTargetKind      kind;
	guint64           id;
	guint64           realm_id;
	gchar            *name;
	gfloat            position[3];
	gfloat            radius;
	gfloat            height;
	LfTargetReaction  reaction;
	gboolean          dead;
	gboolean          member;
	gint              party_slot;
	gfloat            health;
	gint              level;
	gchar            *rank;
	LfTargetKind      target_kind;
	guint64           target_id;
	guint64           target_realm_id;
} LfTargetUnit;

GType lf_target_unit_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TARGET_UNIT (lf_target_unit_get_type())

/**
 * lf_target_unit_new:
 * @kind: what @id names
 * @id: the id
 *
 * Returns: (transfer full): a unit of @kind and @id, neutral, alive,
 *   0.35 m wide and 1.8 m tall, of unknown health
 */
LfTargetUnit *
lf_target_unit_new(
	LfTargetKind kind,
	guint64      id
);

/**
 * lf_target_unit_copy:
 * @unit: an #LfTargetUnit
 *
 * Returns: (transfer full): a copy
 */
LfTargetUnit *
lf_target_unit_copy(const LfTargetUnit *unit);

/**
 * lf_target_unit_free:
 * @unit: (nullable): an #LfTargetUnit
 */
void
lf_target_unit_free(LfTargetUnit *unit);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfTargetUnit, lf_target_unit_free)

/**
 * lf_target_unit_get_centre:
 * @unit: an #LfTargetUnit
 * @out: (out caller-allocates) (array fixed-size=3): the middle of its
 *   body
 */
void
lf_target_unit_get_centre(
	const LfTargetUnit *unit,
	gfloat             *out
);

/**
 * lf_target_unit_matches:
 * @unit: an #LfTargetUnit
 * @filter: a filter
 *
 * Returns: %TRUE when @unit is alive and passes @filter (the player
 *   never passes %LF_TARGET_FILTER_FRIENDLY)
 */
gboolean
lf_target_unit_matches(
	const LfTargetUnit *unit,
	LfTargetFilter      filter
);

/**
 * lf_targeting_tab_score:
 * @eye: (array fixed-size=3): the player's eye
 * @forward: (array fixed-size=3): the view direction (any length)
 * @point: (array fixed-size=3): the unit's centre
 * @out_angle: (out) (optional): the horizontal angle off the view,
 *   degrees, 0 .. 180
 *
 * The Tab order's score of a unit: its distance plus
 * %LF_TARGETING_ANGLE_WEIGHT metres per degree off the view; a unit
 * outside %LF_TARGETING_TAB_CONE_DEGREES scores after every unit inside
 * (1000 more).  Lower comes first.
 *
 * Returns: the score
 */
gdouble
lf_targeting_tab_score(
	const gfloat *eye,
	const gfloat *forward,
	const gfloat *point,
	gdouble      *out_angle
);

/**
 * lf_targeting_ray_hits:
 * @unit: an #LfTargetUnit
 * @origin: (array fixed-size=3): the ray's start
 * @direction: (array fixed-size=3): its unit direction
 * @out_distance: (out) (optional): where the ray enters the unit's body
 *
 * Whether a ray meets the unit's body (an upright cylinder of its radius
 * and height, a little wider for a click: 0.15 m).
 *
 * Returns: %TRUE when it does, in front of @origin
 */
gboolean
lf_targeting_ray_hits(
	const LfTargetUnit *unit,
	const gfloat       *origin,
	const gfloat       *direction,
	gfloat             *out_distance
);

/**
 * lf_targeting_screen_ray:
 * @eye: (array fixed-size=3): the camera's position
 * @target: (array fixed-size=3): the point it looks at
 * @fovy: the vertical field of view, degrees (0 .. 180)
 * @width: the view's width, pixels
 * @height: the view's height, pixels
 * @x: a pixel's column (0 at the left)
 * @y: a pixel's row (0 at the top)
 * @out_direction: (out caller-allocates) (array fixed-size=3): the unit
 *   direction from @eye through the pixel
 *
 * The ray under the mouse pointer when the pointer is free (a
 * perspective camera with +Y up), for the click that targets.
 *
 * Returns: %TRUE unless the view or the camera is degenerate
 */
gboolean
lf_targeting_screen_ray(
	const gfloat *eye,
	const gfloat *target,
	gfloat        fovy,
	gint          width,
	gint          height,
	gfloat        x,
	gfloat        y,
	gfloat       *out_direction
);

#define LF_TYPE_TARGETING (lf_targeting_get_type())

G_DECLARE_FINAL_TYPE(LfTargeting, lf_targeting, LF, TARGETING, GObject)

/**
 * LfTargeting:
 *
 * The session's targeting: the target, the last target, the focus, the
 * unit under the crosshair (mouseover), auto-attack, and the sources of
 * units.  It follows the macro target (`/target`, `/assist`) both ways.
 *
 * Signals: #LfTargeting::target-changed, #LfTargeting::focus-changed,
 * #LfTargeting::attack-changed.
 */

/**
 * LfTargeting::target-changed:
 * @self: the targeting
 *
 * The target changed (set, cleared, or gone).
 */

/**
 * LfTargeting::focus-changed:
 * @self: the targeting
 *
 * The focus changed.
 */

/**
 * LfTargeting::attack-changed:
 * @self: the targeting
 * @attacking: whether auto-attack is on now
 *
 * Auto-attack started or stopped (lf_targeting_get_stop_reason() says
 * why it stopped).
 */

/**
 * LfTargetSourceFunc:
 * @targeting: the targeting
 * @units: (element-type LfTargetUnit): the units so far; add new ones
 *   (the array frees them)
 * @user_data: (closure): the source's data
 *
 * Adds the units a source knows (the online feature: the other players'
 * bodies).
 */
typedef void (*LfTargetSourceFunc)(LfTargeting *targeting,
                                   GPtrArray   *units,
                                   gpointer     user_data);

/**
 * LfTargetAmendFunc:
 * @targeting: the targeting
 * @unit: a unit to amend in place (its reaction, realm id, target)
 * @user_data: (closure): the source's data
 *
 * Corrects what the session alone sees of a unit (the online feature:
 * a realm foe's puppet is hostile and has the realm's id).
 */
typedef void (*LfTargetAmendFunc)(LfTargeting  *targeting,
                                  LfTargetUnit *unit,
                                  gpointer      user_data);

/**
 * lf_targeting_attach:
 * @session: a session
 *
 * Creates the session's targeting (once): its slash commands on the
 * session's macro runner, the per-frame update on %LF_HOOK_PRE_UPDATE,
 * and the resets on a space change, a load and a new game.
 *
 * Returns: (transfer none): the targeting
 */
LfTargeting *
lf_targeting_attach(LfSession *session);

/**
 * lf_targeting_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): what lf_targeting_attach() made
 */
LfTargeting *
lf_targeting_get_for_session(LfSession *session);

/**
 * lf_targeting_get_session:
 * @self: an #LfTargeting
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_targeting_get_session(LfTargeting *self);

/**
 * lf_targeting_is_enabled:
 * @self: an #LfTargeting
 *
 * Returns: %TRUE with `combat.tab-targeting` on
 */
gboolean
lf_targeting_is_enabled(LfTargeting *self);

/* --- sources and units --- */

/**
 * lf_targeting_add_source:
 * @self: an #LfTargeting
 * @owner: (nullable): who adds it (for lf_targeting_remove_owner())
 * @list_func: (scope notified) (closure user_data) (nullable): adds units
 * @amend_func: (scope notified) (closure user_data) (nullable): amends
 *   every unit
 * @user_data: data for both
 * @destroy: (nullable): frees @user_data
 *
 * Returns: the source's id (never 0)
 */
guint
lf_targeting_add_source(
	LfTargeting        *self,
	const gchar        *owner,
	LfTargetSourceFunc  list_func,
	LfTargetAmendFunc   amend_func,
	gpointer            user_data,
	GDestroyNotify      destroy
);

/**
 * lf_targeting_set_source_late:
 * @self: an #LfTargeting
 * @id: a source id
 * @late: whether its amendment runs after every other source's (it then
 *   sees their realm ids)
 */
void
lf_targeting_set_source_late(
	LfTargeting *self,
	guint        id,
	gboolean     late
);

/**
 * lf_targeting_remove_source:
 * @self: an #LfTargeting
 * @id: a source id
 *
 * Returns: %TRUE when it was there
 */
gboolean
lf_targeting_remove_source(
	LfTargeting *self,
	guint        id
);

/**
 * lf_targeting_remove_owner:
 * @self: an #LfTargeting
 * @owner: an owner tag
 *
 * Returns: the sources removed
 */
guint
lf_targeting_remove_owner(
	LfTargeting *self,
	const gchar *owner
);

/**
 * lf_targeting_list_units:
 * @self: an #LfTargeting
 *
 * Every unit now: the player, the entities, the people of the NPC
 * manager, then what the sources add; amended by the sources.
 *
 * Returns: (transfer full) (element-type LfTargetUnit): the units
 */
GPtrArray *
lf_targeting_list_units(LfTargeting *self);

/**
 * lf_targeting_find_unit:
 * @self: an #LfTargeting
 * @kind: a kind
 * @id: an id
 *
 * Returns: (transfer full) (nullable): the unit, %NULL when gone
 */
LfTargetUnit *
lf_targeting_find_unit(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
);

/**
 * lf_targeting_find_realm_unit:
 * @self: an #LfTargeting
 * @realm_id: a realm entity id (a foe's or a player's)
 *
 * Returns: (transfer full) (nullable): the unit with that realm id
 */
LfTargetUnit *
lf_targeting_find_realm_unit(
	LfTargeting *self,
	guint64      realm_id
);

/**
 * lf_targeting_resolve:
 * @self: an #LfTargeting
 * @token: a unit as macros name it: "target", "focus", "targettarget",
 *   "focustarget", "mouseover", "player", "party1" .. "party4", or a name
 *   (the nearest living unit whose name contains it)
 *
 * Returns: (transfer full) (nullable): the unit, %NULL when it does not
 *   exist now
 */
LfTargetUnit *
lf_targeting_resolve(
	LfTargeting *self,
	const gchar *token
);

/* --- the target --- */

/**
 * lf_targeting_set_target:
 * @self: an #LfTargeting
 * @kind: a kind, %LF_TARGET_KIND_NONE to clear
 * @id: the unit's id
 *
 * Makes a unit the target (the old one becomes the last target).  An
 * entity also becomes the macro target; a group member also the party
 * target (online).  A new target stops auto-attack unless it is the
 * same unit.
 *
 * Returns: %TRUE when the unit exists (or @kind is none)
 */
gboolean
lf_targeting_set_target(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
);

/**
 * lf_targeting_clear_target:
 * @self: an #LfTargeting
 *
 * `/cleartarget`, Escape: no target (and no auto-attack).
 *
 * Returns: %TRUE when there was a target
 */
gboolean
lf_targeting_clear_target(LfTargeting *self);

/**
 * lf_targeting_get_target:
 * @self: an #LfTargeting
 * @kind: (out) (optional): its kind
 * @id: (out) (optional): its id
 *
 * Returns: %TRUE when a target is set
 */
gboolean
lf_targeting_get_target(
	LfTargeting  *self,
	LfTargetKind *kind,
	guint64      *id
);

/**
 * lf_targeting_get_target_unit:
 * @self: an #LfTargeting
 *
 * Returns: (transfer full) (nullable): the target as it is now, %NULL
 *   without one or when it is gone
 */
LfTargetUnit *
lf_targeting_get_target_unit(LfTargeting *self);

/**
 * lf_targeting_get_target_of_target:
 * @self: an #LfTargeting
 *
 * Returns: (transfer full) (nullable): what the target targets
 */
LfTargetUnit *
lf_targeting_get_target_of_target(LfTargeting *self);

/**
 * lf_targeting_target_last:
 * @self: an #LfTargeting
 *
 * `/targetlasttarget`: the target before this one comes back.
 *
 * Returns: %TRUE when it still exists
 */
gboolean
lf_targeting_target_last(LfTargeting *self);

/**
 * lf_targeting_assist:
 * @self: an #LfTargeting
 * @name: (nullable): a unit (lf_targeting_resolve()), %NULL or "" for the
 *   target
 * @error: return location for a #GError
 *
 * `/assist`: what that unit targets becomes the target.  A unit's own
 * target comes first (a foe's mind; another player's target as the
 * realm relays it by id); otherwise, with a group online, the member's
 * target as M16 tells it (lf_multibox_assist(): the realm's id when the
 * member's foe has one, else its name and place).
 *
 * Returns: %TRUE when a target was set; %FALSE with %LF_ERROR_NOT_FOUND
 *   (or the errors of lf_multibox_assist())
 */
gboolean
lf_targeting_assist(
	LfTargeting  *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_targeting_order:
 * @self: an #LfTargeting
 * @filter: which units
 *
 * The Tab order: living units of @filter within %LF_TARGETING_TAB_RANGE
 * that the player sees (no wall between the eye and the unit's middle),
 * by lf_targeting_tab_score() along the view.
 *
 * Returns: (transfer full) (element-type LfTargetUnit): the units in
 *   order
 */
GPtrArray *
lf_targeting_order(
	LfTargeting    *self,
	LfTargetFilter  filter
);

/**
 * lf_targeting_cycle:
 * @self: an #LfTargeting
 * @filter: which units
 * @backwards: Shift+Tab: the previous one
 *
 * Tab: the next unit of the order after the target (the first when the
 * target is not in it).
 *
 * Returns: %TRUE when a target was set
 */
gboolean
lf_targeting_cycle(
	LfTargeting    *self,
	LfTargetFilter  filter,
	gboolean        backwards
);

/**
 * lf_targeting_pick:
 * @self: an #LfTargeting
 * @origin: (array fixed-size=3): the ray's start (the eye)
 * @direction: (array fixed-size=3): its unit direction
 *
 * The nearest living unit the ray meets within
 * %LF_TARGETING_PICK_RANGE, not behind a wall (the player itself
 * never).
 *
 * Returns: (transfer full) (nullable): the unit
 */
LfTargetUnit *
lf_targeting_pick(
	LfTargeting  *self,
	const gfloat *origin,
	const gfloat *direction
);

/**
 * lf_targeting_click:
 * @self: an #LfTargeting
 * @origin: (nullable) (array fixed-size=3): the ray's start, %NULL for
 *   the player's crosshair ray
 * @direction: (nullable) (array fixed-size=3): its unit direction
 *
 * A left click: the unit under the crosshair becomes the target.
 *
 * Returns: %TRUE when it selected a new target (the click then does not
 *   swing); %FALSE when nothing was under it or it already was the
 *   target (the click swings as classic Daggerfall's)
 */
gboolean
lf_targeting_click(
	LfTargeting  *self,
	const gfloat *origin,
	const gfloat *direction
);

/**
 * lf_targeting_get_mouseover_unit:
 * @self: an #LfTargeting
 *
 * Returns: (transfer full) (nullable): the unit under the crosshair at
 *   the last update (`@mouseover`)
 */
LfTargetUnit *
lf_targeting_get_mouseover_unit(LfTargeting *self);

/* --- the focus --- */

/**
 * lf_targeting_set_focus:
 * @self: an #LfTargeting
 * @kind: a kind, %LF_TARGET_KIND_NONE to clear
 * @id: the unit's id
 *
 * Returns: %TRUE when the unit exists (or @kind is none)
 */
gboolean
lf_targeting_set_focus(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
);

/**
 * lf_targeting_focus_target:
 * @self: an #LfTargeting
 *
 * `/focus` without a unit: the target becomes the focus.
 *
 * Returns: %TRUE when there was a target
 */
gboolean
lf_targeting_focus_target(LfTargeting *self);

/**
 * lf_targeting_clear_focus:
 * @self: an #LfTargeting
 *
 * Returns: %TRUE when there was a focus
 */
gboolean
lf_targeting_clear_focus(LfTargeting *self);

/**
 * lf_targeting_get_focus:
 * @self: an #LfTargeting
 * @kind: (out) (optional): its kind
 * @id: (out) (optional): its id
 *
 * Returns: %TRUE when a focus is set
 */
gboolean
lf_targeting_get_focus(
	LfTargeting  *self,
	LfTargetKind *kind,
	guint64      *id
);

/**
 * lf_targeting_get_focus_unit:
 * @self: an #LfTargeting
 *
 * Returns: (transfer full) (nullable): the focus as it is now
 */
LfTargetUnit *
lf_targeting_get_focus_unit(LfTargeting *self);

/**
 * lf_targeting_target_focus:
 * @self: an #LfTargeting
 *
 * `/targetfocus`: the focus becomes the target (it stays the focus).
 *
 * Returns: %TRUE when there was a focus that still exists
 */
gboolean
lf_targeting_target_focus(LfTargeting *self);

/* --- auto-attack --- */

/**
 * lf_targeting_start_attack:
 * @self: an #LfTargeting
 * @error: return location for a #GError
 *
 * `/startattack`: auto-attack the target.  Every update while it is on,
 * a swing starts (lf_melee_attack(), Daggerfall's own swing and its
 * timing: the next swing when the last one ended) when the target is
 * within reach and within %LF_TARGETING_FACING_DEGREES of the view (or
 * `combat.tab-targeting-auto-face` turns the player to it); with a bow
 * and `combat.tab-targeting-auto-shot` an arrow within
 * %LF_TARGETING_SHOOT_RANGE.  It stops when the target dies, is
 * cleared, changes, or the player dies.
 *
 * Returns: %TRUE when it is on; %FALSE with %LF_ERROR_NOT_ALLOWED when
 *   the option is off or the player is dead, %LF_ERROR_NOT_FOUND
 *   without a living hostile target
 */
gboolean
lf_targeting_start_attack(
	LfTargeting  *self,
	GError      **error
);

/**
 * lf_targeting_stop_attack:
 * @self: an #LfTargeting
 * @reason: (nullable): why ("stopped", "dead", "cleared", "changed",
 *   "player-dead"), %NULL for "stopped"
 *
 * `/stopattack`.
 *
 * Returns: %TRUE when it was on
 */
gboolean
lf_targeting_stop_attack(
	LfTargeting *self,
	const gchar *reason
);

/**
 * lf_targeting_is_attacking:
 * @self: an #LfTargeting
 *
 * Returns: %TRUE while auto-attack is on
 */
gboolean
lf_targeting_is_attacking(LfTargeting *self);

/**
 * lf_targeting_get_stop_reason:
 * @self: an #LfTargeting
 *
 * Returns: (transfer none) (nullable): why auto-attack last stopped
 */
const gchar *
lf_targeting_get_stop_reason(LfTargeting *self);

/**
 * lf_targeting_get_swing_count:
 * @self: an #LfTargeting
 *
 * Returns: swings (and shots) auto-attack started since the targeting
 *   was made
 */
guint
lf_targeting_get_swing_count(LfTargeting *self);

/**
 * lf_targeting_in_reach:
 * @self: an #LfTargeting
 * @unit: a unit
 * @out_facing: (out) (optional): whether it is within
 *   %LF_TARGETING_FACING_DEGREES of the view
 *
 * Returns: %TRUE when its body is within melee reach of the player
 */
gboolean
lf_targeting_in_reach(
	LfTargeting        *self,
	const LfTargetUnit *unit,
	gboolean           *out_facing
);

/**
 * lf_targeting_update:
 * @self: an #LfTargeting
 * @delta: seconds of this frame
 *
 * One frame (the session's pre-update does it): a target that is gone
 * is cleared, the mouseover follows the crosshair, the melee's aim
 * follows a hostile entity target, auto-attack swings.
 */
void
lf_targeting_update(
	LfTargeting *self,
	gdouble      delta
);

/* --- the option's keys --- */

/**
 * lf_targeting_apply_keys:
 * @self: an #LfTargeting
 * @on: bind the option's keys (%TRUE) or give the old ones back
 *
 * The keys of `combat.tab-targeting` (the targeting follows the option
 * by itself; tests and the key binding window call this): Tab for
 * "target-next" (the action that held it, the mode wheel by default,
 * moves to keypad 0), the right mouse button for "auto-attack", the
 * first side button for "focus-target"; with the pad bound for the world
 * (the "Use controller" preset) the right stick's click for
 * "target-next" (the camera toggle moves to RB + the right stick's
 * click), LB + the right stick's click for "target-previous", RB + the
 * left stick's click for "auto-attack", LB + the left stick's click for
 * "focus-target".  An action the player bound already on that device
 * keeps its own key.  Every key moved or taken is noted
 * (lf_targeting_get_key_notes()).  Off, each touched action gets its old
 * keys back unless the player rebound it meanwhile.
 *
 * Returns: %TRUE when bindings changed
 */
gboolean
lf_targeting_apply_keys(
	LfTargeting *self,
	gboolean     on
);

/**
 * lf_targeting_get_key_notes:
 * @self: an #LfTargeting
 *
 * Returns: (transfer full) (array zero-terminated=1): what the option's
 *   keys displaced: "interaction-wheel: Tab -> KP0", "x: Key unbound"
 */
gchar **
lf_targeting_get_key_notes(LfTargeting *self);

/* --- aiming --- */

/**
 * lf_targeting_set_cast_unit:
 * @self: an #LfTargeting
 * @kind: a kind, %LF_TARGET_KIND_NONE for the target again
 * @id: the unit's id
 *
 * The unit the next spell is aimed at instead of the target (`/cast
 * [@focus] ...`), for %LF_TARGETING_CAST_UNIT_SECONDS (the cast's
 * release frame comes a little after the command).
 */
void
lf_targeting_set_cast_unit(
	LfTargeting  *self,
	LfTargetKind  kind,
	guint64       id
);

/**
 * lf_targeting_get_aim:
 * @self: an #LfTargeting
 * @origin: (array fixed-size=3): the aim's start (the eye); unchanged
 * @direction: (inout) (array fixed-size=3): replaced by the unit
 *   direction to the target's middle when aimed
 * @range: how far the aim may reach (%LF_TARGETING_SPELL_RANGE for
 *   spells, %LF_TARGETING_SHOOT_RANGE for arrows)
 *
 * Spells and arrows are aimed at the target (or the cast unit) when the
 * option is on and it is a living unit other than the player within
 * @range that the player sees.
 *
 * Returns: %TRUE when @direction was aimed
 */
gboolean
lf_targeting_get_aim(
	LfTargeting  *self,
	const gfloat *origin,
	gfloat       *direction,
	gfloat        range
);

G_END_DECLS

#endif /* LF_TARGETING_H */
