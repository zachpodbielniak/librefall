/*
 * lf-mw-effects.c - Morrowind NIF controllers and particle systems at run
 * time (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-mw-effects-private.h.  The controllers' key groups are shared
 * with the parsed NIF (referenced arrays), so a shape's controls stay
 * valid after the NIF is gone; morph targets are copied into root space
 * once.
 */

#include "librefall.h"
#include "mw/lf-mw-effects-private.h"

#include <math.h>
#include <string.h>

#define MAX_VIS (8u)

/* --- timing --- */

void
lf_mw_timing_from_block(
	const NifBlock *controller,
	LfMwTiming     *out
){
	g_return_if_fail(controller != NULL && out != NULL);

	out->frequency = isfinite(controller->frequency) ? controller->frequency : 1.0f;
	out->phase = isfinite(controller->phase) ? controller->phase : 0.0f;
	out->start = isfinite(controller->start_time) ? controller->start_time : 0.0f;
	out->stop = isfinite(controller->stop_time) ? controller->stop_time : out->start;
	if (out->stop < out->start)
		out->stop = out->start;
	out->cycle = (controller->flags >> 1) & 3u;
	out->active = (controller->flags & 0x8u) != 0;
}

gfloat
lf_mw_timing_apply(
	const LfMwTiming *timing,
	gfloat            t
){
	gfloat span;
	gfloat local;

	g_return_val_if_fail(timing != NULL, 0.0f);

	if (!timing->active)
		return timing->start;
	span = timing->stop - timing->start;
	local = timing->phase + timing->frequency * t;
	if (span <= 0.0f)
		return timing->start;
	switch (timing->cycle) {
	case 2:   /* clamp */
		return CLAMP(local, timing->start, timing->stop);
	case 1: { /* reverse: there and back */
		gfloat u = fmodf(local - timing->start, 2.0f * span);

		if (u < 0.0f)
			u += 2.0f * span;
		return timing->start + (u <= span ? u : 2.0f * span - u);
	}
	default: { /* loop */
		gfloat u = fmodf(local - timing->start, span);

		if (u < 0.0f)
			u += span;
		return timing->start + u;
	}
	}
}

/* a key group sharing the NIF's keys */
static void
group_ref(
	NifKeyGroup       *to,
	const NifKeyGroup *from
){
	to->interpolation = from->interpolation;
	to->keys = from->keys != NULL ? g_array_ref(from->keys) : NULL;
}

static void
group_unref(NifKeyGroup *group)
{
	g_clear_pointer(&group->keys, g_array_unref);
}

/* --- shape controls --- */

typedef struct {
	LfMwTiming timing;
	GArray    *keys;     /* NifVisKey */
} VisTrack;

struct _LfMwShapeControls {
	gboolean     has_uv;
	LfMwTiming   uv_timing;
	NifKeyGroup  uv[4];

	gboolean     has_alpha;
	LfMwTiming   alpha_timing;
	NifKeyGroup  alpha;

	gboolean     has_color;
	LfMwTiming   color_timing;
	NifKeyGroup  color;

	guint        n_vis;
	VisTrack     vis[MAX_VIS];

	LfMwTiming   morph_timing;
	guint        n_morphs;
	guint        morph_vertices;
	NifKeyGroup *weights;      /* per target */
	gfloat      *targets;      /* per target, 3 per vertex: root space for target 0,
	                            * rotated offsets for the others */
};

/* the first controller of @type_name on the chain from @first */
static const NifBlock *
find_controller(
	LfMwNif     *nif,
	gint32       first,
	const gchar *type_name
){
	guint guard;

	for (guard = 0; first >= 0 && guard < 64; guard++) {
		const NifBlock *c = lf_mw_nif_peek_block(nif, (guint)first);

		if (c->kind != NIF_KIND_CONTROLLER)
			return NULL;
		if (g_strcmp0(c->type_name, type_name) == 0)
			return c;
		first = c->next_controller;
	}
	return NULL;
}

/* the data block a controller points at, when it is @kind with keys */
static const NifBlock *
data_of(
	LfMwNif        *nif,
	const NifBlock *controller
){
	if (controller == NULL || controller->data < 0)
		return NULL;
	return lf_mw_nif_peek_block(nif, (guint)controller->data);
}

