/*
 * lf-spirit.h - WoW style death: release, ghost, spirit healers, stones
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6.  With death.mode spirit (never with
 * activities.permadeath) a death does not end at the death screen: the
 * dead player may release the spirit, the corpse stays where it fell
 * (marked on the compass and the maps), and the player stands again as a
 * ghost at the closest spirit healer (outdoors and in towns: a temple,
 * graveyard or shrine of the map, closest by the road network's travel
 * cost) or at the closest resurrection stone (in dungeons, delves and
 * instances: the entrance stone and the checkpoint stones the player lit,
 * closest by the navigation mesh's walking path, never the straight
 * line).  A ghost runs faster, touches and fights nothing, is ignored by
 * foes, sees the world grey, and resurrects at the corpse (reduced
 * health, fatigue and magicka) or at the healer (the same, plus the
 * resurrection sickness and the durability loss).  Saved in the section
 * "spirit" version 1.  See docs/combat/death.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPIRIT_H
#define LF_SPIRIT_H

#include <glib-object.h>

#include "lf-types.h"
#include "spirit/lf-spirit-rules.h"

G_BEGIN_DECLS

/**
 * LF_SPIRIT_SAVE_SECTION:
 *
 * The save section of the spirit state (version 1).
 */
#define LF_SPIRIT_SAVE_SECTION "spirit"

/**
 * LF_SPIRIT_HOOK_OWNER:
 *
 * The owner of the hooks #LfSpirit connects.
 */
#define LF_SPIRIT_HOOK_OWNER "spirit"

/**
 * LF_SPIRIT_MAX_STONES:
 *
 * The most resurrection stones a character keeps (the oldest of a space
 * are forgotten first).
 */
#define LF_SPIRIT_MAX_STONES (256)

/**
 * LF_SPIRIT_HOME_RADIUS:
 *
 * The metres within which a ghost is at its spirit healer (or stone) and
 * may resurrect there.
 */
#define LF_SPIRIT_HOME_RADIUS (12.0)

/**
 * LF_SPIRIT_STONE_CHECK_SECONDS:
 *
 * How often a walk in a dungeon is checked for a new checkpoint stone.
 */
#define LF_SPIRIT_STONE_CHECK_SECONDS (1.0)

/**
 * LF_SPIRIT_CORPSE_PIN:
 *
 * The name of the map pin that marks the corpse.
 */
#define LF_SPIRIT_CORPSE_PIN "Your corpse"

/**
 * LfSpiritState:
 * @LF_SPIRIT_STATE_ALIVE: the player lives (or death.mode is not spirit)
 * @LF_SPIRIT_STATE_DEAD: the player died and is at the release prompt
 * @LF_SPIRIT_STATE_GHOST: the spirit was released: a ghost
 *
 * Where the player is in the WoW style death.  The nicks are saved and
 * scripted.
 */
typedef enum {
	LF_SPIRIT_STATE_ALIVE = 0,
	LF_SPIRIT_STATE_DEAD,
	LF_SPIRIT_STATE_GHOST
} LfSpiritState;

GType lf_spirit_state_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_STATE (lf_spirit_state_get_type())

/**
 * LfSpiritHow:
 * @LF_SPIRIT_HOW_CORPSE: at the corpse
 * @LF_SPIRIT_HOW_HEALER: at the spirit healer or stone (the sickness)
 * @LF_SPIRIT_HOW_OFFER: by an accepted offer (a spell, a script, a mod)
 *
 * How a resurrection came about (field "how" of
 * %LF_HOOK_SPIRIT_RESURRECT).  The nicks are scripted.
 */
typedef enum {
	LF_SPIRIT_HOW_CORPSE = 0,
	LF_SPIRIT_HOW_HEALER,
	LF_SPIRIT_HOW_OFFER
} LfSpiritHow;

GType lf_spirit_how_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_HOW (lf_spirit_how_get_type())

