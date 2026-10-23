/*
 * lf-particle-fx.c - Unity particle systems of mod prefabs, on libregnum's particles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-particle-fx-private.h.  The simulation follows Unity's own
 * documented ParticleSystem modules (the main module's start values,
 * emission over time, the shape module, size, colour, velocity and
 * rotation over lifetime, gravity modifier); nothing of Unity's engine
 * code is read.  libregnum's #LrgParticleSystem does the bookkeeping
 * (pool, ageing, integration) and #LrgParticleBillboardRenderer the
 * camera-facing quads; two subclasses carry the Unity parts:
 *
 *  - LfFxEmitter (an #LrgParticleEmitter): one placement of a prefab's
 *    particle system.  Its emit() places a particle on the Unity shape
 *    through the placement's axes, with its own seeded GRand, and writes
 *    the particle's start values into the side table;
 *  - LfFxModules (an #LrgParticleForce): the over-lifetime modules,
 *    applied to every live particle before libregnum integrates it (the
 *    force's apply() is the one per-particle hook the system offers).
 *
 * The side table maps a pooled LrgParticle to its start values; a pool
 * slot reused by a new particle overwrites its entry in emit(), so the
 * table never holds more entries than the pool has slots.
 */

#include "librefall.h"
#include "world/lf-particle-fx-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* the step the prewarm simulates in, seconds of simulation */
#define PREWARM_STEP (1.0f / 15.0f)

/* the most steps a prewarm takes (a very long duration is cut short) */
#define PREWARM_MAX_STEPS (600u)

/* the most particles one system pools, whatever its definition says */
#define MAX_POOL (20000u)

/* ------------------------------------------------------------------ */
/* parameters                                                         */
/* ------------------------------------------------------------------ */

static void
min_max_constant(
	LfFxMinMax *c,
	gfloat      value
){
	memset(c, 0, sizeof(*c));
	c->mode = LF_FX_CURVE_CONSTANT;
	c->scalar = value;
	c->min_scalar = value;
}

static void
gradient_white(LfFxMinMaxGradient *g)
{
	guint k;

	memset(g, 0, sizeof(*g));
	g->mode = LF_FX_GRADIENT_COLOR;
	for (k = 0; k < 4; k++) {
		g->min_color[k] = 1.0f;
		g->max_color[k] = 1.0f;
	}
}

void
lf_particle_fx_params_init(LfParticleFxParams *params)
{
	guint k;

	g_return_if_fail(params != NULL);

	memset(params, 0, sizeof(*params));
	/* Unity's defaults for a new ParticleSystem */
	params->duration = 5.0f;
	params->looping = TRUE;
	params->simulation_speed = 1.0f;
	params->world_space = FALSE;
	params->max_particles = 1000;
	min_max_constant(&params->start_lifetime, 5.0f);
	min_max_constant(&params->start_speed, 5.0f);
	min_max_constant(&params->start_size, 1.0f);
	min_max_constant(&params->start_rotation, 0.0f);
	min_max_constant(&params->gravity, 0.0f);
	gradient_white(&params->start_color);
	params->emission_enabled = TRUE;
	min_max_constant(&params->rate, 10.0f);
	params->shape = LF_FX_SHAPE_CONE;
	params->unity_shape = 4;
	params->angle = 25.0f;
	params->radius = 1.0f;
	params->radius_thickness = 1.0f;
	params->arc = 360.0f;
	params->length = 5.0f;
	for (k = 0; k < 3; k++)
		params->shape_scale[k] = 1.0f;
	min_max_constant(&params->size, 1.0f);
	gradient_white(&params->color);
	for (k = 0; k < 3; k++)
		min_max_constant(&params->velocity[k], 0.0f);
	min_max_constant(&params->speed_modifier, 1.0f);
	min_max_constant(&params->rotation, 0.0f);
	params->tiles_x = 1;
	params->tiles_y = 1;
	for (k = 0; k < 4; k++)
		params->tint[k] = 1.0f;
}

void
lf_particle_fx_params_clear(LfParticleFxParams *params)
{
	if (params == NULL)
		return;
	g_clear_pointer(&params->skipped, g_free);
}

/* ------------------------------------------------------------------ */
/* curves and gradients                                               */
/* ------------------------------------------------------------------ */

gfloat
lf_fx_curve_evaluate(
	const LfFxCurve *curve,
	gfloat           t
){
	const LfFxKey *a;
	const LfFxKey *b;
	gfloat dt;
	gfloat s;
	gfloat s2;
	gfloat s3;
	guint i;

	g_return_val_if_fail(curve != NULL, 0.0f);

	if (curve->n_keys == 0)
		return 1.0f;
	if (curve->n_keys == 1 || t <= curve->keys[0].time)
		return curve->keys[0].value;
	if (t >= curve->keys[curve->n_keys - 1].time)
		return curve->keys[curve->n_keys - 1].value;

	/* the segment holding t; Hermite with the keys' slopes scaled by
	 * the segment's length */
	for (i = 0; i + 1 < curve->n_keys; i++)
		if (t < curve->keys[i + 1].time)
			break;
	a = &curve->keys[i];
	b = &curve->keys[MIN(i + 1, curve->n_keys - 1)];
	dt = b->time - a->time;
	if (dt <= 1e-6f || !isfinite(a->out_slope) || !isfinite(b->in_slope))
		return a->value;   /* a step (Unity's infinite slopes) */
	s = (t - a->time) / dt;
	s2 = s * s;
	s3 = s2 * s;
	return (2.0f * s3 - 3.0f * s2 + 1.0f) * a->value +
	       (s3 - 2.0f * s2 + s) * a->out_slope * dt +
	       (-2.0f * s3 + 3.0f * s2) * b->value +
	       (s3 - s2) * b->in_slope * dt;
}