LfMwShapeControls *
lf_mw_shape_controls_new(
	LfMwNif      *nif,
	gint          shape,
	gint          material,
	const gint   *vis_nodes,
	guint         n_vis,
	const gfloat *world
){
	LfMwShapeControls *self;
	const NifBlock *b;
	const NifBlock *c;
	const NifBlock *d;
	gboolean any;
	guint i;

	g_return_val_if_fail(nif != NULL && shape >= 0 && world != NULL, NULL);

	self = g_new0(LfMwShapeControls, 1);
	any = FALSE;
	b = lf_mw_nif_peek_block(nif, (guint)shape);

	/* UV scroll and tiling */
	c = find_controller(nif, b->controller, "NiUVController");
	d = data_of(nif, c);
	if (d != NULL && d->uv_groups != NULL) {
		self->has_uv = TRUE;
		lf_mw_timing_from_block(c, &self->uv_timing);
		for (i = 0; i < 4; i++)
			group_ref(&self->uv[i], &d->uv_groups[i]);
		any = TRUE;
	}

	/* visibility: the shape's own, then the nodes' above it */
	c = find_controller(nif, b->controller, "NiVisController");
	d = data_of(nif, c);
	if (d != NULL && d->vis_keys != NULL && self->n_vis < MAX_VIS) {
		lf_mw_timing_from_block(c, &self->vis[self->n_vis].timing);
		self->vis[self->n_vis].keys = g_array_ref(d->vis_keys);
		self->n_vis++;
	}
	for (i = 0; vis_nodes != NULL && i < n_vis && self->n_vis < MAX_VIS; i++) {
		const NifBlock *node = lf_mw_nif_peek_block(nif, (guint)vis_nodes[i]);

		c = find_controller(nif, node->controller, "NiVisController");
		d = data_of(nif, c);
		if (d != NULL && d->vis_keys != NULL) {
			lf_mw_timing_from_block(c, &self->vis[self->n_vis].timing);
			self->vis[self->n_vis].keys = g_array_ref(d->vis_keys);
			self->n_vis++;
		}
	}
	any = any || self->n_vis > 0;

	/* the material's alpha and colour */
	if (material >= 0) {
		const NifBlock *m = lf_mw_nif_peek_block(nif, (guint)material);

		c = find_controller(nif, m->controller, "NiAlphaController");
		d = data_of(nif, c);
		if (d != NULL && d->float_keys != NULL && d->key_comps == 1) {
			self->has_alpha = TRUE;
			lf_mw_timing_from_block(c, &self->alpha_timing);
			group_ref(&self->alpha, d->float_keys);
			any = TRUE;
		}
		c = find_controller(nif, m->controller, "NiMaterialColorController");
		d = data_of(nif, c);
		if (d != NULL && d->float_keys != NULL && d->key_comps >= 3) {
			self->has_color = TRUE;
			lf_mw_timing_from_block(c, &self->color_timing);
			group_ref(&self->color, d->float_keys);
			any = TRUE;
		}
	}

	/* morph targets, the base into root space, the others rotated */
	c = find_controller(nif, b->controller, "NiGeomMorpherController");
	d = data_of(nif, c);
	if (d != NULL && d->morphs != NULL && d->n_morphs > 0 && d->morph_vertices > 0 &&
	    b->data >= 0 && lf_mw_nif_peek_block(nif, (guint)b->data)->geom != NULL &&
	    lf_mw_nif_peek_block(nif, (guint)b->data)->geom->n_vertices == d->morph_vertices) {
		guint m;
		guint v;

		lf_mw_timing_from_block(c, &self->morph_timing);
		self->n_morphs = d->n_morphs;
		self->morph_vertices = d->morph_vertices;
		self->weights = g_new0(NifKeyGroup, d->n_morphs);
		self->targets = g_new(gfloat, (gsize)d->n_morphs * d->morph_vertices * 3);
		for (m = 0; m < d->n_morphs; m++) {
			group_ref(&self->weights[m], &d->morphs[m].weights);
			for (v = 0; v < d->morph_vertices; v++) {
				const gfloat *p = d->morphs[m].offsets + (gsize)v * 3;
				gfloat *o = self->targets + ((gsize)m * d->morph_vertices + v) * 3;

				o[0] = world[0] * p[0] + world[4] * p[1] + world[8] * p[2];
				o[1] = world[1] * p[0] + world[5] * p[1] + world[9] * p[2];
				o[2] = world[2] * p[0] + world[6] * p[1] + world[10] * p[2];
				if (m == 0) {
					o[0] += world[12];
					o[1] += world[13];
					o[2] += world[14];
				}
			}
		}
		any = TRUE;
	}

	if (!any) {
		lf_mw_shape_controls_free(self);
		return NULL;
	}
	return self;
}

