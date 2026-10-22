/*
 * lf-decals.c - blood decals where sprays land on walls and floors
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  The pool is a GArray of LfDecal, oldest first: adding at
 * the cap removes index 0.  Sprays are ray casts against the space's
 * LfCollisionWorld; the splat's shape is drawn from its seed with a
 * small xorshift generator, so a seed always gives the same splat.
 * Daggerfall draws no decals; this is librefall's own effect (the
 * behaviour of DFU's blood-decal mods re-derived: a spray on the walls
 * behind the target and a pool on the floor under it).
 */

#include "librefall.h"
#include "world/lf-lighting-private.h"
#include "effects/lf-decals-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* the session data key of lf_decals_get_for_session() */
#define SESSION_KEY "lf-decals"

/* the splat's outline: points on its rim */
#define SPLAT_SEGMENTS (14)

/* droplets around a splat */
#define SPLAT_DROPLETS (4)

struct _LfDecals {
	GObject      parent_instance;

	LfConfig    *config;      /* owned */
	GArray      *decals;      /* LfDecal, oldest first */
	guint        cap;
	guint        sprays;      /* hooked hits that sprayed */
	gfloat       shade;       /* lf_decals_set_shade() */

	/* the attached session */
	GWeakRef     session;
	LfHookBus   *hooks;       /* owned while attached */
	guint        damage_id;
	guint        space_id;
	GWeakRef     feel;        /* the combat feel whose sprays we follow */
	gulong       impact_id;
	GWeakRef     world;       /* whose origin-shifted we follow */
	gulong       shift_id;
};

