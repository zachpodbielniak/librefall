/*
 * lf-fp-widgets.h - first-person shield, handheld torch, weapon condition
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  The first-person widgets around the weapon view:
 * the equipped shield in the off hand (`ui.shield-widget`), a carried
 * torch, lantern or candle in the free hand with a flickering flame and
 * light (`video.handheld-torch`), and the readied weapon's and the
 * shield's condition (`ui.weapon-widget`).  Their behaviour is
 * re-derived from descriptions of Daggerfall Online's shield and weapon
 * widget mods and DFU's handheld-torch mods (permission-only code that
 * is not ported); everything is drawn from vector shapes, no art.  See
 * docs/combat/first-person-widgets.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FP_WIDGETS_H
#define LF_FP_WIDGETS_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"

G_BEGIN_DECLS

/**
 * LF_FP_WIDGETS_TORCH_TEMPLATE:
 *
 * The torch's item template (DFU UselessItems2.Torch).
 */
#define LF_FP_WIDGETS_TORCH_TEMPLATE (247)

/**
 * LF_FP_WIDGETS_LANTERN_TEMPLATE:
 *
 * The lantern's item template.
 */
#define LF_FP_WIDGETS_LANTERN_TEMPLATE (248)

/**
 * LF_FP_WIDGETS_CANDLE_TEMPLATE:
 *
 * The candle's item template.
 */
#define LF_FP_WIDGETS_CANDLE_TEMPLATE (253)

/**
 * LF_FP_WIDGETS_GUARD_SPEED:
 *
 * How fast (per second) the shield moves into its guard while the
 * weapon swings, and back.
 */
#define LF_FP_WIDGETS_GUARD_SPEED (7.0f)

#define LF_TYPE_FP_WIDGETS (lf_fp_widgets_get_type())

G_DECLARE_FINAL_TYPE(LfFpWidgets, lf_fp_widgets, LF, FP_WIDGETS, GObject)

/**
 * LfFpWidgets:
 *
 * State and drawing of the first-person widgets.
 *
 * - Shield: the item in %LF_EQUIP_SLOT_LEFT_HAND when it is a shield;
 *   its outline by template (lf_fp_widgets_shield_shape_for_item()), its
 *   face coloured by material, drawn low on the off-hand side (the left
 *   for a right-hand weapon), bobbing while walking and pulled into a
 *   guard while the weapon swings.
 * - Torch: the first carried light source with condition left (the
 *   lighting's `light-items`: torch, lantern, candle) while the off hand
 *   is free (no shield, a one-handed weapon or bare hands, no bow); its
 *   flame flickers (lf_fp_widgets_flicker()) and #LfGame passes the same
 *   factor to the player's light (lf_lighting_set_torch_flicker()).
 * - Condition: the readied weapon's (and the shield's) condition as
 *   fractions, drawn as two small bars coloured green to red.
 */

/**
 * lf_fp_widgets_new:
 * @config: the configuration (`ui.shield-widget`, `ui.weapon-widget`,
 *   `video.handheld-torch`, `controls.head-bobbing`)
 *
 * Returns: (transfer full): widgets showing nothing
 */
LfFpWidgets *
lf_fp_widgets_new(LfConfig *config);

/**
 * lf_fp_widgets_shield_shape_for_item:
 * @item: (nullable): an item
 *
 * Returns: the outline of a shield (buckler, round, kite, tower by its
 *   armour template), %LF_FP_SHIELD_SHAPE_NONE for anything else
 */
LfFpShieldShape
lf_fp_widgets_shield_shape_for_item(LfItem *item);

/**
 * lf_fp_widgets_light_kind_for_item:
 * @item: (nullable): an item
 *
 * Returns: the handheld light an item is (a light source of the
 *   lighting table with condition left), %LF_FP_LIGHT_KIND_NONE else
 */
LfFpLightKind
lf_fp_widgets_light_kind_for_item(LfItem *item);

/**
 * lf_fp_widgets_material_color:
 * @material: an armour material (DFU ArmorMaterialTypes: 0 leather,
 *   0x100 chain, 0x200 .. 0x209 iron .. daedric plate)
 * @rgb: (out caller-allocates) (array fixed-size=3): the shield face's
 *   colour, 0 .. 1
 */
void
lf_fp_widgets_material_color(
	gint    material,
	gfloat *rgb
);

/**
 * lf_fp_widgets_flicker:
 * @time: seconds
 *
 * Returns: the flame's brightness factor at @time: deterministic, about
 *   0.8 .. 1.15, never constant for long
 */
gfloat
lf_fp_widgets_flicker(gdouble time);

/**
 * lf_fp_widgets_update_state:
 * @self: an #LfFpWidgets
 * @holder: (nullable): whose hands (the player), %NULL hides everything
 * @weapon: (nullable): the readied weapon, %NULL for bare hands
 * @left_hand: the weapon is in the left hand (the off hand is the right)
 * @swinging: the weapon swings (the shield guards)
 * @dt: seconds
 * @moving: the holder walks (bobbing)
 *
 * The state for the next draw.  The options gate what is shown.
 */
void
lf_fp_widgets_update_state(
	LfFpWidgets *self,
	LfEntity    *holder,
	LfItem      *weapon,
	gboolean     left_hand,
	gboolean     swinging,
	gfloat       dt,
	gboolean     moving
);

