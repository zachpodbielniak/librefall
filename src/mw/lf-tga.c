/*
 * lf-tga.c - Truevision TGA files, decoded without graylib's loader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The 18-byte header: id length, colour map type, image type, the colour map
 * (first entry u16, length u16, entry size u8), x and y origin, width,
 * height, pixels per pixel bits and the descriptor (bits 0-3 alpha bits,
 * bit 5 top-down).  Then the id, the colour map and the pixels, raw or in
 * run-length packets (a header byte: bit 7 a run, bits 0-6 the count - 1).
 */

#include "librefall.h"
#include "mw/lf-tga-private.h"

#include <string.h>

#define TGA_HEADER_SIZE (18)

/* decodes one stored pixel of @bytes bytes at @p into RGBA */
static gboolean
pixel_rgba(
	const guint8 *p,
	guint         bytes,
	guint         type,
	const guint8 *map,
	guint         map_first,
	guint         map_count,
	guint         map_bytes,
	guint8       *out
){
	guint v;

	/* colour-mapped: the pixel is an index */
	if (type == 1 || type == 9) {
		v = p[0];
		if (bytes == 2)
			v |= (guint)p[1] << 8;
		if (v < map_first || v - map_first >= map_count)
			return FALSE;
		return pixel_rgba(map + (gsize)(v - map_first) * map_bytes, map_bytes, 2, NULL, 0, 0, 0,
		                  out);
	}
	/* greyscale */
	if (type == 3 || type == 11) {
		out[0] = out[1] = out[2] = p[0];
		out[3] = bytes == 2 ? p[1] : 255;
		return TRUE;
	}
	/* true colour */
	switch (bytes) {
	case 2:
		v = (guint)p[0] | (guint)p[1] << 8;
		out[0] = (guint8)(((v >> 10) & 31) * 255 / 31);
		out[1] = (guint8)(((v >> 5) & 31) * 255 / 31);
		out[2] = (guint8)((v & 31) * 255 / 31);
		out[3] = 255;
		return TRUE;
	case 3:
		out[0] = p[2];
		out[1] = p[1];
		out[2] = p[0];
		out[3] = 255;
		return TRUE;
	case 4:
		out[0] = p[2];
		out[1] = p[1];
		out[2] = p[0];
		out[3] = p[3];
		return TRUE;
	default:
		return FALSE;
	}
}

