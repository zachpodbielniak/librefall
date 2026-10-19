/*
 * lf-photo-export.c - photo mode's JPEG and WebP files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gaps (G10, M21 U21.5).  See lf-photo-export.h.  The encoders are the
 * system's libjpeg (libjpeg-turbo) and libwebp, found by config.mk with
 * pkg-config (LF_HAS_JPEG, LF_HAS_WEBP); a build without one reports
 * LF_ERROR_UNSUPPORTED for its format and photo mode keeps the PNG.
 *
 * The containers' metadata is written and read here without the
 * libraries' metadata helpers, so a build without libwebpmux or EXIF
 * support still keeps the text:
 *
 *   JPEG  one COM segment (0xFFFE) per entry right after SOI's APP0,
 *         "key<TAB>value" in UTF-8 (at most 65533 bytes, longer values
 *         are cut at a character)
 *   WebP  the simple (lossy VP8) file libwebp writes is rewrapped in the
 *         extended layout: VP8X (the XMP flag, the canvas size), the VP8
 *         chunk as it was, then an "XMP " chunk:
 *           <x:xmpmeta><rdf:RDF><rdf:Description xmlns:lfp="...">
 *           <lfp:entries><rdf:Bag><rdf:li lfp:key=".." lfp:value=".."/>
 *         read back with GMarkup.
 */

#include "librefall.h"

#include <glib/gstdio.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#ifdef LF_HAS_JPEG
#include <jpeglib.h>
#endif
#ifdef LF_HAS_WEBP
#include <webp/encode.h>
#endif

#define JPEG_COM_MAX (65533)

G_DEFINE_ENUM_TYPE(LfPhotoFormat, lf_photo_format,
	G_DEFINE_ENUM_VALUE(LF_PHOTO_FORMAT_PNG, "png"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_FORMAT_JPEG, "jpeg"),
	G_DEFINE_ENUM_VALUE(LF_PHOTO_FORMAT_WEBP, "webp"))

gboolean
lf_photo_format_is_available(LfPhotoFormat format)
{
	switch (format) {
	case LF_PHOTO_FORMAT_PNG:
		return TRUE;
	case LF_PHOTO_FORMAT_JPEG:
#ifdef LF_HAS_JPEG
		return TRUE;
#else
		return FALSE;
#endif
	case LF_PHOTO_FORMAT_WEBP:
#ifdef LF_HAS_WEBP
		return TRUE;
#else
		return FALSE;
#endif
	default:
		return FALSE;
	}
}

const gchar *
lf_photo_format_get_extension(LfPhotoFormat format)
{
	switch (format) {
	case LF_PHOTO_FORMAT_JPEG:
		return "jpg";
	case LF_PHOTO_FORMAT_WEBP:
		return "webp";
	case LF_PHOTO_FORMAT_PNG:
	default:
		return "png";
	}
}

/* the entries in a stable order (sorted keys), so files are reproducible */
static GPtrArray *
sorted_keys(GHashTable *table)
{
	GPtrArray *keys;
	GHashTableIter iter;
	gpointer key;

	keys = g_ptr_array_new();
	g_hash_table_iter_init(&iter, table);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(keys, key);
	g_ptr_array_sort_values(keys, (GCompareFunc)g_strcmp0);
	return keys;
}

/* @path with its extension (after the last dot of the base name) replaced by @extension */
static gchar *
with_extension(
	const gchar *path,
	const gchar *extension
){
	g_autofree gchar *dir = g_path_get_dirname(path);
	g_autofree gchar *base = g_path_get_basename(path);
	g_autofree gchar *name = NULL;
	gchar *dot;

	dot = strrchr(base, '.');
	if (dot != NULL && dot != base)
		*dot = '\0';
	name = g_strdup_printf("%s.%s", base, extension);
	return g_build_filename(dir, name, NULL);
}

/* --- JPEG --- */

#ifdef LF_HAS_JPEG
typedef struct {
	struct jpeg_error_mgr pub;
	jmp_buf               jump;
	gchar                 message[JMSG_LENGTH_MAX];
} JpegError;

