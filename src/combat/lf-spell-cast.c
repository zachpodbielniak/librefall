/*
 * lf-spell-cast.c - casting: animation, release, missiles, areas
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Everything between "the cost is paid" (lf_effect_manager_cast_ready_spell())
 * and "the bundle lands":
 *
 *   animation  the player's first-person cast: seven steps of
 *              LF_SPELL_CAST_FRAME_SECONDS showing the element CIF's
 *              records 0 1 2 3 4 5 0, the spell released on step
 *              LF_SPELL_CAST_RELEASE_FRAME (FPSSpellCasting); a bundle
 *              without casting animations, and every other caster,
 *              releases at once (EnemyCastReadySpell);
 *   release    the cast sound, then by target type: the caster and touch
 *              through lf_effect_manager_release_spell() (touch reaches
 *              lf_spell_cast_find_touch_target()), target at range and
 *              area at range as an LfMissile from the caster's aim, area
 *              around caster as a missile that bursts at the caster's
 *              centre at once, reaching everyone else within
 *              LF_MISSILE_EXPLOSION_RADIUS; then
 *              lf_effect_manager_spell_released();
 *   missiles   stepped every tick (lf_missile_step()), dropped when they
 *              are finished;
 *   lights     with enhancements.spell-lighting, one LfLighting spell
 *              light per missile (the prefab's colour and 6 m range,
 *              brighter after the impact) and one at the casting hand;
 *   drawing    presentation only: missile billboards (TEXTURE.375 ..
 *              379, record 0 flying at 5 fps, record 1 the impact at
 *              15 fps) through an LrgBillboardBatch, their particle
 *              trails through libregnum's LrgParticleBillboardRenderer,
 *              and the hands over the world.
 *
 * Ported from Daggerfall Unity (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop): FPSSpellCasting.cs, EntityEffectManager.cs
 * (CastReadySpell, PlayerSpellCasting_OnReleaseFrame,
 * EnemyCastReadySpell, CastNoAnimSpell) and DaggerfallMissile.cs.  See
 * docs/licenses.org and docs/combat/spells.org.
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"
#include "world/lf-lighting-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* trail particles per second of flight, per missile */
#define TRAIL_RATE (60.0f)

/* trail particle lifetime and size (metres) */
#define TRAIL_LIFE (0.45f)
#define TRAIL_SIZE (0.22f)

/* the longest presentation step particles advance in one draw */
#define TRAIL_MAX_STEP (0.1)

/* particles per trail system (one system per element) */
#define TRAIL_CAPACITY (512)

/* elements in the order of the per-element arrays */
#define N_ELEMENTS (5)

struct _LfSpellCast {
	GObject             parent_instance;

	LfSession          *session;     /* weak */
	GPtrArray          *missiles;    /* LfMissile, owned */

	/* the player's cast animation */
	LfEntity           *caster;      /* weak, while animating */
	LfEffectBundle     *bundle;      /* owned, while animating */
	LfEffectElement     element;
	gint                step;        /* -1: idle */
	gdouble             timer;
	gboolean            released;

	/* presentation */
	GHashTable         *files;       /* CIF name -> LfCifRciFile */
	GHashTable         *textures;    /* "NAME/record" -> GrlTexture */
	GHashTable         *failed;      /* names and keys reported once */
	guint               generation;  /* G7: the asset store's when the caches filled */
	LrgBillboardBatch  *batch;       /* nullable */
	LrgParticleSystem  *trails[N_ELEMENTS];
	GrlCamera3D        *camera;      /* nullable */
	gdouble             last_draw;   /* session time of the last draw, < 0 none */
	gdouble             emit_debt[N_ELEMENTS];
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	LrgParticleBillboardRenderer *renderer;
#endif

	/* post-M7: screen pixels the hands stand above a large HUD */
	gfloat              hand_offset;
};

G_DEFINE_FINAL_TYPE(LfSpellCast, lf_spell_cast, G_TYPE_OBJECT)

/* the index of an element in the per-element arrays */
static guint
element_slot(LfEffectElement element)
{
	switch (element) {
	case LF_EFFECT_ELEMENT_FIRE:
		return 0;
	case LF_EFFECT_ELEMENT_COLD:
		return 1;
	case LF_EFFECT_ELEMENT_POISON:
		return 2;
	case LF_EFFECT_ELEMENT_SHOCK:
		return 3;
	case LF_EFFECT_ELEMENT_MAGIC:
	case LF_EFFECT_ELEMENT_NONE:
	default:
		return 4;
	}
}

static void
stop_animation(LfSpellCast *self)
{
	self->step = -1;
	self->timer = 0.0;
	self->released = FALSE;
	self->element = LF_EFFECT_ELEMENT_NONE;
	g_clear_object(&self->bundle);
	g_clear_weak_pointer(&self->caster);
}