gfloat
lf_fx_min_max_evaluate(
	const LfFxMinMax *curve,
	gfloat            t,
	gfloat            lerp
){
	g_return_val_if_fail(curve != NULL, 0.0f);

	switch (curve->mode) {
	case LF_FX_CURVE_CURVE:
		return curve->scalar * lf_fx_curve_evaluate(&curve->max_curve, t);
	case LF_FX_CURVE_TWO_CURVES: {
		gfloat lo;
		gfloat hi;

		lo = curve->scalar * lf_fx_curve_evaluate(&curve->min_curve, t);
		hi = curve->scalar * lf_fx_curve_evaluate(&curve->max_curve, t);
		return lo + (hi - lo) * lerp;
	}
	case LF_FX_CURVE_TWO_CONSTANTS:
		return curve->min_scalar + (curve->scalar - curve->min_scalar) * lerp;
	case LF_FX_CURVE_CONSTANT:
	default:
		return curve->scalar;
	}
}

/* one channel set of a gradient at @t: @n keys of @times, values of @get */
static void
gradient_keys(
	const gfloat *times,
	guint         n,
	gboolean      fixed,
	gfloat        t,
	guint        *lo,
	guint        *hi,
	gfloat       *f
){
	guint i;

	*lo = 0;
	*hi = 0;
	*f = 0.0f;
	if (n <= 1 || t <= times[0])
		return;
	if (t >= times[n - 1]) {
		*lo = *hi = n - 1;
		return;
	}
	for (i = 0; i + 1 < n; i++)
		if (t < times[i + 1])
			break;
	if (fixed) {
		/* GradientMode.Fixed: the key at or after t */
		*lo = *hi = MIN(i + 1, n - 1);
		return;
	}
	*lo = i;
	*hi = i + 1;
	*f = times[i + 1] > times[i] ? (t - times[i]) / (times[i + 1] - times[i]) : 0.0f;
}

void
lf_fx_gradient_evaluate(
	const LfFxGradient *gradient,
	gfloat              t,
	gfloat             *rgba
){
	guint lo;
	guint hi;
	gfloat f;
	guint k;

	g_return_if_fail(gradient != NULL);
	g_return_if_fail(rgba != NULL);

	if (gradient->n_color == 0) {
		rgba[0] = rgba[1] = rgba[2] = 1.0f;
	} else {
		gradient_keys(gradient->ctime, gradient->n_color, gradient->fixed, t, &lo, &hi, &f);
		for (k = 0; k < 3; k++)
			rgba[k] = gradient->color[lo][k] + (gradient->color[hi][k] - gradient->color[lo][k]) * f;
	}
	if (gradient->n_alpha == 0) {
		rgba[3] = 1.0f;
	} else {
		gradient_keys(gradient->atime, gradient->n_alpha, gradient->fixed, t, &lo, &hi, &f);
		rgba[3] = gradient->alpha[lo] + (gradient->alpha[hi] - gradient->alpha[lo]) * f;
	}
}

void
lf_fx_min_max_gradient_evaluate(
	const LfFxMinMaxGradient *gradient,
	gfloat                    t,
	gfloat                    lerp,
	gfloat                   *rgba
){
	gfloat a[4];
	gfloat b[4];
	guint k;

	g_return_if_fail(gradient != NULL);
	g_return_if_fail(rgba != NULL);

	switch (gradient->mode) {
	case LF_FX_GRADIENT_GRADIENT:
		lf_fx_gradient_evaluate(&gradient->max_gradient, t, rgba);
		return;
	case LF_FX_GRADIENT_TWO_COLORS:
		for (k = 0; k < 4; k++)
			rgba[k] = gradient->min_color[k] + (gradient->max_color[k] - gradient->min_color[k]) * lerp;
		return;
	case LF_FX_GRADIENT_TWO_GRADIENTS:
		lf_fx_gradient_evaluate(&gradient->min_gradient, t, a);
		lf_fx_gradient_evaluate(&gradient->max_gradient, t, b);
		for (k = 0; k < 4; k++)
			rgba[k] = a[k] + (b[k] - a[k]) * lerp;
		return;
	case LF_FX_GRADIENT_RANDOM_COLOR:
		/* a random point of the gradient, fixed per particle */
		lf_fx_gradient_evaluate(&gradient->max_gradient, lerp, rgba);
		return;
	case LF_FX_GRADIENT_COLOR:
	default:
		memcpy(rgba, gradient->max_color, sizeof(gfloat) * 4);
		return;
	}
}

/* ------------------------------------------------------------------ */
/* definitions                                                        */
/* ------------------------------------------------------------------ */

LfParticleFxDef *
lf_particle_fx_def_new(
	LfParticleFxParams *params,
	const gfloat       *matrix,
	GrlImage           *image,
	const gchar        *texture_key,
	const gchar        *name
){
	LfParticleFxDef *def;

	g_return_val_if_fail(params != NULL, NULL);
	g_return_val_if_fail(matrix != NULL, NULL);

	def = g_new0(LfParticleFxDef, 1);
	def->ref_count = 1;
	/* the parameters move in: the caller's copy no longer owns @skipped */
	def->params = *params;
	params->skipped = NULL;
	memcpy(def->matrix, matrix, sizeof(def->matrix));
	def->image = image != NULL ? (GrlImage *)g_object_ref(image) : NULL;
	def->texture_key = g_strdup(texture_key);
	def->name = g_strdup(name != NULL ? name : "");
	return def;
}

LfParticleFxDef *
lf_particle_fx_def_ref(LfParticleFxDef *def)
{
	g_return_val_if_fail(def != NULL, NULL);
	g_atomic_int_inc(&def->ref_count);
	return def;
}

