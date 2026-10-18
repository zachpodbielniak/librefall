/*
 * lf-colour-grade.c - colour and brightness: presets, the grade of the 3D
 * view and the ambient floor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.8 (docs/look/colour.org).  The presets are librefall's own
 * values; the arithmetic of the grade is libregnum's #LrgColorGrade (the
 * same steps in its shader and its CPU reference), so what the tests
 * check here is what the screen shows.
 */

#include "librefall.h"

#include <math.h>

G_DEFINE_ENUM_TYPE(LfColourPreset, lf_colour_preset,
	G_DEFINE_ENUM_VALUE(LF_COLOUR_PRESET_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_PRESET_BRIGHT, "bright"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_PRESET_SOFT, "soft"),
	G_DEFINE_ENUM_VALUE(LF_COLOUR_PRESET_VIVID, "vivid"))

G_DEFINE_BOXED_TYPE(LfColourGrade, lf_colour_grade, lf_colour_grade_ref, lf_colour_grade_unref)

/* one preset's values, in the order of LfColourGrade's public fields */
typedef struct {
	const gchar *label;
	gdouble      exposure;
	gdouble      saturation;
	gdouble      warmth;
	gdouble      gamma;
	gdouble      contrast;
	gdouble      dungeon_floor;
	gdouble      night_floor;
} Preset;

/*
 * classic is the identity (and no floor): a plain run is the base game.
 * bright lifts the midtones and gives dungeons and nights enough light
 * to walk without a torch; soft calms contrast and colour and warms the
 * picture; vivid strengthens colour and contrast without a floor worth
 * the name.
 */
static const Preset presets[LF_COLOUR_PRESET_COUNT] = {
	{ "Classic", 0.0,  1.0,  0.0,  1.0,  1.0,  0.0,  0.0 },
	{ "Bright",  0.35, 1.05, 0.05, 1.3,  1.0,  0.38, 0.30 },
	{ "Soft",    0.15, 0.8,  0.15, 1.15, 0.88, 0.2,  0.15 },
	{ "Vivid",   0.1,  1.35, 0.0,  1.05, 1.12, 0.08, 0.05 }
};

static LfColourGrade *
grade_new(void)
{
	LfColourGrade *self;

	self = g_new0(LfColourGrade, 1);
	self->ref_count = 1;
	/* M13: neutral gain (lift is already 0) */
	self->gain[0] = self->gain[1] = self->gain[2] = 1.0;
	return self;
}

LfColourGrade *
lf_colour_grade_new_for_preset(LfColourPreset preset)
{
	LfColourGrade *self;
	const Preset *p;

	if ((gint)preset < 0 || (gint)preset >= LF_COLOUR_PRESET_COUNT)
		preset = LF_COLOUR_PRESET_CLASSIC;
	p = &presets[preset];
	self = grade_new();
	self->preset = preset;
	self->exposure = p->exposure;
	self->saturation = p->saturation;
	self->warmth = p->warmth;
	self->gamma = p->gamma;
	self->contrast = p->contrast;
	self->dungeon_floor = p->dungeon_floor;
	self->night_floor = p->night_floor;
	return self;
}

LfColourGrade *
lf_colour_grade_new_from_config(LfConfig *config)
{
	LfColourGrade *self;
	gint preset;
	gdouble exposure;
	gdouble saturation;
	gdouble warmth;
	gdouble gamma;
	gdouble contrast;
	gdouble dungeon_floor;
	gdouble night_floor;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	g_object_get(config,
	             "colour-preset", &preset,
	             "colour-exposure", &exposure,
	             "colour-saturation", &saturation,
	             "colour-warmth", &warmth,
	             "colour-gamma", &gamma,
	             "colour-contrast", &contrast,
	             "colour-dungeon-ambient-floor", &dungeon_floor,
	             "colour-night-ambient-floor", &night_floor,
	             NULL);
	self = lf_colour_grade_new_for_preset((LfColourPreset)preset);
	/* the options adjust the preset: neutral options keep it as it is */
	self->exposure += exposure;
	self->saturation *= saturation;
	self->warmth = CLAMP(self->warmth + warmth, -1.0, 1.0);
	self->gamma *= gamma;
	self->contrast *= contrast;
	self->dungeon_floor = MAX(self->dungeon_floor, dungeon_floor);
	self->night_floor = MAX(self->night_floor, night_floor);
	return self;
}

