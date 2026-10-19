/*
 * lf-mw-effects-private.h - Morrowind NIF controllers and particle systems
 * at run time (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of a NIF that move without a skeleton: a shape's UV scroll
 * (NiUVController), its visibility (NiVisController on it or a node above
 * it), its material's alpha and colour (NiAlphaController,
 * NiMaterialColorController), its morph targets (NiGeomMorpherController)
 * and particle systems (NiParticleSystemController with its grow / fade,
 * gravity and colour modifiers).  The mesh builder (lf-mw-mesh.c) gathers
 * them per shape while it walks the scene graph; the actor evaluates them
 * each frame.  Everything is in the mesh's root space.  Written from the
 * NIF 4.0.0.2 layouts and the controllers' documented behaviour; no code
 * of any NIF library is used.  Not installed and not introspected.
 */

#ifndef LF_MW_EFFECTS_PRIVATE_H
#define LF_MW_EFFECTS_PRIVATE_H

#include "librefall.h"
#include "mw/lf-mw-nif-private.h"

G_BEGIN_DECLS

/* the timing of one NiTimeController */
typedef struct {
	gfloat  frequency;
	gfloat  phase;
	gfloat  start;
	gfloat  stop;
	guint   cycle;     /* 0 loop, 1 reverse (ping-pong), 2 clamp */
	gboolean active;
} LfMwTiming;

/*
 * lf_mw_timing_from_block:
 * A controller block's timing (flags bits 1 .. 2 the cycle, bit 3 active).
 */
void
lf_mw_timing_from_block(
	const NifBlock *controller,
	LfMwTiming     *out
);

/*
 * lf_mw_timing_apply:
 * The controller's own time at scene time @t: phase + frequency x t
 * folded into start .. stop by the cycle (an inactive controller holds
 * start).
 */
gfloat
lf_mw_timing_apply(
	const LfMwTiming *timing,
	gfloat            t
);

/* what a shape's controllers make of it at one moment */
typedef struct {
	gboolean visible;
	gfloat   alpha;          /* multiplies the material's alpha */
	gboolean has_color;
	gfloat   color[3];       /* the material colour the controller drives */
	gboolean has_uv;
	gfloat   uv_offset[2];
	gfloat   uv_scale[2];    /* tiling */
} LfMwShapeState;

typedef struct _LfMwShapeControls LfMwShapeControls;

/*
 * lf_mw_shape_controls_new:
 * The controllers of the shape block @shape: those on it (UV, morph,
 * visibility), on its material property block @material (alpha, colour;
 * -1 for none) and the NiVisControllers of the nodes above it
 * (@vis_nodes, @n_vis node blocks).  @world is the shape's placement
 * (column-major, 16 floats): morph targets are taken into root space
 * with it.  NULL when the shape has none.
 */
LfMwShapeControls *
lf_mw_shape_controls_new(
	LfMwNif      *nif,
	gint          shape,
	gint          material,
	const gint   *vis_nodes,
	guint         n_vis,
	const gfloat *world
);

void
lf_mw_shape_controls_free(LfMwShapeControls *self);

/* evaluates the controllers at scene time @t */
void
lf_mw_shape_controls_eval(
	const LfMwShapeControls *self,
	gfloat                   t,
	LfMwShapeState          *out
);

/* how many vertices the morph targets move (0: no morph) */
guint
lf_mw_shape_controls_get_morph_vertices(const LfMwShapeControls *self);

/*
 * lf_mw_shape_controls_morph:
 * The shape's root-space positions at scene time @t: the base target plus
 * every other target times its weight then (NiGeomMorpherController),
 * into @out (3 floats per vertex, lf_mw_shape_controls_get_morph_vertices()
 * of them).  FALSE without a morph.
 */
gboolean
lf_mw_shape_controls_morph(
	const LfMwShapeControls *self,
	gfloat                   t,
	gfloat                  *out
);

/* --- particle systems --- */

typedef struct _LfMwParticleSystem LfMwParticleSystem;

/*
 * lf_mw_particle_system_new:
 * The particle system of the particle geometry block @particles: its
 * NiParticleSystemController's emitter (found on the block's controller
 * chain), the modifiers it chains, the texture and blending of @texture /
 * @additive, the particles' space (@world, the geometry's placement) and
 * the emitter node's placement (@emitter_world; NULL: the geometry's).
 * NULL when the block has no particle controller.
 */
LfMwParticleSystem *
lf_mw_particle_system_new(
	LfMwNif      *nif,
	gint          particles,
	const gfloat *world,
	const gfloat *emitter_world,
	const gchar  *texture,
	gboolean      additive
);

void
lf_mw_particle_system_free(LfMwParticleSystem *self);

const gchar *
lf_mw_particle_system_get_texture(const LfMwParticleSystem *self);

gboolean
lf_mw_particle_system_is_additive(const LfMwParticleSystem *self);

/* the most particles alive at once (the controller's count) */
guint
lf_mw_particle_system_get_max(const LfMwParticleSystem *self);

/* one live particle, root space */
typedef struct {
	gfloat position[3];
	gfloat velocity[3];
	gfloat age;
	gfloat lifetime;
	gfloat size;
	gfloat color[4];
} LfMwParticle;

typedef struct _LfMwParticles LfMwParticles;

/* a running instance of @system (a stable @seed for its randomness) */
LfMwParticles *
lf_mw_particles_new(
	const LfMwParticleSystem *system,
	guint32                   seed
);

void
lf_mw_particles_free(LfMwParticles *self);

/*
 * lf_mw_particles_advance:
 * Runs the system on by @delta seconds of scene time: births between the
 * emitter's start and stop at its birth rate (or its count over a
 * lifetime), at random in the emitter's box, flying off at the speed and
 * the declination / planar angles (with their variations) about the
 * emitter's axis; gravity pulls them, they grow and fade, take the colour
 * modifier's colour by the share of their life gone, and die at their
 * lifetime.
 */
void
lf_mw_particles_advance(
	LfMwParticles *self,
	gfloat         delta
);

/* the live particles (transfer none, valid until the next advance) */
const LfMwParticle *
lf_mw_particles_get(
	LfMwParticles *self,
	guint         *out_count
);

/* the scene time the system has run */
gfloat
lf_mw_particles_get_time(LfMwParticles *self);

/* --- what LfMwMesh keeps of them --- */

/* a submesh's controllers (transfer none), NULL when it has none */
const LfMwShapeControls *
lf_mw_mesh_get_submesh_controls(
	LfMwMesh *self,
	guint     index
);

/* the mesh's particle systems (visible particle geometry with a controller) */
guint
lf_mw_mesh_get_particle_system_count(LfMwMesh *self);

const LfMwParticleSystem *
lf_mw_mesh_get_particle_system(
	LfMwMesh *self,
	guint     index
);

G_END_DECLS

#endif /* LF_MW_EFFECTS_PRIVATE_H */