static void
lf_spell_cast_dispose(GObject *object)
{
	LfSpellCast *self;
	guint i;

	self = LF_SPELL_CAST(object);
	g_ptr_array_set_size(self->missiles, 0);
	stop_animation(self);
	g_clear_weak_pointer(&self->session);
	g_hash_table_remove_all(self->textures);
	g_clear_object(&self->batch);
	g_clear_object(&self->camera);
	for (i = 0; i < N_ELEMENTS; i++)
		g_clear_object(&self->trails[i]);
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	g_clear_object(&self->renderer);
#endif
	G_OBJECT_CLASS(lf_spell_cast_parent_class)->dispose(object);
}

static void
lf_spell_cast_finalize(GObject *object)
{
	LfSpellCast *self;

	self = LF_SPELL_CAST(object);
	g_ptr_array_unref(self->missiles);
	g_hash_table_unref(self->files);
	g_hash_table_unref(self->textures);
	g_hash_table_unref(self->failed);
	G_OBJECT_CLASS(lf_spell_cast_parent_class)->finalize(object);
}

static void
lf_spell_cast_class_init(LfSpellCastClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_spell_cast_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_spell_cast_finalize;
}

static void
lf_spell_cast_init(LfSpellCast *self)
{
	self->missiles = g_ptr_array_new_with_free_func(g_object_unref);
	self->files = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                    (GDestroyNotify)g_object_unref);
	self->textures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->failed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->step = -1;
	self->element = LF_EFFECT_ELEMENT_NONE;
	self->last_draw = -1.0;
}

LfSpellCast *
lf_spell_cast_new(LfSession *session)
{
	LfSpellCast *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfSpellCast *)g_object_new(LF_TYPE_SPELL_CAST, NULL);
	g_set_weak_pointer(&self->session, session);
	return self;
}

/* ------------------------------------------------------------------ */
/* the melee learns its caster (the weapon view hides during a cast)    */

static void
weak_ref_free(gpointer data)
{
	GWeakRef *ref;

	ref = (GWeakRef *)data;
	g_weak_ref_clear(ref);
	g_free(ref);
}

/* idempotent: the melee keeps a weak reference to this caster */
static void
announce_to_melee(LfSpellCast *self)
{
	LfMelee *melee;
	GWeakRef *ref;

	if (self->session == NULL)
		return;
	melee = lf_session_get_melee(self->session);
	if (melee == NULL || g_object_get_data(G_OBJECT(melee), LF_CASTING_MELEE_KEY) != NULL)
		return;
	ref = g_new0(GWeakRef, 1);
	g_weak_ref_init(ref, self);
	g_object_set_data_full(G_OBJECT(melee), LF_CASTING_MELEE_KEY, ref, weak_ref_free);
}

/* ------------------------------------------------------------------ */
/* begin and release                                                    */

/* the cast sound from the caster (DFU PlayCastSound): flat for the player */
static void
play_cast_sound(
	LfSpellCast    *self,
	LfEntity       *caster,
	LfEffectBundle *bundle
){
	gfloat centre[3];
	gint clip;

	if (self->session == NULL)
		return;
	clip = lf_magic_cast_sound(lf_effect_bundle_get_settings(bundle)->element);
	if (clip < 0)
		return;
	if (lf_casting_is_player(self->session, caster)) {
		lf_session_play_sound(self->session, clip, NULL, 1.0f);
	} else {
		lf_casting_entity_centre(caster, centre);
		lf_session_play_sound(self->session, clip, centre, 1.0f);
	}
}

