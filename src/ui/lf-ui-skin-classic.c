/*
 * lf-ui-skin-classic.c - Daggerfall's look: 320x200 pixel art, FNT fonts
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The classic LfUiSkin: whole-number UI scale, FNT bitmap fonts drawn
 * from per-font glyph atlases, IMG/CIF/RCI/TEXTURE/mod art decoded on
 * the CPU and uploaded on first draw.
 *
 * Glyph metrics (ASCII 33 first, space = fixed width - 1, one pixel of
 * spacing, '?' for missing glyphs) and the default text and shadow
 * colours are ported from Daggerfall Unity's DaggerfallFont and
 * DaggerfallUI (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop, https://github.com/Interkarma/daggerfall-unity).
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"
#include "replace/lf-dfu-sidecars-private.h"
#include "formats/lf-fnt-ttf-private.h"

#include <libregnum.h>
#include <stdio.h>
#include <string.h>

/* the first character of glyph 0 and the fallback character */
#define LF_UI_CLASSIC_ASCII_START (33)
#define LF_UI_CLASSIC_ERROR_CODE  ((gunichar)'?')

/* the glyph atlas: 16 columns of 16x16 cells */
#define LF_UI_CLASSIC_ATLAS_COLUMNS (16)
#define LF_UI_CLASSIC_ATLAS_ROWS \
	((LF_FNT_GLYPH_COUNT + LF_UI_CLASSIC_ATLAS_COLUMNS - 1) / LF_UI_CLASSIC_ATLAS_COLUMNS)

/* DaggerfallUI.DaggerfallDefaultTextColor / DefaultShadowColor */
static const gfloat classic_text_color[4] = {
	243.0f / 255.0f, 239.0f / 255.0f, 44.0f / 255.0f, 1.0f
};
static const gfloat classic_shadow_color[4] = {
	93.0f / 255.0f, 77.0f / 255.0f, 12.0f / 255.0f, 1.0f
};

/* the fallback glyphs: opaque from this much coverage (crisp pixels) */
#define LF_UI_CLASSIC_FALLBACK_THRESHOLD (80)

/* the fallback face's em height for a FNT's fixed height: its capitals
 * about as tall as the FNT's */
#define LF_UI_CLASSIC_FALLBACK_EM (1.4f)

/* combining marks drawn on one composed character at most */
#define LF_UI_CLASSIC_MAX_MARKS (2)

/*
 * M9: the combining marks a Latin letter with diacritics decomposes to,
 * drawn as small pixel patterns over (or under) the FNT's base letter,
 * so accented Latin text keeps the classic look.  Rows are drawn top
 * down, '#' is a pixel; marks above sit right over the base glyph's top
 * row, marks below right under its bottom row.  Our own patterns.
 */
static const struct {
	gunichar     mark;
	const gchar *rows[2];
	gboolean     below;
} classic_marks[] = {
	{ 0x0300, { "#..", ".#." }, FALSE },  /* grave */
	{ 0x0301, { "..#", ".#." }, FALSE },  /* acute */
	{ 0x0302, { ".#.", "#.#" }, FALSE },  /* circumflex */
	{ 0x0303, { "##.", ".##" }, FALSE },  /* tilde */
	{ 0x0304, { "###", NULL }, FALSE },   /* macron */
	{ 0x0306, { "#.#", ".#." }, FALSE },  /* breve */
	{ 0x0307, { "#", NULL }, FALSE },     /* dot above */
	{ 0x0308, { "#.#", NULL }, FALSE },   /* diaeresis */
	{ 0x030A, { ".#.", "#.#" }, FALSE },  /* ring above */
	{ 0x030B, { ".#.#", "#.#." }, FALSE }, /* double acute */
	{ 0x030C, { "#.#", ".#." }, FALSE },  /* caron */
	{ 0x0327, { ".#", "#." }, TRUE },     /* cedilla */
	{ 0x0328, { "#.", ".#" }, TRUE }      /* ogonek */
};

/* where the baseline of a FNT line lies, as a share of its fixed height */
#define LF_UI_CLASSIC_BASELINE (0.8f)

/* one loaded font, its (lazy) GPU atlas and its fallback glyphs */
typedef struct {
	LfFntFile     *fnt;
	GrlTexture    *atlas;
	guint          index;          /* N of FONT000N.FNT (3 for other ids) */
	LrgFontAtlas  *fallback;       /* M9: glyphs the FNT lacks, nullable */
	gchar         *fallback_path;  /* the face @fallback was built from */
} LfUiClassicFont;

/* how one character is drawn */
typedef struct {
	gint          fnt;   /* FNT glyph index; -1 a space; -2 a fallback glyph */
	GrlRectangle  cell;  /* the fallback glyph's cell in its atlas */
	gint          marks[LF_UI_CLASSIC_MAX_MARKS]; /* classic_marks index, -1 none */
} LfUiClassicGlyph;

struct _LfUiSkinClassic {
	GObject     parent_instance;

	LfAssets   *assets;     /* owned, nullable before load */
	gint        scale_setting;
	gfloat      scale;      /* of the current pass (whole unless a
	                         * modern skin drives the pass) */
	gboolean    smooth;     /* bilinear art (the modern skin) */
	GHashTable *fonts;      /* upper-case id -> LfUiClassicFont */
	GHashTable *sources;    /* spec -> LfUiTextureSource (parse cache) */
	GHashTable *images;     /* key -> GrlImage */
	GHashTable *original;   /* key -> w << 16 | h of a replaced image's
	                         * original (the layout's size) */
	GHashTable *textures;   /* key -> GrlTexture */
	guint       texture_serial; /* lf_ui_skin_get_texture_filter()'s: the uploads follow it (gaps) */
	GHashTable *failed;     /* spec or key -> TRUE (reported once) */
	GHashTable *palettes;   /* upper-case name -> LfPalette */
	guint       generation; /* G7: the asset store's when the art caches filled */
};

static void lf_ui_skin_classic_iface_init(LfUiSkinInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfUiSkinClassic, lf_ui_skin_classic, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_UI_SKIN, lf_ui_skin_classic_iface_init))

/* --- fonts --- */

static void
classic_font_free(gpointer data)
{
	LfUiClassicFont *font;

	font = (LfUiClassicFont *)data;
	g_clear_object(&font->atlas);
	g_clear_object(&font->fnt);
	g_clear_object(&font->fallback);
	g_free(font->fallback_path);
	g_free(font);
}

/* "font0003" / "FONT0003.FNT" / "art:FONT0003.FNT" -> "FONT0003.FNT" */
static gchar *
normalize_font_id(const gchar *font_id)
{
	gchar *upper;
	gchar *id;

	/* the art prefix only matters to the modern skin */
	if (g_str_has_prefix(font_id, LF_UI_SKIN_ART_FONT_PREFIX))
		font_id += strlen(LF_UI_SKIN_ART_FONT_PREFIX);
	upper = g_ascii_strup(font_id, -1);
	if (strchr(upper, '.') != NULL)
		return upper;
	id = g_strconcat(upper, ".FNT", NULL);
	g_free(upper);
	return id;
}

/* the named font, else the default font, else NULL */
static LfUiClassicFont *
find_font(
	LfUiSkinClassic *self,
	const gchar     *font_id
){
	LfUiClassicFont *font;

	font = NULL;
	if (font_id != NULL) {
		g_autofree gchar *id = NULL;

		id = normalize_font_id(font_id);
		font = (LfUiClassicFont *)g_hash_table_lookup(self->fonts, id);
	}
	if (font == NULL)
		font = (LfUiClassicFont *)g_hash_table_lookup(self->fonts,
		                                              LF_UI_SKIN_CLASSIC_DEFAULT_FONT);
	return font;
}

