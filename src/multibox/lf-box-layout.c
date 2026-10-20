/*
 * lf-box-layout.c - multibox layouts: parsing, matching and solving
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M22 unit U22.3.  The built-in layouts are YAML documents in this file,
 * parsed by the same code as the user's, so the built-ins are also the
 * examples the documentation shows.  Solving is pure arithmetic on
 * integers: the cell edges of a region are rounded once, so neighbours
 * touch exactly before the gap and the margin take their share.
 */

#include "librefall.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <yaml-glib.h>

/* the smallest window a layout may produce */
#define MIN_WINDOW (16)
/* aspect ratios given as "W:H" match within this fraction */
#define ASPECT_TOLERANCE (0.03)
/* a fit region without a column or row limit aims at 16:9 cells */
#define DEFAULT_CELL_ASPECT (16.0 / 9.0)
/* the most boxes a layout without limits is asked to place */
#define MAX_SOLVE (64)

/* ------------------------------------------------------------------ */
/* Value records                                                      */

LfBoxRect *
lf_box_rect_copy(const LfBoxRect *rect)
{
	g_return_val_if_fail(rect != NULL, NULL);
	return (LfBoxRect *)g_memdup2(rect, sizeof(LfBoxRect));
}

void
lf_box_rect_free(LfBoxRect *rect)
{
	g_free(rect);
}

G_DEFINE_BOXED_TYPE(LfBoxRect, lf_box_rect, lf_box_rect_copy, lf_box_rect_free)

LfBoxOutput *
lf_box_output_new(
	const gchar *name,
	gint         x,
	gint         y,
	gint         width,
	gint         height
){
	LfBoxOutput *self;

	g_return_val_if_fail(name != NULL, NULL);

	self = g_new0(LfBoxOutput, 1);
	self->name = g_strdup(name);
	self->area.x = x;
	self->area.y = y;
	self->area.width = width;
	self->area.height = height;
	return self;
}

LfBoxOutput *
lf_box_output_copy(const LfBoxOutput *output)
{
	LfBoxOutput *copy;

	g_return_val_if_fail(output != NULL, NULL);
	copy = (LfBoxOutput *)g_memdup2(output, sizeof(LfBoxOutput));
	copy->name = g_strdup(output->name);
	return copy;
}

void
lf_box_output_free(LfBoxOutput *output)
{
	if (output == NULL)
		return;
	g_free(output->name);
	g_free(output);
}

G_DEFINE_BOXED_TYPE(LfBoxOutput, lf_box_output, lf_box_output_copy, lf_box_output_free)

LfBoxSlot *
lf_box_slot_copy(const LfBoxSlot *slot)
{
	LfBoxSlot *copy;

	g_return_val_if_fail(slot != NULL, NULL);
	copy = (LfBoxSlot *)g_memdup2(slot, sizeof(LfBoxSlot));
	copy->output = g_strdup(slot->output);
	return copy;
}

void
lf_box_slot_free(LfBoxSlot *slot)
{
	if (slot == NULL)
		return;
	g_free(slot->output);
	g_free(slot);
}

G_DEFINE_BOXED_TYPE(LfBoxSlot, lf_box_slot, lf_box_slot_copy, lf_box_slot_free)

/* ------------------------------------------------------------------ */
/* The layout                                                         */

typedef enum {
	CELLS_FIT,
	CELLS_FIXED
} CellMode;

typedef enum {
	ALIGN_STRETCH,
	ALIGN_CENTER
} Align;

/* one region: the main window's, or one of the others' */
typedef struct {
	guint    output;      /* index into the layout's outputs */
	gdouble  region[4];   /* x, y, width, height: fractions of the area */
	CellMode cells;
	guint    columns;     /* fit: the most per row; fixed: exactly (0 = no limit) */
	guint    rows;        /* fit: the most rows; fixed: exactly */
	Align    align;
	gdouble  aspect;      /* fit without limits: the cell shape aimed at */
	gdouble  scale;
	gint     fps;
} Region;

struct _LfBoxLayout {
	GObject   parent_instance;

	gchar    *name;
	gchar    *description;
	gchar    *origin;
	gboolean  builtin;

	/* match */
	gint      match_width;    /* 0: any */
	gint      match_height;
	gint      aspect_w;       /* "W:H" (0: none) */
	gint      aspect_h;
	gdouble   aspect_min;     /* 0: none */
	gdouble   aspect_max;
	guint     outputs;        /* outputs it spans */
	guint     min_boxes;
	guint     max_boxes;      /* 0: no limit */
	gint      priority;

	gint      gap;
	gint      margin;

	Region    main;
	Region    others[LF_BOX_LAYOUT_MAX_REGIONS];
	guint     n_others;
};

G_DEFINE_FINAL_TYPE(LfBoxLayout, lf_box_layout, G_TYPE_OBJECT)

static void
lf_box_layout_finalize(GObject *object)
{
	LfBoxLayout *self;

	self = LF_BOX_LAYOUT(object);
	g_free(self->name);
	g_free(self->description);
	g_free(self->origin);
	G_OBJECT_CLASS(lf_box_layout_parent_class)->finalize(object);
}

static void
lf_box_layout_class_init(LfBoxLayoutClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_box_layout_finalize;
}

static void
lf_box_layout_init(LfBoxLayout *self)
{
	self->description = g_strdup("");
	self->outputs = 1;
	self->min_boxes = 1;
}

gboolean
lf_box_layout_name_is_valid(const gchar *name)
{
	gsize i;
	gsize length;

	if (name == NULL)
		return FALSE;
	length = strlen(name);
	if (length < 1 || length > 48 || !g_ascii_isalnum(name[0]))
		return FALSE;
	for (i = 0; i < length; i++) {
		if (!g_ascii_isalnum(name[i]) && name[i] != '-' && name[i] != '_' && name[i] != '.')
			return FALSE;
	}
	return TRUE;
}