gboolean
lf_spell_cast_begin(
	LfSpellCast     *self,
	LfEntity        *caster,
	LfEffectBundle  *bundle,
	GError         **error
){
	const LfEffectBundleSettings *settings;
	g_autoptr(LfEffectBundle) hold = NULL;

	g_return_val_if_fail(LF_IS_SPELL_CAST(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(caster), FALSE);
	g_return_val_if_fail(LF_IS_EFFECT_BUNDLE(bundle), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	hold = (LfEffectBundle *)g_object_ref(bundle);
	settings = lf_effect_bundle_get_settings(bundle);

	/* --- enemies, and spells without animation: released at once --- */
	if (!lf_casting_is_player(self->session, caster) || settings->no_casting_anims ||
	    lf_casting_anim_filename(settings->element) == NULL) {
		lf_spell_cast_release(self, caster, bundle);
		return TRUE;
	}

	/* --- the player: one animation at a time --- */
	if (self->step >= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a cast animation is playing");
		return FALSE;
	}
	announce_to_melee(self);
	g_set_weak_pointer(&self->caster, caster);
	g_set_object(&self->bundle, bundle);
	self->element = settings->element;
	self->step = 0;
	self->timer = 0.0;
	self->released = FALSE;
	return TRUE;
}

void
lf_spell_cast_release(
	LfSpellCast    *self,
	LfEntity       *caster,
	LfEffectBundle *bundle
){
	g_autoptr(LfEffectBundle) hold_bundle = NULL;
	g_autoptr(LfEntity) hold_caster = NULL;
	g_autoptr(LfMissile) missile = NULL;
	LfEffectManager *manager;
	LfEffectTarget target;
	gfloat origin[3];
	gfloat direction[3];

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_ENTITY(caster));
	g_return_if_fail(LF_IS_EFFECT_BUNDLE(bundle));

	hold_bundle = (LfEffectBundle *)g_object_ref(bundle);
	hold_caster = (LfEntity *)g_object_ref(caster);
	manager = lf_entity_get_effects(caster);
	target = lf_effect_bundle_get_settings(bundle)->target;
	play_cast_sound(self, caster, bundle);

	switch (target) {
	case LF_EFFECT_TARGET_TOUCH: {
		LfNpc *npc;

		/* the touch sphere decides (nothing in reach: dropped); M7
		 * parity: a walking townsperson nearer than any entity takes
		 * the player's touch (a harmful one is a crime), the spell is
		 * spent on them */
		npc = lf_spell_cast_find_touch_townsperson(self, caster);
		if (npc != NULL) {
			lf_casting_hit_townsperson(self->session, bundle, caster, npc);
			lf_effect_manager_release_spell(manager, NULL);
			return;
		}
		lf_effect_manager_release_spell(manager,
		                                lf_spell_cast_find_touch_target(self, caster));
		return;
	}

	case LF_EFFECT_TARGET_SINGLE_AT_RANGE:
	case LF_EFFECT_TARGET_AREA_AT_RANGE:
		lf_casting_aim(self->session, caster, origin, direction);
		missile = lf_missile_new(bundle, caster, origin, direction);
		lf_spell_cast_add_missile(self, missile);
		lf_effect_manager_spell_released(manager);
		return;

	case LF_EFFECT_TARGET_AREA_AROUND_CASTER:
		/* a burst at the caster's centre, the caster spared */
		lf_casting_entity_centre(caster, origin);
		direction[0] = 0.0f;
		direction[1] = 0.0f;
		direction[2] = 1.0f;
		missile = lf_missile_new(bundle, caster, origin, direction);
		lf_spell_cast_add_missile(self, missile);
		lf_missile_impact_private(missile, self->session, NULL, caster);
		lf_effect_manager_spell_released(manager);
		return;

	case LF_EFFECT_TARGET_CASTER:
	case LF_EFFECT_TARGET_NONE:
	default:
		lf_effect_manager_release_spell(manager, NULL);
		return;
	}
}

/*
 * DFU GetEntityTargetInTouchRange: a sphere of LF_CASTING_TOUCH_RADIUS
 * along the caster's aim over LF_SPELL_CAST_TOUCH_RANGE, stopped by the
 * world's solid surfaces; the caster never touches itself.
 */
LfEntity *
lf_spell_cast_find_touch_target(
	LfSpellCast *self,
	LfEntity    *caster
){
	gfloat origin[3];
	gfloat direction[3];

	g_return_val_if_fail(LF_IS_SPELL_CAST(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(caster), NULL);

	lf_casting_aim(self->session, caster, origin, direction);
	return lf_casting_sweep(self->session, origin, direction, LF_CASTING_TOUCH_RADIUS,
	                        LF_SPELL_CAST_TOUCH_RANGE, caster, NULL, NULL);
}

/*
 * lf_spell_cast_find_touch_townsperson:
 * The touch's sphere cast first (its entity and wall bound the reach),
 * then the people's billboards along the same aim.
 */
LfNpc *
lf_spell_cast_find_touch_townsperson(
	LfSpellCast *self,
	LfEntity    *caster
){
	LfEntity *touched;
	gfloat origin[3];
	gfloat direction[3];
	gfloat entity_distance;
	gfloat wall;

	g_return_val_if_fail(LF_IS_SPELL_CAST(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(caster), NULL);

	if (!lf_casting_is_player(self->session, caster))
		return NULL;
	lf_casting_aim(self->session, caster, origin, direction);
	entity_distance = 0.0f;
	wall = G_MAXFLOAT;
	touched = lf_casting_sweep(self->session, origin, direction, LF_CASTING_TOUCH_RADIUS,
	                           LF_SPELL_CAST_TOUCH_RANGE, caster, &entity_distance, &wall);
	return lf_casting_sweep_townsperson(self->session, origin, direction,
	                                    touched != NULL ? entity_distance
	                                                    : MIN(wall, LF_SPELL_CAST_TOUCH_RANGE),
	                                    NULL);
}

/* ------------------------------------------------------------------ */
/* the animation                                                        */

/* one step of AnimateSpellCast: release on its frame, end after the last */
static void
advance_step(LfSpellCast *self)
{
	g_autoptr(LfEffectBundle) bundle = NULL;
	g_autoptr(LfEntity) caster = NULL;

	self->step++;
	if (self->step == LF_SPELL_CAST_RELEASE_FRAME && !self->released) {
		self->released = TRUE;
		bundle = (LfEffectBundle *)g_object_ref(self->bundle);
		caster = (LfEntity *)g_object_ref(self->caster);
		lf_spell_cast_release(self, caster, bundle);
	}
	if (self->step >= LF_CASTING_ANIM_STEPS)
		stop_animation(self);
}

/* the caster went away mid-cast: forget the cast */
static gboolean
animation_alive(LfSpellCast *self)
{
	if (self->step < 0)
		return FALSE;
	if (self->caster == NULL || self->bundle == NULL) {
		stop_animation(self);
		return FALSE;
	}
	return TRUE;
}

void
lf_spell_cast_finish_private(LfSpellCast *self)
{
	g_return_if_fail(LF_IS_SPELL_CAST(self));

	while (animation_alive(self))
		advance_step(self);
}

LfEffectElement
lf_spell_cast_get_element_private(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), LF_EFFECT_ELEMENT_NONE);

	return self->step >= 0 ? self->element : LF_EFFECT_ELEMENT_NONE;
}

/* ------------------------------------------------------------------ */
/* spell lights                                                         */

static gboolean
spell_lighting(LfSpellCast *self)
{
	gboolean on;

	on = FALSE;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), "enhancements-spell-lighting", &on,
		             NULL);
	return on;
}

