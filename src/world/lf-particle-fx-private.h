/*
 * lf-particle-fx-private.h - Unity particle systems of mod prefabs, on libregnum's particles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The pack-gaps unit.  A Daggerfall Unity mod prefab may carry a Unity
 * ParticleSystem (the RMB Resource Pack's chimney smoke 52990 / 52991,
 * World of Daggerfall's FX_Smoke).  The prefab reader
 * (mod/lf-dfmod-prefab.c) reads the subset of its modules the installed
 * packs use into an #LfParticleFxParams; the model registry hangs one
 * #LfParticleFxDef per particle system on the prefab's #LfMesh
 * (lf_mesh_get_particles()); every scene that places the mesh
 * (lf_scene_geometry_add_static_mesh()) adds an emitter to its
 * #LfParticleFxSet, which simulates them on libregnum's #LrgParticleSystem
 * (one system per definition and scene, every placement an emitter of
 * it, so a town's chimneys draw in one call) and draws them with
 * #LrgParticleBillboardRenderer.  Emitters farther than the cull
 * distance from the eye stop emitting and fade; every emitter draws its
 * random numbers from its own seeded generator, so a run with fixed
 * steps is the same every time.  See docs/mods/models.org, "Particle
 * systems".  Not installed and not introspected.
 */

#ifndef LF_PARTICLE_FX_PRIVATE_H
#define LF_PARTICLE_FX_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the most keys a curve or a gradient keeps (Unity gradients have 8) */
#define LF_PARTICLE_FX_MAX_KEYS (16)

/* metres from the eye beyond which an emitter stops emitting; its last
 * fifth fades the particles out so nothing pops */
#define LF_PARTICLE_FX_CULL_DISTANCE (220.0f)

/* the longest step a scene's particles take at once (a scene drawn again
 * after a pause catches up at most this much) */
#define LF_PARTICLE_FX_MAX_STEP (0.1f)

/* Unity's Physics.gravity, metres per second squared, downwards */
#define LF_PARTICLE_FX_GRAVITY (9.81f)

/* AnimationCurve: Hermite keys, Unity's (time, value, in, out slope) */
typedef struct {
	gfloat time;
	gfloat value;
	gfloat in_slope;
	gfloat out_slope;
} LfFxKey;

typedef struct {
	LfFxKey keys[LF_PARTICLE_FX_MAX_KEYS];
	guint   n_keys;
} LfFxCurve;

/* ParticleSystemCurveMode, as serialized in minMaxState */
typedef enum {
	LF_FX_CURVE_CONSTANT = 0,
	LF_FX_CURVE_CURVE = 1,
	LF_FX_CURVE_TWO_CURVES = 2,
	LF_FX_CURVE_TWO_CONSTANTS = 3
} LfFxCurveMode;

/* MinMaxCurve: @scalar is the constant or the curves' multiplier */
typedef struct {
	LfFxCurveMode mode;
	gfloat        scalar;
	gfloat        min_scalar;
	LfFxCurve     max_curve;
	LfFxCurve     min_curve;
} LfFxMinMax;

/* Gradient: colour keys (rgb) and alpha keys, times 0 .. 1 */
typedef struct {
	gfloat   color[LF_PARTICLE_FX_MAX_KEYS][3];
	gfloat   ctime[LF_PARTICLE_FX_MAX_KEYS];
	gfloat   alpha[LF_PARTICLE_FX_MAX_KEYS];
	gfloat   atime[LF_PARTICLE_FX_MAX_KEYS];
	guint    n_color;
	guint    n_alpha;
	gboolean fixed;    /* GradientMode.Fixed: steps instead of blends */
} LfFxGradient;

/* ParticleSystemGradientMode, as serialized in minMaxState */
typedef enum {
	LF_FX_GRADIENT_COLOR = 0,
	LF_FX_GRADIENT_GRADIENT = 1,
	LF_FX_GRADIENT_TWO_COLORS = 2,
	LF_FX_GRADIENT_TWO_GRADIENTS = 3,
	LF_FX_GRADIENT_RANDOM_COLOR = 4
} LfFxGradientMode;

typedef struct {
	LfFxGradientMode mode;
	gfloat           min_color[4];
	gfloat           max_color[4];
	LfFxGradient     min_gradient;
	LfFxGradient     max_gradient;
} LfFxMinMaxGradient;

