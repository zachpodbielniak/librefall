/*
 * lf-accessibility.h - accessibility and retro presentation: reduced
 * motion, the flash intensity, colour-blind filters, high contrast, the
 * palettized and dithered view and the 4:3 aspect
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.8.  Everything here is a pure function of #LfConfig (the
 * a11y.* and video.palettize / video.dither / video.aspect-correct
 * options), so the game, the HUD, the weather and any later effect ask
 * the same questions and get the same answers.  Every option defaults
 * off: a plain run is the base game.  See docs/look/accessibility.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ACCESSIBILITY_H
#define LF_ACCESSIBILITY_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"
#include "formats/lf-palette.h"

G_BEGIN_DECLS

/**
 * LfColourBlind:
 * @LF_COLOUR_BLIND_OFF: no filter
 * @LF_COLOUR_BLIND_PROTANOPIA: red-blind (no long-wave cones)
 * @LF_COLOUR_BLIND_DEUTERANOPIA: green-blind (no medium-wave cones), the
 *   most common
 * @LF_COLOUR_BLIND_TRITANOPIA: blue-blind (no short-wave cones)
 *
 * The colour vision deficiencies of a11y.colour-blind; the nicks are the
 * option's values.
 */
typedef enum {
	LF_COLOUR_BLIND_OFF,
	LF_COLOUR_BLIND_PROTANOPIA,
	LF_COLOUR_BLIND_DEUTERANOPIA,
	LF_COLOUR_BLIND_TRITANOPIA
} LfColourBlind;

GType lf_colour_blind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COLOUR_BLIND (lf_colour_blind_get_type())

/**
 * LfColourBlindMode:
 * @LF_COLOUR_BLIND_MODE_CORRECT: daltonize: shift what the viewer cannot
 *   tell apart into colours they can (for players)
 * @LF_COLOUR_BLIND_MODE_SIMULATE: show what such a viewer sees (for
 *   checking art and UI colours)
 *
 * a11y.colour-blind-mode's values.
 */
typedef enum {
	LF_COLOUR_BLIND_MODE_CORRECT,
	LF_COLOUR_BLIND_MODE_SIMULATE
} LfColourBlindMode;

GType lf_colour_blind_mode_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COLOUR_BLIND_MODE (lf_colour_blind_mode_get_type())

/**
 * LfMotionEffect:
 * @LF_MOTION_EFFECT_HEAD_BOB: the first-person eye's walking bob and nod
 * @LF_MOTION_EFFECT_CAMERA_SHAKE: the hit recoil's sway of the view
 * @LF_MOTION_EFFECT_WEAPON_SWAY: the held weapon's and the held map's
 *   bob and sway
 *
 * The camera and view motions a11y.reduced-motion limits.
 */
typedef enum {
	LF_MOTION_EFFECT_HEAD_BOB,
	LF_MOTION_EFFECT_CAMERA_SHAKE,
	LF_MOTION_EFFECT_WEAPON_SWAY
} LfMotionEffect;

GType lf_motion_effect_get_type(void) G_GNUC_CONST;
#define LF_TYPE_MOTION_EFFECT (lf_motion_effect_get_type())

/**
 * LF_A11Y_REDUCED_FLASH:
 * The most a screen flash may show under a11y.reduced-motion (a share
 * of its classic strength).
 */
#define LF_A11Y_REDUCED_FLASH (0.25)

/**
 * LF_A11Y_REDUCED_SHAKE:
 * The camera shake's share under a11y.reduced-motion: the recoil is
 * capped at controls.camera-recoil's "low" (a quarter of "very-high").
 */
#define LF_A11Y_REDUCED_SHAKE (0.25)

/**
 * LF_A11Y_VIEW_ASPECT:
 * The 3D view's shape under video.aspect-correct: 4:3.
 */
#define LF_A11Y_VIEW_ASPECT (4.0f / 3.0f)

/**
 * LF_A11Y_CROSSHAIR_SIZE:
 * The crosshair's side in canvas units under a11y.high-contrast (the
 * classic one is 9).
 */