/* the missiles', the hand's and the glowing enemies' lights for this tick (LfLighting) */
static void
update_lights(LfSpellCast *self)
{
	g_autoptr(GArray) lights = NULL;
	LfLighting *lighting;
	LfSceneLight light;
	guint i;

	if (self->session == NULL)
		return;
	lighting = lf_session_get_lighting(self->session);
	if (lighting == NULL)
		return;
	lights = g_array_new(FALSE, TRUE, sizeof(LfSceneLight));
	if (spell_lighting(self)) {
		for (i = 0; i < self->missiles->len; i++) {
			LfMissile *missile;
			gboolean impacted;

			missile = LF_MISSILE(g_ptr_array_index(self->missiles, i));
			impacted = lf_missile_has_impacted(missile);
			memset(&light, 0, sizeof(light));
			light.kind = (LfSceneLightKind)0;
			light.texture_archive = -1;
			light.texture_record = -1;
			lf_missile_get_position(missile, light.position);
			lf_casting_element_color(lf_missile_get_element(missile), light.color);
			light.radius = LF_CASTING_LIGHT_RADIUS *
			               (impacted ? LF_CASTING_LIGHT_IMPACT_FACTOR : 1.0f);
			light.intensity = LF_CASTING_LIGHT_INTENSITY *
			                  (impacted ? LF_CASTING_LIGHT_IMPACT_FACTOR : 1.0f);
			g_array_append_val(lights, light);
		}
		if (self->step >= 0 && self->caster != NULL) {
			gfloat direction[3];

			memset(&light, 0, sizeof(light));
			light.texture_archive = -1;
			light.texture_record = -1;
			lf_casting_aim(self->session, self->caster, light.position, direction);
			light.position[0] += direction[0] * 0.5f;
			light.position[1] += direction[1] * 0.5f - 0.3f;
			light.position[2] += direction[2] * 0.5f;
			lf_casting_element_color(self->element, light.color);
			light.radius = LF_CASTING_HAND_LIGHT_RADIUS;
			light.intensity = LF_CASTING_HAND_LIGHT_INTENSITY;
			g_array_append_val(lights, light);
		}
	}
	/* M7 (enemy AI lane request 7): glowing enemies carry a light aura
	 * (DFU MobileEnemy.GlowColor, LightAura 0.3 m above the sprite's
	 * middle), a torch's reach at the definition's glow scale */
	if (lf_session_get_entities(self->session) != NULL) {
		LfEntityManager *entities;

		entities = lf_session_get_entities(self->session);
		for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
			LfEntity *entity;
			LfMobileBillboard *billboard;
			gfloat scale;

			entity = lf_entity_manager_get_entity(entities, i);
			if (!LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
				continue;
			billboard = lf_enemy_get_billboard(LF_ENEMY(entity));
			memset(&light, 0, sizeof(light));
			if (billboard == NULL || !lf_mobile_billboard_get_glow(billboard, light.color, &scale) ||
			    scale <= 0.0f)
				continue;
			light.texture_archive = -1;
			light.texture_record = -1;
			lf_entity_get_position(entity, light.position);
			light.position[1] += 1.0f + 0.3f;
			light.radius = LF_LIGHTING_TORCH_RADIUS;
			light.intensity = scale;
			g_array_append_val(lights, light);
		}
	}
	lf_lighting_set_cast_lights(lighting, (const LfSceneLight *)(gconstpointer)lights->data,
	                             lights->len);
}

/* ------------------------------------------------------------------ */
/* the tick                                                             */

void
lf_spell_cast_update(
	LfSpellCast *self,
	gdouble      delta
){
	g_autoptr(LfSpellCast) hold = NULL;
	g_autoptr(GPtrArray) snapshot = NULL;
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));

	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	hold = (LfSpellCast *)g_object_ref(self);

	/* --- the animation: a step every LF_SPELL_CAST_FRAME_SECONDS --- */
	if (animation_alive(self)) {
		self->timer += delta;
		while (animation_alive(self) && self->timer >= LF_SPELL_CAST_FRAME_SECONDS) {
			self->timer -= LF_SPELL_CAST_FRAME_SECONDS;
			advance_step(self);
		}
	}

	/* --- the missiles (impacts may add or remove entities) --- */
	snapshot = g_ptr_array_new_full(self->missiles->len, g_object_unref);
	for (i = 0; i < self->missiles->len; i++)
		g_ptr_array_add(snapshot, g_object_ref(g_ptr_array_index(self->missiles, i)));
	for (i = 0; i < snapshot->len; i++)
		lf_missile_step(LF_MISSILE(g_ptr_array_index(snapshot, i)), self->session,
		                (gfloat)delta);
	i = 0;
	while (i < self->missiles->len) {
		if (lf_missile_is_finished(LF_MISSILE(g_ptr_array_index(self->missiles, i))))
			g_ptr_array_remove_index(self->missiles, i);
		else
			i++;
	}

	update_lights(self);
}

