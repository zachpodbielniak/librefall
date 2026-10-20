/*
 * lf-look-luts.c - colour lookup tables over the M8 colour grade
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 unit U14.1.  The built-in tables are our own grades (exposure,
 * white balance, lift / gamma / gain, contrast, saturation) baked by
 * lrg_color_grade_bake_lut(); no table is taken from anywhere.  The
 * blend is a weighted sum of the tables (they share one size), the
 * player's table is composed after it by sampling it at the blend's
 * grid points.  See docs/look/luts.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* config data key of the tables (lf_look_luts_get_for_config()) */
#define CONFIG_KEY "lf-look-luts"

G_DEFINE_ENUM_TYPE(LfLookLut, lf_look_lut,
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_DAWN, "dawn"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_DAY, "day"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_DUSK, "dusk"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_NIGHT, "night"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_RAIN, "rain"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_SNOW, "snow"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_FOG, "fog"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_DUNGEON, "dungeon"),
	G_DEFINE_ENUM_VALUE(LF_LOOK_LUT_COUNT, "count"))

/* one built-in grade: the LrgColorGrade parameters it is baked from */
typedef struct {
	gfloat exposure;
	gfloat temperature;
	gfloat tint;
	gfloat contrast;
	gfloat saturation;
	gfloat lift[3];
	gfloat gamma[3];
	gfloat gain[3];
} Grade;

static const Grade builtin_grades[LF_LOOK_LUT_COUNT] = {
	/* dawn: warm, soft, a touch of rose in the shadows */
	{ 0.0f, 0.35f, -0.08f, 0.96f, 1.04f, { 0.015f, 0.0f, 0.01f }, { 1.04f, 1.02f, 1.0f },
	  { 1.03f, 0.99f, 0.95f } },
	/* day: nearly neutral, a little crisper */
	{ 0.0f, 0.04f, 0.0f, 1.04f, 1.06f, { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f },
	  { 1.0f, 1.0f, 1.0f } },
	/* dusk: golden highlights, deeper shadows */
	{ -0.08f, 0.6f, 0.02f, 1.06f, 1.12f, { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.98f, 0.95f },
	  { 1.06f, 0.97f, 0.86f } },
	/* night: cool and muted, a blue lift */
	{ -0.12f, -0.5f, 0.0f, 1.02f, 0.7f, { 0.0f, 0.005f, 0.025f }, { 0.97f, 0.98f, 1.02f },
	  { 0.92f, 0.96f, 1.04f } },
	/* rain: grey and cool */
	{ -0.05f, -0.18f, 0.0f, 0.94f, 0.78f, { 0.01f, 0.01f, 0.015f }, { 1.0f, 1.0f, 1.0f },
	  { 0.97f, 0.98f, 1.0f } },
	/* snow: cold and bright */
	{ 0.08f, -0.3f, 0.0f, 0.98f, 0.85f, { 0.0f, 0.005f, 0.02f }, { 1.0f, 1.0f, 1.02f },
	  { 0.98f, 1.0f, 1.04f } },
	/* fog: flat, the blacks lifted */
	{ 0.0f, -0.05f, 0.0f, 0.86f, 0.75f, { 0.035f, 0.035f, 0.035f }, { 1.0f, 1.0f, 1.0f },
	  { 0.96f, 0.96f, 0.96f } },
	/* dungeon: warm torchlight, deep shadows, a little less colour */
	{ 0.0f, 0.18f, 0.0f, 1.08f, 0.9f, { 0.0f, 0.0f, 0.0f }, { 0.96f, 0.96f, 0.98f },
	  { 1.04f, 1.0f, 0.94f } }
};

struct _LfLookLuts {
	GObject      parent_instance;

	LrgColorLut *tables[LF_LOOK_LUT_COUNT];
	LrgColorLut *user;

	/* the last composition and what it was made from */
	LrgColorLut *cached;
	gboolean     cache_valid;
	gboolean     cache_time_of_day;
	gdouble      cache_hour;
	gint         cache_weather;
	gint         cache_space;

	/* lf_look_luts_get_for_config(): what was loaded (or refused) */
	gchar       *loaded_dir;
	gchar       *loaded_user;
};

G_DEFINE_FINAL_TYPE(LfLookLuts, lf_look_luts, G_TYPE_OBJECT)

static void
lf_look_luts_finalize(GObject *object)
{
	LfLookLuts *self;
	guint i;

	self = LF_LOOK_LUTS(object);
	for (i = 0; i < LF_LOOK_LUT_COUNT; i++)
		g_clear_pointer(&self->tables[i], lrg_color_lut_unref);
	g_clear_pointer(&self->user, lrg_color_lut_unref);
	g_clear_pointer(&self->cached, lrg_color_lut_unref);
	g_free(self->loaded_dir);
	g_free(self->loaded_user);
	G_OBJECT_CLASS(lf_look_luts_parent_class)->finalize(object);
}

