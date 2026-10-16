/*
 * lf-ui-layout.c - declarative frame files (ui/NAME.yaml) for addons
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * WoW's XML frame definitions as YAML: a spec per frame with its type,
 * name, anchors, size, look, events and scripts, templates for reuse
 * (`inherits:`), children nested.  Parsing is strict (unknown keys are
 * errors, so typos do not silently do nothing); resolution and
 * instantiation are separate so the addon host can register templates
 * from every file of an addon before any frame is built.
 */

#include "librefall.h"
#include "ui/addons/lf-ui-layout-private.h"
#include "ui/lf-ui-private.h"

#include <yaml-glib.h>
#include <string.h>

/* one anchor of a spec */
typedef struct {
	LfUiPoint  point;
	gchar     *relative_to;    /* NULL: the parent */
	LfUiPoint  relative_point;
	gfloat     x;
	gfloat     y;
} SpecAnchor;

/* which optional fields a spec sets */
enum {
	HAS_SIZE        = 1 << 0,
	HAS_SHOWN       = 1 << 1,
	HAS_ALPHA       = 1 << 2,
	HAS_SCALE       = 1 << 3,
	HAS_STRATA      = 1 << 4,
	HAS_LEVEL       = 1 << 5,
	HAS_MOUSE       = 1 << 6,
	HAS_KEYBOARD    = 1 << 7,
	HAS_JUSTIFY     = 1 << 8,
	HAS_COLOR       = 1 << 9,
	HAS_TINT        = 1 << 10,
	HAS_ENABLED     = 1 << 11,
	HAS_ANCHORS     = 1 << 12,
	HAS_ALL_POINTS  = 1 << 13
};

/* the button textures, in LfUiButton setter order */
#define SPEC_BUTTON_TEXTURES (4)

struct _LfUiSpec {
	guint        has;
	gchar       *type_name;
	gchar       *name;
	gchar       *parent;
	GPtrArray   *inherits;      /* gchar* */
	gfloat       width;
	gfloat       height;
	gboolean     shown;
	gfloat       alpha;
	gfloat       scale;
	LfUiStrata   strata;
	gint         level;
	gboolean     mouse;
	gboolean     keyboard;
	gboolean     enabled;
	gboolean     all_points;
	gchar       *text;
	gchar       *font;
	gchar       *source;
	gchar       *button_textures[SPEC_BUTTON_TEXTURES];
	LfUiJustify  justify;
	gfloat       color[4];
	gfloat       tint[4];
	GArray      *anchors;       /* SpecAnchor */
	GPtrArray   *events;        /* gchar* */
	gchar       *scripts[LF_UI_SCRIPT_ON_VALUE_CHANGED + 1];
	GPtrArray   *children;      /* LfUiSpec* */
};

#define SPEC_SCRIPT_SLOTS ((guint)LF_UI_SCRIPT_ON_VALUE_CHANGED + 1)

static const gchar *const button_texture_keys[SPEC_BUTTON_TEXTURES] = {
	"normal-texture", "pushed-texture", "highlight-texture", "disabled-texture"
};

/* =========================================================================
 * Spec lifetime
 * ========================================================================= */

static void
anchor_clear(gpointer data)
{
	SpecAnchor *anchor;

	anchor = (SpecAnchor *)data;
	g_clear_pointer(&anchor->relative_to, g_free);
}

static LfUiSpec *
spec_new(void)
{
	LfUiSpec *spec;

	spec = g_new0(LfUiSpec, 1);
	spec->inherits = g_ptr_array_new_with_free_func(g_free);
	spec->anchors = g_array_new(FALSE, TRUE, sizeof(SpecAnchor));
	g_array_set_clear_func(spec->anchors, anchor_clear);
	spec->events = g_ptr_array_new_with_free_func(g_free);
	spec->children = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ui_spec_free);
	spec->shown = TRUE;
	spec->alpha = 1.0f;
	spec->scale = 1.0f;
	spec->enabled = TRUE;
	return spec;
}

void
lf_ui_spec_free(LfUiSpec *spec)
{
	guint i;

	if (spec == NULL)
		return;
	g_free(spec->type_name);
	g_free(spec->name);
	g_free(spec->parent);
	g_ptr_array_unref(spec->inherits);
	g_free(spec->text);
	g_free(spec->font);
	g_free(spec->source);
	for (i = 0; i < SPEC_BUTTON_TEXTURES; i++)
		g_free(spec->button_textures[i]);
	g_array_unref(spec->anchors);
	g_ptr_array_unref(spec->events);
	for (i = 0; i < SPEC_SCRIPT_SLOTS; i++)
		g_free(spec->scripts[i]);
	g_ptr_array_unref(spec->children);
	g_free(spec);
}

