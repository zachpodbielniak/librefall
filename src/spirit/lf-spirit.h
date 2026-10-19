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
 * ghost at the closest spirit healer (outdoors and in towns: the healer
 * of a temple, a graveyard, a town or a wayside place of the map, closest
 * by the road network's travel cost; the healer stands there as a figure
 * only the ghost sees and speaks to) or at the closest resurrection stone
 * (in dungeons, delves and instances: the entrance stone at the door and
 * the checkpoint stones the player lit, drawn as glowing standing stones,
 * closest by the navigation mesh's walking path, never the straight
 * line).  A ghost runs half again as fast, touches and fights nothing but
 * passes doorways (back into the instance that holds its corpse), is
 * ignored by foes, sees the world grey, and resurrects at the corpse
 * (drawn where it fell; reduced health, fatigue and magicka) or at the
 * healer or a stone (the same, plus the resurrection sickness and the
 * durability loss).  Saved in the section "spirit" version 1.  See
 * docs/combat/death.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SPIRIT_H
#define LF_SPIRIT_H

#include <glib-object.h>

#include "lf-types.h"
#include "assets/lf-assets.h"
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
 * LF_SPIRIT_HEALER_DISTANCE:
 *
 * The metres in front of the ghost's arrival the spirit healer stands
 * (less when a wall is nearer).
 */
#define LF_SPIRIT_HEALER_DISTANCE (4.0)

/**
 * LF_SPIRIT_ACTIVATE_REACH:
 *
 * The metres from the eye to the near side of the spirit healer, a
 * resurrection stone or the corpse within which the ghost activates it
 * (lf_spirit_activate()): the healer can be spoken to from where the
 * release put the ghost.
 */
#define LF_SPIRIT_ACTIVATE_REACH (5.0)

/**
 * LF_SPIRIT_HEALER_ASK_SECONDS:
 *
 * How long the spirit healer's question stands after the ghost speaks to
 * it: speaking again (or the spirit action) within it is the answer.
 */
#define LF_SPIRIT_HEALER_ASK_SECONDS (15.0)

/**
 * LF_SPIRIT_HEALER_ARCHIVE:
 *
 * The spirit healer's figure: a TEXTURE archive of the player's own
 * data (the temple's robed elder with his staff, record
 * %LF_SPIRIT_HEALER_RECORD), drawn pale and shining.
 */
#define LF_SPIRIT_HEALER_ARCHIVE (181)

/**
 * LF_SPIRIT_HEALER_RECORD:
 *
 * The record of %LF_SPIRIT_HEALER_ARCHIVE.
 */
#define LF_SPIRIT_HEALER_RECORD (2)

/**
 * LF_SPIRIT_STONE_ARCHIVE:
 *
 * A resurrection stone's look: the outdoor standing stone of the
 * player's own data (record %LF_SPIRIT_STONE_RECORD), drawn larger and
 * glowing.
 */
#define LF_SPIRIT_STONE_ARCHIVE (212)

/**
 * LF_SPIRIT_STONE_RECORD:
 *
 * The record of %LF_SPIRIT_STONE_ARCHIVE.
 */
#define LF_SPIRIT_STONE_RECORD (18)

/**
 * LF_SPIRIT_CORPSE_ARCHIVE:
 *
 * The player's corpse: the fallen person of the player's own data
 * (record %LF_SPIRIT_CORPSE_RECORD, the body Daggerfall leaves of a
 * slain human foe).
 */
#define LF_SPIRIT_CORPSE_ARCHIVE (380)

/**
 * LF_SPIRIT_CORPSE_RECORD:
 *
 * The record of %LF_SPIRIT_CORPSE_ARCHIVE.
 */
#define LF_SPIRIT_CORPSE_RECORD (1)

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

/**
 * LfSpiritSightKind:
 * @LF_SPIRIT_SIGHT_CORPSE: the player's corpse, where it fell (seen while
 *   dead or a ghost)
 * @LF_SPIRIT_SIGHT_HEALER: the spirit healer the ghost was sent to (seen
 *   only by the ghost, as in WoW)
 * @LF_SPIRIT_SIGHT_STONE: a resurrection stone of the dungeon (seen by
 *   everyone while death.mode is spirit)
 *
 * What a visible thing of the WoW style death is.
 */