/* --- parsing helpers --- */

static gboolean
fail(
	GError      **error,
	const gchar  *origin,
	const gchar  *format,
	...
) G_GNUC_PRINTF(3, 4);

static gboolean
fail(
	GError      **error,
	const gchar  *origin,
	const gchar  *format,
	...
){
	g_autofree gchar *message = NULL;
	va_list args;

	va_start(args, format);
	message = g_strdup_vprintf(format, args);
	va_end(args);
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: %s",
	            origin != NULL ? origin : "layout", message);
	return FALSE;
}

/* every key of @map is one of @known */
static gboolean
known_keys(
	YamlMapping          *map,
	const gchar * const  *known,
	const gchar          *where,
	const gchar          *origin,
	GError              **error
){
	guint i;

	for (i = 0; i < yaml_mapping_get_size(map); i++) {
		const gchar *key;

		key = yaml_mapping_get_key(map, i);
		if (key == NULL || !g_strv_contains(known, key))
			return fail(error, origin, "%s: unknown key '%s'", where, key != NULL ? key : "?");
	}
	return TRUE;
}

/* the scalar text of @key in @map, NULL when absent or null */
static const gchar *
scalar_of(
	YamlMapping  *map,
	const gchar  *key,
	gboolean     *bad
){
	YamlNode *node;

	*bad = FALSE;
	if (!yaml_mapping_has_member(map, key))
		return NULL;
	node = yaml_mapping_get_member(map, key);
	if (node == NULL || yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return NULL;
	if (yaml_node_get_node_type(node) != YAML_NODE_SCALAR) {
		*bad = TRUE;
		return NULL;
	}
	return yaml_node_get_scalar(node);
}

static gboolean
parse_double_text(
	const gchar *text,
	gdouble     *out
){
	gchar *end;
	gdouble value;

	if (text == NULL || *text == '\0')
		return FALSE;
	value = g_ascii_strtod(text, &end);
	while (*end == ' ')
		end++;
	if (*end != '\0' || !isfinite(value))
		return FALSE;
	*out = value;
	return TRUE;
}

/* a number in min .. max, @fallback when absent */
static gboolean
get_number(
	YamlMapping  *map,
	const gchar  *key,
	gdouble       min,
	gdouble       max,
	gdouble       fallback,
	gdouble      *out,
	const gchar  *where,
	const gchar  *origin,
	GError      **error
){
	const gchar *text;
	gboolean bad;
	gdouble value;

	text = scalar_of(map, key, &bad);
	if (bad)
		return fail(error, origin, "%s.%s: expected a number", where, key);
	if (text == NULL) {
		*out = fallback;
		return TRUE;
	}
	if (!parse_double_text(text, &value))
		return fail(error, origin, "%s.%s: '%s' is not a number", where, key, text);
	if (value < min || value > max)
		return fail(error, origin, "%s.%s: %g is outside %g .. %g", where, key, value, min, max);
	*out = value;
	return TRUE;
}

/* a whole number in min .. max */
static gboolean
get_int(
	YamlMapping  *map,
	const gchar  *key,
	gint          min,
	gint          max,
	gint          fallback,
	gint         *out,
	const gchar  *where,
	const gchar  *origin,
	GError      **error
){
	gdouble value;

	if (!get_number(map, key, (gdouble)min, (gdouble)max, (gdouble)fallback, &value, where, origin, error))
		return FALSE;
	if (value != floor(value))
		return fail(error, origin, "%s.%s: %g is not a whole number", where, key, value);
	*out = (gint)value;
	return TRUE;
}

/* "W:H" or "WxH" into two positive integers */
static gboolean
parse_pair(
	const gchar *text,
	gchar        separator,
	gint        *a,
	gint        *b
){
	g_auto(GStrv) parts = NULL;
	gchar sep[2];
	gint64 first;
	gint64 second;

	sep[0] = separator;
	sep[1] = '\0';
	parts = g_strsplit(text, sep, -1);
	if (g_strv_length(parts) != 2)
		return FALSE;
	if (!g_ascii_string_to_signed(g_strstrip(parts[0]), 10, 1, 65535, &first, NULL) ||
	    !g_ascii_string_to_signed(g_strstrip(parts[1]), 10, 1, 65535, &second, NULL))
		return FALSE;
	*a = (gint)first;
	*b = (gint)second;
	return TRUE;
}

static gboolean
parse_region(
	YamlMapping  *map,
	Region       *region,
	gboolean      is_main,
	guint         outputs,
	const gchar  *where,
	const gchar  *origin,
	GError      **error
){
	static const gchar * const main_keys[] = {
		"output", "region", "scale", "fps", NULL
	};
	static const gchar * const other_keys[] = {
		"output", "region", "cells", "columns", "rows", "align", "aspect", "scale", "fps", NULL
	};
	YamlSequence *seq;
	const gchar *text;
	gboolean bad;
	gint value;
	guint i;

	if (!known_keys(map, is_main ? main_keys : other_keys, where, origin, error))
		return FALSE;
	if (!get_int(map, "output", 0, LF_BOX_LAYOUT_MAX_OUTPUTS - 1, 0, &value, where, origin, error))
		return FALSE;
	region->output = (guint)value;
	if (region->output + 1 > outputs)
		return fail(error, origin, "%s.output: %u needs match.outputs of at least %u",
		            where, region->output, region->output + 1);

	/* the region: four fractions of the output's usable area */
	if (!yaml_mapping_has_member(map, "region"))
		return fail(error, origin, "%s: 'region' is required ([x, y, width, height])", where);
	seq = yaml_mapping_get_sequence_member(map, "region");
	if (seq == NULL || yaml_sequence_get_length(seq) != 4)
		return fail(error, origin, "%s.region: expected [x, y, width, height]", where);
	for (i = 0; i < 4; i++) {
		YamlNode *element;

		element = yaml_sequence_get_element(seq, i);
		if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_SCALAR ||
		    !parse_double_text(yaml_node_get_scalar(element), &region->region[i]))
			return fail(error, origin, "%s.region[%u]: expected a number", where, i);
		if (region->region[i] < 0.0 || region->region[i] > 1.0)
			return fail(error, origin, "%s.region[%u]: %g is outside 0 .. 1", where, i, region->region[i]);
	}
	if (region->region[2] <= 0.0 || region->region[3] <= 0.0)
		return fail(error, origin, "%s.region: the width and height must be above 0", where);
	if (region->region[0] + region->region[2] > 1.0 + 1e-6 ||
	    region->region[1] + region->region[3] > 1.0 + 1e-6)
		return fail(error, origin, "%s.region: it reaches past the output's edge", where);

	if (!get_number(map, "scale", 0.25, 1.0, is_main ? 1.0 : 0.5, &region->scale, where, origin, error))
		return FALSE;
	if (!get_int(map, "fps", 0, 1000, is_main ? 0 : 30, &region->fps, where, origin, error))
		return FALSE;
	region->cells = CELLS_FIT;
	region->align = ALIGN_STRETCH;
	region->aspect = DEFAULT_CELL_ASPECT;
	if (is_main)
		return TRUE;

	text = scalar_of(map, "cells", &bad);
	if (bad || (text != NULL && strcmp(text, "fit") != 0 && strcmp(text, "fixed") != 0))
		return fail(error, origin, "%s.cells: expected fit or fixed", where);
	if (text != NULL && strcmp(text, "fixed") == 0)
		region->cells = CELLS_FIXED;
	text = scalar_of(map, "align", &bad);
	if (bad || (text != NULL && strcmp(text, "stretch") != 0 && strcmp(text, "center") != 0))
		return fail(error, origin, "%s.align: expected stretch or center", where);
	if (text != NULL && strcmp(text, "center") == 0)
		region->align = ALIGN_CENTER;
	if (!get_int(map, "columns", 0, 16, 0, &value, where, origin, error))
		return FALSE;
	region->columns = (guint)value;
	if (!get_int(map, "rows", 0, 16, 0, &value, where, origin, error))
		return FALSE;
	region->rows = (guint)value;
	if (!get_number(map, "aspect", 0.1, 10.0, DEFAULT_CELL_ASPECT, &region->aspect, where, origin, error))
		return FALSE;
	if (region->cells == CELLS_FIXED && (region->columns == 0 || region->rows == 0))
		return fail(error, origin, "%s: fixed cells need columns and rows", where);
	return TRUE;
}