#define LF_A11Y_CROSSHAIR_SIZE (15.0f)

/**
 * LF_A11Y_CURSOR_SIZE:
 * The high-contrast pointer's height in screen pixels at a 1080-row
 * window (scaled with the window's height, at least this much at 720).
 */
#define LF_A11Y_CURSOR_SIZE (40)

/**
 * lf_a11y_get_flash_intensity:
 * @config: an #LfConfig
 *
 * The global flash intensity every full-screen flash consults (the
 * damage flash, lightning, any later flash): a11y.flash-intensity, at
 * most %LF_A11Y_REDUCED_FLASH under a11y.reduced-motion.
 *
 * Returns: 0 (no flashes) .. 1 (classic)
 */
gdouble
lf_a11y_get_flash_intensity(LfConfig *config);

/**
 * lf_a11y_scale_flash:
 * @config: an #LfConfig
 * @alpha: a flash's opacity or strength, 0 .. 1
 *
 * Returns: @alpha times lf_a11y_get_flash_intensity(), clamped to 0 .. 1
 */
gfloat
lf_a11y_scale_flash(
	LfConfig *config,
	gfloat    alpha
);

/**
 * lf_a11y_get_motion_scale:
 * @config: an #LfConfig
 * @effect: a motion
 *
 * How much of @effect to show: 1 normally; under a11y.reduced-motion 0
 * for the head bob and the weapon sway, %LF_A11Y_REDUCED_SHAKE for the
 * camera shake.  The motions' own options (controls.head-bobbing,
 * controls.camera-recoil) still apply on top.
 *
 * Returns: 0 .. 1
 */
gdouble
lf_a11y_get_motion_scale(
	LfConfig       *config,
	LfMotionEffect  effect
);

/**
 * lf_a11y_get_camera_recoil:
 * @config: an #LfConfig
 *
 * Returns: controls.camera-recoil, capped at %LF_CAMERA_RECOIL_LOW under
 *   a11y.reduced-motion
 */
LfCameraRecoil
lf_a11y_get_camera_recoil(LfConfig *config);

/**
 * lf_a11y_get_high_contrast:
 * @config: an #LfConfig
 *
 * Returns: a11y.high-contrast
 */
gboolean
lf_a11y_get_high_contrast(LfConfig *config);

/**
 * lf_a11y_high_contrast_text:
 * @in: (array fixed-size=4): a text colour, RGBA 0 .. 1
 * @out: (out caller-allocates) (array fixed-size=4): the high-contrast
 *   colour (may be @in)
 *
 * Text under the high-contrast theme: the hue kept, the brightest
 * channel raised to 1 (so a red warning stays red, a grey becomes
 * white); a near-black colour becomes white.  The alpha is kept.  The
 * skin draws a black outline around it.
 */
void
lf_a11y_high_contrast_text(
	const gfloat *in,
	gfloat       *out
);

/**
 * lf_a11y_high_contrast_fill:
 * @in: (array fixed-size=4): a fill colour, RGBA 0 .. 1
 * @out: (out caller-allocates) (array fixed-size=4): the high-contrast
 *   colour (may be @in)
 *
 * Fills under the high-contrast theme: a dark translucent fill (a
 * window's or a plaque's background: alpha below 1, no channel above
 * 0.4) becomes a near-black at least 90 % opaque, so text over it always
 * reads; any other fill (a status bar, a marker, a flash) keeps its hue
 * and alpha at full brightness, as text does.  A fully transparent fill
 * stays transparent.
 */
void
lf_a11y_high_contrast_fill(
	const gfloat *in,
	gfloat       *out
);

/**
 * lf_a11y_get_colour_blind_textures:
 * @config: an #LfConfig
 *
 * Returns: whether a11y.colour-blind-textures is on: the UI's textures
 *   (the classic art, icons) are recoloured by the colour-blind filter
 *   too, not only its text and fills
 */
gboolean
lf_a11y_get_colour_blind_textures(LfConfig *config);

