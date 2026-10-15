/*
 * lf-tables.c - provenance-tagged numeric tables
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.2 (rules).  Each data/tables/NAME.yaml is parsed with libyaml's
 * document API (not yaml-glib: its parser drops the scalar style, and
 * a quoted "12" must stay a string) and converted to a GVariant tree:
 * mappings a{sv}, sequences av, plain scalars resolved with the YAML
 * 1.2 core schema (null, bool, int, float, else string), quoted and
 * block scalars always strings.  See docs/rules/tables.org.
 */

#include "librefall.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <yaml.h>

/* data/tables, embedded by rules.mk: lf_embedded_tables[] */
#include "lf-tables-data.h"

/* nesting limit: tables are shallow, anything deeper is an error */
#define TABLE_MAX_DEPTH (32)

/*
 * Longest string accepted inside `data`: tables hold identifiers
 * (nicks, loot keys, hex digests), never sentences from the game.
 */
#define TABLE_MAX_DATA_STRING (80)

struct _LfTables {
	GObject     parent_instance;

	GHashTable *tables;   /* name -> GVariant data (owned) */
	GHashTable *sources;  /* name -> provenance.source (owned) */
};

G_DEFINE_FINAL_TYPE(LfTables, lf_tables, G_TYPE_OBJECT)

/* one parsed table waiting to be applied */
typedef struct {
	gchar    *name;
	gchar    *source;
	GVariant *data;
} ParsedTable;

static void
parsed_table_free(ParsedTable *table)
{
	if (table == NULL)
		return;
	g_free(table->name);
	g_free(table->source);
	g_clear_pointer(&table->data, g_variant_unref);
	g_free(table);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(ParsedTable, parsed_table_free)

static void
lf_tables_finalize(GObject *object)
{
	LfTables *self;

	self = LF_TABLES(object);
	g_hash_table_unref(self->tables);
	g_hash_table_unref(self->sources);
	G_OBJECT_CLASS(lf_tables_parent_class)->finalize(object);
}

static void
lf_tables_class_init(LfTablesClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_tables_finalize;
}

static void
lf_tables_init(LfTables *self)
{
	self->tables = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
	                                     (GDestroyNotify)g_variant_unref);
	self->sources = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
}

LfTables *
lf_tables_new(void)
{
	return (LfTables *)g_object_new(LF_TYPE_TABLES, NULL);
}

/* --- scalar resolution (YAML 1.2 core schema) --- */

/* [-+]?[0-9]+, 0x[0-9a-fA-F]+, 0o[0-7]+ into @out; FALSE when not an int */
static gboolean
parse_int(
	const gchar *text,
	gint64      *out,
	gboolean    *overflow
){
	const gchar *p;
	gchar *end;
	gint base;
	gboolean negative;
	guint64 magnitude;

	*overflow = FALSE;
	p = text;
	negative = FALSE;
	base = 10;
	if (g_str_has_prefix(p, "0x")) {
		base = 16;
		p += 2;
	} else if (g_str_has_prefix(p, "0o")) {
		base = 8;
		p += 2;
	} else if (*p == '-' || *p == '+') {
		negative = (*p == '-');
		p++;
	}
	if (*p == '\0')
		return FALSE;
	/* every remaining character must be a digit of the base */
	for (end = (gchar *)p; *end != '\0'; end++) {
		if (base == 16 && !g_ascii_isxdigit(*end))
			return FALSE;
		if (base == 10 && !g_ascii_isdigit(*end))
			return FALSE;
		if (base == 8 && (*end < '0' || *end > '7'))
			return FALSE;
	}
	errno = 0;
	magnitude = g_ascii_strtoull(p, &end, (guint)base);
	if (errno == ERANGE || *end != '\0') {
		*overflow = TRUE;
		return TRUE;
	}
	if (negative) {
		if (magnitude > (guint64)G_MAXINT64 + 1) {
			*overflow = TRUE;
			return TRUE;
		}
		*out = magnitude == (guint64)G_MAXINT64 + 1 ? G_MININT64 : -(gint64)magnitude;
	} else {
		if (magnitude > (guint64)G_MAXINT64) {
			*overflow = TRUE;
			return TRUE;
		}
		*out = (gint64)magnitude;
	}
	return TRUE;
}