static void
lf_look_luts_class_init(LfLookLutsClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_look_luts_finalize;
}

static void
lf_look_luts_init(LfLookLuts *self)
{
	guint i;

	for (i = 0; i < LF_LOOK_LUT_COUNT; i++)
		self->tables[i] = lf_look_luts_get_builtin((LfLookLut)i);
}

LfLookLuts *
lf_look_luts_new(void)
{
	return g_object_new(LF_TYPE_LOOK_LUTS, NULL);
}

LrgColorLut *
lf_look_luts_get_builtin(LfLookLut which)
{
	g_autoptr(LrgColorGrade) grade = NULL;
	const Grade *g;

	if ((gint)which < 0 || which >= LF_LOOK_LUT_COUNT)
		return NULL;
	g = &builtin_grades[which];
	grade = lrg_color_grade_new();
	lrg_color_grade_set_exposure(grade, g->exposure);
	lrg_color_grade_set_temperature(grade, g->temperature);
	lrg_color_grade_set_tint(grade, g->tint);
	lrg_color_grade_set_contrast(grade, g->contrast);
	lrg_color_grade_set_saturation(grade, g->saturation);
	lrg_color_grade_set_lift(grade, g->lift[0], g->lift[1], g->lift[2]);
	lrg_color_grade_set_gamma(grade, g->gamma[0], g->gamma[1], g->gamma[2]);
	lrg_color_grade_set_gain(grade, g->gain[0], g->gain[1], g->gain[2]);
	return lrg_color_grade_bake_lut(grade, LF_LOOK_LUT_SIZE);
}

/* the share of @hour inside a window that fades in over @from - 0.5 ..
 * @from + 0.5 and out over @to - 0.5 .. @to + 0.5 */
static gfloat
window_weight(
	gdouble hour,
	gdouble from,
	gdouble to
){
	gdouble in;
	gdouble out;

	in = CLAMP(hour - (from - 0.5), 0.0, 1.0);
	out = CLAMP((to + 0.5) - hour, 0.0, 1.0);
	return (gfloat)MIN(in, out);
}

void
lf_look_luts_weights(
	gdouble        hour,
	LfWeatherType  weather,
	LfSpace        space,
	gfloat        *out_weights
){
	gfloat sum;
	gfloat weather_share;
	LfLookLut weather_lut;
	guint i;

	g_return_if_fail(out_weights != NULL);

	memset(out_weights, 0, LF_LOOK_LUT_COUNT * sizeof(gfloat));
	if (space == LF_SPACE_DUNGEON) {
		out_weights[LF_LOOK_LUT_DUNGEON] = 1.0f;
		return;
	}
	if (!isfinite(hour))
		hour = 12.0;
	hour = fmod(hour, 24.0);
	if (hour < 0.0)
		hour += 24.0;

	/* 1. the time of day: dawn 5 .. 8, day 8 .. 17, dusk 17 .. 20, night
	 * the rest (also past midnight), each crossing over an hour */
	out_weights[LF_LOOK_LUT_DAWN] = window_weight(hour, 5.0, 8.0);
	out_weights[LF_LOOK_LUT_DAY] = window_weight(hour, 8.0, 17.0);
	out_weights[LF_LOOK_LUT_DUSK] = window_weight(hour, 17.0, 20.0);
	out_weights[LF_LOOK_LUT_NIGHT] = MAX(window_weight(hour, 20.0, 29.0),
	                                     window_weight(hour + 24.0, 20.0, 29.0));
	sum = 0.0f;
	for (i = 0; i <= LF_LOOK_LUT_NIGHT; i++)
		sum += out_weights[i];
	if (sum <= 0.0f) {
		out_weights[LF_LOOK_LUT_DAY] = 1.0f;
		sum = 1.0f;
	}
	for (i = 0; i <= LF_LOOK_LUT_NIGHT; i++)
		out_weights[i] /= sum;

	/* interiors: half way to plain daylight, no weather */
	if (space == LF_SPACE_INTERIOR) {
		for (i = 0; i <= LF_LOOK_LUT_NIGHT; i++)
			out_weights[i] *= 0.5f;
		out_weights[LF_LOOK_LUT_DAY] += 0.5f;
		return;
	}

	/* 2. the weather takes its share */
	weather_share = 0.0f;
	weather_lut = LF_LOOK_LUT_RAIN;
	switch (weather) {
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		weather_share = 0.6f;
		break;
	case LF_WEATHER_TYPE_OVERCAST:
		weather_share = 0.3f;
		break;
	case LF_WEATHER_TYPE_SNOW:
		weather_share = 0.6f;
		weather_lut = LF_LOOK_LUT_SNOW;
		break;
	case LF_WEATHER_TYPE_FOG:
		weather_share = 0.6f;
		weather_lut = LF_LOOK_LUT_FOG;
		break;
	case LF_WEATHER_TYPE_SUNNY:
	case LF_WEATHER_TYPE_CLOUDY:
	default:
		break;
	}
	for (i = 0; i <= LF_LOOK_LUT_NIGHT; i++)
		out_weights[i] *= 1.0f - weather_share;
	out_weights[weather_lut] += weather_share;
}