/**
 * lf_a11y_filter_image: (skip)
 * @filter: a configured filter
 * @image: a graylib image (RGBA8 pixels)
 *
 * Recolours every pixel of @image in place through the filter's CPU
 * reference (alpha untouched): what a UI texture goes through under
 * a11y.colour-blind-textures.
 */
void
lf_a11y_filter_image(
	LrgColorblindFilter *filter,
	GrlImage            *image
);

/**
 * lf_a11y_configure_colour_blind: (skip)
 * @config: an #LfConfig
 * @filter: libregnum's filter to set
 *
 * Maps a11y.colour-blind and a11y.colour-blind-mode onto @filter (full
 * strength).
 *
 * Returns: %TRUE when the filter changes colours (not the identity)
 */
gboolean
lf_a11y_configure_colour_blind(
	LfConfig            *config,
	LrgColorblindFilter *filter
);

/**
 * lf_a11y_configure_palettize: (skip)
 * @config: an #LfConfig
 * @palette: (nullable): the palette to quantize to (Daggerfall's
 *   ART_PAL.COL), or %NULL to keep the effect's current one
 * @effect: libregnum's palettize effect to set
 *
 * Maps video.palettize and video.dither onto @effect: the palette (only
 * when @palette is given; rebuilding the lookup table is not free) and
 * the ordered dither at %LF_A11Y_DITHER_STRENGTH.
 *
 * Returns: %TRUE when video.palettize is on and @effect has a palette
 */
gboolean
lf_a11y_configure_palettize(
	LfConfig     *config,
	LfPalette    *palette,
	LrgPalettize *effect
);

/**
 * LF_A11Y_DITHER_STRENGTH:
 * The ordered dither's spread under video.dither (about one step of
 * Daggerfall's colour ramps).
 */
#define LF_A11Y_DITHER_STRENGTH (0.09f)

/**
 * LfViewFrame:
 * @target_width: the 3D pass's render texture width
 * @target_height: its height
 * @point: whether it is scaled up point sampled (retro pixels)
 * @x: where it is drawn in the window: left
 * @y: top
 * @width: width
 * @height: height
 * @camera_aspect: the projection's aspect the camera must use, 0 for the
 *   target's own (lrg_camera3d_set_aspect())
 *
 * Where and how big the 3D view is drawn (lf_a11y_get_view_frame()).
 */
typedef struct {
	gint     target_width;
	gint     target_height;
	gboolean point;
	gfloat   x;
	gfloat   y;
	gfloat   width;
	gfloat   height;
	gfloat   camera_aspect;
} LfViewFrame;

/**
 * lf_a11y_get_view_frame:
 * @aspect_correct: video.aspect-correct
 * @retro_mode: video.retro-mode
 * @render_scale: video.render-scale
 * @width: the window's width
 * @height: the window's height
 * @out: (out caller-allocates): the frame
 *
 * The 3D view's target and place.  Without @aspect_correct it is
 * lf_render_target_size()'s target over the whole window.  With it the
 * view is the largest centred 4:3 rectangle of the window (bars on the
 * other sides); in retro mode its target is Daggerfall's own grid, 320 x
 * 200 (or 640 x 400), stretched to that 4:3 rectangle so each pixel is
 * 1.2 times as tall as wide, with the camera told the 4:3 aspect so the
 * picture is not distorted; otherwise the target is the rectangle's size
 * times the render scale.
 *
 * Returns: %TRUE when the 3D pass draws into a target (FALSE: straight to
 *   the window, @out covering it)
 */
gboolean
lf_a11y_get_view_frame(
	gboolean     aspect_correct,
	LfRetroMode  retro_mode,
	gdouble      render_scale,
	gint         width,
	gint         height,
	LfViewFrame *out
);

/**
 * lf_a11y_view_needs_target:
 * @config: an #LfConfig
 *
 * Returns: %TRUE when an option of this unit post-processes the 3D view
 *   (a colour-blind filter, the palette, the 4:3 aspect), so the view
 *   must be drawn into a render texture even without retro mode or a
 *   colour grade
 */
gboolean
lf_a11y_view_needs_target(LfConfig *config);

G_END_DECLS

#endif /* LF_ACCESSIBILITY_H */