gboolean
lf_spell_cast_is_casting(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), FALSE);

	return self->step >= 0;
}

gint
lf_spell_cast_get_frame(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), -1);

	return self->step;
}

/* 0 at the start, 1 at @last, 0.5 at @hit */
static gfloat
action_progress(
	gint frame,
	gint hit,
	gint last
){
	if (frame < 0)
		frame = 0;
	if (last < 1)
		return frame > 0 ? 1.0f : 0.0f;
	if (hit < 1)
		hit = 1;
	if (hit > last)
		hit = last;
	if (frame >= last)
		return 1.0f;
	if (frame <= hit)
		return 0.5f * (gfloat)frame / (gfloat)hit;
	return 0.5f + 0.5f * ((gfloat)(frame - hit) / (gfloat)(last - hit));
}

gfloat
lf_spell_cast_get_action_progress(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), -1.0f);

	if (self->step < 0)
		return -1.0f;
	return action_progress(self->step, LF_SPELL_CAST_RELEASE_FRAME, LF_CASTING_ANIM_STEPS - 1);
}

guint
lf_spell_cast_get_missile_count(LfSpellCast *self)
{
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), 0);

	return self->missiles->len;
}

LfMissile *
lf_spell_cast_get_missile(
	LfSpellCast *self,
	guint        index
){
	g_return_val_if_fail(LF_IS_SPELL_CAST(self), NULL);

	if (index >= self->missiles->len)
		return NULL;
	return LF_MISSILE(g_ptr_array_index(self->missiles, index));
}

void
lf_spell_cast_add_missile(
	LfSpellCast *self,
	LfMissile   *missile
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_MISSILE(missile));

	g_ptr_array_add(self->missiles, g_object_ref(missile));
}

/*
 * Missiles go; an animation in progress stops, and its caster's manager
 * is told the spell is gone (lf_effect_manager_spell_released()) so it
 * does not wait for a release that never comes.
 */
void
lf_spell_cast_clear(LfSpellCast *self)
{
	g_autoptr(LfEntity) caster = NULL;
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));

	g_ptr_array_set_size(self->missiles, 0);
	if (self->step >= 0 && !self->released && self->caster != NULL)
		caster = (LfEntity *)g_object_ref(self->caster);
	stop_animation(self);
	if (caster != NULL)
		lf_effect_manager_spell_released(lf_entity_get_effects(caster));
	for (i = 0; i < N_ELEMENTS; i++) {
		if (self->trails[i] != NULL)
			lrg_particle_system_clear(self->trails[i]);
	}
	update_lights(self);
}

void
lf_spell_cast_translate(
	LfSpellCast  *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(offset != NULL);

	for (i = 0; i < self->missiles->len; i++)
		lf_missile_translate(LF_MISSILE(g_ptr_array_index(self->missiles, i)), offset);
	/* the trails' particles are presentation: they restart */
	for (i = 0; i < N_ELEMENTS; i++) {
		if (self->trails[i] != NULL)
			lrg_particle_system_clear(self->trails[i]);
	}
}

/* ------------------------------------------------------------------ */
/* presentation: missiles and trails                                    */

/* a trail system per element: additive glowing dots in its colour */
static LrgParticleSystem *
get_trail(
	LfSpellCast     *self,
	LfEffectElement  element
){
	g_autoptr(LrgParticleEmitter) emitter = NULL;
	LrgParticleSystem *system;
	gfloat rgb[3];
	guint slot;

	slot = element_slot(element);
	if (self->trails[slot] != NULL)
		return self->trails[slot];

	lf_casting_element_color(element, rgb);
	system = lrg_particle_system_new(TRAIL_CAPACITY);
	lrg_particle_system_set_blend_mode(system, LRG_PARTICLE_BLEND_ADDITIVE);
	emitter = lrg_particle_emitter_new();
	lrg_particle_emitter_set_emission_shape(emitter, LRG_EMISSION_SHAPE_CIRCLE);
	lrg_particle_emitter_set_shape_radius(emitter, 0.12f);
	lrg_particle_emitter_set_emission_rate(emitter, 0.0f);
	lrg_particle_emitter_set_initial_speed(emitter, 0.05f, 0.35f);
	lrg_particle_emitter_set_initial_lifetime(emitter, TRAIL_LIFE * 0.6f, TRAIL_LIFE);
	lrg_particle_emitter_set_initial_size(emitter, TRAIL_SIZE * 0.6f, TRAIL_SIZE);
	/* brighter than the light colour: additive dots read as glow */
	lrg_particle_emitter_set_start_color(emitter, MIN(rgb[0] * 1.6f + 0.15f, 1.0f),
	                                     MIN(rgb[1] * 1.6f + 0.15f, 1.0f),
	                                     MIN(rgb[2] * 1.6f + 0.15f, 1.0f), 0.85f);
	lrg_particle_system_add_emitter(system, emitter);
	lrg_particle_system_play(system);
	self->trails[slot] = system;
	return system;
}

