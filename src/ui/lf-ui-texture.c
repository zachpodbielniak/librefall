/*
 * lf-ui-texture.c - an image region of the UI frame model
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfUiTexture draws one image source (or a solid colour) through the
 * skin; LfUiTextureSource parses the source strings every skin
 * resolves.  See docs/ui/frames.org ("Texture sources").
 */

#include "librefall.h"
#include "ui/lf-ui-private.h"

#include <string.h>
#include <glib/gstdio.h>

/* the largest TEXTURE.nnn archive number */
#define LF_UI_TEXTURE_ARCHIVE_MAX (511)

G_DEFINE_ENUM_TYPE(LfUiTextureSourceKind, lf_ui_texture_source_kind,
	G_DEFINE_ENUM_VALUE(LF_UI_TEXTURE_SOURCE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_UI_TEXTURE_SOURCE_CIF, "cif"),
	G_DEFINE_ENUM_VALUE(LF_UI_TEXTURE_SOURCE_TEXTURE, "texture"),
	G_DEFINE_ENUM_VALUE(LF_UI_TEXTURE_SOURCE_MOD, "mod"),
	G_DEFINE_ENUM_VALUE(LF_UI_TEXTURE_SOURCE_FILE, "file"))

G_DEFINE_BOXED_TYPE(LfUiTextureSource, lf_ui_texture_source,
	lf_ui_texture_source_copy, lf_ui_texture_source_free)

/* --- source parsing --- */

LfUiTextureSource *
lf_ui_texture_source_copy(const LfUiTextureSource *source)
{
	LfUiTextureSource *copy;

	g_return_val_if_fail(source != NULL, NULL);

	copy = g_new0(LfUiTextureSource, 1);
	*copy = *source;
	copy->file = g_strdup(source->file);
	copy->mod_id = g_strdup(source->mod_id);
	return copy;
}

void
lf_ui_texture_source_free(LfUiTextureSource *source)
{
	if (source == NULL)
		return;
	g_free(source->file);
	g_free(source->mod_id);
	g_free(source);
}

/* a decimal number in [min, max]; FALSE for anything else */
static gboolean
parse_number(
	const gchar *text,
	gint64       min,
	gint64       max,
	gint64      *out
){
	return text != NULL && *text != '\0' &&
	       g_ascii_string_to_signed(text, 10, min, max, out, NULL);
}

/* TRUE when @name ends with @suffix, ignoring case */
static gboolean
has_suffix_ci(
	const gchar *name,
	const gchar *suffix
){
	gsize n;
	gsize s;

	n = strlen(name);
	s = strlen(suffix);
	return n > s && g_ascii_strcasecmp(name + n - s, suffix) == 0;
}

/* a single file name: no separators, not empty */
static gboolean
is_plain_name(const gchar *name)
{
	return *name != '\0' && strchr(name, '/') == NULL && strchr(name, '\\') == NULL;
}

/* "x,y,w,h": x, y >= 0 and w, h > 0 */
static gboolean
parse_rect(
	const gchar       *text,
	LfUiTextureSource *source
){
	g_auto(GStrv) parts = NULL;
	gint64 v[4];
	guint i;

	parts = g_strsplit(text, ",", -1);
	if (g_strv_length(parts) != 4)
		return FALSE;
	for (i = 0; i < 4; i++) {
		if (!parse_number(parts[i], i < 2 ? 0 : 1, G_MAXINT16, &v[i]))
			return FALSE;
	}
	source->has_rect = TRUE;
	source->x = (gint)v[0];
	source->y = (gint)v[1];
	source->width = (gint)v[2];
	source->height = (gint)v[3];
	return TRUE;
}

/* "NAME.CIF/record[/frame]" */
static gboolean
parse_cif(
	const gchar       *body,
	LfUiTextureSource *source
){
	g_auto(GStrv) parts = NULL;
	guint n;
	gint64 record;
	gint64 frame;

	parts = g_strsplit(body, "/", -1);
	n = g_strv_length(parts);
	if (n < 2 || n > 3 || !is_plain_name(parts[0]))
		return FALSE;
	if (!has_suffix_ci(parts[0], ".CIF") && !has_suffix_ci(parts[0], ".RCI"))
		return FALSE;
	if (!parse_number(parts[1], 0, G_MAXUINT16, &record))
		return FALSE;
	frame = 0;
	if (n == 3 && !parse_number(parts[2], 0, G_MAXUINT16, &frame))
		return FALSE;
	source->file = g_ascii_strup(parts[0], -1);
	source->record = (guint)record;
	source->frame = (guint)frame;
	return TRUE;
}