typedef enum {
	LF_SPIRIT_SIGHT_CORPSE = 0,
	LF_SPIRIT_SIGHT_HEALER,
	LF_SPIRIT_SIGHT_STONE
} LfSpiritSightKind;

GType lf_spirit_sight_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_SIGHT_KIND (lf_spirit_sight_kind_get_type())

/**
 * LfSpiritSight:
 * @kind: what it is
 * @position: engine position of its feet in the active space
 * @archive: the TEXTURE archive it is drawn with
 * @record: the record
 * @scale: the billboard's size against the record's own
 * @home: whether it is the ghost's chosen healer or stone
 * @name: (not nullable): its name ("Your corpse", the healer's place,
 *   the stone's)
 *
 * One visible thing of the active space (lf_spirit_get_sights()).
 */
typedef struct {
	LfSpiritSightKind kind;
	gfloat            position[3];
	guint             archive;
	guint             record;
	gfloat            scale;
	gboolean          home;
	gchar            *name;
} LfSpiritSight;

GType lf_spirit_sight_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SPIRIT_SIGHT (lf_spirit_sight_get_type())

/**
 * lf_spirit_sight_copy:
 * @self: a sight
 *
 * Returns: (transfer full): a copy
 */
LfSpiritSight *
lf_spirit_sight_copy(const LfSpiritSight *self);

/**
 * lf_spirit_sight_free:
 * @self: (transfer full): a sight
 */
void
lf_spirit_sight_free(LfSpiritSight *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfSpiritSight, lf_spirit_sight_free)

/**
 * lf_spirit_sight_pick:
 * @sights: (element-type LfSpiritSight): the sights
 * @eye: (array fixed-size=3): the ray's origin
 * @direction: (array fixed-size=3): its direction (unit length)
 * @reach: the farthest along the ray, metres
 * @out_distance: (out) (optional): the distance to the one picked
 *
 * The sight the ray meets first within @reach (to the sight's near
 * side): each is an upright
 * cylinder over its feet (a figure 2.2 m tall and 0.7 m about, a stone
 * 1.8 m and 0.7 m, a corpse 0.9 m and 1.0 m); an eye standing inside a
 * cylinder does not meet it.  Pure: walls are the caller's.
 *
 * Returns: the index in @sights, -1 for none
 */
