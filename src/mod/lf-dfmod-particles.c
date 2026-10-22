/*
 * lf-dfmod-particles.c - a prefab's Unity ParticleSystem, read for librefall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reads the serialized fields of Unity 2019's ParticleSystem (the
 * modules' names and fields as the bundle's own type tree spells them)
 * into an #LfParticleFxParams (world/lf-particle-fx-private.h): the main
 * module, emission over time, the shape, size, colour, velocity and
 * rotation over lifetime, and the texture sheet.  Every other module that
 * is switched on is named in the parameters' "skipped" list, so the
 * logs and lf-dump say what librefall leaves out.  Values that are
 * missing keep Unity's defaults; values that are not finite are taken as
 * the default too, never as data.
 */

#include "librefall.h"
#include "mod/lf-dfmod-private.h"

#include <math.h>
#include <string.h>

/* the modules librefall simulates (the rest, enabled, are listed skipped) */
static const gchar *const SIMULATED[] = {
	"InitialModule", "ShapeModule", "EmissionModule", "SizeModule", "ColorModule",
	"VelocityModule", "RotationModule", "UVModule", NULL
};

/* a float (or an int) at @path, or @fallback */
static gfloat
float_at(
	LfUnityValue *v,
	const gchar  *path,
	gfloat        fallback
){
	LfUnityValue *c;

	c = lf_unity_value_get(v, path);
	if (c == NULL)
		return fallback;
	if (c->kind == LF_UNITY_VALUE_FLOAT)
		return isfinite(c->f) ? (gfloat)c->f : fallback;
	if (c->kind == LF_UNITY_VALUE_INT)
		return (gfloat)c->i;
	return fallback;
}

static gboolean
bool_at(
	LfUnityValue *v,
	const gchar  *path,
	gboolean      fallback
){
	LfUnityValue *c;

	c = lf_unity_value_get(v, path);
	if (c == NULL || c->kind != LF_UNITY_VALUE_INT)
		return fallback;
	return c->i != 0;
}

static void
vector_at(
	LfUnityValue *v,
	const gchar  *path,
	gfloat       *out
){
	LfUnityValue *c;

	c = lf_unity_value_get(v, path);
	if (c == NULL || c->kind != LF_UNITY_VALUE_STRUCT)
		return;
	out[0] = float_at(c, "x", out[0]);
	out[1] = float_at(c, "y", out[1]);
	out[2] = float_at(c, "z", out[2]);
}

/* AnimationCurve: its m_Curve keys (at most LF_PARTICLE_FX_MAX_KEYS) */
static void
read_curve(
	LfUnityValue *v,
	LfFxCurve    *curve
){
	LfUnityValue *keys;
	guint i;

	memset(curve, 0, sizeof(*curve));
	keys = lf_unity_value_get(v, "m_Curve");
	if (keys == NULL || keys->kind != LF_UNITY_VALUE_ARRAY)
		return;
	for (i = 0; i < keys->children->len && curve->n_keys < LF_PARTICLE_FX_MAX_KEYS; i++) {
		LfUnityValue *k;
		LfFxKey *key;

		k = (LfUnityValue *)g_ptr_array_index(keys->children, i);
		key = &curve->keys[curve->n_keys];
		key->time = float_at(k, "time", 0.0f);
		key->value = float_at(k, "value", 0.0f);
		/* Unity's infinite slopes (constant steps) stay infinite */
		key->in_slope = lf_unity_value_get(k, "inSlope") != NULL &&
		                lf_unity_value_get(k, "inSlope")->kind == LF_UNITY_VALUE_FLOAT ?
		                (gfloat)lf_unity_value_get(k, "inSlope")->f : 0.0f;
		key->out_slope = lf_unity_value_get(k, "outSlope") != NULL &&
		                 lf_unity_value_get(k, "outSlope")->kind == LF_UNITY_VALUE_FLOAT ?
		                 (gfloat)lf_unity_value_get(k, "outSlope")->f : 0.0f;
		if (isnan(key->in_slope))
			key->in_slope = 0.0f;
		if (isnan(key->out_slope))
			key->out_slope = 0.0f;
		/* keys must come in time order; a key going back is dropped */
		if (curve->n_keys > 0 && key->time < curve->keys[curve->n_keys - 1].time)
			continue;
		curve->n_keys++;
	}
}

