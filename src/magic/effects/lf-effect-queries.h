/*
 * lf-effect-queries.h - what the Alteration, Illusion, Mysticism and
 *                       Thaumaturgy effects expose to the game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U5.2b (m5-effects-b).  The effects themselves are private GTypes in
 * lf-effects-alteration.c, lf-effects-illusion.c, lf-effects-mysticism.c
 * and lf-effects-thaumaturgy.c (ports of Daggerfall Unity's
 * Game/MagicAndEffects/Effects, MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).  This header is how the rest of the game, the
 * UI and scripts reach their state: the choices some effects wait for,
 * what the detect effects found, the Shield's strength, the Teleport
 * anchor, the spell lights and soul gems.  See docs/magic/mysticism.org
 * and its siblings.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EFFECT_QUERIES_H
#define LF_EFFECT_QUERIES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/* --- choices --- */

/**
 * lf_effects_find_choice:
 * @manager: an #LfEffectManager (the player's)
 *
 * Daggerfall Unity opens a window for four effects and waits for the
 * player: Create Item (the item list), Dispel Magic (the spells on the
 * player), Teleport (set the anchor or teleport to it) and Identify (the
 * unidentified items).  librefall keeps that choice on the live effect;
 * the UI or a script lists it with lf_effects_get_choice_count() and
 * lf_effects_get_choice_label() and answers with lf_effects_choose().
 * While its choice is pending the effect does not expire.
 *
 * Returns: (transfer none) (nullable): the oldest effect waiting for a
 *   choice, %NULL when none is
 */
LfEffect *
lf_effects_find_choice(LfEffectManager *manager);

/**
 * lf_effects_get_choice_count:
 * @effect: an effect from lf_effects_find_choice()
 *
 * Returns: the number of choices, 0 for an effect that offers none or
 *   whose choice was made
 */
guint
lf_effects_get_choice_count(LfEffect *effect);

/**
 * lf_effects_get_choice_label:
 * @effect: an effect from lf_effects_find_choice()
 * @index: a choice index
 *
 * Returns: (transfer full) (nullable): the label of choice @index
 *   (an item, a spell, "Anchor" / "Teleport"), %NULL out of range
 */
gchar *
lf_effects_get_choice_label(
	LfEffect *effect,
	guint     index
);

/**
 * lf_effects_choose:
 * @effect: an effect from lf_effects_find_choice()
 * @index: the choice, -1 to cancel
 * @error: return location for a #GError
 *
 * Answers the effect's prompt.  Create Item adds the item to the host's
 * inventory (it vanishes when the effect ends); Dispel Magic removes the
 * chosen spell (the player's own always, another caster's on a chance
 * roll); Teleport's choice 0 sets the anchor here and 1 returns to it;
 * Identify spends its spell points and identifies the chosen item on a
 * chance roll (the prompt stays open for more items).  -1 closes the
 * prompt.
 *
 * Returns: %TRUE when the choice was taken; %FALSE with
 *   %LF_ERROR_NOT_FOUND for an index out of range or no pending choice,
 *   %LF_ERROR_NOT_ALLOWED when the game refuses it (no anchor set, not
 *   enough spell points)
 */
gboolean
lf_effects_choose(
	LfEffect  *effect,
	gint       index,
	GError   **error
);

/* --- detection --- */

/**
 * lf_effects_get_detected_count:
 * @manager: an #LfEffectManager
 * @key: "Detect-Enemy", "Detect-Magic" or "Detect-Treasure"
 *
 * What the running detect effect of @key found at its last magic round
 * (DFU `DetectEffect.DetectedObjects`, shown by the HUD compass): enemies,
 * entities under magic effects, or non-empty loot containers within
 * 14 metres of the host.
 *
 * Returns: the number of objects, 0 without the effect
 */
guint
lf_effects_get_detected_count(
	LfEffectManager *manager,
	const gchar     *key
);

/**
 * lf_effects_get_detected_position:
 * @manager: an #LfEffectManager
 * @key: a detect effect key
 * @index: an object index
 * @position: (out caller-allocates) (array fixed-size=3): its current
 *   engine position
 *
 * Returns: %TRUE when the object exists (it may have gone since the last
 *   round)
 */
gboolean
lf_effects_get_detected_position(
	LfEffectManager *manager,
	const gchar     *key,
	guint            index,
	gfloat          *position
);

/* --- Shield --- */

/**
 * lf_effects_get_shield_remaining:
 * @manager: an #LfEffectManager
 *
 * Returns: the damage the running Shield still absorbs, 0 without one
 */
gint
lf_effects_get_shield_remaining(LfEffectManager *manager);

/* --- Teleport --- */

/**
 * lf_effects_has_teleport_anchor:
 * @manager: an #LfEffectManager (the player's)
 *
 * Returns: %TRUE while a Teleport anchor is set (kept by the effect that
 *   set it, saved with the player's effects)
 */
gboolean
lf_effects_has_teleport_anchor(LfEffectManager *manager);

/* --- lights --- */

/**
 * lf_effects_get_spell_light:
 * @manager: an #LfEffectManager (the player's)
 * @session: (nullable): the session (the player's look), %NULL for the
 *   host's position and yaw
 * @position: (out caller-allocates) (array fixed-size=3): engine position
 * @rgb: (out caller-allocates) (array fixed-size=3): linear colour 0 .. 1
 * @radius: (out): reach in metres
 * @intensity: (out): brightness multiplier
 *
 * The light of the host's Light effect (DFU's magic candle: white,
 * 15 m, 1.4 m in front of the player) or, without one, of a Mage Light
 * variant (its colour, 18 m, intensity 1.1, on the player).
 * #LfLighting adds it to the point lights.
 *
 * Returns: %TRUE when a spell light shines
 */
gboolean
lf_effects_get_spell_light(
	LfEffectManager *manager,
	LfSession       *session,
	gfloat          *position,
	gfloat          *rgb,
	gfloat          *radius,
	gfloat          *intensity
);

/* --- soul gems --- */

/**
 * lf_effects_fill_soul_trap:
 * @owner: whose inventory holds the soul gems (the player)
 * @mobile_id: the mobile id of the soul
 * @azuras_star_only: only an empty Azura's Star may take it
 *
 * DFU `SoulTrap.FillEmptyTrapItem`: an empty Azura's Star (an amulet
 * with the special artifact effect of Azura's Star) first, then the
 * first empty soul gem (miscellaneous item "Soul trap", template 274).
 *
 * Returns: %TRUE when a gem took the soul
 */
gboolean
lf_effects_fill_soul_trap(
	LfEntity *owner,
	gint      mobile_id,
	gboolean  azuras_star_only
);

G_END_DECLS

#endif /* LF_EFFECT_QUERIES_H */
