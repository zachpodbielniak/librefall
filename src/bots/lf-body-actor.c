/*
 * lf-body-actor.c - an actor that drives a companion body
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  The brain's intents map onto the commanded enemy AI:
 * move_to() is lf_enemy_ai_command_move(), engage() the AI's target and
 * aim error; the AI itself walks, swings, shoots and casts in the
 * entity manager's update.
 */

#include "librefall.h"
#include "bots/lf-body-actor.h"

struct _LfBodyActor {
	GObject    parent_instance;

	LfSession *session;   /* weak pointer */
	LfEnemy   *body;      /* owned */
	gchar     *name;
	guint      upgrades;  /* G2: found pieces it put on itself */
};

static void lf_body_actor_actor_init(LfActorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBodyActor, lf_body_actor, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_ACTOR, lf_body_actor_actor_init))

static LfEnemyAi *
body_ai(LfBodyActor *self)
{
	return self->body != NULL ? lf_enemy_get_ai(self->body) : NULL;
}

/* --- LfActor --- */

static const gchar *
body_get_name(LfActor *actor)
{
	LfBodyActor *self;

	self = LF_BODY_ACTOR(actor);
	if (self->name != NULL)
		return self->name;
	return lf_entity_get_name(LF_ENTITY(self->body));
}

static LfEntity *
body_get_entity(LfActor *actor)
{
	return LF_ENTITY(LF_BODY_ACTOR(actor)->body);
}

static LfSession *
body_get_session(LfActor *actor)
{
	return LF_BODY_ACTOR(actor)->session;
}

static void
body_move_to(
	LfActor      *actor,
	const gfloat *point,
	gfloat        tolerance,
	gboolean      run
){
	LfEnemyAi *ai;

	ai = body_ai(LF_BODY_ACTOR(actor));
	if (ai != NULL)
		lf_enemy_ai_command_move(ai, point, tolerance, run);
}

static void
body_engage(
	LfActor  *actor,
	LfEntity *target,
	gfloat    aim_error
){
	LfEnemyAi *ai;

	ai = body_ai(LF_BODY_ACTOR(actor));
	if (ai == NULL)
		return;
	lf_enemy_ai_set_aim_error(ai, aim_error);
	/* a new target only: setting it again would forget the AI's path */
	if (lf_enemy_ai_get_target(ai) != target)
		lf_enemy_ai_set_target(ai, target);
}

static LfEntity *
body_get_engaged(LfActor *actor)
{
	LfEnemyAi *ai;

	ai = body_ai(LF_BODY_ACTOR(actor));
	return ai != NULL ? lf_enemy_ai_get_target(ai) : NULL;
}

/*
 * better_gear:
 * G2: whether @item beats what the body wears in the item's slot: armour
 * with more armour points (a shield too), a weapon of a better material
 * (else of a higher value) that is no bow for a body that fights in
 * melee.  Cursed and locked pieces are never put on.
 */
static gboolean
better_gear(
	LfBodyActor *self,
	LfItem      *item
){
	LfEquipTable *equipment;
	LfEquipSlot slot;
	LfItem *worn;
	const LfMobileEnemy *definition;

	if (lf_item_is_cursed(item) || lf_item_is_locked(item))
		return FALSE;
	slot = lf_item_get_equip_slot(item);
	equipment = lf_entity_get_equipment(LF_ENTITY(self->body));
	if (slot == LF_EQUIP_SLOT_NONE || equipment == NULL)
		return FALSE;
	worn = lf_equip_table_get_item(equipment, slot);
	if (lf_item_is_weapon(item)) {
		definition = lf_enemy_get_definition(self->body);
		if (lf_item_get_weapon_type(item) == LF_WEAPON_TYPE_BOW &&
		    (definition == NULL || !definition->has_ranged_combat))
			return FALSE;
		if (worn == NULL)
			return TRUE;
		if ((gint)lf_item_get_material(item) != (gint)lf_item_get_material(worn))
			return (gint)lf_item_get_material(item) > (gint)lf_item_get_material(worn);
		return lf_item_get_value(item) > lf_item_get_value(worn);
	}
	if (lf_item_get_armor_value(item) <= 0)
		return FALSE;
	return worn == NULL || lf_item_get_armor_value(item) > lf_item_get_armor_value(worn);
}

/* G2: the body puts @item on (it is in its items) and its armour follows */
static void
wear(
	LfBodyActor *self,
	LfItem      *item
){
	LfEquipTable *equipment;
	gint values[LF_BODY_PART_COUNT];
	guint i;

	equipment = lf_entity_get_equipment(LF_ENTITY(self->body));
	if (lf_equip_table_equip(equipment, item, NULL) == LF_EQUIP_SLOT_NONE)
		return;
	self->upgrades++;
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		values[i] = 100;
	lf_equip_table_get_armor_values(equipment, values);
	for (i = 0; i < LF_BODY_PART_COUNT; i++)
		if (values[i] < lf_entity_get_armor_value(LF_ENTITY(self->body), (LfBodyPart)i))
			lf_entity_set_armor_value(LF_ENTITY(self->body), (LfBodyPart)i, values[i]);
}