/* libjpeg's errors end the encode here instead of exit() */
static void
jpeg_error_exit(j_common_ptr cinfo)
{
	JpegError *err;

	err = (JpegError *)cinfo->err;
	(*cinfo->err->format_message)(cinfo, err->message);
	longjmp(err->jump, 1);
}

/* what an encode owns; on the heap so a longjmp out of libjpeg finds it as
 * it was (locals changed after setjmp() would be indeterminate) */
typedef struct {
	unsigned char *buffer;
	unsigned long  size;
	guint8        *row;
	GPtrArray     *keys;
} JpegState;

static void
jpeg_state_free(JpegState *state)
{
	free(state->buffer);
	g_free(state->row);
	if (state->keys != NULL)
		g_ptr_array_unref(state->keys);
	g_free(state);
}

/* one COM segment per entry, "key<TAB>value" cut at a character to fit */
static void
write_comments(
	j_compress_ptr  cinfo,
	GHashTable     *metadata,
	GPtrArray      *keys
){
	guint i;

	for (i = 0; i < keys->len; i++) {
		const gchar *key = (const gchar *)g_ptr_array_index(keys, i);
		const gchar *value = (const gchar *)g_hash_table_lookup(metadata, key);
		g_autoptr(GString) line = g_string_new(key);

		g_string_append_c(line, '\t');
		g_string_append(line, value != NULL ? value : "");
		if (line->len > JPEG_COM_MAX) {
			const gchar *end = g_utf8_find_prev_char(line->str, line->str + JPEG_COM_MAX + 1);

			g_string_truncate(line, end != NULL ? (gsize)(end - line->str) : JPEG_COM_MAX);
		}
		jpeg_write_marker(cinfo, JPEG_COM, (const JOCTET *)line->str, (unsigned int)line->len);
	}
}

static gboolean
encode_jpeg(
	const guint8  *rgba,
	gint           width,
	gint           height,
	gint           quality,
	GHashTable    *metadata,
	guint8       **out,
	gsize         *out_size,
	GError       **error
){
	struct jpeg_compress_struct cinfo;
	JpegError jerr;
	JpegState *state;

	state = g_new0(JpegState, 1);
	state->row = g_new(guint8, (gsize)width * 3);
	state->keys = metadata != NULL ? sorted_keys(metadata) : g_ptr_array_new();
	memset(&cinfo, 0, sizeof(cinfo));
	cinfo.err = jpeg_std_error(&jerr.pub);
	jerr.pub.error_exit = jpeg_error_exit;
	jerr.message[0] = '\0';
	if (setjmp(jerr.jump) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "JPEG: %s", jerr.message);
		jpeg_destroy_compress(&cinfo);
		jpeg_state_free(state);
		return FALSE;
	}
	jpeg_create_compress(&cinfo);
	jpeg_mem_dest(&cinfo, &state->buffer, &state->size);
	cinfo.image_width = (JDIMENSION)width;
	cinfo.image_height = (JDIMENSION)height;
	cinfo.input_components = 3;
	cinfo.in_color_space = JCS_RGB;
	jpeg_set_defaults(&cinfo);
	jpeg_set_quality(&cinfo, CLAMP(quality, 1, 100), TRUE);
	jpeg_start_compress(&cinfo, TRUE);
	if (metadata != NULL)
		write_comments(&cinfo, metadata, state->keys);
	while (cinfo.next_scanline < cinfo.image_height) {
		const guint8 *src = rgba + (gsize)cinfo.next_scanline * (gsize)width * 4;
		JSAMPROW rows[1];
		gint x;

		/* RGBA to RGB: photos are opaque */
		for (x = 0; x < width; x++) {
			state->row[x * 3] = src[x * 4];
			state->row[x * 3 + 1] = src[x * 4 + 1];
			state->row[x * 3 + 2] = src[x * 4 + 2];
		}
		rows[0] = (JSAMPROW)state->row;
		jpeg_write_scanlines(&cinfo, rows, 1);
	}
	jpeg_finish_compress(&cinfo);
	jpeg_destroy_compress(&cinfo);
	*out = (guint8 *)g_memdup2(state->buffer, (gsize)state->size);
	*out_size = (gsize)state->size;
	jpeg_state_free(state);
	return TRUE;
}
#endif

