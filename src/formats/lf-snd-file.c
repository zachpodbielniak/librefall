/*
 * lf-snd-file.c - Daggerfall DAGGER.SND reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/SndFile.cs and
 * DFSound.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * DAGGER.SND is a BSA archive (LfBsaFile does the parsing); every record
 * is nothing but raw unsigned 8-bit mono PCM at 11025 Hz.
 */

#include "librefall.h"

#include <string.h>

struct _LfSndFile {
	GObject    parent_instance;

	LfBsaFile *bsa;
};

G_DEFINE_FINAL_TYPE(LfSndFile, lf_snd_file, G_TYPE_OBJECT)

static void
lf_snd_file_finalize(GObject *object)
{
	LfSndFile *self;

	self = LF_SND_FILE(object);
	g_clear_object(&self->bsa);

	G_OBJECT_CLASS(lf_snd_file_parent_class)->finalize(object);
}

static void
lf_snd_file_class_init(LfSndFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_snd_file_finalize;
}

static void
lf_snd_file_init(LfSndFile *self)
{
	(void)self;
}

LfSndFile *
lf_snd_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	LfSndFile *self;
	LfBsaFile *bsa;

	g_return_val_if_fail(bytes != NULL, NULL);

	bsa = lf_bsa_file_new_from_bytes(bytes, "DAGGER.SND", error);
	if (bsa == NULL)
		return NULL;

	self = (LfSndFile *)g_object_new(LF_TYPE_SND_FILE, NULL);
	self->bsa = bsa;
	return self;
}

LfSndFile *
lf_snd_file_new_from_file(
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
	return lf_snd_file_new_from_bytes(bytes, error);
}

LfBsaFile *
lf_snd_file_get_bsa_file(LfSndFile *self)
{
	g_return_val_if_fail(LF_IS_SND_FILE(self), NULL);
	return self->bsa;
}

guint
lf_snd_file_get_count(LfSndFile *self)
{
	g_return_val_if_fail(LF_IS_SND_FILE(self), 0);
	return lf_bsa_file_get_count(self->bsa);
}

guint32
lf_snd_file_get_record_id(
	LfSndFile *self,
	guint      index
){
	g_return_val_if_fail(LF_IS_SND_FILE(self), 0);
	return lf_bsa_file_get_record_id(self->bsa, index);
}

/* DFU's GetRecordIndex(): a linear search, first match wins */
gint
lf_snd_file_get_record_index(
	LfSndFile *self,
	guint32    id
){
	guint index;

	g_return_val_if_fail(LF_IS_SND_FILE(self), -1);
	if (!lf_bsa_file_find_by_id(self->bsa, id, &index))
		return -1;
	return (gint)index;
}

GBytes *
lf_snd_file_get_samples(
	LfSndFile  *self,
	guint       index,
	GError    **error
){
	GBytes *samples;

	g_return_val_if_fail(LF_IS_SND_FILE(self), NULL);

	samples = lf_bsa_file_get_record(self->bsa, index);
	if (samples == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "DAGGER.SND has no sound %u", index);
	return samples;
}

static void
put_u32(
	guint8  *dst,
	guint32  v
){
	dst[0] = (guint8)(v & 0xff);
	dst[1] = (guint8)((v >> 8) & 0xff);
	dst[2] = (guint8)((v >> 16) & 0xff);
	dst[3] = (guint8)(v >> 24);
}

static void
put_u16(
	guint8  *dst,
	guint16  v
){
	dst[0] = (guint8)(v & 0xff);
	dst[1] = (guint8)(v >> 8);
}

/*
 * get_wav:
 * SndFile.CreatePcmHeader(): RIFF length = data + 36, a 16-byte PCM fmt
 * chunk (format 1, 1 channel, 11025 Hz, 11025 bytes/s, align 1,
 * 8 bits) and the data chunk.
 */
GBytes *
lf_snd_file_get_wav(
	LfSndFile  *self,
	guint       index,
	GError    **error
){
	g_autoptr(GBytes) samples = NULL;
	const guint8 *data;
	gsize length;
	guint8 *wav;

	g_return_val_if_fail(LF_IS_SND_FILE(self), NULL);

	samples = lf_snd_file_get_samples(self, index, error);
	if (samples == NULL)
		return NULL;

	data = (const guint8 *)g_bytes_get_data(samples, &length);
	wav = (guint8 *)g_malloc(LF_SND_WAV_HEADER_SIZE + length);

	memcpy(wav, "RIFF", 4);
	put_u32(wav + 4, (guint32)(length + 36));
	memcpy(wav + 8, "WAVE", 4);
	memcpy(wav + 12, "fmt ", 4);
	put_u32(wav + 16, 16);
	put_u16(wav + 20, 1);
	put_u16(wav + 22, 1);
	put_u32(wav + 24, LF_SND_SAMPLE_RATE);
	put_u32(wav + 28, LF_SND_SAMPLE_RATE);
	put_u16(wav + 32, 1);
	put_u16(wav + 34, 8);
	memcpy(wav + 36, "data", 4);
	put_u32(wav + 40, (guint32)length);
	if (length > 0)
		memcpy(wav + LF_SND_WAV_HEADER_SIZE, data, length);

	return g_bytes_new_take(wav, LF_SND_WAV_HEADER_SIZE + length);
}
