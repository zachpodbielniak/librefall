/*
 * lf-hit-numbers.h - floating damage numbers and the damage flash
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.4.  The damage the player deals rises from the foe as a
 * number (libregnum's #LrgFloatingText); the damage the player takes
 * flashes the edges of the screen red.  See docs/ui/hud-pieces.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_HIT_NUMBERS_H
#define LF_HIT_NUMBERS_H

#include <glib-object.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_HIT_NUMBERS_MAX:
 *
 * Numbers alive at once (the oldest goes first).
 */
#define LF_HIT_NUMBERS_MAX (16)

/**
 * LF_HIT_NUMBERS_LIFETIME:
 *
 * Seconds a number lives.
 */
#define LF_HIT_NUMBERS_LIFETIME (1.1)

/**
 * LF_HIT_NUMBERS_HEAD_HEIGHT:
 *
 * How far above the foe's feet a number appears, engine units.
 */
#define LF_HIT_NUMBERS_HEAD_HEIGHT (1.6f)

/**
 * LF_HIT_NUMBERS_FLASH_SECONDS:
 *
 * How long the damage flash takes to fade.
 */
#define LF_HIT_NUMBERS_FLASH_SECONDS (0.6)

#define LF_TYPE_HIT_NUMBERS (lf_hit_numbers_get_type())

G_DECLARE_FINAL_TYPE(LfHitNumbers, lf_hit_numbers, LF, HIT_NUMBERS, GObject)

/**
 * LfHitNumbers:
 *
 * The numbers and the flash's strength.  #LfHud feeds it from
 * %LF_HOOK_DAMAGE_APPLIED.
 */

/**
 * lf_hit_numbers_new:
 *
 * Returns: (transfer full): no numbers, no flash
 */
LfHitNumbers *
lf_hit_numbers_new(void);

/**
 * lf_hit_numbers_add:
 * @self: an #LfHitNumbers
 * @amount: damage dealt (0 or less adds nothing)
 * @feet: (array fixed-size=3): the foe's feet
 * @fatal: the hit killed (drawn larger and redder)
 *
 * Returns: the number's id, 0 when nothing was added
 */
guint
lf_hit_numbers_add(
	LfHitNumbers *self,
	gint          amount,
	const gfloat *feet,
	gboolean      fatal
);

/**
 * lf_hit_numbers_add_miss:
 * @self: an #LfHitNumbers
 * @feet: (array fixed-size=3): the foe's feet (or the spot in front of
 *   the player for a swing at thin air)
 *
 * Gaps (G10, ui.hit-number-misses): a grey "Miss" where a blow failed.
 *
 * Returns: the number's id
 */
guint
lf_hit_numbers_add_miss(
	LfHitNumbers *self,
	const gfloat *feet
);

/**
 * lf_hit_numbers_add_heal:
 * @self: an #LfHitNumbers
 * @amount: health restored (0 or less adds nothing)
 * @feet: (array fixed-size=3): where it rises (the player's feet)
 *
 * Gaps (G10, ui.hit-number-heals): a green "+N" where health came back.
 *
 * Returns: the number's id, 0 when nothing was added
 */
guint
lf_hit_numbers_add_heal(
	LfHitNumbers *self,
	gint          amount,
	const gfloat *feet
);

/**
 * lf_hit_numbers_flash:
 * @self: an #LfHitNumbers
 * @damage_fraction: the hit as a share of the player's maximum health
 *
 * Starts the damage flash: a quarter strength for the lightest hit, full
 * for a hit of a fifth of the health or more; a weaker hit does not
 * dim a stronger flash still showing.
 */
void
lf_hit_numbers_flash(
	LfHitNumbers *self,
	gfloat        damage_fraction
);

/**
 * lf_hit_numbers_update:
 * @self: an #LfHitNumbers
 * @delta: seconds passed
 */
void
lf_hit_numbers_update(
	LfHitNumbers *self,
	gdouble       delta
);

/**
 * lf_hit_numbers_get_count:
 * @self: an #LfHitNumbers
 *
 * Returns: the numbers alive
 */
guint
lf_hit_numbers_get_count(LfHitNumbers *self);

/**
 * lf_hit_numbers_get_text:
 * @self: an #LfHitNumbers
 * @index: 0 for the oldest
 *
 * Returns: (transfer none) (nullable): the number's text
 */
const gchar *
lf_hit_numbers_get_text(
	LfHitNumbers *self,
	guint         index
);

/**
 * lf_hit_numbers_get_state:
 * @self: an #LfHitNumbers
 * @index: 0 for the oldest
 * @position: (out caller-allocates) (array fixed-size=3) (optional):
 *   where it stands now (risen), engine space
 * @alpha: (out) (optional): its opacity
 * @scale: (out) (optional): its size factor (a pop when it appears,
 *   larger for a fatal hit)
 * @rgba: (out caller-allocates) (array fixed-size=4) (optional): its
 *   colour, 0 .. 1
 *
 * Returns: %TRUE for an index in range
 */
gboolean
lf_hit_numbers_get_state(
	LfHitNumbers *self,
	guint         index,
	gfloat       *position,
	gfloat       *alpha,
	gfloat       *scale,
	gfloat       *rgba
);

/**
 * lf_hit_numbers_get_flash:
 * @self: an #LfHitNumbers
 *
 * Returns: the damage flash's opacity now, 0 .. 1
 */
gfloat
lf_hit_numbers_get_flash(LfHitNumbers *self);

/**
 * lf_hit_numbers_clear:
 * @self: an #LfHitNumbers
 *
 * Drops the numbers and the flash (a change of space, a load).
 */
void
lf_hit_numbers_clear(LfHitNumbers *self);

G_END_DECLS

#endif /* LF_HIT_NUMBERS_H */