void
lf_particle_fx_def_unref(LfParticleFxDef *def)
{
	if (def == NULL || !g_atomic_int_dec_and_test(&def->ref_count))
		return;
	lf_particle_fx_params_clear(&def->params);
	g_clear_object(&def->image);
	g_free(def->texture_key);
	g_free(def->name);
	g_free(def);
}

/* ------------------------------------------------------------------ */
/* the side table: a pooled particle's start values                   */
/* ------------------------------------------------------------------ */

typedef struct _LfFxEmitter LfFxEmitter;

typedef struct {
	LfFxEmitter *emitter;     /* borrowed: the set holds every emitter */
	gfloat       start_size;
	gfloat       start_color[4];
	gfloat       lerp[4];     /* the particle's randoms: size, colour, velocity, rotation */
	gfloat       velocity[3]; /* the start velocity plus the gravity gathered */
	gfloat       spin;        /* +1 or -1: randomizeRotationDirection */
} FxParticle;

/* ------------------------------------------------------------------ */
/* LfFxModules: the over-lifetime modules, as a force                 */
/* ------------------------------------------------------------------ */

#define LF_TYPE_FX_MODULES (lf_fx_modules_get_type())
G_DECLARE_FINAL_TYPE(LfFxModules, lf_fx_modules, LF, FX_MODULES, LrgParticleForce)

struct _LfFxModules {
	LrgParticleForce          parent_instance;
	const LfParticleFxParams *p;        /* borrowed from the definition */
	GHashTable               *particles; /* LrgParticle* -> FxParticle* */
	gfloat                    light[3];  /* ambient and fog on the RGB; 1 until set */
};

G_DEFINE_FINAL_TYPE(LfFxModules, lf_fx_modules, LRG_TYPE_PARTICLE_FORCE)

struct _LfFxEmitter {
	LrgParticleEmitter        parent_instance;
	const LfParticleFxParams *p;        /* borrowed from the definition */
	LfFxModules              *modules;  /* borrowed: its system's */
	gfloat                    origin[3];   /* engine, the scene's frame */
	gfloat                    axes[9];     /* columns: the shape's local X, Y, Z in engine */
	gfloat                    turn[9];     /* the same without scale (directions) */
	GRand                    *rand;
	gfloat                    clock;       /* seconds of simulation since it started */
	gfloat                    fade;        /* 1 near, 0 at the cull distance */
	gboolean                  near;        /* inside the cull distance at the last step */
	gboolean                  off;         /* pack-behaviours: switched off (out of its season) */
};

#define LF_TYPE_FX_EMITTER (lf_fx_emitter_get_type())
G_DECLARE_FINAL_TYPE(LfFxEmitter, lf_fx_emitter, LF, FX_EMITTER, LrgParticleEmitter)
G_DEFINE_FINAL_TYPE(LfFxEmitter, lf_fx_emitter, LRG_TYPE_PARTICLE_EMITTER)

/* engine directions of the emitter's local axes applied to @v (unit) */
static void
emitter_direction(
	const LfFxEmitter *e,
	const gfloat      *v,
	gfloat            *out
){
	gfloat len;
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = e->turn[k] * v[0] + e->turn[3 + k] * v[1] + e->turn[6 + k] * v[2];
	len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (len > 1e-6f) {
		out[0] /= len;
		out[1] /= len;
		out[2] /= len;
	}
}

/*
 * modules_apply:
 * The over-lifetime modules at normalized age @t on @particle from its
 * start values @fp: size, colour (times the material tint and the
 * emitter's distance fade), velocity (start velocity with gravity, plus
 * the velocity module), spin.
 */
static void
modules_apply(
	const LfParticleFxParams *p,
	FxParticle               *fp,
	LrgParticle              *particle,
	gfloat                    t
){
	gfloat rgba[4];
	gfloat extra[3];
	gfloat scale;
	guint k;

	t = CLAMP(t, 0.0f, 1.0f);

	/* --- size --- */
	scale = p->size_enabled ? lf_fx_min_max_evaluate(&p->size, t, fp->lerp[0]) : 1.0f;
	particle->size = MAX(fp->start_size * scale, 0.0f);

	/* --- colour --- */
	if (p->color_enabled)
		lf_fx_min_max_gradient_evaluate(&p->color, t, fp->lerp[1], rgba);
	else
		rgba[0] = rgba[1] = rgba[2] = rgba[3] = 1.0f;
	{
		gfloat c[3];

		for (k = 0; k < 3; k++)
			c[k] = fp->start_color[k] * rgba[k] * p->tint[k];
		/* Unity's Color mode keeps the texture's brightness: the colour
		 * only tints, so a grey (even black) gradient leaves the texture
		 * as it is; brought to full value, the multiply below tints */
		if (p->color_hue) {
			gfloat top;

			top = MAX(c[0], MAX(c[1], c[2]));
			for (k = 0; k < 3; k++)
				c[k] = top > 1e-4f ? c[k] / top : 1.0f;
		}
		/* pack smoke takes the scene's ambient and fog (1 until set) */
		{
			const gfloat *light;
			gfloat shade;

			light = (fp->emitter != NULL && fp->emitter->modules != NULL) ?
			        fp->emitter->modules->light : NULL;
			for (k = 0; k < 3; k++) {
				shade = light != NULL ? light[k] : 1.0f;
				c[k] *= shade;
			}
		}
		particle->color_r = CLAMP(c[0], 0.0f, 1.0f);
		particle->color_g = CLAMP(c[1], 0.0f, 1.0f);
		particle->color_b = CLAMP(c[2], 0.0f, 1.0f);
	}
	particle->color_a = CLAMP(fp->start_color[3] * rgba[3] * p->tint[3] *
	                          (fp->emitter != NULL ? fp->emitter->fade : 1.0f), 0.0f, 1.0f);

	/* --- velocity: the start velocity (with gravity), plus the module --- */
	extra[0] = extra[1] = extra[2] = 0.0f;
	if (p->velocity_enabled) {
		gfloat local[3];

		for (k = 0; k < 3; k++)
			local[k] = lf_fx_min_max_evaluate(&p->velocity[k], t, fp->lerp[2]);
		if (p->velocity_world || fp->emitter == NULL) {
			/* Unity world axes: engine Z is Unity's -Z */
			extra[0] = local[0];
			extra[1] = local[1];
			extra[2] = -local[2];
		} else {
			gfloat len;

			len = sqrtf(local[0] * local[0] + local[1] * local[1] + local[2] * local[2]);
			emitter_direction(fp->emitter, local, extra);
			for (k = 0; k < 3; k++)
				extra[k] *= len;
		}
	}
	scale = p->velocity_enabled ? lf_fx_min_max_evaluate(&p->speed_modifier, t, fp->lerp[2]) : 1.0f;
	particle->velocity_x = (fp->velocity[0] + extra[0]) * scale;
	particle->velocity_y = (fp->velocity[1] + extra[1]) * scale;
	particle->velocity_z = (fp->velocity[2] + extra[2]) * scale;

	/* --- spin, degrees per second as the renderer turns quads --- */
	particle->rotation_velocity = p->rotation_enabled ?
		lf_fx_min_max_evaluate(&p->rotation, t, fp->lerp[3]) * (gfloat)(180.0 / G_PI) * fp->spin :
		0.0f;
}

