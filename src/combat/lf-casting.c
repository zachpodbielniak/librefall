/*
 * lf-casting.c - shared pieces of spell casting (U5.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The data and geometry LfSpellCast, LfMissile and the enemy spells
 * share (declared in lf-casting-private.h): the cast animation table and
 * its classic hand layout, the per-element missile archives, impact
 * sounds and light colours, the entity cylinders missiles and touch
 * spells hit, aiming and area selection.
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): FPSSpellCasting.cs (frameIndices, UpdateSpellCast,
 * AlignLeftHand, AlignRightHand), WeaponBasics.GetMagicAnimFilename,
 * DaggerfallMissile.cs (GetMissileTextureArchive, GetAimPosition,
 * GetAimDirection, DoAreaOfEffect, GetEntityTargetInTouchRange) and the
 * values of Prefabs/Missiles/(element)Missile.prefab; M7 acceptance:
 * EntityEffect.PlayerAggro and DaggerfallEntityBehaviour.
 * HandleAttackFromSource for the player's spells at townsfolk.  See
 * docs/licenses.org and docs/combat/spells.org.
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"
#include "entity/lf-entity-private.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>

/* below this a direction component counts as zero */
#define EPSILON (1e-6f)

/* ------------------------------------------------------------------ */
/* the cast animation                                                   */

const gchar *
lf_casting_anim_filename(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		return "FIRE00C6.CIF";
	case LF_EFFECT_ELEMENT_COLD:
		return "FRST00C6.CIF";
	case LF_EFFECT_ELEMENT_POISON:
		return "POIS00C6.CIF";
	case LF_EFFECT_ELEMENT_SHOCK:
		return "SHOK00C6.CIF";
	case LF_EFFECT_ELEMENT_MAGIC:
		return "MJIC00C6.CIF";
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return NULL;
	}
}

gint
lf_casting_anim_record(gint step)
{
	static const gint records[LF_CASTING_ANIM_STEPS] = { 0, 1, 2, 3, 4, 5, 0 };

	if (step < 0 || step >= LF_CASTING_ANIM_STEPS)
		return -1;
	return records[step];
}

/*
 * The classic placement: both hands stand on the bottom edge, scaled from
 * the 300 x 200 design; the small frames (0, 5 and fire's 4) are drawn
 * LF_CASTING_SMALL_FRAME_ADJUST of the width further in from the sides.
 * The left hand is the record as stored, the right hand its mirror; a
 * left-handed player gets them the other way round.
 */
void
lf_casting_hand_layout(
	LfEffectElement  element,
	gint             record,
	gint             width,
	gint             height,
	gfloat           screen_width,
	gfloat           screen_height,
	gboolean         left_handed,
	gfloat          *left_rect,
	gfloat          *right_rect
){
	gfloat scale_x;
	gfloat scale_y;
	gfloat offset;
	gfloat w;
	gfloat h;
	gfloat *first;
	gfloat *second;

	g_return_if_fail(left_rect != NULL && right_rect != NULL);

	scale_x = screen_width / LF_CASTING_NATIVE_WIDTH;
	scale_y = screen_height / LF_CASTING_NATIVE_HEIGHT;
	offset = 0.0f;
	if (record == 0 || record == 5 || (element == LF_EFFECT_ELEMENT_FIRE && record == 4))
		offset = LF_CASTING_SMALL_FRAME_ADJUST;
	w = (gfloat)width * scale_x;
	h = (gfloat)height * scale_y;

	/* the unmirrored hand goes left, the mirrored right (swapped for
	 * a left-handed player) */
	first = left_handed ? right_rect : left_rect;
	second = left_handed ? left_rect : right_rect;
	first[0] = left_handed ? screen_width * (1.0f - offset) - w : screen_width * offset;
	first[1] = screen_height - h;
	first[2] = w;
	first[3] = h;
	second[0] = left_handed ? screen_width * offset : screen_width * (1.0f - offset) - w;
	second[1] = screen_height - h;
	second[2] = w;
	second[3] = h;
}

