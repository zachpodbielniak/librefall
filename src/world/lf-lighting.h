/*
 * lf-lighting.h - ambient, sun, torch and point lights of the active space
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.6 (m4-lighting), following
 * Daggerfall Unity's DaggerfallSky/SunlightManager, PlayerAmbientLight,
 * EnablePlayerTorch and DaggerfallLight (MIT): dungeon ambient and
 * point lights from light flats and LIGHT markers, the player's torch,
 * exterior day/night light from #LfWorldTime, lit interiors.  The
 * computation is GPU-free (owned and stepped by the session); drawing
 * goes through libregnum's LrgLightSet between lf_lighting_begin_draw()
 * and lf_lighting_end_draw().  See docs/design/m4-contract.org and
 * docs/world/lighting.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_LIGHTING_H
#define LF_LIGHTING_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "world/lf-scene.h"

G_BEGIN_DECLS

/**
 * LF_LIGHTING_TORCH_RADIUS:
 *
 * Reach of the player's torch in metres at
 * `enhancements.player-torch-light-scale` 1.
 */
#define LF_LIGHTING_TORCH_RADIUS (8.0f)

#define LF_TYPE_LIGHTING (lf_lighting_get_type())
G_DECLARE_FINAL_TYPE(LfLighting, lf_lighting, LF, LIGHTING, GObject)

/**
 * lf_lighting_new:
 * @config: the configuration (`enhancements.dungeon-ambient-light-scale`,
 *   `enhancements.night-ambient-light-scale`,
 *   `enhancements.player-torch-light-scale`,
 *   `enhancements.player-torch-from-items`)
 *
 * The session's lighting (lf_session_get_lighting()).  Until the first
 * update it is full white ambient light, as M3 drew everything.
 *
 * Returns: (transfer full): a new #LfLighting
 */
LfLighting *
lf_lighting_new(LfConfig *config);

/**
 * lf_lighting_update:
 * @self: an #LfLighting
 * @session: the session
 * @dt: simulated seconds of this tick
 *
 * Follows the world: on a space change it takes the new scene's light
 * records (lf_scene_get_light()); every tick it sets the ambient colour
 * (dungeons: DFU's dungeon ambient x `dungeon-ambient-light-scale`;
 * exteriors: the daylight of #LfWorldTime, at night x
 * `night-ambient-light-scale`; interiors: DFU's interior day and night
 * ambient), the sun (exteriors by day) and the player's torch (on in
 * dungeons, interiors without lights and outside at night; with
 * `player-torch-from-items` only while a light source is equipped; its
 * reach x `player-torch-light-scale`, 0 switches it off).  (U4.6)
 */
void
lf_lighting_update(
	LfLighting *self,
	LfSession  *session,
	gdouble     dt
);

/**
 * lf_lighting_get_ambient:
 * @self: an #LfLighting
 * @rgb: (out caller-allocates) (array fixed-size=3): linear colour 0 .. 1
 */
void
lf_lighting_get_ambient(
	LfLighting *self,
	gfloat     *rgb
);

/**
 * lf_lighting_get_sun:
 * @self: an #LfLighting
 * @direction: (out caller-allocates) (array fixed-size=3): unit vector
 *   the light travels along (engine space, Y up)
 * @rgb: (out caller-allocates) (array fixed-size=3): linear colour
 *
 * Returns: %TRUE when a directional light (the sun) shines
 */
gboolean
lf_lighting_get_sun(
	LfLighting *self,
	gfloat     *direction,
	gfloat     *rgb
);

/**
 * lf_lighting_get_unlit_tint:
 * @self: an #LfLighting
 * @rgb: (out caller-allocates) (array fixed-size=3): linear colour 0 .. 1
 *
 * The tint for pack smoke that is not a light of its own.  It is the
 * ambient (already lerped with the daylight).  When fog is on, a quarter
 * of that tint is the fog colour, so smoke fades into the haze instead
 * of staying full bright at night.  The mix is librefall's; the packs
 * say the smoke is affected by nearby light and do not name a ratio.
 */
void
lf_lighting_get_unlit_tint(
	LfLighting *self,
	gfloat     *rgb
);

/**
 * lf_lighting_get_torch:
 * @self: an #LfLighting
 * @position: (out caller-allocates) (array fixed-size=3): engine position
 * @rgb: (out caller-allocates) (array fixed-size=3): linear colour
 * @radius: (out): reach in metres
 *
 * Returns: %TRUE when the player's torch is lit
 */
gboolean
lf_lighting_get_torch(
	LfLighting *self,
	gfloat     *position,
	gfloat     *rgb,
	gfloat     *radius
);

/**
 * lf_lighting_get_light_count:
 * @self: an #LfLighting
 *
 * Returns: point lights of the active space (scene records, without the
 *   torch)
 */
guint
lf_lighting_get_light_count(LfLighting *self);

/**
 * lf_lighting_get_light:
 * @self: an #LfLighting
 * @index: below lf_lighting_get_light_count()
 *
 * Returns: (transfer none) (nullable): the light, positions in current
 *   engine space (the floating origin applied)
 */
const LfSceneLight *
lf_lighting_get_light(
	LfLighting *self,
	guint       index
);

/**
 * lf_lighting_set_enabled:
 * @self: an #LfLighting
 * @enabled: %FALSE draws everything unlit, as M3 did (debugging)
 *
 * The lighting rules keep running either way; only drawing changes.
 * Setting the environment variable `LIBREFALL_NO_LIGHTING=1` starts
 * every lighting disabled; scripts use `lf.lighting.set_enabled()`.
 */