/* a JPEG's COM segments "key<TAB>value" (up to the first scan) */
static GHashTable *
read_jpeg_comments(
	const guint8  *data,
	gsize          size,
	GError       **error
){
	GHashTable *table;
	gsize at;

	table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	at = 2;
	while (at + 4 <= size) {
		guint8 marker;
		gsize length;

		if (data[at] != 0xFF) {
			g_hash_table_unref(table);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "JPEG: a segment does not start with 0xFF");
			return NULL;
		}
		marker = data[at + 1];
		if (marker == 0xFF) {
			at++;   /* fill byte */
			continue;
		}
		if (marker == 0xD9 || marker == 0xDA)
			break;   /* EOI, or the scan: no more headers */
		length = ((gsize)data[at + 2] << 8) | (gsize)data[at + 3];
		if (length < 2 || at + 2 + length > size) {
			g_hash_table_unref(table);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "JPEG: a segment runs past the end");
			return NULL;
		}
		if (marker == 0xFE) {
			g_autofree gchar *text = g_strndup((const gchar *)data + at + 4, length - 2);
			gchar *tab = strchr(text, '\t');

			if (tab != NULL && g_utf8_validate(text, -1, NULL)) {
				*tab = '\0';
				g_hash_table_replace(table, g_strdup(text), g_strdup(tab + 1));
			}
		}
		at += 2 + length;
	}
	return table;
}

/* --- WebP --- */

static void
put_le32(
	GByteArray *out,
	guint32     value
){
	guint8 b[4];

	b[0] = (guint8)(value & 0xff);
	b[1] = (guint8)((value >> 8) & 0xff);
	b[2] = (guint8)((value >> 16) & 0xff);
	b[3] = (guint8)((value >> 24) & 0xff);
	g_byte_array_append(out, b, 4);
}

static void
put_le24(
	GByteArray *out,
	guint32     value
){
	guint8 b[3];

	b[0] = (guint8)(value & 0xff);
	b[1] = (guint8)((value >> 8) & 0xff);
	b[2] = (guint8)((value >> 16) & 0xff);
	g_byte_array_append(out, b, 3);
}

static guint32
get_le32(const guint8 *p)
{
	return (guint32)p[0] | ((guint32)p[1] << 8) | ((guint32)p[2] << 16) | ((guint32)p[3] << 24);
}

/* the XMP packet of the entries */
static gchar *
xmp_packet(GHashTable *metadata)
{
	GString *xmp;
	GPtrArray *keys;
	guint i;

	xmp = g_string_new("<?xpacket begin=\"\xef\xbb\xbf\" id=\"W5M0MpCehiHzreSzNTczkc9d\"?>\n"
	                   "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\">\n"
	                   " <rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">\n"
	                   "  <rdf:Description rdf:about=\"\" xmlns:lfp=\"" LF_PHOTO_XMP_NAMESPACE "\">\n"
	                   "   <lfp:entries>\n    <rdf:Bag>\n");
	keys = metadata != NULL ? sorted_keys(metadata) : g_ptr_array_new();
	for (i = 0; i < keys->len; i++) {
		const gchar *key = (const gchar *)g_ptr_array_index(keys, i);
		const gchar *value = (const gchar *)g_hash_table_lookup(metadata, key);
		g_autofree gchar *k = g_markup_escape_text(key, -1);
		g_autofree gchar *v = g_markup_escape_text(value != NULL ? value : "", -1);

		g_string_append_printf(xmp, "     <rdf:li lfp:key=\"%s\" lfp:value=\"%s\"/>\n", k, v);
	}
	g_ptr_array_unref(keys);
	g_string_append(xmp, "    </rdf:Bag>\n   </lfp:entries>\n  </rdf:Description>\n </rdf:RDF>\n"
	                     "</x:xmpmeta>\n<?xpacket end=\"w\"?>");
	return g_string_free(xmp, FALSE);
}