/* the glyph index of a character, or -1 for a space */
static gint
glyph_index(gunichar c)
{
	if (c == (gunichar)' ')
		return -1;
	if (c < LF_UI_CLASSIC_ASCII_START ||
	    c >= (gunichar)(LF_UI_CLASSIC_ASCII_START + LF_FNT_GLYPH_COUNT))
		c = LF_UI_CLASSIC_ERROR_CODE;
	return (gint)(c - LF_UI_CLASSIC_ASCII_START);
}

/* pen advance of a glyph index (-1 = space), spacing included */
static gint
glyph_advance(
	LfUiClassicFont *font,
	gint             glyph
){
	gint width;

	if (glyph < 0)
		width = (gint)lf_fnt_file_get_fixed_width(font->fnt) - 1;
	else
		width = MAX(0, lf_fnt_file_get_glyph_width(font->fnt, (guint)glyph));
	return MAX(0, width) + LF_UI_SKIN_CLASSIC_GLYPH_SPACING;
}

/* the next character of a UTF-8 line; invalid bytes become '?' */
static gunichar
next_char(const gchar **p)
{
	gunichar c;

	c = g_utf8_get_char_validated(*p, -1);
	if (c == (gunichar)-1 || c == (gunichar)-2) {
		(*p)++;
		return LF_UI_CLASSIC_ERROR_CODE;
	}
	*p = g_utf8_next_char(*p);
	return c;
}

/*
 * M9 (U9.6): characters outside printable ASCII come from the fallback
 * face when it has them (a translation's accented letters), then from
 * the FNT's own extended glyphs when they are not empty, else '?'.
 */
/* the classic_marks index of a combining mark, or -1 */
static gint
mark_index(gunichar mark)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(classic_marks); i++)
		if (classic_marks[i].mark == mark)
			return (gint)i;
	return -1;
}

/*
 * @c as a printable ASCII letter of the FNT plus combining marks we draw
 * (é = e + acute, Ŝ = S + circumflex); FALSE when it is anything else
 */
static gboolean
compose_latin(
	gunichar          c,
	LfUiClassicGlyph *out
){
	gunichar parts[4];
	gsize n;
	gsize i;

	n = g_unichar_fully_decompose(c, FALSE, parts, G_N_ELEMENTS(parts));
	if (n < 2 || n > 1 + LF_UI_CLASSIC_MAX_MARKS ||
	    parts[0] < LF_UI_CLASSIC_ASCII_START || parts[0] >= 127)
		return FALSE;
	for (i = 1; i < n; i++) {
		out->marks[i - 1] = mark_index(parts[i]);
		if (out->marks[i - 1] < 0)
			return FALSE;
	}
	out->fnt = (gint)(parts[0] - LF_UI_CLASSIC_ASCII_START);
	return TRUE;
}

static void
classify(
	LfUiClassicFont  *font,
	gunichar          c,
	LfUiClassicGlyph *out
){
	gint index;

	out->marks[0] = -1;
	out->marks[1] = -1;
	if (c == (gunichar)' ') {
		out->fnt = -1;
		return;
	}
	if (c >= LF_UI_CLASSIC_ASCII_START && c < 127) {
		out->fnt = (gint)(c - LF_UI_CLASSIC_ASCII_START);
		return;
	}
	/* accented Latin letters: the FNT letter and our marks */
	if (compose_latin(c, out))
		return;
	out->marks[0] = -1;
	out->marks[1] = -1;
	if (font->fallback != NULL && lrg_font_atlas_lookup(font->fallback, c, &out->cell)) {
		out->fnt = -2;
		return;
	}
	index = glyph_index(c);
	if (c >= 127 && c < (gunichar)(LF_UI_CLASSIC_ASCII_START + LF_FNT_GLYPH_COUNT) &&
	    lf_fnt_file_get_glyph_width(font->fnt, (guint)index) <= 0)
		index = glyph_index(LF_UI_CLASSIC_ERROR_CODE);
	out->fnt = index;
}

/* pen advance of a classified character, spacing included */
static gint
classic_advance(
	LfUiClassicFont        *font,
	const LfUiClassicGlyph *glyph
){
	if (glyph->fnt == -2)
		return MAX(1, (gint)(glyph->cell.width + 0.5f));
	return glyph_advance(font, glyph->fnt);
}

/* @text holds a byte outside ASCII */
static gboolean
has_non_ascii(const gchar *text)
{
	const guchar *p;

	for (p = (const guchar *)text; *p != '\0'; p++)
		if (*p >= 0x80)
			return TRUE;
	return FALSE;
}

/* @text has a character neither the FNT nor the composed marks draw */
static gboolean
needs_face(const gchar *text)
{
	const gchar *p;

	for (p = text; *p != '\0'; p = g_utf8_next_char(p)) {
		LfUiClassicGlyph composed;
		gunichar c;

		c = g_utf8_get_char_validated(p, -1);
		if (c == (gunichar)-1 || c == (gunichar)-2)
			return FALSE;
		if (c >= 127 && !compose_latin(c, &composed))
			return TRUE;
	}
	return FALSE;
}

/*
 * makes sure the fallback face of @font holds the characters of @text:
 * the face is the default LfL10n's (the pack's FONT000N-SDF, else
 * ui.fallback-font, else a system font); a different face rebuilds it
 */
static void
ensure_fallback(
	LfUiClassicFont *font,
	const gchar     *text
){
	const gchar *path;

	if (!has_non_ascii(text) || !needs_face(text))
		return;
	path = lf_l10n_get_fallback_font(lf_l10n_get_default(), font->index);
	if (path == NULL)
		return;
	if (font->fallback == NULL || g_strcmp0(font->fallback_path, path) != 0) {
		g_autoptr(GError) error = NULL;
		gfloat em;

		g_clear_object(&font->fallback);
		g_free(font->fallback_path);
		font->fallback_path = g_strdup(path);
		em = (gfloat)lf_fnt_file_get_fixed_height(font->fnt) * LF_UI_CLASSIC_FALLBACK_EM;
		font->fallback = lrg_font_atlas_new_from_file(path, MAX(em, 4.0f), &error);
		if (font->fallback == NULL) {
			g_warning("classic skin: fallback font %s: %s", path, error->message);
			return;
		}
		lrg_font_atlas_set_alpha_threshold(font->fallback, LF_UI_CLASSIC_FALLBACK_THRESHOLD);
	}
	{
		g_autoptr(GString) wanted = g_string_new(NULL);
		const gchar *p;

		/* only what the FNT does not draw itself */
		for (p = text; *p != '\0'; p = g_utf8_next_char(p)) {
			gunichar c;

			c = g_utf8_get_char_validated(p, -1);
			if (c == (gunichar)-1 || c == (gunichar)-2)
				break;
			if (c >= 127) {
				LfUiClassicGlyph composed;

				if (!compose_latin(c, &composed))
					g_string_append_unichar(wanted, c);
			}
		}
		lrg_font_atlas_add_text(font->fallback, wanted->str);
	}
}