/* MinMaxCurve at @path (left as it is when missing) */
static void
read_min_max(
	LfUnityValue *v,
	const gchar  *path,
	LfFxMinMax   *out
){
	LfUnityValue *c;
	LfUnityValue *curve;
	gint64 mode;

	c = lf_unity_value_get(v, path);
	if (c == NULL || c->kind != LF_UNITY_VALUE_STRUCT)
		return;
	mode = lf_unity_value_get_int(c, "minMaxState", 0);
	out->mode = mode >= 0 && mode <= 3 ? (LfFxCurveMode)mode : LF_FX_CURVE_CONSTANT;
	out->scalar = float_at(c, "scalar", out->scalar);
	out->min_scalar = float_at(c, "minScalar", out->scalar);
	curve = lf_unity_value_get(c, "maxCurve");
	if (curve != NULL)
		read_curve(curve, &out->max_curve);
	curve = lf_unity_value_get(c, "minCurve");
	if (curve != NULL)
		read_curve(curve, &out->min_curve);
	/* a curve mode without keys is the scalar alone */
	if (out->mode == LF_FX_CURVE_CURVE && out->max_curve.n_keys == 0)
		out->mode = LF_FX_CURVE_CONSTANT;
}

/* Gradient: key0 .. key7 with ctime / atime, m_NumColorKeys, m_NumAlphaKeys */
static void
read_gradient(
	LfUnityValue *v,
	LfFxGradient *g
){
	guint n_color;
	guint n_alpha;
	guint i;

	memset(g, 0, sizeof(*g));
	n_color = (guint)CLAMP(lf_unity_value_get_int(v, "m_NumColorKeys", 2), 0, 8);
	n_alpha = (guint)CLAMP(lf_unity_value_get_int(v, "m_NumAlphaKeys", 2), 0, 8);
	g->fixed = lf_unity_value_get_int(v, "m_Mode", 0) == 1;
	for (i = 0; i < 8; i++) {
		gchar key[8];
		gchar ctime[8];
		gchar atime[8];
		LfUnityValue *k;

		g_snprintf(key, sizeof(key), "key%u", i);
		g_snprintf(ctime, sizeof(ctime), "ctime%u", i);
		g_snprintf(atime, sizeof(atime), "atime%u", i);
		k = lf_unity_value_get(v, key);
		if (i < n_color) {
			g->color[i][0] = k != NULL ? float_at(k, "r", 1.0f) : 1.0f;
			g->color[i][1] = k != NULL ? float_at(k, "g", 1.0f) : 1.0f;
			g->color[i][2] = k != NULL ? float_at(k, "b", 1.0f) : 1.0f;
			g->ctime[i] = (gfloat)lf_unity_value_get_int(v, ctime, 0) / 65535.0f;
		}
		if (i < n_alpha) {
			g->alpha[i] = k != NULL ? float_at(k, "a", 1.0f) : 1.0f;
			g->atime[i] = (gfloat)lf_unity_value_get_int(v, atime, 0) / 65535.0f;
		}
	}
	g->n_color = n_color;
	g->n_alpha = n_alpha;
	/* keys out of time order would make the evaluation jump: sorted
	 * the way Unity keeps them (insertion sort, at most eight) */
	for (i = 1; i < g->n_color; i++) {
		guint j;

		for (j = i; j > 0 && g->ctime[j] < g->ctime[j - 1]; j--) {
			gfloat t;
			gfloat c[3];

			t = g->ctime[j];
			g->ctime[j] = g->ctime[j - 1];
			g->ctime[j - 1] = t;
			memcpy(c, g->color[j], sizeof(c));
			memcpy(g->color[j], g->color[j - 1], sizeof(c));
			memcpy(g->color[j - 1], c, sizeof(c));
		}
	}
	for (i = 1; i < g->n_alpha; i++) {
		guint j;

		for (j = i; j > 0 && g->atime[j] < g->atime[j - 1]; j--) {
			gfloat t;

			t = g->atime[j];
			g->atime[j] = g->atime[j - 1];
			g->atime[j - 1] = t;
			t = g->alpha[j];
			g->alpha[j] = g->alpha[j - 1];
			g->alpha[j - 1] = t;
		}
	}
}