/**
 * LfSpiritPlace:
 * @space: (not nullable): the space key of lf_world_get_space_key()
 * @map_x: the world map pixel X (-1 unknown)
 * @map_y: the world map pixel Y
 * @block_x: an interior's RMB block column
 * @block_y: its block row
 * @record: its building record
 * @position: (array fixed-size=3): outside, Daggerfall world X, the
 *   height and world Z (the floating origin moves the engine's);
 *   inside, the engine position
 * @yaw: the heading, degrees
 *
 * A spot of the world that outlives a floating origin and a space
 * change: the corpse, the ghost's stone or healer.  Copy it with
 * lf_spirit_place_copy().
 */
typedef struct {
	gchar   *space;
	gint     map_x;
	gint     map_y;
	gint     block_x;
	gint     block_y;
	gint     record;
	gdouble  position[3];
	gdouble  yaw;
} LfSpiritPlace;

GType lf_spirit_place_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_PLACE (lf_spirit_place_get_type())

/**
 * lf_spirit_place_copy:
 * @self: a place
 *
 * Returns: (transfer full): a copy
 */
LfSpiritPlace *
lf_spirit_place_copy(const LfSpiritPlace *self);

/**
 * lf_spirit_place_free:
 * @self: (transfer full): a place
 */
void
lf_spirit_place_free(LfSpiritPlace *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSpiritPlace, lf_spirit_place_free)

/**
 * LfSpiritStone:
 * @space: (not nullable): the dungeon's (or instance's) space key
 * @position: (array fixed-size=3): the engine position (dungeons do not
 *   float)
 * @name: (not nullable): "Entrance stone" or "Checkpoint stone N"
 * @entrance: whether it is the entrance stone
 *
 * A resurrection stone.  Copy it with lf_spirit_stone_copy().
 */
typedef struct {
	gchar   *space;
	gdouble  position[3];
	gchar   *name;
	gboolean entrance;
} LfSpiritStone;

GType lf_spirit_stone_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_STONE (lf_spirit_stone_get_type())

/**
 * lf_spirit_stone_copy:
 * @self: a stone
 *
 * Returns: (transfer full): a copy
 */
LfSpiritStone *
lf_spirit_stone_copy(const LfSpiritStone *self);

/**
 * lf_spirit_stone_free:
 * @self: (transfer full): a stone
 */
void
lf_spirit_stone_free(LfSpiritStone *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSpiritStone, lf_spirit_stone_free)

#define LF_TYPE_SPIRIT (lf_spirit_get_type())
G_DECLARE_FINAL_TYPE(LfSpirit, lf_spirit, LF, SPIRIT, GObject)

/**
 * LfSpirit:
 *
 * The WoW style death of a session (object data, see
 * lf_spirit_attach()).  Signals: #LfSpirit::released when the spirit is
 * released, #LfSpirit::resurrected when the player lives again,
 * #LfSpirit::changed for every change of state, offer or stones.
 */

/**
 * lf_spirit_attach:
 * @session: the session
 *
 * Attaches (once) the spirit to the session: its hooks (the death, the
 * space changes, the tick, new game and load) and its save section.
 * lf_session_new() does it.
 *
 * Returns: (transfer none): the spirit
 */
LfSpirit *
lf_spirit_attach(LfSession *session);

/**
 * lf_spirit_get_for_session:
 * @session: the session
 *
 * Returns: (transfer none) (nullable): the spirit lf_spirit_attach() made
 */
LfSpirit *
lf_spirit_get_for_session(LfSession *session);

/**
 * lf_spirit_get_session:
 * @self: an #LfSpirit
 *
 * Returns: (transfer none) (nullable): the session
 */
LfSession *
lf_spirit_get_session(LfSpirit *self);

/**
 * lf_spirit_reset:
 * @self: an #LfSpirit
 *
 * Forgets the state, the corpse, the stones and the offer, and lifts the
 * ghost's marks (a new game).
 */
void
lf_spirit_reset(LfSpirit *self);