static gboolean
parse_match(
	LfBoxLayout  *self,
	YamlMapping  *map,
	const gchar  *origin,
	GError      **error
){
	static const gchar * const keys[] = {
		"resolution", "aspect", "aspect-min", "aspect-max", "outputs", "min-boxes", "max-boxes", NULL
	};
	const gchar *text;
	gboolean bad;
	gint value;

	if (!known_keys(map, keys, "match", origin, error))
		return FALSE;
	text = scalar_of(map, "resolution", &bad);
	if (bad || (text != NULL && !parse_pair(text, 'x', &self->match_width, &self->match_height)))
		return fail(error, origin, "match.resolution: expected WIDTHxHEIGHT (2560x1440)");
	text = scalar_of(map, "aspect", &bad);
	if (bad || (text != NULL && !parse_pair(text, ':', &self->aspect_w, &self->aspect_h)))
		return fail(error, origin, "match.aspect: expected W:H (16:9), quoted");
	if (!get_number(map, "aspect-min", 0.1, 10.0, 0.0, &self->aspect_min, "match", origin, error) ||
	    !get_number(map, "aspect-max", 0.1, 10.0, 0.0, &self->aspect_max, "match", origin, error))
		return FALSE;
	if (self->aspect_min > 0.0 && self->aspect_max > 0.0 && self->aspect_min > self->aspect_max)
		return fail(error, origin, "match: aspect-min is above aspect-max");
	if (!get_int(map, "outputs", 1, LF_BOX_LAYOUT_MAX_OUTPUTS, 1, &value, "match", origin, error))
		return FALSE;
	self->outputs = (guint)value;
	if (!get_int(map, "min-boxes", 1, MAX_SOLVE, 1, &value, "match", origin, error))
		return FALSE;
	self->min_boxes = (guint)value;
	if (!get_int(map, "max-boxes", 0, MAX_SOLVE, 0, &value, "match", origin, error))
		return FALSE;
	self->max_boxes = (guint)value;
	if (self->max_boxes != 0 && self->max_boxes < self->min_boxes)
		return fail(error, origin, "match: max-boxes is below min-boxes");
	return TRUE;
}

