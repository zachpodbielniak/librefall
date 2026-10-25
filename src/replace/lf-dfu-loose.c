/*
 * lf-dfu-loose.c - Daggerfall Unity's loose-file names and lookups
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The naming rules are ported from Daggerfall Unity's asset injection
 * (Assets/Scripts/Utility/AssetInjection/TextureReplacement.cs,
 * SoundReplacement.cs and XMLManager.cs, Internal/DaggerfallSongPlayer.cs,
 * Game/UserInterface/DaggerfallFont.cs; MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop, original authors TheLacus and Gavin
 * Clayton, https://github.com/Interkarma/daggerfall-unity).  Only file
 * names and the sidecar keys are taken; no code or data.  See
 * docs/licenses.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfDfuTextureMap, lf_dfu_texture_map,
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_ALBEDO, "albedo"),
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_NORMAL, "normal"),
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_HEIGHT, "height"),
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_EMISSION, "emission"),
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_METALLIC_GLOSS, "metallic-gloss"),
	G_DEFINE_ENUM_VALUE(LF_DFU_TEXTURE_MAP_MASK, "mask"))

/* TextureMap member names: the file suffixes */
static const gchar * const map_suffixes[] = {
	NULL, "Normal", "Height", "Emission", "MetallicGloss", "Mask"
};

/* MetalTypes members after None, in WeaponMaterialTypes order */
static const gchar * const metal_names[] = {
	"Iron", "Steel", "Silver", "Elven", "Dwarven", "Mithril", "Adamantium",
	"Ebony", "Orcish", "Daedric"
};

gchar *
lf_dfu_texture_name(
	guint           archive,
	guint           record,
	guint           frame,
	LfDfuTextureMap map
){
	/* GetName(): "{0:000}_{1}-{2}", then "_" + the map unless albedo */
	if ((guint)map >= G_N_ELEMENTS(map_suffixes) || map_suffixes[map] == NULL)
		return g_strdup_printf("%03u_%u-%u", archive, record, frame);
	return g_strdup_printf("%03u_%u-%u_%s", archive, record, frame, map_suffixes[map]);
}

/*
 * texture_candidates:
 * The names lf_dfu_find_texture() tries, preferred first.  @dfu,
 * @prefixed and @legacy are owned by the caller (NULL in, freed by
 * g_autofree).  @candidates is four slots, NULL-terminated.
 */
static void
texture_candidates(
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	gchar           **dfu,
	gchar           **prefixed,
	gchar           **legacy,
	const gchar     **candidates
){
	g_autofree gchar *name = NULL;

	name = lf_dfu_texture_name(archive, record, frame, map);
	*dfu = g_strdup_printf(LF_DFU_TEXTURES_DIR "/%s.png", name);
	*prefixed = g_strdup_printf(LF_DFU_TEXTURES_DIR "/TEXTURE.%s.png", name);
	*legacy = NULL;
	candidates[0] = *dfu;
	candidates[1] = *prefixed;
	candidates[2] = NULL;
	candidates[3] = NULL;
	if (map == LF_DFU_TEXTURE_MAP_ALBEDO) {
		*legacy = g_strdup_printf("textures/TEXTURE.%03u/%u-%u.png", archive, record, frame);
		candidates[2] = *legacy;
	}
}

gchar *
lf_dfu_find_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	const gchar     **out_owner
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *prefixed = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[4];

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	texture_candidates(archive, record, frame, map, &dfu, &prefixed, &legacy, candidates);
	return lf_vfs_find_override_first(vfs, candidates, out_owner, NULL);
}

gboolean
lf_dfu_has_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	const gchar     **out_owner
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *prefixed = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[4];

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);

	texture_candidates(archive, record, frame, map, &dfu, &prefixed, &legacy, candidates);
	return lf_vfs_has_override_first(vfs, candidates, out_owner, NULL);
}