LfUiSpec *
lf_ui_spec_new_simple(
	const gchar *type_name,
	const gchar *name,
	const gchar *inherits
){
	LfUiSpec *spec;
	g_auto(GStrv) parts = NULL;
	guint i;

	spec = spec_new();
	spec->type_name = g_strdup(type_name);
	spec->name = g_strdup(name);
	if (inherits != NULL) {
		parts = g_strsplit(inherits, ",", -1);
		for (i = 0; parts[i] != NULL; i++) {
			g_strstrip(parts[i]);
			if (parts[i][0] != '\0')
				g_ptr_array_add(spec->inherits, g_strdup(parts[i]));
		}
	}
	return spec;
}

const gchar *
lf_ui_spec_get_name(const LfUiSpec *spec)
{
	g_return_val_if_fail(spec != NULL, NULL);

	return spec->name;
}

const gchar *
lf_ui_spec_get_type_name(const LfUiSpec *spec)
{
	g_return_val_if_fail(spec != NULL, NULL);

	return spec->type_name != NULL ? spec->type_name : "Frame";
}

/* replaces the string at @slot with a copy of @value when @value is set */
static void
merge_string(
	gchar       **slot,
	const gchar  *value
){
	if (value == NULL)
		return;
	g_free(*slot);
	*slot = g_strdup(value);
}

/* appends a copy of @anchor to @to */
static void
anchors_append(
	GArray           *to,
	const SpecAnchor *anchor
){
	SpecAnchor copy;

	copy = *anchor;
	copy.relative_to = g_strdup(anchor->relative_to);
	g_array_append_val(to, copy);
}

static LfUiSpec *spec_copy(const LfUiSpec *spec);

/*
 * merge_into:
 * Folds @src's fields over @dst.  @with_identity copies the name and
 * parent too (the spec's own layer; a template's name is only its key).
 */
static void
merge_into(
	LfUiSpec       *dst,
	const LfUiSpec *src,
	gboolean        with_identity
){
	guint i;

	merge_string(&dst->type_name, src->type_name);
	if (with_identity) {
		merge_string(&dst->name, src->name);
		merge_string(&dst->parent, src->parent);
	}
	if (src->has & HAS_SIZE) {
		dst->width = src->width;
		dst->height = src->height;
	}
	if (src->has & HAS_SHOWN)
		dst->shown = src->shown;
	if (src->has & HAS_ALPHA)
		dst->alpha = src->alpha;
	if (src->has & HAS_SCALE)
		dst->scale = src->scale;
	if (src->has & HAS_STRATA)
		dst->strata = src->strata;
	if (src->has & HAS_LEVEL)
		dst->level = src->level;
	if (src->has & HAS_MOUSE)
		dst->mouse = src->mouse;
	if (src->has & HAS_KEYBOARD)
		dst->keyboard = src->keyboard;
	if (src->has & HAS_ENABLED)
		dst->enabled = src->enabled;
	if (src->has & HAS_JUSTIFY)
		dst->justify = src->justify;
	if (src->has & HAS_COLOR)
		memcpy(dst->color, src->color, sizeof(dst->color));
	if (src->has & HAS_TINT)
		memcpy(dst->tint, src->tint, sizeof(dst->tint));
	if (src->has & HAS_ALL_POINTS)
		dst->all_points = src->all_points;
	if (src->has & HAS_ANCHORS) {
		g_array_set_size(dst->anchors, 0);
		for (i = 0; i < src->anchors->len; i++)
			anchors_append(dst->anchors, &g_array_index(src->anchors, SpecAnchor, i));
	}
	dst->has |= src->has;

	merge_string(&dst->text, src->text);
	merge_string(&dst->font, src->font);
	merge_string(&dst->source, src->source);
	for (i = 0; i < SPEC_BUTTON_TEXTURES; i++)
		merge_string(&dst->button_textures[i], src->button_textures[i]);
	for (i = 0; i < src->events->len; i++) {
		const gchar *event;

		event = (const gchar *)g_ptr_array_index(src->events, i);
		if (!g_ptr_array_find_with_equal_func(dst->events, event, g_str_equal, NULL))
			g_ptr_array_add(dst->events, g_strdup(event));
	}
	for (i = 0; i < SPEC_SCRIPT_SLOTS; i++)
		merge_string(&dst->scripts[i], src->scripts[i]);
	for (i = 0; i < src->children->len; i++)
		g_ptr_array_add(dst->children, spec_copy(g_ptr_array_index(src->children, i)));
}

/* a deep copy, inheritance list included */
static LfUiSpec *
spec_copy(const LfUiSpec *spec)
{
	LfUiSpec *copy;
	guint i;

	copy = spec_new();
	merge_into(copy, spec, TRUE);
	for (i = 0; i < spec->inherits->len; i++)
		g_ptr_array_add(copy->inherits, g_strdup(g_ptr_array_index(spec->inherits, i)));
	return copy;
}

/* =========================================================================
 * Parsing
 * ========================================================================= */

/* the scalar text of @node, or NULL for non-scalars */
static const gchar *
scalar_of(YamlNode *node)
{
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar(node);
}