LfBoxLayout *
lf_box_layout_new_from_yaml(
	const gchar  *text,
	gssize        length,
	const gchar  *origin,
	GError      **error
){
	static const gchar * const keys[] = {
		"name", "description", "match", "priority", "gap", "margin", "main", "others", NULL
	};
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(LfBoxLayout) self = NULL;
	g_autoptr(GError) local = NULL;
	YamlMapping *root;
	YamlNode *node;
	YamlSequence *others;
	const gchar *value;
	gboolean bad;
	guint i;

	g_return_val_if_fail(text != NULL, NULL);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, text, length, &local)) {
		fail(error, origin, "%s", local->message);
		return NULL;
	}
	node = yaml_parser_get_root(parser);
	if (node == NULL || yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		fail(error, origin, "expected a mapping");
		return NULL;
	}
	root = yaml_node_get_mapping(node);
	if (!known_keys(root, keys, "layout", origin, error))
		return NULL;

	self = (LfBoxLayout *)g_object_new(LF_TYPE_BOX_LAYOUT, NULL);
	self->origin = g_strdup(origin);

	/* --- the name and the description --- */
	value = scalar_of(root, "name", &bad);
	if (bad || !lf_box_layout_name_is_valid(value)) {
		fail(error, origin, "name: expected 1 .. 48 letters, digits, '-', '_' or '.'");
		return NULL;
	}
	self->name = g_strdup(value);
	value = scalar_of(root, "description", &bad);
	if (bad) {
		fail(error, origin, "description: expected text");
		return NULL;
	}
	if (value != NULL) {
		g_free(self->description);
		self->description = g_strdup(value);
	}

	/* --- what it matches, its spacing --- */
	if (yaml_mapping_has_member(root, "match")) {
		YamlMapping *match;

		match = yaml_mapping_get_mapping_member(root, "match");
		if (match == NULL) {
			fail(error, origin, "match: expected a mapping");
			return NULL;
		}
		if (!parse_match(self, match, origin, error))
			return NULL;
	}
	if (!get_int(root, "priority", -1000, 1000, 0, &self->priority, "layout", origin, error) ||
	    !get_int(root, "gap", 0, 512, 0, &self->gap, "layout", origin, error) ||
	    !get_int(root, "margin", 0, 512, 0, &self->margin, "layout", origin, error))
		return NULL;

	/* --- the main window's region --- */
	if (!yaml_mapping_has_member(root, "main") || yaml_mapping_get_mapping_member(root, "main") == NULL) {
		fail(error, origin, "main: a mapping with the main window's region is required");
		return NULL;
	}
	if (!parse_region(yaml_mapping_get_mapping_member(root, "main"), &self->main, TRUE,
	                  self->outputs, "main", origin, error))
		return NULL;

	/* --- the others' regions --- */
	if (yaml_mapping_has_member(root, "others")) {
		node = yaml_mapping_get_member(root, "others");
		if (node != NULL && yaml_node_get_node_type(node) != YAML_NODE_NULL &&
		    yaml_node_get_node_type(node) != YAML_NODE_SEQUENCE) {
			fail(error, origin, "others: expected a list of regions");
			return NULL;
		}
		others = yaml_mapping_get_sequence_member(root, "others");
		for (i = 0; others != NULL && i < yaml_sequence_get_length(others); i++) {
			g_autofree gchar *where = NULL;
			YamlNode *element;

			where = g_strdup_printf("others[%u]", i);
			if (i >= LF_BOX_LAYOUT_MAX_REGIONS) {
				fail(error, origin, "others: at most %d regions", LF_BOX_LAYOUT_MAX_REGIONS);
				return NULL;
			}
			element = yaml_sequence_get_element(others, i);
			if (element == NULL || yaml_node_get_node_type(element) != YAML_NODE_MAPPING) {
				fail(error, origin, "%s: expected a mapping", where);
				return NULL;
			}
			if (!parse_region(yaml_node_get_mapping(element), &self->others[i], FALSE,
			                  self->outputs, where, origin, error))
				return NULL;
			self->n_others++;
		}
	}
	return g_steal_pointer(&self);
}

LfBoxLayout *
lf_box_layout_new_from_file(
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;
	gsize length;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_get_contents(path, &text, &length, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	return lf_box_layout_new_from_yaml(text, (gssize)length, path, error);
}

/* --- writing --- */

/* a number as YAML writes it back exactly enough (%.17g, trimmed) */
static void
append_number(
	GString *out,
	gdouble  value
){
	gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

	g_string_append(out, g_ascii_dtostr(buffer, sizeof(buffer), value));
}

/* a double-quoted YAML string */
static void
append_quoted(
	GString     *out,
	const gchar *text
){
	const gchar *p;

	g_string_append_c(out, '"');
	for (p = text; *p != '\0'; p++) {
		if (*p == '"' || *p == '\\')
			g_string_append_c(out, '\\');
		if (*p == '\n') {
			g_string_append(out, "\\n");
			continue;
		}
		g_string_append_c(out, *p);
	}
	g_string_append_c(out, '"');
}

static void
append_region(
	GString      *out,
	const Region *region,
	gboolean      is_main,
	const gchar  *indent
){
	guint i;

	g_string_append_printf(out, "%soutput: %u\n%sregion: [", indent, region->output, indent);
	for (i = 0; i < 4; i++) {
		if (i > 0)
			g_string_append(out, ", ");
		append_number(out, region->region[i]);
	}
	g_string_append_printf(out, "]\n%sscale: ", indent);
	append_number(out, region->scale);
	g_string_append_printf(out, "\n%sfps: %d\n", indent, region->fps);
	if (is_main)
		return;
	g_string_append_printf(out, "%scells: %s\n%scolumns: %u\n%srows: %u\n%salign: %s\n%saspect: ",
	                       indent, region->cells == CELLS_FIXED ? "fixed" : "fit",
	                       indent, region->columns, indent, region->rows,
	                       indent, region->align == ALIGN_CENTER ? "center" : "stretch", indent);
	append_number(out, region->aspect);
	g_string_append_c(out, '\n');
}

gchar *
lf_box_layout_to_yaml(LfBoxLayout *self)
{
	GString *out;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "name: %s\ndescription: ", self->name);
	append_quoted(out, self->description);
	g_string_append(out, "\nmatch:\n");
	if (self->match_width > 0)
		g_string_append_printf(out, "  resolution: %dx%d\n", self->match_width, self->match_height);
	if (self->aspect_w > 0)
		g_string_append_printf(out, "  aspect: \"%d:%d\"\n", self->aspect_w, self->aspect_h);
	if (self->aspect_min > 0.0) {
		g_string_append(out, "  aspect-min: ");
		append_number(out, self->aspect_min);
		g_string_append_c(out, '\n');
	}
	if (self->aspect_max > 0.0) {
		g_string_append(out, "  aspect-max: ");
		append_number(out, self->aspect_max);
		g_string_append_c(out, '\n');
	}
	g_string_append_printf(out, "  outputs: %u\n  min-boxes: %u\n  max-boxes: %u\n",
	                       self->outputs, self->min_boxes, self->max_boxes);
	g_string_append_printf(out, "priority: %d\ngap: %d\nmargin: %d\nmain:\n",
	                       self->priority, self->gap, self->margin);
	append_region(out, &self->main, TRUE, "  ");
	g_string_append(out, self->n_others > 0 ? "others:\n" : "others: []\n");
	for (i = 0; i < self->n_others; i++) {
		g_string_append(out, "  -\n");
		append_region(out, &self->others[i], FALSE, "    ");
	}
	return g_string_free(out, FALSE);
}