gboolean
lf_dfu_texture_size(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	guint            *width,
	guint            *height
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *prefixed = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[4];

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(width != NULL && height != NULL, FALSE);

	texture_candidates(archive, record, frame, map, &dfu, &prefixed, &legacy, candidates);
	return lf_vfs_override_image_size(vfs, candidates, width, height);
}

gboolean
lf_dfu_open_texture(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	GBytes          **out_rgba,
	guint            *out_width,
	guint            *out_height,
	gchar           **out_path,
	const gchar     **out_owner
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *prefixed = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[4];

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);

	texture_candidates(archive, record, frame, map, &dfu, &prefixed, &legacy, candidates);
	return lf_vfs_open_override(vfs, candidates, out_rgba, out_width, out_height, out_path, out_owner);
}

GBytes *
lf_dfu_load_blocks(
	LfVfs            *vfs,
	guint             archive,
	guint             record,
	guint             frame,
	LfDfuTextureMap   map,
	gint             *out_format,
	guint            *out_width,
	guint            *out_height
){
	g_autofree gchar *dfu = NULL;
	g_autofree gchar *prefixed = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[4];

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(out_format != NULL, NULL);
	g_return_val_if_fail(out_width != NULL && out_height != NULL, NULL);

	texture_candidates(archive, record, frame, map, &dfu, &prefixed, &legacy, candidates);
	return lf_vfs_load_blocks(vfs, candidates, out_format, out_width, out_height);
}

gchar *
lf_dfu_find_image(
	LfVfs        *vfs,
	const gchar  *file,
	const gchar **out_owner
){
	g_autofree gchar *relative = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(file != NULL, NULL);

	relative = g_strdup_printf(LF_DFU_IMG_DIR "/%s.png", file);
	return lf_vfs_find_override(vfs, relative, out_owner);
}

const gchar *
lf_dfu_metal_name(gint material)
{
	if (material < 0 || material >= (gint)G_N_ELEMENTS(metal_names))
		return NULL;
	return metal_names[material];
}

gchar *
lf_dfu_find_cif(
	LfVfs        *vfs,
	const gchar  *file,
	guint         record,
	guint         frame,
	const gchar  *metal,
	const gchar **out_owner
){
	g_autofree gchar *relative = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(file != NULL, NULL);

	/* GetNameCifRci(): "{file}_{record}-{frame}" [+ "_" + metal] */
	if (metal != NULL)
		relative = g_strdup_printf(LF_DFU_CIFRCI_DIR "/%s_%u-%u_%s.png", file, record, frame, metal);
	else
		relative = g_strdup_printf(LF_DFU_CIFRCI_DIR "/%s_%u-%u.png", file, record, frame);
	return lf_vfs_find_override(vfs, relative, out_owner);
}