static void
read_color(
	LfUnityValue *v,
	gfloat       *rgba
){
	if (v == NULL || v->kind != LF_UNITY_VALUE_STRUCT)
		return;
	rgba[0] = float_at(v, "r", rgba[0]);
	rgba[1] = float_at(v, "g", rgba[1]);
	rgba[2] = float_at(v, "b", rgba[2]);
	rgba[3] = float_at(v, "a", rgba[3]);
}

/* MinMaxGradient at @path */
static void
read_min_max_gradient(
	LfUnityValue       *v,
	const gchar        *path,
	LfFxMinMaxGradient *out
){
	LfUnityValue *c;
	LfUnityValue *g;
	gint64 mode;

	c = lf_unity_value_get(v, path);
	if (c == NULL || c->kind != LF_UNITY_VALUE_STRUCT)
		return;
	mode = lf_unity_value_get_int(c, "minMaxState", 0);
	out->mode = mode >= 0 && mode <= 4 ? (LfFxGradientMode)mode : LF_FX_GRADIENT_COLOR;
	read_color(lf_unity_value_get(c, "minColor"), out->min_color);
	read_color(lf_unity_value_get(c, "maxColor"), out->max_color);
	g = lf_unity_value_get(c, "maxGradient");
	if (g != NULL && g->kind == LF_UNITY_VALUE_STRUCT)
		read_gradient(g, &out->max_gradient);
	g = lf_unity_value_get(c, "minGradient");
	if (g != NULL && g->kind == LF_UNITY_VALUE_STRUCT)
		read_gradient(g, &out->min_gradient);
}

/* Unity's ParticleSystemShapeType to the shapes librefall places on */
static LfFxShape
shape_of(gint type)
{
	switch (type) {
	case 0:    /* Sphere */
	case 1:    /* SphereShell (deprecated) */
		return LF_FX_SHAPE_SPHERE;
	case 2:    /* Hemisphere */
	case 3:    /* HemisphereShell */
		return LF_FX_SHAPE_HEMISPHERE;
	case 4:    /* Cone */
	case 7:    /* ConeShell */
	case 8:    /* ConeVolume */
	case 9:    /* ConeVolumeShell */
		return LF_FX_SHAPE_CONE;
	case 5:    /* Box */
	case 15:   /* BoxShell */
	case 16:   /* BoxEdge */
		return LF_FX_SHAPE_BOX;
	case 10:   /* Circle */
	case 11:   /* CircleEdge */
		return LF_FX_SHAPE_CIRCLE;
	case 12:   /* SingleSidedEdge */
		return LF_FX_SHAPE_EDGE;
	default:   /* meshes, sprites, the donut, the rectangle: from the centre */
		return LF_FX_SHAPE_POINT;
	}
}

