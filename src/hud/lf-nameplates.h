/*
 * lf-nameplates.h - nameplates over characters' heads
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * World of Warcraft's V key, as three steps: enemies, then enemies and
 * friendlies, then off.  The plates are drawn by the HUD pieces; this
 * file decides who gets one.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_NAMEPLATES_H
#define LF_NAMEPLATES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "entity/lf-entity.h"
#include "entity/lf-entity-manager.h"
#include "entity/lf-npc-manager.h"

G_BEGIN_DECLS

/**
 * LF_NAMEPLATES_MAX:
 *
 * Plates drawn at once.  The nearest within range win.
 */
#define LF_NAMEPLATES_MAX (16)

/**
 * LF_NAMEPLATES_RANGE:
 *
 * Metres from the eye past which a plate is not collected.
 */
#define LF_NAMEPLATES_RANGE (40.0f)

/**
 * LF_NAMEPLATES_HEAD_HEIGHT:
 *
 * Metres above an entity's feet where its plate is anchored, above the
 * hit numbers (%LF_HIT_NUMBERS_HEAD_HEIGHT).
 */
#define LF_NAMEPLATES_HEAD_HEIGHT (2.15f)

/**
 * LfNameplateSide:
 * @LF_NAMEPLATE_SIDE_NONE: no plate (the player, a corpse, a neutral)
 * @LF_NAMEPLATE_SIDE_ENEMY: a hostile foe
 * @LF_NAMEPLATE_SIDE_FRIENDLY: an ally, a town defender or a living person
 *
 * Which side a character is on for the nameplate cycle.  Neutrals are
 * %LF_NAMEPLATE_SIDE_NONE: the enemies step shows hostiles only, and the
 * enemies-and-friendlies step adds friendlies without yellow neutrals.
 */
typedef enum {
	LF_NAMEPLATE_SIDE_NONE,
	LF_NAMEPLATE_SIDE_ENEMY,
	LF_NAMEPLATE_SIDE_FRIENDLY
} LfNameplateSide;

/**
 * LfNameplate:
 * @name: (nullable): the character's name; the plate owns it
 * @feet: engine feet, metres
 * @health: current health over maximum, 0 .. 1; negative when the
 *   plate is a name only (a townsperson has no combat health)
 * @hostile: %TRUE for an enemy plate, %FALSE for a friendly one
 * @distance2: squared metres from the origin the plates were collected at
 *
 * One plate the HUD can draw.  A boxed value: lf_nameplate_copy() and
 * lf_nameplate_free() for a heap copy, lf_nameplates_clear() for the
 * array lf_nameplates_collect() fills.
 */
typedef struct {
	gchar   *name;
	gfloat   feet[3];
	gfloat   health;
	gboolean hostile;
	gfloat   distance2;
} LfNameplate;

#define LF_TYPE_NAMEPLATE (lf_nameplate_get_type())
GType lf_nameplate_get_type(void) G_GNUC_CONST;

/**
 * lf_nameplate_copy:
 * @plate: a plate
 *
 * Returns: (transfer full): a copy, including its name
 */
LfNameplate *
lf_nameplate_copy(const LfNameplate *plate);

/**
 * lf_nameplate_free:
 * @plate: (nullable): a plate from lf_nameplate_copy()
 */
void
lf_nameplate_free(LfNameplate *plate);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfNameplate, lf_nameplate_free)

/**
 * lf_nameplates_clear:
 * @plates: (nullable) (array length=count): plates whose names to free
 * @count: how many
 *
 * Frees each name and leaves the slots empty.  The slots themselves
 * stay (a caller-allocated array).
 */
void
lf_nameplates_clear(
	LfNameplate *plates,
	guint        count
);

/**
 * lf_nameplate_mode_next:
 * @mode: the mode showing now
 *
 * The V cycle: off, then enemies, then enemies and friendlies, then off.
 *
 * Returns: the mode the next press shows
 */
LfNameplateMode
lf_nameplate_mode_next(LfNameplateMode mode);

/**
 * lf_nameplate_classify_entity:
 * @entity: (nullable): an entity of the active space
 *
 * The player, a corpse and a passive neutral get no plate.  A hostile
 * foe is an enemy.  A town defender, or anyone on the player's ally
 * team, is friendly even when the hostile flag is set.
 *
 * Returns: which plate, if any
 */
LfNameplateSide
lf_nameplate_classify_entity(LfEntity *entity);

/**
 * lf_nameplate_classify_npc:
 * @npc: (nullable): a person of the active space
 *
 * A living townsperson is friendly.  A dead one gets no plate.  Guards
 * are #LfEnemy entities, not people, so they go through
 * lf_nameplate_classify_entity().
 *
 * Returns: which plate, if any
 */
LfNameplateSide
lf_nameplate_classify_npc(LfNpc *npc);

/**
 * lf_nameplate_mode_shows:
 * @mode: the cycle's step
 * @side: a character's side
 *
 * Returns: %TRUE when @mode draws a plate for @side
 */
gboolean
lf_nameplate_mode_shows(
	LfNameplateMode mode,
	LfNameplateSide side
);

/**
 * lf_nameplates_collect:
 * @entities: (nullable): the space's entities (the player is not among
 *   them; a player placed there is still skipped)
 * @npcs: (nullable): the space's people
 * @origin: (array fixed-size=3): the eye the range is measured from, metres
 * @mode: which step of the cycle is showing
 * @out_plates: (out caller-allocates) (array length=max_out): the nearest
 *   plates, each owning its name until lf_nameplates_clear()
 * @max_out: how many @out_plates can hold
 *
 * Hostile foes in the enemies step; those plus allies, defenders and
 * living people in the enemies-and-friendlies step.  Nothing while the
 * mode is off.  Farther than %LF_NAMEPLATES_RANGE is left out.  When
 * more qualify than @max_out, the nearest are kept.
 *
 * Returns: how many @out_plates were filled, nearest first
 */
guint
lf_nameplates_collect(
	LfEntityManager *entities,
	LfNpcManager    *npcs,
	const gfloat    *origin,
	LfNameplateMode  mode,
	LfNameplate     *out_plates,
	guint            max_out
);

G_END_DECLS

#endif /* LF_NAMEPLATES_H */
