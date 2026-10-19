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
 * the healing potion (lf_potion_drink()).  U17.3 added the senses an
 * actor outside a session supplies itself (its bodies, piles, foes'
 * targets) and the actions it does its own way (taunt, heal, rest);
 * each defaults to the session's, so the offline actors are unchanged.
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

/* =========================================================================
 * LfBotPile
 * ========================================================================= */

typedef struct {
	guint64   id;
	gchar    *name;
	gint      value;
	gboolean  currency;
	LfItem   *item;
} PileItem;

struct _LfBotPile {
	gint         ref_count;
	guint64      id;
	gfloat       position[3];
	LfEntity    *owner;
	LfContainer *container;
	GArray      *items;       /* PileItem */
};

G_DEFINE_BOXED_TYPE(LfBotPile, lf_bot_pile, lf_bot_pile_ref, lf_bot_pile_unref)

static void
pile_item_clear(gpointer data)
{
	PileItem *item;

	item = (PileItem *)data;
	g_free(item->name);
	g_clear_object(&item->item);
}

LfBotPile *
lf_bot_pile_new(
	guint64       id,
	const gfloat *position,
	LfEntity     *owner
){
	LfBotPile *self;

	g_return_val_if_fail(position != NULL, NULL);
	g_return_val_if_fail(owner == NULL || LF_IS_ENTITY(owner), NULL);

	self = g_new0(LfBotPile, 1);
	self->ref_count = 1;
	self->id = id;
	memcpy(self->position, position, sizeof(self->position));
	self->owner = owner != NULL ? (LfEntity *)g_object_ref(owner) : NULL;
	self->items = g_array_new(FALSE, TRUE, sizeof(PileItem));
	g_array_set_clear_func(self->items, pile_item_clear);
	return self;
}

LfBotPile *
lf_bot_pile_ref(LfBotPile *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_bot_pile_unref(LfBotPile *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_clear_object(&self->owner);
	g_clear_object(&self->container);
	g_array_unref(self->items);
	g_free(self);
}

void
lf_bot_pile_add_item(
	LfBotPile   *self,
	guint64      item_id,
	const gchar *name,
	gint         value,
	gboolean     currency,
	LfItem      *item
){
	PileItem entry;

	g_return_if_fail(self != NULL);
	g_return_if_fail(item == NULL || LF_IS_ITEM(item));

	entry.id = item_id;
	entry.name = g_strdup(name != NULL ? name : "");
	entry.value = value;
	entry.currency = currency;
	entry.item = item != NULL ? (LfItem *)g_object_ref(item) : NULL;
	g_array_append_val(self->items, entry);
}

guint64
lf_bot_pile_get_id(LfBotPile *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->id;
}

void
lf_bot_pile_get_position(
	LfBotPile *self,
	gfloat    *out_position
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(out_position != NULL);

	memcpy(out_position, self->position, sizeof(self->position));
}

LfEntity *
lf_bot_pile_get_owner(LfBotPile *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->owner;
}

void
lf_bot_pile_set_container(
	LfBotPile   *self,
	LfContainer *container
){
	g_return_if_fail(self != NULL);
	g_return_if_fail(container == NULL || LF_IS_CONTAINER(container));

	g_set_object(&self->container, container);
}

LfContainer *
lf_bot_pile_get_container(LfBotPile *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->container;
}

guint
lf_bot_pile_get_count(LfBotPile *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->items->len;
}

guint64
lf_bot_pile_get_item(
	LfBotPile *self,
	guint      index,
	gint      *out_value,
	gboolean  *out_currency
){
	PileItem *item;

	g_return_val_if_fail(self != NULL, 0);

	if (index >= self->items->len) {
		if (out_value != NULL)
			*out_value = 0;
		if (out_currency != NULL)
			*out_currency = FALSE;
		return 0;
	}
	item = &g_array_index(self->items, PileItem, index);
	if (out_value != NULL)
		*out_value = item->value;
	if (out_currency != NULL)
		*out_currency = item->currency;
	return item->id;
}

const gchar *
lf_bot_pile_get_item_name(
	LfBotPile *self,
	guint      index
){
	g_return_val_if_fail(self != NULL, NULL);

	if (index >= self->items->len)
		return NULL;
	return g_array_index(self->items, PileItem, index).name;
}

LfItem *
lf_bot_pile_find_item(
	LfBotPile *self,
	guint64    item_id
){
	guint i;

	g_return_val_if_fail(self != NULL, NULL);

	for (i = 0; i < self->items->len; i++) {
		PileItem *item;

		item = &g_array_index(self->items, PileItem, i);
		if (item->id == item_id)
			return item->item;
	}
	return NULL;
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

/* --- U17.3: senses and actions with the session's defaults --- */

GPtrArray *
lf_actor_list_bodies(LfActor *self)
{
	LfActorInterface *iface;
	LfEntityManager *manager;
	LfSession *session;
	GPtrArray *bodies;
	guint i;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->list_bodies != NULL)
		return iface->list_bodies(self);
	bodies = g_ptr_array_new();
	session = lf_actor_get_session(self);
	manager = session != NULL ? lf_session_get_entities(session) : NULL;
	if (manager == NULL)
		return bodies;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(manager, i);
		if (entity != NULL)
			g_ptr_array_add(bodies, entity);
	}
	return bodies;
}

gboolean
lf_actor_is_hostile(
	LfActor  *self,
	LfEntity *body
){
	LfActorInterface *iface;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(LF_IS_ENTITY(body), FALSE);

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->is_hostile != NULL)
		return iface->is_hostile(self, body);
	return LF_IS_ENEMY(body) && lf_enemy_is_hostile(LF_ENEMY(body));
}