/* ------------------------------------------------------------------ */
/* missiles per element                                                 */

guint
lf_casting_missile_archive(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		return 375;
	case LF_EFFECT_ELEMENT_POISON:
		return 377;
	case LF_EFFECT_ELEMENT_SHOCK:
		return 378;
	case LF_EFFECT_ELEMENT_MAGIC:
		return 379;
	case LF_EFFECT_ELEMENT_COLD:
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return 376;
	}
}

gint
lf_casting_impact_sound(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_MAGIC:
		return 86;
	case LF_EFFECT_ELEMENT_POISON:
		return 87;
	case LF_EFFECT_ELEMENT_SHOCK:
		return 88;
	case LF_EFFECT_ELEMENT_FIRE:
		return 89;
	case LF_EFFECT_ELEMENT_COLD:
		return 90;
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return -1;
	}
}

void
lf_casting_element_color(
	LfEffectElement  element,
	gfloat          *rgb
){
	g_return_if_fail(rgb != NULL);

	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		rgb[0] = 0.6039216f;
		rgb[1] = 0.0941177f;
		rgb[2] = 0.0313726f;
		break;
	case LF_EFFECT_ELEMENT_POISON:
		rgb[0] = 0.3960784f;
		rgb[1] = 0.6274510f;
		rgb[2] = 0.2352941f;
		break;
	case LF_EFFECT_ELEMENT_SHOCK:
		rgb[0] = 0.2666667f;
		rgb[1] = 0.4862745f;
		rgb[2] = 0.7529412f;
		break;
	case LF_EFFECT_ELEMENT_MAGIC:
		rgb[0] = 0.3960784f;
		rgb[1] = 0.5372549f;
		rgb[2] = 0.4705882f;
		break;
	case LF_EFFECT_ELEMENT_COLD:
	case LF_EFFECT_ELEMENT_NONE:
	default:
		rgb[0] = 0.6196079f;
		rgb[1] = 0.7921569f;
		rgb[2] = 0.7921569f;
		break;
	}
}

/* ------------------------------------------------------------------ */
/* entity shapes                                                        */

gfloat
lf_casting_entity_height(LfEntity *entity)
{
	gfloat height;

	g_return_val_if_fail(LF_IS_ENTITY(entity), LF_PLAYER_MOTOR_STANDING_HEIGHT);

	if (LF_IS_ENEMY(entity) && lf_enemy_get_billboard(LF_ENEMY(entity)) != NULL) {
		height = 0.0f;
		lf_mobile_billboard_get_size(lf_enemy_get_billboard(LF_ENEMY(entity)), NULL, &height);
		return MAX(height, 0.2f);
	}
	return LF_PLAYER_MOTOR_STANDING_HEIGHT;
}

void
lf_casting_entity_centre(
	LfEntity *entity,
	gfloat   *out
){
	g_return_if_fail(LF_IS_ENTITY(entity));
	g_return_if_fail(out != NULL);

	lf_entity_get_position(entity, out);
	out[1] += lf_casting_entity_height(entity) * 0.5f;
}

/* the [lo, hi] travel interval of a ray inside a slab; FALSE for none */
static gboolean
slab_interval(
	gfloat  origin,
	gfloat  direction,
	gfloat  low,
	gfloat  high,
	gfloat *t0,
	gfloat *t1
){
	gfloat a;
	gfloat b;

	if (fabsf(direction) < EPSILON) {
		if (origin < low || origin > high)
			return FALSE;
		*t0 = -G_MAXFLOAT;
		*t1 = G_MAXFLOAT;
		return TRUE;
	}
	a = (low - origin) / direction;
	b = (high - origin) / direction;
	*t0 = MIN(a, b);
	*t1 = MAX(a, b);
	return TRUE;
}