static gboolean
parse_float(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gfloat       *out,
	GError      **error
){
	const gchar *text;
	gchar *end;
	gdouble value;

	text = scalar_of(node);
	if (text != NULL) {
		value = g_ascii_strtod(text, &end);
		if (end != text && *end == '\0' && value > -1.0e6 && value < 1.0e6) {
			*out = (gfloat)value;
			return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be a number", origin, key);
	return FALSE;
}

static gboolean
parse_int(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	const gchar *text;
	gint64 value;

	text = scalar_of(node);
	if (text != NULL && g_ascii_string_to_signed(text, 10, -100000, 100000, &value, NULL)) {
		*out = (gint)value;
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be an integer", origin, key);
	return FALSE;
}

static gboolean
parse_bool(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gboolean     *out,
	GError      **error
){
	const gchar *text;

	text = scalar_of(node);
	if (text != NULL) {
		if (g_ascii_strcasecmp(text, "true") == 0 || g_ascii_strcasecmp(text, "yes") == 0 ||
		    g_strcmp0(text, "1") == 0) {
			*out = TRUE;
			return TRUE;
		}
		if (g_ascii_strcasecmp(text, "false") == 0 || g_ascii_strcasecmp(text, "no") == 0 ||
		    g_strcmp0(text, "0") == 0) {
			*out = FALSE;
			return TRUE;
		}
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be true or false",
	            origin, key);
	return FALSE;
}

static gboolean
parse_string(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gchar       **out,
	GError      **error
){
	const gchar *text;

	text = scalar_of(node);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be a string",
		            origin, key);
		return FALSE;
	}
	g_free(*out);
	*out = g_strdup(text);
	return TRUE;
}

/* an enum nick of @type */
static gboolean
parse_nick(
	YamlNode     *node,
	GType         type,
	const gchar  *origin,
	const gchar  *key,
	gint         *out,
	GError      **error
){
	const gchar *text;

	text = scalar_of(node);
	if (text != NULL && lf_enum_from_nick(type, text, out))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be a %s nick", origin,
	            key, g_type_name(type));
	return FALSE;
}

/* 3 or 4 numbers 0..1; the alpha defaults to 1 */
static gboolean
parse_color(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gfloat       *out,
	GError      **error
){
	YamlSequence *sequence;
	guint length;
	guint i;

	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE)
		goto bad;
	sequence = yaml_node_get_sequence(node);
	length = yaml_sequence_get_length(sequence);
	if (length != 3 && length != 4)
		goto bad;
	out[3] = 1.0f;
	for (i = 0; i < length; i++) {
		if (!parse_float(yaml_sequence_get_element(sequence, i), origin, key, &out[i], error))
			return FALSE;
		if (out[i] < 0.0f || out[i] > 1.0f)
			goto bad;
	}
	return TRUE;

bad:
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
	            "%s: '%s' must be [red, green, blue] or [red, green, blue, alpha] in 0..1",
	            origin, key);
	return FALSE;
}

/* a string or a sequence of strings into @out */
static gboolean
parse_string_list(
	YamlNode     *node,
	const gchar  *origin,
	const gchar  *key,
	gboolean      split_commas,
	GPtrArray    *out,
	GError      **error
){
	const gchar *text;
	guint i;

	text = scalar_of(node);
	if (text != NULL) {
		g_auto(GStrv) parts = NULL;

		parts = split_commas ? g_strsplit(text, ",", -1) : g_strsplit(text, "\n", 1);
		for (i = 0; parts[i] != NULL; i++) {
			g_strstrip(parts[i]);
			if (parts[i][0] != '\0')
				g_ptr_array_add(out, g_strdup(parts[i]));
		}
		return TRUE;
	}
	if (node != NULL && yaml_node_get_node_type(node) == YAML_NODE_SEQUENCE) {
		YamlSequence *sequence;

		sequence = yaml_node_get_sequence(node);
		for (i = 0; i < yaml_sequence_get_length(sequence); i++) {
			text = scalar_of(yaml_sequence_get_element(sequence, i));
			if (text == NULL || *text == '\0') {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: '%s' must list strings", origin, key);
				return FALSE;
			}
			g_ptr_array_add(out, g_strdup(text));
		}
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: '%s' must be a string or a list",
	            origin, key);
	return FALSE;
}

