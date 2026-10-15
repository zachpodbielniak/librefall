/*
 * lf-midi-bsa.c - Daggerfall MIDI.BSA song archive
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Song names follow Daggerfall Unity, Assets/Scripts/SongFiles.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License: the enum
 * value is "song_" + the lower-cased record stem.  (DFU additionally
 * lists song_5strong, which MIDI.BSA does not contain.)
 *
 * The records are HMI songs; LfHmiFile parses and converts them.
 */

#include "librefall.h"

#include <string.h>

#define MIDI_SONG_PREFIX "song_"

struct _LfMidiBsa {
	GObject    parent_instance;

	LfBsaFile *bsa;
};

G_DEFINE_FINAL_TYPE(LfMidiBsa, lf_midi_bsa, G_TYPE_OBJECT)

static void
lf_midi_bsa_finalize(GObject *object)
{
	LfMidiBsa *self;

	self = LF_MIDI_BSA(object);
	g_clear_object(&self->bsa);

	G_OBJECT_CLASS(lf_midi_bsa_parent_class)->finalize(object);
}

static void
lf_midi_bsa_class_init(LfMidiBsaClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_midi_bsa_finalize;
}

static void
lf_midi_bsa_init(LfMidiBsa *self)
{
	(void)self;
}

LfMidiBsa *
lf_midi_bsa_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	LfMidiBsa *self;
	LfBsaFile *bsa;

	g_return_val_if_fail(bytes != NULL, NULL);

	bsa = lf_bsa_file_new_from_bytes(bytes, "MIDI.BSA", error);
	if (bsa == NULL)
		return NULL;
	if (lf_bsa_file_get_directory_type(bsa) != LF_BSA_DIRECTORY_NAME) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "MIDI.BSA: expected a name directory");
		g_object_unref(bsa);
		return NULL;
	}

	self = (LfMidiBsa *)g_object_new(LF_TYPE_MIDI_BSA, NULL);
	self->bsa = bsa;
	return self;
}

LfMidiBsa *
lf_midi_bsa_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	mapped = g_mapped_file_new(path, FALSE, error);
	if (mapped == NULL)
		return NULL;
	bytes = g_mapped_file_get_bytes(mapped);
	return lf_midi_bsa_new_from_bytes(bytes, error);
}

LfBsaFile *
lf_midi_bsa_get_bsa_file(LfMidiBsa *self)
{
	g_return_val_if_fail(LF_IS_MIDI_BSA(self), NULL);
	return self->bsa;
}

guint
lf_midi_bsa_get_count(LfMidiBsa *self)
{
	g_return_val_if_fail(LF_IS_MIDI_BSA(self), 0);
	return lf_bsa_file_get_count(self->bsa);
}

const gchar *
lf_midi_bsa_get_record_name(
	LfMidiBsa *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_MIDI_BSA(self), NULL);
	return lf_bsa_file_get_record_name(self->bsa, index);
}

/* lower-cased record name without its extension */
static gchar *
record_stem(const gchar *record)
{
	g_autofree gchar *lower = NULL;
	gchar *dot;

	lower = g_ascii_strdown(record, -1);
	dot = strrchr(lower, '.');
	if (dot != NULL)
		*dot = '\0';
	return (gchar *)g_steal_pointer(&lower);
}

gchar *
lf_midi_bsa_get_song_name(
	LfMidiBsa *self,
	guint      index
){
	g_autofree gchar *stem = NULL;
	const gchar *record;

	g_return_val_if_fail(LF_IS_MIDI_BSA(self), NULL);

	record = lf_bsa_file_get_record_name(self->bsa, index);
	if (record == NULL)
		return NULL;
	stem = record_stem(record);
	return g_strconcat(MIDI_SONG_PREFIX, stem, NULL);
}

/*
 * find_song:
 * Accepts the record name itself, or a stem with or without the
 * "song_" prefix, and compares stems case-insensitively.
 */
gint
lf_midi_bsa_find_song(
	LfMidiBsa   *self,
	const gchar *name
){
	g_autofree gchar *wanted = NULL;
	const gchar *stem;
	guint index;
	guint i;

	g_return_val_if_fail(LF_IS_MIDI_BSA(self), -1);
	g_return_val_if_fail(name != NULL, -1);

	if (lf_bsa_file_find_by_name(self->bsa, name, &index))
		return (gint)index;

	stem = name;
	if (g_ascii_strncasecmp(stem, MIDI_SONG_PREFIX, strlen(MIDI_SONG_PREFIX)) == 0)
		stem += strlen(MIDI_SONG_PREFIX);
	wanted = record_stem(stem);

	for (i = 0; i < lf_bsa_file_get_count(self->bsa); i++) {
		g_autofree gchar *have = NULL;

		have = record_stem(lf_bsa_file_get_record_name(self->bsa, i));
		if (g_strcmp0(have, wanted) == 0)
			return (gint)i;
	}
	return -1;
}

LfHmiFile *
lf_midi_bsa_get_hmi(
	LfMidiBsa  *self,
	guint       index,
	GError    **error
){
	g_autoptr(GBytes) record = NULL;
	g_autoptr(GError) local = NULL;
	LfHmiFile *hmi;

	g_return_val_if_fail(LF_IS_MIDI_BSA(self), NULL);

	record = lf_bsa_file_get_record(self->bsa, index);
	if (record == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "MIDI.BSA has no song %u", index);
		return NULL;
	}
	hmi = lf_hmi_file_new_from_bytes(record, &local);
	if (hmi == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "MIDI.BSA %s: %s",
		            lf_bsa_file_get_record_name(self->bsa, index), local->message);
		return NULL;
	}
	return hmi;
}

GBytes *
lf_midi_bsa_get_smf(
	LfMidiBsa  *self,
	guint       index,
	GError    **error
){
	g_autoptr(LfHmiFile) hmi = NULL;

	g_return_val_if_fail(LF_IS_MIDI_BSA(self), NULL);

	hmi = lf_midi_bsa_get_hmi(self, index, error);
	if (hmi == NULL)
		return NULL;
	return lf_hmi_file_to_smf(hmi);
}