static void
lf_fx_modules_apply(
	LrgParticleForce *force,
	LrgParticle      *particle,
	gfloat            delta_time
){
	LfFxModules *self;
	FxParticle *fp;
	gfloat g;
	gfloat t;

	self = LF_FX_MODULES(force);
	fp = (FxParticle *)g_hash_table_lookup(self->particles, particle);
	if (fp == NULL)
		return;
	t = particle->max_life > 0.0f ? particle->age / particle->max_life : 1.0f;

	/* gravity gathers into the start velocity (Unity integrates it) */
	g = lf_fx_min_max_evaluate(&self->p->gravity, t, fp->lerp[2]) * LF_PARTICLE_FX_GRAVITY;
	fp->velocity[1] -= g * delta_time;
	modules_apply(self->p, fp, particle, t);
}

static void
lf_fx_modules_finalize(GObject *object)
{
	LfFxModules *self;

	self = LF_FX_MODULES(object);
	g_hash_table_unref(self->particles);
	G_OBJECT_CLASS(lf_fx_modules_parent_class)->finalize(object);
}

static void
lf_fx_modules_class_init(LfFxModulesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_fx_modules_finalize;
	LRG_PARTICLE_FORCE_CLASS(klass)->apply = lf_fx_modules_apply;
}

static void
lf_fx_modules_init(LfFxModules *self)
{
	self->particles = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	/* g_object_new zeroes the struct; 0 would paint every particle black */
	self->light[0] = 1.0f;
	self->light[1] = 1.0f;
	self->light[2] = 1.0f;
}

/* ------------------------------------------------------------------ */
/* LfFxEmitter: one placement, Unity's shape module                   */
/* ------------------------------------------------------------------ */

static gfloat
rand01(LfFxEmitter *e)
{
	return (gfloat)g_rand_double(e->rand);
}

/* a uniformly random unit vector */
static void
random_unit(
	LfFxEmitter *e,
	gfloat      *out
){
	gfloat z;
	gfloat phi;
	gfloat r;

	z = rand01(e) * 2.0f - 1.0f;
	phi = rand01(e) * 2.0f * (gfloat)G_PI;
	r = sqrtf(MAX(0.0f, 1.0f - z * z));
	out[0] = r * cosf(phi);
	out[1] = r * sinf(phi);
	out[2] = z;
}

/*
 * shape_sample:
 * A start position and direction on the shape, in the shape's own
 * Unity space (before the shape's position, rotation and scale).
 */
static void
shape_sample(
	LfFxEmitter *e,
	gfloat      *pos,
	gfloat      *dir
){
	const LfParticleFxParams *p;
	gfloat inner;
	gfloat f;
	gfloat phi;
	gfloat u[3];

	p = e->p;
	pos[0] = pos[1] = pos[2] = 0.0f;
	dir[0] = 0.0f;
	dir[1] = 0.0f;
	dir[2] = 1.0f;
	inner = 1.0f - CLAMP(p->radius_thickness, 0.0f, 1.0f);
	phi = rand01(e) * CLAMP(p->arc, 0.0f, 360.0f) * (gfloat)(G_PI / 180.0);

	switch (p->shape) {
	case LF_FX_SHAPE_SPHERE:
	case LF_FX_SHAPE_HEMISPHERE: {
		gfloat d;

		random_unit(e, u);
		if (p->shape == LF_FX_SHAPE_HEMISPHERE)
			u[2] = fabsf(u[2]);
		/* uniform in the shell between inner and the radius */
		d = p->radius * cbrtf(inner * inner * inner + (1.0f - inner * inner * inner) * rand01(e));
		pos[0] = u[0] * d;
		pos[1] = u[1] * d;
		pos[2] = u[2] * d;
		memcpy(dir, u, sizeof(u));
		break;
	}
	case LF_FX_SHAPE_CONE: {
		gfloat angle;

		/* a point of the base disc (area-uniform between inner and the
		 * radius); the direction leans out by the angle times how far
		 * out the point is (straight up at the centre) */
		f = sqrtf(inner * inner + (1.0f - inner * inner) * rand01(e));
		if (p->radius <= 1e-5f)
			f = sqrtf(rand01(e));
		pos[0] = cosf(phi) * f * p->radius;
		pos[1] = sinf(phi) * f * p->radius;
		angle = CLAMP(p->angle, 0.0f, 90.0f) * (gfloat)(G_PI / 180.0) * f;
		dir[0] = cosf(phi) * sinf(angle);
		dir[1] = sinf(phi) * sinf(angle);
		dir[2] = cosf(angle);
		break;
	}
	case LF_FX_SHAPE_BOX:
		pos[0] = rand01(e) - 0.5f;
		pos[1] = rand01(e) - 0.5f;
		pos[2] = rand01(e) - 0.5f;
		break;
	case LF_FX_SHAPE_CIRCLE:
		f = sqrtf(inner * inner + (1.0f - inner * inner) * rand01(e));
		pos[0] = cosf(phi) * f * p->radius;
		pos[1] = sinf(phi) * f * p->radius;
		dir[0] = cosf(phi);
		dir[1] = sinf(phi);
		dir[2] = 0.0f;
		break;
	case LF_FX_SHAPE_EDGE:
		pos[0] = (rand01(e) * 2.0f - 1.0f) * p->radius;
		dir[0] = 0.0f;
		dir[1] = 1.0f;
		dir[2] = 0.0f;
		break;
	case LF_FX_SHAPE_POINT:
	default:
		break;
	}

	/* --- randomDirectionAmount and sphericalDirectionAmount --- */
	if (p->spherical_direction > 0.0f) {
		gfloat len;
		guint k;

		len = sqrtf(pos[0] * pos[0] + pos[1] * pos[1] + pos[2] * pos[2]);
		if (len > 1e-6f)
			for (k = 0; k < 3; k++)
				dir[k] += (pos[k] / len - dir[k]) * CLAMP(p->spherical_direction, 0.0f, 1.0f);
	}
	if (p->random_direction > 0.0f) {
		guint k;

		random_unit(e, u);
		for (k = 0; k < 3; k++)
			dir[k] += (u[k] - dir[k]) * CLAMP(p->random_direction, 0.0f, 1.0f);
	}
}