/* one entry of `anchors:` */
static gboolean
parse_anchor(
	YamlNode     *node,
	const gchar  *origin,
	SpecAnchor   *out,
	GError      **error
){
	YamlMapping *map;
	gboolean has_relative_point;
	gint value;
	guint i;

	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: every anchor must be a mapping with 'point'", origin);
		return FALSE;
	}
	map = yaml_node_get_mapping(node);
	memset(out, 0, sizeof(*out));
	has_relative_point = FALSE;
	if (yaml_mapping_get_member(map, "point") == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: an anchor needs 'point'", origin);
		return FALSE;
	}
	for (i = 0; i < yaml_mapping_get_size(map); i++) {
		const gchar *key;
		YamlNode *value_node;

		key = yaml_mapping_get_key(map, i);
		value_node = yaml_mapping_get_value(map, i);
		if (g_strcmp0(key, "point") == 0) {
			if (!parse_nick(value_node, LF_TYPE_UI_POINT, origin, key, &value, error))
				goto fail;
			out->point = (LfUiPoint)value;
		} else if (g_strcmp0(key, "relative-point") == 0) {
			if (!parse_nick(value_node, LF_TYPE_UI_POINT, origin, key, &value, error))
				goto fail;
			out->relative_point = (LfUiPoint)value;
			has_relative_point = TRUE;
		} else if (g_strcmp0(key, "relative-to") == 0) {
			if (!parse_string(value_node, origin, key, &out->relative_to, error))
				goto fail;
		} else if (g_strcmp0(key, "x") == 0) {
			if (!parse_float(value_node, origin, key, &out->x, error))
				goto fail;
		} else if (g_strcmp0(key, "y") == 0) {
			if (!parse_float(value_node, origin, key, &out->y, error))
				goto fail;
		} else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: unknown anchor key '%s' (point, relative-to, relative-point, x, y)",
			            origin, key);
			goto fail;
		}
	}
	if (!has_relative_point)
		out->relative_point = out->point;
	return TRUE;

fail:
	g_clear_pointer(&out->relative_to, g_free);
	return FALSE;
}

static LfUiSpec *parse_spec(YamlNode *node, const gchar *origin, guint depth, GError **error);

/*
 * parse_spec_key:
 * One key of a spec mapping.  Kept apart from parse_spec() so the
 * mapping walk stays short.
 */