G_DEFINE_FINAL_TYPE(LfDecals, lf_decals, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* small helpers                                                        */

/* xorshift32: deterministic per seed, never 0 */
static guint32
next_random(guint32 *state)
{
	guint32 x;

	x = *state != 0 ? *state : 0x9E3779B9u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

/* 0 .. 1 */
static gfloat
next_unit(guint32 *state)
{
	return (gfloat)(next_random(state) & 0xFFFFFFu) / (gfloat)0xFFFFFFu;
}

static gboolean
finite3(const gfloat *v)
{
	return isfinite(v[0]) && isfinite(v[1]) && isfinite(v[2]);
}

static gfloat
length3(const gfloat *v)
{
	return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void
cross3(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* ------------------------------------------------------------------ */
/* the pool                                                             */

LfDecals *
lf_decals_new(LfConfig *config)
{
	LfDecals *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	self = (LfDecals *)g_object_new(LF_TYPE_DECALS, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	return self;
}

void
lf_decals_set_cap(
	LfDecals *self,
	guint     cap
){
	g_return_if_fail(LF_IS_DECALS(self));

	self->cap = MAX(cap, 1u);
	if (self->decals->len > self->cap)
		g_array_remove_range(self->decals, 0, self->decals->len - self->cap);
}

guint
lf_decals_get_cap(LfDecals *self)
{
	g_return_val_if_fail(LF_IS_DECALS(self), 0);

	return self->cap;
}

gboolean
lf_decals_add(
	LfDecals     *self,
	const gfloat *position,
	const gfloat *normal,
	gfloat        size,
	guint32       seed
){
	return lf_decals_add_kind(self, position, normal, size, seed, 0);
}

gboolean
lf_decals_add_kind(
	LfDecals     *self,
	const gfloat *position,
	const gfloat *normal,
	gfloat        size,
	guint32       seed,
	gint          kind
){
	LfDecal decal;
	gfloat length;
	guint32 state;
	guint k;

	g_return_val_if_fail(LF_IS_DECALS(self), FALSE);
	g_return_val_if_fail(position != NULL && normal != NULL, FALSE);

	if (!finite3(position) || !finite3(normal))
		return FALSE;
	length = length3(normal);
	if (length < 1e-6f)
		return FALSE;
	if (!isfinite(size))
		size = 0.2f;

	memset(&decal, 0, sizeof(decal));
	for (k = 0; k < 3; k++) {
		decal.normal[k] = normal[k] / length;
		decal.position[k] = position[k] + decal.normal[k] * LF_DECALS_SURFACE_OFFSET;
	}
	decal.size = CLAMP(size, 0.05f, 2.0f);
	state = seed ^ 0xA511E9B3u;
	decal.rotation = next_unit(&state) * 2.0f * (gfloat)G_PI;
	decal.age = 0.0f;
	decal.lifetime = LF_DECALS_LIFETIME;
	decal.seed = seed;
	decal.kind = kind >= 0 && kind <= 2 ? kind : 0;

	/* at the cap the oldest goes */
	while (self->decals->len >= self->cap)
		g_array_remove_index(self->decals, 0);
	g_array_append_val(self->decals, decal);
	return TRUE;
}

/*
 * lf_decals_spray:
 * Rays: the direction (flattened a little toward the floor), two spread
 * 25 degrees to each side, one steeply down along it, and one straight
 * down.  A decal's size grows with how far the blood flew (a wide splash
 * on a far wall, a tight one close by).
 */
guint
lf_decals_spray(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	guint32           seed
){
	return lf_decals_spray_kind(self, collision, origin, direction, seed, 0);
}

guint
lf_decals_spray_kind(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	guint32           seed,
	gint              kind
){
	gfloat rays[5][3];
	gfloat forward[3];
	gfloat side[3];
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat length;
	guint n_rays;
	guint added;
	guint32 state;
	guint i;

	g_return_val_if_fail(LF_IS_DECALS(self), 0);
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), 0);
	g_return_val_if_fail(origin != NULL, 0);

	if (!finite3(origin))
		return 0;
	n_rays = 0;
	forward[0] = forward[1] = forward[2] = 0.0f;
	if (direction != NULL && finite3(direction)) {
		/* the spray flies level: the floor ray takes care of below */
		forward[0] = direction[0];
		forward[2] = direction[2];
	}
	length = length3(forward);
	if (length > 1e-4f) {
		forward[0] /= length;
		forward[2] /= length;
		cross3(forward, up, side);
		for (i = 0; i < 3; i++) {
			rays[0][i] = forward[i] - up[i] * 0.15f;
			rays[1][i] = forward[i] * 0.9f + side[i] * 0.42f - up[i] * 0.25f;
			rays[2][i] = forward[i] * 0.9f - side[i] * 0.42f - up[i] * 0.25f;
			rays[3][i] = forward[i] * 0.6f - up[i] * 0.8f;
		}
		n_rays = 4;
	}
	rays[n_rays][0] = 0.0f;
	rays[n_rays][1] = -1.0f;
	rays[n_rays][2] = 0.0f;
	n_rays++;

	added = 0;
	state = seed;
	for (i = 0; i < n_rays; i++) {
		LfCollisionHit hit;
		gfloat size;

		memset(&hit, 0, sizeof(hit));
		if (!lf_collision_world_raycast(collision, origin, rays[i], LF_DECALS_SPRAY_REACH, &hit))
			continue;
		/* a pool under the target is wide, a wall splash grows with flight */
		size = i == n_rays - 1 ? 0.32f + 0.12f * next_unit(&state) :
		       0.14f + 0.1f * hit.distance + 0.06f * next_unit(&state);
		if (lf_decals_add_kind(self, hit.position, hit.normal, size, next_random(&state), kind))
			added++;
	}
	return added;
}

/*
 * scaled_size:
 * Our own radius for a blow: 0.10 m plus 0.012 m a point, up to 100
 * points, plus a little from the seed. Not a number from a blood mod.
 */
static gfloat
scaled_size(
	gint     damage,
	guint32 *state
){
	gfloat size;

	size = 0.10f + 0.012f * (gfloat)CLAMP(damage, 0, 100);
	size += 0.04f * next_unit(state);
	return size;
}

/* the nearest surface along a ray; FALSE when nothing is there */
static gboolean
cast_ray(
	LfCollisionWorld   *collision,
	const gfloat       *origin,
	const gfloat       *direction,
	gfloat              reach,
	LfCollisionHit     *hit
){
	memset(hit, 0, sizeof(*hit));
	return lf_collision_world_raycast(collision, origin, direction, reach, hit);
}

/*
 * lf_decals_blood_fall:
 * Damage-scaled pool, a ceiling drip, and extra pools on an overkill.
 * lf_decals_spray() is left alone; this only adds.
 */
guint
lf_decals_blood_fall(
	LfDecals         *self,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	gint              damage,
	gint              remaining,
	guint32           seed
){
	LfCollisionHit hit;
	gfloat down[3];
	gfloat up[3];
	gfloat size;
	guint32 state;
	guint added;
	gint extra;
	gint i;

	g_return_val_if_fail(LF_IS_DECALS(self), 0);
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), 0);
	g_return_val_if_fail(origin != NULL, 0);

	if (!finite3(origin) || damage <= 0)
		return 0;
	state = seed != 0 ? seed : 0xB100DF11u;
	size = scaled_size(damage, &state);
	down[0] = 0.0f;
	down[1] = -1.0f;
	down[2] = 0.0f;
	up[0] = 0.0f;
	up[1] = 1.0f;
	up[2] = 0.0f;
	added = 0;

	/* the pool under the body, larger when the blow was */
	if (cast_ray(collision, origin, down, LF_DECALS_BLOOD_FALL_REACH, &hit) &&
	    lf_decals_add(self, hit.position, hit.normal, size, next_random(&state)))
		added++;

	/* the ceiling, then a smaller drip on the floor beneath that hit */
	if (cast_ray(collision, origin, up, LF_DECALS_BLOOD_FALL_REACH, &hit) &&
	    hit.position[1] > origin[1] + 0.2f &&
	    lf_decals_add(self, hit.position, hit.normal, size * 0.55f, next_random(&state))) {
		gfloat drip_from[3];
		gfloat ceiling_y;

		added++;
		ceiling_y = hit.position[1];
		drip_from[0] = hit.position[0];
		drip_from[1] = ceiling_y - 0.2f;
		drip_from[2] = hit.position[2];
		if (cast_ray(collision, drip_from, down, LF_DECALS_BLOOD_FALL_REACH, &hit) &&
		    hit.position[1] < drip_from[1] - 0.05f &&
		    lf_decals_add(self, hit.position, hit.normal, size * 0.35f, next_random(&state)))
			added++;
	}

	/* overkill: the blow was more than the health left */
	extra = 0;
	if (remaining > 0 && damage > remaining)
		extra = 1 + MIN((damage - remaining) / MAX(remaining, 1), 3);
	for (i = 0; i < extra; i++) {
		gfloat slant[3];

		slant[0] = (next_unit(&state) - 0.5f) * 0.8f;
		slant[1] = -1.0f;
		slant[2] = (next_unit(&state) - 0.5f) * 0.8f;
		if (cast_ray(collision, origin, slant, LF_DECALS_BLOOD_FALL_REACH, &hit) &&
		    lf_decals_add(self, hit.position, hit.normal, size * 0.45f, next_random(&state)))
			added++;
	}
	return added;
}

void
lf_decals_update(
	LfDecals *self,
	gfloat    dt
){
	guint i;

	g_return_if_fail(LF_IS_DECALS(self));

	if (!isfinite(dt) || dt < 0.0f)
		dt = 0.0f;
	for (i = self->decals->len; i > 0; i--) {
		LfDecal *decal;

		decal = &g_array_index(self->decals, LfDecal, i - 1);
		decal->age += dt;
		if (decal->age >= decal->lifetime)
			g_array_remove_index(self->decals, i - 1);
	}
}

void
lf_decals_translate(
	LfDecals     *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_DECALS(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->decals->len; i++) {
		LfDecal *decal;

		decal = &g_array_index(self->decals, LfDecal, i);
		decal->position[0] += offset[0];
		decal->position[1] += offset[1];
		decal->position[2] += offset[2];
	}
}

void
lf_decals_clear(LfDecals *self)
{
	g_return_if_fail(LF_IS_DECALS(self));

	g_array_set_size(self->decals, 0);
}

guint
lf_decals_get_count(LfDecals *self)
{
	g_return_val_if_fail(LF_IS_DECALS(self), 0);

	return self->decals->len;
}

gboolean
lf_decals_get_decal(
	LfDecals *self,
	guint     index,
	LfDecal  *out_decal
){
	g_return_val_if_fail(LF_IS_DECALS(self), FALSE);
	g_return_val_if_fail(out_decal != NULL, FALSE);

	if (index >= self->decals->len)
		return FALSE;
	*out_decal = g_array_index(self->decals, LfDecal, index);
	return TRUE;
}

gfloat
lf_decals_get_alpha(const LfDecal *decal)
{
	gfloat left;

	g_return_val_if_fail(decal != NULL, 0.0f);

	left = decal->lifetime - decal->age;
	if (left <= 0.0f)
		return 0.0f;
	if (left >= LF_DECALS_FADE)
		return 1.0f;
	return left / LF_DECALS_FADE;
}

guint
lf_decals_get_sprays(LfDecals *self)
{
	g_return_val_if_fail(LF_IS_DECALS(self), 0);

	return self->sprays;
}

/* ------------------------------------------------------------------ */
/* following a session                                                  */

/*
 * feel_sprays:
 * Whether the combat feel throws a spray for this hit (its option on and
 * the target still alive), in which case the marks come from the spray.
 */
static gboolean
feel_sprays(
	LfDecals    *self,
	LfHookEvent *event
){
	g_autoptr(LfCombatFeel) feel = NULL;
	gboolean sprays;
	GObject *subject;

	feel = (LfCombatFeel *)g_weak_ref_get(&self->feel);
	if (feel == NULL || self->impact_id == 0)
		return FALSE;
	sprays = FALSE;
	g_object_get(self->config, "combat-impact-sprays", &sprays, NULL);
	if (!sprays)
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENTITY(subject) || lf_entity_is_dead(LF_ENTITY(subject)))
		return FALSE;
	return LF_IS_ENEMY(subject);
}