/**
 * lf_fp_widgets_update:
 * @self: an #LfFpWidgets
 * @session: the session (its player and melee)
 * @dt: seconds
 * @moving: the player walks
 *
 * lf_fp_widgets_update_state() for the session's player and melee
 * (nothing while the weapon is sheathed: the hands are down).  @session
 * keeps a reference to @self from then on (lf_fp_widgets_get_for_session()).
 */
void
lf_fp_widgets_update(
	LfFpWidgets *self,
	LfSession   *session,
	gfloat       dt,
	gboolean     moving
);

/**
 * lf_fp_widgets_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the widgets that last updated
 *   from @session
 */
LfFpWidgets *
lf_fp_widgets_get_for_session(LfSession *session);

/**
 * lf_fp_widgets_set_visible:
 * @self: an #LfFpWidgets
 * @visible: %FALSE in third person, free camera, menus, while climbing
 */
void
lf_fp_widgets_set_visible(
	LfFpWidgets *self,
	gboolean     visible
);

/**
 * lf_fp_widgets_get_shield_shape:
 * @self: an #LfFpWidgets
 *
 * Returns: the shield drawn, %LF_FP_SHIELD_SHAPE_NONE when none is (no
 *   shield, the option off)
 */
LfFpShieldShape
lf_fp_widgets_get_shield_shape(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_shield_color:
 * @self: an #LfFpWidgets
 * @rgb: (out caller-allocates) (array fixed-size=3): the face colour
 */
void
lf_fp_widgets_get_shield_color(
	LfFpWidgets *self,
	gfloat      *rgb
);

/**
 * lf_fp_widgets_get_guard:
 * @self: an #LfFpWidgets
 *
 * Returns: how far the shield is in its guard, 0 (resting) .. 1
 */
gfloat
lf_fp_widgets_get_guard(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_light_kind:
 * @self: an #LfFpWidgets
 *
 * Returns: the light held, %LF_FP_LIGHT_KIND_NONE when none is (none
 *   carried, the off hand busy, the option off)
 */
LfFpLightKind
lf_fp_widgets_get_light_kind(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_light_flicker:
 * @self: an #LfFpWidgets
 *
 * Returns: the factor for the player's light: the flame's
 *   lf_fp_widgets_flicker() while a light is held, else 1
 */
gfloat
lf_fp_widgets_get_light_flicker(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_off_hand_left:
 * @self: an #LfFpWidgets
 *
 * Returns: %TRUE when the shield or light is drawn on the left
 */
gboolean
lf_fp_widgets_get_off_hand_left(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_weapon_condition:
 * @self: an #LfFpWidgets
 *
 * Returns: the readied weapon's condition, 0 .. 1, or -1 when the
 *   widget shows none (bare hands, the option off)
 */
gfloat
lf_fp_widgets_get_weapon_condition(LfFpWidgets *self);

/**
 * lf_fp_widgets_get_shield_condition:
 * @self: an #LfFpWidgets
 *
 * Returns: the shield's condition, 0 .. 1, or -1 (no shield, the
 *   option off)
 */
gfloat
lf_fp_widgets_get_shield_condition(LfFpWidgets *self);

/**
 * lf_fp_widgets_condition_color:
 * @fraction: a condition, 0 .. 1
 * @rgb: (out caller-allocates) (array fixed-size=3): green at 1, yellow
 *   at 0.5, red at 0
 */
void
lf_fp_widgets_condition_color(
	gfloat  fraction,
	gfloat *rgb
);

/**
 * lf_fp_widgets_draw:
 * @self: an #LfFpWidgets
 * @width: window width in pixels
 * @height: window height in pixels
 * @bottom_offset: screen pixels to raise the hands by (a docked large
 *   HUD, as lf_weapon_view_set_bottom_offset())
 *
 * Draws the shield or the light, then the condition bars (2D, after the
 * 3D pass, with the weapon view).
 */
void
lf_fp_widgets_draw(
	LfFpWidgets *self,
	gint         width,
	gint         height,
	gfloat       bottom_offset
);

/**
 * lf_fp_widgets_measure_bars:
 * @self: an #LfFpWidgets
 * @scale: pixels per unit of the 320x200 design
 * @width: (out): the condition bars' width, pixels
 * @height: (out): their height
 *
 * Returns: %TRUE when a bar shows
 */
gboolean
lf_fp_widgets_measure_bars(
	LfFpWidgets *self,
	gfloat       scale,
	gfloat      *width,
	gfloat      *height
);

/**
 * lf_fp_widgets_place_bars:
 * @self: an #LfFpWidgets
 * @placed: %TRUE to use this place, %FALSE for the classic one beside
 *   the weapon
 * @x: the bars' left edge, pixels
 * @y: their top edge
 * @scale: pixels per design unit; 0 hides the bars (no room)
 *
 * The HUD layout's place for the condition bars ("condition").
 */
void
lf_fp_widgets_place_bars(
	LfFpWidgets *self,
	gboolean     placed,
	gfloat       x,
	gfloat       y,
	gfloat       scale
);

G_END_DECLS

#endif /* LF_FP_WIDGETS_H */