static gboolean
same_number(
	gdouble a,
	gdouble b
){
	return fabs(a - b) <= 1e-9;
}

static gboolean
region_equal(
	const Region *a,
	const Region *b
){
	guint i;

	for (i = 0; i < 4; i++) {
		if (!same_number(a->region[i], b->region[i]))
			return FALSE;
	}
	return a->output == b->output && a->cells == b->cells && a->columns == b->columns &&
	       a->rows == b->rows && a->align == b->align && same_number(a->aspect, b->aspect) &&
	       same_number(a->scale, b->scale) && a->fps == b->fps;
}

gboolean
lf_box_layout_equal(
	LfBoxLayout *a,
	LfBoxLayout *b
){
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT(a), FALSE);
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(b), FALSE);

	if (g_strcmp0(a->name, b->name) != 0 || g_strcmp0(a->description, b->description) != 0 ||
	    a->match_width != b->match_width || a->match_height != b->match_height ||
	    a->aspect_w != b->aspect_w || a->aspect_h != b->aspect_h ||
	    !same_number(a->aspect_min, b->aspect_min) || !same_number(a->aspect_max, b->aspect_max) ||
	    a->outputs != b->outputs || a->min_boxes != b->min_boxes || a->max_boxes != b->max_boxes ||
	    a->priority != b->priority || a->gap != b->gap || a->margin != b->margin ||
	    a->n_others != b->n_others || !region_equal(&a->main, &b->main))
		return FALSE;
	for (i = 0; i < a->n_others; i++) {
		if (!region_equal(&a->others[i], &b->others[i]))
			return FALSE;
	}
	return TRUE;
}

/* --- accessors --- */

const gchar *
lf_box_layout_get_name(LfBoxLayout *self)
{
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), NULL);
	return self->name;
}

const gchar *
lf_box_layout_get_description(LfBoxLayout *self)
{
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), NULL);
	return self->description;
}

guint
lf_box_layout_get_outputs_needed(LfBoxLayout *self)
{
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), 1);
	return self->outputs;
}

/* the most boxes a region takes, 0 for no limit */
static guint
region_capacity(const Region *region)
{
	if (region->columns > 0 && region->rows > 0)
		return region->columns * region->rows;
	return 0;
}

guint
lf_box_layout_get_capacity(LfBoxLayout *self)
{
	guint total;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), 0);

	total = 1;
	for (i = 0; i < self->n_others; i++) {
		if (region_capacity(&self->others[i]) == 0)
			return self->max_boxes;
		total += region_capacity(&self->others[i]);
	}
	if (self->max_boxes > 0)
		total = MIN(total, self->max_boxes);
	return total;
}

gboolean
lf_box_layout_get_builtin(LfBoxLayout *self)
{
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), FALSE);
	return self->builtin;
}

const gchar *
lf_box_layout_get_origin(LfBoxLayout *self)
{
	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), NULL);
	return self->origin;
}

/* --- matching --- */

gint
lf_box_layout_match(
	LfBoxLayout       *self,
	const LfBoxOutput *output,
	guint              n_outputs,
	guint              count
){
	gdouble aspect;
	guint capacity;
	gint score;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), -1);
	g_return_val_if_fail(output != NULL, -1);

	/* multi-monitor layouts take over more screens than the player may
	 * want: they are picked by name, never automatically */
	if (self->outputs > 1 || n_outputs < 1)
		return -1;
	if (output->area.width <= 0 || output->area.height <= 0)
		return -1;
	capacity = lf_box_layout_get_capacity(self);
	if (count < self->min_boxes || (capacity > 0 && count > capacity))
		return -1;

	aspect = (gdouble)output->area.width / (gdouble)output->area.height;
	score = 0;
	if (self->match_width > 0) {
		if (output->area.width != self->match_width || output->area.height != self->match_height)
			return -1;
		score += 400;
	}
	if (self->aspect_w > 0) {
		gdouble wanted;

		wanted = (gdouble)self->aspect_w / (gdouble)self->aspect_h;
		if (fabs(aspect - wanted) > wanted * ASPECT_TOLERANCE)
			return -1;
		score += 200;
	}
	if (self->aspect_min > 0.0 || self->aspect_max > 0.0) {
		if ((self->aspect_min > 0.0 && aspect < self->aspect_min) ||
		    (self->aspect_max > 0.0 && aspect > self->aspect_max))
			return -1;
		score += 100;
	}
	return MAX(score + self->priority, 0);
}

/* --- solving --- */

/* one cell before the spacing: the rectangle and the region's output */
typedef struct {
	LfBoxRect           rect;
	const LfBoxOutput  *output;
	const Region       *region;
} Cell;

/* the pixel rectangle of a region on its output */
static void
region_pixels(
	const Region      *region,
	const LfBoxOutput *output,
	LfBoxRect         *out
){
	const LfBoxRect *area;
	gint x2;
	gint y2;

	area = &output->area;
	out->x = area->x + (gint)floor(region->region[0] * (gdouble)area->width + 0.5);
	out->y = area->y + (gint)floor(region->region[1] * (gdouble)area->height + 0.5);
	x2 = area->x + (gint)floor((region->region[0] + region->region[2]) * (gdouble)area->width + 0.5);
	y2 = area->y + (gint)floor((region->region[1] + region->region[3]) * (gdouble)area->height + 0.5);
	out->width = x2 - out->x;
	out->height = y2 - out->y;
}