/*
 * on_impact:
 * A spray the combat feel threw: with video.blood-decals on, its marks
 * land on the walls and floor, of its kind, flying the way it flew.
 */
static void
on_impact(
	LfCombatFeel *feel,
	gint          kind,
	gpointer      point,
	gpointer      direction,
	gpointer      user_data
){
	LfDecals *self;
	g_autoptr(LfSession) session = NULL;
	LfWorld *world;
	gfloat origin[3];
	gfloat away[3];
	gboolean enabled;
	guint32 seed;
	guint32 state;

	(void)feel;
	self = LF_DECALS(user_data);
	enabled = FALSE;
	g_object_get(self->config, "video-blood-decals", &enabled, NULL);
	/* embers and wards (a champion's powers) leave no marks */
	if (!enabled || point == NULL || kind > (gint)LF_IMPACT_KIND_SPARKS)
		return;
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL)
		return;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_collision(world) == NULL)
		return;

	origin[0] = ((const gfloat *)point)[0];
	origin[1] = ((const gfloat *)point)[1];
	origin[2] = ((const gfloat *)point)[2];
	seed = (guint32)kind * 2654435761u ^ (self->sprays + 1u) * 2246822519u ^
	       (guint32)(origin[0] * 64.0f) * 40503u ^ (guint32)(origin[2] * 64.0f) * 2654435769u;
	if (direction != NULL) {
		away[0] = ((const gfloat *)direction)[0];
		away[1] = 0.0f;
		away[2] = ((const gfloat *)direction)[2];
	} else {
		gfloat angle;

		/* a scripted spray without a direction: any level way, from the seed */
		state = seed;
		angle = next_unit(&state) * 2.0f * (gfloat)G_PI;
		away[0] = cosf(angle);
		away[1] = 0.0f;
		away[2] = sinf(angle);
	}
	lf_decals_spray_kind(self, lf_world_get_collision(world), origin, away, seed, kind);
	self->sprays++;
}