/* width of one line (up to @end) in font pixels */
static gint
line_width(
	LfUiClassicFont *font,
	const gchar     *line,
	const gchar     *end
){
	const gchar *p;
	gint width;

	width = 0;
	p = line;
	while (p < end && *p != '\0') {
		LfUiClassicGlyph glyph;

		classify(font, next_char(&p), &glyph);
		width += classic_advance(font, &glyph);
	}
	return width;
}

/* --- palettes and images (CPU) --- */

/* a palette by ARENA2 name, cached; ART_PAL.COL comes from the assets */
static LfPalette *
get_palette(
	LfUiSkinClassic  *self,
	const gchar      *name,
	GError          **error
){
	g_autofree gchar *upper = NULL;
	g_autoptr(GBytes) bytes = NULL;
	LfPalette *palette;

	upper = g_ascii_strup(name, -1);
	palette = (LfPalette *)g_hash_table_lookup(self->palettes, upper);
	if (palette != NULL)
		return palette;

	if (g_strcmp0(upper, "ART_PAL.COL") == 0) {
		palette = lf_assets_get_palette(self->assets, error);
		if (palette == NULL)
			return NULL;
		palette = lf_palette_ref(palette);
	} else {
		bytes = lf_vfs_map_arena2(lf_assets_get_vfs(self->assets), upper, error);
		if (bytes == NULL)
			return NULL;
		palette = lf_palette_new_from_bytes(bytes,
			g_strcmp0(upper, "MAP.PAL") == 0 ? 4 : 1, error);
		if (palette == NULL)
			return NULL;
	}
	g_hash_table_insert(self->palettes, g_steal_pointer(&upper), palette);
	return palette;
}

/* an RGBA image from indexed pixels; @alpha_index is transparent
 * (index 0, or the source's "?alpha=N") */
static GrlImage *
image_from_indexed(
	LfIndexedImage *indexed,
	LfPalette      *palette,
	gint            alpha_index
){
	g_autoptr(GBytes) rgba = NULL;

	rgba = lf_indexed_image_to_rgba(indexed, palette, alpha_index);
	return grl_image_new_from_pixels((gint)lf_indexed_image_get_width(indexed),
	                                 (gint)lf_indexed_image_get_height(indexed),
	                                 GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                 (const guint8 *)g_bytes_get_data(rgba, NULL));
}

static GrlImage *
decode_classic(
	LfUiSkinClassic          *self,
	const LfUiTextureSource  *source,
	GError                  **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) indexed = NULL;
	LfPalette *palette;

	bytes = lf_vfs_map_arena2(lf_assets_get_vfs(self->assets), source->file, error);
	if (bytes == NULL)
		return NULL;
	img = lf_img_file_new_from_bytes(bytes, source->file, error);
	if (img == NULL)
		return NULL;
	palette = lf_img_file_get_palette(img);
	if (palette == NULL) {
		palette = get_palette(self, lf_img_file_get_palette_name(img), error);
		if (palette == NULL)
			return NULL;
	}
	indexed = lf_img_file_get_image(img);
	return image_from_indexed(indexed, palette, source->alpha_index);
}

static GrlImage *
decode_cif(
	LfUiSkinClassic          *self,
	const LfUiTextureSource  *source,
	GError                  **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfCifRciFile) cif = NULL;
	g_autoptr(LfIndexedImage) indexed = NULL;
	LfPalette *palette;

	bytes = lf_vfs_map_arena2(lf_assets_get_vfs(self->assets), source->file, error);
	if (bytes == NULL)
		return NULL;
	cif = lf_cif_rci_file_new_from_bytes(bytes, source->file, error);
	if (cif == NULL)
		return NULL;
	indexed = lf_cif_rci_file_get_frame(cif, source->record, source->frame, error);
	if (indexed == NULL)
		return NULL;
	palette = get_palette(self, "ART_PAL.COL", error);
	if (palette == NULL)
		return NULL;
	return image_from_indexed(indexed, palette, source->alpha_index);
}

/* a mod image: the overlay owned by the mod must provide the path */
static GrlImage *
decode_mod(
	LfUiSkinClassic          *self,
	const LfUiTextureSource  *source,
	GError                  **error
){
	g_autofree gchar *path = NULL;
	const gchar *owner;
	GrlImage *image;

	owner = NULL;
	path = lf_vfs_find_override(lf_assets_get_vfs(self->assets), source->file, &owner);
	if (path == NULL || g_strcmp0(owner, source->mod_id) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "mod '%s' provides no image '%s'", source->mod_id, source->file);
		return NULL;
	}
	image = grl_image_new_from_file(path);
	if (image == NULL || !grl_image_is_valid(image)) {
		g_clear_object(&image);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "cannot decode the image '%s'", path);
		return NULL;
	}
	return image;
}

/* a PNG on disk (U8.6: screenshots, save thumbnails) */
static GrlImage *
decode_file(
	const LfUiTextureSource  *source,
	GError                  **error
){
	GrlImage *image;

	if (!g_file_test(source->file, G_FILE_TEST_IS_REGULAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no image '%s'", source->file);
		return NULL;
	}
	image = grl_image_new_from_file(source->file);
	if (image == NULL || !grl_image_is_valid(image)) {
		g_clear_object(&image);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "cannot decode the image '%s'", source->file);
		return NULL;
	}
	return image;
}

/* the parsed source of a spec, cached */
static const LfUiTextureSource *
get_source(
	LfUiSkinClassic  *self,
	const gchar      *spec,
	GError          **error
){
	LfUiTextureSource *source;

	source = (LfUiTextureSource *)g_hash_table_lookup(self->sources, spec);
	if (source != NULL)
		return source;
	source = lf_ui_texture_source_parse(spec, error);
	if (source == NULL)
		return NULL;
	g_hash_table_insert(self->sources, g_strdup(spec), source);
	return source;
}