void
lf_mw_shape_controls_free(LfMwShapeControls *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < 4; i++)
		group_unref(&self->uv[i]);
	group_unref(&self->alpha);
	group_unref(&self->color);
	for (i = 0; i < self->n_vis; i++)
		g_clear_pointer(&self->vis[i].keys, g_array_unref);
	for (i = 0; i < self->n_morphs; i++)
		group_unref(&self->weights[i]);
	g_free(self->weights);
	g_free(self->targets);
	g_free(self);
}

/* the visibility of a track at its own time: the last key at or before it */
static gboolean
vis_at(
	const VisTrack *track,
	gfloat          t
){
	gboolean visible;
	guint i;

	if (track->keys == NULL || track->keys->len == 0)
		return TRUE;
	visible = g_array_index(track->keys, NifVisKey, 0).visible;
	for (i = 0; i < track->keys->len; i++) {
		const NifVisKey *k = &g_array_index(track->keys, NifVisKey, i);

		if (k->time > t)
			break;
		visible = k->visible;
	}
	return visible;
}

void
lf_mw_shape_controls_eval(
	const LfMwShapeControls *self,
	gfloat                   t,
	LfMwShapeState          *out
){
	guint i;

	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof *out);
	out->visible = TRUE;
	out->alpha = 1.0f;
	out->uv_scale[0] = out->uv_scale[1] = 1.0f;
	if (self == NULL)
		return;

	for (i = 0; i < self->n_vis; i++)
		out->visible = out->visible &&
		               vis_at(&self->vis[i], lf_mw_timing_apply(&self->vis[i].timing, t));
	if (self->has_uv) {
		gfloat local = lf_mw_timing_apply(&self->uv_timing, t);
		gfloat v[4] = { 0.0f, 0.0f, 1.0f, 1.0f };

		for (i = 0; i < 4; i++)
			(void)lf_mw_key_group_sample(&self->uv[i], 1, local, &v[i]);
		out->has_uv = TRUE;
		out->uv_offset[0] = v[0];
		out->uv_offset[1] = v[1];
		out->uv_scale[0] = v[2];
		out->uv_scale[1] = v[3];
	}
	if (self->has_alpha) {
		gfloat a = 1.0f;

		(void)lf_mw_key_group_sample(&self->alpha, 1, lf_mw_timing_apply(&self->alpha_timing, t), &a);
		out->alpha = CLAMP(a, 0.0f, 1.0f);
	}
	if (self->has_color) {
		gfloat c[4] = { 1.0f, 1.0f, 1.0f, 1.0f };

		if (lf_mw_key_group_sample(&self->color, 3, lf_mw_timing_apply(&self->color_timing, t), c)) {
			out->has_color = TRUE;
			for (i = 0; i < 3; i++)
				out->color[i] = CLAMP(c[i], 0.0f, 1.0f);
		}
	}
}

guint
lf_mw_shape_controls_get_morph_vertices(const LfMwShapeControls *self)
{
	return self != NULL ? self->morph_vertices : 0;
}

gboolean
lf_mw_shape_controls_morph(
	const LfMwShapeControls *self,
	gfloat                   t,
	gfloat                  *out
){
	gfloat local;
	guint m;
	gsize n;
	gsize k;

	g_return_val_if_fail(out != NULL, FALSE);

	if (self == NULL || self->n_morphs == 0)
		return FALSE;
	n = (gsize)self->morph_vertices * 3;
	memcpy(out, self->targets, n * sizeof(gfloat));
	local = lf_mw_timing_apply(&self->morph_timing, t);
	/* target 0 is the base; the others add by their weight */
	for (m = 1; m < self->n_morphs; m++) {
		gfloat w = 0.0f;
		const gfloat *offsets = self->targets + (gsize)m * n;

		if (!lf_mw_key_group_sample(&self->weights[m], 1, local, &w) || w == 0.0f)
			continue;
		for (k = 0; k < n; k++)
			out[k] += w * offsets[k];
	}
	return TRUE;
}

/* --- particle systems --- */

struct _LfMwParticleSystem {
	NifEmitter   emitter;
	LfMwTiming   timing;
	gfloat       world[16];
	gfloat       emitter_world[16];
	gchar       *texture;
	gboolean     additive;
	gboolean     has_grow_fade;
	gfloat       grow;
	gfloat       fade;
	gboolean     has_gravity;
	gfloat       gravity_force;
	guint        gravity_type;     /* 0 point, 1 planar */
	gfloat       gravity_position[3];
	gfloat       gravity_direction[3];
	gboolean     has_color;
	NifKeyGroup  color;
};