static void
lf_fx_emitter_emit(
	LrgParticleEmitter *emitter,
	LrgParticle        *particle
){
	LfFxEmitter *self;
	const LfParticleFxParams *p;
	FxParticle *fp;
	gfloat local[3];
	gfloat dir[3];
	gfloat world[3];
	gfloat engine_dir[3];
	gfloat lifetime;
	gfloat speed;
	gfloat system_t;
	gfloat r;
	guint k;

	self = LF_FX_EMITTER(emitter);
	p = self->p;
	system_t = p->duration > 0.0f ? fmodf(self->clock, p->duration) / p->duration : 0.0f;

	/* --- where: the shape, through the placement --- */
	shape_sample(self, local, dir);
	for (k = 0; k < 3; k++)
		world[k] = self->origin[k] + self->axes[k] * local[0] + self->axes[3 + k] * local[1] +
		           self->axes[6 + k] * local[2];
	emitter_direction(self, dir, engine_dir);

	/* --- the start values --- */
	lifetime = MAX(lf_fx_min_max_evaluate(&p->start_lifetime, system_t, rand01(self)), 0.01f);
	speed = lf_fx_min_max_evaluate(&p->start_speed, system_t, rand01(self));
	lrg_particle_spawn(particle, world[0], world[1], world[2], lifetime);

	fp = (FxParticle *)g_hash_table_lookup(self->modules->particles, particle);
	if (fp == NULL) {
		fp = g_new0(FxParticle, 1);
		g_hash_table_insert(self->modules->particles, particle, fp);
	}
	fp->emitter = self;
	fp->start_size = lf_fx_min_max_evaluate(&p->start_size, system_t, rand01(self));
	lf_fx_min_max_gradient_evaluate(&p->start_color, system_t, rand01(self), fp->start_color);
	for (k = 0; k < 4; k++)
		fp->lerp[k] = rand01(self);
	for (k = 0; k < 3; k++)
		fp->velocity[k] = engine_dir[k] * speed;
	r = rand01(self);
	fp->spin = r < CLAMP(p->flip_rotation, 0.0f, 1.0f) ? -1.0f : 1.0f;
	particle->rotation = lf_fx_min_max_evaluate(&p->start_rotation, system_t, rand01(self)) *
	                     (gfloat)(180.0 / G_PI) * fp->spin;

	/* drawn right away with the modules' values at age 0 */
	modules_apply(p, fp, particle, 0.0f);
}

static void
lf_fx_emitter_update(
	LrgParticleEmitter *emitter,
	gfloat              delta_time
){
	LfFxEmitter *self;

	self = LF_FX_EMITTER(emitter);
	self->clock += delta_time;
	LRG_PARTICLE_EMITTER_CLASS(lf_fx_emitter_parent_class)->update(emitter, delta_time);
}

static void
lf_fx_emitter_finalize(GObject *object)
{
	LfFxEmitter *self;

	self = LF_FX_EMITTER(object);
	g_clear_pointer(&self->rand, g_rand_free);
	G_OBJECT_CLASS(lf_fx_emitter_parent_class)->finalize(object);
}

static void
lf_fx_emitter_class_init(LfFxEmitterClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_fx_emitter_finalize;
	LRG_PARTICLE_EMITTER_CLASS(klass)->emit = lf_fx_emitter_emit;
	LRG_PARTICLE_EMITTER_CLASS(klass)->update = lf_fx_emitter_update;
}

static void
lf_fx_emitter_init(LfFxEmitter *self)
{
	self->fade = 1.0f;
}

/* ------------------------------------------------------------------ */
/* the set                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
	LfParticleFxDef              *def;
	LrgParticleSystem            *system;     /* made at the first step */
	LfFxModules                  *modules;
	GPtrArray                    *emitters;   /* LfFxEmitter*, referenced */
	guint                         pooled;     /* emitters the system was made for */
	gboolean                      prewarmed;
	gfloat                        clock;      /* seconds of simulation */
	LrgParticleBillboardRenderer *renderer;   /* made at the first draw */
	gboolean                      textured;
} FxSystem;

