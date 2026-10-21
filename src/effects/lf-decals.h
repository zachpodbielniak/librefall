/*
 * lf-decals.h - blood decals where sprays land on walls and floors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5, `video.blood-decals`): a capped pool of surface decals.
 * A hit sprays rays from the target's chest away from the attacker and
 * down; where they meet the space's collision geometry a decal lies on
 * the surface, ages, fades and is dropped (or evicted, oldest first, at
 * the cap).  Presentation only: decals are not saved.  See
 * docs/combat/blood-decals.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_DECALS_H
#define LF_DECALS_H

#include <glib-object.h>

#include "lf-types.h"
#include "physics/lf-collision-world.h"

G_BEGIN_DECLS

/**
 * LF_DECALS_DEFAULT_CAP:
 *
 * Decals kept at once by default; the oldest goes when another lands.
 */
#define LF_DECALS_DEFAULT_CAP (96)

/**
 * LF_DECALS_LIFETIME:
 *
 * Seconds a decal lasts, its fade included.
 */
#define LF_DECALS_LIFETIME (120.0f)

/**
 * LF_DECALS_FADE:
 *
 * The last seconds of a decal's life, over which it fades out.
 */
#define LF_DECALS_FADE (20.0f)

/**
 * LF_DECALS_SPRAY_REACH:
 *
 * Metres a spray ray travels before it is lost.
 */
#define LF_DECALS_SPRAY_REACH (2.5f)

/**
 * LF_DECALS_BLOOD_FALL_REACH:
 *
 * Metres the upward ceiling ray of =video.blood-fall= travels. Longer
 * than a spray: a room's ceiling is often above %LF_DECALS_SPRAY_REACH.
 */
#define LF_DECALS_BLOOD_FALL_REACH (6.0f)

/**
 * LF_DECALS_CHEST_HEIGHT:
 *
 * Metres above the target's feet a hit's spray starts.
 */
#define LF_DECALS_CHEST_HEIGHT (1.1f)

/**
 * LF_DECALS_SURFACE_OFFSET:
 *
 * Metres a decal is lifted off its surface along the normal (no depth
 * fighting).
 */
#define LF_DECALS_SURFACE_OFFSET (0.012f)

/**
 * LF_DECALS_DRAW_DISTANCE:
 *
 * Decals farther than this from the eye are not drawn, metres.
 */
#define LF_DECALS_DRAW_DISTANCE (48.0f)

/**
 * LfDecal:
 * @position: (array fixed-size=3): the centre on the surface, engine space
 * @normal: (array fixed-size=3): the surface's unit normal
 * @size: the splat's radius, metres
 * @rotation: its turn about the normal, radians
 * @age: seconds since it landed
 * @lifetime: seconds it lasts (%LF_DECALS_LIFETIME)
 * @seed: the splat's shape (its droplets)
 * @kind: what the hit threw, an #LfImpactKind value (0 blood, 1 bone
 *   dust, 2 scorch from sparks); picks the splat's colour
 *
 * One decal.  Plain value type.
 */
typedef struct {
	gfloat   position[3];
	gfloat   normal[3];
	gfloat   size;
	gfloat   rotation;
	gfloat   age;
	gfloat   lifetime;
	guint32  seed;
	gint     kind;
} LfDecal;

#define LF_TYPE_DECALS (lf_decals_get_type())

G_DECLARE_FINAL_TYPE(LfDecals, lf_decals, LF, DECALS, GObject)

/**
 * LfDecals:
 *
 * The blood decals of the active space.  lf_decals_attach() follows a
 * session: with `video.blood-decals` on, every spray the combat feel
 * throws (#LfCombatFeel::impact, `combat.impact-sprays`: blood, bone dust
 * or sparks, from the target's chest away from the attacker) leaves its
 * marks, and while that option is off every %LF_HOOK_DAMAGE_APPLIED
 * (late) sprays blood by itself (lf_decals_spray() from the chest, away
 * from the attacker); %LF_HOOK_SPACE_CHANGED clears the pool and
 * #LfWorld::origin-shifted moves it.  #LfGame ages them every frame and
 * draws them in the 3D pass (lf_decals_draw()).
 */

/**
 * lf_decals_new:
 * @config: the configuration (`video.blood-decals`)
 *
 * Returns: (transfer full): an empty pool of %LF_DECALS_DEFAULT_CAP
 */
LfDecals *
lf_decals_new(LfConfig *config);

/**
 * lf_decals_attach:
 * @self: an #LfDecals
 * @session: (nullable): the session whose hits spray, %NULL to detach
 *
 * Connects to @session's hooks and world (see #LfDecals), replacing an
 * earlier session; clears the pool.  @session keeps a reference to
 * @self until the next attach (lf_decals_get_for_session()).
 */
void
lf_decals_attach(
	LfDecals  *self,
	LfSession *session
);

/**
 * lf_decals_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the decals attached to @session
 *   (lf_decals_attach(); the session keeps a reference while attached)
 */
LfDecals *
lf_decals_get_for_session(LfSession *session);

/**
 * lf_decals_set_cap:
 * @self: an #LfDecals
 * @cap: decals kept at once (at least 1); extra ones go, oldest first
 */
void
lf_decals_set_cap(
	LfDecals *self,
	guint     cap
);

/**
 * lf_decals_get_cap:
 * @self: an #LfDecals
 *
 * Returns: the cap
 */
guint
lf_decals_get_cap(LfDecals *self);

/**
 * lf_decals_add:
 * @self: an #LfDecals
 * @position: (array fixed-size=3): the surface point
 * @normal: (array fixed-size=3): the surface normal (normalized here)
 * @size: radius in metres (clamped to 0.05 .. 2)
 * @seed: the shape
 *
 * Adds a decal lifted %LF_DECALS_SURFACE_OFFSET off the surface; at the
 * cap the oldest decal goes first.
 *
 * Returns: %FALSE (nothing added) for a non-finite position or a zero
 *   or non-finite normal
 */