/*
 * on_damage_applied:
 * A hit (late, after the HUD): with video.blood-decals on, spray from
 * the target's chest away from the attacker (any level direction from
 * the seed when there is none).
 */
static gboolean
on_damage_applied(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDecals *self;
	g_autoptr(LfSession) session = NULL;
	LfEntityManager *entities;
	LfWorld *world;
	gfloat origin[3];
	gfloat direction[3];
	gboolean enabled;
	gboolean blood_fall;
	const LfMobileEnemy *bloodless;
	gpointer subject;
	gboolean feel;
	guint32 seed;
	gint64 attacker;

	self = LF_DECALS(user_data);
	/* a cancelled god-mode blow did not land, so it leaves no blood */
	if (lf_hook_event_get_boolean(event, "god-mode", FALSE))
		return FALSE;
	enabled = FALSE;
	blood_fall = FALSE;
	g_object_get(self->config, "video-blood-decals", &enabled, NULL);
	g_object_get(self->config, "video-blood-fall", &blood_fall, NULL);
	/* both off: the spray path is exactly what it was */
	if (!enabled && !blood_fall)
		return FALSE;
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session == NULL)
		return FALSE;
	world = lf_session_get_world(session);
	if (world == NULL || lf_world_get_collision(world) == NULL)
		return FALSE;
	if (!lf_hook_event_has_field(event, "x"))
		return FALSE;
	subject = lf_hook_event_get_subject(event);
	bloodless = subject != NULL && LF_IS_ENEMY(subject) &&
	            lf_enemy_get_definition(LF_ENEMY(subject)) != NULL &&
	            lf_enemy_get_definition(LF_ENEMY(subject))->no_blood
	            ? lf_enemy_get_definition(LF_ENEMY(subject)) : NULL;
	/* with combat.impact-sprays on, the combat feel's own spray (followed
	 * through on_impact()) leaves the marks of a live target, so these
	 * two never double; a killing blow throws no spray, so it stays ours */
	/*
	 * with combat.impact-sprays on, the combat feel's own spray leaves
	 * the marks, so the decal spray does not also run. video.blood-fall
	 * still adds its own gap on this hit.
	 */
	feel = feel_sprays(self, event);
	if (feel && !blood_fall)
		return FALSE;

	origin[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	origin[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0) + LF_DECALS_CHEST_HEIGHT;
	origin[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	seed = (guint32)lf_hook_event_get_int(event, "target-load-id", 0) * 2654435761u ^
	       (guint32)lf_hook_event_get_int(event, "amount", 0) * 40503u ^
	       (self->sprays + 1u) * 2246822519u;

	direction[0] = 0.0f;
	direction[1] = 0.0f;
	direction[2] = 0.0f;
	/* absent when nobody struck; the id's sign means nothing (run-time
	 * ids are negative as a gint64) */
	attacker = lf_hook_event_get_int(event, "attacker-load-id", 0);
	entities = lf_session_get_entities(session);
	if (lf_hook_event_has_field(event, "attacker-load-id") && entities != NULL) {
		LfEntity *from;

		from = lf_entity_manager_find(entities, (guint64)attacker);
		if (from != NULL) {
			gfloat feet[3];

			lf_entity_get_position(from, feet);
			direction[0] = origin[0] - feet[0];
			direction[2] = origin[2] - feet[2];
		}
	}
	if (fabsf(direction[0]) + fabsf(direction[2]) < 1e-4f) {
		guint32 state;
		gfloat angle;

		state = seed;
		angle = next_unit(&state) * 2.0f * (gfloat)G_PI;
		direction[0] = cosf(angle);
		direction[2] = sinf(angle);
	}
	/* the existing spray, unchanged, and only when this hook owns it; an
	 * enemy pack's NoBlood enemy leaves the marks of its splash (bone
	 * dust, sparks), never blood */
	if (!feel && enabled) {
		if (bloodless != NULL)
			lf_decals_spray_kind(self, lf_world_get_collision(world), origin, direction, seed,
			                     (gint)lf_combat_feel_impact_for_blood(bloodless->blood_index));
		else
			lf_decals_spray(self, lf_world_get_collision(world), origin, direction, seed);
		self->sprays++;
	}
	if (blood_fall && bloodless == NULL) {
		gint amount;
		gint struck;
		gint health_after;
		gint remaining;

		amount = (gint)lf_hook_event_get_int(event, "amount", 0);
		struck = (gint)lf_hook_event_get_int(event, "struck", amount);
		health_after = (gint)lf_hook_event_get_int(event, "health", 0);
		remaining = health_after + amount;
		if (remaining < 1)
			remaining = amount;
		lf_decals_blood_fall(self, lf_world_get_collision(world), origin, struck, remaining, seed);
	}
	return FALSE;
}

/* another space: the old one's decals are gone */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_decals_clear(LF_DECALS(user_data));
	return FALSE;
}