/* the batch material of an archive's record and frame */
static guint
material_of(
	guint archive,
	guint record,
	guint frame
){
	return archive * 10000u + record * 100u + frame;
}

/*
 * The billboard of one missile: record 0 flying (5 fps, looping), record
 * 1 after the impact (15 fps, held on its last frame), DFU's missile
 * billboards facing the camera about Y.
 */
static void
add_missile_billboard(
	LfSpellCast *self,
	LfAssets    *assets,
	LfMissile   *missile
){
	g_autofree gchar *key = NULL;
	LfTextureFile *file;
	GrlTexture *texture;
	GrlVector3 position;
	gfloat centre[3];
	gfloat width;
	gfloat height;
	gfloat impact_age;
	guint archive;
	guint record;
	guint frames;
	guint frame;
	guint index;

	archive = lf_casting_missile_archive(lf_missile_get_element(missile));
	impact_age = lf_missile_get_impact_age_private(missile);
	record = impact_age >= 0.0f ? 1u : 0u;
	key = g_strdup_printf("TEXTURE.%u/%u", archive, record);
	if (g_hash_table_contains(self->failed, key))
		return;
	file = lf_assets_get_texture_file(assets, archive, NULL);
	frames = file != NULL && record < lf_texture_file_get_record_count(file)
	         ? lf_texture_file_get_frame_count(file, record) : 0;
	if (frames == 0 || !lf_assets_get_billboard_size(assets, archive, record, &width, &height,
	                                                 NULL)) {
		g_debug("spell cast: %s not available", key);
		g_hash_table_add(self->failed, g_steal_pointer(&key));
		return;
	}
	if (record == 0)
		frame = (guint)floorf(lf_missile_get_age(missile) * LF_CASTING_MISSILE_FPS) % frames;
	else
		frame = MIN((guint)floorf((lf_missile_get_age(missile) - impact_age) *
		                          LF_CASTING_IMPACT_FPS), frames - 1);
	texture = lf_assets_get_texture(assets, archive, record, frame, TRUE, NULL);
	if (texture == NULL)
		return;
	lrg_billboard_batch_set_material_texture(self->batch, material_of(archive, record, frame),
	                                         texture);

	/* centred on the missile: the pivot is the bottom centre */
	lf_missile_get_position(missile, centre);
	position.x = centre[0];
	position.y = centre[1] - height * 0.5f;
	position.z = centre[2];
	index = lrg_billboard_batch_add(self->batch, material_of(archive, record, frame), &position,
	                                width, height);
	lrg_billboard_batch_set_emissive(self->batch, index, TRUE);
}

/* the trails follow the flying missiles; particles age by draw time */
static void
step_trails(
	LfSpellCast *self,
	gdouble      dt
){
	guint i;

	for (i = 0; i < self->missiles->len; i++) {
		LfMissile *missile;
		LrgParticleSystem *system;
		gfloat position[3];
		guint slot;
		guint count;

		missile = LF_MISSILE(g_ptr_array_index(self->missiles, i));
		if (lf_missile_has_impacted(missile))
			continue;
		slot = element_slot(lf_missile_get_element(missile));
		system = get_trail(self, lf_missile_get_element(missile));
		self->emit_debt[slot] += dt * TRAIL_RATE;
		count = (guint)floor(self->emit_debt[slot]);
		self->emit_debt[slot] -= (gdouble)count;
		lf_missile_get_position(missile, position);
		if (count > 0)
			lrg_particle_system_emit_at(system, position[0], position[1], position[2], count);
	}
	for (i = 0; i < N_ELEMENTS; i++) {
		if (self->trails[i] != NULL)
			lrg_particle_system_update(self->trails[i], (gfloat)dt);
	}
}

void
lf_spell_cast_draw(
	LfSpellCast  *self,
	LfAssets     *assets,
	const gfloat *eye
){
	GrlVector3 camera;
	gdouble now;
	gdouble dt;
	guint i;

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	/* --- the particles advance by the session time since the last draw --- */
	now = self->session != NULL ? lf_session_get_time(self->session) : 0.0;
	dt = self->last_draw >= 0.0 ? CLAMP(now - self->last_draw, 0.0, TRAIL_MAX_STEP) : 0.0;
	self->last_draw = now;
	step_trails(self, dt);

	/* --- the missile billboards --- */
	if (self->missiles->len > 0) {
		if (self->batch == NULL) {
			self->batch = lrg_billboard_batch_new();
			lrg_billboard_batch_set_mode(self->batch, LRG_BILLBOARD_MODE_AXIS_Y);
		}
		lrg_billboard_batch_clear(self->batch);
		for (i = 0; i < self->missiles->len; i++)
			add_missile_billboard(self, assets, LF_MISSILE(g_ptr_array_index(self->missiles, i)));
		camera.x = eye[0];
		camera.y = eye[1];
		camera.z = eye[2];
		lrg_billboard_batch_draw(self->batch, &camera);
	}

	/* --- the trails (libregnum's particle billboard renderer) --- */
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	if (self->renderer == NULL)
		self->renderer = lrg_particle_billboard_renderer_new();
	if (self->camera == NULL)
		self->camera = grl_camera3d_new();
	grl_camera3d_set_position_xyz(self->camera, eye[0], eye[1], eye[2]);
	for (i = 0; i < N_ELEMENTS; i++) {
		if (self->trails[i] != NULL && lrg_particle_system_get_active_count(self->trails[i]) > 0)
			lrg_particle_billboard_renderer_draw(self->renderer, self->trails[i], self->camera);
	}
#endif
}