/**
 * lf_spirit_is_enabled:
 * @self: an #LfSpirit
 *
 * Returns: %TRUE when death.mode is spirit and the game is not a
 *   hardcore one (activities.permadeath keeps its own death)
 */
gboolean
lf_spirit_is_enabled(LfSpirit *self);

/**
 * lf_spirit_get_state:
 * @self: an #LfSpirit
 *
 * Returns: where the player is in the death
 */
LfSpiritState
lf_spirit_get_state(LfSpirit *self);

/**
 * lf_spirit_session_is_ghost:
 * @session: (nullable): a session
 *
 * What the combat, casting, activation, rest and travel code asks: a
 * ghost touches and fights nothing.
 *
 * Returns: %TRUE while the session's player is a ghost
 */
gboolean
lf_spirit_session_is_ghost(LfSession *session);

/**
 * lf_spirit_entity_is_ghost:
 * @entity: (nullable): an entity
 *
 * What the enemy AI asks: a ghost is not seen, heard or followed.
 *
 * Returns: %TRUE for the player while it is a ghost
 */
gboolean
lf_spirit_entity_is_ghost(LfEntity *entity);

/**
 * lf_spirit_entity_set_ghost:
 * @entity: an entity
 * @ghost: whether it is marked a ghost
 *
 * Sets or clears the mark lf_spirit_entity_is_ghost() reads.  #LfSpirit
 * does it for the player; it is public for mods and tests that need a
 * ghost the enemy AI ignores without a death.
 */
void
lf_spirit_entity_set_ghost(
	LfEntity *entity,
	gboolean  ghost
);

/**
 * lf_spirit_get_corpse:
 * @self: an #LfSpirit
 *
 * Returns: (transfer none) (nullable): where the corpse lies, %NULL
 *   when the player has not died (or has resurrected)
 */
const LfSpiritPlace *
lf_spirit_get_corpse(LfSpirit *self);

/**
 * lf_spirit_get_killer:
 * @self: an #LfSpirit
 *
 * Returns: (transfer none): the name of whoever killed the player ("" for
 *   none)
 */
const gchar *
lf_spirit_get_killer(LfSpirit *self);

/**
 * lf_spirit_get_home:
 * @self: an #LfSpirit
 * @out_name: (out) (optional) (transfer none): the healer's or stone's name
 * @out_stone: (out) (optional): whether it is a stone
 *
 * Returns: (transfer none) (nullable): where the ghost was put (its spirit
 *   healer or stone), %NULL for a player that is no ghost
 */
const LfSpiritPlace *
lf_spirit_get_home(
	LfSpirit     *self,
	const gchar **out_name,
	gboolean     *out_stone
);

/**
 * lf_spirit_get_corpse_direction:
 * @self: an #LfSpirit
 * @out_bearing: (out) (optional): the bearing to the corpse in degrees,
 *   0 north (Daggerfall's yaw), clockwise
 * @out_distance: (out) (optional): the straight distance in metres
 * @out_elsewhere: (out) (optional): %TRUE when the corpse lies in another
 *   space (an interior or dungeon: the direction then leads to its door)
 *
 * The corpse direction indicator of the HUD.  A corpse in a building or
 * a dungeon that the ghost left behind is reached through its door: the
 * location's start outside.
 *
 * Returns: %TRUE when there is a corpse to point at
 */
gboolean
lf_spirit_get_corpse_direction(
	LfSpirit *self,
	gdouble  *out_bearing,
	gdouble  *out_distance,
	gboolean *out_elsewhere
);

/**
 * lf_spirit_can_resurrect_at_corpse:
 * @self: an #LfSpirit
 *
 * Returns: %TRUE for a ghost within death.spirit-corpse-radius metres of
 *   its corpse (or of its door, for a corpse inside)
 */
gboolean
lf_spirit_can_resurrect_at_corpse(LfSpirit *self);

/**
 * lf_spirit_can_resurrect_at_healer:
 * @self: an #LfSpirit
 *
 * Returns: %TRUE for a ghost within %LF_SPIRIT_HOME_RADIUS metres of the
 *   spirit healer or stone it was put at
 */