static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	gfloat offset[3];

	(void)world;
	offset[0] = x;
	offset[1] = y;
	offset[2] = z;
	lf_decals_translate(LF_DECALS(user_data), offset);
}

static void
detach(LfDecals *self)
{
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfCombatFeel) feel = NULL;

	/* the session's reference (lf_decals_get_for_session()); the caller
	 * of lf_decals_attach() holds another, so dropping it here is safe */
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session != NULL && g_object_get_data(G_OBJECT(session), SESSION_KEY) == self) {
		g_object_steal_data(G_OBJECT(session), SESSION_KEY);
		g_object_unref(self);
	}

	if (self->hooks != NULL) {
		if (self->damage_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->damage_id);
		if (self->space_id != 0)
			lf_hook_bus_disconnect(self->hooks, self->space_id);
	}
	self->damage_id = 0;
	self->space_id = 0;
	feel = (LfCombatFeel *)g_weak_ref_get(&self->feel);
	if (feel != NULL && self->impact_id != 0 && g_signal_handler_is_connected(feel, self->impact_id))
		g_signal_handler_disconnect(feel, self->impact_id);
	self->impact_id = 0;
	g_weak_ref_set(&self->feel, NULL);
	g_clear_object(&self->hooks);
	world = (LfWorld *)g_weak_ref_get(&self->world);
	if (world != NULL && self->shift_id != 0 &&
	    g_signal_handler_is_connected(world, self->shift_id))
		g_signal_handler_disconnect(world, self->shift_id);
	self->shift_id = 0;
	g_weak_ref_set(&self->world, NULL);
	g_weak_ref_set(&self->session, NULL);
}