/* the whole decoded image of a parsed source, cached by its key */
static GrlImage *
get_image(
	LfUiSkinClassic          *self,
	const LfUiTextureSource  *source,
	GError                  **error
){
	g_autofree gchar *key = NULL;
	g_autoptr(GError) local = NULL;
	GrlImage *replacement;
	GrlImage *image;

	replacement = NULL;
	key = lf_ui_texture_source_get_key(source);
	/* G7: the replacement packs changed (lf_assets_reload_textures()): every
	 * image and texture is decoded again, the next draw shows the new art */
	if (self->assets != NULL && self->generation != lf_assets_get_generation(self->assets)) {
		self->generation = lf_assets_get_generation(self->assets);
		g_hash_table_remove_all(self->images);
		g_hash_table_remove_all(self->original);
		g_hash_table_remove_all(self->textures);
		g_hash_table_remove_all(self->failed);
	}
	image = (GrlImage *)g_hash_table_lookup(self->images, key);
	if (image != NULL)
		return image;
	if (self->assets == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "the classic UI skin is not loaded (no asset store)");
		return NULL;
	}

	switch (source->kind) {
	case LF_UI_TEXTURE_SOURCE_CIF:
		image = decode_cif(self, source, &local);
		replacement = lf_assets_load_cif_replacement(self->assets, source->file, source->record,
		                                             source->frame, -1);
		break;
	case LF_UI_TEXTURE_SOURCE_TEXTURE:
		/* the asset store applies TEXTURE replacements itself */
		image = lf_assets_load_texture_image(self->assets, source->archive, source->record,
		                                     source->frame, TRUE, &local);
		/* gaps G8: a dyed item's own picture (Textures/nnn_r-f_Dye.png) */
		if (source->dye >= 0) {
			g_autofree gchar *dyed = NULL;
			g_autoptr(GError) dye_error = NULL;
			const gchar *owner = NULL;

			dyed = lf_dfu_find_texture_dyed(lf_assets_get_vfs(self->assets), source->archive,
			                                source->record, source->frame, source->dye, &owner);
			if (dyed != NULL) {
				replacement = lf_assets_load_replacement_png(dyed, owner, &dye_error);
				if (replacement == NULL)
					g_warning("replacements: %s", dye_error->message);
			}
		}
		break;
	case LF_UI_TEXTURE_SOURCE_MOD:
		image = decode_mod(self, source, &local);
		break;
	case LF_UI_TEXTURE_SOURCE_FILE:
		image = decode_file(source, error);
		break;
	case LF_UI_TEXTURE_SOURCE_CLASSIC:
	default:
		image = decode_classic(self, source, &local);
		replacement = lf_assets_load_img_replacement(self->assets, source->file);
		break;
	}

	/* a pack's art replaces the pixels; the layout keeps the original's
	 * size (or the replacement's own when ARENA2 lacks the file) */
	if (replacement != NULL) {
		gint xml_width;
		gint xml_height;

		if (image != NULL) {
			g_hash_table_insert(self->original, g_strdup(key),
			                    GUINT_TO_POINTER((guint)grl_image_get_width(image) << 16 |
			                                     (guint)grl_image_get_height(image)));
			g_object_unref(image);
		}
		/* gaps G8: Textures/Img/NAME.IMG.xml lays the image out at its
		 * <width> x <height> (TextureReplacement.GetSize()) */
		if (source->kind == LF_UI_TEXTURE_SOURCE_CLASSIC &&
		    lf_dfu_get_image_size(lf_assets_get_vfs(self->assets), source->file, &xml_width,
		                          &xml_height))
			g_hash_table_insert(self->original, g_strdup(key),
			                    GUINT_TO_POINTER((guint)MIN(xml_width, 0xffff) << 16 |
			                                     (guint)MIN(xml_height, 0xffff)));
		image = replacement;
		g_clear_error(&local);
	}
	if (image == NULL) {
		g_propagate_error(error, g_steal_pointer(&local));
		return NULL;
	}
	g_hash_table_insert(self->images, g_steal_pointer(&key), image);
	return image;
}

/* the size the layout uses: the original's for a replaced image */
static void
layout_size(
	LfUiSkinClassic         *self,
	const LfUiTextureSource *source,
	GrlImage                *image,
	gint                    *width,
	gint                    *height
){
	g_autofree gchar *key = NULL;
	gpointer packed;

	key = lf_ui_texture_source_get_key(source);
	packed = NULL;
	if (g_hash_table_lookup_extended(self->original, key, NULL, &packed)) {
		*width = (gint)(GPOINTER_TO_UINT(packed) >> 16);
		*height = (gint)(GPOINTER_TO_UINT(packed) & 0xffffu);
		return;
	}
	*width = grl_image_get_width(image);
	*height = grl_image_get_height(image);
}

/*
 * source_rect:
 * The source rectangle in the image's layout (original) pixels; FALSE
 * when it does not fit.  With @pixels the rectangle is scaled into the
 * pixels of @image, which differ for a replacement of another size.
 */
static gboolean
source_rect(
	LfUiSkinClassic         *self,
	const LfUiTextureSource *source,
	GrlImage                *image,
	gboolean                 pixels,
	GrlRectangle            *out
){
	gint width;
	gint height;
	gfloat sx;
	gfloat sy;

	layout_size(self, source, image, &width, &height);
	if (!source->has_rect) {
		out->x = 0.0f;
		out->y = 0.0f;
		out->width = (gfloat)width;
		out->height = (gfloat)height;
	} else {
		if (source->x + source->width > width || source->y + source->height > height)
			return FALSE;
		out->x = (gfloat)source->x;
		out->y = (gfloat)source->y;
		out->width = (gfloat)source->width;
		out->height = (gfloat)source->height;
	}
	if (pixels && width > 0 && height > 0) {
		sx = (gfloat)grl_image_get_width(image) / (gfloat)width;
		sy = (gfloat)grl_image_get_height(image) / (gfloat)height;
		out->x *= sx;
		out->y *= sy;
		out->width *= sx;
		out->height *= sy;
	}
	return TRUE;
}

/* reports a broken source once (draw calls cannot return errors) */
static void
report_once(
	LfUiSkinClassic *self,
	const gchar     *spec,
	const GError    *error
){
	if (g_hash_table_contains(self->failed, spec))
		return;
	g_hash_table_add(self->failed, g_strdup(spec));
	g_message("classic UI skin: cannot draw '%s': %s", spec,
	          error != NULL ? error->message : "unknown error");
}

/* --- private helpers for the modern skin (lf-ui-private.h) --- */

/* a pass at any positive scale; the classic begin() picks whole ones */
void
lf_ui_skin_classic_begin_pass(
	LfUiSkinClassic *self,
	gfloat           scale
){
	g_return_if_fail(LF_IS_UI_SKIN_CLASSIC(self));

	self->scale = scale > 0.0f ? scale : 1.0f;
}

gfloat
lf_ui_skin_classic_get_pass_scale(LfUiSkinClassic *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), 1.0f);

	return self->scale;
}

/* switching drops the uploaded textures so they upload with the new
 * filter; decoded images stay */
void
lf_ui_skin_classic_set_smooth(
	LfUiSkinClassic *self,
	gboolean         smooth
){
	g_return_if_fail(LF_IS_UI_SKIN_CLASSIC(self));

	smooth = smooth != FALSE;
	if (self->smooth == smooth)
		return;
	self->smooth = smooth;
	g_hash_table_remove_all(self->textures);
}

gboolean
lf_ui_skin_classic_get_smooth(LfUiSkinClassic *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), FALSE);

	return self->smooth;
}

/* --- public helpers --- */

LfUiSkinClassic *
lf_ui_skin_classic_new(void)
{
	return (LfUiSkinClassic *)g_object_new(LF_TYPE_UI_SKIN_CLASSIC, NULL);
}

void
lf_ui_skin_classic_set_scale(
	LfUiSkinClassic *self,
	gint             scale
){
	g_return_if_fail(LF_IS_UI_SKIN_CLASSIC(self));

	self->scale_setting = CLAMP(scale, 0, LF_UI_SKIN_CLASSIC_MAX_SCALE);
}

gint
lf_ui_skin_classic_get_scale(LfUiSkinClassic *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), 0);

	return self->scale_setting;
}

gint
lf_ui_skin_classic_compute_scale(
	gint scale,
	gint screen_width,
	gint screen_height
){
	gint fit;

	fit = MIN(screen_width / LF_UI_SKIN_CLASSIC_WIDTH, screen_height / LF_UI_SKIN_CLASSIC_HEIGHT);
	/* an explicit scale is an upper bound: 320x200 must still fit the
	 * window, or the windows and HUD are cut off (an unknown window size,
	 * 0, keeps it) */
	if (scale > 0) {
		if (screen_width > 0 && screen_height > 0)
			scale = MIN(scale, MAX(fit, 1));
		return MIN(scale, LF_UI_SKIN_CLASSIC_MAX_SCALE);
	}
	return CLAMP(fit, 1, LF_UI_SKIN_CLASSIC_MAX_SCALE);
}