gchar *
lf_dfu_sound_name(gint clip)
{
	const gchar *kebab;
	GString *out;
	gboolean upper;
	const gchar *p;

	kebab = lf_sound_clip_get_name(clip);
	if (kebab == NULL)
		return NULL;

	/* "arena-footstep1" -> "ArenaFootstep1": the table is the SoundClips
	 * enum in kebab case, so this is its exact inverse */
	out = g_string_new(NULL);
	upper = TRUE;
	for (p = kebab; *p != '\0'; p++) {
		if (*p == '-') {
			upper = TRUE;
			continue;
		}
		g_string_append_c(out, upper ? g_ascii_toupper(*p) : *p);
		upper = FALSE;
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_dfu_find_sound(
	LfVfs        *vfs,
	gint          clip,
	const gchar **out_owner
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *wav = NULL;
	g_autofree gchar *ogg = NULL;
	g_autofree gchar *mp3 = NULL;
	g_autofree gchar *legacy = NULL;
	const gchar *candidates[5];
	guint n;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);

	if (out_owner != NULL)
		*out_owner = NULL;
	if (clip < 0)
		return NULL;

	n = 0;
	name = lf_dfu_sound_name(clip);
	if (name != NULL) {
		wav = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.wav", name);
		ogg = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.ogg", name);
		mp3 = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.mp3", name);
		candidates[n++] = wav;
		candidates[n++] = ogg;
		candidates[n++] = mp3;
	}
	legacy = g_strdup_printf("sound/%d.wav", clip);
	candidates[n++] = legacy;
	candidates[n] = NULL;
	return lf_vfs_find_override_first(vfs, candidates, out_owner, NULL);
}

gchar *
lf_dfu_song_name(const gchar *song)
{
	g_autofree gchar *base = NULL;
	g_autofree gchar *lower = NULL;
	gchar *dot;

	g_return_val_if_fail(song != NULL, NULL);

	/* EnumToFilename() in reverse: "song_" + the name without ".HMI" */
	base = g_path_get_basename(song);
	dot = strrchr(base, '.');
	if (dot != NULL && dot != base)
		*dot = '\0';
	lower = g_ascii_strdown(base, -1);
	return g_strconcat("song_", lower, NULL);
}

gchar *
lf_dfu_find_song(
	LfVfs        *vfs,
	const gchar  *song,
	gboolean     *out_is_midi,
	const gchar **out_owner
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *ogg = NULL;
	g_autofree gchar *mid = NULL;
	const gchar *candidates[3];
	gchar *path;
	gint index;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(song != NULL, NULL);

	name = lf_dfu_song_name(song);
	ogg = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.ogg", name);
	mid = g_strdup_printf(LF_DFU_SOUND_DIR "/%s.mid", name);
	candidates[0] = ogg;
	candidates[1] = mid;
	candidates[2] = NULL;
	path = lf_vfs_find_override_first(vfs, candidates, out_owner, &index);
	if (out_is_midi != NULL)
		*out_is_midi = path != NULL && index == 1;
	return path;
}

gchar *
lf_dfu_find_font(
	LfVfs        *vfs,
	const gchar  *font,
	const gchar **out_owner
){
	g_autofree gchar *relative = NULL;

	g_return_val_if_fail(LF_IS_VFS(vfs), NULL);
	g_return_val_if_fail(font != NULL, NULL);

	relative = g_strdup_printf(LF_DFU_FONTS_DIR "/%s", font);
	return lf_vfs_find_override(vfs, relative, out_owner);
}

/* --- billboard sidecars --- */

typedef struct {
	gint     depth;
	gchar   *element;  /* the root's child being read */
	GString *text;
	gfloat   scale_x;
	gfloat   scale_y;
} XmlScan;

static void
xml_start(
	GMarkupParseContext  *context,
	const gchar          *element,
	const gchar         **attribute_names,
	const gchar         **attribute_values,
	gpointer              user_data,
	GError              **error
){
	XmlScan *scan;

	(void)context;
	(void)attribute_names;
	(void)attribute_values;
	(void)error;
	scan = (XmlScan *)user_data;
	scan->depth++;
	if (scan->depth == 2) {
		g_free(scan->element);
		scan->element = g_strdup(element);
		g_string_truncate(scan->text, 0);
	}
}

/* an invariant-culture positive finite number, else an error */
static gboolean
parse_scale(
	const gchar  *element,
	const gchar  *text,
	gfloat       *out,
	GError      **error
){
	g_autofree gchar *stripped = NULL;
	gchar *end;
	gdouble value;

	stripped = g_strstrip(g_strdup(text));
	end = NULL;
	value = g_ascii_strtod(stripped, &end);
	if (*stripped == '\0' || end == NULL || *end != '\0' || !isfinite(value) || value <= 0.0 ||
	    value > 1000.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "<%s> is \"%s\", not a positive number", element, stripped);
		return FALSE;
	}
	*out = (gfloat)value;
	return TRUE;
}