void
lf_decals_attach(
	LfDecals  *self,
	LfSession *session
){
	LfWorld *world;

	g_return_if_fail(LF_IS_DECALS(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	detach(self);
	lf_decals_clear(self);
	self->sprays = 0;
	if (session == NULL)
		return;

	g_weak_ref_set(&self->session, session);
	g_object_set_data_full(G_OBJECT(session), SESSION_KEY, g_object_ref(self), g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->damage_id = lf_hook_bus_connect(self->hooks, LF_HOOK_DAMAGE_APPLIED,
			on_damage_applied, self, NULL, LF_HOOK_PRIORITY_LATE);
		self->space_id = lf_hook_bus_connect(self->hooks, LF_HOOK_SPACE_CHANGED,
			on_space_changed, self, NULL, 0);
	}
	if (lf_combat_feel_get_for_session(session) != NULL) {
		g_weak_ref_set(&self->feel, lf_combat_feel_get_for_session(session));
		self->impact_id = g_signal_connect(lf_combat_feel_get_for_session(session), "impact",
			G_CALLBACK(on_impact), self);
	}
	world = lf_session_get_world(session);
	if (world != NULL) {
		g_weak_ref_set(&self->world, world);
		self->shift_id = g_signal_connect_object(world, "origin-shifted",
			G_CALLBACK(on_origin_shifted), self, (GConnectFlags)0);
	}
}

/* ------------------------------------------------------------------ */
/* drawing                                                              */

/*
 * draw_disc:
 * A filled irregular disc of @points (a triangle fan from @centre),
 * both windings so it shows from either side.
 */
static void
draw_disc(
	const GrlVector3 *centre,
	const GrlVector3 *points,
	guint             n_points,
	const GrlColor   *color
){
	guint i;

	for (i = 0; i < n_points; i++) {
		const GrlVector3 *a;
		const GrlVector3 *b;

		a = &points[i];
		b = &points[(i + 1) % n_points];
		grl_draw_triangle_3d(centre, a, b, color);
		grl_draw_triangle_3d(centre, b, a, color);
	}
}

void
lf_decals_set_shade(
	LfDecals *self,
	gfloat    shade
){
	g_return_if_fail(LF_IS_DECALS(self));

	if (!isfinite(shade))
		shade = 1.0f;
	self->shade = CLAMP(shade, 0.15f, 1.0f);
}

/*
 * decal_light:
 * Gaps G8 (U14.5): the light a decal's surface receives, per channel:
 * the light set's own model (ambient, the sun with its Lambert term on
 * the decal's normal, the point lights of the last selection, the soft
 * limit) evaluated at the splat's centre, so a splat in a torch's reach is
 * brighter on the side the torch faces, one under a night sky nearly
 * black and one in a lit window warm.  Without a light set the uniform
 * @shade stands in.
 */
void
lf_decals_light_at(
	const LfDecal *decal,
	LrgLightSet   *lights,
	gfloat         shade,
	gfloat        *out
){
	if (lights != NULL) {
		GrlVector3 position;
		GrlVector3 normal;
		guint k;

		position.x = decal->position[0];
		position.y = decal->position[1];
		position.z = decal->position[2];
		normal.x = decal->normal[0];
		normal.y = decal->normal[1];
		normal.z = decal->normal[2];
		lrg_light_set_sample(lights, &position, &normal, out);
		/* a splat on a wall faces the light it is hit by from either side:
		 * it is drawn double sided, so take the brighter of the two faces */
		{
			GrlVector3 flipped;
			gfloat other[3];

			flipped.x = -normal.x;
			flipped.y = -normal.y;
			flipped.z = -normal.z;
			lrg_light_set_sample(lights, &position, &flipped, other);
			for (k = 0; k < 3; k++)
				out[k] = MAX(out[k], other[k]);
		}
		for (k = 0; k < 3; k++)
			out[k] = CLAMP(out[k], 0.05f, 1.0f);
		return;
	}
	out[0] = out[1] = out[2] = shade;
}

/* one splat: a lumpy disc and a few droplets in the surface's plane */
static void
draw_splat(
	const LfDecal *decal,
	const gfloat  *light
){
	GrlVector3 rim[SPLAT_SEGMENTS];
	GrlVector3 centre;
	GrlColor color;
	gfloat tangent[3];
	gfloat bitangent[3];
	gfloat helper[3];
	gfloat length;
	guint32 state;
	guint i;
	guint d;

	/* a basis in the surface plane, turned by the decal's rotation */
	if (fabsf(decal->normal[1]) < 0.9f) {
		helper[0] = 0.0f;
		helper[1] = 1.0f;
		helper[2] = 0.0f;
	} else {
		helper[0] = 1.0f;
		helper[1] = 0.0f;
		helper[2] = 0.0f;
	}
	cross3(decal->normal, helper, tangent);
	length = length3(tangent);
	for (i = 0; i < 3; i++)
		tangent[i] /= length;
	cross3(decal->normal, tangent, bitangent);

	/* blood, bone dust and scorch marks */
	switch (decal->kind) {
	case 1:
		color.r = (guint8)(168.0f * light[0]);
		color.g = (guint8)(160.0f * light[1]);
		color.b = (guint8)(140.0f * light[2]);
		break;
	case 2:
		color.r = (guint8)(30.0f * light[0]);
		color.g = (guint8)(26.0f * light[1]);
		color.b = (guint8)(24.0f * light[2]);
		break;
	default:
		color.r = (guint8)(118.0f * light[0]);
		color.g = (guint8)(8.0f * light[1]);
		color.b = (guint8)(10.0f * light[2]);
		break;
	}
	color.a = (guint8)(lf_decals_get_alpha(decal) * 0.88f * 255.0f);
	if (color.a == 0)
		return;

	state = decal->seed;
	centre.x = decal->position[0];
	centre.y = decal->position[1];
	centre.z = decal->position[2];
	for (i = 0; i < SPLAT_SEGMENTS; i++) {
		gfloat angle;
		gfloat radius;
		gfloat c;
		gfloat s;

		angle = decal->rotation + (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)SPLAT_SEGMENTS;
		radius = decal->size * (0.62f + 0.38f * next_unit(&state));
		c = cosf(angle) * radius;
		s = sinf(angle) * radius;
		rim[i].x = centre.x + tangent[0] * c + bitangent[0] * s;
		rim[i].y = centre.y + tangent[1] * c + bitangent[1] * s;
		rim[i].z = centre.z + tangent[2] * c + bitangent[2] * s;
	}
	draw_disc(&centre, rim, SPLAT_SEGMENTS, &color);

	/* droplets just past the rim */
	for (d = 0; d < SPLAT_DROPLETS; d++) {
		GrlVector3 drop[6];
		GrlVector3 at;
		gfloat angle;
		gfloat reach;
		gfloat r;
		guint k;

		angle = next_unit(&state) * 2.0f * (gfloat)G_PI;
		reach = decal->size * (1.1f + 0.5f * next_unit(&state));
		r = decal->size * (0.08f + 0.08f * next_unit(&state));
		at.x = centre.x + (tangent[0] * cosf(angle) + bitangent[0] * sinf(angle)) * reach;
		at.y = centre.y + (tangent[1] * cosf(angle) + bitangent[1] * sinf(angle)) * reach;
		at.z = centre.z + (tangent[2] * cosf(angle) + bitangent[2] * sinf(angle)) * reach;
		for (k = 0; k < 6; k++) {
			gfloat a;

			a = (gfloat)k * 2.0f * (gfloat)G_PI / 6.0f;
			drop[k].x = at.x + (tangent[0] * cosf(a) + bitangent[0] * sinf(a)) * r;
			drop[k].y = at.y + (tangent[1] * cosf(a) + bitangent[1] * sinf(a)) * r;
			drop[k].z = at.z + (tangent[2] * cosf(a) + bitangent[2] * sinf(a)) * r;
		}
		draw_disc(&at, drop, 6, &color);
	}
}

void
lf_decals_draw(
	LfDecals     *self,
	const gfloat *eye
){
	g_autoptr(LfSession) session = NULL;
	LrgLightSet *lights;
	gfloat reach;
	guint i;

	g_return_if_fail(LF_IS_DECALS(self));
	g_return_if_fail(eye != NULL);

	/* the session's lights, when it has a lighting with a light set */
	lights = NULL;
	session = (LfSession *)g_weak_ref_get(&self->session);
	if (session != NULL && lf_session_get_lighting(session) != NULL)
		lights = lf_lighting_get_light_set(lf_session_get_lighting(session));

	reach = LF_DECALS_DRAW_DISTANCE * LF_DECALS_DRAW_DISTANCE;
	for (i = 0; i < self->decals->len; i++) {
		const LfDecal *decal;
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gfloat light[3];

		decal = &g_array_index(self->decals, LfDecal, i);
		dx = decal->position[0] - eye[0];
		dy = decal->position[1] - eye[1];
		dz = decal->position[2] - eye[2];
		if (dx * dx + dy * dy + dz * dz > reach)
			continue;
		lf_decals_light_at(decal, lights, self->shade, light);
		draw_splat(decal, light);
	}
}

/* ------------------------------------------------------------------ */
/* GObject                                                              */

static void
lf_decals_dispose(GObject *object)
{
	LfDecals *self;

	self = LF_DECALS(object);
	detach(self);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_decals_parent_class)->dispose(object);
}

static void
lf_decals_finalize(GObject *object)
{
	LfDecals *self;

	self = LF_DECALS(object);
	g_array_unref(self->decals);
	g_weak_ref_clear(&self->session);
	g_weak_ref_clear(&self->world);
	g_weak_ref_clear(&self->feel);

	G_OBJECT_CLASS(lf_decals_parent_class)->finalize(object);
}

static void
lf_decals_class_init(LfDecalsClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_decals_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_decals_finalize;
}

static void
lf_decals_init(LfDecals *self)
{
	self->decals = g_array_new(FALSE, FALSE, sizeof(LfDecal));
	self->cap = LF_DECALS_DEFAULT_CAP;
	self->shade = 1.0f;
	g_weak_ref_init(&self->session, NULL);
	g_weak_ref_init(&self->world, NULL);
	g_weak_ref_init(&self->feel, NULL);
}

LfDecals *
lf_decals_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfDecals *)g_object_get_data(G_OBJECT(session), SESSION_KEY);
}