struct _LfParticleFxSet {
	GPtrArray   *systems;   /* FxSystem* */
	GPtrArray   *emitters;  /* LfFxEmitter*, borrowed: every placement in order */
	guint        active;
	GrlCamera3D *camera;    /* the draw's eye */
	gfloat       light[3];  /* copied onto each system's modules */
};

static void
fx_system_free(gpointer data)
{
	FxSystem *s;

	s = (FxSystem *)data;
	g_clear_object(&s->system);
	g_clear_object(&s->modules);
	g_ptr_array_unref(s->emitters);
	g_clear_object(&s->renderer);
	lf_particle_fx_def_unref(s->def);
	g_free(s);
}

LfParticleFxSet *
lf_particle_fx_set_new(void)
{
	LfParticleFxSet *self;

	self = g_new0(LfParticleFxSet, 1);
	self->systems = g_ptr_array_new_with_free_func(fx_system_free);
	self->emitters = g_ptr_array_new();
	/* g_new0 would leave the tint black and every particle unlit */
	self->light[0] = 1.0f;
	self->light[1] = 1.0f;
	self->light[2] = 1.0f;
	return self;
}

void
lf_particle_fx_set_free(LfParticleFxSet *self)
{
	if (self == NULL)
		return;
	g_ptr_array_unref(self->emitters);
	g_ptr_array_unref(self->systems);
	g_clear_object(&self->camera);
	g_free(self);
}

/* the system of @def, made on demand */
static FxSystem *
system_for(
	LfParticleFxSet *self,
	LfParticleFxDef *def
){
	FxSystem *s;
	guint i;

	for (i = 0; i < self->systems->len; i++) {
		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		if (s->def == def)
			return s;
	}
	s = g_new0(FxSystem, 1);
	s->def = lf_particle_fx_def_ref(def);
	s->modules = (LfFxModules *)g_object_new(LF_TYPE_FX_MODULES, NULL);
	s->modules->p = &def->params;
	s->modules->light[0] = self->light[0];
	s->modules->light[1] = self->light[1];
	s->modules->light[2] = self->light[2];
	s->emitters = g_ptr_array_new_with_free_func(g_object_unref);
	g_ptr_array_add(self->systems, s);
	return s;
}

/* a 3x3 rotation of Unity Euler degrees (Quaternion.Euler: Z, then X, then Y), columns */
static void
euler_matrix(
	const gfloat *degrees,
	gfloat       *m
){
	LfTransform t;
	const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
	guint c;
	guint r;

	lf_transform_unity_trs(zero, degrees, NULL, &t);
	for (c = 0; c < 3; c++)
		for (r = 0; r < 3; r++)
			m[c * 3 + r] = t.m[c * 4 + r];
}

guint
lf_particle_fx_set_add(
	LfParticleFxSet   *self,
	LfParticleFxDef   *def,
	const LfTransform *engine,
	guint64            seed
){
	const LfParticleFxParams *p;
	LfFxEmitter *e;
	FxSystem *s;
	gfloat shape_turn[9];
	gfloat node[16];
	gfloat origin_u[3];
	gfloat local[3];
	guint32 seed32;
	guint c;
	guint k;

	g_return_val_if_fail(self != NULL, 0);
	g_return_val_if_fail(def != NULL, 0);
	g_return_val_if_fail(engine != NULL, 0);

	p = &def->params;
	s = system_for(self, def);
	e = (LfFxEmitter *)g_object_new(LF_TYPE_FX_EMITTER, NULL);
	e->p = p;
	e->modules = s->modules;
	seed32 = (guint32)(seed ^ (seed >> 32));
	e->rand = g_rand_new_with_seed(seed32 != 0 ? seed32 : 0x5eedu);

	/*
	 * The emitter's frame: the prefab node's Unity matrix with the shape
	 * module's position and rotation, a Unity point u of it going to the
	 * engine as engine * (u.x, u.y, -u.z): the prefab's Daggerfall units
	 * (40 per Unity unit, Y down) scaled into the engine (1/40, Y up,
	 * Z flipped) leave only the Z flip.
	 */
	memcpy(node, def->matrix, sizeof(node));
	euler_matrix(p->shape_rotation, shape_turn);
	for (k = 0; k < 3; k++)
		origin_u[k] = node[12 + k] + node[k] * p->shape_position[0] + node[4 + k] * p->shape_position[1] +
		              node[8 + k] * p->shape_position[2];
	local[0] = origin_u[0];
	local[1] = origin_u[1];
	local[2] = -origin_u[2];
	lf_transform_apply(engine, local, e->origin);
	for (c = 0; c < 3; c++) {
		gfloat axis_u[3];
		gfloat tip[3];
		gfloat end[3];
		gfloat len;

		/* the shape's axis c through the node, scaled by the shape's scale */
		for (k = 0; k < 3; k++)
			axis_u[k] = node[k] * shape_turn[c * 3 + 0] + node[4 + k] * shape_turn[c * 3 + 1] +
			            node[8 + k] * shape_turn[c * 3 + 2];
		tip[0] = origin_u[0] + axis_u[0] * p->shape_scale[c];
		tip[1] = origin_u[1] + axis_u[1] * p->shape_scale[c];
		tip[2] = -(origin_u[2] + axis_u[2] * p->shape_scale[c]);
		lf_transform_apply(engine, tip, end);
		for (k = 0; k < 3; k++)
			e->axes[c * 3 + k] = end[k] - e->origin[k];
		len = sqrtf(e->axes[c * 3] * e->axes[c * 3] + e->axes[c * 3 + 1] * e->axes[c * 3 + 1] +
		            e->axes[c * 3 + 2] * e->axes[c * 3 + 2]);
		for (k = 0; k < 3; k++)
			e->turn[c * 3 + k] = len > 1e-9f ? e->axes[c * 3 + k] / len : (c == k ? 1.0f : 0.0f);
	}

	lrg_particle_emitter_set_emission_rate(LRG_PARTICLE_EMITTER(e),
	                                       p->emission_enabled ?
	                                       MAX(lf_fx_min_max_evaluate(&p->rate, 0.0f, 1.0f), 0.0f) : 0.0f);
	lrg_particle_emitter_set_enabled(LRG_PARTICLE_EMITTER(e), FALSE);
	g_ptr_array_add(s->emitters, e);
	g_ptr_array_add(self->emitters, e);
	return self->emitters->len - 1;
}

