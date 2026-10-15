/*
 * lf-test-items.c - synthetic item templates and table data (U3.4)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "lf-test-items.h"
#include "items/lf-items-private.h"

#include <yaml-glib.h>
#include <string.h>

static gchar names[LF_TI_TEMPLATE_COUNT][16];

const gchar *
lf_ti_template_name(guint index)
{
	g_assert_cmpuint(index, <, LF_TI_TEMPLATE_COUNT);
	g_snprintf(names[index], sizeof(names[index]), "TestItem%03u", index);
	return names[index];
}

/* variants of the armor and clothing templates the tests use */
static guint8
variants_of(guint index)
{
	switch (index) {
	case 102: return 5;   /* cuirass */
	case 103: return 2;   /* gauntlets */
	case 104: return 7;   /* greaves */
	case 105:
	case 106: return 5;   /* pauldrons */
	case 107: return 4;   /* helm */
	case 108: return 3;   /* boots */
	case 277: return 4;   /* book */
	default:
		break;
	}
	if (index >= 141 && index <= 216)
		return 3;         /* clothing */
	return 0;
}

LfItemTemplate *
lf_ti_templates(void)
{
	LfItemTemplate *templates;
	guint i;

	templates = g_new0(LfItemTemplate, LF_TI_TEMPLATE_COUNT);
	for (i = 0; i < LF_TI_TEMPLATE_COUNT; i++) {
		LfItemTemplate *t;

		t = &templates[i];
		t->index = (gint)i;
		t->name = g_strdup(lf_ti_template_name(i));
		t->base_weight = 1.0 + (gdouble)(i % 4) / 4.0;
		t->hit_points = 100;
		t->base_price = 10 + (gint)i;
		t->variants = variants_of(i);
		t->is_ingredient = i >= 8 && i <= 77;
		t->player_texture_archive = (gint)(i / 64) + 200;
		t->player_texture_record = (gint)(i % 64);
		t->world_texture_archive = 205;
		t->world_texture_record = (gint)(i % 64);
		t->file_offset = (gint64)i * LF_ITEMS_FILE_RECORD_SIZE;
	}
	return templates;
}

void
lf_ti_templates_free(LfItemTemplate *templates)
{
	guint i;

	if (templates == NULL)
		return;
	for (i = 0; i < LF_TI_TEMPLATE_COUNT; i++)
		g_free(templates[i].name);
	g_free(templates);
}

/* a YAML scalar as LfTables types it: integer, float, boolean or string */
static GVariant *
scalar_to_variant(const gchar *text)
{
	gint64 integer;
	gdouble number;
	gchar *end;

	if (text == NULL)
		return g_variant_new_maybe(G_VARIANT_TYPE_VARIANT, NULL);
	if (g_ascii_string_to_signed(text, 10, G_MININT64, G_MAXINT64, &integer, NULL))
		return g_variant_new_int64(integer);
	if (g_strcmp0(text, "true") == 0)
		return g_variant_new_boolean(TRUE);
	if (g_strcmp0(text, "false") == 0)
		return g_variant_new_boolean(FALSE);
	number = g_ascii_strtod(text, &end);
	if (text[0] != '\0' && end != text && *end == '\0')
		return g_variant_new_double(number);
	return g_variant_new_string(text);
}

/* converts a node tree (floating result) */
static GVariant *
node_to_variant(YamlNode *node)
{
	GVariantBuilder builder;
	YamlMapping *mapping;
	YamlSequence *sequence;
	guint n;
	guint i;

	switch (yaml_node_get_node_type(node)) {
	case YAML_NODE_MAPPING:
		mapping = yaml_node_get_mapping(node);
		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		n = yaml_mapping_get_size(mapping);
		for (i = 0; i < n; i++) {
			const gchar *key;

			key = yaml_mapping_get_key(mapping, i);
			g_variant_builder_add(&builder, "{sv}", key,
			                      node_to_variant(yaml_mapping_get_member(mapping, key)));
		}
		return g_variant_builder_end(&builder);
	case YAML_NODE_SEQUENCE:
		sequence = yaml_node_get_sequence(node);
		g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
		n = yaml_sequence_get_length(sequence);
		for (i = 0; i < n; i++)
			g_variant_builder_add(&builder, "v",
			                      node_to_variant(yaml_sequence_get_element(sequence, i)));
		return g_variant_builder_end(&builder);
	case YAML_NODE_SCALAR:
		return scalar_to_variant(yaml_node_get_scalar(node));
	case YAML_NODE_NULL:
	default:
		return g_variant_new_maybe(G_VARIANT_TYPE_VARIANT, NULL);
	}
}

GVariant *
lf_ti_yaml_data(const gchar *text)
{
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	YamlNode *root;
	YamlNode *data;

	parser = yaml_parser_new();
	g_assert_true(yaml_parser_load_from_data(parser, text, -1, &error));
	g_assert_no_error(error);
	root = yaml_parser_get_root(parser);
	g_assert_nonnull(root);
	g_assert_cmpint(yaml_node_get_node_type(root), ==, YAML_NODE_MAPPING);
	data = yaml_mapping_get_member(yaml_node_get_mapping(root), "data");
	g_assert_nonnull(data);
	return g_variant_ref_sink(node_to_variant(data));
}

GVariant *
lf_ti_table_data(const gchar *name)
{
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) error = NULL;

	file = g_strdup_printf("%s.yaml", name);
	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "tables", file, NULL);
	g_assert_true(g_file_get_contents(path, &text, NULL, &error));
	g_assert_no_error(error);
	return lf_ti_yaml_data(text);
}

LfItemTemplateTable *
lf_ti_template_table(void)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	LfItemTemplate *templates;
	LfItemTemplateTable *table;

	templates = lf_ti_templates();
	data = lf_ti_table_data("item-groups");
	table = lf_item_template_table_new_from_data(NULL, templates, LF_TI_TEMPLATE_COUNT, data, &error);
	g_assert_no_error(error);
	g_assert_nonnull(table);
	lf_ti_templates_free(templates);
	return table;
}

LfLootGenerator *
lf_ti_loot_generator(LfItemTemplateTable *templates)
{
	g_autoptr(GVariant) data = NULL;
	g_autoptr(GError) error = NULL;
	LfLootGenerator *generator;

	data = lf_ti_table_data("loot");
	generator = lf_loot_generator_new_from_data(templates, data, &error);
	g_assert_no_error(error);
	g_assert_nonnull(generator);
	return generator;
}