/* ------------------------------------------------------------------ */
/* presentation: the hands                                              */

static LfCifRciFile *
get_file(
	LfSpellCast *self,
	LfAssets    *assets,
	const gchar *name
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LfCifRciFile *file;

	file = (LfCifRciFile *)g_hash_table_lookup(self->files, name);
	if (file != NULL || g_hash_table_contains(self->failed, name))
		return file;
	bytes = lf_vfs_map_arena2(lf_assets_get_vfs(assets), name, &error);
	if (bytes != NULL)
		file = lf_cif_rci_file_new_from_bytes(bytes, name, &error);
	if (file == NULL) {
		g_debug("spell cast: %s: %s", name, error != NULL ? error->message : "not available");
		g_hash_table_add(self->failed, g_strdup(name));
		return NULL;
	}
	g_hash_table_insert(self->files, g_strdup(name), file);
	return file;
}

/* the uploaded texture of a CIF record (spell CIFs: one frame each) */
static GrlTexture *
get_hand_texture(
	LfSpellCast  *self,
	LfAssets     *assets,
	LfCifRciFile *file,
	const gchar  *name,
	guint         record
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfIndexedImage) indexed = NULL;
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree gchar *key = NULL;
	GrlTexture *texture;
	LfPalette *palette;

	key = g_strdup_printf("%s/%u", name, record);
	/* G7: the replacement packs changed (lf_assets_reload_textures()): decoded again */
	if (self->generation != lf_assets_get_generation(assets)) {
		self->generation = lf_assets_get_generation(assets);
		g_hash_table_remove_all(self->textures);
		g_hash_table_remove_all(self->failed);
	}
	texture = (GrlTexture *)g_hash_table_lookup(self->textures, key);
	if (texture != NULL || g_hash_table_contains(self->failed, key))
		return texture;

	/* a pack's hand first (FPSSpellCasting: TryImportCifRci, frame 0) */
	image = lf_assets_load_cif_replacement(assets, name, record, 0, -1);
	if (image == NULL) {
		indexed = lf_cif_rci_file_get_frame(file, record, 0, &error);
		palette = indexed != NULL ? lf_assets_get_palette(assets, &error) : NULL;
		if (indexed == NULL || palette == NULL) {
			g_debug("spell cast: %s: %s", key, error != NULL ? error->message : "no frame");
			g_hash_table_add(self->failed, g_steal_pointer(&key));
			return NULL;
		}
		rgba = lf_indexed_image_to_rgba(indexed, palette, 0);
		image = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
		                                  (gint)lf_indexed_image_get_height(indexed),
		                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
		                                  (const guint8 *)g_bytes_get_data(rgba, NULL));
	}
	texture = image != NULL ? grl_texture_new_from_image(image) : NULL;
	if (texture == NULL) {
		g_hash_table_add(self->failed, g_steal_pointer(&key));
		return NULL;
	}
	grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	g_hash_table_insert(self->textures, g_steal_pointer(&key), texture);
	return texture;
}

static void
draw_hand(
	GrlTexture   *texture,
	const gfloat *rect,
	gboolean      mirrored
){
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor white;

	src.x = 0.0f;
	src.y = 0.0f;
	src.width = (gfloat)grl_texture_get_width(texture) * (mirrored ? -1.0f : 1.0f);
	src.height = (gfloat)grl_texture_get_height(texture);
	dst.x = rect[0];
	dst.y = rect[1];
	dst.width = rect[2];
	dst.height = rect[3];
	origin.x = 0.0f;
	origin.y = 0.0f;
	white.r = 255;
	white.g = 255;
	white.b = 255;
	white.a = 255;
	grl_draw_texture_pro(texture, &src, &dst, &origin, 0.0f, &white);
}

void
lf_spell_cast_set_hand_offset(
	LfSpellCast *self,
	gfloat       pixels
){
	g_return_if_fail(LF_IS_SPELL_CAST(self));

	self->hand_offset = isfinite(pixels) && pixels > 0.0f ? pixels : 0.0f;
}