gint
lf_spirit_sight_pick(
	GPtrArray    *sights,
	const gfloat *eye,
	const gfloat *direction,
	gdouble       reach,
	gdouble      *out_distance
);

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
 * @out_bearing: (out) (optional): the compass bearing to the corpse in
 *   degrees, 0 north, 90 east, clockwise (the look's yaw towards it is
 *   180 - bearing, #LfCameraRig's yaw looking along +Z, which is south)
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
 * lf_spirit_get_sights:
 * @self: an #LfSpirit
 *
 * The visible things of the active space, in engine coordinates: the
 * corpse while the player is dead or a ghost and it lies here; the
 * spirit healer, for the ghost only, %LF_SPIRIT_HEALER_DISTANCE in front
 * of the place the release put it (fewer metres before a wall, on the
 * ground); and every resurrection stone of the space while
 * lf_spirit_is_enabled().  The presentation draws them
 * (lf_spirit_draw()); lf_spirit_activate() picks them.
 *
 * Returns: (transfer full) (element-type LfSpiritSight): the sights
 */
GPtrArray *
lf_spirit_get_sights(LfSpirit *self);

/**
 * lf_spirit_activate:
 * @self: an #LfSpirit
 * @eye: (array fixed-size=3): the activation ray's origin
 * @direction: (array fixed-size=3): its direction
 * @out_kind: (out) (optional): what was activated
 * @error: return location for a #GError
 *
 * The ghost's activation (lf_session_activate() asks first): the sight
 * the ray meets within %LF_SPIRIT_ACTIVATE_REACH, not behind a wall.
 *
 * - The corpse: resurrection at the corpse.
 * - The spirit healer: the first word is its question (the price, the
 *   sickness and the wear, posted as a message; the question stands
 *   %LF_SPIRIT_HEALER_ASK_SECONDS); speaking again within it is the
 *   answer: resurrection at the healer.
 * - A resurrection stone (any stone of the space): resurrection there,
 *   with the healer's price.
 *
 * Returns: %TRUE when a sight was used; %FALSE with %LF_ERROR_NOT_FOUND
 *   when the ray meets none (or the player is no ghost), with another
 *   error when the resurrection was refused (a hook)
 */
gboolean
lf_spirit_activate(
	LfSpirit           *self,
	const gfloat       *eye,
	const gfloat       *direction,
	LfSpiritSightKind  *out_kind,
	GError            **error
);

/**
 * lf_spirit_is_healer_asking:
 * @self: an #LfSpirit
 *
 * Returns: %TRUE while the spirit healer's question stands
 */
gboolean
lf_spirit_is_healer_asking(LfSpirit *self);

/**
 * lf_spirit_holds_space:
 * @session: (nullable): a session
 * @space_key: a space key (lf_world_get_space_key())
 *
 * Whether the player's corpse lies in @space_key while the player is dead
 * or a ghost.  The owner of an instance (#LfDelves) keeps such an
 * instance (its run) when the ghost leaves it, so the ghost may run back
 * in (lf_spirit_enter_corpse_space()).
 *
 * Returns: %TRUE when the corpse holds @space_key
 */
gboolean
lf_spirit_holds_space(
	LfSession   *session,
	const gchar *space_key
);

/**
 * lf_spirit_enter_corpse_space:
 * @self: an #LfSpirit
 * @error: return location for a #GError
 *
 * The ghost goes in through the door of the space its corpse lies in,
 * from the corpse's location outside: a building or a classic dungeon
 * as through its door, an instance (a delve) by entering the run that
 * holds the corpse again (lf_delves_reenter(), at the instance's
 * entrance, its foes and treasure as they were left).  The ghost then
 * stands at the space's arrival and runs to the corpse.
 *
 * Returns: %TRUE when the ghost stands in the corpse's space;
 *   %LF_ERROR_NOT_ALLOWED for no ghost or an instance no offline owner
 *   keeps (an M19 online instance, a run that ended)
 */
gboolean
lf_spirit_enter_corpse_space(
	LfSpirit  *self,
	GError   **error
);

/**
 * lf_spirit_ghost_door:
 * @self: an #LfSpirit
 * @door: a static door (a building's or a dungeon's) the ghost activates
 * @out_handled: (out): whether this call went through the door
 * @error: return location for a #GError
 *
 * A ghost passes doorways (WoW's ghosts take zone lines and instance
 * portals), but the door of a location whose instance holds the corpse
 * leads back into that instance (lf_spirit_enter_corpse_space()), not
 * into the classic dungeon.  Other doors are left to #LfActivation
 * (@out_handled %FALSE).
 *
 * Returns: %FALSE with @error when the instance could not be entered
 */
gboolean
lf_spirit_ghost_door(
	LfSpirit       *self,
	LfSceneObject  *door,
	gboolean       *out_handled,
	GError        **error
);

/**
 * lf_spirit_draw:
 * @self: an #LfSpirit
 * @assets: the asset store (the player's own data)
 * @eye: (array fixed-size=3): the camera position
 *
 * Presentation: draws lf_spirit_get_sights() in the 3D pass as upright
 * billboards of the player's own data (the healer pale and shining, the
 * stones glowing, the corpse as it lies) and a pale column of light over
 * the corpse and the healer for the ghost.  Needs a graphics context; a
 * missing texture draws nothing.
 */
void
lf_spirit_draw(
	LfSpirit     *self,
	LfAssets     *assets,
	const gfloat *eye
);

/**
 * lf_spirit_release_gpu:
 * @self: an #LfSpirit
 *
 * Drops the GPU data of lf_spirit_draw() (while the context exists).
 */
void
lf_spirit_release_gpu(LfSpirit *self);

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

/* --- the gaps unit G5: a realm that runs the death (online) --- */

/**
 * LfSpiritRealmFunc:
 * @spirit: the #LfSpirit
 * @request: the step asked of the realm: "release", "corpse", "healer",
 *   "accept" or "decline"
 * @user_data: the data given to lf_spirit_set_realm()
 *
 * Sends a step of the death to the realm that runs it.  The realm
 * answers later through lf_spirit_realm_released() and
 * lf_spirit_realm_risen().
 *
 * Returns: %TRUE when the request was sent
 */
typedef gboolean (*LfSpiritRealmFunc)(LfSpirit    *spirit,
                                      const gchar *request,
                                      gpointer     user_data);

/**
 * lf_spirit_set_realm:
 * @self: an #LfSpirit
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   where the steps go, %NULL to leave the realm
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Online, a realm with death-spirit runs the death: while @func is set,
 * the spirit is enabled whatever death.mode says, the release and every
 * resurrection (the death screen, the healer, the stones, the corpse,
 * the spirit action, scripts) are asked of the realm instead of done
 * here, the realm's stones replace the walk's checkpoints, and the save
 * holds no death (the realm's record does).  Leaving the realm ends a
 * death that was running: offline the character lives.
 */
void
lf_spirit_set_realm(
	LfSpirit          *self,
	LfSpiritRealmFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
);

/**
 * lf_spirit_is_realm:
 * @self: an #LfSpirit
 *
 * Returns: %TRUE while a realm runs the death (lf_spirit_set_realm())
 */
gboolean
lf_spirit_is_realm(LfSpirit *self);

/**
 * lf_spirit_realm_died:
 * @self: an #LfSpirit
 * @killer: (nullable): who killed the player
 *
 * The realm says the player died: the local player falls (the death
 * screen with its release prompt) and the corpse is where it stands.
 * Repeated (a log-in during the death) it only names the killer.
 *
 * Returns: %FALSE without a realm or a player
 */
gboolean
lf_spirit_realm_died(
	LfSpirit    *self,
	const gchar *killer
);

/**
 * lf_spirit_realm_released:
 * @self: an #LfSpirit
 * @stone: whether the realm chose a resurrection stone
 * @name: (nullable): the stone's or the healer's name
 * @map_x: the healer's map pixel (-1 for a stone or a room's start)
 * @map_y: its Y
 * @position: (nullable) (array fixed-size=3): the engine position the
 *   realm put the ghost at (a stone, a room's start), %NULL for a healer
 *   (the ghost goes to the arrival of its map pixel)
 * @move: whether the player is moved there (%FALSE when a ghost logs in
 *   again: it stands where it is)
 * @error: return location for a #GError
 *
 * The realm released the spirit: the player is a ghost (once; a repeat
 * only sets the home again).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_spirit_realm_released(
	LfSpirit      *self,
	gboolean       stone,
	const gchar   *name,
	gint           map_x,
	gint           map_y,
	const gfloat  *position,
	gboolean       move,
	GError       **error
);

/**
 * lf_spirit_realm_risen:
 * @self: an #LfSpirit
 * @how: how the realm raised the player
 * @health_pct: the percent of health, fatigue and magicka
 * @durability_pct: the wear the realm applied (the local gear wears as
 *   much)
 * @debuff_seconds: the sickness's seconds
 * @debuff_attributes: the attribute points the sickness takes
 * @position: (nullable) (array fixed-size=3): where the player rises
 *   (the corpse), %NULL where it stands
 * @error: return location for a #GError
 *
 * The realm raised the player with its own numbers (the spirit-resurrect
 * hook is not asked: the realm decided).
 *
 * Returns: %TRUE on success
 */
gboolean
lf_spirit_realm_risen(
	LfSpirit      *self,
	LfSpiritHow    how,
	gint           health_pct,
	gint           durability_pct,
	gint           debuff_seconds,
	gint           debuff_attributes,
	const gfloat  *position,
	GError       **error
);

/**
 * lf_spirit_realm_offer_ended:
 * @self: an #LfSpirit
 *
 * The realm says the offered resurrection is gone (declined, lapsed):
 * it is forgotten here without asking the realm again.
 */
void
lf_spirit_realm_offer_ended(LfSpirit *self);

/**
 * lf_spirit_realm_set_stones: (skip)
 * @self: an #LfSpirit
 * @space: (nullable): the space key, %NULL for the active space
 * @positions: (nullable): engine positions, three floats each, the
 *   entrance stone first
 * @n_stones: how many stones
 *
 * The stones the realm lit in a room replace the space's stones.
 */
void
lf_spirit_realm_set_stones(
	LfSpirit     *self,
	const gchar  *space,
	const gfloat *positions,
	guint         n_stones
);

G_END_DECLS

#endif /* LF_SPIRIT_H */
