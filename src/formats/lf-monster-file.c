/*
 * lf-monster-file.c - MONSTER.BSA monster careers
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's MonsterFile.cs (MIT):
 *
 *   Copyright (C) 2009-2023 Daggerfall Workshop
 *   http://www.dfworkshop.net, https://github.com/Interkarma/daggerfall-unity
 *   Original Author: Gavin Clayton (interkarma@dfworkshop.net)
 *   (MIT License; full text in docs/licenses.org)
 *
 * MONSTER.BSA is a name-directory BSA archive.  Records ENEMYnnn.CFG are
 * career records in the CLASSnn.CFG layout (lf_career_new_from_data());
 * ASCRnnnn.ANC records are kept but not interpreted (DFU does not read
 * them either).  Careers are decoded on first use and cached.  See
 * docs/formats/monster.org.
 */

#include "librefall.h"

#include <string.h>

struct _LfMonsterFile {
	GObject     parent_instance;

	LfBsaFile  *bsa;       /* owned */
	GHashTable *careers;   /* monster id (GUINT_TO_POINTER) -> LfCareer, owned */
};

G_DEFINE_FINAL_TYPE(LfMonsterFile, lf_monster_file, G_TYPE_OBJECT)

static void
lf_monster_file_dispose(GObject *object)
{
	LfMonsterFile *self;

	self = LF_MONSTER_FILE(object);
	g_clear_object(&self->bsa);
	g_hash_table_remove_all(self->careers);
	G_OBJECT_CLASS(lf_monster_file_parent_class)->dispose(object);
}

static void
lf_monster_file_finalize(GObject *object)
{
	g_hash_table_unref(LF_MONSTER_FILE(object)->careers);
	G_OBJECT_CLASS(lf_monster_file_parent_class)->finalize(object);
}

static void
lf_monster_file_class_init(LfMonsterFileClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_monster_file_dispose;
	G_OBJECT_CLASS(klass)->finalize = lf_monster_file_finalize;
}

static void
lf_monster_file_init(LfMonsterFile *self)
{
	self->careers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL,
	                                      (GDestroyNotify)lf_career_unref);
}

/* "ENEMY%03u.CFG" (MonsterFile.LoadMonster) */
static gchar *
monster_record_name(guint monster)
{
	return g_strdup_printf("ENEMY%03u.CFG", monster);
}

/* TRUE when @name looks like ENEMYnnn.CFG, any case */
static gboolean
is_career_record(const gchar *name)
{
	return name != NULL && strlen(name) == 12 &&
	       g_ascii_strncasecmp(name, "ENEMY", 5) == 0 &&
	       g_ascii_isdigit(name[5]) && g_ascii_isdigit(name[6]) &&
	       g_ascii_isdigit(name[7]) &&
	       g_ascii_strcasecmp(name + 8, ".CFG") == 0;
}

/*
 * lf_monster_file_new_from_bytes:
 * The archive must be a name directory holding at least one
 * ENEMYnnn.CFG; anything else is not MONSTER.BSA.  Careers are not
 * decoded here (lf_monster_file_get_career() does, on demand).
 */
LfMonsterFile *
lf_monster_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfBsaFile) bsa = NULL;
	LfMonsterFile *self;
	guint careers;
	guint i;

	g_return_val_if_fail(bytes != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	bsa = lf_bsa_file_new_from_bytes(bytes, "MONSTER.BSA", error);
	if (bsa == NULL)
		return NULL;
	if (lf_bsa_file_get_directory_type(bsa) != LF_BSA_DIRECTORY_NAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MONSTER.BSA: expected a name directory");
		return NULL;
	}
	careers = 0;
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++) {
		if (is_career_record(lf_bsa_file_get_record_name(bsa, i)))
			careers++;
	}
	if (careers == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MONSTER.BSA: no ENEMYnnn.CFG record");
		return NULL;
	}

	self = (LfMonsterFile *)g_object_new(LF_TYPE_MONSTER_FILE, NULL);
	self->bsa = (LfBsaFile *)g_steal_pointer(&bsa);
	return self;
}

/* lf_monster_file_new_from_file: read failures are LF_ERROR_IO */
LfMonsterFile *
lf_monster_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, &local);
	if (mapped == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s", local->message);
		return NULL;
	}
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_monster_file_new_from_bytes(bytes, error);
}

LfBsaFile *
lf_monster_file_get_bsa_file(LfMonsterFile *self)
{
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), NULL);
	return self->bsa;
}

/* every record, careers and animation records alike */
guint
lf_monster_file_get_count(LfMonsterFile *self)
{
	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), 0);
	return lf_bsa_file_get_count(self->bsa);
}

gboolean
lf_monster_file_has_monster(
	LfMonsterFile *self,
	guint          monster
){
	g_autofree gchar *name = NULL;

	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), FALSE);

	name = monster_record_name(monster);
	return lf_bsa_file_find_by_name(self->bsa, name, NULL);
}

/*
 * lf_monster_file_get_career:
 * Cached per monster id; a decoding failure is not cached, so asking
 * again reports the same error.
 */
LfCareer *
lf_monster_file_get_career(
	LfMonsterFile  *self,
	guint           monster,
	GError        **error
){
	g_autofree gchar *name = NULL;
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GError) local = NULL;
	LfCareer *career;
	const guint8 *data;
	gsize size;
	guint index;

	g_return_val_if_fail(LF_IS_MONSTER_FILE(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	career = (LfCareer *)g_hash_table_lookup(self->careers, GUINT_TO_POINTER(monster));
	if (career != NULL)
		return lf_career_ref(career);

	name = monster_record_name(monster);
	if (!lf_bsa_file_find_by_name(self->bsa, name, &index)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "MONSTER.BSA has no %s", name);
		return NULL;
	}
	record = lf_bsa_file_get_record(self->bsa, index);
	data = (const guint8 *)g_bytes_get_data(record, &size);
	career = lf_career_new_from_data(data, size, &local);
	if (career == NULL) {
		g_set_error(error, local->domain, local->code, "MONSTER.BSA %s: %s",
		            name, local->message);
		return NULL;
	}
	g_hash_table_insert(self->careers, GUINT_TO_POINTER(monster), lf_career_ref(career));
	return career;
}