#ifdef LF_HAS_WEBP
static gboolean
encode_webp(
	const guint8  *rgba,
	gint           width,
	gint           height,
	gint           quality,
	GHashTable    *metadata,
	guint8       **out,
	gsize         *out_size,
	GError       **error
){
	g_autofree gchar *xmp = NULL;
	GByteArray *file;
	uint8_t *simple;
	size_t size;
	gsize at;
	gsize xmp_len;
	gboolean found;

	simple = NULL;
	size = WebPEncodeRGBA(rgba, width, height, width * 4, (float)CLAMP(quality, 1, 100), &simple);
	if (size == 0 || simple == NULL || size < 20 || memcmp(simple, "RIFF", 4) != 0 ||
	    memcmp(simple + 8, "WEBP", 4) != 0) {
		WebPFree(simple);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "WebP: the encoder gave nothing");
		return FALSE;
	}
	/* the image chunk(s) of the simple layout: everything after the header,
	 * unless libwebp already wrote an extended file (alpha): then its VP8X
	 * is replaced and the rest kept */
	at = 12;
	found = FALSE;
	if (memcmp(simple + 12, "VP8X", 4) == 0) {
		at = 12 + 8 + 10;
		found = TRUE;
	}
	xmp = xmp_packet(metadata);
	xmp_len = strlen(xmp);

	file = g_byte_array_new();
	g_byte_array_append(file, (const guint8 *)"RIFF", 4);
	put_le32(file, 0);   /* the size, set below */
	g_byte_array_append(file, (const guint8 *)"WEBPVP8X", 8);
	put_le32(file, 10);
	{
		guint8 flags[4] = { 0x04, 0, 0, 0 };   /* XMP */

		if (found)
			flags[0] |= (guint8)(simple[20] & 0x10);   /* keep the alpha flag */
		g_byte_array_append(file, flags, 4);
	}
	put_le24(file, (guint32)(width - 1));
	put_le24(file, (guint32)(height - 1));
	g_byte_array_append(file, simple + at, (guint)(size - at));
	g_byte_array_append(file, (const guint8 *)"XMP ", 4);
	put_le32(file, (guint32)xmp_len);
	g_byte_array_append(file, (const guint8 *)xmp, (guint)xmp_len);
	if ((xmp_len & 1u) != 0) {
		guint8 pad = 0;

		g_byte_array_append(file, &pad, 1);
	}
	{
		guint32 riff = (guint32)file->len - 8;

		file->data[4] = (guint8)(riff & 0xff);
		file->data[5] = (guint8)((riff >> 8) & 0xff);
		file->data[6] = (guint8)((riff >> 16) & 0xff);
		file->data[7] = (guint8)((riff >> 24) & 0xff);
	}
	WebPFree(simple);
	*out_size = file->len;
	*out = g_byte_array_free(file, FALSE);
	return TRUE;
}
#endif

typedef struct {
	GHashTable *table;
	gboolean    ours;   /* inside an element that binds lfp to our namespace */
} XmpParse;

static void
xmp_start(
	GMarkupParseContext  *context,
	const gchar          *element,
	const gchar         **names,
	const gchar         **values,
	gpointer              user_data,
	GError              **error
){
	XmpParse *parse;
	const gchar *key;
	const gchar *value;
	guint i;

	(void)context;
	(void)error;
	parse = (XmpParse *)user_data;
	key = NULL;
	value = NULL;
	for (i = 0; names[i] != NULL; i++) {
		if (g_strcmp0(names[i], "xmlns:lfp") == 0 && g_strcmp0(values[i], LF_PHOTO_XMP_NAMESPACE) == 0)
			parse->ours = TRUE;
		else if (g_strcmp0(names[i], "lfp:key") == 0)
			key = values[i];
		else if (g_strcmp0(names[i], "lfp:value") == 0)
			value = values[i];
	}
	if (parse->ours && g_strcmp0(element, "rdf:li") == 0 && key != NULL && value != NULL)
		g_hash_table_replace(parse->table, g_strdup(key), g_strdup(value));
}

