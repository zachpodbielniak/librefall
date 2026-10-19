/*
 * lf-dfu-sidecars.c - dyed paper-doll items, their rectangles, UI image
 * size sidecars and sky replacements in Daggerfall Unity's layout (gaps G8)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * See lf-dfu-sidecars-private.h.  Every lookup goes through the VFS's
 * override layers (packs and mods) by the name Daggerfall Unity uses; a
 * sidecar that does not parse is a warning and counts as none, so a broken
 * pack never breaks the game.
 */

#include "librefall.h"
#include "replace/lf-dfu-sidecars-private.h"

#include <math.h>
#include <string.h>

/* DyeColors (DaggerfallUnityEnums.cs) by value; NULL where it has none
 * (10 .. 14) or the value means "unchanged" (18, shared with Silver) */
static const gchar * const dye_names[] = {
	"Blue", "Grey", "Red", "DarkBrown", "Purple", "LightBrown", "White", "Aquamarine",
	"Yellow", "Green", NULL, NULL, NULL, NULL, NULL, "Iron", "Steel", NULL, NULL,
	"Elven", "Dwarven", "Mithril", "Adamantium", "Ebony", "Orcish", "Daedric"
};

const gchar *
lf_dfu_dye_name(gint dye)
{
	if (dye < 0 || dye >= (gint)G_N_ELEMENTS(dye_names))
		return NULL;
	return dye_names[dye];
}

/* --- the XML reader --- */

typedef struct {
	GHashTable *values;
	GPtrArray  *path;     /* element names from the root's children down */
	GString    *text;
	gint        depth;
} XmlRead;

static void
read_start(
	GMarkupParseContext  *context,
	const gchar          *element,
	const gchar         **names,
	const gchar         **values,
	gpointer              user_data,
	GError              **error
){
	XmlRead *read;
	guint i;

	(void)context;
	(void)error;
	read = (XmlRead *)user_data;
	read->depth++;
	if (read->depth >= 2)
		g_ptr_array_add(read->path, g_strdup(element));
	g_string_truncate(read->text, 0);
	/* the attributes of a root child: "child@attribute" */
	if (read->depth == 2) {
		for (i = 0; names[i] != NULL; i++)
			g_hash_table_replace(read->values, g_strdup_printf("%s@%s", element, names[i]),
			                     g_strstrip(g_strdup(values[i])));
	}
}

static void
read_end(
	GMarkupParseContext  *context,
	const gchar          *element,
	gpointer              user_data,
	GError              **error
){
	XmlRead *read;

	(void)context;
	(void)element;
	(void)error;
	read = (XmlRead *)user_data;
	if (read->depth == 2 || read->depth == 3) {
		g_autofree gchar *key = NULL;

		key = read->depth == 2 ? g_strdup((const gchar *)g_ptr_array_index(read->path, 0))
		                       : g_strdup_printf("%s/%s",
		                                         (const gchar *)g_ptr_array_index(read->path, 0),
		                                         (const gchar *)g_ptr_array_index(read->path, 1));
		/* an element holding children keeps no text of its own */
		if (!g_hash_table_contains(read->values, key))
			g_hash_table_replace(read->values, g_strdup(key),
			                     g_strstrip(g_strdup(read->text->str)));
	}
	if (read->depth >= 2 && read->path->len > 0)
		g_ptr_array_set_size(read->path, read->path->len - 1);
	g_string_truncate(read->text, 0);
	read->depth--;
}

static void
read_text(
	GMarkupParseContext  *context,
	const gchar          *text,
	gsize                 length,
	gpointer              user_data,
	GError              **error
){
	(void)context;
	(void)error;
	g_string_append_len(((XmlRead *)user_data)->text, text, (gssize)length);
}