LfMwParticleSystem *
lf_mw_particle_system_new(
	LfMwNif      *nif,
	gint          particles,
	const gfloat *world,
	const gfloat *emitter_world,
	const gchar  *texture,
	gboolean      additive
){
	LfMwParticleSystem *self;
	const NifBlock *b;
	const NifBlock *c;
	gint32 modifier;
	guint guard;

	g_return_val_if_fail(nif != NULL && particles >= 0 && world != NULL, NULL);

	b = lf_mw_nif_peek_block(nif, (guint)particles);
	c = find_controller(nif, b->controller, "NiParticleSystemController");
	if (c == NULL)
		c = find_controller(nif, b->controller, "NiBSPArrayController");
	if (c == NULL || c->emitter == NULL)
		return NULL;

	self = g_new0(LfMwParticleSystem, 1);
	self->emitter = *c->emitter;
	lf_mw_timing_from_block(c, &self->timing);
	memcpy(self->world, world, sizeof self->world);
	memcpy(self->emitter_world, emitter_world != NULL ? emitter_world : world,
	       sizeof self->emitter_world);
	self->texture = g_strdup(texture);
	self->additive = additive;

	/* the modifier chain: grow / fade, gravity, colour */
	modifier = c->emitter->modifier;
	for (guard = 0; modifier >= 0 && guard < 32; guard++) {
		const NifBlock *m = lf_mw_nif_peek_block(nif, (guint)modifier);

		if (g_strcmp0(m->type_name, "NiParticleGrowFade") == 0) {
			self->has_grow_fade = TRUE;
			self->grow = MAX(m->modifier[0], 0.0f);
			self->fade = MAX(m->modifier[1], 0.0f);
		} else if (g_strcmp0(m->type_name, "NiGravity") == 0) {
			guint k;

			self->has_gravity = TRUE;
			self->gravity_force = m->modifier[1];
			self->gravity_type = (guint)m->modifier[2];
			/* into root space with the particles' placement */
			for (k = 0; k < 3; k++) {
				self->gravity_position[k] = world[k] * m->modifier[3] + world[4 + k] * m->modifier[4] +
				                            world[8 + k] * m->modifier[5] + world[12 + k];
				self->gravity_direction[k] = world[k] * m->modifier[6] + world[4 + k] * m->modifier[7] +
				                             world[8 + k] * m->modifier[8];
			}
		} else if (g_strcmp0(m->type_name, "NiParticleColorModifier") == 0 && m->data >= 0) {
			const NifBlock *d = lf_mw_nif_peek_block(nif, (guint)m->data);

			if (d->float_keys != NULL && d->key_comps == 4) {
				self->has_color = TRUE;
				group_ref(&self->color, d->float_keys);
			}
		}
		modifier = m->next_extra;
	}
	return self;
}

void
lf_mw_particle_system_free(LfMwParticleSystem *self)
{
	if (self == NULL)
		return;
	group_unref(&self->color);
	g_free(self->texture);
	g_free(self);
}

const gchar *
lf_mw_particle_system_get_texture(const LfMwParticleSystem *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->texture;
}

gboolean
lf_mw_particle_system_is_additive(const LfMwParticleSystem *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->additive;
}

guint
lf_mw_particle_system_get_max(const LfMwParticleSystem *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->emitter.max_particles;
}

struct _LfMwParticles {
	const LfMwParticleSystem *system;
	GRand    *rand;
	GArray   *live;     /* LfMwParticle */
	gfloat    time;
	gfloat    owed;     /* births due but not yet made */
};

LfMwParticles *
lf_mw_particles_new(
	const LfMwParticleSystem *system,
	guint32                   seed
){
	LfMwParticles *self;

	g_return_val_if_fail(system != NULL, NULL);

	self = g_new0(LfMwParticles, 1);
	self->system = system;
	self->rand = g_rand_new_with_seed(seed);
	self->live = g_array_new(FALSE, TRUE, sizeof(LfMwParticle));
	return self;
}

void
lf_mw_particles_free(LfMwParticles *self)
{
	if (self == NULL)
		return;
	g_rand_free(self->rand);
	g_array_unref(self->live);
	g_free(self);
}

/* a value about @base, @variation wide (half either side) */
static gfloat
vary(
	GRand  *rand,
	gfloat  base,
	gfloat  variation
){
	return base + variation * ((gfloat)g_rand_double(rand) - 0.5f);
}

/* a new particle: in the emitter's box, flying off at the emitter's
 * angles about its +Z axis */