/* the pool a system needs: every emitter's steady population, padded */
static guint
pool_size(FxSystem *s)
{
	const LfParticleFxParams *p;
	gfloat rate;
	gfloat life;
	guint each;

	p = &s->def->params;
	rate = MAX(MAX(p->rate.scalar, p->rate.min_scalar), 0.0f);
	life = MAX(MAX(p->start_lifetime.scalar, p->start_lifetime.min_scalar), 0.01f);
	each = (guint)ceilf(rate * life * 1.25f) + 4u;
	each = MIN(each, MAX(p->max_particles, 1u));
	return MIN(MAX(each * s->emitters->len, 1u), MAX_POOL);
}

/* (re)makes the system when emitters came since it was made */
static void
ensure_system(FxSystem *s)
{
	const LfParticleFxParams *p;
	guint i;

	if (s->system != NULL && s->pooled == s->emitters->len)
		return;
	p = &s->def->params;
	g_clear_object(&s->system);
	g_hash_table_remove_all(s->modules->particles);
	s->system = lrg_particle_system_new(pool_size(s));
	lrg_particle_system_set_blend_mode(s->system, p->additive ? LRG_PARTICLE_BLEND_ADDITIVE
	                                                          : LRG_PARTICLE_BLEND_ALPHA);
	lrg_particle_system_set_time_scale(s->system, MAX(p->simulation_speed, 0.0f));
	for (i = 0; i < s->emitters->len; i++)
		lrg_particle_system_add_emitter(s->system, LRG_PARTICLE_EMITTER(g_ptr_array_index(s->emitters, i)));
	lrg_particle_system_add_force(s->system, LRG_PARTICLE_FORCE(s->modules));
	lrg_particle_system_play(s->system);
	s->pooled = s->emitters->len;
	s->prewarmed = FALSE;
	s->clock = 0.0f;
}

/* which emitters emit: inside @cull of @eye, after the start delay, and
 * within the duration of a system that does not loop */
static guint
cull_emitters(
	FxSystem     *s,
	const gfloat *eye,
	gfloat        cull
){
	const LfParticleFxParams *p;
	gboolean running;
	guint active;
	guint i;

	p = &s->def->params;
	running = s->clock >= p->start_delay &&
	          (p->looping || s->clock < p->start_delay + MAX(p->duration, 0.0f));
	active = 0;
	for (i = 0; i < s->emitters->len; i++) {
		LfFxEmitter *e;
		gfloat d;
		gfloat edge;

		e = (LfFxEmitter *)g_ptr_array_index(s->emitters, i);
		if (eye != NULL) {
			d = sqrtf((e->origin[0] - eye[0]) * (e->origin[0] - eye[0]) +
			          (e->origin[1] - eye[1]) * (e->origin[1] - eye[1]) +
			          (e->origin[2] - eye[2]) * (e->origin[2] - eye[2]));
		} else {
			d = 0.0f;
		}
		e->near = d <= cull && !e->off;
		/* the last fifth fades (smoothstep), so nothing pops at the edge;
		 * an emitter switched off shows none of its particles at once */
		edge = cull * 0.8f;
		if (e->off) {
			e->fade = 0.0f;
		} else if (d <= edge) {
			e->fade = 1.0f;
		} else if (d >= cull) {
			e->fade = 0.0f;
		} else {
			gfloat x;

			x = (d - edge) / (cull - edge);
			e->fade = 1.0f - x * x * (3.0f - 2.0f * x);
		}
		lrg_particle_emitter_set_enabled(LRG_PARTICLE_EMITTER(e), e->near && running);
		if (e->near)
			active++;
	}
	return active;
}

void
lf_particle_fx_set_step(
	LfParticleFxSet *self,
	gfloat           delta,
	const gfloat    *eye,
	gfloat           cull
){
	guint i;

	g_return_if_fail(self != NULL);

	if (!isfinite(delta) || delta < 0.0f)
		return;
	self->active = 0;
	for (i = 0; i < self->systems->len; i++) {
		const LfParticleFxParams *p;
		FxSystem *s;
		gfloat left;
		gfloat speed;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		p = &s->def->params;
		ensure_system(s);
		speed = MAX(p->simulation_speed, 0.0f);

		/* prewarm: as though one whole duration had played */
		if (!s->prewarmed) {
			s->prewarmed = TRUE;
			if (p->prewarm && p->looping && speed > 0.0f) {
				guint steps;
				guint n;

				(void)cull_emitters(s, eye, cull);
				steps = (guint)ceilf(MAX(p->duration, 0.0f) / PREWARM_STEP);
				steps = MIN(steps, PREWARM_MAX_STEPS);
				for (n = 0; n < steps; n++)
					lrg_particle_system_update(s->system, PREWARM_STEP / speed);
			}
		}

		/* the step itself, in pieces short enough to integrate */
		left = delta;
		while (left > 0.0f) {
			gfloat dt;

			dt = MIN(left, LF_PARTICLE_FX_MAX_STEP);
			(void)cull_emitters(s, eye, cull);
			lrg_particle_system_update(s->system, dt);
			s->clock += dt * speed;
			left -= dt;
		}
		self->active += cull_emitters(s, eye, cull);
	}
}