GHashTable *
lf_dfu_xml_read(
	const gchar  *text,
	gssize        length,
	GError      **error
){
	static const GMarkupParser parser = { read_start, read_end, read_text, NULL, NULL };
	g_autoptr(GMarkupParseContext) context = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GHashTable) values = NULL;
	const gchar *body;
	gsize size;
	XmlRead read;
	gboolean ok;

	g_return_val_if_fail(text != NULL, NULL);

	/* GMarkup takes neither the XML declaration nor a BOM */
	body = text;
	size = length < 0 ? strlen(text) : (gsize)length;
	if (size >= 3 && memcmp(body, "\xEF\xBB\xBF", 3) == 0) {
		body += 3;
		size -= 3;
	}
	while (size > 0 && g_ascii_isspace(*body)) {
		body++;
		size--;
	}
	if (size >= 5 && memcmp(body, "<?xml", 5) == 0) {
		const gchar *close;

		close = g_strstr_len(body, (gssize)size, "?>");
		if (close == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "an unterminated XML declaration");
			return NULL;
		}
		size -= (gsize)(close + 2 - body);
		body = close + 2;
	}

	values = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	read.values = values;
	read.path = g_ptr_array_new_with_free_func(g_free);
	read.text = g_string_new(NULL);
	read.depth = 0;
	context = g_markup_parse_context_new(&parser, G_MARKUP_TREAT_CDATA_AS_TEXT, &read, NULL);
	ok = g_markup_parse_context_parse(context, body, (gssize)size, &local) &&
	     g_markup_parse_context_end_parse(context, &local);
	g_ptr_array_unref(read.path);
	g_string_free(read.text, TRUE);
	if (!ok) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
		            local != NULL ? local->message : "not XML");
		return NULL;
	}
	return (GHashTable *)g_steal_pointer(&values);
}

gboolean
lf_dfu_xml_float(
	GHashTable  *xml,
	const gchar *key,
	gfloat      *out
){
	const gchar *text;
	gchar *end;
	gdouble value;

	g_return_val_if_fail(xml != NULL && key != NULL && out != NULL, FALSE);

	text = (const gchar *)g_hash_table_lookup(xml, key);
	if (text == NULL || text[0] == '\0')
		return FALSE;
	end = NULL;
	value = g_ascii_strtod(text, &end);
	if (end == NULL || *end != '\0' || !isfinite(value))
		return FALSE;
	*out = (gfloat)value;
	return TRUE;
}

/* the sidecar at @relative, read; NULL (a warning for a broken one) */
static GHashTable *
find_xml(
	LfVfs       *vfs,
	const gchar *relative
){
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *owner;
	GHashTable *xml;
	gsize length;

	owner = NULL;
	path = lf_vfs_find_override(vfs, relative, &owner);
	if (path == NULL)
		return NULL;
	if (!g_file_get_contents(path, &text, &length, &error) ||
	    (xml = lf_dfu_xml_read(text, (gssize)length, &error)) == NULL) {
		g_warning("replacements: %s (from %s) is ignored: %s", path, owner != NULL ? owner : "?",
		          error->message);
		return NULL;
	}
	return xml;
}

/* --- dyed paper-doll items --- */

gchar *
lf_dfu_find_texture_dyed(
	LfVfs        *vfs,
	guint         archive,
	guint         record,
	guint         frame,
	gint          dye,
	const gchar **out_owner
){
	g_autofree gchar *relative = NULL;
	const gchar *name;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	name = lf_dfu_dye_name(dye);
	if (name == NULL)
		return NULL;
	relative = g_strdup_printf(LF_DFU_TEXTURES_DIR "/%03u_%u-%u_%s.png", archive, record, frame, name);
	return lf_vfs_find_override(vfs, relative, out_owner);
}

gboolean
lf_dfu_get_paperdoll_rect(
	LfVfs  *vfs,
	guint   archive,
	guint   record,
	guint   frame,
	gint    dye,
	gfloat *rect
){
	static const gchar *const keys[4] = { "rect/x", "rect/y", "rect/width", "rect/height" };
	g_autoptr(GHashTable) xml = NULL;
	g_autofree gchar *relative = NULL;
	const gchar *name;
	gfloat scale;
	gfloat value;
	gboolean any;
	guint k;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(rect != NULL, FALSE);

	/* MakeName(): the dyed name when the item has a dye */
	name = lf_dfu_dye_name(dye);
	if (name != NULL)
		relative = g_strdup_printf(LF_DFU_TEXTURES_DIR "/%03u_%u-%u_%s.xml", archive, record, frame,
		                           name);
	else
		relative = g_strdup_printf(LF_DFU_TEXTURES_DIR "/%03u_%u-%u.xml", archive, record, frame);
	xml = find_xml(vfs, relative);
	if (xml == NULL || !g_hash_table_contains(xml, "rect"))
		return FALSE;
	/* XMLManager.GetRect(): the values over the "scale" attribute */
	scale = 1.0f;
	if (lf_dfu_xml_float(xml, "rect@scale", &value) && value > 0.0f)
		scale = 1.0f / value;
	any = FALSE;
	for (k = 0; k < 4; k++) {
		if (lf_dfu_xml_float(xml, keys[k], &value)) {
			rect[k] = value * scale;
			any = TRUE;
		}
	}
	return any;
}