gboolean
lf_decals_add(
	LfDecals     *self,
	const gfloat *position,
	const gfloat *normal,
	gfloat        size,
	guint32       seed
);

/**
 * lf_decals_add_kind:
 * @self: an #LfDecals
 * @position: (array fixed-size=3): the point on the surface
 * @normal: (array fixed-size=3): the surface normal
 * @size: the radius, metres (clamped to 0.05 .. 2)
 * @seed: the splat's shape
 * @kind: an #LfImpactKind value: the colour (out of range counts as blood)
 *
 * lf_decals_add() for a given kind of spray.
 *
 * Returns: %FALSE (nothing added) for a non-finite position or a zero
 *   or non-finite normal
 */
gboolean
lf_decals_add_kind(
	LfDecals     *self,
	const gfloat *position,
	const gfloat *normal,
	gfloat        size,
	guint32       seed,
	gint          kind
);

/**
 * lf_decals_spray_kind:
 * @self: an #LfDecals
 * @collision: the space's collision world
 * @origin: (array fixed-size=3): where the spray leaves
 * @direction: (array fixed-size=3) (nullable): where it flies
 * @seed: the spray's randomness
 * @kind: an #LfImpactKind value (the decals' colour)
 *
 * lf_decals_spray() of a given kind: what combat.impact-sprays threw
 * (blood, bone dust, sparks) leaves its own mark.
 *
 * Returns: the decals added
 */
guint
lf_decals_spray_kind(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	guint32           seed,
	gint              kind
);

/**
 * lf_decals_blood_fall:
 * @self: an #LfDecals
 * @collision: the space's collision world
 * @origin: (array fixed-size=3): the chest the blood leaves
 * @damage: the blow before it was capped by the health left
 * @remaining: health before the blow
 * @seed: the splat's randomness
 *
 * The blood =video.blood-decals= does not already draw (M23): one
 * floor pool whose radius grows with @damage, a ceiling hit with a
 * smaller drip on the floor under it, and extra floor pools when
 * @damage is greater than @remaining. Generated geometry only; no
 * texture is loaded. =lf_decals_spray()= is not called.
 *
 * Returns: the decals added
 */
guint
lf_decals_blood_fall(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	gint              damage,
	gint              remaining,
	guint32           seed
);

/**
 * lf_decals_spray:
 * @self: an #LfDecals
 * @collision: the space's collision world
 * @origin: (array fixed-size=3): where the blood leaves (a chest)
 * @direction: (array fixed-size=3): where it flies (need not be unit
 *   length; zero sprays only down)
 * @seed: the spray's randomness (deterministic for a seed)
 *
 * Casts up to five rays within %LF_DECALS_SPRAY_REACH: along
 * @direction, two spread to its sides and slightly down, one steeply
 * down along it, and one straight down; each hit adds a decal whose size
 * grows with the distance travelled.  Works whatever `video.blood-decals`
 * says (the option gates the hook only).
 *
 * Returns: the decals added
 */
guint
lf_decals_spray(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	guint32           seed
);

/**
 * lf_decals_update:
 * @self: an #LfDecals
 * @dt: seconds (negative and non-finite values count as 0)
 *
 * Ages every decal and drops those past their lifetime.
 */
void
lf_decals_update(
	LfDecals *self,
	gfloat    dt
);

/**
 * lf_decals_translate:
 * @self: an #LfDecals
 * @offset: (array fixed-size=3): added to every position (a floating
 *   origin shift)
 */
void
lf_decals_translate(
	LfDecals     *self,
	const gfloat *offset
);

/**
 * lf_decals_clear:
 * @self: an #LfDecals
 */
void
lf_decals_clear(LfDecals *self);

/**
 * lf_decals_get_count:
 * @self: an #LfDecals
 *
 * Returns: decals in the pool
 */
guint
lf_decals_get_count(LfDecals *self);

/**
 * lf_decals_get_decal:
 * @self: an #LfDecals
 * @index: below lf_decals_get_count(), oldest first
 * @out_decal: (out caller-allocates): the decal
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_decals_get_decal(
	LfDecals *self,
	guint     index,
	LfDecal  *out_decal
);

/**
 * lf_decals_get_alpha:
 * @decal: a decal
 *
 * Returns: its opacity: 1 until the last %LF_DECALS_FADE seconds, then
 *   falling to 0 at its lifetime
 */
gfloat
lf_decals_get_alpha(const LfDecal *decal);

/**
 * lf_decals_get_sprays:
 * @self: an #LfDecals
 *
 * Returns: hits that sprayed since the attach (with the option on)
 */
guint
lf_decals_get_sprays(LfDecals *self);

/**
 * lf_decals_set_shade:
 * @self: an #LfDecals
 * @shade: how lit the space is, 0 .. 1 (the splats draw unlit, so
 *   #LfGame passes the ambient light's brightness; clamped to 0.15 .. 1)
 */
void
lf_decals_set_shade(
	LfDecals *self,
	gfloat    shade
);

/**
 * lf_decals_draw:
 * @self: an #LfDecals
 * @eye: (array fixed-size=3): the camera position
 *
 * Presentation, inside the 3D pass: every decal within
 * %LF_DECALS_DRAW_DISTANCE as a dark red splat (an irregular disc and a
 * few droplets from its seed) on its surface, faded by its age.
 */
void
lf_decals_draw(
	LfDecals     *self,
	const gfloat *eye
);

G_END_DECLS

#endif /* LF_DECALS_H */
