/*
 * lf-server-bot-party.c - a server group as a bot party
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M17 unit U17.3.  A plain holder: #LfServerBots fills it from the
 * server's groups; the brains only read it.
 */

#include "librefall.h"

struct _LfServerBotParty {
	GObject        parent_instance;

	LfServerActor *leader;     /* referenced */
	GPtrArray     *members;    /* LfServerActor*, referenced */
	LfEntity      *focus;      /* weak pointer */
};

static void lf_server_bot_party_party_init(LfBotPartyInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfServerBotParty, lf_server_bot_party, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_BOT_PARTY, lf_server_bot_party_party_init))

static LfActor *
party_get_leader(LfBotParty *party)
{
	LfServerBotParty *self;

	self = LF_SERVER_BOT_PARTY(party);
	return self->leader != NULL ? LF_ACTOR(self->leader) : NULL;
}

static guint
party_get_size(LfBotParty *party)
{
	return LF_SERVER_BOT_PARTY(party)->members->len;
}

static LfActor *
party_get_member(
	LfBotParty *party,
	guint       index
){
	LfServerBotParty *self;

	self = LF_SERVER_BOT_PARTY(party);
	if (index >= self->members->len)
		return NULL;
	return LF_ACTOR(g_ptr_array_index(self->members, index));
}

static LfEntity *
party_get_focus(LfBotParty *party)
{
	return LF_SERVER_BOT_PARTY(party)->focus;
}

static void
lf_server_bot_party_party_init(LfBotPartyInterface *iface)
{
	iface->get_leader = party_get_leader;
	iface->get_size = party_get_size;
	iface->get_member = party_get_member;
	iface->get_focus = party_get_focus;
}

static void
lf_server_bot_party_dispose(GObject *object)
{
	LfServerBotParty *self;

	self = LF_SERVER_BOT_PARTY(object);
	lf_server_bot_party_set_focus(self, NULL);
	g_clear_object(&self->leader);
	if (self->members != NULL)
		g_ptr_array_set_size(self->members, 0);
	G_OBJECT_CLASS(lf_server_bot_party_parent_class)->dispose(object);
}

static void
lf_server_bot_party_finalize(GObject *object)
{
	LfServerBotParty *self;

	self = LF_SERVER_BOT_PARTY(object);
	g_ptr_array_unref(self->members);
	G_OBJECT_CLASS(lf_server_bot_party_parent_class)->finalize(object);
}

static void
lf_server_bot_party_class_init(LfServerBotPartyClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_bot_party_dispose;
	object_class->finalize = lf_server_bot_party_finalize;
}

static void
lf_server_bot_party_init(LfServerBotParty *self)
{
	self->members = g_ptr_array_new_with_free_func(g_object_unref);
}

LfServerBotParty *
lf_server_bot_party_new(void)
{
	return (LfServerBotParty *)g_object_new(LF_TYPE_SERVER_BOT_PARTY, NULL);
}

void
lf_server_bot_party_set_members(
	LfServerBotParty *self,
	LfServerActor    *leader,
	GPtrArray        *members
){
	guint i;

	g_return_if_fail(LF_IS_SERVER_BOT_PARTY(self));
	g_return_if_fail(leader == NULL || LF_IS_SERVER_ACTOR(leader));
	g_return_if_fail(members != NULL);

	g_set_object(&self->leader, leader);
	g_ptr_array_set_size(self->members, 0);
	for (i = 0; i < members->len; i++)
		g_ptr_array_add(self->members, g_object_ref(g_ptr_array_index(members, i)));
}

void
lf_server_bot_party_set_focus(
	LfServerBotParty *self,
	LfEntity         *focus
){
	g_return_if_fail(LF_IS_SERVER_BOT_PARTY(self));
	g_return_if_fail(focus == NULL || LF_IS_ENTITY(focus));

	if (self->focus == focus)
		return;
	if (self->focus != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->focus), (gpointer *)&self->focus);
	self->focus = focus;
	if (focus != NULL)
		g_object_add_weak_pointer(G_OBJECT(focus), (gpointer *)&self->focus);
}

gboolean
lf_server_bot_party_has_account(
	LfServerBotParty *self,
	const gchar      *account
){
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_BOT_PARTY(self), FALSE);

	for (i = 0; i < self->members->len; i++)
		if (g_strcmp0(lf_server_actor_get_account((LfServerActor *)g_ptr_array_index(self->members, i)),
		              account) == 0)
			return TRUE;
	return FALSE;
}
