/*
 * lf-monster-file.c - MONSTER.BSA monster careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.1's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

struct _LfMonsterFile {
	GObject    parent_instance;

	LfBsaFile *bsa;      /* owned */
};

G_DEFINE_FINAL_TYPE(LfMonsterFile, lf_monster_file, G_TYPE_OBJECT)

static void
lf_monster_file_dispose(GObject *object)
{
	g_clear_object(&LF_MONSTER_FILE(object)->bsa);
	G_OBJECT_CLASS(lf_monster_file_parent_class)->dispose(object);
}

static void
lf_monster_file_class_init(LfMonsterFileClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_monster_file_dispose;
}

static void
lf_monster_file_init(LfMonsterFile *self)
{
	(void)self;
}

/* M3 contract stub: U3.1 implements it */
LfMonsterFile *
lf_monster_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	(void)bytes;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_monster_file_new_from_bytes is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
LfMonsterFile *
lf_monster_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	(void)path;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_monster_file_new_from_file is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
LfBsaFile *
lf_monster_file_get_bsa_file(LfMonsterFile *self)
{
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), NULL);
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
guint
lf_monster_file_get_count(LfMonsterFile *self)
{
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), 0);
	return 0;
}

/* M3 contract stub: U3.1 implements it */
gboolean
lf_monster_file_has_monster(
	LfMonsterFile *self,
	guint          monster
){
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), FALSE);
	(void)monster;
	return FALSE;
}

/* M3 contract stub: U3.1 implements it */
LfCareer *
lf_monster_file_get_career(
	LfMonsterFile  *self,
	guint           monster,
	GError        **error
){
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), NULL);
	(void)monster;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_monster_file_get_career is not implemented yet (M3 unit U3.1)");
	return NULL;
}