/* [-+]?(\.[0-9]+|[0-9]+(\.[0-9]*)?)([eE][-+]?[0-9]+)? and .inf/.nan */
static gboolean
parse_float(
	const gchar *text,
	gdouble     *out
){
	const gchar *p;
	gboolean digits;
	gchar *end;

	if (g_strcmp0(text, ".inf") == 0 || g_strcmp0(text, "+.inf") == 0 ||
	    g_strcmp0(text, ".Inf") == 0 || g_strcmp0(text, ".INF") == 0) {
		*out = HUGE_VAL;
		return TRUE;
	}
	if (g_strcmp0(text, "-.inf") == 0 || g_strcmp0(text, "-.Inf") == 0 ||
	    g_strcmp0(text, "-.INF") == 0) {
		*out = -HUGE_VAL;
		return TRUE;
	}
	if (g_strcmp0(text, ".nan") == 0 || g_strcmp0(text, ".NaN") == 0 ||
	    g_strcmp0(text, ".NAN") == 0) {
		*out = NAN;
		return TRUE;
	}

	/* validate the shape first: g_ascii_strtod accepts more (hex, "inf") */
	p = text;
	digits = FALSE;
	if (*p == '-' || *p == '+')
		p++;
	while (g_ascii_isdigit(*p)) {
		p++;
		digits = TRUE;
	}
	if (*p == '.') {
		p++;
		while (g_ascii_isdigit(*p)) {
			p++;
			digits = TRUE;
		}
	}
	if (!digits)
		return FALSE;
	if (*p == 'e' || *p == 'E') {
		p++;
		if (*p == '-' || *p == '+')
			p++;
		if (!g_ascii_isdigit(*p))
			return FALSE;
		while (g_ascii_isdigit(*p))
			p++;
	}
	if (*p != '\0')
		return FALSE;
	*out = g_ascii_strtod(text, &end);
	return *end == '\0';
}

/* a GVariant for one scalar; strings in `data` are length-checked */
static GVariant *
scalar_to_variant(
	yaml_node_t  *node,
	gboolean      in_data,
	GError      **error
){
	const gchar *text;
	gint64 int_value;
	gdouble double_value;
	gboolean overflow;

	text = (const gchar *)node->data.scalar.value;

	/*
	 * Only the style decides: libyaml's document API gives every
	 * untagged scalar the default !!str tag, so tags cannot tell a
	 * plain 12 from an explicit one.  Quote a value to keep it a string.
	 */
	if (node->data.scalar.style == YAML_PLAIN_SCALAR_STYLE) {
		if (*text == '\0' || strcmp(text, "~") == 0 || strcmp(text, "null") == 0 ||
		    strcmp(text, "Null") == 0 || strcmp(text, "NULL") == 0)
			return g_variant_new_maybe(G_VARIANT_TYPE_VARIANT, NULL);
		if (strcmp(text, "true") == 0 || strcmp(text, "True") == 0 ||
		    strcmp(text, "TRUE") == 0)
			return g_variant_new_boolean(TRUE);
		if (strcmp(text, "false") == 0 || strcmp(text, "False") == 0 ||
		    strcmp(text, "FALSE") == 0)
			return g_variant_new_boolean(FALSE);
		if (parse_int(text, &int_value, &overflow)) {
			if (overflow) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %lu: integer %s does not fit in 64 bits",
				            (gulong)node->start_mark.line + 1, text);
				return NULL;
			}
			return g_variant_new_int64(int_value);
		}
		if (parse_float(text, &double_value))
			return g_variant_new_double(double_value);
	}

	if (!g_utf8_validate(text, -1, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %lu: string is not UTF-8",
		            (gulong)node->start_mark.line + 1);
		return NULL;
	}
	if (in_data && (strlen(text) > TABLE_MAX_DATA_STRING || strchr(text, '\n') != NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %lu: strings in data are identifiers (one line, at most %d bytes); "
		            "tables never hold prose",
		            (gulong)node->start_mark.line + 1, TABLE_MAX_DATA_STRING);
		return NULL;
	}
	return g_variant_new_string(text);
}