gboolean
lf_spirit_can_resurrect_at_healer(LfSpirit *self);

/**
 * lf_spirit_release:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * The dead player releases the spirit.  %LF_HOOK_SPIRIT_RELEASE (a
 * transform: "kind" (the space: exterior, interior or dungeon), "x", "y",
 * "z", "killer-name"; "cancel" true keeps the prompt), then the
 * destination: in a dungeon, delve or instance the resurrection stone of
 * the space with the shortest walking path from the corpse (the entrance
 * stone alone when no other was lit), elsewhere the spirit healer
 * closest by travel from the corpse (or from the location of the
 * building the corpse lies in); %LF_HOOK_SPIRIT_HEALER (a transform:
 * "kind" (stone or healer), "name", "index", "length"; "x", "y", "z"
 * for a stone, "map-x", "map-y" for a healer are read back, "cancel"
 * refuses) lets mods choose another.  The player then stands there,
 * alive as a ghost (full health, no weapon readied), the corpse is
 * marked by a map pin and #LfSpirit::released is emitted.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when the player is
 *   not at the prompt or a hook refused; a world error when the
 *   destination cannot be entered (the player stays dead)
 */
gboolean
lf_spirit_release(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_resurrect_at_corpse:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * The ghost resurrects at its corpse (%LF_HOOK_SPIRIT_RESURRECT, "how"
 * corpse): alive with death.respawn-health percent of its health,
 * fatigue and magicka, no sickness and no durability loss.  A corpse in
 * a building or dungeon is entered first.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when the player is no
 *   ghost, too far from the corpse, or a hook refused
 */
gboolean
lf_spirit_resurrect_at_corpse(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_resurrect_at_healer:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * The ghost resurrects at its spirit healer or stone (%LF_HOOK_SPIRIT_RESURRECT,
 * "how" healer): as at the corpse, plus the resurrection sickness
 * (death.debuff-seconds, death.debuff-attributes, through
 * lf_combat_feel_start_debuff()) and the durability loss of
 * death.durability-loss percent on every worn piece (0 turns it off).
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when the player is no
 *   ghost, not at the healer, or a hook refused
 */
gboolean
lf_spirit_resurrect_at_healer(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_resurrect:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * The one resurrection action of the HUD button and the `spirit` input
 * action: a standing offer is accepted, else the ghost resurrects at its
 * corpse when within reach, else at its healer when there.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED when none applies
 */
gboolean
lf_spirit_resurrect(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_describe:
 * @self: an #LfSpirit
 *
 * The HUD banner of a ghost: the corpse's distance and compass
 * direction (the direction indicator), and what the ghost may do here.
 *
 * Returns: (transfer full) (nullable): the line, %NULL for a player that
 *   is no ghost
 */
gchar *
lf_spirit_describe(LfSpirit *self);

/**
 * lf_spirit_offer_resurrection:
 * @self: an #LfSpirit
 * @from: (nullable): who offers it ("a cleric", a mod's name)
 * @seconds: how long the offer stands, 0 for no limit, negative for
 *   death.spirit-offer-seconds
 *
 * Offers the dead (at the prompt or a ghost) a resurrection, which
 * lf_spirit_accept_offer() takes: the "Accept resurrection" of the death
 * screen.  A new offer replaces the old one.
 *
 * Returns: %TRUE when the player is dead or a ghost under death.mode spirit
 */
gboolean
lf_spirit_offer_resurrection(
	LfSpirit    *self,
	const gchar *from,
	gdouble      seconds
);

/**
 * lf_spirit_get_offer:
 * @self: an #LfSpirit
 * @out_seconds: (out) (optional): the seconds left (0 for no limit)
 *
 * Returns: (transfer none) (nullable): who offers a resurrection, %NULL
 *   for no offer
 */
const gchar *
lf_spirit_get_offer(
	LfSpirit *self,
	gdouble  *out_seconds
);

/**
 * lf_spirit_decline_offer:
 * @self: an #LfSpirit
 *
 * Withdraws the standing offer.
 *
 * Returns: %TRUE when there was one
 */
gboolean
lf_spirit_decline_offer(LfSpirit *self);

/**
 * lf_spirit_accept_offer:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * Takes the offered resurrection (%LF_HOOK_SPIRIT_RESURRECT, "how" offer):
 * a dead player rises where the corpse lies, a ghost where it stands;
 * reduced health, fatigue and magicka, no sickness, no durability loss.
 *
 * Returns: %TRUE on success; %LF_ERROR_NOT_ALLOWED without an offer or
 *   when a hook refused
 */
gboolean
lf_spirit_accept_offer(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_add_stone:
 * @self: an #LfSpirit
 * @name: (nullable): its name, %NULL for a numbered checkpoint
 * @position: (array fixed-size=3) (nullable): the engine position in the
 *   player's dungeon, %NULL for where the player stands
 *
 * Lights a resurrection stone in the dungeon, delve or instance the
 * player is in (scripts, mods; walking lights them by itself).
 *
 * Returns: %TRUE when a stone was added; %FALSE outside a dungeon
 */
gboolean
lf_spirit_add_stone(
	LfSpirit     *self,
	const gchar  *name,
	const gfloat *position
);

/**
 * lf_spirit_get_stones:
 * @self: an #LfSpirit
 * @space: (nullable): a space key, %NULL for the player's space
 *
 * Returns: (transfer container) (element-type LfSpiritStone): the stones
 *   of the space, oldest first
 */
GPtrArray *
lf_spirit_get_stones(
	LfSpirit    *self,
	const gchar *space
);

/**
 * lf_spirit_get_healers:
 * @self: an #LfSpirit
 *
 * The spirit healers of the world (lf_spirit_healers_collect()), built
 * on first use and kept.
 *
 * Returns: (transfer none) (element-type LfSpiritHealer) (nullable): the
 *   healers, %NULL without a world
 */
GPtrArray *
lf_spirit_get_healers(LfSpirit *self);

/**
 * lf_spirit_apply_look:
 * @self: an #LfSpirit
 * @look: (inout): the grade of the 3D view
 *
 * Layers the ghost's grey on @look while the player is a ghost (the
 * game's colour grade calls it every frame).
 *
 * Returns: %TRUE when @look was changed
 */
gboolean
lf_spirit_apply_look(
	LfSpirit      *self,
	LfColourGrade *look
);

/**
 * lf_spirit_boost_speed:
 * @session: (nullable): the session
 * @attribute: the Speed attribute the motor would get
 *
 * Returns: @attribute, raised for a ghost (lf_spirit_ghost_speed_attribute())
 */
gint
lf_spirit_boost_speed(
	LfSession *session,
	gint       attribute
);

/**
 * lf_spirit_save_state:
 * @self: an #LfSpirit
 *
 * The section's state: an a{sv} with "state" (s, nick), "killer" (s),
 * "corpse" and "home" (each `(siiiiidddd)` or absent), "home-name" (s),
 * "home-stone" (b), "stones" (`a(sdddsb)`: space, x, y, z, name, entrance), "offer-from" (s),
 * "offer-left" (d), "pin" (u) and "prior-chosen" (u).
 *
 * Returns: (transfer floating): the state
 */
GVariant *
lf_spirit_save_state(LfSpirit *self);

/**
 * lf_spirit_restore_state:
 * @self: an #LfSpirit
 * @state: a state of lf_spirit_save_state()
 * @error: return location for a #GError
 *
 * Replaces the state; %LF_ERROR_INVALID_DATA (nothing changed) for a
 * state of the wrong type, an unknown state nick, a ghost without a corpse,
 * or non-finite numbers.
 *
 * Returns: %TRUE on success
 */
gboolean
lf_spirit_restore_state(
	LfSpirit  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_SPIRIT_H */
