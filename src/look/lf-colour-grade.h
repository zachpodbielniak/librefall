/*
 * lf-colour-grade.h - colour and brightness: presets, the grade of the 3D
 * view and the ambient floor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8.  A preset (colour.preset: classic, bright, soft, vivid)
 * gives exposure, saturation, warmth, gamma, contrast and an ambient
 * floor for dungeons and nights; the colour.* options adjust it.  The
 * 3D view is graded through libregnum's #LrgColorGrade; the floor raises
 * #LfLighting's ambient so a dungeon may need no torch.  "classic" with
 * the neutral options is the identity: the base game's look.  See
 * docs/look/colour.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_COLOUR_GRADE_H
#define LF_COLOUR_GRADE_H

#include <glib-object.h>
#include <libregnum.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "config/lf-config.h"

G_BEGIN_DECLS

/**
 * LfColourPreset:
 * @LF_COLOUR_PRESET_CLASSIC: the base game's colours and darkness (the
 *   identity grade, no floor)
 * @LF_COLOUR_PRESET_BRIGHT: brighter midtones and a floor of light in
 *   dungeons and at night (no torch needed)
 * @LF_COLOUR_PRESET_SOFT: calmer: lower contrast and saturation, warmer,
 *   a little brighter
 * @LF_COLOUR_PRESET_VIVID: stronger colours and contrast
 *
 * The colour presets of colour.preset; the nicks are the option's values.
 */
typedef enum {
	LF_COLOUR_PRESET_CLASSIC,
	LF_COLOUR_PRESET_BRIGHT,
	LF_COLOUR_PRESET_SOFT,
	LF_COLOUR_PRESET_VIVID
} LfColourPreset;

/**
 * LF_COLOUR_PRESET_COUNT:
 *
 * The number of #LfColourPreset values.
 */
#define LF_COLOUR_PRESET_COUNT (4)

GType lf_colour_preset_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COLOUR_PRESET (lf_colour_preset_get_type())

/**
 * LfColourGrade:
 * @preset: the preset the values started from
 * @exposure: stops (0 neutral; one stop doubles)
 * @saturation: 1 neutral, 0 grey
 * @warmth: -1 cool .. 1 warm, 0 neutral
 * @gamma: 1 neutral, above 1 brightens the midtones
 * @contrast: 1 neutral
 * @dungeon_floor: the least ambient light in dungeons, 0 .. 1 of white
 * @night_floor: the least ambient light outside at night
 * @lift: (array fixed-size=3): the shadows' colour shift per channel, 0
 *   neutral (M13 U13.4: a place's own look, lf_gates_apply_look())
 * @gain: (array fixed-size=3): the highlights' colour gain per channel,
 *   1 neutral (M13 U13.4)
 *
 * The effective look: a preset adjusted by the colour.* options
 * (lf_colour_grade_new_from_config()), and by the place the player is
 * in (an Oblivion plane).  Reference counted.
 */
typedef struct {
	/*< private >*/
	gint           ref_count;
	/*< public >*/
	LfColourPreset preset;
	gdouble        exposure;
	gdouble        saturation;
	gdouble        warmth;
	gdouble        gamma;
	gdouble        contrast;
	gdouble        dungeon_floor;
	gdouble        night_floor;
	gdouble        lift[3];
	gdouble        gain[3];
} LfColourGrade;

GType lf_colour_grade_get_type(void) G_GNUC_CONST;
#define LF_TYPE_COLOUR_GRADE (lf_colour_grade_get_type())

/**
 * lf_colour_grade_new_for_preset:
 * @preset: an #LfColourPreset
 *
 * The preset's own values, without options.
 *
 * Returns: (transfer full): a new grade
 */
LfColourGrade *
lf_colour_grade_new_for_preset(LfColourPreset preset);

/**
 * lf_colour_grade_new_from_config:
 * @config: an #LfConfig
 *
 * The look of @config: colour.preset's values, adjusted by the options:
 * colour.exposure is added (stops), colour.saturation, colour.gamma and
 * colour.contrast multiply, colour.warmth is added (clamped to -1 .. 1),
 * and the floors are the higher of the preset's and
 * colour.dungeon-ambient-floor / colour.night-ambient-floor.
 *
 * Returns: (transfer full): a new grade
 */
LfColourGrade *
lf_colour_grade_new_from_config(LfConfig *config);

/**
 * lf_colour_grade_ref:
 * @self: a grade
 *
 * Returns: (transfer full): @self
 */
LfColourGrade *
lf_colour_grade_ref(LfColourGrade *self);

/**
 * lf_colour_grade_unref:
 * @self: (transfer full): a grade
 */
void
lf_colour_grade_unref(LfColourGrade *self);

/**
 * lf_colour_grade_is_identity:
 * @self: a grade
 *
 * Whether the 3D view is drawn unchanged (the floors do not count; see
 * lf_colour_grade_has_floor()).
 *
 * Returns: %TRUE for neutral exposure, saturation, warmth, gamma,
 *   contrast, lift and gain
 */
gboolean
lf_colour_grade_is_identity(const LfColourGrade *self);

/**
 * lf_colour_grade_has_floor:
 * @self: a grade
 *
 * Returns: %TRUE when either ambient floor is above 0
 */
gboolean
lf_colour_grade_has_floor(const LfColourGrade *self);

/**
 * lf_colour_grade_configure: (skip)
 * @self: a grade
 * @effect: libregnum's colour grade effect to set
 *
 * Maps the look onto @effect: exposure, saturation, contrast, gamma (on
 * every channel), warmth as the temperature, lift and gain; the tint
 * stays neutral, the intensity 1.  The identity look gives an identity effect
 * (lrg_color_grade_is_identity()).
 */
void
lf_colour_grade_configure(
	const LfColourGrade *self,
	LrgColorGrade       *effect
);

/**
 * lf_colour_grade_apply_rgb:
 * @self: a grade
 * @in: (array fixed-size=3): a colour, 0 .. 1 per channel
 * @out: (out caller-allocates) (array fixed-size=3): the graded colour
 *
 * The colour the 3D view shows for @in (lrg_color_grade_apply_rgb() of
 * the configured effect).
 */
void
lf_colour_grade_apply_rgb(
	const LfColourGrade *self,
	const gfloat        *in,
	gfloat              *out
);

/**
 * lf_colour_grade_apply_floor:
 * @self: a grade
 * @space: where the player is
 * @night: whether it is night (only outside counts)
 * @ambient: (inout) (array fixed-size=3): an ambient light colour, raised
 *   per channel to the floor of @space (dungeons, and exteriors at
 *   night); other spaces are left alone
 *
 * Returns: %TRUE when @ambient changed
 */
gboolean
lf_colour_grade_apply_floor(
	const LfColourGrade *self,
	LfSpace              space,
	gboolean             night,
	gfloat              *ambient
);

/**
 * lf_colour_preset_get_label:
 * @preset: an #LfColourPreset
 *
 * Returns: (transfer none): the preset's name for the options page
 */
const gchar *
lf_colour_preset_get_label(LfColourPreset preset);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfColourGrade, lf_colour_grade_unref)

G_END_DECLS

#endif /* LF_COLOUR_GRADE_H */