/*
 * Converts @node (and everything below) to a floating GVariant.
 * @in_data says whether the node is below the top-level `data` key,
 * where the string rule applies.
 */
static GVariant *
node_to_variant(
	yaml_document_t  *doc,
	yaml_node_t      *node,
	gboolean          in_data,
	guint             depth,
	GError          **error
){
	GVariantBuilder builder;
	g_autoptr(GHashTable) seen = NULL;
	yaml_node_item_t *item;
	yaml_node_pair_t *pair;

	if (node == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "dangling YAML node");
		return NULL;
	}
	if (depth > TABLE_MAX_DEPTH) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "line %lu: nested deeper than %d levels",
		            (gulong)node->start_mark.line + 1, TABLE_MAX_DEPTH);
		return NULL;
	}

	switch (node->type) {
	case YAML_SCALAR_NODE:
		return scalar_to_variant(node, in_data, error);

	case YAML_SEQUENCE_NODE:
		g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
		for (item = node->data.sequence.items.start;
		     item < node->data.sequence.items.top; item++) {
			GVariant *child;

			child = node_to_variant(doc, yaml_document_get_node(doc, *item),
			                        in_data, depth + 1, error);
			if (child == NULL) {
				g_variant_builder_clear(&builder);
				return NULL;
			}
			g_variant_builder_add(&builder, "v", child);
		}
		return g_variant_builder_end(&builder);

	case YAML_MAPPING_NODE:
		/* keys are scalars and unique; order is kept */
		seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
		for (pair = node->data.mapping.pairs.start;
		     pair < node->data.mapping.pairs.top; pair++) {
			yaml_node_t *key;
			const gchar *key_text;
			GVariant *child;

			key = yaml_document_get_node(doc, pair->key);
			if (key == NULL || key->type != YAML_SCALAR_NODE) {
				g_variant_builder_clear(&builder);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %lu: mapping keys must be scalars",
				            (gulong)node->start_mark.line + 1);
				return NULL;
			}
			key_text = (const gchar *)key->data.scalar.value;
			if (*key_text == '\0' || strchr(key_text, '/') != NULL ||
			    !g_utf8_validate(key_text, -1, NULL)) {
				g_variant_builder_clear(&builder);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %lu: key \"%s\" is empty, not UTF-8 or contains '/'",
				            (gulong)key->start_mark.line + 1, key_text);
				return NULL;
			}
			if (g_hash_table_contains(seen, key_text)) {
				g_variant_builder_clear(&builder);
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "line %lu: duplicate key \"%s\"",
				            (gulong)key->start_mark.line + 1, key_text);
				return NULL;
			}
			g_hash_table_add(seen, g_strdup(key_text));
			child = node_to_variant(doc, yaml_document_get_node(doc, pair->value),
			                        in_data || (depth == 0 && strcmp(key_text, "data") == 0),
			                        depth + 1, error);
			if (child == NULL) {
				g_variant_builder_clear(&builder);
				return NULL;
			}
			g_variant_builder_add(&builder, "{sv}", key_text, child);
		}
		return g_variant_builder_end(&builder);

	case YAML_NO_NODE:
	default:
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "empty YAML node");
		return NULL;
	}
}

/* table names: what a file name may be, [a-z0-9-]+ */
static gboolean
valid_table_name(const gchar *name)
{
	const gchar *p;

	if (name == NULL || *name == '\0')
		return FALSE;
	for (p = name; *p != '\0'; p++) {
		if (!g_ascii_islower(*p) && !g_ascii_isdigit(*p) && *p != '-')
			return FALSE;
	}
	return TRUE;
}

/* a non-empty string member of @dict, or NULL */
static gchar *
dict_string(
	GVariant    *dict,
	const gchar *key
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_lookup_value(dict, key, G_VARIANT_TYPE_STRING);
	if (value == NULL || *g_variant_get_string(value, NULL) == '\0')
		return NULL;
	return g_variant_dup_string(value, NULL);
}