void
lf_particle_fx_set_draw(
	LfParticleFxSet *self,
	LfAssets        *assets,
	const gfloat    *eye
){
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	for (i = 0; i < self->systems->len; i++) {
		FxSystem *s;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		if (s->system == NULL || lrg_particle_system_get_active_count(s->system) == 0)
			continue;
		if (s->renderer == NULL) {
			s->renderer = lrg_particle_billboard_renderer_new();
			if (s->def->params.sheet_enabled)
				lrg_particle_billboard_renderer_set_frames(s->renderer, MAX(s->def->params.tiles_x, 1u),
				                                           MAX(s->def->params.tiles_y, 1u), 0.0f);
		}
		if (!s->textured) {
			s->textured = TRUE;
			if (s->def->image != NULL) {
				g_autoptr(GError) error = NULL;
				GrlTexture *texture;

				texture = lf_assets_get_image_texture(assets, s->def->texture_key, s->def->image,
				                                      FALSE, &error);
				if (texture != NULL)
					lrg_particle_billboard_renderer_set_texture(s->renderer, texture);
				else
					g_warning("particles %s: %s; drawn as dots", s->def->name, error->message);
			}
		}
		if (self->camera == NULL)
			self->camera = grl_camera3d_new();
		grl_camera3d_set_position_xyz(self->camera, eye[0], eye[1], eye[2]);
		lrg_particle_billboard_renderer_draw(s->renderer, s->system, self->camera);
	}
}

void
lf_particle_fx_set_release_gpu(LfParticleFxSet *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < self->systems->len; i++) {
		FxSystem *s;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		if (s->renderer != NULL)
			lrg_particle_billboard_renderer_release_gpu(s->renderer);
		/* the texture belongs to the assets' cache, dropped with it */
		g_clear_object(&s->renderer);
		s->textured = FALSE;
	}
}

guint
lf_particle_fx_set_get_emitter_count(LfParticleFxSet *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->emitters->len;
}

guint
lf_particle_fx_set_get_system_count(LfParticleFxSet *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->systems->len;
}

guint
lf_particle_fx_set_get_active_emitter_count(LfParticleFxSet *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->active;
}

guint
lf_particle_fx_set_get_particle_count(LfParticleFxSet *self)
{
	guint n;
	guint i;

	g_return_val_if_fail(self != NULL, 0);
	n = 0;
	for (i = 0; i < self->systems->len; i++) {
		FxSystem *s;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		if (s->system != NULL)
			n += lrg_particle_system_get_active_count(s->system);
	}
	return n;
}

typedef struct {
	LfFxModules *modules;
	LfFxEmitter *emitter;
	guint        count;
} CountCtx;

static void
count_emitter(
	const LrgParticle *particle,
	gpointer           user_data
){
	CountCtx *ctx;
	FxParticle *fp;

	ctx = (CountCtx *)user_data;
	fp = (FxParticle *)g_hash_table_lookup(ctx->modules->particles, particle);
	if (fp != NULL && fp->emitter == ctx->emitter)
		ctx->count++;
}

gboolean
lf_particle_fx_set_get_emitter(
	LfParticleFxSet *self,
	guint            index,
	gfloat          *position,
	guint           *n_particles
){
	LfFxEmitter *e;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	if (index >= self->emitters->len)
		return FALSE;
	e = (LfFxEmitter *)g_ptr_array_index(self->emitters, index);
	if (position != NULL)
		memcpy(position, e->origin, sizeof(e->origin));
	if (n_particles != NULL) {
		*n_particles = 0;
		for (i = 0; i < self->systems->len; i++) {
			FxSystem *s;
			CountCtx ctx;

			s = (FxSystem *)g_ptr_array_index(self->systems, i);
			if (s->modules != e->modules || s->system == NULL)
				continue;
			ctx.modules = s->modules;
			ctx.emitter = e;
			ctx.count = 0;
			lrg_particle_system_foreach_active(s->system, count_emitter, &ctx);
			*n_particles = ctx.count;
		}
	}
	return TRUE;
}

void
lf_particle_fx_set_set_emitter_on(
	LfParticleFxSet *self,
	guint            index,
	gboolean         on
){
	g_return_if_fail(self != NULL);
	if (index >= self->emitters->len)
		return;
	((LfFxEmitter *)g_ptr_array_index(self->emitters, index))->off = !on;
}

gboolean
lf_particle_fx_set_get_emitter_on(
	LfParticleFxSet *self,
	guint            index
){
	g_return_val_if_fail(self != NULL, FALSE);
	if (index >= self->emitters->len)
		return FALSE;
	return !((LfFxEmitter *)g_ptr_array_index(self->emitters, index))->off;
}

void
lf_particle_fx_set_set_light(
	LfParticleFxSet *self,
	const gfloat    *rgb
){
	guint i;
	guint k;

	g_return_if_fail(self != NULL);
	g_return_if_fail(rgb != NULL);

	for (k = 0; k < 3; k++)
		self->light[k] = rgb[k];
	for (i = 0; i < self->systems->len; i++) {
		FxSystem *s;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		for (k = 0; k < 3; k++)
			s->modules->light[k] = rgb[k];
	}
}

void
lf_particle_fx_set_foreach(
	LfParticleFxSet *self,
	LrgParticleFunc  func,
	gpointer         user_data
){
	guint i;

	g_return_if_fail(self != NULL);
	g_return_if_fail(func != NULL);

	for (i = 0; i < self->systems->len; i++) {
		FxSystem *s;

		s = (FxSystem *)g_ptr_array_index(self->systems, i);
		if (s->system != NULL)
			lrg_particle_system_foreach_active(s->system, func, user_data);
	}
}