/* the emission shapes librefall places particles on */
typedef enum {
	LF_FX_SHAPE_POINT = 0,   /* the shape module off, or a shape not ported */
	LF_FX_SHAPE_SPHERE,
	LF_FX_SHAPE_HEMISPHERE,
	LF_FX_SHAPE_CONE,
	LF_FX_SHAPE_BOX,
	LF_FX_SHAPE_CIRCLE,
	LF_FX_SHAPE_EDGE
} LfFxShape;

/*
 * LfParticleFxParams:
 * What librefall simulates of one Unity ParticleSystem and its renderer,
 * in Unity's units (metres, seconds, radians, degrees where Unity
 * serializes degrees) and Unity's axes (the emitter's local +Z is the
 * cone's axis).  Times of the over-lifetime modules are the particle's
 * normalized age.
 */
typedef struct {
	/* main module */
	gfloat             duration;
	gboolean           looping;
	gboolean           prewarm;
	gfloat             start_delay;
	gfloat             simulation_speed;
	gboolean           world_space;
	guint              max_particles;
	LfFxMinMax         start_lifetime;
	LfFxMinMax         start_speed;
	LfFxMinMax         start_size;
	LfFxMinMax         start_rotation;   /* radians */
	LfFxMinMaxGradient start_color;
	LfFxMinMax         gravity;          /* gravityModifier */
	gfloat             flip_rotation;    /* randomizeRotationDirection, 0 .. 1 */
	/* emission */
	gboolean           emission_enabled;
	LfFxMinMax         rate;             /* rateOverTime, per second */
	/* shape */
	LfFxShape          shape;
	gint               unity_shape;      /* the serialized type, for logs */
	gfloat             angle;            /* cone half angle, degrees */
	gfloat             radius;
	gfloat             radius_thickness; /* 0 the surface .. 1 the volume */
	gfloat             arc;              /* degrees */
	gfloat             length;
	gfloat             shape_position[3];
	gfloat             shape_rotation[3]; /* degrees, Unity's Euler order Z, X, Y */
	gfloat             shape_scale[3];
	gfloat             random_direction;
	gfloat             spherical_direction;
	/* over lifetime */
	gboolean           size_enabled;
	LfFxMinMax         size;
	gboolean           color_enabled;
	LfFxMinMaxGradient color;
	gboolean           velocity_enabled;
	LfFxMinMax         velocity[3];
	gboolean           velocity_world;
	LfFxMinMax         speed_modifier;
	gboolean           rotation_enabled;
	LfFxMinMax         rotation;         /* radians per second */
	/* texture sheet animation (UVModule, whole sheet over the lifetime) */
	gboolean           sheet_enabled;
	guint              tiles_x;
	guint              tiles_y;
	/* renderer and material */
	gint               render_mode;      /* ParticleSystemRenderMode; 0 billboard */
	gboolean           additive;         /* the material adds instead of blending */
	gboolean           color_hue;        /* _ColorMode Color: the particle colour's hue and
	                                      * saturation over the texture's brightness */
	gfloat             tint[4];          /* the material's _Color or _TintColor */
	/* what the reader left out (module names, for the logs; nullable) */
	gchar             *skipped;
} LfParticleFxParams;

/* the defaults of a new ParticleSystem (Unity's own) */
void lf_particle_fx_params_init(LfParticleFxParams *params);
void lf_particle_fx_params_clear(LfParticleFxParams *params);

/* MinMaxCurve.Evaluate(t, lerp) with @lerp the particle's random 0 .. 1 */
gfloat lf_fx_min_max_evaluate(const LfFxMinMax *curve, gfloat t, gfloat lerp);

/* AnimationCurve.Evaluate(t): Hermite between keys, clamped at the ends */
gfloat lf_fx_curve_evaluate(const LfFxCurve *curve, gfloat t);

/* Gradient.Evaluate(t) into @rgba */
void lf_fx_gradient_evaluate(const LfFxGradient *gradient, gfloat t, gfloat *rgba);

/* MinMaxGradient.Evaluate(t, lerp) into @rgba */
void lf_fx_min_max_gradient_evaluate(const LfFxMinMaxGradient *gradient, gfloat t, gfloat lerp,
                                     gfloat *rgba);

/*
 * LfParticleFxDef:
 * One particle system of a prefab: its parameters, where it sits in
 * the prefab (@matrix, column-major, the prefab root's Unity space, as
 * the prefab's mesh parts) and its texture (@image, referenced and
 * nullable: without one the particles draw as soft dots; @texture_key
 * keys the GPU texture, lf_assets_get_image_texture()).  Immutable once
 * made; shared by every placement of the prefab.
 */
