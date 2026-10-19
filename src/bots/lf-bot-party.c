/*
 * lf-bot-party.c - the party a bot brain belongs to
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.2.  The interface's dispatchers and the offline party:
 * the leader first, then the members in the order they joined; the
 * focus is a weak pointer that drops itself when the foe dies.
 */

#include "librefall.h"
#include "bots/lf-bot-party.h"

G_DEFINE_INTERFACE(LfBotParty, lf_bot_party, G_TYPE_OBJECT)

static void
lf_bot_party_default_init(LfBotPartyInterface *iface)
{
	(void)iface;
}

LfActor *
lf_bot_party_get_leader(LfBotParty *self)
{
	LfBotPartyInterface *iface;

	g_return_val_if_fail(LF_IS_BOT_PARTY(self), NULL);

	iface = LF_BOT_PARTY_GET_IFACE(self);
	return iface->get_leader != NULL ? iface->get_leader(self) : NULL;
}

guint
lf_bot_party_get_size(LfBotParty *self)
{
	LfBotPartyInterface *iface;

	g_return_val_if_fail(LF_IS_BOT_PARTY(self), 0);

	iface = LF_BOT_PARTY_GET_IFACE(self);
	return iface->get_size != NULL ? iface->get_size(self) : 0;
}

LfActor *
lf_bot_party_get_member(
	LfBotParty *self,
	guint       index
){
	LfBotPartyInterface *iface;

	g_return_val_if_fail(LF_IS_BOT_PARTY(self), NULL);

	iface = LF_BOT_PARTY_GET_IFACE(self);
	return iface->get_member != NULL ? iface->get_member(self, index) : NULL;
}

LfEntity *
lf_bot_party_get_focus(LfBotParty *self)
{
	LfBotPartyInterface *iface;
	LfEntity *focus;

	g_return_val_if_fail(LF_IS_BOT_PARTY(self), NULL);

	iface = LF_BOT_PARTY_GET_IFACE(self);
	focus = iface->get_focus != NULL ? iface->get_focus(self) : NULL;
	return focus != NULL && !lf_entity_is_dead(focus) ? focus : NULL;
}

gboolean
lf_bot_party_has_entity(
	LfBotParty *self,
	LfEntity   *entity
){
	guint i;

	g_return_val_if_fail(LF_IS_BOT_PARTY(self), FALSE);

	if (entity == NULL)
		return FALSE;
	for (i = 0; i < lf_bot_party_get_size(self); i++) {
		LfActor *member;

		member = lf_bot_party_get_member(self, i);
		if (member != NULL && lf_actor_get_entity(member) == entity)
			return TRUE;
	}
	return FALSE;
}

/* --- the offline party --- */

struct _LfBotLocalParty {
	GObject    parent_instance;

	LfActor   *leader;    /* owned, nullable */
	GPtrArray *members;   /* LfActor*, owned, without the leader */
	LfEntity  *focus;     /* weak pointer */
};

static void lf_bot_local_party_party_init(LfBotPartyInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfBotLocalParty, lf_bot_local_party, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_BOT_PARTY, lf_bot_local_party_party_init))

static LfActor *
local_get_leader(LfBotParty *party)
{
	return LF_BOT_LOCAL_PARTY(party)->leader;
}

static guint
local_get_size(LfBotParty *party)
{
	LfBotLocalParty *self;

	self = LF_BOT_LOCAL_PARTY(party);
	return self->members->len + (self->leader != NULL ? 1u : 0u);
}

static LfActor *
local_get_member(
	LfBotParty *party,
	guint       index
){
	LfBotLocalParty *self;

	self = LF_BOT_LOCAL_PARTY(party);
	if (self->leader != NULL) {
		if (index == 0)
			return self->leader;
		index--;
	}
	return index < self->members->len ? (LfActor *)g_ptr_array_index(self->members, index) : NULL;
}

static LfEntity *
local_get_focus(LfBotParty *party)
{
	return LF_BOT_LOCAL_PARTY(party)->focus;
}

static void
lf_bot_local_party_party_init(LfBotPartyInterface *iface)
{
	iface->get_leader = local_get_leader;
	iface->get_size = local_get_size;
	iface->get_member = local_get_member;
	iface->get_focus = local_get_focus;
}

static void
lf_bot_local_party_dispose(GObject *object)
{
	LfBotLocalParty *self;

	self = LF_BOT_LOCAL_PARTY(object);
	g_clear_object(&self->leader);
	g_ptr_array_set_size(self->members, 0);
	g_clear_weak_pointer(&self->focus);
	G_OBJECT_CLASS(lf_bot_local_party_parent_class)->dispose(object);
}

static void
lf_bot_local_party_finalize(GObject *object)
{
	g_ptr_array_unref(LF_BOT_LOCAL_PARTY(object)->members);
	G_OBJECT_CLASS(lf_bot_local_party_parent_class)->finalize(object);
}

static void
lf_bot_local_party_class_init(LfBotLocalPartyClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_bot_local_party_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_bot_local_party_finalize;
}

static void
lf_bot_local_party_init(LfBotLocalParty *self)
{
	self->members = g_ptr_array_new_with_free_func(g_object_unref);
}

LfBotLocalParty *
lf_bot_local_party_new(LfActor *leader)
{
	LfBotLocalParty *self;

	g_return_val_if_fail(leader == NULL || LF_IS_ACTOR(leader), NULL);

	self = (LfBotLocalParty *)g_object_new(LF_TYPE_BOT_LOCAL_PARTY, NULL);
	lf_bot_local_party_set_leader(self, leader);
	return self;
}

void
lf_bot_local_party_set_leader(
	LfBotLocalParty *self,
	LfActor         *leader
){
	g_return_if_fail(LF_IS_BOT_LOCAL_PARTY(self));
	g_return_if_fail(leader == NULL || LF_IS_ACTOR(leader));

	if (leader != NULL)
		g_ptr_array_remove(self->members, leader);
	g_set_object(&self->leader, leader);
}

gboolean
lf_bot_local_party_add(
	LfBotLocalParty *self,
	LfActor         *member
){
	g_return_val_if_fail(LF_IS_BOT_LOCAL_PARTY(self), FALSE);
	g_return_val_if_fail(LF_IS_ACTOR(member), FALSE);

	if (member == self->leader || g_ptr_array_find(self->members, member, NULL))
		return FALSE;
	g_ptr_array_add(self->members, g_object_ref(member));
	return TRUE;
}

gboolean
lf_bot_local_party_remove(
	LfBotLocalParty *self,
	LfActor         *member
){
	g_return_val_if_fail(LF_IS_BOT_LOCAL_PARTY(self), FALSE);

	return member != NULL && g_ptr_array_remove(self->members, member);
}

void
lf_bot_local_party_set_focus(
	LfBotLocalParty *self,
	LfEntity        *focus
){
	g_return_if_fail(LF_IS_BOT_LOCAL_PARTY(self));
	g_return_if_fail(focus == NULL || LF_IS_ENTITY(focus));

	g_set_weak_pointer(&self->focus, focus);
}