gboolean
lf_look_luts_load(
	LfLookLuts   *self,
	const gchar  *lut_dir,
	const gchar  *user_lut,
	GError      **error
){
	LrgColorLut *tables[LF_LOOK_LUT_COUNT];
	g_autoptr(LrgColorLut) user = NULL;
	GEnumClass *klass;
	guint i;

	g_return_val_if_fail(LF_IS_LOOK_LUTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* stage everything first: a failure leaves the tables as they were */
	memset(tables, 0, sizeof(tables));
	if (lut_dir != NULL && lut_dir[0] != '\0') {
		if (!g_file_test(lut_dir, G_FILE_TEST_IS_DIR)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "video.lut-dir: %s is not a directory", lut_dir);
			return FALSE;
		}
		klass = (GEnumClass *)g_type_class_ref(LF_TYPE_LOOK_LUT);
		for (i = 0; i < LF_LOOK_LUT_COUNT; i++) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *path = NULL;

			name = g_strdup_printf("%s.cube", g_enum_get_value(klass, (gint)i)->value_nick);
			path = g_build_filename(lut_dir, name, NULL);
			if (!g_file_test(path, G_FILE_TEST_EXISTS))
				continue;
			tables[i] = lrg_color_lut_new_from_file(path, error);
			if (tables[i] == NULL) {
				guint j;

				for (j = 0; j < i; j++)
					g_clear_pointer(&tables[j], lrg_color_lut_unref);
				g_type_class_unref(klass);
				return FALSE;
			}
		}
		g_type_class_unref(klass);
	}
	if (user_lut != NULL && user_lut[0] != '\0') {
		user = lrg_color_lut_new_from_file(user_lut, error);
		if (user == NULL) {
			for (i = 0; i < LF_LOOK_LUT_COUNT; i++)
				g_clear_pointer(&tables[i], lrg_color_lut_unref);
			return FALSE;
		}
	}

	/* apply: the player's tables, the built-in ones elsewhere */
	for (i = 0; i < LF_LOOK_LUT_COUNT; i++) {
		g_clear_pointer(&self->tables[i], lrg_color_lut_unref);
		self->tables[i] = tables[i] != NULL ? tables[i] : lf_look_luts_get_builtin((LfLookLut)i);
	}
	g_clear_pointer(&self->user, lrg_color_lut_unref);
	self->user = g_steal_pointer(&user);
	self->cache_valid = FALSE;
	return TRUE;
}

LrgColorLut *
lf_look_luts_get(
	LfLookLuts *self,
	LfLookLut   which
){
	g_return_val_if_fail(LF_IS_LOOK_LUTS(self), NULL);
	g_return_val_if_fail((gint)which >= 0 && which < LF_LOOK_LUT_COUNT, NULL);

	return self->tables[which];
}

LrgColorLut *
lf_look_luts_get_user(LfLookLuts *self)
{
	g_return_val_if_fail(LF_IS_LOOK_LUTS(self), NULL);

	return self->user;
}

/* the weighted sum of the tables at LF_LOOK_LUT_SIZE */
static LrgColorLut *
blend(
	LfLookLuts   *self,
	const gfloat *weights
){
	g_autofree gfloat *data = NULL;
	gsize n;
	guint i;

	n = (gsize)LF_LOOK_LUT_SIZE * LF_LOOK_LUT_SIZE * LF_LOOK_LUT_SIZE;
	data = g_new0(gfloat, n * 3);
	for (i = 0; i < LF_LOOK_LUT_COUNT; i++) {
		g_autoptr(LrgColorLut) sized = NULL;
		guint r;
		guint g;
		guint b;

		if (weights[i] <= 0.0f)
			continue;
		sized = lrg_color_lut_get_size(self->tables[i]) == LF_LOOK_LUT_SIZE
		        ? lrg_color_lut_ref(self->tables[i])
		        : lrg_color_lut_new_resampled(self->tables[i], LF_LOOK_LUT_SIZE);
		for (b = 0; b < LF_LOOK_LUT_SIZE; b++)
			for (g = 0; g < LF_LOOK_LUT_SIZE; g++)
				for (r = 0; r < LF_LOOK_LUT_SIZE; r++) {
					gfloat e[3];
					gsize at;

					lrg_color_lut_get_entry(sized, r, g, b, e);
					at = ((gsize)r + (gsize)g * LF_LOOK_LUT_SIZE +
					      (gsize)b * LF_LOOK_LUT_SIZE * LF_LOOK_LUT_SIZE) * 3;
					data[at] += e[0] * weights[i];
					data[at + 1] += e[1] * weights[i];
					data[at + 2] += e[2] * weights[i];
				}
	}
	return lrg_color_lut_new_from_data(LF_LOOK_LUT_SIZE, data, "time of day");
}