/* "archive/record[/frame]" */
static gboolean
parse_texture(
	const gchar       *body,
	LfUiTextureSource *source
){
	g_auto(GStrv) parts = NULL;
	guint n;
	gint64 archive;
	gint64 record;
	gint64 frame;

	parts = g_strsplit(body, "/", -1);
	n = g_strv_length(parts);
	if (n < 2 || n > 3)
		return FALSE;
	if (!parse_number(parts[0], 0, LF_UI_TEXTURE_ARCHIVE_MAX, &archive) ||
	    !parse_number(parts[1], 0, G_MAXUINT16, &record))
		return FALSE;
	frame = 0;
	if (n == 3 && !parse_number(parts[2], 0, G_MAXUINT16, &frame))
		return FALSE;
	source->archive = (guint)archive;
	source->record = (guint)record;
	source->frame = (guint)frame;
	return TRUE;
}

/* "<mod-id>/relative/path.png": no empty, "." or ".." components */
static gboolean
parse_mod(
	const gchar       *body,
	LfUiTextureSource *source
){
	g_auto(GStrv) parts = NULL;
	guint n;
	guint i;

	if (strchr(body, '\\') != NULL)
		return FALSE;
	parts = g_strsplit(body, "/", -1);
	n = g_strv_length(parts);
	if (n < 2)
		return FALSE;
	for (i = 0; i < n; i++) {
		if (*parts[i] == '\0' || strcmp(parts[i], ".") == 0 || strcmp(parts[i], "..") == 0)
			return FALSE;
	}
	source->mod_id = g_strdup(parts[0]);
	source->file = g_strjoinv("/", parts + 1);
	return TRUE;
}

/* an absolute ".png" path without ".." components (U8.6) */
static gboolean
parse_file(
	const gchar       *body,
	LfUiTextureSource *source
){
	g_auto(GStrv) parts = NULL;
	guint i;

	if (!g_path_is_absolute(body) || !(g_str_has_suffix(body, ".png") || g_str_has_suffix(body, ".PNG")))
		return FALSE;
	parts = g_strsplit(body, "/", -1);
	for (i = 0; parts[i] != NULL; i++)
		if (strcmp(parts[i], "..") == 0)
			return FALSE;
	source->file = g_strdup(body);
	return TRUE;
}

/* "alpha=N" with N a palette index; FALSE for anything else */
static gboolean
parse_alpha(
	const gchar       *text,
	LfUiTextureSource *source
){
	gint64 index;

	if (!g_str_has_prefix(text, "alpha=") || !parse_number(text + 6, 0, 255, &index))
		return FALSE;
	source->alpha_index = (gint)index;
	return TRUE;
}

/* "dye=N" (gaps G8) */
static gboolean
parse_dye(
	const gchar       *text,
	LfUiTextureSource *source
){
	gint64 dye;

	if (!g_str_has_prefix(text, "dye=") || !parse_number(text + 4, 0, 255, &dye))
		return FALSE;
	source->dye = (gint)dye;
	return TRUE;
}

/*
 * lf_ui_texture_source_parse:
 * "<prefix>:<body>[?alpha=N][#x,y,w,h]"; the prefix is matched ignoring
 * case, ARENA2 file names are upper-cased, mod paths keep their case.
 * The alpha option is only valid for the palette-indexed kinds.
 */