/*
 * Parses and validates one table without touching any LfTables: the
 * document must be a mapping of exactly `provenance` (with non-empty
 * `source` and `license`, optional `notes`) and `data`.
 */
static ParsedTable *
parse_table(
	const gchar  *name,
	const gchar  *yaml,
	gsize         length,
	GError      **error
){
	yaml_parser_t parser;
	yaml_document_t doc;
	yaml_node_t *root;
	g_autoptr(GVariant) tree = NULL;
	g_autoptr(GVariant) provenance = NULL;
	g_autoptr(GVariant) data = NULL;
	g_autoptr(ParsedTable) table = NULL;
	g_autofree gchar *source = NULL;
	g_autofree gchar *license = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *value;
	GError *local_error;

	if (!valid_table_name(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table name \"%s\" must match [a-z0-9-]+", name != NULL ? name : "");
		return NULL;
	}

	/* 1. libyaml: one document */
	if (!yaml_parser_initialize(&parser)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: cannot initialise the YAML parser", name);
		return NULL;
	}
	yaml_parser_set_input_string(&parser, (const guchar *)yaml, length);
	if (!yaml_parser_load(&parser, &doc)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: YAML error at line %lu: %s", name,
		            (gulong)parser.problem_mark.line + 1,
		            parser.problem != NULL ? parser.problem : "unknown");
		yaml_parser_delete(&parser);
		return NULL;
	}
	yaml_parser_delete(&parser);

	/* 2. GVariant tree */
	root = yaml_document_get_root_node(&doc);
	if (root == NULL || root->type != YAML_MAPPING_NODE) {
		yaml_document_delete(&doc);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: the document must be a mapping", name);
		return NULL;
	}
	local_error = NULL;
	tree = node_to_variant(&doc, root, FALSE, 0, &local_error);
	yaml_document_delete(&doc);
	if (tree == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: %s", name, local_error->message);
		g_error_free(local_error);
		return NULL;
	}
	g_variant_ref_sink(tree);

	/* 3. structure: only provenance and data at the top */
	g_variant_iter_init(&iter, tree);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		gboolean known;

		known = strcmp(key, "provenance") == 0 || strcmp(key, "data") == 0;
		g_variant_unref(value);
		if (!known) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "table %s: unknown top-level key \"%s\" (only provenance and data)",
			            name, key);
			return NULL;
		}
	}
	provenance = g_variant_lookup_value(tree, "provenance", G_VARIANT_TYPE_VARDICT);
	if (provenance == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: missing provenance mapping", name);
		return NULL;
	}
	source = dict_string(provenance, "source");
	license = dict_string(provenance, "license");
	if (source == NULL || license == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: provenance.source and provenance.license are mandatory strings",
		            name);
		return NULL;
	}
	g_variant_iter_init(&iter, provenance);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		gboolean known;

		known = (strcmp(key, "source") == 0 || strcmp(key, "license") == 0 ||
		         strcmp(key, "notes") == 0) &&
		        g_variant_is_of_type(value, G_VARIANT_TYPE_STRING);
		g_variant_unref(value);
		if (!known) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "table %s: provenance.%s is unknown or not a string", name, key);
			return NULL;
		}
	}
	data = g_variant_lookup_value(tree, "data", NULL);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "table %s: missing data", name);
		return NULL;
	}

	table = g_new0(ParsedTable, 1);
	table->name = g_strdup(name);
	table->source = g_steal_pointer(&source);
	table->data = g_steal_pointer(&data);
	return (ParsedTable *)g_steal_pointer(&table);
}

/* moves @table into @self, replacing a table of the same name */
static void
apply_table(
	LfTables    *self,
	ParsedTable *table
){
	g_hash_table_replace(self->sources, g_strdup(table->name), g_steal_pointer(&table->source));
	g_hash_table_replace(self->tables, g_strdup(table->name), g_steal_pointer(&table->data));
}