static void
spawn(LfMwParticles *self)
{
	const LfMwParticleSystem *s = self->system;
	const NifEmitter *e = &s->emitter;
	const gfloat *m = s->emitter_world;
	LfMwParticle p;
	gfloat local[3];
	gfloat dir[3];
	gfloat dec;
	gfloat plan;
	gfloat speed;
	gfloat len;
	guint k;

	memset(&p, 0, sizeof p);
	for (k = 0; k < 3; k++)
		local[k] = e->emitter_dimensions[k] * ((gfloat)g_rand_double(self->rand) - 0.5f);
	for (k = 0; k < 3; k++)
		p.position[k] = m[k] * local[0] + m[4 + k] * local[1] + m[8 + k] * local[2] + m[12 + k];

	dec = vary(self->rand, e->declination, e->declination_variation);
	plan = vary(self->rand, e->planar_angle, e->planar_angle_variation);
	local[0] = sinf(dec) * cosf(plan);
	local[1] = sinf(dec) * sinf(plan);
	local[2] = cosf(dec);
	for (k = 0; k < 3; k++)
		dir[k] = m[k] * local[0] + m[4 + k] * local[1] + m[8 + k] * local[2];
	len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	speed = MAX(vary(self->rand, e->speed, e->speed_variation), 0.0f);
	for (k = 0; k < 3; k++)
		p.velocity[k] = len > 1e-6f ? dir[k] / len * speed : 0.0f;

	p.lifetime = MAX(vary(self->rand, e->lifetime, e->lifetime_variation), 0.05f);
	p.size = MAX(e->initial_size, 0.0f);
	memcpy(p.color, e->initial_color, sizeof p.color);
	g_array_append_val(self->live, p);
}

void
lf_mw_particles_advance(
	LfMwParticles *self,
	gfloat         delta
){
	const LfMwParticleSystem *s;
	const NifEmitter *e;
	gfloat local;
	guint i;

	g_return_if_fail(self != NULL);

	if (!(delta > 0.0f))
		return;
	s = self->system;
	e = &s->emitter;
	delta = MIN(delta, 0.25f);
	self->time += delta;

	/* the living: age, move, pull, grow, fade, colour; the dead go */
	for (i = 0; i < self->live->len;) {
		LfMwParticle *p = &g_array_index(self->live, LfMwParticle, i);
		guint k;

		p->age += delta;
		if (p->age >= p->lifetime) {
			g_array_remove_index_fast(self->live, i);
			continue;
		}
		if (s->has_gravity) {
			if (s->gravity_type == 1) {
				for (k = 0; k < 3; k++)
					p->velocity[k] += s->gravity_direction[k] * s->gravity_force * delta;
			} else {
				gfloat to[3];
				gfloat d;

				for (k = 0; k < 3; k++)
					to[k] = s->gravity_position[k] - p->position[k];
				d = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
				if (d > 1e-4f)
					for (k = 0; k < 3; k++)
						p->velocity[k] += to[k] / d * s->gravity_force * delta;
			}
		}
		for (k = 0; k < 3; k++)
			p->position[k] += p->velocity[k] * delta;
		p->size = MAX(e->initial_size, 0.0f);
		if (s->has_grow_fade) {
			if (s->grow > 0.0f && p->age < s->grow)
				p->size *= p->age / s->grow;
			if (s->fade > 0.0f && p->lifetime - p->age < s->fade)
				p->size *= (p->lifetime - p->age) / s->fade;
		}
		if (s->has_color)
			(void)lf_mw_key_group_sample(&s->color, 4, p->age / p->lifetime, p->color);
		i++;
	}

	/* births inside the emitter's window of the controller's time */
	local = lf_mw_timing_apply(&s->timing, self->time);
	if (local >= e->emit_start && local <= MAX(e->emit_stop, e->emit_start)) {
		gfloat rate;

		rate = e->use_birth_rate ? e->birth_rate
		       : (e->lifetime > 0.0f ? (gfloat)e->max_particles / e->lifetime : 0.0f);
		self->owed += MAX(rate, 0.0f) * delta;
		while (self->owed >= 1.0f) {
			self->owed -= 1.0f;
			if (self->live->len < MAX(e->max_particles, 1u))
				spawn(self);
		}
	} else {
		self->owed = 0.0f;
	}
}

const LfMwParticle *
lf_mw_particles_get(
	LfMwParticles *self,
	guint         *out_count
){
	g_return_val_if_fail(self != NULL, NULL);

	if (out_count != NULL)
		*out_count = self->live->len;
	return (const LfMwParticle *)self->live->data;
}

gfloat
lf_mw_particles_get_time(LfMwParticles *self)
{
	g_return_val_if_fail(self != NULL, 0.0f);
	return self->time;
}
