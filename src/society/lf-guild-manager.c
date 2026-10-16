/*
 * lf-guild-manager.c - the player's guild memberships and guild services
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object, its references and an empty
 * save state are real; the rules are stubs ("M6 contract stub: U6.2
 * implements it").  U6.2 ports Daggerfall Unity's GuildManager and
 * Guilds/Services.cs here (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop).
 */

#include "librefall.h"

struct _LfGuildManager {
	GObject         parent_instance;

	LfFactionTable *factions;   /* owned */
	LfHookBus      *hooks;      /* owned, nullable */
};

G_DEFINE_FINAL_TYPE(LfGuildManager, lf_guild_manager, G_TYPE_OBJECT)

static void
lf_guild_manager_dispose(GObject *object)
{
	LfGuildManager *self;

	self = LF_GUILD_MANAGER(object);
	g_clear_object(&self->factions);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_guild_manager_parent_class)->dispose(object);
}

static void
lf_guild_manager_class_init(LfGuildManagerClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_guild_manager_dispose;
}

static void
lf_guild_manager_init(LfGuildManager *self)
{
	(void)self;
}

LfGuildManager *
lf_guild_manager_new(
	LfFactionTable *factions,
	LfHookBus      *hooks
){
	LfGuildManager *self;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(factions), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfGuildManager *)g_object_new(LF_TYPE_GUILD_MANAGER, NULL);
	self->factions = (LfFactionTable *)g_object_ref(factions);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_guild_manager_get_rank(
	LfGuildManager *self,
	gint            faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), -1);

	(void)faction_id;
	return -1;
}

/* M6 contract stub: U6.2 implements it */
GArray *
lf_guild_manager_get_memberships(LfGuildManager *self)
{
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	return g_array_new(FALSE, FALSE, sizeof(gint));
}

/* M6 contract stub: U6.2 implements it */
GArray *
lf_guild_manager_get_npc_services(
	LfGuildManager *self,
	gint            npc_faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	(void)npc_faction_id;
	return g_array_new(FALSE, FALSE, sizeof(LfGuildService));
}

/* M6 contract stub: U6.2 implements it (an empty, valid state) */
GVariant *
lf_guild_manager_save_state(LfGuildManager *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_GUILD_MANAGER_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.2 implements it (accepts any vardict) */
gboolean
lf_guild_manager_restore_state(
	LfGuildManager  *self,
	GVariant        *state,
	GError         **error
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "guilds: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}

/* M6 contract stub: U6.2 implements it */
LfGuild *
lf_guild_manager_get_guild(
	LfGuildManager *self,
	gint            faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), NULL);

	(void)faction_id;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
LfGuildKind
lf_guild_manager_get_guild_kind(
	LfGuildManager *self,
	gint            faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), LF_GUILD_KIND_NONE);

	(void)faction_id;
	return LF_GUILD_KIND_NONE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_manager_is_member(
	LfGuildManager *self,
	gint            faction_id
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);

	(void)faction_id;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_manager_can_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)faction_id;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_guild_manager_can_join: not implemented yet (U6.2)");
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_manager_join(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	GError         **error
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)faction_id;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_guild_manager_join: not implemented yet (U6.2)");
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_manager_leave(
	LfGuildManager *self,
	gint            faction_id,
	gboolean        expelled
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);

	(void)faction_id;
	(void)expelled;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
guint
lf_guild_manager_update(
	LfGuildManager *self,
	LfSession      *session
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), 0);

	(void)session;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_guild_manager_check_service(
	LfGuildManager  *self,
	LfSession       *session,
	gint             faction_id,
	LfGuildService   service,
	GError         **error
){
	g_return_val_if_fail(LF_IS_GUILD_MANAGER(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	(void)session;
	(void)faction_id;
	(void)service;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_guild_manager_check_service: not implemented yet (U6.2)");
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
void
lf_guild_manager_reset(LfGuildManager *self)
{
	g_return_if_fail(LF_IS_GUILD_MANAGER(self));
}