static gboolean
parse_spec_key(
	LfUiSpec     *spec,
	const gchar  *key,
	YamlNode     *value,
	const gchar  *origin,
	guint         depth,
	GError      **error
){
	gint nick;
	guint i;

	if (g_strcmp0(key, "type") == 0)
		return parse_string(value, origin, key, &spec->type_name, error);
	if (g_strcmp0(key, "name") == 0)
		return parse_string(value, origin, key, &spec->name, error);
	if (g_strcmp0(key, "parent") == 0)
		return parse_string(value, origin, key, &spec->parent, error);
	if (g_strcmp0(key, "inherits") == 0)
		return parse_string_list(value, origin, key, TRUE, spec->inherits, error);
	if (g_strcmp0(key, "size") == 0) {
		YamlSequence *sequence;

		if (value == NULL || yaml_node_get_node_type(value) != YAML_NODE_SEQUENCE ||
		    yaml_sequence_get_length(yaml_node_get_sequence(value)) != 2) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: 'size' must be [width, height]", origin);
			return FALSE;
		}
		sequence = yaml_node_get_sequence(value);
		spec->has |= HAS_SIZE;
		return parse_float(yaml_sequence_get_element(sequence, 0), origin, key, &spec->width,
		                   error) &&
		       parse_float(yaml_sequence_get_element(sequence, 1), origin, key, &spec->height,
		                   error);
	}
	if (g_strcmp0(key, "width") == 0) {
		spec->has |= HAS_SIZE;
		return parse_float(value, origin, key, &spec->width, error);
	}
	if (g_strcmp0(key, "height") == 0) {
		spec->has |= HAS_SIZE;
		return parse_float(value, origin, key, &spec->height, error);
	}
	if (g_strcmp0(key, "anchors") == 0) {
		YamlSequence *sequence;

		if (value == NULL || yaml_node_get_node_type(value) != YAML_NODE_SEQUENCE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: 'anchors' must be a list", origin);
			return FALSE;
		}
		sequence = yaml_node_get_sequence(value);
		g_array_set_size(spec->anchors, 0);
		for (i = 0; i < yaml_sequence_get_length(sequence); i++) {
			SpecAnchor anchor;

			if (!parse_anchor(yaml_sequence_get_element(sequence, i), origin, &anchor, error))
				return FALSE;
			g_array_append_val(spec->anchors, anchor);
		}
		spec->has |= HAS_ANCHORS;
		return TRUE;
	}
	if (g_strcmp0(key, "all-points") == 0) {
		spec->has |= HAS_ALL_POINTS;
		return parse_bool(value, origin, key, &spec->all_points, error);
	}
	if (g_strcmp0(key, "shown") == 0) {
		spec->has |= HAS_SHOWN;
		return parse_bool(value, origin, key, &spec->shown, error);
	}
	if (g_strcmp0(key, "alpha") == 0) {
		spec->has |= HAS_ALPHA;
		return parse_float(value, origin, key, &spec->alpha, error);
	}
	if (g_strcmp0(key, "scale") == 0) {
		spec->has |= HAS_SCALE;
		return parse_float(value, origin, key, &spec->scale, error);
	}
	if (g_strcmp0(key, "strata") == 0) {
		spec->has |= HAS_STRATA;
		if (!parse_nick(value, LF_TYPE_UI_STRATA, origin, key, &nick, error))
			return FALSE;
		spec->strata = (LfUiStrata)nick;
		return TRUE;
	}
	if (g_strcmp0(key, "level") == 0) {
		spec->has |= HAS_LEVEL;
		return parse_int(value, origin, key, &spec->level, error);
	}
	if (g_strcmp0(key, "mouse") == 0) {
		spec->has |= HAS_MOUSE;
		return parse_bool(value, origin, key, &spec->mouse, error);
	}
	if (g_strcmp0(key, "keyboard") == 0) {
		spec->has |= HAS_KEYBOARD;
		return parse_bool(value, origin, key, &spec->keyboard, error);
	}
	if (g_strcmp0(key, "enabled") == 0) {
		spec->has |= HAS_ENABLED;
		return parse_bool(value, origin, key, &spec->enabled, error);
	}
	if (g_strcmp0(key, "text") == 0)
		return parse_string(value, origin, key, &spec->text, error);
	if (g_strcmp0(key, "font") == 0)
		return parse_string(value, origin, key, &spec->font, error);
	if (g_strcmp0(key, "source") == 0)
		return parse_string(value, origin, key, &spec->source, error);
	for (i = 0; i < SPEC_BUTTON_TEXTURES; i++) {
		if (g_strcmp0(key, button_texture_keys[i]) == 0)
			return parse_string(value, origin, key, &spec->button_textures[i], error);
	}
	if (g_strcmp0(key, "justify") == 0) {
		spec->has |= HAS_JUSTIFY;
		if (!parse_nick(value, LF_TYPE_UI_JUSTIFY, origin, key, &nick, error))
			return FALSE;
		spec->justify = (LfUiJustify)nick;
		return TRUE;
	}
	if (g_strcmp0(key, "color") == 0) {
		spec->has |= HAS_COLOR;
		return parse_color(value, origin, key, spec->color, error);
	}
	if (g_strcmp0(key, "tint") == 0) {
		spec->has |= HAS_TINT;
		return parse_color(value, origin, key, spec->tint, error);
	}
	if (g_strcmp0(key, "events") == 0)
		return parse_string_list(value, origin, key, TRUE, spec->events, error);
	if (g_strcmp0(key, "scripts") == 0) {
		YamlMapping *map;

		if (value == NULL || yaml_node_get_node_type(value) != YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: 'scripts' must map slots (on-load, on-event, ...) to functions",
			            origin);
			return FALSE;
		}
		map = yaml_node_get_mapping(value);
		for (i = 0; i < yaml_mapping_get_size(map); i++) {
			const gchar *slot_name;

			slot_name = yaml_mapping_get_key(map, i);
			if (!lf_enum_from_nick(LF_TYPE_UI_SCRIPT, slot_name, &nick)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: unknown script slot '%s'", origin, slot_name);
				return FALSE;
			}
			if (!parse_string(yaml_mapping_get_value(map, i), origin, slot_name,
			                  &spec->scripts[nick], error))
				return FALSE;
		}
		return TRUE;
	}
	if (g_strcmp0(key, "children") == 0) {
		YamlSequence *sequence;

		if (value == NULL || yaml_node_get_node_type(value) != YAML_NODE_SEQUENCE) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: 'children' must be a list of frames", origin);
			return FALSE;
		}
		sequence = yaml_node_get_sequence(value);
		for (i = 0; i < yaml_sequence_get_length(sequence); i++) {
			LfUiSpec *child;

			child = parse_spec(yaml_sequence_get_element(sequence, i), origin, depth + 1, error);
			if (child == NULL)
				return FALSE;
			g_ptr_array_add(spec->children, child);
		}
		return TRUE;
	}
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: unknown frame key '%s'", origin, key);
	return FALSE;
}

/* one spec mapping (a frame or a template body) */
static LfUiSpec *
parse_spec(
	YamlNode     *node,
	const gchar  *origin,
	guint         depth,
	GError      **error
){
	g_autoptr(LfUiSpec) spec = NULL;
	YamlMapping *map;
	guint i;

	if (depth > LF_UI_SPEC_MAX_DEPTH * 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: frames nested too deeply", origin);
		return NULL;
	}
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: a frame must be a mapping", origin);
		return NULL;
	}
	spec = spec_new();
	map = yaml_node_get_mapping(node);
	for (i = 0; i < yaml_mapping_get_size(map); i++) {
		if (!parse_spec_key(spec, yaml_mapping_get_key(map, i), yaml_mapping_get_value(map, i),
		                    origin, depth, error))
			return NULL;
	}
	return (LfUiSpec *)g_steal_pointer(&spec);
}

/*
 * lf_ui_layout_parse:
 * Everything is parsed into local containers first and only moved into
 * the caller's on success, so a bad file changes nothing.
 */