LfColourGrade *
lf_colour_grade_ref(LfColourGrade *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_colour_grade_unref(LfColourGrade *self)
{
	g_return_if_fail(self != NULL);
	if (g_atomic_int_dec_and_test(&self->ref_count))
		g_free(self);
}

gboolean
lf_colour_grade_is_identity(const LfColourGrade *self)
{
	g_return_val_if_fail(self != NULL, TRUE);
	return self->exposure == 0.0 && self->saturation == 1.0 && self->warmth == 0.0 &&
	       self->gamma == 1.0 && self->contrast == 1.0 &&
	       self->lift[0] == 0.0 && self->lift[1] == 0.0 && self->lift[2] == 0.0 &&
	       self->gain[0] == 1.0 && self->gain[1] == 1.0 && self->gain[2] == 1.0;
}

gboolean
lf_colour_grade_has_floor(const LfColourGrade *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->dungeon_floor > 0.0 || self->night_floor > 0.0;
}

void
lf_colour_grade_configure(
	const LfColourGrade *self,
	LrgColorGrade       *effect
){
	gfloat gamma;

	g_return_if_fail(self != NULL);
	g_return_if_fail(LRG_IS_COLOR_GRADE(effect));

	gamma = (gfloat)self->gamma;
	lrg_color_grade_set_exposure(effect, (gfloat)self->exposure);
	lrg_color_grade_set_saturation(effect, (gfloat)self->saturation);
	lrg_color_grade_set_contrast(effect, (gfloat)self->contrast);
	lrg_color_grade_set_temperature(effect, (gfloat)self->warmth);
	lrg_color_grade_set_gamma(effect, gamma, gamma, gamma);
	lrg_color_grade_set_tint(effect, 0.0f);
	lrg_color_grade_set_lift(effect, (gfloat)self->lift[0], (gfloat)self->lift[1], (gfloat)self->lift[2]);
	lrg_color_grade_set_gain(effect, (gfloat)self->gain[0], (gfloat)self->gain[1], (gfloat)self->gain[2]);
	lrg_post_effect_set_intensity(LRG_POST_EFFECT(effect), 1.0f);
}

void
lf_colour_grade_apply_rgb(
	const LfColourGrade *self,
	const gfloat        *in,
	gfloat              *out
){
	g_autoptr(LrgColorGrade) effect = NULL;

	g_return_if_fail(self != NULL);
	g_return_if_fail(in != NULL && out != NULL);

	effect = lrg_color_grade_new();
	lf_colour_grade_configure(self, effect);
	lrg_color_grade_apply_rgb(effect, in, out);
}

gboolean
lf_colour_grade_apply_floor(
	const LfColourGrade *self,
	LfSpace              space,
	gboolean             night,
	gfloat              *ambient
){
	gfloat floor_value;
	gboolean changed;
	guint k;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(ambient != NULL, FALSE);

	/* dungeons always; outside only by night; interiors keep their own */
	if (space == LF_SPACE_DUNGEON)
		floor_value = (gfloat)self->dungeon_floor;
	else if (space == LF_SPACE_EXTERIOR && night)
		floor_value = (gfloat)self->night_floor;
	else
		return FALSE;
	changed = FALSE;
	for (k = 0; k < 3; k++) {
		if (ambient[k] < floor_value) {
			ambient[k] = floor_value;
			changed = TRUE;
		}
	}
	return changed;
}

const gchar *
lf_colour_preset_get_label(LfColourPreset preset)
{
	if ((gint)preset < 0 || (gint)preset >= LF_COLOUR_PRESET_COUNT)
		return "?";
	return presets[preset].label;
}
