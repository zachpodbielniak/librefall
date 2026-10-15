/*
 * lf-sky-file.c - Daggerfall SKY??.DAT reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity, Assets/Scripts/API/SkyFile.cs
 * Copyright (C) 2009-2023 Daggerfall Workshop, MIT License.
 *
 * File layout:
 *   0        32 palette blocks of 776 bytes (8-byte COL header, then
 *            768 bytes RGB); the area up to 549120 also holds light
 *            tables, which DFU does not read
 *   549120   64 raw 512x220 images, index = record * 32 + frame
 */

#include "librefall.h"

#define SKY_PALETTE_STRIDE     (776)
#define SKY_PALETTE_HEADER     (8)
#define SKY_PALETTE_SIZE       (768)
#define SKY_IMAGE_POSITION     (549120)
#define SKY_FRAME_LENGTH       (LF_SKY_FRAME_WIDTH * LF_SKY_FRAME_HEIGHT)

struct _LfSkyFile {
	GObject  parent_instance;

	GBytes  *bytes;
};

G_DEFINE_FINAL_TYPE(LfSkyFile, lf_sky_file, G_TYPE_OBJECT)

static void
lf_sky_file_finalize(GObject *object)
{
	LfSkyFile *self;

	self = LF_SKY_FILE(object);
	g_clear_pointer(&self->bytes, g_bytes_unref);

	G_OBJECT_CLASS(lf_sky_file_parent_class)->finalize(object);
}

static void
lf_sky_file_class_init(LfSkyFileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_sky_file_finalize;
}

static void
lf_sky_file_init(LfSkyFile *self)
{
	(void)self;
}

/*
 * The whole file is validated up front, so the per-frame accessors only
 * check indices: DFU reads lazily and returns short data instead.
 */
LfSkyFile *
lf_sky_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
){
	LfSkyFile *self;
	gsize length;

	g_return_val_if_fail(bytes != NULL, NULL);

	length = g_bytes_get_size(bytes);
	if (length < LF_SKY_FILE_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "sky file truncated: %" G_GSIZE_FORMAT " of %d bytes",
		            length, LF_SKY_FILE_SIZE);
		return NULL;
	}

	self = (LfSkyFile *)g_object_new(LF_TYPE_SKY_FILE, NULL);
	self->bytes = g_bytes_ref(bytes);
	return self;
}

LfSkyFile *
lf_sky_file_new_from_file(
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
	return lf_sky_file_new_from_bytes(bytes, error);
}

gchar *
lf_sky_file_index_to_filename(guint index)
{
	return g_strdup_printf("SKY%02u.DAT", index);
}

LfPalette *
lf_sky_file_get_palette(
	LfSkyFile  *self,
	guint       frame,
	GError    **error
){
	g_autoptr(GBytes) slice = NULL;

	g_return_val_if_fail(LF_IS_SKY_FILE(self), NULL);

	if (frame >= LF_SKY_FRAME_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "sky has no palette %u", frame);
		return NULL;
	}

	/* the 8-byte COL header of each block is skipped, as in DFU */
	slice = g_bytes_new_from_bytes(self->bytes,
	                               (gsize)frame * SKY_PALETTE_STRIDE + SKY_PALETTE_HEADER,
	                               SKY_PALETTE_SIZE);
	return lf_palette_new_from_bytes(slice, 1, error);
}

LfIndexedImage *
lf_sky_file_get_frame(
	LfSkyFile  *self,
	guint       record,
	guint       frame,
	GError    **error
){
	g_autoptr(GBytes) slice = NULL;
	gsize index;

	g_return_val_if_fail(LF_IS_SKY_FILE(self), NULL);

	if (record >= LF_SKY_RECORD_COUNT || frame >= LF_SKY_FRAME_COUNT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "sky has no record %u frame %u", record, frame);
		return NULL;
	}

	index = (gsize)record * LF_SKY_FRAME_COUNT + frame;
	slice = g_bytes_new_from_bytes(self->bytes,
	                               SKY_IMAGE_POSITION + index * SKY_FRAME_LENGTH,
	                               SKY_FRAME_LENGTH);
	return lf_indexed_image_new(LF_SKY_FRAME_WIDTH, LF_SKY_FRAME_HEIGHT, slice);
}