gboolean
lf_ui_layout_parse(
	const gchar  *text,
	gssize        length,
	const gchar  *origin,
	GHashTable   *templates,
	GPtrArray    *frames,
	GError      **error
){
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GHashTable) new_templates = NULL;
	g_autoptr(GPtrArray) new_frames = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	YamlNode *root;
	YamlMapping *map;
	guint i;

	g_return_val_if_fail(text != NULL, FALSE);
	g_return_val_if_fail(templates != NULL && frames != NULL, FALSE);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, length, error)) {
		g_prefix_error(error, "%s: ", origin);
		return FALSE;
	}
	root = yaml_parser_get_root(parser);
	if (root == NULL || yaml_node_get_node_type(root) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(root) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: a frame file is a mapping with 'templates' and/or 'frames'", origin);
		return FALSE;
	}

	new_templates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                      (GDestroyNotify)lf_ui_spec_free);
	new_frames = g_ptr_array_new_with_free_func((GDestroyNotify)lf_ui_spec_free);
	map = yaml_node_get_mapping(root);
	for (i = 0; i < yaml_mapping_get_size(map); i++) {
		const gchar *section;
		YamlNode *node;
		guint j;

		section = yaml_mapping_get_key(map, i);
		node = yaml_mapping_get_value(map, i);
		if (g_strcmp0(section, "templates") == 0) {
			YamlMapping *named;

			if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: 'templates' must map names to frames", origin);
				return FALSE;
			}
			named = yaml_node_get_mapping(node);
			for (j = 0; j < yaml_mapping_get_size(named); j++) {
				const gchar *template_name;
				LfUiSpec *spec;

				template_name = yaml_mapping_get_key(named, j);
				if (g_hash_table_contains(templates, template_name) ||
				    g_hash_table_contains(new_templates, template_name)) {
					g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
					            "%s: template '%s' is defined twice", origin, template_name);
					return FALSE;
				}
				spec = parse_spec(yaml_mapping_get_value(named, j), origin, 0, error);
				if (spec == NULL)
					return FALSE;
				g_hash_table_insert(new_templates, g_strdup(template_name), spec);
			}
		} else if (g_strcmp0(section, "frames") == 0) {
			YamlSequence *sequence;

			if (yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: 'frames' must be a list", origin);
				return FALSE;
			}
			sequence = yaml_node_get_sequence(node);
			for (j = 0; j < yaml_sequence_get_length(sequence); j++) {
				LfUiSpec *spec;

				spec = parse_spec(yaml_sequence_get_element(sequence, j), origin, 0, error);
				if (spec == NULL)
					return FALSE;
				g_ptr_array_add(new_frames, spec);
			}
		} else {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: unknown section '%s' (templates, frames)", origin, section);
			return FALSE;
		}
	}

	/* --- commit --- */
	g_hash_table_iter_init(&iter, new_templates);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_hash_table_iter_steal(&iter);
		g_hash_table_insert(templates, key, value);
	}
	for (i = 0; i < new_frames->len; i++)
		g_ptr_array_add(frames, g_ptr_array_index(new_frames, i));
	g_ptr_array_set_free_func(new_frames, NULL);
	return TRUE;
}

/* =========================================================================
 * Resolution
 * ========================================================================= */

static LfUiSpec *
resolve_depth(
	const LfUiSpec      *spec,
	LfUiTemplateLookup   lookup,
	gpointer             user_data,
	guint                depth,
	GError             **error
){
	g_autoptr(LfUiSpec) out = NULL;
	guint i;

	if (depth > LF_UI_SPEC_MAX_DEPTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "template chain deeper than %d (a cycle?)", LF_UI_SPEC_MAX_DEPTH);
		return NULL;
	}
	out = spec_new();

	/* --- templates first, in order --- */
	for (i = 0; i < spec->inherits->len; i++) {
		g_autoptr(LfUiSpec) inherited = NULL;
		const gchar *template_name;
		const LfUiSpec *template_spec;

		template_name = (const gchar *)g_ptr_array_index(spec->inherits, i);
		template_spec = lookup != NULL ? lookup(template_name, user_data) : NULL;
		if (template_spec == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown template '%s'",
			            template_name);
			return NULL;
		}
		inherited = resolve_depth(template_spec, lookup, user_data, depth + 1, error);
		if (inherited == NULL) {
			g_prefix_error(error, "template '%s': ", template_name);
			return NULL;
		}
		merge_into(out, inherited, FALSE);
	}

	/* --- the spec's own fields, children resolved one by one --- */
	{
		g_autoptr(LfUiSpec) own = NULL;

		own = spec_copy(spec);
		g_ptr_array_set_size(own->children, 0);
		merge_into(out, own, TRUE);
	}
	for (i = 0; i < spec->children->len; i++) {
		LfUiSpec *child;

		child = resolve_depth(g_ptr_array_index(spec->children, i), lookup, user_data,
		                      depth + 1, error);
		if (child == NULL)
			return NULL;
		g_ptr_array_add(out->children, child);
	}
	g_ptr_array_set_size(out->inherits, 0);
	return (LfUiSpec *)g_steal_pointer(&out);
}