void
lf_ui_skin_classic_add_font(
	LfUiSkinClassic *self,
	const gchar     *font_id,
	LfFntFile       *font
){
	LfUiClassicFont *entry;

	g_return_if_fail(LF_IS_UI_SKIN_CLASSIC(self));
	g_return_if_fail(font_id != NULL);
	g_return_if_fail(LF_IS_FNT_FILE(font));

	entry = g_new0(LfUiClassicFont, 1);
	entry->fnt = (LfFntFile *)g_object_ref(font);
	{
		g_autofree gchar *id = normalize_font_id(font_id);
		guint n;

		/* FONT000N.FNT: the pack face FONT000N-SDF goes with it */
		entry->index = 3;
		if (sscanf(id, "FONT%u.FNT", &n) == 1 && n < LF_L10N_FONT_COUNT)
			entry->index = n;
	}
	g_hash_table_insert(self->fonts, normalize_font_id(font_id), entry);
}

LfFntFile *
lf_ui_skin_classic_get_font(
	LfUiSkinClassic *self,
	const gchar     *font_id
){
	LfUiClassicFont *font;
	g_autofree gchar *id = NULL;

	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), NULL);

	id = normalize_font_id(font_id != NULL ? font_id : LF_UI_SKIN_CLASSIC_DEFAULT_FONT);
	font = (LfUiClassicFont *)g_hash_table_lookup(self->fonts, id);
	return font != NULL ? font->fnt : NULL;
}

guint
lf_ui_skin_classic_get_font_count(LfUiSkinClassic *self)
{
	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), 0);

	return g_hash_table_size(self->fonts);
}

gint
lf_ui_skin_classic_get_char_advance(
	LfUiSkinClassic *self,
	const gchar     *font_id,
	gunichar         character
){
	LfUiClassicFont *font;

	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), -1);

	font = find_font(self, font_id);
	if (font == NULL)
		return -1;
	{
		LfUiClassicGlyph glyph;
		gchar buf[8];
		gint n;

		n = g_unichar_to_utf8(character, buf);
		buf[n] = '\0';
		ensure_fallback(font, buf);
		classify(font, character, &glyph);
		return classic_advance(font, &glyph);
	}
}

GrlImage *
lf_ui_skin_classic_load_image(
	LfUiSkinClassic  *self,
	const gchar      *source,
	GError          **error
){
	const LfUiTextureSource *parsed;

	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), NULL);
	g_return_val_if_fail(source != NULL, NULL);

	parsed = get_source(self, source, error);
	if (parsed == NULL)
		return NULL;
	return get_image(self, parsed, error);
}

gboolean
lf_ui_skin_classic_get_image_size(
	LfUiSkinClassic  *self,
	const gchar      *source,
	guint            *width,
	guint            *height,
	GError          **error
){
	const LfUiTextureSource *parsed;
	GrlImage *image;
	GrlRectangle rect;

	g_return_val_if_fail(LF_IS_UI_SKIN_CLASSIC(self), FALSE);
	g_return_val_if_fail(source != NULL, FALSE);

	parsed = get_source(self, source, error);
	if (parsed == NULL)
		return FALSE;
	image = get_image(self, parsed, error);
	if (image == NULL)
		return FALSE;
	if (!source_rect(self, parsed, image, FALSE, &rect)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture source '%s': the rectangle lies outside the %dx%d image",
		            source, grl_image_get_width(image), grl_image_get_height(image));
		return FALSE;
	}
	if (width != NULL)
		*width = (guint)rect.width;
	if (height != NULL)
		*height = (guint)rect.height;
	return TRUE;
}

/* --- LfUiSkin --- */

static LfUiSkinKind
classic_get_kind(LfUiSkin *skin)
{
	(void)skin;
	return LF_UI_SKIN_KIND_CLASSIC;
}

/*
 * load_replacement_font:
 * A pack's or mod's `Fonts/FONTnnnn.FNT`; one that does not parse is a
 * warning and the ARENA2 font is used.
 */
static LfFntFile *
load_replacement_font(
	LfVfs       *vfs,
	const gchar *name
){
	g_autofree gchar *path = NULL;
	g_autoptr(GMappedFile) mapped = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *owner;
	LfFntFile *fnt;

	owner = NULL;
	path = lf_dfu_find_font(vfs, name, &owner);
	if (path == NULL)
		return NULL;
	mapped = g_mapped_file_new(path, FALSE, &error);
	if (mapped != NULL) {
		bytes = g_mapped_file_get_bytes(mapped);
		fnt = lf_fnt_file_new_from_bytes(bytes, &error);
		if (fnt != NULL) {
			g_debug("classic UI skin: %s from %s", name, path);
			return fnt;
		}
	}
	g_warning("replacements: %s (from %s) is not a usable font: %s; using the original",
	          path, owner != NULL ? owner : "?", error != NULL ? error->message : "unreadable");
	return NULL;
}

/*
 * load_outline_font:
 * gaps G8: Daggerfall Unity's `Fonts/FONTnnnn-SDF.ttf` (or `.otf`), the
 * smooth variant of a classic font, rasterised into the FNT layout at
 * @original's line height and space width (lf_fnt_bytes_from_ttf());
 * NULL when there is none or it does not load (a warning).
 */
static LfFntFile *
load_outline_font(
	LfVfs       *vfs,
	const gchar *name,
	LfFntFile   *original
){
	static const gchar *const extensions[] = { "ttf", "otf" };
	g_autofree gchar *stem = NULL;
	guint k;

	if (original == NULL)
		return NULL;
	/* "FONT0003.FNT" -> "FONT0003-SDF.ttf" */
	stem = g_strndup(name, strlen(name) > 4 ? strlen(name) - 4 : strlen(name));
	for (k = 0; k < G_N_ELEMENTS(extensions); k++) {
		g_autofree gchar *file = g_strdup_printf("%s-SDF.%s", stem, extensions[k]);
		g_autofree gchar *path = NULL;
		g_autofree gchar *contents = NULL;
		g_autoptr(GBytes) ttf = NULL;
		g_autoptr(GBytes) fnt_bytes = NULL;
		g_autoptr(GError) error = NULL;
		const gchar *owner = NULL;
		gsize size;
		LfFntFile *fnt;

		path = lf_dfu_find_font(vfs, file, &owner);
		if (path == NULL)
			continue;
		fnt = NULL;
		if (g_file_get_contents(path, &contents, &size, &error)) {
			ttf = g_bytes_new_take(g_steal_pointer(&contents), size);
			fnt_bytes = lf_fnt_bytes_from_ttf(ttf, (guint)lf_fnt_file_get_fixed_height(original),
			                                  (guint)lf_fnt_file_get_fixed_width(original), &error);
			if (fnt_bytes != NULL)
				fnt = lf_fnt_file_new_from_bytes(fnt_bytes, &error);
		}
		if (fnt != NULL) {
			g_debug("classic UI skin: %s from the outline font %s", name, path);
			return fnt;
		}
		g_warning("replacements: %s (from %s) is not a usable font: %s; using the original",
		          path, owner != NULL ? owner : "?", error != NULL ? error->message : "unreadable");
	}
	return NULL;
}

/*
 * classic_load:
 * Keeps the asset store and loads FONT0000.FNT .. FONT0004.FNT (a
 * pack's or mod's Fonts/ replacement first, else ARENA2); missing fonts are skipped except the default one, corrupt
 * fonts are errors.  Previously decoded art is dropped (the store may
 * differ).
 */