/* a WebP's XMP entries in our namespace (none when it has no XMP chunk) */
static GHashTable *
read_webp_xmp(
	const guint8  *data,
	gsize          size,
	GError       **error
){
	static const GMarkupParser parser = { xmp_start, NULL, NULL, NULL, NULL };
	GHashTable *table;
	gsize at;

	table = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	at = 12;
	while (at + 8 <= size) {
		guint32 length = get_le32(data + at + 4);

		if ((gsize)length > size - at - 8) {
			g_hash_table_unref(table);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "WebP: a chunk runs past the end");
			return NULL;
		}
		if (memcmp(data + at, "XMP ", 4) == 0) {
			GMarkupParseContext *context;
			XmpParse parse;
			const gchar *text;
			gsize len;

			parse.table = table;
			parse.ours = FALSE;
			text = (const gchar *)data + at + 8;
			len = length;
			/* the packet's processing instructions are passed over by GMarkup */
			context = g_markup_parse_context_new(&parser, G_MARKUP_DEFAULT_FLAGS, &parse, NULL);
			if (!g_markup_parse_context_parse(context, text, (gssize)len, error) ||
			    !g_markup_parse_context_end_parse(context, error)) {
				g_markup_parse_context_free(context);
				g_hash_table_unref(table);
				return NULL;
			}
			g_markup_parse_context_free(context);
		}
		at += 8 + length + (length & 1u);
	}
	return table;
}

/* --- the public functions --- */

gchar *
lf_photo_export_convert(
	const gchar    *png_path,
	LfPhotoFormat   format,
	gint            quality,
	GError        **error
){
	g_autoptr(GHashTable) metadata = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autofree guint8 *bytes = NULL;
	g_autofree gchar *path = NULL;
	const guint8 *pixels;
	gsize n_bytes;
	gsize n_pixels;
	gint width;
	gint height;
	gboolean ok;

	g_return_val_if_fail(png_path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (format == LF_PHOTO_FORMAT_PNG)
		return g_strdup(png_path);
	if (!lf_photo_format_is_available(format)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "this build has no %s encoder (it needs %s at build time)",
		            format == LF_PHOTO_FORMAT_JPEG ? "JPEG" : "WebP",
		            format == LF_PHOTO_FORMAT_JPEG ? "libjpeg (libjpeg-turbo-devel)" : "libwebp (libwebp-devel)");
		return NULL;
	}
	metadata = lrg_screenshot_read_png_metadata(png_path, error);
	if (metadata == NULL)
		return NULL;
	image = grl_image_new_from_file(png_path);
	if (image == NULL || grl_image_get_width(image) <= 0 || grl_image_get_height(image) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: the photo could not be read back", png_path);
		return NULL;
	}
	width = grl_image_get_width(image);
	height = grl_image_get_height(image);
	pixels = grl_image_get_pixels(image, &n_pixels);
	if (pixels == NULL || n_pixels < (gsize)width * (gsize)height * 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no RGBA pixels", png_path);
		return NULL;
	}

	ok = FALSE;
	n_bytes = 0;
	(void)quality;
	switch (format) {
	case LF_PHOTO_FORMAT_JPEG:
#ifdef LF_HAS_JPEG
		ok = encode_jpeg(pixels, width, height, quality, metadata, &bytes, &n_bytes, error);
#endif
		break;
	case LF_PHOTO_FORMAT_WEBP:
#ifdef LF_HAS_WEBP
		ok = encode_webp(pixels, width, height, quality, metadata, &bytes, &n_bytes, error);
#endif
		break;
	case LF_PHOTO_FORMAT_PNG:
	default:
		break;
	}
	if (!ok)
		return NULL;
	path = with_extension(png_path, lf_photo_format_get_extension(format));
	if (!g_file_set_contents(path, (const gchar *)bytes, (gssize)n_bytes, error))
		return NULL;
	if (g_unlink(png_path) != 0)
		g_warning("photo: %s written, but the PNG %s could not be removed", path, png_path);
	return g_steal_pointer(&path);
}

GHashTable *
lf_photo_export_read_metadata(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *data = NULL;
	gsize size;

	g_return_val_if_fail(path != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents(path, &data, &size, error))
		return NULL;
	if (size >= 8 && memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0)
		return lrg_screenshot_read_png_metadata(path, error);
	if (size >= 3 && (guint8)data[0] == 0xFF && (guint8)data[1] == 0xD8)
		return read_jpeg_comments((const guint8 *)data, size, error);
	if (size >= 12 && memcmp(data, "RIFF", 4) == 0 && memcmp(data + 8, "WEBP", 4) == 0)
		return read_webp_xmp((const guint8 *)data, size, error);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: not a PNG, JPEG or WebP file", path);
	return NULL;
}