LfUiSpec *
lf_ui_spec_resolve(
	const LfUiSpec      *spec,
	LfUiTemplateLookup   lookup,
	gpointer             user_data,
	GError             **error
){
	g_return_val_if_fail(spec != NULL, NULL);

	return resolve_depth(spec, lookup, user_data, 0, error);
}

/* =========================================================================
 * Instantiation
 * ========================================================================= */

/* "$parent" expanded against @parent's name (an unnamed parent expands to "") */
static gchar *
expand_parent(
	const gchar *text,
	LfUiFrame   *parent
){
	const gchar *parent_name;
	g_autoptr(GString) out = NULL;
	const gchar *at;

	if (text == NULL)
		return NULL;
	parent_name = parent != NULL ? lf_ui_frame_get_name(parent) : NULL;
	out = g_string_new(NULL);
	while ((at = strstr(text, "$parent")) != NULL) {
		g_string_append_len(out, text, at - text);
		if (parent_name != NULL)
			g_string_append(out, parent_name);
		text = at + strlen("$parent");
	}
	g_string_append(out, text);
	return g_string_free(g_steal_pointer(&out), FALSE);
}

/* the widget-specific fields */
static void
apply_widget(
	const LfUiSpec *spec,
	LfUiFrame      *frame
){
	guint i;

	if (LF_IS_UI_TEXTURE(frame)) {
		if (spec->source != NULL)
			lf_ui_texture_set_source(LF_UI_TEXTURE(frame), spec->source);
		if (spec->has & HAS_COLOR)
			lf_ui_texture_set_color(LF_UI_TEXTURE(frame), spec->color[0], spec->color[1],
			                        spec->color[2], spec->color[3]);
		if (spec->has & HAS_TINT)
			lf_ui_texture_set_tint(LF_UI_TEXTURE(frame), spec->tint[0], spec->tint[1],
			                       spec->tint[2], spec->tint[3]);
	} else if (LF_IS_UI_FONT_STRING(frame)) {
		if (spec->text != NULL)
			lf_ui_font_string_set_text(LF_UI_FONT_STRING(frame), spec->text);
		if (spec->font != NULL)
			lf_ui_font_string_set_font(LF_UI_FONT_STRING(frame), spec->font);
		if (spec->has & HAS_JUSTIFY)
			lf_ui_font_string_set_justify(LF_UI_FONT_STRING(frame), spec->justify);
		if (spec->has & HAS_COLOR)
			lf_ui_font_string_set_color(LF_UI_FONT_STRING(frame), spec->color[0],
			                            spec->color[1], spec->color[2], spec->color[3]);
	} else if (LF_IS_UI_BUTTON(frame)) {
		LfUiButton *button;

		button = LF_UI_BUTTON(frame);
		if (spec->text != NULL)
			lf_ui_button_set_text(button, spec->text);
		for (i = 0; i < SPEC_BUTTON_TEXTURES; i++) {
			if (spec->button_textures[i] == NULL)
				continue;
			switch (i) {
			case 0:
				lf_ui_button_set_normal_texture(button, spec->button_textures[i]);
				break;
			case 1:
				lf_ui_button_set_pushed_texture(button, spec->button_textures[i]);
				break;
			case 2:
				lf_ui_button_set_highlight_texture(button, spec->button_textures[i]);
				break;
			default:
				lf_ui_button_set_disabled_texture(button, spec->button_textures[i]);
				break;
			}
		}
		if (spec->has & HAS_ENABLED)
			lf_ui_button_set_enabled(button, spec->enabled);
	}
}

/*
 * run_on_load:
 * OnLoad in reverse creation order, so children run before their
 * parent (WoW order); a handler may destroy frames, which are skipped.
 */
static void
run_on_load(GPtrArray *loaded)
{
	guint i;

	for (i = loaded->len; i > 0; i--) {
		LfUiFrame *frame;

		frame = (LfUiFrame *)g_ptr_array_index(loaded, i - 1);
		if (!lf_ui_frame_is_destroyed(frame))
			lf_ui_frame_run_script(frame, LF_UI_SCRIPT_ON_LOAD, NULL);
	}
}

