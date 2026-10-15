/*
 * lf-classes-dat.c - Daggerfall CLASSES.DAT class questionnaire results
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity,
 * Assets/Scripts/Game/UserInterfaceWindows/CreateCharClassQuestions.cs
 * (GetHeaderIndex, GetClassIndex, WeightsToUint)
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0    u8[18]       class index header
 *   18   u8[66][3]    (warrior, rogue, mage) answer tallies;
 *                     tally i belongs to header byte i / 4
 */

#include "librefall.h"

#define RESULT_SIZE      (3)
#define TALLIES_PER_CLASS (4)
#define MIN_FILE_SIZE    (LF_CLASSES_DAT_HEADER_SIZE + LF_CLASSES_DAT_RESULT_COUNT * RESULT_SIZE)

struct _LfClassesDat {
	GObject  parent_instance;

	guint8   header[LF_CLASSES_DAT_HEADER_SIZE];
	guint8   results[LF_CLASSES_DAT_RESULT_COUNT][RESULT_SIZE];
};

G_DEFINE_FINAL_TYPE(LfClassesDat, lf_classes_dat, G_TYPE_OBJECT)

static void
lf_classes_dat_class_init(LfClassesDatClass *klass)
{
	(void)klass;
}

static void
lf_classes_dat_init(LfClassesDat *self)
{
	(void)self;
}

/*
 * The table is copied out of @bytes; DFU indexes the raw buffer and
 * would read past the end of a short file, which is an error here.
 * Trailing bytes are ignored as DFU never looks at them.
 */
LfClassesDat *
lf_classes_dat_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	g_autoptr(LfClassesDat) self = NULL;
	const guint8 *data;
	gsize length;
	guint i;

	g_return_val_if_fail(bytes != NULL, NULL);

	data = (const guint8 *)g_bytes_get_data(bytes, &length);
	if (length < MIN_FILE_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "CLASSES.DAT is %" G_GSIZE_FORMAT " bytes, expected at least %d",
		            length, MIN_FILE_SIZE);
		return NULL;
	}

	self = (LfClassesDat *)g_object_new(LF_TYPE_CLASSES_DAT, NULL);
	for (i = 0; i < LF_CLASSES_DAT_HEADER_SIZE; i++)
		self->header[i] = data[i];
	for (i = 0; i < LF_CLASSES_DAT_RESULT_COUNT; i++) {
		const guint8 *r;

		r = data + LF_CLASSES_DAT_HEADER_SIZE + i * RESULT_SIZE;
		self->results[i][0] = r[0];
		self->results[i][1] = r[1];
		self->results[i][2] = r[2];
	}
	return (LfClassesDat *)g_steal_pointer(&self);
}

LfClassesDat *
lf_classes_dat_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GBytes) bytes = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &contents, &length, error))
		return NULL;
	bytes = g_bytes_new_take(g_steal_pointer(&contents), length);
	return lf_classes_dat_new_from_bytes(bytes, error);
}

gint
lf_classes_dat_get_header_byte(
	LfClassesDat *self,
	guint         index
){
	g_return_val_if_fail(LF_IS_CLASSES_DAT(self), -1);
	if (index >= LF_CLASSES_DAT_HEADER_SIZE)
		return -1;
	return self->header[index];
}

gboolean
lf_classes_dat_get_result(
	LfClassesDat *self,
	guint         index,
	guint        *warrior,
	guint        *rogue,
	guint        *mage
){
	g_return_val_if_fail(LF_IS_CLASSES_DAT(self), FALSE);
	if (index >= LF_CLASSES_DAT_RESULT_COUNT)
		return FALSE;
	if (warrior != NULL)
		*warrior = self->results[index][0];
	if (rogue != NULL)
		*rogue = self->results[index][1];
	if (mage != NULL)
		*mage = self->results[index][2];
	return TRUE;
}

gint
lf_classes_dat_class_for_header(
	LfClassesDat *self,
	guint         header_index
){
	guint8 r;

	g_return_val_if_fail(LF_IS_CLASSES_DAT(self), -1);
	if (header_index >= LF_CLASSES_DAT_HEADER_SIZE)
		return -1;
	r = self->header[header_index];
	if (header_index > 3)
		r &= 0x0f;
	return r;
}

gint
lf_classes_dat_find_class(
	LfClassesDat *self,
	guint         warrior,
	guint         rogue,
	guint         mage
){
	guint i;

	g_return_val_if_fail(LF_IS_CLASSES_DAT(self), -1);

	for (i = 0; i < LF_CLASSES_DAT_RESULT_COUNT; i++) {
		if (self->results[i][0] == warrior && self->results[i][1] == rogue &&
		    self->results[i][2] == mage)
			return lf_classes_dat_class_for_header(self, i / TALLIES_PER_CLASS);
	}
	return -1;
}