/*
 * A sphere against a vertical cylinder is a ray against the cylinder
 * grown by the sphere's radius (sides and caps; the rounded rim is
 * treated as square, a few centimetres generous at the corners): the
 * ray's interval inside the grown circle (xz) meets its interval inside
 * the grown height (y).
 */
gfloat
lf_casting_sweep_entity(
	LfEntity     *entity,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        radius,
	gfloat        max_distance
){
	gfloat feet[3];
	gfloat r;
	gfloat ox;
	gfloat oz;
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat xz0;
	gfloat xz1;
	gfloat y0;
	gfloat y1;
	gfloat enter;
	gfloat leave;

	g_return_val_if_fail(LF_IS_ENTITY(entity), -1.0f);
	g_return_val_if_fail(origin != NULL && direction != NULL, -1.0f);

	lf_entity_get_position(entity, feet);
	r = LF_ENEMY_AI_RADIUS + MAX(radius, 0.0f);
	ox = origin[0] - feet[0];
	oz = origin[2] - feet[2];

	/* --- the grown circle in xz --- */
	a = direction[0] * direction[0] + direction[2] * direction[2];
	c = ox * ox + oz * oz - r * r;
	if (a < EPSILON) {
		if (c > 0.0f)
			return -1.0f;
		xz0 = -G_MAXFLOAT;
		xz1 = G_MAXFLOAT;
	} else {
		gfloat disc;
		gfloat root;

		b = 2.0f * (ox * direction[0] + oz * direction[2]);
		disc = b * b - 4.0f * a * c;
		if (disc < 0.0f)
			return -1.0f;
		root = sqrtf(disc);
		xz0 = (-b - root) / (2.0f * a);
		xz1 = (-b + root) / (2.0f * a);
	}

	/* --- the grown height --- */
	if (!slab_interval(origin[1], direction[1], feet[1] - radius,
	                   feet[1] + lf_casting_entity_height(entity) + radius, &y0, &y1))
		return -1.0f;

	enter = MAX(xz0, y0);
	leave = MIN(xz1, y1);
	if (enter > leave || leave < 0.0f)
		return -1.0f;
	enter = MAX(enter, 0.0f);
	if (enter > max_distance)
		return -1.0f;
	return enter;
}

gfloat
lf_casting_distance_to_entity(
	LfEntity     *entity,
	const gfloat *point
){
	gfloat feet[3];
	gfloat dx;
	gfloat dz;
	gfloat horizontal;
	gfloat vertical;
	gfloat top;

	g_return_val_if_fail(LF_IS_ENTITY(entity), G_MAXFLOAT);
	g_return_val_if_fail(point != NULL, G_MAXFLOAT);

	lf_entity_get_position(entity, feet);
	dx = point[0] - feet[0];
	dz = point[2] - feet[2];
	horizontal = MAX(sqrtf(dx * dx + dz * dz) - LF_ENEMY_AI_RADIUS, 0.0f);
	top = feet[1] + lf_casting_entity_height(entity);
	if (point[1] < feet[1])
		vertical = feet[1] - point[1];
	else if (point[1] > top)
		vertical = point[1] - top;
	else
		vertical = 0.0f;
	return sqrtf(horizontal * horizontal + vertical * vertical);
}

/* ------------------------------------------------------------------ */
/* the session's entities                                               */

gboolean
lf_casting_is_player(
	LfSession *session,
	LfEntity  *entity
){
	if (session == NULL || entity == NULL)
		return FALSE;
	return LF_ENTITY(lf_session_get_player(session)) == entity && entity != NULL;
}