void
lf_spell_cast_draw_hand(
	LfSpellCast *self,
	LfAssets    *assets,
	gint         screen_width,
	gint         screen_height
){
	LfCifRciFile *file;
	GrlTexture *texture;
	const gchar *name;
	LfHandedness handedness;
	gfloat left[4];
	gfloat right[4];
	guint width;
	guint height;
	gint record;

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_ASSETS(assets));

	if (self->step < 0 || screen_width <= 0 || screen_height <= 0)
		return;
	name = lf_casting_anim_filename(self->element);
	record = lf_casting_anim_record(self->step);
	if (name == NULL || record < 0)
		return;
	file = get_file(self, assets, name);
	if (file == NULL || (guint)record >= lf_cif_rci_file_get_record_count(file) ||
	    !lf_cif_rci_file_get_size(file, (guint)record, &width, &height))
		return;
	texture = get_hand_texture(self, assets, file, name, (guint)record);
	if (texture == NULL)
		return;

	handedness = LF_HANDEDNESS_RIGHT;
	if (self->session != NULL)
		g_object_get(lf_session_get_config(self->session), "controls-handedness", &handedness,
		             NULL);
	lf_casting_hand_layout(self->element, record, (gint)width, (gint)height,
	                       (gfloat)screen_width, (gfloat)screen_height,
	                       handedness == LF_HANDEDNESS_LEFT, left, right);
	left[1] -= self->hand_offset;
	right[1] -= self->hand_offset;
	draw_hand(texture, left, handedness == LF_HANDEDNESS_LEFT);
	draw_hand(texture, right, handedness != LF_HANDEDNESS_LEFT);
}

/*
 * lf_spell_cast_get_readied_element:
 * M11 (U11.5): the element whose hands are held up: the player's ready
 * spell's while no cast animation plays.
 */
gboolean
lf_spell_cast_get_readied_element(
	LfSpellCast     *self,
	LfEffectElement *out_element
){
	LfEffectBundle *ready;
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_SPELL_CAST(self), FALSE);

	if (self->step >= 0 || self->session == NULL || lf_session_is_player_dead(self->session))
		return FALSE;
	player = lf_session_get_player(self->session);
	ready = player != NULL ? lf_effect_manager_get_ready_spell(lf_entity_get_effects(LF_ENTITY(player)))
	                       : NULL;
	if (ready == NULL || lf_effect_bundle_get_settings(ready) == NULL)
		return FALSE;
	if (out_element != NULL)
		*out_element = lf_effect_bundle_get_settings(ready)->element;
	return TRUE;
}

/*
 * lf_spell_cast_draw_readied_hands:
 * M11 (U11.5, re-derived from the "readied hands" idea of Daggerfall
 * Unity's community mods): while a spell is ready the hands of its
 * element stand on the first cast frame, lowered a fifth of their height
 * and breathing up and down a little, so the player sees what is held.
 */
void
lf_spell_cast_draw_readied_hands(
	LfSpellCast *self,
	LfAssets    *assets,
	gint         screen_width,
	gint         screen_height
){
	LfEffectElement element;
	LfCifRciFile *file;
	GrlTexture *texture;
	const gchar *name;
	LfHandedness handedness;
	gfloat left[4];
	gfloat right[4];
	gfloat lower;
	guint width;
	guint height;
	gint record;

	g_return_if_fail(LF_IS_SPELL_CAST(self));
	g_return_if_fail(LF_IS_ASSETS(assets));

	if (screen_width <= 0 || screen_height <= 0 ||
	    !lf_spell_cast_get_readied_element(self, &element))
		return;
	name = lf_casting_anim_filename(element);
	record = lf_casting_anim_record(0);
	if (name == NULL || record < 0)
		return;
	file = get_file(self, assets, name);
	if (file == NULL || (guint)record >= lf_cif_rci_file_get_record_count(file) ||
	    !lf_cif_rci_file_get_size(file, (guint)record, &width, &height))
		return;
	texture = get_hand_texture(self, assets, file, name, (guint)record);
	if (texture == NULL)
		return;

	handedness = LF_HANDEDNESS_RIGHT;
	g_object_get(lf_session_get_config(self->session), "controls-handedness", &handedness, NULL);
	lf_casting_hand_layout(element, record, (gint)width, (gint)height, (gfloat)screen_width,
	                       (gfloat)screen_height, handedness == LF_HANDEDNESS_LEFT, left, right);
	/* lowered by a fifth, breathing a fortieth (a 2.5 s cycle) */
	lower = left[3] * (0.2f + 0.025f * sinf((gfloat)lf_session_get_time(self->session) *
	                                        2.0f * (gfloat)G_PI / 2.5f));
	left[1] += lower - self->hand_offset;
	right[1] += lower - self->hand_offset;
	draw_hand(texture, left, handedness == LF_HANDEDNESS_LEFT);
	draw_hand(texture, right, handedness != LF_HANDEDNESS_LEFT);
}

void
lf_spell_cast_release_gpu(LfSpellCast *self)
{
	g_return_if_fail(LF_IS_SPELL_CAST(self));

	g_hash_table_remove_all(self->textures);
	g_clear_object(&self->batch);
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	if (self->renderer != NULL)
		lrg_particle_billboard_renderer_release_gpu(self->renderer);
#endif
}