/* the edge of part @i of @n of a span from @start of @length */
static gint
split_edge(
	gint  start,
	gint  length,
	guint i,
	guint n
){
	return start + (gint)(((gint64)length * (gint64)i) / (gint64)MAX(n, 1));
}

static void
add_cell(
	GArray            *cells,
	gint               x,
	gint               y,
	gint               x2,
	gint               y2,
	const LfBoxOutput *output,
	const Region      *region
){
	Cell cell;

	cell.rect.x = x;
	cell.rect.y = y;
	cell.rect.width = x2 - x;
	cell.rect.height = y2 - y;
	cell.output = output;
	cell.region = region;
	g_array_append_val(cells, cell);
}

/* how many rows a fit region spreads @n boxes over */
static guint
fit_rows(
	const Region    *region,
	const LfBoxRect *pixels,
	guint            n
){
	guint rows;
	guint best;
	gdouble best_cost;

	if (region->columns > 0) {
		rows = (n + region->columns - 1) / region->columns;
		if (region->rows > 0 && rows > region->rows)
			rows = region->rows;
		return MAX(rows, 1);
	}
	/* no column limit: the row count whose cells come closest to the
	 * shape aimed at (16:9 unless the region says otherwise) */
	best = 1;
	best_cost = G_MAXDOUBLE;
	for (rows = 1; rows <= n && (region->rows == 0 || rows <= region->rows); rows++) {
		guint columns;
		gdouble cell_aspect;
		gdouble cost;

		columns = (n + rows - 1) / rows;
		cell_aspect = ((gdouble)pixels->width / (gdouble)columns) /
		              ((gdouble)pixels->height / (gdouble)rows);
		cost = fabs(log(cell_aspect / region->aspect));
		if (cost < best_cost - 1e-9) {
			best_cost = cost;
			best = rows;
		}
	}
	return best;
}

/* the cells of @n boxes in a fit region */
static void
fit_cells(
	GArray            *cells,
	const Region      *region,
	const LfBoxOutput *output,
	guint              n
){
	LfBoxRect pixels;
	guint rows;
	guint columns;
	guint row;
	guint placed;

	region_pixels(region, output, &pixels);
	rows = fit_rows(region, &pixels, n);
	columns = (n + rows - 1) / rows;
	placed = 0;
	for (row = 0; row < rows; row++) {
		guint in_row;
		guint column;
		gint y;
		gint y2;

		/* the boxes spread evenly: the first rows take the remainder */
		in_row = n / rows + (row < n % rows ? 1 : 0);
		y = split_edge(pixels.y, pixels.height, row, rows);
		y2 = split_edge(pixels.y, pixels.height, row + 1, rows);
		for (column = 0; column < in_row; column++) {
			if (region->align == ALIGN_CENTER) {
				gint cell_width;
				gint offset;

				/* cells of the full grid's width, the row centred */
				cell_width = pixels.width / (gint)columns;
				offset = pixels.x + ((gint)(columns - in_row) * cell_width) / 2;
				add_cell(cells, offset + (gint)column * cell_width, y,
				         offset + (gint)(column + 1) * cell_width, y2, output, region);
			} else {
				add_cell(cells, split_edge(pixels.x, pixels.width, column, in_row), y,
				         split_edge(pixels.x, pixels.width, column + 1, in_row), y2, output, region);
			}
		}
		placed += in_row;
	}
	g_assert(placed == n);
}

/* the first @n cells of a fixed region, row by row */
static void
fixed_cells(
	GArray            *cells,
	const Region      *region,
	const LfBoxOutput *output,
	guint              n
){
	LfBoxRect pixels;
	guint i;

	region_pixels(region, output, &pixels);
	for (i = 0; i < n; i++) {
		guint row;
		guint column;

		row = i / region->columns;
		column = i % region->columns;
		add_cell(cells, split_edge(pixels.x, pixels.width, column, region->columns),
		         split_edge(pixels.y, pixels.height, row, region->rows),
		         split_edge(pixels.x, pixels.width, column + 1, region->columns),
		         split_edge(pixels.y, pixels.height, row + 1, region->rows), output, region);
	}
}

/* the gap and the margin: an edge on the output's edge keeps the margin
 * from it, an inner edge half the gap (the neighbour takes the other half) */
static void
space_cell(
	const Cell *cell,
	gint        gap,
	gint        margin,
	LfBoxRect  *out
){
	const LfBoxRect *area;
	gint left;
	gint right;
	gint top;
	gint bottom;

	area = &cell->output->area;
	left = cell->rect.x <= area->x ? margin : gap / 2;
	top = cell->rect.y <= area->y ? margin : gap / 2;
	right = cell->rect.x + cell->rect.width >= area->x + area->width ? margin : gap - gap / 2;
	bottom = cell->rect.y + cell->rect.height >= area->y + area->height ? margin : gap - gap / 2;
	out->x = cell->rect.x + left;
	out->y = cell->rect.y + top;
	out->width = cell->rect.width - left - right;
	out->height = cell->rect.height - top - bottom;
}