/* --- UI image sizes --- */

gboolean
lf_dfu_get_image_size(
	LfVfs       *vfs,
	const gchar *file,
	gint        *out_width,
	gint        *out_height
){
	g_autoptr(GHashTable) xml = NULL;
	g_autofree gchar *relative = NULL;
	gfloat width;
	gfloat height;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(file != NULL, FALSE);

	relative = g_strdup_printf(LF_DFU_IMG_DIR "/%s.xml", file);
	xml = find_xml(vfs, relative);
	if (xml == NULL || !lf_dfu_xml_float(xml, "width", &width) ||
	    !lf_dfu_xml_float(xml, "height", &height) || width < 1.0f || height < 1.0f ||
	    width > 65535.0f || height > 65535.0f)
		return FALSE;
	if (out_width != NULL)
		*out_width = (gint)(width + 0.5f);
	if (out_height != NULL)
		*out_height = (gint)(height + 0.5f);
	return TRUE;
}

/* --- skies --- */

gboolean
lf_dfu_find_day_sky(
	LfVfs  *vfs,
	gint    sky_index,
	gint    frame,
	gchar **out_east,
	gchar **out_west
){
	g_autofree gchar *east_rel = NULL;
	g_autofree gchar *west_rel = NULL;
	g_autofree gchar *east = NULL;
	g_autofree gchar *west = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(out_east != NULL && out_west != NULL, FALSE);

	*out_east = NULL;
	*out_west = NULL;
	if (sky_index < 0 || frame < 0)
		return FALSE;
	/* "SKY00_0-0.DAT": record 0 the east half, 1 the west */
	east_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/SKY%02d_0-%d.DAT.png", sky_index, frame);
	west_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/SKY%02d_1-%d.DAT.png", sky_index, frame);
	east = lf_vfs_find_override(vfs, east_rel, NULL);
	west = lf_vfs_find_override(vfs, west_rel, NULL);
	if (east == NULL || west == NULL)
		return FALSE;
	*out_east = (gchar *)g_steal_pointer(&east);
	*out_west = (gchar *)g_steal_pointer(&west);
	return TRUE;
}

gboolean
lf_dfu_find_night_sky(
	LfVfs  *vfs,
	gint    night_sky,
	gint    sky_index,
	gchar **out_east,
	gchar **out_west
){
	g_autofree gchar *whole = NULL;
	guint pass;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(out_east != NULL && out_west != NULL, FALSE);

	*out_east = NULL;
	*out_west = NULL;

	/* one picture on both halves: the set's, then the index's full one */
	for (pass = 0; pass < 2; pass++) {
		g_autofree gchar *relative = NULL;

		relative = pass == 0
			? g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITE%02dI0.IMG.png", night_sky)
			: g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITEFULL%02dI0.IMG.png", sky_index);
		whole = lf_vfs_find_override(vfs, relative, NULL);
		if (whole != NULL) {
			*out_east = g_strdup(whole);
			*out_west = (gchar *)g_steal_pointer(&whole);
			return TRUE;
		}
	}
	/* east and west pictures of the same two */
	for (pass = 0; pass < 2; pass++) {
		g_autofree gchar *east_rel = NULL;
		g_autofree gchar *west_rel = NULL;
		g_autofree gchar *east = NULL;
		g_autofree gchar *west = NULL;

		if (pass == 0) {
			east_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITE%02dI0-0.IMG.png", night_sky);
			west_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITE%02dI0-1.IMG.png", night_sky);
		} else {
			east_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITEFULL%02dI0-0.IMG.png", sky_index);
			west_rel = g_strdup_printf(LF_DFU_TEXTURES_DIR "/NITEFULL%02dI0-1.IMG.png", sky_index);
		}
		east = lf_vfs_find_override(vfs, east_rel, NULL);
		west = lf_vfs_find_override(vfs, west_rel, NULL);
		if (east != NULL && west != NULL) {
			*out_east = (gchar *)g_steal_pointer(&east);
			*out_west = (gchar *)g_steal_pointer(&west);
			return TRUE;
		}
	}
	return FALSE;
}