GPtrArray *
lf_casting_candidates(LfSession *session)
{
	GPtrArray *out;
	LfEntityManager *entities;
	LfPlayer *player;
	guint count;
	guint i;

	out = g_ptr_array_new_with_free_func(g_object_unref);
	if (session == NULL)
		return out;

	entities = lf_session_get_entities(session);
	count = entities != NULL ? lf_entity_manager_get_count(entities) : 0;
	for (i = 0; i < count; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		/* foes.expansion: a body with corpse health is still a target */
		if (entity != NULL && (!lf_entity_is_dead(entity) || lf_entity_get_corpse_health(entity) > 0))
			g_ptr_array_add(out, g_object_ref(entity));
	}
	/* the player is not one of the manager's entities */
	player = lf_session_get_player(session);
	if (player != NULL && !lf_entity_is_dead(LF_ENTITY(player)) &&
	    !lf_session_is_player_dead(session))
		g_ptr_array_add(out, g_object_ref(player));
	return out;
}

GPtrArray *
lf_casting_area_targets(
	LfSession    *session,
	const gfloat *centre,
	gfloat        radius,
	LfEntity     *exclude
){
	g_autoptr(GPtrArray) candidates = NULL;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(centre != NULL, NULL);

	out = g_ptr_array_new_with_free_func(g_object_unref);
	candidates = lf_casting_candidates(session);
	for (i = 0; i < candidates->len; i++) {
		LfEntity *entity;

		entity = LF_ENTITY(g_ptr_array_index(candidates, i));
		if (entity == exclude)
			continue;
		if (lf_casting_distance_to_entity(entity, centre) <= radius)
			g_ptr_array_add(out, g_object_ref(entity));
	}
	return out;
}

/* ------------------------------------------------------------------ */
/* aiming                                                               */

static void
normalize(gfloat *v)
{
	gfloat length;

	length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (length < EPSILON) {
		v[0] = 0.0f;
		v[1] = 0.0f;
		v[2] = 1.0f;
		return;
	}
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
}

void
lf_casting_aim(
	LfSession *session,
	LfEntity  *caster,
	gfloat    *origin,
	gfloat    *direction
){
	LfPlayerMotor *motor;
	LfEntity *target;

	g_return_if_fail(LF_IS_ENTITY(caster));
	g_return_if_fail(origin != NULL && direction != NULL);

	/* --- the player: the camera's position and forward --- */
	motor = session != NULL ? lf_session_get_player_motor(session) : NULL;
	if (lf_casting_is_player(session, caster) && motor != NULL) {
		gfloat yaw;
		gfloat pitch;

		lf_player_motor_get_eye_position(motor, origin);
		lf_session_get_player_look(session, &yaw, &pitch);
		yaw = yaw * (gfloat)G_PI / 180.0f;
		pitch = pitch * (gfloat)G_PI / 180.0f;
		direction[0] = sinf(yaw) * cosf(pitch);
		direction[1] = sinf(pitch);
		direction[2] = cosf(yaw) * cosf(pitch);
		normalize(direction);
		/* tab targeting: the player's spells fly at the target */
		if (session != NULL && lf_targeting_get_for_session(session) != NULL)
			(void)lf_targeting_get_aim(lf_targeting_get_for_session(session), origin, direction,
			                           (gfloat)LF_TARGETING_SPELL_RANGE);
		/* M14 (U14.7): a VR controller aims the player's spells */
		(void)lf_session_get_aim_ray(session, origin, direction);
		return;
	}

	/* --- anyone else: its centre, towards its target or ahead --- */
	lf_casting_entity_centre(caster, origin);
	target = NULL;
	if (LF_IS_ENEMY(caster) && lf_enemy_get_ai(LF_ENEMY(caster)) != NULL)
		target = lf_enemy_ai_get_target(lf_enemy_get_ai(LF_ENEMY(caster)));
	if (target != NULL && target != caster) {
		gfloat aim[3];

		lf_casting_entity_centre(target, aim);
		direction[0] = aim[0] - origin[0];
		direction[1] = aim[1] - origin[1];
		direction[2] = aim[2] - origin[2];
	} else {
		lf_entity_yaw_forward(lf_entity_get_yaw(caster), &direction[0], &direction[2]);
		direction[1] = 0.0f;
	}
	normalize(direction);
}

