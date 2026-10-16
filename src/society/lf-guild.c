/*
 * lf-guild.c - one guild, temple or order the player can deal with
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object and its identity are real,
 * the rules are stubs ("M6 contract stub: U6.2 implements it").  U6.2
 * ports Daggerfall Unity's Game/Guilds here (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfGuild {
	GObject      parent_instance;

	LfGuildKind  kind;
	gint         faction_id;
};

G_DEFINE_FINAL_TYPE(LfGuild, lf_guild, G_TYPE_OBJECT)

static void
lf_guild_class_init(LfGuildClass *klass)
{
	(void)klass;
}

static void
lf_guild_init(LfGuild *self)
{
	self->kind = LF_GUILD_KIND_NONE;
}

LfGuild *
lf_guild_new(
	LfGuildKind kind,
	gint        faction_id
){
	LfGuild *self;

	self = (LfGuild *)g_object_new(LF_TYPE_GUILD, NULL);
	self->kind = kind;
	self->faction_id = faction_id;
	return self;
}

LfGuildKind
lf_guild_get_kind(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), LF_GUILD_KIND_NONE);

	return self->kind;
}

gint
lf_guild_get_faction_id(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	return self->faction_id;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_guild_get_rank(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), -1);

	return -1;
}

/* M6 contract stub: U6.2 implements it (no discount) */
gint
lf_guild_alter_reward(
	LfGuild *self,
	gint     reward
){
	g_return_val_if_fail(LF_IS_GUILD(self), reward);

	return reward;
}

/* M6 contract stub: U6.2 implements it (no discount) */
gint
lf_guild_reduced_repair_cost(
	LfGuild *self,
	gint     price
){
	g_return_val_if_fail(LF_IS_GUILD(self), price);

	return price;
}

/* M6 contract stub: U6.2 implements it (no discount) */
gint
lf_guild_reduced_identify_cost(
	LfGuild *self,
	gint     price
){
	g_return_val_if_fail(LF_IS_GUILD(self), price);

	return price;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_is_member(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
const gchar *
lf_guild_get_rank_title(
	LfGuild *self,
	gint     rank
){
	g_return_val_if_fail(LF_IS_GUILD(self), NULL);

	(void)rank;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_guild_get_required_reputation(
	LfGuild *self,
	gint     rank
){
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	(void)rank;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_offers_service(
	LfGuild        *self,
	LfGuildService  service
){
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	(void)service;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_can_rest(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_hall_access_anytime(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_free_healing(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return FALSE;
}