/* every embedded table parsed first, so a broken one adds nothing */
LfTables *
lf_tables_new_builtin(GError **error)
{
	g_autoptr(LfTables) self = NULL;
	g_autoptr(GPtrArray) parsed = NULL;
	guint i;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	parsed = g_ptr_array_new_with_free_func((GDestroyNotify)parsed_table_free);
	for (i = 0; lf_embedded_tables[i].name != NULL; i++) {
		ParsedTable *table;

		table = parse_table(lf_embedded_tables[i].name, lf_embedded_tables[i].text,
		                    strlen(lf_embedded_tables[i].text), error);
		if (table == NULL)
			return NULL;
		g_ptr_array_add(parsed, table);
	}
	self = lf_tables_new();
	for (i = 0; i < parsed->len; i++)
		apply_table(self, (ParsedTable *)g_ptr_array_index(parsed, i));
	return (LfTables *)g_steal_pointer(&self);
}

/*
 * lf_tables_get_default:
 * The shared built-in set.  A broken built-in table is a build defect:
 * critical, then an empty set so the session still runs.
 */
LfTables *
lf_tables_get_default(void)
{
	static LfTables *tables = NULL;

	if (g_once_init_enter(&tables)) {
		g_autoptr(GError) error = NULL;
		LfTables *loaded;

		loaded = lf_tables_new_builtin(&error);
		if (loaded == NULL) {
			g_critical("built-in tables: %s", error->message);
			loaded = lf_tables_new();
		}
		g_once_init_leave(&tables, loaded);
	}
	return tables;
}

gboolean
lf_tables_load_data(
	LfTables     *self,
	const gchar  *name,
	const gchar  *yaml,
	GError      **error
){
	g_autoptr(ParsedTable) table = NULL;

	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	g_return_val_if_fail(name != NULL, FALSE);
	g_return_val_if_fail(yaml != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	table = parse_table(name, yaml, strlen(yaml), error);
	if (table == NULL)
		return FALSE;
	apply_table(self, table);
	return TRUE;
}

/*
 * Reads and parses every *.yaml of @path (sorted, so errors are
 * reproducible), then applies them together.
 */
gboolean
lf_tables_load_directory(
	LfTables     *self,
	const gchar  *path,
	GError      **error
){
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GPtrArray) names = NULL;
	g_autoptr(GPtrArray) parsed = NULL;
	const gchar *entry;
	guint i;

	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	dir = g_dir_open(path, 0, error);
	if (dir == NULL) {
		g_prefix_error(error, "tables directory %s: ", path);
		return FALSE;
	}
	names = g_ptr_array_new_with_free_func(g_free);
	while ((entry = g_dir_read_name(dir)) != NULL) {
		if (g_str_has_suffix(entry, ".yaml"))
			g_ptr_array_add(names, g_strdup(entry));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);

	parsed = g_ptr_array_new_with_free_func((GDestroyNotify)parsed_table_free);
	for (i = 0; i < names->len; i++) {
		const gchar *file_name;
		g_autofree gchar *file = NULL;
		g_autofree gchar *text = NULL;
		g_autofree gchar *name = NULL;
		gsize length;
		ParsedTable *table;

		file_name = (const gchar *)g_ptr_array_index(names, i);
		file = g_build_filename(path, file_name, NULL);
		if (!g_file_get_contents(file, &text, &length, error)) {
			g_prefix_error(error, "table %s: ", file);
			return FALSE;
		}
		name = g_strndup(file_name, strlen(file_name) - strlen(".yaml"));
		table = parse_table(name, text, length, error);
		if (table == NULL) {
			g_prefix_error(error, "%s: ", file);
			return FALSE;
		}
		g_ptr_array_add(parsed, table);
	}
	for (i = 0; i < parsed->len; i++)
		apply_table(self, (ParsedTable *)g_ptr_array_index(parsed, i));
	return TRUE;
}

gboolean
lf_tables_has_table(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);

	return name != NULL && g_hash_table_contains(self->tables, name);
}