LfEntity *
lf_actor_get_foe_target(
	LfActor  *self,
	LfEntity *foe
){
	LfActorInterface *iface;
	LfEnemyAi *ai;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);
	g_return_val_if_fail(LF_IS_ENTITY(foe), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->get_foe_target != NULL)
		return iface->get_foe_target(self, foe);
	ai = LF_IS_ENEMY(foe) ? lf_enemy_get_ai(LF_ENEMY(foe)) : NULL;
	return ai != NULL ? lf_enemy_ai_get_target(ai) : NULL;
}

GPtrArray *
lf_actor_list_piles(LfActor *self)
{
	LfActorInterface *iface;
	LfLootSystem *loot;
	LfSession *session;
	GPtrArray *piles;
	guint i;

	g_return_val_if_fail(LF_IS_ACTOR(self), NULL);

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->list_piles != NULL)
		return iface->list_piles(self);
	piles = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bot_pile_unref);
	session = lf_actor_get_session(self);
	loot = session != NULL ? lf_session_get_loot(session) : NULL;
	if (loot == NULL)
		return piles;
	/* the session's containers, their items by uid */
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		LfItemCollection *items;
		LfBotPile *pile;
		gfloat position[3];
		guint j;

		container = lf_loot_system_get_container(loot, i);
		lf_container_get_position(container, position);
		pile = lf_bot_pile_new(lf_container_get_load_id(container), position,
		                       lf_container_get_entity(container));
		lf_bot_pile_set_container(pile, container);
		items = lf_container_get_items(container);
		for (j = 0; j < lf_item_collection_get_count(items); j++) {
			g_autofree gchar *name = NULL;
			LfItem *item;

			item = lf_item_collection_get_item(items, j);
			name = lf_item_get_name(item);
			lf_bot_pile_add_item(pile, lf_item_get_uid(item), name,
			                     lf_item_get_value(item),
			                     lf_item_get_group(item) == LF_ITEM_GROUP_CURRENCY, item);
		}
		g_ptr_array_add(piles, pile);
	}
	return piles;
}

gboolean
lf_actor_take_from_pile(
	LfActor   *self,
	LfBotPile *pile,
	guint64    item_id
){
	LfActorInterface *iface;
	LfItem *item;

	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);
	g_return_val_if_fail(pile != NULL, FALSE);

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->take_from_pile != NULL)
		return iface->take_from_pile(self, pile, item_id);
	item = lf_bot_pile_find_item(pile, item_id);
	if (item == NULL || lf_bot_pile_get_container(pile) == NULL)
		return FALSE;
	return lf_actor_take(self, lf_bot_pile_get_container(pile), item);
}

void
lf_actor_set_resting(
	LfActor  *self,
	gboolean  resting
){
	LfActorInterface *iface;

	g_return_if_fail(LF_IS_ACTOR(self));

	iface = LF_ACTOR_GET_IFACE(self);
	if (iface->set_resting != NULL)
		iface->set_resting(self, resting);
}

gboolean
lf_actor_rests_itself(LfActor *self)
{
	g_return_val_if_fail(LF_IS_ACTOR(self), FALSE);

	return LF_ACTOR_GET_IFACE(self)->set_resting != NULL;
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

	if (LF_ACTOR_GET_IFACE(self)->taunt != NULL)
		return foe != NULL && LF_ACTOR_GET_IFACE(self)->taunt(self, foe);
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

/* G2: how much a heal spell mends at its best (base plus bonus maxima) */
static gint
heal_strength(const LfEffectBundleSettings *spell)
{
	guint i;

	for (i = 0; i < lf_effect_bundle_settings_get_effect_count(spell); i++) {
		const LfEffectEntry *entry;

		entry = lf_effect_bundle_settings_get_effect(spell, i);
		if (entry != NULL && g_strcmp0(entry->key, LF_EFFECT_KEY_HEAL_HEALTH) == 0)
			return entry->settings.magnitude_base_max + entry->settings.magnitude_plus_max;
	}
	return -1;
}

/*
 * caster_heal_settings:
 * G2: the heal a caster casts: the strongest spell of its own spellbook
 * that heals health (its classic spells, ones it learned), else the
 * realm's own Mend.  A copy: the caller may change it.
 */
static LfEffectBundleSettings *
caster_heal_settings(LfEntity *caster)
{
	LfSpellbook *book;
	const LfEffectBundleSettings *best;
	gint best_strength;
	guint i;

	book = caster != NULL ? lf_entity_get_spellbook(caster) : NULL;
	best = NULL;
	best_strength = HEAL_BASE_MAX + HEAL_PLUS_MAX;
	for (i = 0; book != NULL && i < lf_spellbook_get_count(book); i++) {
		const LfEffectBundleSettings *spell;
		gint strength;

		spell = lf_spellbook_get_spell(book, i);
		strength = spell != NULL ? heal_strength(spell) : -1;
		if (strength > best_strength) {
			best = spell;
			best_strength = strength;
		}
	}
	return best != NULL ? lf_effect_bundle_settings_copy(best) : heal_settings();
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

	if (LF_ACTOR_GET_IFACE(self)->get_heal_cost != NULL)
		return LF_ACTOR_GET_IFACE(self)->get_heal_cost(self);
	registry = actor_registry(self);
	if (registry == NULL)
		return -1;
	settings = caster_heal_settings(lf_actor_get_entity(self));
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

	if (LF_ACTOR_GET_IFACE(self)->cast_heal != NULL)
		return LF_ACTOR_GET_IFACE(self)->cast_heal(self, target, error);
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
	settings = caster_heal_settings(caster);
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