/* @second after @first: @second sampled at @first's entries */
static LrgColorLut *
compose(
	LrgColorLut *first,
	LrgColorLut *second
){
	g_autofree gfloat *data = NULL;
	guint size;
	guint r;
	guint g;
	guint b;

	size = MAX(lrg_color_lut_get_size(first), lrg_color_lut_get_size(second));
	size = MIN(size, 33u);
	data = g_new(gfloat, (gsize)size * size * size * 3);
	for (b = 0; b < size; b++)
		for (g = 0; g < size; g++)
			for (r = 0; r < size; r++) {
				gfloat in[3];
				gfloat *out;

				in[0] = (gfloat)r / (gfloat)(size - 1);
				in[1] = (gfloat)g / (gfloat)(size - 1);
				in[2] = (gfloat)b / (gfloat)(size - 1);
				out = data + ((gsize)r + (gsize)g * size + (gsize)b * size * size) * 3;
				lrg_color_lut_sample(first, in, out);
				lrg_color_lut_sample(second, out, out);
			}
	return lrg_color_lut_new_from_data(size, data, lrg_color_lut_get_title(second));
}

LrgColorLut *
lf_look_luts_compose(
	LfLookLuts    *self,
	gboolean       time_of_day,
	gdouble        hour,
	LfWeatherType  weather,
	LfSpace        space
){
	g_autoptr(LrgColorLut) timed = NULL;
	gfloat weights[LF_LOOK_LUT_COUNT];

	g_return_val_if_fail(LF_IS_LOOK_LUTS(self), NULL);

	if (!time_of_day && self->user == NULL)
		return NULL;
	if (!time_of_day)
		return lrg_color_lut_ref(self->user);

	/* the cache: the same inputs within five minutes of the hour */
	if (self->cache_valid && self->cached != NULL && self->cache_time_of_day &&
	    fabs(self->cache_hour - hour) < 5.0 / 60.0 && self->cache_weather == (gint)weather &&
	    self->cache_space == (gint)space)
		return lrg_color_lut_ref(self->cached);

	lf_look_luts_weights(hour, weather, space, weights);
	timed = blend(self, weights);
	g_clear_pointer(&self->cached, lrg_color_lut_unref);
	self->cached = self->user != NULL ? compose(timed, self->user) : lrg_color_lut_ref(timed);
	self->cache_valid = TRUE;
	self->cache_time_of_day = TRUE;
	self->cache_hour = hour;
	self->cache_weather = (gint)weather;
	self->cache_space = (gint)space;
	return lrg_color_lut_ref(self->cached);
}

LfLookLuts *
lf_look_luts_get_for_config(LfConfig *config)
{
	LfLookLuts *luts;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *user = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	luts = (LfLookLuts *)g_object_get_data(G_OBJECT(config), CONFIG_KEY);
	if (luts == NULL) {
		luts = lf_look_luts_new();
		g_object_set_data_full(G_OBJECT(config), CONFIG_KEY, luts, g_object_unref);
	}
	g_object_get(config, "video-lut-dir", &dir, "video-colour-lut", &user, NULL);
	if (g_strcmp0(dir != NULL ? dir : "", luts->loaded_dir != NULL ? luts->loaded_dir : "") != 0 ||
	    g_strcmp0(user != NULL ? user : "", luts->loaded_user != NULL ? luts->loaded_user : "") != 0) {
		g_autoptr(GError) error = NULL;

		/* tried once per value: a broken file is reported, not retried
		 * every frame */
		g_free(luts->loaded_dir);
		g_free(luts->loaded_user);
		/* the cache key stays the raw option, so a "~/..." value is not
		 * reloaded every frame after it expands */
		luts->loaded_dir = g_strdup(dir != NULL ? dir : "");
		luts->loaded_user = g_strdup(user != NULL ? user : "");
		{
			g_autofree gchar *load_dir = NULL;
			g_autofree gchar *load_user = NULL;

			load_dir = lf_fs_expand_user_path(dir);
			load_user = lf_fs_expand_user_path(user);
			if (!lf_look_luts_load(luts, load_dir, load_user, &error))
				g_warning("look: colour lookup tables: %s", error->message);
		}
	}
	return luts;
}