/* qsort comparator over an array of gchar * */
static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return strcmp(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_tables_get_names(LfTables *self)
{
	g_autofree gpointer *keys = NULL;
	gchar **names;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_TABLES(self), NULL);

	keys = g_hash_table_get_keys_as_array(self->tables, &n);
	names = g_new0(gchar *, n + 1);
	for (i = 0; i < n; i++)
		names[i] = g_strdup((const gchar *)keys[i]);
	qsort(names, n, sizeof(gchar *), compare_names);
	return names;
}

const gchar *
lf_tables_get_provenance(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);

	if (name == NULL)
		return NULL;
	return (const gchar *)g_hash_table_lookup(self->sources, name);
}

GVariant *
lf_tables_get_data(
	LfTables    *self,
	const gchar *name
){
	g_return_val_if_fail(LF_IS_TABLES(self), NULL);

	if (name == NULL)
		return NULL;
	return (GVariant *)g_hash_table_lookup(self->tables, name);
}

/*
 * Walks @path one segment at a time: a{sv} by key, av by decimal index;
 * the `v` boxes are unwrapped so every step yields the plain node.
 */
GVariant *
lf_tables_lookup(
	LfTables    *self,
	const gchar *name,
	const gchar *path
){
	g_auto(GStrv) segments = NULL;
	g_autoptr(GVariant) node = NULL;
	GVariant *data;
	guint i;

	g_return_val_if_fail(LF_IS_TABLES(self), NULL);

	data = lf_tables_get_data(self, name);
	if (data == NULL)
		return NULL;
	node = g_variant_ref(data);
	if (path == NULL || *path == '\0')
		return (GVariant *)g_steal_pointer(&node);

	segments = g_strsplit(path, "/", -1);
	for (i = 0; segments[i] != NULL; i++) {
		GVariant *next;

		if (g_variant_is_of_type(node, G_VARIANT_TYPE_VARDICT)) {
			next = g_variant_lookup_value(node, segments[i], NULL);
		} else if (g_variant_is_of_type(node, G_VARIANT_TYPE("av"))) {
			guint64 index;
			g_autoptr(GVariant) boxed = NULL;

			if (!g_ascii_string_to_unsigned(segments[i], 10, 0, G_MAXUINT64, &index, NULL) ||
			    index >= (guint64)g_variant_n_children(node))
				return NULL;
			boxed = g_variant_get_child_value(node, (gsize)index);
			next = g_variant_get_variant(boxed);
		} else {
			return NULL;
		}
		if (next == NULL)
			return NULL;
		g_variant_unref(node);
		node = next;
	}
	return (GVariant *)g_steal_pointer(&node);
}

gboolean
lf_tables_lookup_int(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gint64      *out_value
){
	g_autoptr(GVariant) node = NULL;

	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);

	node = lf_tables_lookup(self, name, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE_INT64))
		return FALSE;
	if (out_value != NULL)
		*out_value = g_variant_get_int64(node);
	return TRUE;
}

gboolean
lf_tables_lookup_double(
	LfTables    *self,
	const gchar *name,
	const gchar *path,
	gdouble     *out_value
){
	g_autoptr(GVariant) node = NULL;
	gdouble value;

	g_return_val_if_fail(LF_IS_TABLES(self), FALSE);

	node = lf_tables_lookup(self, name, path);
	if (node == NULL)
		return FALSE;
	if (g_variant_is_of_type(node, G_VARIANT_TYPE_INT64))
		value = (gdouble)g_variant_get_int64(node);
	else if (g_variant_is_of_type(node, G_VARIANT_TYPE_DOUBLE))
		value = g_variant_get_double(node);
	else
		return FALSE;
	if (out_value != NULL)
		*out_value = value;
	return TRUE;
}

gchar *
lf_tables_lookup_string(
	LfTables    *self,
	const gchar *name,
	const gchar *path
){
	g_autoptr(GVariant) node = NULL;

	g_return_val_if_fail(LF_IS_TABLES(self), NULL);

	node = lf_tables_lookup(self, name, path);
	if (node == NULL || !g_variant_is_of_type(node, G_VARIANT_TYPE_STRING))
		return NULL;
	return g_variant_dup_string(node, NULL);
}