void
lf_dfmod_read_particle_system(
	LfUnityValue       *ps,
	LfParticleFxParams *p
){
	g_autoptr(GString) skipped = NULL;
	LfUnityValue *m;
	guint i;

	g_return_if_fail(ps != NULL);
	g_return_if_fail(p != NULL);

	lf_particle_fx_params_init(p);
	skipped = g_string_new(NULL);

	/* --- the main module: the system and InitialModule --- */
	p->duration = MAX(float_at(ps, "lengthInSec", p->duration), 0.0f);
	p->simulation_speed = MAX(float_at(ps, "simulationSpeed", p->simulation_speed), 0.0f);
	p->looping = bool_at(ps, "looping", p->looping);
	p->prewarm = bool_at(ps, "prewarm", p->prewarm);
	{
		LfFxMinMax delay;

		memset(&delay, 0, sizeof(delay));
		read_min_max(ps, "startDelay", &delay);
		p->start_delay = MAX(lf_fx_min_max_evaluate(&delay, 0.0f, 0.5f), 0.0f);
	}
	/* ParticleSystemSimulationSpace: 0 local, 1 world, 2 custom */
	p->world_space = lf_unity_value_get_int(ps, "moveWithTransform", 0) != 0;
	m = lf_unity_value_get(ps, "InitialModule");
	if (m != NULL) {
		read_min_max(m, "startLifetime", &p->start_lifetime);
		read_min_max(m, "startSpeed", &p->start_speed);
		read_min_max(m, "startSize", &p->start_size);
		read_min_max(m, "startRotation", &p->start_rotation);
		read_min_max_gradient(m, "startColor", &p->start_color);
		read_min_max(m, "gravityModifier", &p->gravity);
		p->flip_rotation = CLAMP(float_at(m, "randomizeRotationDirection", 0.0f), 0.0f, 1.0f);
		p->max_particles = (guint)CLAMP(lf_unity_value_get_int(m, "maxNumParticles", 1000), 0, 100000);
		if (bool_at(m, "size3D", FALSE))
			g_string_append(skipped, skipped->len > 0 ? ", size3D" : "size3D");
		if (bool_at(m, "rotation3D", FALSE))
			g_string_append(skipped, skipped->len > 0 ? ", rotation3D" : "rotation3D");
	}

	/* --- emission --- */
	m = lf_unity_value_get(ps, "EmissionModule");
	if (m != NULL) {
		LfUnityValue *bursts;

		p->emission_enabled = bool_at(m, "enabled", TRUE);
		read_min_max(m, "rateOverTime", &p->rate);
		bursts = lf_unity_value_get(m, "m_Bursts");
		if (p->emission_enabled && bursts != NULL && bursts->kind == LF_UNITY_VALUE_ARRAY &&
		    bursts->children->len > 0)
			g_string_append(skipped, skipped->len > 0 ? ", bursts" : "bursts");
	}

	/* --- shape --- */
	m = lf_unity_value_get(ps, "ShapeModule");
	if (m != NULL) {
		if (bool_at(m, "enabled", TRUE)) {
			p->unity_shape = (gint)lf_unity_value_get_int(m, "type", 4);
			p->shape = shape_of(p->unity_shape);
			if (p->shape == LF_FX_SHAPE_POINT) {
				g_autofree gchar *name = g_strdup_printf("shape %d", p->unity_shape);

				g_string_append_printf(skipped, "%s%s", skipped->len > 0 ? ", " : "", name);
			}
		} else {
			p->shape = LF_FX_SHAPE_POINT;
		}
		p->angle = float_at(m, "angle", p->angle);
		p->length = float_at(m, "length", p->length);
		p->radius_thickness = CLAMP(float_at(m, "radiusThickness", p->radius_thickness), 0.0f, 1.0f);
		/* 2018+: radius and arc are MultiModeParameters; older files
		 * keep them as plain floats */
		if (lf_unity_value_get(m, "radius/value") != NULL)
			p->radius = MAX(float_at(m, "radius/value", p->radius), 0.0f);
		else
			p->radius = MAX(float_at(m, "radius", p->radius), 0.0f);
		if (lf_unity_value_get(m, "arc/value") != NULL)
			p->arc = float_at(m, "arc/value", p->arc);
		else
			p->arc = float_at(m, "arc", p->arc);
		vector_at(m, "m_Position", p->shape_position);
		vector_at(m, "m_Rotation", p->shape_rotation);
		vector_at(m, "m_Scale", p->shape_scale);
		/* a box's size is its scale (Unity 2017+) */
		p->random_direction = CLAMP(float_at(m, "randomDirectionAmount", 0.0f), 0.0f, 1.0f);
		p->spherical_direction = CLAMP(float_at(m, "sphericalDirectionAmount", 0.0f), 0.0f, 1.0f);
	}

	/* --- over lifetime --- */
	m = lf_unity_value_get(ps, "SizeModule");
	if (m != NULL) {
		p->size_enabled = bool_at(m, "enabled", FALSE);
		read_min_max(m, "curve", &p->size);
		if (p->size_enabled && bool_at(m, "separateAxes", FALSE))
			g_string_append(skipped, skipped->len > 0 ? ", size axes" : "size axes");
	}
	m = lf_unity_value_get(ps, "ColorModule");
	if (m != NULL) {
		p->color_enabled = bool_at(m, "enabled", FALSE);
		read_min_max_gradient(m, "gradient", &p->color);
	}
	m = lf_unity_value_get(ps, "VelocityModule");
	if (m != NULL) {
		p->velocity_enabled = bool_at(m, "enabled", FALSE);
		read_min_max(m, "x", &p->velocity[0]);
		read_min_max(m, "y", &p->velocity[1]);
		read_min_max(m, "z", &p->velocity[2]);
		read_min_max(m, "speedModifier", &p->speed_modifier);
		p->velocity_world = bool_at(m, "inWorldSpace", FALSE);
	}
	m = lf_unity_value_get(ps, "RotationModule");
	if (m != NULL) {
		p->rotation_enabled = bool_at(m, "enabled", FALSE);
		read_min_max(m, "curve", &p->rotation);
	}
	m = lf_unity_value_get(ps, "UVModule");
	if (m != NULL) {
		p->sheet_enabled = bool_at(m, "enabled", FALSE);
		p->tiles_x = (guint)CLAMP(lf_unity_value_get_int(m, "tilesX", 1), 1, 64);
		p->tiles_y = (guint)CLAMP(lf_unity_value_get_int(m, "tilesY", 1), 1, 64);
	}

	/* --- every other module switched on: named, not simulated --- */
	for (i = 0; ps->kind == LF_UNITY_VALUE_STRUCT && i < ps->children->len; i++) {
		LfUnityValue *child;
		gboolean known;
		guint k;

		child = (LfUnityValue *)g_ptr_array_index(ps->children, i);
		if (child->kind != LF_UNITY_VALUE_STRUCT || child->name == NULL ||
		    !g_str_has_suffix(child->name, "Module") || !bool_at(child, "enabled", FALSE))
			continue;
		known = FALSE;
		for (k = 0; SIMULATED[k] != NULL; k++)
			if (strcmp(child->name, SIMULATED[k]) == 0)
				known = TRUE;
		if (!known)
			g_string_append_printf(skipped, "%s%s", skipped->len > 0 ? ", " : "", child->name);
	}
	p->skipped = skipped->len > 0 ? g_strdup(skipped->str) : NULL;
}

void
lf_dfmod_read_particle_renderer(
	LfUnityValue       *renderer,
	LfParticleFxParams *p
){
	gint64 mode;

	g_return_if_fail(renderer != NULL);
	g_return_if_fail(p != NULL);

	/* ParticleSystemRenderMode: 0 billboard, 1 stretched, 2 horizontal,
	 * 3 vertical, 4 mesh, 5 none; all but none draw as billboards */
	mode = lf_unity_value_get_int(renderer, "m_RenderMode", 0);
	p->render_mode = (gint)mode;
	if (mode != 0) {
		g_autofree gchar *what = g_strdup_printf("render mode %" G_GINT64_FORMAT, mode);

		if (p->skipped != NULL) {
			gchar *joined;

			joined = g_strdup_printf("%s, %s", p->skipped, what);
			g_free(p->skipped);
			p->skipped = joined;
		} else {
			p->skipped = g_steal_pointer(&what);
		}
	}
}