LfUiTextureSource *
lf_ui_texture_source_parse(
	const gchar  *spec,
	GError      **error
){
	g_autoptr(LfUiTextureSource) source = NULL;
	g_autofree gchar *prefix = NULL;
	g_autofree gchar *body = NULL;
	const gchar *colon;
	const gchar *hash;
	gchar *query;
	gboolean ok;

	g_return_val_if_fail(spec != NULL, NULL);

	/* split prefix, body and rectangle */
	colon = strchr(spec, ':');
	if (colon == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture source '%s' has no 'kind:' prefix", spec);
		return NULL;
	}
	prefix = g_strndup(spec, (gsize)(colon - spec));
	hash = strrchr(colon + 1, '#');
	body = hash != NULL ? g_strndup(colon + 1, (gsize)(hash - colon - 1)) : g_strdup(colon + 1);

	source = g_new0(LfUiTextureSource, 1);
	if (hash != NULL && !parse_rect(hash + 1, source)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture source '%s': the rectangle must be '#x,y,width,height' "
		            "with x, y >= 0 and a positive size", spec);
		return NULL;
	}

	/* "?alpha=N": another transparent palette index (classic and cif);
	 * gaps G8: "?dye=N" a texture source's dye */
	source->alpha_index = LF_TRANSPARENT_INDEX;
	source->dye = -1;
	query = strchr(body, '?');
	if (query != NULL && g_ascii_strcasecmp(prefix, "texture") == 0) {
		*query = '\0';
		if (!parse_dye(query + 1, source)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "texture source '%s': a texture source takes '?dye=N' (0 .. 255)", spec);
			return NULL;
		}
		query = NULL;
	}
	if (query != NULL) {
		*query = '\0';
		if ((g_ascii_strcasecmp(prefix, "classic") != 0 &&
		     g_ascii_strcasecmp(prefix, "cif") != 0) ||
		    !parse_alpha(query + 1, source)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "texture source '%s': only classic and cif sources take an "
			            "option, '?alpha=N' with a palette index 0 .. 255", spec);
			return NULL;
		}
	}

	/* the body by kind */
	ok = FALSE;
	if (g_ascii_strcasecmp(prefix, "classic") == 0) {
		source->kind = LF_UI_TEXTURE_SOURCE_CLASSIC;
		ok = is_plain_name(body) && has_suffix_ci(body, ".IMG");
		if (ok)
			source->file = g_ascii_strup(body, -1);
	} else if (g_ascii_strcasecmp(prefix, "cif") == 0) {
		source->kind = LF_UI_TEXTURE_SOURCE_CIF;
		ok = parse_cif(body, source);
	} else if (g_ascii_strcasecmp(prefix, "texture") == 0) {
		source->kind = LF_UI_TEXTURE_SOURCE_TEXTURE;
		ok = parse_texture(body, source);
	} else if (g_ascii_strcasecmp(prefix, "mod") == 0) {
		source->kind = LF_UI_TEXTURE_SOURCE_MOD;
		ok = parse_mod(body, source);
	} else if (g_ascii_strcasecmp(prefix, "file") == 0) {
		source->kind = LF_UI_TEXTURE_SOURCE_FILE;
		ok = parse_file(body, source);
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture source '%s': unknown kind '%s' (classic, cif, texture, mod, file)",
		            spec, prefix);
		return NULL;
	}
	if (!ok) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "texture source '%s' is malformed (expected classic:FILE.IMG, "
		            "cif:FILE.CIF/record/frame, texture:archive/record/frame, "
		            "mod:<mod-id>/path or file:/absolute/path.png)", spec);
		return NULL;
	}
	return (LfUiTextureSource *)g_steal_pointer(&source);
}

gchar *
lf_ui_texture_source_get_key(const LfUiTextureSource *source)
{
	g_return_val_if_fail(source != NULL, NULL);

	switch (source->kind) {
	case LF_UI_TEXTURE_SOURCE_CIF:
		if (source->alpha_index != LF_TRANSPARENT_INDEX)
			return g_strdup_printf("cif:%s/%u/%u?alpha=%d", source->file, source->record,
			                       source->frame, source->alpha_index);
		return g_strdup_printf("cif:%s/%u/%u", source->file, source->record, source->frame);
	case LF_UI_TEXTURE_SOURCE_TEXTURE:
		if (source->dye >= 0)
			return g_strdup_printf("texture:%u/%u/%u?dye=%d", source->archive, source->record,
			                       source->frame, source->dye);
		return g_strdup_printf("texture:%u/%u/%u", source->archive, source->record,
		                       source->frame);
	case LF_UI_TEXTURE_SOURCE_MOD:
		return g_strdup_printf("mod:%s/%s", source->mod_id, source->file);
	case LF_UI_TEXTURE_SOURCE_FILE: {
		GStatBuf st;

		/* a rewritten file (a save's new thumbnail) is a new image */
		if (g_stat(source->file, &st) == 0)
			return g_strdup_printf("file:%s@%" G_GINT64_FORMAT, source->file, (gint64)st.st_mtime);
		return g_strdup_printf("file:%s", source->file);
	}
	case LF_UI_TEXTURE_SOURCE_CLASSIC:
	default:
		if (source->alpha_index != LF_TRANSPARENT_INDEX)
			return g_strdup_printf("classic:%s?alpha=%d", source->file, source->alpha_index);
		return g_strdup_printf("classic:%s", source->file);
	}
}

/* --- the widget --- */

struct _LfUiTexture {
	LfUiFrame  parent_instance;

	gchar     *source;
	gfloat     tint[4];
	gfloat     color[4];
	gboolean   has_color;
	gfloat     backdrop[4];      /* filled under the image; alpha 0: none */
};

G_DEFINE_FINAL_TYPE(LfUiTexture, lf_ui_texture, LF_TYPE_UI_FRAME)

