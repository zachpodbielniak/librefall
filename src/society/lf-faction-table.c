/*
 * lf-faction-table.c - the factions of FACTION.TXT with the player's reputation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M6 contract (U6.0) skeleton: the object, its ownership and the save
 * section are real; every rule is a stub ("M6 contract stub: U6.2
 * implements it") that returns the documented empty value or fails with
 * LF_ERROR_NOT_IMPLEMENTED.  U6.2 ports Daggerfall Unity's
 * PersistentFactionData (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop) here.
 */

#include "librefall.h"

struct _LfFactionTable {
	GObject         parent_instance;

	LfFactionFile  *file;    /* owned, nullable */
	LfHookBus      *hooks;   /* owned, nullable */
};

G_DEFINE_FINAL_TYPE(LfFactionTable, lf_faction_table, G_TYPE_OBJECT)

static void
lf_faction_table_dispose(GObject *object)
{
	LfFactionTable *self;

	self = LF_FACTION_TABLE(object);
	g_clear_object(&self->file);
	g_clear_object(&self->hooks);
	G_OBJECT_CLASS(lf_faction_table_parent_class)->dispose(object);
}

static void
lf_faction_table_class_init(LfFactionTableClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_faction_table_dispose;
}

static void
lf_faction_table_init(LfFactionTable *self)
{
	(void)self;
}

LfFactionTable *
lf_faction_table_new(
	LfFactionFile *factions,
	LfHookBus     *hooks
){
	LfFactionTable *self;

	g_return_val_if_fail(factions == NULL || LF_IS_FACTION_FILE(factions), NULL);
	g_return_val_if_fail(hooks == NULL || LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfFactionTable *)g_object_new(LF_TYPE_FACTION_TABLE, NULL);
	if (factions != NULL)
		self->file = (LfFactionFile *)g_object_ref(factions);
	if (hooks != NULL)
		self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* reads FACTION.TXT (real: the reader exists since M4) */
LfFactionTable *
lf_faction_table_new_from_vfs(
	LfVfs      *vfs,
	LfHookBus  *hooks,
	GError    **error
){
	g_autofree gchar *path = NULL;
	g_autoptr(LfFactionFile) file = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	path = lf_vfs_find_arena2(vfs, "FACTION.TXT");
	if (path == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "FACTION.TXT missing from %s",
		            lf_vfs_get_arena2_path(vfs));
		return NULL;
	}
	file = lf_faction_file_new_from_file(path, error);
	if (file == NULL)
		return NULL;
	return lf_faction_table_new(file, hooks);
}

/* M6 contract stub: U6.2 implements it */
guint
lf_faction_table_get_count(LfFactionTable *self)
{
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	return 0;
}

/* M6 contract stub: U6.2 implements it */
GArray *
lf_faction_table_get_ids(LfFactionTable *self)
{
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);
	return g_array_new(FALSE, FALSE, sizeof(gint));
}

/* M6 contract stub: U6.2 implements it */
const LfFactionData *
lf_faction_table_get_faction(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);
	(void)id;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_find(
	LfFactionTable *self,
	const gchar    *name
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);
	(void)name;
	return -1;
}

/* M6 contract stub: U6.2 implements it */
const gchar *
lf_faction_table_get_name(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);
	(void)id;
	return NULL;
}

/* M6 contract stub: U6.2 implements it */
LfFactionType
lf_faction_table_get_faction_type(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), LF_FACTION_TYPE_NONE);
	(void)id;
	return LF_FACTION_TYPE_NONE;
}

/* M6 contract stub: U6.2 implements it */
LfGuildGroup
lf_faction_table_get_guild_group(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), LF_GUILD_GROUP_NONE);
	(void)id;
	return LF_GUILD_GROUP_NONE;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_get_social_group(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);
	(void)id;
	return -1;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_get_parent(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	(void)id;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_get_region_faction(
	LfFactionTable *self,
	gint            region
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), -1);
	(void)region;
	return -1;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_get_reputation(
	LfFactionTable *self,
	gint            id
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	(void)id;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
gboolean
lf_faction_table_set_reputation(
	LfFactionTable *self,
	gint            id,
	gint            value,
	const gchar    *reason
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);
	(void)id;
	(void)value;
	(void)reason;
	return FALSE;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_change_reputation(
	LfFactionTable *self,
	gint            id,
	gint            delta,
	gboolean        propagate,
	const gchar    *reason
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	(void)id;
	(void)delta;
	(void)propagate;
	(void)reason;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
gint
lf_faction_table_get_social_reputation(
	LfFactionTable *self,
	gint            social_group
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), 0);
	(void)social_group;
	return 0;
}

/* M6 contract stub: U6.2 implements it */
void
lf_faction_table_reset(LfFactionTable *self)
{
	g_return_if_fail(LF_IS_FACTION_TABLE(self));
}

/* M6 contract stub: U6.2 implements it (an empty, valid state) */
GVariant *
lf_faction_table_save_state(LfFactionTable *self)
{
	GVariantBuilder builder;

	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version",
	                      g_variant_new_uint32(LF_FACTION_TABLE_STATE_VERSION));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* M6 contract stub: U6.2 implements it (accepts any vardict) */
gboolean
lf_faction_table_restore_state(
	LfFactionTable  *self,
	GVariant        *state,
	GError         **error
){
	g_return_val_if_fail(LF_IS_FACTION_TABLE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "factions: state is not a{sv}");
		return FALSE;
	}
	return TRUE;
}