static gboolean
classic_load(
	LfUiSkin  *skin,
	LfAssets  *assets,
	GError   **error
){
	LfUiSkinClassic *self;
	guint i;

	self = LF_UI_SKIN_CLASSIC(skin);
	g_set_object(&self->assets, assets);
	g_hash_table_remove_all(self->images);
	g_hash_table_remove_all(self->original);
	g_hash_table_remove_all(self->textures);
	g_hash_table_remove_all(self->failed);
	g_hash_table_remove_all(self->palettes);

	for (i = 0; i < 5; i++) {
		g_autofree gchar *name = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(LfFntFile) fnt = NULL;
		g_autoptr(GError) local = NULL;

		name = g_strdup_printf("FONT%04u.FNT", i);
		fnt = load_replacement_font(lf_assets_get_vfs(assets), name);
		if (fnt != NULL) {
			lf_ui_skin_classic_add_font(self, name, fnt);
			continue;
		}
		bytes = lf_vfs_map_arena2(lf_assets_get_vfs(assets), name, &local);
		if (bytes == NULL) {
			if (g_strcmp0(name, LF_UI_SKIN_CLASSIC_DEFAULT_FONT) == 0) {
				g_propagate_prefixed_error(error, g_steal_pointer(&local),
				                           "classic UI skin: ");
				return FALSE;
			}
			continue;
		}
		fnt = lf_fnt_file_new_from_bytes(bytes, &local);
		if (fnt == NULL) {
			g_propagate_prefixed_error(error, g_steal_pointer(&local),
			                           "classic UI skin: %s: ", name);
			return FALSE;
		}
		/* gaps G8: a pack's outline font at the original's size */
		{
			LfFntFile *outline = load_outline_font(lf_assets_get_vfs(assets), name, fnt);

			if (outline != NULL) {
				lf_ui_skin_classic_add_font(self, name, outline);
				g_object_unref(outline);
				continue;
			}
		}
		lf_ui_skin_classic_add_font(self, name, fnt);
	}
	return TRUE;
}

/* drops GPU textures and font atlases; decoded images stay */
static void
classic_release_gpu(LfUiSkin *skin)
{
	LfUiSkinClassic *self;
	GHashTableIter iter;
	gpointer value;

	self = LF_UI_SKIN_CLASSIC(skin);
	g_hash_table_remove_all(self->textures);
	g_hash_table_iter_init(&iter, self->fonts);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfUiClassicFont *font = (LfUiClassicFont *)value;

		g_clear_object(&font->atlas);
		if (font->fallback != NULL)
			lrg_font_atlas_release_texture(font->fallback);
	}
}

static void
classic_get_canvas(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height,
	gfloat   *out_width,
	gfloat   *out_height,
	gfloat   *out_scale
){
	LfUiSkinClassic *self;
	gint scale;

	self = LF_UI_SKIN_CLASSIC(skin);
	if (screen_width <= 0 || screen_height <= 0) {
		*out_width = (gfloat)LF_UI_SKIN_CLASSIC_WIDTH;
		*out_height = (gfloat)LF_UI_SKIN_CLASSIC_HEIGHT;
		*out_scale = 1.0f;
		return;
	}
	scale = lf_ui_skin_classic_compute_scale(self->scale_setting, screen_width, screen_height);
	*out_width = (gfloat)screen_width / (gfloat)scale;
	*out_height = (gfloat)screen_height / (gfloat)scale;
	*out_scale = (gfloat)scale;
}

static void
classic_begin(
	LfUiSkin *skin,
	gint      screen_width,
	gint      screen_height
){
	LfUiSkinClassic *self;

	self = LF_UI_SKIN_CLASSIC(skin);
	self->scale = (gfloat)lf_ui_skin_classic_compute_scale(self->scale_setting,
	                                                       screen_width, screen_height);
}

static void
classic_end(LfUiSkin *skin)
{
	(void)skin;
}

