/*
 * lf-actor.c - what a bot brain drives: a player-capable body
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  The interface's dispatchers and the actions every
 * actor shares, built on its #LfEntity: the taunt (the foe's AI turns
 * on the body), the heal (a Heal-Health spell priced by the game's
 * cost formula and delivered through the target's effect manager) and
 * the healing potion (lf_potion_drink()).
 */

#include "librefall.h"
#include "bots/lf-actor.h"

#include <math.h>
#include <string.h>

G_DEFINE_INTERFACE(LfActor, lf_actor, G_TYPE_OBJECT)

/* the heal spell's magnitude: base, plus per caster level */
#define HEAL_BASE_MIN (5)
#define HEAL_BASE_MAX (10)
#define HEAL_PLUS_MIN (1)
#define HEAL_PLUS_MAX (3)

/* metres between two points */
static gfloat
distance3(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
	             (a[2] - b[2]) * (a[2] - b[2]));
}

static void
lf_actor_default_init(LfActorInterface *iface)
{
	(void)iface;
}

/* --- dispatchers --- */

const gchar *
lf_actor_get_name(LfActor *self)
{
	LfActorInterface *iface;
	const gchar *name;

	g_return_val_if_fail(LF_IS_ACTOR(self), "");

	iface = LF_ACTOR_GET_IFACE(self);
	name = iface->get_name != NULL ? iface->get_name(self) : NULL;
	return name != NULL ? name : "";
}

LfEntity *
lf_actor_get_entity(LfActor *self)
{
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	return iface->get_entity != NULL ? iface->get_entity(self) : NULL;
}

LfSession *
lf_actor_get_session(LfActor *self)
{
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	return iface->get_session != NULL ? iface->get_session(self) : NULL;
}

void
lf_actor_move_to(
	LfActor      *self,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	LfActorInterface *iface;

	g_return_if_fail(LF_IS_ACTOR(self));

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->move_to != NULL)
		iface->move_to(self, point, tolerance, run);
}

void
lf_actor_engage(
	LfActor  *self,
	LfEntity *target,
	gfloat    aim_error
){
	LfActorInterface *iface;

	g_return_if_fail(LF_IS_ACTOR(self));
	g_return_if_fail(target == NULL || LF_IS_ENTITY(target));

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->engage != NULL)
		iface->engage(self, target, isfinite(aim_error) ? CLAMP(aim_error, 0.0f, 90.0f) : 0.0f);
}

LfEntity *
lf_actor_get_engaged(LfActor *self)
{
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	return iface->get_engaged != NULL ? iface->get_engaged(self) : NULL;
}

void
lf_actor_tick(
	LfActor *self,
	gdouble  delta
){
	LfActorInterface *iface;

	g_return_if_fail(LF_IS_ACTOR(self));

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->tick != NULL)
		iface->tick(self, delta);
}

gboolean
lf_actor_take(
	LfActor     *self,
	LfContainer *container,
	LfItem      *item
){
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(LF_IS_CONTAINER(container), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	iface = LF_ACTOR_GET_IFACE(self);
	return iface->take != NULL && iface->take(self, container, item);
}

void
lf_actor_say(
	LfActor     *self,
	const gchar *line
){
	LfActorInterface *iface;
	LfSession *session;

	g_return_if_fail(LF_IS_ACTOR(self));

	if (line == NULL || *line == '\0')
		return;
	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->say != NULL) {
		iface->say(self, line);
		return;
	}
	/* the default channel: the message line */
	session = lf_actor_get_session(self);
	if (session != NULL) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf("%s: %s", lf_actor_get_name(self), line);
		lf_session_post_message(session, text);
	}
}

gboolean
lf_actor_closes_in(LfActor *self)
{
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);

	iface = LF_ACTOR_GET_IFACE(self);
	return iface->closes_in != NULL && iface->closes_in(self);
}

/* --- shared actions --- */

gboolean
lf_actor_get_position(
	LfActor *self,
	gfloat  *out_feet
){
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(out_feet != NULL, FALSE);

	entity = lf_actor_get_entity(self);
	if (entity == NULL) {
		memset(out_feet, 0, sizeof(gfloat) * 3);
		return FALSE;
	}
	lf_entity_get_position(entity, out_feet);
	return TRUE;
}

gboolean
lf_actor_is_alive(LfActor *self)
{
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);

	entity = lf_actor_get_entity(self);
	return entity != NULL && !lf_entity_is_dead(entity) && lf_entity_get_health(entity) > 0;
}

gdouble
lf_actor_get_health_fraction(LfActor *self)
{
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_ACTOR(self), 0.0);

	if (!lf_actor_is_alive(self))
		return 0.0;
	entity = lf_actor_get_entity(self);
	return (gdouble)lf_entity_get_health(entity) / (gdouble)MAX(lf_entity_get_max_health(entity), 1);
}

gboolean
lf_actor_taunt(
	LfActor  *self,
	LfEntity *foe
){
	LfEnemyAi *ai;
	LfEntity *body;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(foe == NULL || LF_IS_ENTITY(foe), FALSE);

	body = lf_actor_get_entity(self);
	if (body == NULL || foe == NULL || !LF_IS_ENEMY(foe) || lf_entity_is_dead(foe) || foe == body)
		return FALSE;
	ai = lf_enemy_get_ai(LF_ENEMY(foe));
	if (ai == NULL)
		return FALSE;
	/* a passive foe taunted is a foe that fights */
	lf_enemy_set_hostile(LF_ENEMY(foe), TRUE);
	lf_enemy_ai_set_target(ai, body);
	return lf_enemy_ai_get_target(ai) == body;
}