GPtrArray *
lf_box_layout_solve(
	LfBoxLayout  *self,
	GPtrArray    *outputs,
	guint         count,
	GError      **error
){
	g_autoptr(GPtrArray) slots = NULL;
	g_autoptr(GArray) cells = NULL;
	guint remaining;
	guint capacity;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT(self), NULL);
	g_return_val_if_fail(outputs != NULL, NULL);

	/* --- what is asked fits the layout --- */
	if (outputs->len < self->outputs) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "layout %s needs %u outputs, %u connected", self->name, self->outputs, outputs->len);
		return NULL;
	}
	capacity = lf_box_layout_get_capacity(self);
	if (count < 1 || count > MAX_SOLVE || (capacity > 0 && count > capacity)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "layout %s holds %u boxes, not %u", self->name, capacity, count);
		return NULL;
	}
	if (count > 1 && self->n_others == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "layout %s has room for the main window only", self->name);
		return NULL;
	}

	/* --- the cells: the main one, then the others region by region --- */
	cells = g_array_new(FALSE, FALSE, sizeof(Cell));
	{
		LfBoxRect pixels;
		const LfBoxOutput *output;

		output = (const LfBoxOutput *)g_ptr_array_index(outputs, self->main.output);
		region_pixels(&self->main, output, &pixels);
		add_cell(cells, pixels.x, pixels.y, pixels.x + pixels.width, pixels.y + pixels.height,
		         output, &self->main);
	}
	remaining = count - 1;
	for (i = 0; i < self->n_others && remaining > 0; i++) {
		const Region *region;
		const LfBoxOutput *output;
		guint take;

		region = &self->others[i];
		output = (const LfBoxOutput *)g_ptr_array_index(outputs, region->output);
		/* the last region without a limit takes everything left */
		take = region_capacity(region) > 0 ? MIN(remaining, region_capacity(region)) : remaining;
		if (region->cells == CELLS_FIXED)
			fixed_cells(cells, region, output, take);
		else
			fit_cells(cells, region, output, take);
		remaining -= take;
	}
	if (remaining > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "layout %s has no room for %u more boxes", self->name, remaining);
		return NULL;
	}

	/* --- the slots: the cells less their spacing --- */
	slots = g_ptr_array_new_with_free_func((GDestroyNotify)lf_box_slot_free);
	for (i = 0; i < cells->len; i++) {
		const Cell *cell;
		LfBoxSlot *slot;

		cell = &g_array_index(cells, Cell, i);
		slot = g_new0(LfBoxSlot, 1);
		slot->index = i;
		slot->output = g_strdup(cell->output->name);
		space_cell(cell, self->gap, self->margin, &slot->frame);
		slot->scale = cell->region->scale;
		slot->fps = cell->region->fps;
		g_ptr_array_add(slots, slot);
		if (slot->frame.width < MIN_WINDOW || slot->frame.height < MIN_WINDOW) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "layout %s: box %u would be %d x %d on %s", self->name, i + 1,
			            slot->frame.width, slot->frame.height, slot->output);
			return NULL;
		}
	}
	return g_steal_pointer(&slots);
}

/* ------------------------------------------------------------------ */
/* The built-ins                                                      */

typedef struct {
	const gchar *name;
	const gchar *yaml;
} Builtin;

static const Builtin builtins[] = {
	{ "tall-16x18",
	  "name: tall-16x18\n"
	  "description: \"A 16:18 monitor (2560x2880): the main window on the bottom half, the others "
	  "on the top half in 1 to 3 rows of up to 3 (10 boxes: the main one and a 3x3 grid)\"\n"
	  "match: { aspect: \"16:18\", outputs: 1, max-boxes: 10 }\n"
	  "gap: 4\n"
	  "main: { region: [0, 0.5, 1, 0.5], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { region: [0, 0, 1, 0.5], cells: fit, columns: 3, rows: 3, scale: 0.5, fps: 30 }\n" },
	{ "wide-16x9",
	  "name: wide-16x9\n"
	  "description: \"A 16:9 or 16:10 monitor (2560x1440, 1920x1080, 3840x2160): the main window "
	  "takes the top left four fifths, up to 4 others in a column on the right and 5 in a row "
	  "along the bottom\"\n"
	  "match: { aspect-min: 1.5, aspect-max: 1.9, outputs: 1 }\n"
	  "gap: 4\n"
	  "main: { region: [0, 0, 0.8, 0.8], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { region: [0.8, 0, 0.2, 0.8], cells: fixed, columns: 1, rows: 4, scale: 0.5, fps: 30 }\n"
	  "  - { region: [0, 0.8, 1, 0.2], cells: fixed, columns: 5, rows: 1, scale: 0.5, fps: 30 }\n" },
	{ "ultrawide-21x9",
	  "name: ultrawide-21x9\n"
	  "description: \"A 21:9 monitor (3440x1440, 2560x1080): the main window on the left three "
	  "quarters, the others two abreast on the right\"\n"
	  "match: { aspect-min: 2.2, aspect-max: 2.6, outputs: 1 }\n"
	  "gap: 4\n"
	  "main: { region: [0, 0, 0.75, 1], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { region: [0.75, 0, 0.25, 1], cells: fit, columns: 2, scale: 0.5, fps: 30 }\n" },
	{ "superwide-32x9",
	  "name: superwide-32x9\n"
	  "description: \"A 32:9 monitor (5120x1440, 3840x1080): the main window on the left half, "
	  "the others in up to 3 rows of 3 on the right half\"\n"
	  "match: { aspect-min: 3.2, aspect-max: 3.9, outputs: 1 }\n"
	  "gap: 4\n"
	  "main: { region: [0, 0, 0.5, 1], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { region: [0.5, 0, 0.5, 1], cells: fit, columns: 3, scale: 0.5, fps: 30 }\n" },
	{ "dual-monitor",
	  "name: dual-monitor\n"
	  "description: \"Two monitors: the main window fills the first (the focused one), the "
	  "others share the second in a grid of up to 3 columns; chosen by name only\"\n"
	  "match: { outputs: 2 }\n"
	  "gap: 4\n"
	  "main: { output: 0, region: [0, 0, 1, 1], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { output: 1, region: [0, 0, 1, 1], cells: fit, columns: 3, scale: 0.5, fps: 30 }\n" },
	{ "fallback",
	  "name: fallback\n"
	  "description: \"Any monitor: the main window on the left three fifths, the others in a "
	  "grid on the rest\"\n"
	  "match: { outputs: 1 }\n"
	  "priority: -10\n"
	  "gap: 4\n"
	  "main: { region: [0, 0, 0.6, 1], scale: 1.0, fps: 0 }\n"
	  "others:\n"
	  "  - { region: [0.6, 0, 0.4, 1], cells: fit, scale: 0.5, fps: 30 }\n" }
};