/* RGBA 0..1 to a graylib colour */
static GrlColor
to_color(const gfloat *rgba)
{
	GrlColor color;

	color.r = (guint8)(CLAMP(rgba[0], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.g = (guint8)(CLAMP(rgba[1], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.b = (guint8)(CLAMP(rgba[2], 0.0f, 1.0f) * 255.0f + 0.5f);
	color.a = (guint8)(CLAMP(rgba[3], 0.0f, 1.0f) * 255.0f + 0.5f);
	return color;
}

/* a virtual rectangle in screen pixels */
static GrlRectangle
to_screen(
	LfUiSkinClassic *self,
	gfloat           x,
	gfloat           y,
	gfloat           width,
	gfloat           height
){
	GrlRectangle rect;
	gfloat s;

	s = self->scale > 0.0f ? self->scale : 1.0f;
	rect.x = x * s;
	rect.y = y * s;
	rect.width = width * s;
	rect.height = height * s;
	return rect;
}

/* uploads (once) the texture of a parsed source; needs a context */
static GrlTexture *
get_texture(
	LfUiSkinClassic          *self,
	const LfUiTextureSource  *source,
	GrlImage                 *image
){
	g_autofree gchar *key = NULL;
	GrlTexture *texture;

	key = lf_ui_texture_source_get_key(source);
	texture = (GrlTexture *)g_hash_table_lookup(self->textures, key);
	if (texture != NULL)
		return texture;
	/* gaps (G10): under a11y.colour-blind-textures the uploaded copy is recoloured, the decoded image stays */
	{
		LrgColorblindFilter *filter;
		g_autoptr(GrlImage) filtered = NULL;
		guint serial;

		filter = lf_ui_skin_get_texture_filter(&serial);
		if (filter != NULL && (filtered = grl_image_copy(image)) != NULL) {
			lf_a11y_filter_image(filter, filtered);
			texture = grl_texture_new_from_image(filtered);
		} else {
			texture = grl_texture_new_from_image(image);
		}
	}
	if (texture == NULL)
		return NULL;
	grl_texture_set_filter(texture, self->smooth ? GRL_TEXTURE_FILTER_BILINEAR
	                                             : GRL_TEXTURE_FILTER_POINT);
	g_hash_table_insert(self->textures, g_steal_pointer(&key), texture);
	return texture;
}

static void
classic_draw_texture(
	LfUiSkin       *skin,
	const gchar    *spec,
	const LfUiRect *rect,
	const gfloat   *tint
){
	static const gfloat white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
	LfUiSkinClassic *self;
	const LfUiTextureSource *source;
	g_autoptr(GError) error = NULL;
	GrlImage *image;
	GrlTexture *texture;
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	GrlColor color;

	self = LF_UI_SKIN_CLASSIC(skin);
	if (g_hash_table_contains(self->failed, spec))
		return;
	source = get_source(self, spec, &error);
	image = source != NULL ? get_image(self, source, &error) : NULL;
	if (image == NULL) {
		report_once(self, spec, error);
		return;
	}
	if (!source_rect(self, source, image, TRUE, &src)) {
		g_set_error(&error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "the rectangle lies outside the image");
		report_once(self, spec, error);
		return;
	}
	/* gaps (G10): the filter changed: upload again */
	{
		guint serial;

		(void)lf_ui_skin_get_texture_filter(&serial);
		if (serial != self->texture_serial) {
			g_hash_table_remove_all(self->textures);
			self->texture_serial = serial;
		}
	}
	texture = get_texture(self, source, image);
	if (texture == NULL)
		return;

	dst = to_screen(self, rect->x, rect->y, rect->width, rect->height);
	origin.x = 0.0f;
	origin.y = 0.0f;
	color = to_color(tint != NULL ? tint : white);
	grl_draw_texture_pro(texture, &src, &dst, &origin, 0.0f, &color);
}

/* the font's glyph atlas: white glyph pixels on transparency */
static GrlTexture *
get_atlas(LfUiClassicFont *font)
{
	g_autofree guint8 *pixels = NULL;
	g_autoptr(GrlImage) image = NULL;
	guint width;
	guint height;
	guint glyph;
	guint row;
	guint column;

	if (font->atlas != NULL)
		return font->atlas;

	width = LF_UI_CLASSIC_ATLAS_COLUMNS * LF_FNT_GLYPH_DIMENSION;
	height = LF_UI_CLASSIC_ATLAS_ROWS * LF_FNT_GLYPH_DIMENSION;
	pixels = (guint8 *)g_malloc0((gsize)width * height * 4);
	for (glyph = 0; glyph < LF_FNT_GLYPH_COUNT; glyph++) {
		guint cell_x;
		guint cell_y;

		cell_x = (glyph % LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION;
		cell_y = (glyph / LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION;
		for (row = 0; row < LF_FNT_GLYPH_DIMENSION; row++) {
			guint16 mask;

			mask = lf_fnt_file_get_glyph_row(font->fnt, glyph, row);
			for (column = 0; column < LF_FNT_GLYPH_DIMENSION; column++) {
				guint8 *px;

				if ((mask & (guint16)(0x8000u >> column)) == 0)
					continue;
				px = pixels + (((gsize)(cell_y + row) * width) + cell_x + column) * 4;
				px[0] = 255;
				px[1] = 255;
				px[2] = 255;
				px[3] = 255;
			}
		}
	}

	image = grl_image_new_from_pixels((gint)width, (gint)height,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	if (image == NULL)
		return NULL;
	font->atlas = grl_texture_new_from_image(image);
	if (font->atlas != NULL)
		grl_texture_set_filter(font->atlas, GRL_TEXTURE_FILTER_POINT);
	return font->atlas;
}

/* the first and last rows of a FNT glyph that hold pixels */
static void
glyph_rows(
	LfUiClassicFont *font,
	gint             glyph,
	guint           *top,
	guint           *bottom
){
	guint height;
	guint row;

	height = lf_fnt_file_get_fixed_height(font->fnt);
	*top = 0;
	*bottom = height > 0 ? height - 1 : 0;
	for (row = 0; row < height; row++)
		if (lf_fnt_file_get_glyph_row(font->fnt, (guint)glyph, row) != 0)
			break;
	if (row < height)
		*top = row;
	for (row = height; row > *top; row--)
		if (lf_fnt_file_get_glyph_row(font->fnt, (guint)glyph, row - 1) != 0)
			break;
	*bottom = row > 0 ? row - 1 : 0;
}

/*
 * an accented Latin letter: the FNT's base letter (an i or j without
 * its dot under a mark above), then each mark's pixels centred over its
 * top row or under its bottom row, in the same colour (so the shadow
 * pass draws their shadow too)
 */
static void
draw_composed(
	LfUiSkinClassic        *self,
	LfUiClassicFont        *font,
	GrlTexture             *atlas,
	const LfUiClassicGlyph *glyph,
	gfloat                  glyph_width,
	gfloat                  x,
	gfloat                  y,
	const GrlColor         *color,
	gfloat                  scale
){
	GrlRectangle src;
	GrlRectangle dst;
	GrlVector2 origin;
	gfloat fixed_height;
	guint top;
	guint bottom;
	guint skip;
	gint above;
	gint below;
	guint m;

	origin.x = 0.0f;
	origin.y = 0.0f;
	fixed_height = (gfloat)lf_fnt_file_get_fixed_height(font->fnt);
	glyph_rows(font, glyph->fnt, &top, &bottom);

	/* i and j lose their dot under a mark above */
	skip = 0;
	if ((glyph->fnt == 'i' - LF_UI_CLASSIC_ASCII_START ||
	     glyph->fnt == 'j' - LF_UI_CLASSIC_ASCII_START) &&
	    !classic_marks[glyph->marks[0]].below) {
		guint row;

		/* past the dot and the gap under it */
		for (row = top; row <= bottom &&
		     lf_fnt_file_get_glyph_row(font->fnt, (guint)glyph->fnt, row) != 0; row++)
			;
		for (; row <= bottom &&
		     lf_fnt_file_get_glyph_row(font->fnt, (guint)glyph->fnt, row) == 0; row++)
			;
		if (row <= bottom) {
			skip = row;
			top = row;
		}
	}

	src.x = (gfloat)(((guint)glyph->fnt % LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION);
	src.y = (gfloat)(((guint)glyph->fnt / LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION +
	                 skip);
	src.width = glyph_width;
	src.height = fixed_height - (gfloat)skip;
	dst = to_screen(self, x, y + (gfloat)skip * scale, glyph_width * scale,
	                src.height * scale);
	grl_draw_texture_pro(atlas, &src, &dst, &origin, 0.0f, color);

	/* the marks, stacked outwards from the letter */
	above = (gint)top;
	below = (gint)bottom + 1;
	for (m = 0; m < LF_UI_CLASSIC_MAX_MARKS && glyph->marks[m] >= 0; m++) {
		const gchar * const *rows;
		gint height;
		gint width;
		gint left;
		gint first;
		gint r;

		rows = classic_marks[glyph->marks[m]].rows;
		height = rows[1] != NULL ? 2 : 1;
		width = (gint)strlen(rows[0]);
		left = ((gint)glyph_width - width) / 2;
		if (classic_marks[glyph->marks[m]].below) {
			first = below;
			below += height;
		} else {
			above -= height;
			first = above;
		}
		for (r = 0; r < height; r++) {
			gint col;

			for (col = 0; col < width; col++) {
				GrlRectangle pixel;

				if (rows[r][col] != '#')
					continue;
				pixel = to_screen(self, x + (gfloat)(left + col) * scale,
				                  y + (gfloat)(first + r) * scale, scale, scale);
				grl_draw_rectangle_rec(&pixel, color);
			}
		}
	}
}

/* draws one line at a pen position (virtual units), glyphs @scale times their size */
static void
draw_line(
	LfUiSkinClassic *self,
	LfUiClassicFont *font,
	GrlTexture      *atlas,
	const gchar     *line,
	const gchar     *end,
	gfloat           x,
	gfloat           y,
	const GrlColor  *color,
	gfloat           scale
){
	const gchar *p;
	gfloat fixed_height;
	GrlVector2 origin;

	fixed_height = (gfloat)lf_fnt_file_get_fixed_height(font->fnt);
	origin.x = 0.0f;
	origin.y = 0.0f;
	p = line;
	while (p < end && *p != '\0') {
		LfUiClassicGlyph classified;
		gint glyph;
		gint advance;

		classify(font, next_char(&p), &classified);
		glyph = classified.fnt;
		advance = classic_advance(font, &classified);
		if (glyph == -2) {
			GrlTexture *fallback;

			/* the face's baseline on the FNT line's baseline */
			fallback = lrg_font_atlas_get_texture(font->fallback);
			if (fallback != NULL) {
				GrlRectangle dst;
				gfloat top;

				top = y + (fixed_height * LF_UI_CLASSIC_BASELINE -
				           lrg_font_atlas_get_ascent(font->fallback)) * scale;
				dst = to_screen(self, x, top, classified.cell.width * scale,
				                classified.cell.height * scale);
				grl_draw_texture_pro(fallback, &classified.cell, &dst, &origin, 0.0f, color);
			}
		} else if (glyph >= 0 && advance > LF_UI_SKIN_CLASSIC_GLYPH_SPACING) {
			GrlRectangle src;
			GrlRectangle dst;
			gfloat glyph_width;

			glyph_width = (gfloat)(advance - LF_UI_SKIN_CLASSIC_GLYPH_SPACING);
			src.x = (gfloat)(((guint)glyph % LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION);
			src.y = (gfloat)(((guint)glyph / LF_UI_CLASSIC_ATLAS_COLUMNS) * LF_FNT_GLYPH_DIMENSION);
			src.width = glyph_width;
			src.height = fixed_height;
			/* M8: the text scale sizes the glyph, not its source */
			dst = to_screen(self, x, y, glyph_width * scale, fixed_height * scale);
			if (classified.marks[0] >= 0)
				draw_composed(self, font, atlas, &classified, glyph_width, x, y, color, scale);
			else
				grl_draw_texture_pro(atlas, &src, &dst, &origin, 0.0f, color);
		}
		x += (gfloat)advance * scale;
	}
}

/*
 * classic_draw_text:
 * Lines split at '\n' and stack with LF_UI_SKIN_CLASSIC_LINE_SPACING;
 * each is justified inside @rect.  The shadow is drawn first, one
 * pixel down and right, with the text colour's alpha.
 */
static void
classic_draw_text(
	LfUiSkin       *skin,
	const gchar    *font_id,
	const gchar    *text,
	const LfUiRect *rect,
	LfUiJustify     justify,
	const gfloat   *color
){
	LfUiSkinClassic *self;
	LfUiClassicFont *font;
	GrlTexture *atlas;
	GrlColor fg;
	GrlColor shadow;
	gfloat shadow_rgba[4];
	const gchar *line;
	gfloat scale;
	gfloat y;

	self = LF_UI_SKIN_CLASSIC(skin);
	font = find_font(self, font_id);
	if (font == NULL)
		return;
	atlas = get_atlas(font);
	if (atlas == NULL)
		return;
	ensure_fallback(font, text);
	/* M8 (U8.4): a separate text size (lf_ui_skin_set_text_scale()) */
	scale = lf_ui_skin_get_text_scale(skin);

	fg = to_color(color != NULL ? color : classic_text_color);
	memcpy(shadow_rgba, classic_shadow_color, sizeof(shadow_rgba));
	shadow_rgba[3] = color != NULL ? color[3] : 1.0f;
	shadow = to_color(shadow_rgba);

	y = rect->y;
	line = text;
	while (line != NULL) {
		const gchar *end;
		gfloat width;
		gfloat x;

		end = strchr(line, '\n');
		if (end == NULL)
			end = line + strlen(line);
		width = (gfloat)line_width(font, line, end) * scale;
		x = rect->x;
		if (justify == LF_UI_JUSTIFY_CENTER)
			x = rect->x + (rect->width - width) * 0.5f;
		else if (justify == LF_UI_JUSTIFY_RIGHT)
			x = rect->x + rect->width - width;
		x = (gfloat)(gint)x;

		draw_line(self, font, atlas, line, end, x + 1.0f, y + 1.0f, &shadow, scale);
		draw_line(self, font, atlas, line, end, x, y, &fg, scale);

		y += (gfloat)(lf_fnt_file_get_fixed_height(font->fnt) + LF_UI_SKIN_CLASSIC_LINE_SPACING) * scale;
		line = *end == '\n' ? end + 1 : NULL;
	}
}

/* width: the widest line; height: lines times the fixed height plus spacing */
static gboolean
classic_measure_text(
	LfUiSkin    *skin,
	const gchar *font_id,
	const gchar *text,
	gfloat      *out_width,
	gfloat      *out_height
){
	LfUiSkinClassic *self;
	LfUiClassicFont *font;
	const gchar *line;
	gint widest;
	guint lines;

	self = LF_UI_SKIN_CLASSIC(skin);
	font = find_font(self, font_id);
	if (font == NULL)
		return FALSE;
	ensure_fallback(font, text);

	widest = 0;
	lines = 0;
	line = text;
	while (line != NULL) {
		const gchar *end;

		end = strchr(line, '\n');
		if (end == NULL)
			end = line + strlen(line);
		widest = MAX(widest, line_width(font, line, end));
		lines++;
		line = *end == '\n' ? end + 1 : NULL;
	}
	*out_width = (gfloat)widest;
	*out_height = (gfloat)(lines * lf_fnt_file_get_fixed_height(font->fnt) +
	                       (lines - 1) * LF_UI_SKIN_CLASSIC_LINE_SPACING);
	return TRUE;
}

static void
classic_draw_fill(
	LfUiSkin       *skin,
	const LfUiRect *rect,
	const gfloat   *color
){
	LfUiSkinClassic *self;
	GrlRectangle dst;
	GrlColor fill;

	self = LF_UI_SKIN_CLASSIC(skin);
	dst = to_screen(self, rect->x, rect->y, rect->width, rect->height);
	fill = to_color(color);
	grl_draw_rectangle_rec(&dst, &fill);
}

static void
lf_ui_skin_classic_iface_init(LfUiSkinInterface *iface)
{
	iface->get_kind = classic_get_kind;
	iface->load = classic_load;
	iface->release_gpu = classic_release_gpu;
	iface->get_canvas = classic_get_canvas;
	iface->begin = classic_begin;
	iface->end = classic_end;
	iface->draw_texture = classic_draw_texture;
	iface->draw_text = classic_draw_text;
	iface->measure_text = classic_measure_text;
	iface->draw_fill = classic_draw_fill;
}

/* --- GObject --- */

static void
lf_ui_skin_classic_dispose(GObject *object)
{
	LfUiSkinClassic *self;

	self = LF_UI_SKIN_CLASSIC(object);
	g_hash_table_remove_all(self->textures);
	g_hash_table_remove_all(self->images);
	g_hash_table_remove_all(self->original);
	g_hash_table_remove_all(self->fonts);
	g_hash_table_remove_all(self->palettes);
	g_clear_object(&self->assets);

	G_OBJECT_CLASS(lf_ui_skin_classic_parent_class)->dispose(object);
}

static void
lf_ui_skin_classic_finalize(GObject *object)
{
	LfUiSkinClassic *self;

	self = LF_UI_SKIN_CLASSIC(object);
	g_hash_table_unref(self->fonts);
	g_hash_table_unref(self->sources);
	g_hash_table_unref(self->images);
	g_hash_table_unref(self->original);
	g_hash_table_unref(self->textures);
	g_hash_table_unref(self->failed);
	g_hash_table_unref(self->palettes);

	G_OBJECT_CLASS(lf_ui_skin_classic_parent_class)->finalize(object);
}

static void
lf_ui_skin_classic_class_init(LfUiSkinClassicClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_skin_classic_dispose;
	object_class->finalize = lf_ui_skin_classic_finalize;
}

static void
lf_ui_skin_classic_init(LfUiSkinClassic *self)
{
	self->scale = 1.0f;
	self->fonts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, classic_font_free);
	self->sources = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)lf_ui_texture_source_free);
	self->images = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->original = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->textures = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->failed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->palettes = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                       (GDestroyNotify)lf_palette_unref);
}