typedef struct {
	gint               ref_count;
	LfParticleFxParams params;
	gfloat             matrix[16];
	GrlImage          *image;
	gchar             *texture_key;
	gchar             *name;
} LfParticleFxDef;

/* a new definition holding @params (taken: the caller's copy is cleared) */
LfParticleFxDef *lf_particle_fx_def_new(LfParticleFxParams *params, const gfloat *matrix,
                                        GrlImage *image, const gchar *texture_key,
                                        const gchar *name);
LfParticleFxDef *lf_particle_fx_def_ref(LfParticleFxDef *def);
void             lf_particle_fx_def_unref(LfParticleFxDef *def);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfParticleFxDef, lf_particle_fx_def_unref)

/*
 * LfParticleFxSet:
 * A scene's particle emitters.  Plain structure, owned by the scene.
 */
typedef struct _LfParticleFxSet LfParticleFxSet;

LfParticleFxSet *lf_particle_fx_set_new(void);
void             lf_particle_fx_set_free(LfParticleFxSet *self);

/*
 * lf_particle_fx_set_add:
 * One placement of @def: the prefab placed by @engine (Daggerfall model
 * units to engine space, as the builders place the mesh), its random
 * numbers seeded from @seed.  Returns the emitter's index.
 */
guint
lf_particle_fx_set_add(
	LfParticleFxSet   *self,
	LfParticleFxDef   *def,
	const LfTransform *engine,
	guint64            seed
);

/*
 * lf_particle_fx_set_step:
 * Advances every system by @delta seconds (split into steps of at most
 * LF_PARTICLE_FX_MAX_STEP), emitters within @cull of @eye emitting (the
 * first step of a system with prewarm simulates one duration first).
 * Headless.
 */
void
lf_particle_fx_set_step(
	LfParticleFxSet *self,
	gfloat           delta,
	const gfloat    *eye,
	gfloat           cull
);

/*
 * lf_particle_fx_set_draw:
 * Draws every system with particles from @eye (inside the 3D camera and
 * whatever matrix the caller pushed; @eye in the same frame), one draw
 * per definition.  Needs a window.
 */
void
lf_particle_fx_set_draw(
	LfParticleFxSet *self,
	LfAssets        *assets,
	const gfloat    *eye
);

/* frees the renderers' GPU objects while the context still exists */
void lf_particle_fx_set_release_gpu(LfParticleFxSet *self);

guint lf_particle_fx_set_get_emitter_count(LfParticleFxSet *self);
guint lf_particle_fx_set_get_system_count(LfParticleFxSet *self);
/* emitters that emitted in the last step (inside the cull distance) */
guint lf_particle_fx_set_get_active_emitter_count(LfParticleFxSet *self);
guint lf_particle_fx_set_get_particle_count(LfParticleFxSet *self);

/*
 * lf_particle_fx_set_get_emitter:
 * Emitter @index's engine position and the particles it has alive.
 * Returns FALSE past the last.
 */
gboolean
lf_particle_fx_set_get_emitter(
	LfParticleFxSet *self,
	guint            index,
	gfloat          *position,
	guint           *n_particles
);

/*
 * lf_particle_fx_set_set_emitter_on:
 * pack-behaviours: switches emitter @index off (it stops emitting and its
 * live particles stop drawing at once, as past the cull distance) or on
 * again (DisableOutsideWinter's smoke out of winter).  Emitters start on.
 */
void     lf_particle_fx_set_set_emitter_on(LfParticleFxSet *self, guint index, gboolean on);
gboolean lf_particle_fx_set_get_emitter_on(LfParticleFxSet *self, guint index);

/*
 * lf_particle_fx_set_set_light:
 * Multiplies every particle's RGB by @rgb (the scene's ambient, with a
 * share of the fog when fog is on).  1, 1, 1 until set, which is full
 * bright.  Particles already alive take it on the next step.
 */
void lf_particle_fx_set_set_light(LfParticleFxSet *self, const gfloat *rgb);

/*
 * lf_particle_fx_set_foreach:
 * Calls @func with every live particle (headless checks: positions,
 * sizes, colours).
 */
void
lf_particle_fx_set_foreach(
	LfParticleFxSet *self,
	LrgParticleFunc  func,
	gpointer         user_data
);

G_END_DECLS

#endif /* LF_PARTICLE_FX_PRIVATE_H */
