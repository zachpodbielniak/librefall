/*
 * lf-weapon-view.h - the first-person weapon (WEAPONxx.CIF)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0); implemented by U3.5 (combat).  Ports the drawing
 * half of Daggerfall Unity's FPSWeapon and WeaponBasics (MIT): CIF
 * choice per weapon type, frame offsets, scaling to the view, metal
 * tints, handedness mirroring.  See docs/combat/weapon-view.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WEAPON_VIEW_H
#define LF_WEAPON_VIEW_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "assets/lf-assets.h"

G_BEGIN_DECLS

#define LF_TYPE_WEAPON_VIEW (lf_weapon_view_get_type())

G_DECLARE_FINAL_TYPE(LfWeaponView, lf_weapon_view, LF, WEAPON_VIEW, GObject)

/**
 * LfWeaponView:
 *
 * Presentation side of the player's weapon: draws the frame
 * #LfMelee is in from the WEAPONxx.CIF of its #LfWeaponType, at the CIF
 * frame's offsets scaled from the 320x200 classic view to the window,
 * mirrored for the left hand (`controls.handedness`), tinted by the
 * weapon's material, bobbing with `controls.head-bobbing`.  Hidden while
 * the weapon is sheathed, in third person and in the free camera.
 * #LfGame draws it in the UI pass, under the HUD.
 */

/**
 * lf_weapon_view_get_cif_name:
 * @weapon_type: a weapon set
 *
 * DFU `WeaponBasics.GetWeaponFilename`.
 *
 * Returns: (transfer none) (nullable): "WEAPON04.CIF" (long blade),
 *   "WEAPO104.CIF" (its magic variant), "WEAPON10.CIF" (hand-to-hand),
 *   ..., %NULL for %LF_WEAPON_TYPE_NONE
 */
const gchar *
lf_weapon_view_get_cif_name(LfWeaponType weapon_type);

/**
 * lf_weapon_view_new:
 * @config: the configuration (`controls.*`)
 * @assets: the asset store (CIF files, palette)
 *
 * Returns: (transfer full): a weapon view showing nothing
 */
LfWeaponView *
lf_weapon_view_new(
	LfConfig *config,
	LfAssets *assets
);

/**
 * lf_weapon_view_update:
 * @self: an #LfWeaponView
 * @melee: the melee state to show
 * @delta: seconds (bobbing)
 * @moving: the player walks (bobbing)
 */
void
lf_weapon_view_update(
	LfWeaponView *self,
	LfMelee      *melee,
	gfloat        delta,
	gboolean      moving
);

/**
 * lf_weapon_view_set_bottom_offset:
 * @self: an #LfWeaponView
 * @pixels: screen pixels to raise the weapon by (>= 0), 0 for none
 *
 * Raises the weapon above a large HUD (Daggerfall Unity FPSWeapon's
 * weaponOffsetHeight): always above a docked one, above an undocked one
 * with `ui.large-hud-undocked-offset-weapon`.  The weapon keeps its
 * size.
 */
void
lf_weapon_view_set_bottom_offset(
	LfWeaponView *self,
	gfloat        pixels
);

/**
 * lf_weapon_view_set_visible:
 * @self: an #LfWeaponView
 * @visible: %FALSE in third person, free camera, menus
 */
void
lf_weapon_view_set_visible(
	LfWeaponView *self,
	gboolean      visible
);

/**
 * lf_weapon_view_draw:
 * @self: an #LfWeaponView
 * @width: window width in pixels
 * @height: window height in pixels
 *
 * Draws the weapon (2D, after the 3D pass).  Missing CIF files are
 * skipped with one debug message.
 */
void
lf_weapon_view_draw(
	LfWeaponView *self,
	gint          width,
	gint          height
);

/**
 * lf_weapon_view_release_gpu:
 * @self: an #LfWeaponView
 */
void
lf_weapon_view_release_gpu(LfWeaponView *self);

/* --- M11 (U11.5): readied hands, both hands --- */

/**
 * lf_weapon_view_set_readied:
 * @self: an #LfWeaponView
 * @readied: the casting hands are held up (combat.readied-hands)
 *
 * The weapon is lowered (not drawn) while @readied.
 */
void
lf_weapon_view_set_readied(
	LfWeaponView *self,
	gboolean      readied
);

/**
 * lf_weapon_view_is_off_hand_shown:
 * @self: an #LfWeaponView
 *
 * Returns: %TRUE when the last update found an off-hand weapon to draw
 *   (combat.both-hands, lf_melee_get_off_hand())
 */
gboolean
lf_weapon_view_is_off_hand_shown(LfWeaponView *self);

/**
 * lf_weapon_view_get_glow:
 * @self: an #LfWeaponView
 * @rgb: (out caller-allocates) (array fixed-size=3) (optional): the glow
 *   colour (black without a glow)
 *
 * M14 (U14.5, `video.weapon-glow`): the glow of the weapon of the last
 * lf_weapon_view_update(): an enchanted weapon glows in the colour of its
 * enchantment's school (lf_weapon_glow_get_school()), pulsing
 * (lf_weapon_glow_pulse()), drawn additively around the frame.
 *
 * Returns: the school it glows in, %LF_SKILL_NONE for no glow (the
 *   option off, no weapon, no enchantment that names a school)
 */
LfSkill
lf_weapon_view_get_glow(
	LfWeaponView *self,
	gfloat       *rgb
);

G_END_DECLS

#endif /* LF_WEAPON_VIEW_H */