/* the collision world spells fly through: the player motor's */
static LfCollisionWorld *
collision_of(LfSession *session)
{
	LfPlayerMotor *motor;

	if (session == NULL)
		return NULL;
	motor = lf_session_get_player_motor(session);
	return motor != NULL ? lf_player_motor_get_collision_world(motor) : NULL;
}

LfEntity *
lf_casting_sweep(
	LfSession    *session,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        radius,
	gfloat        max_distance,
	LfEntity     *exclude,
	gfloat       *out_distance,
	gfloat       *out_wall
){
	g_autoptr(GPtrArray) candidates = NULL;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	LfEntity *best;
	gfloat best_distance;
	gfloat wall;
	guint i;

	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	/* --- the world: the first solid surface the sphere's front meets --- */
	wall = G_MAXFLOAT;
	collision = collision_of(session);
	if (collision != NULL &&
	    lf_collision_world_raycast_solid(collision, origin, direction, max_distance + radius, &hit))
		wall = MAX(hit.distance - radius, 0.0f);
	/* M12 (ai.prop-cover): a large prop takes the missile too */
	{
		gfloat prop;

		if (session != NULL &&
		    lf_prop_cover_blocks_missile(lf_session_get_config(session), collision, origin, direction,
		                         MIN(max_distance + radius, wall + radius), &prop))
			wall = MIN(wall, MAX(prop - radius, 0.0f));
	}
	if (out_wall != NULL)
		*out_wall = wall;

	/* --- the nearest entity before the wall --- */
	best = NULL;
	best_distance = MIN(max_distance, wall);
	candidates = lf_casting_candidates(session);
	for (i = 0; i < candidates->len; i++) {
		LfEntity *entity;
		gfloat t;

		entity = LF_ENTITY(g_ptr_array_index(candidates, i));
		if (entity == exclude)
			continue;
		t = lf_casting_sweep_entity(entity, origin, direction, radius, best_distance);
		if (t < 0.0f)
			continue;
		if (best == NULL || t < best_distance) {
			best = entity;
			best_distance = t;
		}
	}
	if (best != NULL && out_distance != NULL)
		*out_distance = best_distance;
	return best;
}

/* ------------------------------------------------------------------ */
/* townsfolk                                                            */

/*
 * lf_casting_bundle_harm:
 * DFU's effects that call PlayerAggro() or DamageHealthFromSource()
 * and friends on their host (Damage-*, ContinuousDamage-*, Transfer-*,
 * Drain-*, Paralyze, Silence); health damage is lethal to a
 * townsperson.
 */
LfCastingHarm
lf_casting_bundle_harm(LfEffectBundle *bundle)
{
	LfEffectBundleSettings *settings;
	LfCastingHarm harm;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), LF_CASTING_HARM_NONE);

	settings = lf_effect_bundle_get_settings(bundle);
	harm = LF_CASTING_HARM_NONE;
	for (i = 0; settings != NULL && i < lf_effect_bundle_settings_get_effect_count(settings); i++) {
		const LfEffectEntry *entry;
		const gchar *key;

		entry = lf_effect_bundle_settings_get_effect(settings, i);
		key = entry != NULL ? entry->key : NULL;
		if (key == NULL)
			continue;
		if (strcmp(key, "Damage-Health") == 0 || strcmp(key, "ContinuousDamage-Health") == 0 ||
		    strcmp(key, "Transfer-Health") == 0)
			return LF_CASTING_HARM_LETHAL;
		if (g_str_has_prefix(key, "Damage-") || g_str_has_prefix(key, "ContinuousDamage-") ||
		    g_str_has_prefix(key, "Transfer-") || g_str_has_prefix(key, "Drain-") ||
		    strcmp(key, "Paralyze") == 0 || strcmp(key, "Silence") == 0)
			harm = LF_CASTING_HARM_ASSAULT;
	}
	return harm;
}