static gboolean
body_take(
	LfActor     *actor,
	LfContainer *container,
	LfItem      *item
){
	LfBodyActor *self;
	LfLootSystem *loot;
	LfItemCollection *items;

	self = LF_BODY_ACTOR(actor);
	loot = self->session != NULL ? lf_session_get_loot(self->session) : NULL;
	items = lf_container_get_items(container);
	/* G2: a piece better than what it wears it puts on itself */
	if (lf_item_collection_contains(items, item) && better_gear(self, item)) {
		g_object_ref(item);
		lf_item_collection_remove(items, item);
		lf_item_collection_add(lf_entity_get_items(LF_ENTITY(self->body)), item);
		wear(self, item);
		g_object_unref(item);
		return TRUE;
	}
	/* the local party's loot goes to its leader, the player */
	if (loot != NULL && lf_session_get_player(self->session) != NULL)
		return lf_loot_system_take(loot, container, item);
	/* no player (a server room, a bare test): the body keeps it */
	if (!lf_item_collection_contains(items, item))
		return FALSE;
	g_object_ref(item);
	lf_item_collection_remove(items, item);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(self->body)), item);
	g_object_unref(item);
	return TRUE;
}

static gboolean
body_closes_in(LfActor *actor)
{
	(void)actor;
	return TRUE;
}

static void
lf_body_actor_actor_init(LfActorInterface *iface)
{
	iface->closes_in = body_closes_in;
	iface->get_name = body_get_name;
	iface->get_entity = body_get_entity;
	iface->get_session = body_get_session;
	iface->move_to = body_move_to;
	iface->engage = body_engage;
	iface->get_engaged = body_get_engaged;
	iface->take = body_take;
}

/* --- GObject --- */

static void
lf_body_actor_finalize(GObject *object)
{
	LfBodyActor *self;

	self = LF_BODY_ACTOR(object);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	g_clear_object(&self->body);
	g_free(self->name);
	G_OBJECT_CLASS(lf_body_actor_parent_class)->finalize(object);
}

static void
lf_body_actor_class_init(LfBodyActorClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_body_actor_finalize;
}

static void
lf_body_actor_init(LfBodyActor *self)
{
	(void)self;
}

/* the body joins the player's side under the brain's command */
static void
take_body(
	LfBodyActor *self,
	LfEnemy     *body
){
	LfEnemyAi *ai;

	if (self->name != NULL)
		lf_entity_set_name(LF_ENTITY(body), self->name);
	lf_entity_set_team(LF_ENTITY(body), LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_enemy_set_hostile(body, FALSE);
	lf_entity_set_saved(LF_ENTITY(body), FALSE);
	ai = lf_enemy_get_ai(body);
	if (ai != NULL) {
		lf_enemy_ai_set_commanded(ai, TRUE);
		lf_enemy_ai_set_target(ai, NULL);
	}
}

LfBodyActor *
lf_body_actor_new(
	LfSession   *session,
	LfEnemy     *body,
	const gchar *name
){
	LfBodyActor *self;

	g_return_val_if_fail(session == NULL || LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(LF_IS_ENEMY(body), NULL);

	self = (LfBodyActor *)g_object_new(LF_TYPE_BODY_ACTOR, NULL);
	self->body = (LfEnemy *)g_object_ref(body);
	self->name = g_strdup(name != NULL ? name : lf_entity_get_name(LF_ENTITY(body)));
	if (session != NULL) {
		self->session = session;
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	}
	take_body(self, body);
	return self;
}

void
lf_body_actor_set_body(
	LfBodyActor *self,
	LfEnemy     *body
){
	g_return_if_fail(LF_IS_BODY_ACTOR(self));
	g_return_if_fail(LF_IS_ENEMY(body));

	if (body == self->body)
		return;
	lf_body_actor_release(self);
	g_set_object(&self->body, body);
	take_body(self, body);
}

LfEnemy *
lf_body_actor_get_body(LfBodyActor *self)
{
	g_return_val_if_fail(LF_IS_BODY_ACTOR(self), NULL);

	return self->body;
}

void
lf_body_actor_release(LfBodyActor *self)
{
	LfEnemyAi *ai;

	g_return_if_fail(LF_IS_BODY_ACTOR(self));

	ai = body_ai(self);
	if (ai != NULL)
		lf_enemy_ai_set_commanded(ai, FALSE);
}

guint
lf_body_actor_get_upgrades(LfBodyActor *self)
{
	g_return_val_if_fail(LF_IS_BODY_ACTOR(self), 0);
	return self->upgrades;
}