const gchar *
lf_box_layout_builtin_source(const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(builtins); i++) {
		if (g_strcmp0(builtins[i].name, name) == 0)
			return builtins[i].yaml;
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* LfBoxLayoutSet                                                     */

struct _LfBoxLayoutSet {
	GObject     parent_instance;
	GHashTable *layouts;   /* name -> LfBoxLayout (owned) */
};

G_DEFINE_FINAL_TYPE(LfBoxLayoutSet, lf_box_layout_set, G_TYPE_OBJECT)

static void
lf_box_layout_set_finalize(GObject *object)
{
	g_hash_table_unref(LF_BOX_LAYOUT_SET(object)->layouts);
	G_OBJECT_CLASS(lf_box_layout_set_parent_class)->finalize(object);
}

static void
lf_box_layout_set_class_init(LfBoxLayoutSetClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_box_layout_set_finalize;
}

static void
lf_box_layout_set_init(LfBoxLayoutSet *self)
{
	self->layouts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
}

LfBoxLayoutSet *
lf_box_layout_set_new(void)
{
	LfBoxLayoutSet *self;
	guint i;

	self = (LfBoxLayoutSet *)g_object_new(LF_TYPE_BOX_LAYOUT_SET, NULL);
	for (i = 0; i < G_N_ELEMENTS(builtins); i++) {
		g_autoptr(LfBoxLayout) layout = NULL;
		g_autoptr(GError) error = NULL;

		layout = lf_box_layout_new_from_yaml(builtins[i].yaml, -1, NULL, &error);
		if (layout == NULL) {
			/* a programming error: the built-ins are tested */
			g_critical("built-in layout %s: %s", builtins[i].name, error->message);
			continue;
		}
		layout->builtin = TRUE;
		lf_box_layout_set_add(self, layout);
	}
	return self;
}

void
lf_box_layout_set_add(
	LfBoxLayoutSet *self,
	LfBoxLayout    *layout
){
	g_return_if_fail(LF_IS_BOX_LAYOUT_SET(self));
	g_return_if_fail(LF_IS_BOX_LAYOUT(layout));
	g_hash_table_replace(self->layouts, g_strdup(layout->name), g_object_ref(layout));
}

gint
lf_box_layout_set_load_directory(
	LfBoxLayoutSet  *self,
	const gchar     *directory,
	GError         **error
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GError) local = NULL;
	const gchar *entry;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT_SET(self), -1);
	g_return_val_if_fail(directory != NULL, -1);

	if (!g_file_test(directory, G_FILE_TEST_IS_DIR))
		return 0;
	dir = g_dir_open(directory, 0, &local);
	if (dir == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", directory, local->message);
		return -1;
	}
	/* sorted, so two files of one name resolve the same way every time */
	names = g_ptr_array_new_with_free_func(g_free);
	while ((entry = g_dir_read_name(dir)) != NULL) {
		if (g_str_has_suffix(entry, ".yaml"))
			g_ptr_array_add(names, g_strdup(entry));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);

	/* --- read and check them all before adding any --- */
	staged = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *path = NULL;
		LfBoxLayout *layout;

		path = g_build_filename(directory, (const gchar *)g_ptr_array_index(names, i), NULL);
		layout = lf_box_layout_new_from_file(path, error);
		if (layout == NULL)
			return -1;
		g_ptr_array_add(staged, layout);
	}
	for (i = 0; i < staged->len; i++)
		lf_box_layout_set_add(self, LF_BOX_LAYOUT(g_ptr_array_index(staged, i)));
	return (gint)staged->len;
}

LfBoxLayout *
lf_box_layout_set_lookup(
	LfBoxLayoutSet *self,
	const gchar    *name
){
	g_return_val_if_fail(LF_IS_BOX_LAYOUT_SET(self), NULL);
	if (name == NULL)
		return NULL;
	return (LfBoxLayout *)g_hash_table_lookup(self->layouts, name);
}

/* sorts names through pointers to the strings */
static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GStrv
lf_box_layout_set_list_names(LfBoxLayoutSet *self)
{
	g_autofree gpointer *keys = NULL;
	GStrvBuilder *builder;
	GStrv names;
	guint length;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT_SET(self), NULL);

	keys = g_hash_table_get_keys_as_array(self->layouts, &length);
	builder = g_strv_builder_new();
	for (i = 0; i < length; i++)
		g_strv_builder_add(builder, (const gchar *)keys[i]);
	names = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	qsort(names, g_strv_length(names), sizeof(gchar *), compare_names);
	return names;
}

LfBoxLayout *
lf_box_layout_set_select(
	LfBoxLayoutSet    *self,
	const LfBoxOutput *output,
	guint              n_outputs,
	guint              count
){
	g_auto(GStrv) names = NULL;
	LfBoxLayout *best;
	gint best_score;
	guint i;

	g_return_val_if_fail(LF_IS_BOX_LAYOUT_SET(self), NULL);
	g_return_val_if_fail(output != NULL, NULL);

	names = lf_box_layout_set_list_names(self);
	best = NULL;
	best_score = -1;
	for (i = 0; names[i] != NULL; i++) {
		LfBoxLayout *layout;
		gint score;

		layout = lf_box_layout_set_lookup(self, names[i]);
		score = lf_box_layout_match(layout, output, n_outputs, count);
		if (score < 0)
			continue;
		/* the user's layout wins a tie with a built-in; the earlier name
		 * any other tie (names are visited in order) */
		if (score > best_score ||
		    (score == best_score && best != NULL && best->builtin && !layout->builtin)) {
			best = layout;
			best_score = score;
		}
	}
	return best;
}
