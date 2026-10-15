/*
 * lf-class-file.c - CLASS*.CFG / ENEMY*.CFG career records
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.1's to implement; see
 * docs/design/m3-contract.org.
 */

#include "librefall.h"

#include <string.h>

/* --- LfCareer (boxed, reference counted) --- */

G_DEFINE_BOXED_TYPE(LfCareer, lf_career, lf_career_ref, lf_career_unref)

/*
 * lf_career_new:
 * Every attribute 50, no skills, every tolerance normal, multipliers 1.0
 * (implemented by the contract: tests and scripts build careers by hand).
 */
LfCareer *
lf_career_new(void)
{
	LfCareer *self;
	guint i;

	self = g_new0(LfCareer, 1);
	self->ref_count = 1;
	self->advancement_multiplier = 1.0;
	self->spell_point_multiplier_value = 1.0;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		self->attributes[i] = 50;
	for (i = 0; i < G_N_ELEMENTS(self->primary_skills); i++)
		self->primary_skills[i] = LF_SKILL_NONE;
	for (i = 0; i < G_N_ELEMENTS(self->major_skills); i++)
		self->major_skills[i] = LF_SKILL_NONE;
	for (i = 0; i < G_N_ELEMENTS(self->minor_skills); i++)
		self->minor_skills[i] = LF_SKILL_NONE;
	return self;
}

LfCareer *
lf_career_ref(LfCareer *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	g_atomic_int_inc(&self->ref_count);
	return self;
}

/* NULL is ignored: class arrays keep NULL for missing CLASSnn.CFG */
void
lf_career_unref(LfCareer *self)
{
	if (self == NULL)
		return;
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self);
}

/* a deep copy with its own reference count */
LfCareer *
lf_career_copy(const LfCareer *self)
{
	LfCareer *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = (LfCareer *)g_memdup2(self, sizeof(LfCareer));
	copy->name = g_strdup(self->name);
	copy->ref_count = 1;
	return copy;
}

gboolean
lf_career_has_skill(
	const LfCareer *self,
	LfSkill         skill
){
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);

	if (skill == LF_SKILL_NONE)
		return FALSE;
	for (i = 0; i < G_N_ELEMENTS(self->primary_skills); i++) {
		if (self->primary_skills[i] == skill)
			return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS(self->major_skills); i++) {
		if (self->major_skills[i] == skill)
			return TRUE;
	}
	for (i = 0; i < G_N_ELEMENTS(self->minor_skills); i++) {
		if (self->minor_skills[i] == skill)
			return TRUE;
	}
	return FALSE;
}

/* --- LfClassFile --- */

struct _LfClassFile {
	GObject   parent_instance;

	LfCareer *career;   /* owned */
};

G_DEFINE_FINAL_TYPE(LfClassFile, lf_class_file, G_TYPE_OBJECT)

static void
lf_class_file_finalize(GObject *object)
{
	LfClassFile *self;

	self = LF_CLASS_FILE(object);
	g_clear_pointer(&self->career, lf_career_unref);
	G_OBJECT_CLASS(lf_class_file_parent_class)->finalize(object);
}

static void
lf_class_file_class_init(LfClassFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_class_file_finalize;
}

static void
lf_class_file_init(LfClassFile *self)
{
	self->career = lf_career_new();
}

LfCareer *
lf_class_file_get_career(LfClassFile *self)
{
	g_return_val_if_fail(LF_IS_CLASS_FILE(self), NULL);

	return self->career;
}

/*
 * lf_class_file_find_class:
 * Implemented by the contract (start.quick-class resolution needs it).
 */
gint
lf_class_file_find_class(
	GPtrArray   *classes,
	const gchar *name
){
	guint i;

	if (classes == NULL || name == NULL)
		return -1;
	for (i = 0; i < classes->len; i++) {
		LfCareer *career;

		career = (LfCareer *)g_ptr_array_index(classes, i);
		if (career != NULL && career->name != NULL &&
		    g_ascii_strcasecmp(career->name, name) == 0)
			return (gint)i;
	}
	return -1;
}

/* M3 contract stub: U3.1 implements it */
LfCareer *
lf_career_new_from_data(
	const guint8  *data,
	gsize          length,
	GError       **error
){
	(void)data;
	(void)length;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_career_new_from_data is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
LfClassFile *
lf_class_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	(void)bytes;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_class_file_new_from_bytes is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
LfClassFile *
lf_class_file_new_from_file(
	const gchar  *path,
	GError      **error
){
	(void)path;
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_class_file_new_from_file is not implemented yet (M3 unit U3.1)");
	return NULL;
}

/* M3 contract stub: U3.1 implements it */
GPtrArray *
lf_class_file_load_classes(
	LfVfs   *vfs,
	GError **error
){
	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	g_set_error(error, LF_ERROR, LF_ERROR_NOT_IMPLEMENTED,
	            "lf_class_file_load_classes is not implemented yet (M3 unit U3.1)");
	return NULL;
}