void
lf_lighting_set_enabled(
	LfLighting *self,
	gboolean    enabled
);

/**
 * lf_lighting_get_enabled:
 * @self: an #LfLighting
 *
 * Returns: whether the world draws lit
 */
gboolean
lf_lighting_get_enabled(LfLighting *self);

/**
 * lf_lighting_begin_draw:
 * @self: an #LfLighting
 * @eye: (array fixed-size=3): the camera position
 *
 * Presentation: selects the lights nearest @eye, uploads ambient, sun,
 * torch and point lights into the LrgLightSet shader and makes the
 * world's model batches, terrain and billboards draw with it until
 * lf_lighting_end_draw() (billboards are lit per quad on the CPU through
 * the bound light set).  Without a graphics context or GLSL 330, or
 * while disabled (lf_lighting_set_enabled()), it does nothing and
 * everything draws unlit, as in M3.  (U4.6)
 */
void
lf_lighting_begin_draw(
	LfLighting   *self,
	const gfloat *eye
);

/**
 * lf_lighting_end_draw:
 * @self: an #LfLighting
 *
 * Presentation: back to raylib's default shader (the UI, the weapon
 * view and the sky draw unlit).  (U4.6)
 */
void
lf_lighting_end_draw(LfLighting *self);

/**
 * lf_lighting_release_gpu:
 * @self: an #LfLighting
 *
 * Presentation: drops the shader while the window's context exists.
 * (U4.6)
 */
void
lf_lighting_release_gpu(LfLighting *self);

/* --- M12 (U12.5): delves --- */

/**
 * lf_lighting_set_dungeon_scale:
 * @self: an #LfLighting
 * @scale: a factor on the plain dungeon ambient, 0 .. 4 (1: as it is)
 *
 * Darkens (or brightens) dungeons on top of
 * `enhancements.dungeon-ambient-light-scale`; a delve's darkness affix
 * sets it for the run.  Castle and special zones keep their light.
 */
void
lf_lighting_set_dungeon_scale(
	LfLighting *self,
	gfloat      scale
);

/**
 * lf_lighting_get_dungeon_scale:
 * @self: an #LfLighting
 *
 * Returns: the factor of lf_lighting_set_dungeon_scale()
 */
gfloat
lf_lighting_get_dungeon_scale(LfLighting *self);

/**
 * lf_lighting_prepare_shadows:
 * @self: an #LfLighting
 * @eye: (array fixed-size=3): the camera, engine space
 * @forward: (array fixed-size=3): the view direction
 * @up: (array fixed-size=3): the camera's up
 * @fovy: vertical field of view (degrees)
 * @aspect: the 3D view's width over height
 *
 * M14 (U14.1): with `video.shadows` on, hands this frame's lights to the
 * light set and plans the shadow passes (the sun's cascades in the
 * light's direction, the torch's, spells' and key lights' cubes);
 * `video.clustered-lights` and `video.volumetric-air` are applied here
 * as well.  Call it once per frame before the 3D pass, outside
 * BeginMode3D(); render each pass between lf_lighting_begin_shadow_pass()
 * and lf_lighting_end_shadow_pass().  Without a context, with lighting
 * off or with `video.shadows` off, nothing is planned.
 *
 * Returns: the number of shadow passes (0: none)
 */
guint
lf_lighting_prepare_shadows(
	LfLighting   *self,
	const gfloat *eye,
	const gfloat *forward,
	const gfloat *up,
	gfloat        fovy,
	gfloat        aspect
);

/**
 * lf_lighting_begin_shadow_pass:
 * @self: an #LfLighting
 * @pass: 0 .. the passes of lf_lighting_prepare_shadows() - 1
 *
 * Binds the pass; the world's static models and terrain drawn now (with
 * lf_lighting_get_draw_shader(), as always) render as shadow casters.
 *
 * Returns: %FALSE when the pass cannot be bound (stop then)
 */
gboolean
lf_lighting_begin_shadow_pass(
	LfLighting *self,
	guint       pass
);

/**
 * lf_lighting_shadow_pass_is_current:
 * @self: an #LfLighting
 * @pass: a pass of lf_lighting_prepare_shadows()
 *
 * Returns: %TRUE when the pass's shadow is still good from an earlier
 *   frame (its light and camera have not moved for a few frames): skip
 *   it
 */
gboolean
lf_lighting_shadow_pass_is_current(
	LfLighting *self,
	guint       pass
);

/**
 * lf_lighting_end_shadow_pass:
 * @self: an #LfLighting
 *
 * Ends the pass and restores the screen target.
 */
void
lf_lighting_end_shadow_pass(LfLighting *self);

/**
 * lf_lighting_set_torch_flicker:
 * @self: an #LfLighting
 * @factor: the torch's brightness factor (clamped to 0 .. 2; 1 steady)
 *
 * M14 (U14.5): the handheld torch (`video.handheld-torch`) makes the
 * player's light flicker with its flame; the factor scales the torch's
 * drawn intensity only (lf_lighting_get_torch() and the rules are
 * unchanged).
 */
void
lf_lighting_set_torch_flicker(
	LfLighting *self,
	gfloat      factor
);

/**
 * lf_lighting_get_torch_flicker:
 * @self: an #LfLighting
 *
 * Returns: the factor of lf_lighting_set_torch_flicker() (1 by default)
 */
gfloat
lf_lighting_get_torch_flicker(LfLighting *self);

G_END_DECLS

#endif /* LF_LIGHTING_H */
