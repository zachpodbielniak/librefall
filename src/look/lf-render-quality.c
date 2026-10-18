/*
 * lf-render-quality.c - M14 lighting options: shadows, volumetric air,
 *                       clustered lights, interior lighting rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.1.  Pure tables; LfLighting applies them.  The numbers
 * are our own, tuned on the window shots of tests/window/m14-lighting.lua
 * (docs/world/shadows.org).
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfShadowQuality, lf_shadow_quality,
	G_DEFINE_ENUM_VALUE(LF_SHADOW_QUALITY_OFF, "off"),
	G_DEFINE_ENUM_VALUE(LF_SHADOW_QUALITY_LOW, "low"),
	G_DEFINE_ENUM_VALUE(LF_SHADOW_QUALITY_MEDIUM, "medium"),
	G_DEFINE_ENUM_VALUE(LF_SHADOW_QUALITY_HIGH, "high"),
	G_DEFINE_ENUM_VALUE(LF_SHADOW_QUALITY_ULTRA, "ultra"))

G_DEFINE_ENUM_TYPE(LfInteriorLighting, lf_interior_lighting,
	G_DEFINE_ENUM_VALUE(LF_INTERIOR_LIGHTING_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_INTERIOR_LIGHTING_DAYLIGHT, "daylight"))

/* point light shadows reach this far from the eye */
#define POINT_SHADOW_REACH (40.0f)

gboolean
lf_shadow_settings_for_quality(
	LfShadowQuality   quality,
	gdouble           distance,
	LfShadowSettings *out
){
	gfloat d;

	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	d = (gfloat)CLAMP(isfinite(distance) ? distance : 80.0, 10.0, 1000.0);
	out->point_distance = POINT_SHADOW_REACH;
	out->point_resolution = 256;
	out->filter = 1;
	switch (quality) {
	case LF_SHADOW_QUALITY_LOW:
		out->sun_resolution = 1024;
		out->cascades = 1;
		out->distance = MAX(d * 0.5f, 10.0f);
		break;
	case LF_SHADOW_QUALITY_MEDIUM:
		out->sun_resolution = 2048;
		out->cascades = 2;
		out->distance = d;
		out->point_lights = 1;
		break;
	case LF_SHADOW_QUALITY_HIGH:
		out->sun_resolution = 2048;
		out->cascades = 3;
		out->distance = d;
		out->point_resolution = 512;
		out->point_lights = 2;
		break;
	case LF_SHADOW_QUALITY_ULTRA:
		out->sun_resolution = 2048;
		out->cascades = 4;
		out->distance = d * 1.5f;
		out->point_resolution = 512;
		out->point_lights = 4;
		out->filter = 2;
		break;
	case LF_SHADOW_QUALITY_OFF:
	default:
		memset(out, 0, sizeof(*out));
		return FALSE;
	}
	return TRUE;
}

/* smoothstep of @x from @a to @b */
static gfloat
smooth(
	gfloat a,
	gfloat b,
	gfloat x
){
	gfloat t;

	t = CLAMP((x - a) / (b - a), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

gboolean
lf_air_settings_for(
	LfSpace        space,
	gfloat         sun_height,
	gdouble        density_scale,
	LfAirSettings *out
){
	gfloat scale;

	g_return_val_if_fail(out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	scale = (gfloat)CLAMP(isfinite(density_scale) ? density_scale : 0.0, 0.0, 4.0);
	if (scale <= 0.0f)
		return FALSE;
	out->tint[0] = out->tint[1] = out->tint[2] = 1.0f;

	switch (space) {
	case LF_SPACE_DUNGEON:
		/* dust and smoke: the torch and the braziers glow in it */
		out->density = 0.03f;
		out->anisotropy = 0.35f;
		out->intensity = 1.6f;
		out->steps = 8;
		out->distance = 40.0f;
		out->tint[1] = 0.94f;
		out->tint[2] = 0.84f;
		break;
	case LF_SPACE_INTERIOR:
		out->density = 0.018f;
		out->anisotropy = 0.4f;
		out->intensity = 1.3f;
		out->steps = 8;
		out->distance = 30.0f;
		out->tint[2] = 0.9f;
		break;
	case LF_SPACE_EXTERIOR: {
		gfloat low;

		/* none at night; a thin haze by day that thickens and warms
		 * while the sun is low (dawn and dusk shafts) */
		if (!isfinite(sun_height) || sun_height < -0.05f)
			return FALSE;
		low = 1.0f - smooth(0.05f, 0.4f, sun_height);
		out->density = 0.0012f + 0.0048f * low;
		out->anisotropy = 0.8f;
		out->intensity = 1.0f + 1.5f * low;
		/* high sun: a thin haze lit everywhere, in closed form (no march,
		 * no shadow lookups: the shafts of a thin haze do not show, and the
		 * march cost 4 ms of the city's frame); the low sun's thicker haze
		 * marches the sun's shadow cascades for its shafts */
		out->steps = low > 0.0f ? 12 : 0;
		out->distance = 160.0f;
		out->tint[1] = 1.0f - 0.12f * low;
		out->tint[2] = 1.0f - 0.3f * low;
		break;
	}
	case LF_SPACE_NONE:
	default:
		return FALSE;
	}
	out->density *= scale;
	return TRUE;
}

/* the daylit interior ambient the rules move toward by day */
static const gfloat daylit_ambient[3] = { 0.42f, 0.42f, 0.40f };
/* the colour of daylight through glass (before the day's strength) */
static const gfloat window_light[3] = { 1.0f, 0.96f, 0.86f };

void
lf_interior_lighting_rules(
	LfInteriorLighting  mode,
	const gfloat       *classic_ambient,
	gfloat              daylight,
	gfloat              sunlight,
	LfInteriorLight    *out
){
	gfloat day;
	guint k;

	g_return_if_fail(classic_ambient != NULL);
	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	if (mode != LF_INTERIOR_LIGHTING_DAYLIGHT) {
		memcpy(out->ambient, classic_ambient, sizeof(out->ambient));
		out->candle_scale = 1.0f;
		return;
	}

	day = CLAMP(isfinite(daylight) ? daylight : 0.0f, 0.0f, 1.0f) *
	      CLAMP(isfinite(sunlight) ? sunlight : 1.0f, 0.0f, 1.0f);
	for (k = 0; k < 3; k++) {
		gfloat night = classic_ambient[k] * 0.8f;

		out->ambient[k] = night + (MAX(daylit_ambient[k], night) - night) * day;
		out->window_rgb[k] = window_light[k] * 1.25f * day;
	}
	out->candle_scale = 1.0f - 0.55f * day;
	out->window_radius = 7.0f;
	out->windows = day > 0.01f;
}