/* builds one frame and its children; @loaded collects frames with OnLoad */
static LfUiFrame *
build(
	const LfUiSpec    *spec,
	LfUiManager       *ui,
	LfUiFrame         *parent,
	const gchar       *name_override,
	const gchar       *owner,
	LfUiScriptBinder   binder,
	gpointer           binder_data,
	GPtrArray         *loaded,
	GError           **error
){
	g_autofree gchar *name = NULL;
	LfUiFrame *frame;
	guint i;

	name = expand_parent(name_override != NULL ? name_override : spec->name, parent);
	frame = lf_ui_manager_create_frame(ui, lf_ui_spec_get_type_name(spec), name, parent, owner,
	                                   error);
	if (frame == NULL)
		return NULL;

	/* --- geometry and look --- */
	if (spec->has & HAS_SIZE)
		lf_ui_frame_set_size(frame, spec->width, spec->height);
	if (spec->has & HAS_STRATA)
		lf_ui_frame_set_strata(frame, spec->strata);
	if (spec->has & HAS_LEVEL)
		lf_ui_frame_set_level(frame, spec->level);
	if (spec->has & HAS_ALPHA)
		lf_ui_frame_set_alpha(frame, spec->alpha);
	if (spec->has & HAS_SCALE)
		lf_ui_frame_set_scale(frame, spec->scale);
	if (spec->has & HAS_MOUSE)
		lf_ui_frame_set_mouse_enabled(frame, spec->mouse);
	if (spec->has & HAS_KEYBOARD)
		lf_ui_frame_set_keyboard_enabled(frame, spec->keyboard);
	if ((spec->has & HAS_ALL_POINTS) && spec->all_points)
		lf_ui_frame_set_all_points(frame, parent);
	for (i = 0; i < spec->anchors->len; i++) {
		const SpecAnchor *anchor;
		g_autofree gchar *relative_name = NULL;
		LfUiFrame *relative;

		anchor = &g_array_index(spec->anchors, SpecAnchor, i);
		relative_name = expand_parent(anchor->relative_to, parent);
		if (relative_name == NULL || *relative_name == '\0') {
			relative = parent;
		} else {
			relative = lf_ui_manager_get_frame(ui, relative_name);
			if (relative == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
				            "frame '%s': anchor relative to unknown frame '%s'",
				            name != NULL ? name : "(unnamed)", relative_name);
				lf_ui_manager_destroy_frame(ui, frame);
				return NULL;
			}
		}
		lf_ui_frame_set_point(frame, anchor->point, relative, anchor->relative_point,
		                      anchor->x, anchor->y);
	}
	apply_widget(spec, frame);

	/* --- events and scripts --- */
	for (i = 0; i < spec->events->len; i++)
		lf_ui_frame_register_event(frame, (const gchar *)g_ptr_array_index(spec->events, i));
	for (i = 0; i < SPEC_SCRIPT_SLOTS; i++) {
		if (spec->scripts[i] == NULL)
			continue;
		if (binder == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
			            "frame '%s' has scripts but its owner runs no scripts",
			            name != NULL ? name : "(unnamed)");
			lf_ui_manager_destroy_frame(ui, frame);
			return NULL;
		}
		if (!binder(frame, (LfUiScript)i, spec->scripts[i], binder_data, error)) {
			lf_ui_manager_destroy_frame(ui, frame);
			return NULL;
		}
		if ((LfUiScript)i == LF_UI_SCRIPT_ON_LOAD)
			g_ptr_array_add(loaded, g_object_ref(frame));
	}

	/* --- children --- */
	for (i = 0; i < spec->children->len; i++) {
		if (build(g_ptr_array_index(spec->children, i), ui, frame, NULL, owner, binder,
		          binder_data, loaded, error) == NULL) {
			lf_ui_manager_destroy_frame(ui, frame);
			return NULL;
		}
	}
	if ((spec->has & HAS_SHOWN) && !spec->shown)
		lf_ui_frame_hide(frame);
	return frame;
}

LfUiFrame *
lf_ui_spec_instantiate(
	const LfUiSpec    *spec,
	LfUiManager       *ui,
	LfUiFrame         *parent,
	const gchar       *name,
	const gchar       *owner,
	LfUiScriptBinder   binder,
	gpointer           binder_data,
	GError           **error
){
	g_autoptr(GPtrArray) loaded = NULL;
	LfUiFrame *frame;

	g_return_val_if_fail(spec != NULL, NULL);
	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);

	/* --- the parent: argument, then the spec's name, then UIParent --- */
	if (parent == NULL && spec->parent != NULL) {
		parent = lf_ui_manager_get_frame(ui, spec->parent);
		if (parent == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "frame '%s': unknown parent '%s'",
			            spec->name != NULL ? spec->name : "(unnamed)", spec->parent);
			return NULL;
		}
	}
	if (parent == NULL)
		parent = lf_ui_manager_get_root(ui);

	loaded = g_ptr_array_new_with_free_func(g_object_unref);
	frame = build(spec, ui, parent, name, owner, binder, binder_data, loaded, error);
	if (frame == NULL)
		return NULL;
	run_on_load(loaded);
	if (lf_ui_frame_is_destroyed(frame)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "frame '%s' destroyed itself in OnLoad",
		            spec->name != NULL ? spec->name : "(unnamed)");
		return NULL;
	}
	return frame;
}