/* the heal spell, at range (the magnitude grows with the caster's level) */
static LfEffectBundleSettings *
heal_settings(void)
{
	LfEffectBundleSettings *settings;
	LfEffectSettings effect;

	settings = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, LF_EFFECT_TARGET_SINGLE_AT_RANGE,
	                                         LF_EFFECT_ELEMENT_MAGIC);
	lf_effect_bundle_settings_set_name(settings, "Mend");
	lf_effect_settings_init_default(&effect);
	effect.magnitude_base_min = HEAL_BASE_MIN;
	effect.magnitude_base_max = HEAL_BASE_MAX;
	effect.magnitude_plus_min = HEAL_PLUS_MIN;
	effect.magnitude_plus_max = HEAL_PLUS_MAX;
	effect.magnitude_per_level = 1;
	lf_effect_bundle_settings_add_effect(settings, LF_EFFECT_KEY_HEAL_HEALTH, &effect);
	return settings;
}

/* the caster's registry, NULL without magic */
static LfEffectRegistry *
actor_registry(LfActor *self)
{
	LfEntity *entity;
	LfEffectManager *effects;

	entity = lf_actor_get_entity(self);
	effects = entity != NULL ? lf_entity_get_effects(entity) : NULL;
	return effects != NULL ? lf_effect_manager_get_registry(effects) : NULL;
}

gint
lf_actor_get_heal_cost(LfActor *self)
{
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	LfEffectRegistry *registry;
	gint points;

	g_return_val_if_fail(LF_IS_ACTOR(self), -1);

	registry = actor_registry(self);
	if (registry == NULL)
		return -1;
	settings = heal_settings();
	points = 0;
	lf_magic_total_costs(registry, settings, lf_actor_get_entity(self), NULL, &points);
	return points;
}

gint
lf_actor_cast_heal(
	LfActor   *self,
	LfEntity  *target,
	GError   **error
){
	g_autoptr(LfEffectBundleSettings) settings = NULL;
	g_autoptr(LfEffectBundle) bundle = NULL;
	LfEffectManager *effects;
	LfEntity *caster;
	gfloat a[3];
	gfloat b[3];
	gint cost;
	gint before;

	g_return_val_if_fail(LF_IS_ACTOR(self), -1);
	g_return_val_if_fail(LF_IS_ENTITY(target), -1);
	g_return_val_if_fail(error == NULL || *error == NULL, -1);

	caster = lf_actor_get_entity(self);
	cost = lf_actor_get_heal_cost(self);
	if (caster == NULL || cost < 0 || lf_entity_get_effects(target) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "no magic to heal with");
		return -1;
	}
	if (!lf_actor_is_alive(self) || lf_entity_is_dead(target)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the dead cannot be healed");
		return -1;
	}
	if (lf_entity_get_magicka(caster) < cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s needs %d spell points to heal",
		            lf_actor_get_name(self), cost);
		return -1;
	}
	lf_entity_get_position(caster, a);
	lf_entity_get_position(target, b);
	if (distance3(a, b) > LF_ACTOR_HEAL_RANGE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "out of reach");
		return -1;
	}

	/* --- pay, then the spell lands on the target's effect manager --- */
	lf_entity_set_magicka(caster, lf_entity_get_magicka(caster) - cost);
	/* priced at range above; delivered as a caster-only bundle, which is
	 * what keeps the target's saving throw (lf_effect_get_magnitude()
	 * rolls one for every other target) off a friend's heal */
	settings = heal_settings();
	settings->target = LF_EFFECT_TARGET_CASTER;
	bundle = lf_effect_bundle_new(settings, caster);
	effects = lf_entity_get_effects(target);
	before = lf_entity_get_health(target);
	/* a friend's heal is welcome: no saving throw, reflection or
	 * resistance, and it always lands (the potions' flags) */
	lf_effect_manager_assign_bundle(effects, bundle,
	                                LF_ASSIGN_FLAGS_BYPASS_SAVING_THROWS | LF_ASSIGN_FLAGS_BYPASS_CHANCE);
	return MAX(lf_entity_get_health(target) - before, 0);
}

LfItem *
lf_actor_find_healing_potion(LfActor *self)
{
	LfItemCollection *items;
	LfEffectRegistry *registry;
	LfEntity *entity;
	guint i;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	entity = lf_actor_get_entity(self);
	registry = actor_registry(self);
	items = entity != NULL ? lf_entity_get_items(entity) : NULL;
	if (items == NULL || registry == NULL)
		return NULL;
	for (i = 0; i < lf_item_collection_get_count(items); i++) {
		LfEffect *effect;
		LfItem *item;
		gint recipe;

		item = lf_item_collection_get_item(items, i);
		recipe = lf_item_get_potion_recipe(item);
		if (recipe == 0 || lf_item_get_group(item) != LF_ITEM_GROUP_USELESS_ITEMS1)
			continue;
		effect = lf_effect_registry_get_recipe_effect(registry, recipe);
		if (effect != NULL && g_strcmp0(lf_effect_get_key(effect), LF_EFFECT_KEY_HEAL_HEALTH) == 0)
			return item;
	}
	return NULL;
}

gboolean
lf_actor_drink_potion(
	LfActor  *self,
	LfItem   *potion,
	GError  **error
){
	LfEntity *entity;
	LfEffectManager *effects;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(potion), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	entity = lf_actor_get_entity(self);
	effects = entity != NULL ? lf_entity_get_effects(entity) : NULL;
	if (effects == NULL || !lf_actor_is_alive(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s cannot drink now", lf_actor_get_name(self));
		return FALSE;
	}
	if (!lf_item_collection_contains(lf_entity_get_items(entity), potion)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the potion is not carried");
		return FALSE;
	}
	return lf_potion_drink(effects, potion, lf_entity_get_items(entity), error);
}