GrlImage *
lf_tga_decode(
	GBytes  *data,
	GError **error
){
	const guint8 *b;
	gsize size;
	guint id_length;
	guint map_type;
	guint type;
	guint map_first;
	guint map_count;
	guint map_entry_bits;
	guint map_bytes;
	guint width;
	guint height;
	guint depth;
	guint descriptor;
	guint bytes;
	gsize offset;
	const guint8 *map;
	guint8 *rgba;
	gsize n_pixels;
	gsize at;
	gboolean rle;
	GrlImage *image;

	g_return_val_if_fail(data != NULL, NULL);

	b = (const guint8 *)g_bytes_get_data(data, &size);
	if (size < TGA_HEADER_SIZE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a TGA file needs 18 bytes, got %"
		            G_GSIZE_FORMAT, size);
		return NULL;
	}
	id_length = b[0];
	map_type = b[1];
	type = b[2];
	map_first = (guint)b[3] | (guint)b[4] << 8;
	map_count = (guint)b[5] | (guint)b[6] << 8;
	map_entry_bits = b[7];
	width = (guint)b[12] | (guint)b[13] << 8;
	height = (guint)b[14] | (guint)b[15] << 8;
	depth = b[16];
	descriptor = b[17];
	rle = type >= 9;

	if ((type != 1 && type != 2 && type != 3 && type != 9 && type != 10 && type != 11) ||
	    width == 0 || height == 0 || width > 16384 || height > 16384) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "TGA image type %u, %u x %u is not supported", type, width, height);
		return NULL;
	}
	if (type == 1 || type == 9 ? (depth != 8 && depth != 16)
	    : type == 3 || type == 11 ? (depth != 8 && depth != 16)
	    : (depth != 15 && depth != 16 && depth != 24 && depth != 32)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "TGA image type %u with %u bits a pixel is not supported", type, depth);
		return NULL;
	}
	bytes = (depth + 7) / 8;

	/* the colour map follows the id */
	offset = TGA_HEADER_SIZE + id_length;
	map = NULL;
	map_bytes = 0;
	if (map_type == 1 || type == 1 || type == 9) {
		if (map_entry_bits != 15 && map_entry_bits != 16 && map_entry_bits != 24 &&
		    map_entry_bits != 32) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "TGA colour map entries of %u bits", map_entry_bits);
			return NULL;
		}
		map_bytes = (map_entry_bits + 7) / 8;
		if (offset + (gsize)map_count * map_bytes > size) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the TGA colour map is truncated");
			return NULL;
		}
		map = b + offset;
		offset += (gsize)map_count * map_bytes;
	}
	if (offset > size) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the TGA file is truncated");
		return NULL;
	}

	n_pixels = (gsize)width * height;
	rgba = g_new0(guint8, n_pixels * 4);
	at = 0;
	while (at < n_pixels) {
		guint8 px[4];

		if (rle) {
			guint packet;
			guint count;
			guint i;

			if (offset >= size)
				goto truncated;
			packet = b[offset++];
			count = (packet & 0x7f) + 1;
			if (packet & 0x80) {
				if (offset + bytes > size)
					goto truncated;
				if (!pixel_rgba(b + offset, bytes, type, map, map_first, map_count, map_bytes, px))
					goto bad_pixel;
				offset += bytes;
				for (i = 0; i < count && at < n_pixels; i++, at++)
					memcpy(rgba + at * 4, px, 4);
			} else {
				for (i = 0; i < count && at < n_pixels; i++, at++) {
					if (offset + bytes > size)
						goto truncated;
					if (!pixel_rgba(b + offset, bytes, type, map, map_first, map_count, map_bytes,
					                px))
						goto bad_pixel;
					offset += bytes;
					memcpy(rgba + at * 4, px, 4);
				}
			}
		} else {
			if (offset + bytes > size)
				goto truncated;
			if (!pixel_rgba(b + offset, bytes, type, map, map_first, map_count, map_bytes, px))
				goto bad_pixel;
			offset += bytes;
			memcpy(rgba + at * 4, px, 4);
			at++;
		}
	}

	/* a file with no alpha bits and a 32-bit pixel is opaque (many writers leave it 0) */
	if (bytes == 4 && (descriptor & 0x0f) == 0) {
		gsize i;

		for (i = 0; i < n_pixels; i++)
			rgba[i * 4 + 3] = 255;
	}
	/* bottom-up files (the default) are flipped to top row first */
	if ((descriptor & 0x20) == 0) {
		guint y;

		for (y = 0; y < height / 2; y++) {
			guint8 *top = rgba + (gsize)y * width * 4;
			guint8 *bottom = rgba + (gsize)(height - 1 - y) * width * 4;
			guint x;

			for (x = 0; x < width * 4; x++) {
				guint8 t = top[x];

				top[x] = bottom[x];
				bottom[x] = t;
			}
		}
	}
	/* right-to-left files (bit 4) are mirrored */
	if (descriptor & 0x10) {
		guint y;

		for (y = 0; y < height; y++) {
			guint8 *row = rgba + (gsize)y * width * 4;
			guint x;

			for (x = 0; x < width / 2; x++) {
				guint k;

				for (k = 0; k < 4; k++) {
					guint8 t = row[x * 4 + k];

					row[x * 4 + k] = row[(width - 1 - x) * 4 + k];
					row[(width - 1 - x) * 4 + k] = t;
				}
			}
		}
	}

	image = grl_image_new_from_pixels((gint)width, (gint)height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
	g_free(rgba);
	if (image == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the TGA image cannot be created");
	return image;

truncated:
	g_free(rgba);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the TGA pixel data is truncated");
	return NULL;
bad_pixel:
	g_free(rgba);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "a TGA pixel names a colour past the end of the colour map");
	return NULL;
}