/* the image (or the solid colour) times tint and effective alpha */
static void
lf_ui_texture_draw(
	LfUiFrame      *frame,
	LfUiSkin       *skin,
	const LfUiRect *rect
){
	LfUiTexture *self;
	gfloat rgba[4];
	gfloat alpha;

	self = LF_UI_TEXTURE(frame);
	alpha = lf_ui_frame_get_effective_alpha(frame);
	if (self->has_color) {
		memcpy(rgba, self->color, sizeof(rgba));
		rgba[3] *= alpha;
		if (rgba[3] > 0.0f)
			lf_ui_skin_draw_fill(skin, rect, rgba);
		return;
	}
	if (self->source == NULL)
		return;

	/* the backdrop first, so the image's transparent pixels show it */
	if (self->backdrop[3] > 0.0f) {
		memcpy(rgba, self->backdrop, sizeof(rgba));
		rgba[3] *= alpha;
		if (rgba[3] > 0.0f)
			lf_ui_skin_draw_fill(skin, rect, rgba);
	}
	memcpy(rgba, self->tint, sizeof(rgba));
	rgba[3] *= alpha;
	if (rgba[3] > 0.0f)
		lf_ui_skin_draw_texture(skin, self->source, rect, rgba);
}

static void
lf_ui_texture_finalize(GObject *object)
{
	g_free(LF_UI_TEXTURE(object)->source);

	G_OBJECT_CLASS(lf_ui_texture_parent_class)->finalize(object);
}

static void
lf_ui_texture_class_init(LfUiTextureClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_ui_texture_finalize;
	LF_UI_FRAME_CLASS(klass)->draw = lf_ui_texture_draw;
}

static void
lf_ui_texture_init(LfUiTexture *self)
{
	guint i;

	for (i = 0; i < 4; i++) {
		self->tint[i] = 1.0f;
		self->color[i] = 1.0f;
	}
}

void
lf_ui_texture_set_source(
	LfUiTexture *self,
	const gchar *source
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	if (source != NULL)
		self->has_color = FALSE;
	if (g_strcmp0(self->source, source) == 0)
		return;
	g_free(self->source);
	self->source = g_strdup(source);
}

const gchar *
lf_ui_texture_get_source(LfUiTexture *self)
{
	g_return_val_if_fail(LF_IS_UI_TEXTURE(self), NULL);

	return self->source;
}

void
lf_ui_texture_set_tint(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	self->tint[0] = CLAMP(red, 0.0f, 1.0f);
	self->tint[1] = CLAMP(green, 0.0f, 1.0f);
	self->tint[2] = CLAMP(blue, 0.0f, 1.0f);
	self->tint[3] = CLAMP(alpha, 0.0f, 1.0f);
}

void
lf_ui_texture_get_tint(
	LfUiTexture *self,
	gfloat      *rgba
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));
	g_return_if_fail(rgba != NULL);

	memcpy(rgba, self->tint, 4 * sizeof(gfloat));
}

void
lf_ui_texture_set_color(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	self->color[0] = CLAMP(red, 0.0f, 1.0f);
	self->color[1] = CLAMP(green, 0.0f, 1.0f);
	self->color[2] = CLAMP(blue, 0.0f, 1.0f);
	self->color[3] = CLAMP(alpha, 0.0f, 1.0f);
	self->has_color = TRUE;
	g_clear_pointer(&self->source, g_free);
}

gboolean
lf_ui_texture_get_color(
	LfUiTexture *self,
	gfloat      *rgba
){
	g_return_val_if_fail(LF_IS_UI_TEXTURE(self), FALSE);
	g_return_val_if_fail(rgba != NULL, FALSE);

	memcpy(rgba, self->color, 4 * sizeof(gfloat));
	return self->has_color;
}

void
lf_ui_texture_set_backdrop(
	LfUiTexture *self,
	gfloat       red,
	gfloat       green,
	gfloat       blue,
	gfloat       alpha
){
	g_return_if_fail(LF_IS_UI_TEXTURE(self));

	self->backdrop[0] = CLAMP(red, 0.0f, 1.0f);
	self->backdrop[1] = CLAMP(green, 0.0f, 1.0f);
	self->backdrop[2] = CLAMP(blue, 0.0f, 1.0f);
	self->backdrop[3] = CLAMP(alpha, 0.0f, 1.0f);
}

gboolean
lf_ui_texture_get_backdrop(
	LfUiTexture *self,
	gfloat      *rgba
){
	g_return_val_if_fail(LF_IS_UI_TEXTURE(self), FALSE);
	g_return_val_if_fail(rgba != NULL, FALSE);

	memcpy(rgba, self->backdrop, 4 * sizeof(gfloat));
	return self->backdrop[3] > 0.0f;
}