/* a walking person still standing */
static gboolean
hittable(LfNpc *npc)
{
	return npc != NULL && !lf_npc_is_dead(npc) && lf_npc_get_kind(npc) != LF_NPC_KIND_STATIC;
}

LfNpc *
lf_casting_sweep_townsperson(
	LfSession    *session,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
){
	LfNpcManager *npcs;
	LfNpc *npc;
	gfloat distance;

	g_return_val_if_fail(origin != NULL && direction != NULL, NULL);

	npcs = session != NULL ? lf_session_get_npcs(session) : NULL;
	if (npcs == NULL || max_distance <= 0.0f)
		return NULL;
	distance = 0.0f;
	npc = lf_npc_manager_pick(npcs, origin, direction, max_distance, &distance);
	if (!hittable(npc))
		return NULL;
	if (out_distance != NULL)
		*out_distance = distance;
	return npc;
}

gboolean
lf_casting_hit_townsperson(
	LfSession      *session,
	LfEffectBundle *bundle,
	LfEntity       *caster,
	LfNpc          *npc
){
	g_autoptr(LfNpc) hold = NULL;
	LfCastingHarm harm;
	LfCrimeSystem *crime;
	gboolean killed;

	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), FALSE);
	g_return_val_if_fail(npc == NULL || LF_IS_NPC(npc), FALSE);

	/* --- only the player's harmful spells (DFU PlayerAggro) --- */
	if (session == NULL || !hittable(npc) || caster == NULL ||
	    !lf_casting_is_player(session, caster))
		return FALSE;
	harm = lf_casting_bundle_harm(bundle);
	if (harm == LF_CASTING_HARM_NONE)
		return FALSE;

	/* --- the person falls to health damage; the crime --- */
	hold = (LfNpc *)g_object_ref(npc);
	killed = harm == LF_CASTING_HARM_LETHAL && lf_npc_get_kind(npc) != LF_NPC_KIND_GUARD;
	if (killed)
		lf_npc_kill(npc);
	crime = lf_session_get_crime(session);
	if (crime != NULL)
		lf_crime_system_person_attacked(crime, session, npc, killed);
	return TRUE;
}

guint
lf_casting_hit_townsfolk_around(
	LfSession      *session,
	LfEffectBundle *bundle,
	LfEntity       *caster,
	const gfloat   *centre,
	gfloat          radius
){
	g_autoptr(GPtrArray) reached = NULL;
	LfNpcManager *npcs;
	guint count;
	guint hit;
	guint i;

	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), 0);
	g_return_val_if_fail(centre != NULL, 0);

	npcs = session != NULL ? lf_session_get_npcs(session) : NULL;
	if (npcs == NULL || caster == NULL || !lf_casting_is_player(session, caster) ||
	    lf_casting_bundle_harm(bundle) == LF_CASTING_HARM_NONE)
		return 0;

	/* --- collect first: a killed person may leave the manager --- */
	reached = g_ptr_array_new_with_free_func(g_object_unref);
	count = lf_npc_manager_get_count(npcs);
	for (i = 0; i < count; i++) {
		LfNpc *npc;
		gfloat at[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (!hittable(npc))
			continue;
		lf_npc_get_position(npc, at);
		/* the person's middle, a metre above the feet */
		dx = at[0] - centre[0];
		dy = at[1] + 1.0f - centre[1];
		dz = at[2] - centre[2];
		if (sqrtf(dx * dx + dy * dy + dz * dz) <= radius)
			g_ptr_array_add(reached, g_object_ref(npc));
	}
	hit = 0;
	for (i = 0; i < reached->len; i++)
		if (lf_casting_hit_townsperson(session, bundle, caster, LF_NPC(g_ptr_array_index(reached, i))))
			hit++;
	return hit;
}