static void
xml_end(
	GMarkupParseContext  *context,
	const gchar          *element,
	gpointer              user_data,
	GError              **error
){
	XmlScan *scan;

	(void)context;
	(void)element;
	scan = (XmlScan *)user_data;
	if (scan->depth == 2 && scan->element != NULL) {
		/* XElement.Element(key) is case-sensitive */
		if (strcmp(scan->element, "scaleX") == 0)
			parse_scale("scaleX", scan->text->str, &scan->scale_x, error);
		else if (strcmp(scan->element, "scaleY") == 0)
			parse_scale("scaleY", scan->text->str, &scan->scale_y, error);
	}
	scan->depth--;
}

static void
xml_text(
	GMarkupParseContext  *context,
	const gchar          *text,
	gsize                 length,
	gpointer              user_data,
	GError              **error
){
	XmlScan *scan;

	(void)context;
	(void)error;
	scan = (XmlScan *)user_data;
	if (scan->depth == 2)
		g_string_append_len(scan->text, text, (gssize)length);
}

gboolean
lf_dfu_parse_billboard_xml(
	const gchar  *text,
	gssize        length,
	gfloat       *out_scale_x,
	gfloat       *out_scale_y,
	GError      **error
){
	static const GMarkupParser parser = { xml_start, xml_end, xml_text, NULL, NULL };
	g_autoptr(GMarkupParseContext) context = NULL;
	g_autoptr(GError) local = NULL;
	const gchar *body;
	gsize size;
	XmlScan scan;
	gboolean ok;

	g_return_val_if_fail(text != NULL, FALSE);
	g_return_val_if_fail(out_scale_x != NULL && out_scale_y != NULL, FALSE);

	*out_scale_x = 1.0f;
	*out_scale_y = 1.0f;

	/* GMarkup does not take the XML declaration or a BOM */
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
			return FALSE;
		}
		size -= (gsize)(close + 2 - body);
		body = close + 2;
	}

	memset(&scan, 0, sizeof(scan));
	scan.text = g_string_new(NULL);
	scan.scale_x = 1.0f;
	scan.scale_y = 1.0f;
	context = g_markup_parse_context_new(&parser, G_MARKUP_TREAT_CDATA_AS_TEXT, &scan, NULL);
	ok = g_markup_parse_context_parse(context, body, (gssize)size, &local) &&
	     g_markup_parse_context_end_parse(context, &local);
	g_string_free(scan.text, TRUE);
	g_free(scan.element);
	if (!ok) {
		/* GMarkup errors and our scale errors read the same to modders */
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s",
		            local != NULL ? local->message : "not XML");
		return FALSE;
	}
	*out_scale_x = scan.scale_x;
	*out_scale_y = scan.scale_y;
	return TRUE;
}

gboolean
lf_dfu_get_billboard_scale(
	LfVfs  *vfs,
	guint   archive,
	guint   record,
	gfloat *out_scale_x,
	gfloat *out_scale_y
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *relative = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *owner;
	gsize length;

	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(out_scale_x != NULL && out_scale_y != NULL, FALSE);

	*out_scale_x = 1.0f;
	*out_scale_y = 1.0f;

	/* SetBillboardScale(): GetName(archive, record) is frame 0's name */
	name = lf_dfu_texture_name(archive, record, 0, LF_DFU_TEXTURE_MAP_ALBEDO);
	relative = g_strdup_printf(LF_DFU_TEXTURES_DIR "/%s.xml", name);
	owner = NULL;
	path = lf_vfs_find_override(vfs, relative, &owner);
	if (path == NULL)
		return FALSE;

	if (!g_file_get_contents(path, &text, &length, &error) ||
	    !lf_dfu_parse_billboard_xml(text, (gssize)length, out_scale_x, out_scale_y, &error)) {
		g_warning("replacements: %s (from %s) is ignored: %s", path,
		          owner != NULL ? owner : "?", error->message);
		*out_scale_x = 1.0f;
		*out_scale_y = 1.0f;
		return FALSE;
	}
	return TRUE;
}
