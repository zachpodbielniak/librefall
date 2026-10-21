/*
 * lf-asset-catalog.c - the asset packs librefall can download for the player
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Reads data/tables/asset-packs.yaml (embedded, through LfTables) into
 * immutable LfAssetPack rows.  The whole table is validated before the
 * catalogue exists: a broken row never yields half a catalogue.
 */

#include "librefall.h"

#include <string.h>
#include <stdlib.h>

/* the base of a pack's page on the Nexus Mods site */
#define NEXUS_SITE "https://www.nexusmods.com"

typedef enum {
	MATCH_EXACT,
	MATCH_PREFIX,
	MATCH_CONTAINS
} MatchKind;

struct _LfAssetPack {
	GObject    parent_instance;

	gchar     *id;
	gchar     *name;
	guint      nexus_mod;
	gchar     *file;      /* folded: letters and digits, lower case */
	MatchKind  match;
	gchar    **exclude;   /* folded */
	gchar    **requires;
	gchar     *option;
	gchar     *domain;
};

G_DEFINE_FINAL_TYPE(LfAssetPack, lf_asset_pack, G_TYPE_OBJECT)

struct _LfAssetCatalog {
	GObject     parent_instance;

	gchar      *domain;
	GPtrArray  *packs;   /* LfAssetPack, load order */
};

G_DEFINE_FINAL_TYPE(LfAssetCatalog, lf_asset_catalog, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* LfAssetPack                                                         */
/* ------------------------------------------------------------------ */

static void
lf_asset_pack_finalize(GObject *object)
{
	LfAssetPack *self;

	self = LF_ASSET_PACK(object);
	g_free(self->id);
	g_free(self->name);
	g_free(self->file);
	g_strfreev(self->exclude);
	g_strfreev(self->requires);
	g_free(self->option);
	g_free(self->domain);
	G_OBJECT_CLASS(lf_asset_pack_parent_class)->finalize(object);
}

static void
lf_asset_pack_class_init(LfAssetPackClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_asset_pack_finalize;
}

static void
lf_asset_pack_init(LfAssetPack *self)
{
	(void)self;
}

/*
 * fold:
 * Letters and digits only, lower case: "Rosy's Resources (Linux)" and
 * "Rosy’s Resources - Linux" fold to the same text, so a typographic
 * apostrophe or a changed separator on the site does not lose the file.
 */
static gchar *
fold(const gchar *text)
{
	GString *out;
	const gchar *p;

	out = g_string_new(NULL);
	for (p = text != NULL ? text : ""; *p != '\0'; p++) {
		if (g_ascii_isalnum(*p))
			g_string_append_c(out, g_ascii_tolower(*p));
	}
	return g_string_free(out, FALSE);
}

const gchar *
lf_asset_pack_get_id(LfAssetPack *self)
{
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), NULL);
	return self->id;
}

const gchar *
lf_asset_pack_get_name(LfAssetPack *self)
{
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), NULL);
	return self->name;
}

guint
lf_asset_pack_get_nexus_mod(LfAssetPack *self)
{
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), 0);
	return self->nexus_mod;
}

const gchar * const *
lf_asset_pack_get_requires(LfAssetPack *self)
{
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), NULL);
	return (const gchar * const *)self->requires;
}

const gchar *
lf_asset_pack_get_option(LfAssetPack *self)
{
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), NULL);
	return self->option;
}

gboolean
lf_asset_pack_matches_file(
	LfAssetPack *self,
	const gchar *file_name
){
	g_autofree gchar *folded = NULL;
	gboolean hit;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_PACK(self), FALSE);
	if (file_name == NULL)
		return FALSE;

	folded = fold(file_name);
	switch (self->match) {
	case MATCH_EXACT:
		hit = strcmp(folded, self->file) == 0;
		break;
	case MATCH_PREFIX:
		hit = g_str_has_prefix(folded, self->file);
		break;
	case MATCH_CONTAINS:
	default:
		hit = strstr(folded, self->file) != NULL;
		break;
	}
	if (!hit)
		return FALSE;

	/* an excluded word anywhere in the name (an Android or OSX build) */
	for (i = 0; self->exclude != NULL && self->exclude[i] != NULL; i++) {
		if (strstr(folded, self->exclude[i]) != NULL)
			return FALSE;
	}
	return TRUE;
}

gchar *
lf_asset_pack_files_url(
	LfAssetPack *self,
	guint        file_id
){
	g_return_val_if_fail(LF_IS_ASSET_PACK(self), NULL);

	if (file_id == 0)
		return g_strdup_printf(NEXUS_SITE "/%s/mods/%u?tab=files", self->domain, self->nexus_mod);
	return g_strdup_printf(NEXUS_SITE "/%s/mods/%u?tab=files&file_id=%u",
	                       self->domain, self->nexus_mod, file_id);
}

/* ------------------------------------------------------------------ */
/* Loading                                                             */
/* ------------------------------------------------------------------ */

static void
lf_asset_catalog_finalize(GObject *object)
{
	LfAssetCatalog *self;

	self = LF_ASSET_CATALOG(object);
	g_free(self->domain);
	g_ptr_array_unref(self->packs);
	G_OBJECT_CLASS(lf_asset_catalog_parent_class)->finalize(object);
}

static void
lf_asset_catalog_class_init(LfAssetCatalogClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_asset_catalog_finalize;
}

static void
lf_asset_catalog_init(LfAssetCatalog *self)
{
	self->packs = g_ptr_array_new_with_free_func(g_object_unref);
}

/* a member of an a{sv} row, unboxed from a nested variant */
static GVariant *
member(
	GVariant    *row,
	const gchar *key
){
	GVariant *value;
	GVariant *inner;

	value = g_variant_lookup_value(row, key, NULL);
	if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
		inner = g_variant_get_variant(value);
		g_variant_unref(value);
		return inner;
	}
	return value;
}

/* a string member; @required FALSE allows it to be absent */
static gboolean
row_string(
	GVariant     *row,
	const gchar  *key,
	gboolean      required,
	gchar       **out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;

	*out = NULL;
	value = member(row, key);
	if (value == NULL) {
		if (!required)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: a pack is missing \"%s\"", key);
		return FALSE;
	}
	if (!g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ||
	    g_variant_get_string(value, NULL)[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: \"%s\" must be a non-empty string", key);
		return FALSE;
	}
	*out = g_variant_dup_string(value, NULL);
	return TRUE;
}

/* a non-negative integer member */
static gboolean
row_uint(
	GVariant     *row,
	const gchar  *key,
	guint        *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	gint64 number;

	value = member(row, key);
	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: \"%s\" must be an integer", key);
		return FALSE;
	}
	number = g_variant_get_int64(value);
	if (number <= 0 || number > G_MAXINT) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: \"%s\" %" G_GINT64_FORMAT " is out of range", key, number);
		return FALSE;
	}
	*out = (guint)number;
	return TRUE;
}

/* a list of strings; absent is empty; @folded folds each entry */
static gboolean
row_strv(
	GVariant     *row,
	const gchar  *key,
	gboolean      folded,
	gchar      ***out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;
	g_autoptr(GPtrArray) items = NULL;
	gsize n;
	gsize i;

	items = g_ptr_array_new_with_free_func(g_free);
	value = member(row, key);
	if (value != NULL) {
		if (!g_variant_is_of_type(value, G_VARIANT_TYPE("av"))) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "asset-packs: \"%s\" must be a list", key);
			return FALSE;
		}
		n = g_variant_n_children(value);
		for (i = 0; i < n; i++) {
			g_autoptr(GVariant) boxed = NULL;
			g_autoptr(GVariant) item = NULL;

			boxed = g_variant_get_child_value(value, i);
			item = g_variant_get_variant(boxed);
			if (!g_variant_is_of_type(item, G_VARIANT_TYPE_STRING)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "asset-packs: \"%s\" must hold strings", key);
				return FALSE;
			}
			if (folded)
				g_ptr_array_add(items, fold(g_variant_get_string(item, NULL)));
			else
				g_ptr_array_add(items, g_variant_dup_string(item, NULL));
		}
	}
	g_ptr_array_add(items, NULL);
	*out = (gchar **)g_ptr_array_free(g_steal_pointer(&items), FALSE);
	return TRUE;
}

/*
 * valid_id:
 * A pack id is a directory name under assets.dir and a word on the
 * command line: lower-case letters, digits and inner dashes only, so it
 * can never be ".", "..", hidden or a path.
 */
static gboolean
valid_id(const gchar *id)
{
	const gchar *p;

	if (id == NULL || id[0] == '\0' || id[0] == '-')
		return FALSE;
	for (p = id; *p != '\0'; p++) {
		if (!(g_ascii_islower(*p) || g_ascii_isdigit(*p) || *p == '-'))
			return FALSE;
	}
	return p[-1] != '-';
}

static LfAssetPack *
lookup_in(
	GPtrArray   *packs,
	const gchar *id
){
	guint i;

	for (i = 0; i < packs->len; i++) {
		LfAssetPack *pack;

		pack = (LfAssetPack *)g_ptr_array_index(packs, i);
		if (g_strcmp0(pack->id, id) == 0)
			return pack;
	}
	return NULL;
}

/* one row of data.packs, checked against the rows before it */
static LfAssetPack *
read_pack(
	GVariant     *row,
	GPtrArray    *earlier,
	const gchar  *domain,
	GError      **error
){
	g_autoptr(LfAssetPack) pack = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *match = NULL;
	guint i;

	if (!g_variant_is_of_type(row, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "asset-packs: a pack is not a mapping");
		return NULL;
	}
	pack = (LfAssetPack *)g_object_new(LF_TYPE_ASSET_PACK, NULL);
	pack->domain = g_strdup(domain);
	if (!row_string(row, "id", TRUE, &pack->id, error) ||
	    !row_string(row, "name", TRUE, &pack->name, error) ||
	    !row_uint(row, "nexus-mod", &pack->nexus_mod, error) ||
	    !row_string(row, "file", TRUE, &file, error) ||
	    !row_string(row, "match", FALSE, &match, error) ||
	    !row_strv(row, "exclude", TRUE, &pack->exclude, error) ||
	    !row_strv(row, "requires", FALSE, &pack->requires, error) ||
	    !row_string(row, "option", FALSE, &pack->option, error))
		return NULL;

	if (!valid_id(pack->id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: \"%s\" is not a pack id (lower-case letters, digits, dashes)", pack->id);
		return NULL;
	}
	if (lookup_in(earlier, pack->id) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: pack \"%s\" is listed twice", pack->id);
		return NULL;
	}
	for (i = 0; i < earlier->len; i++) {
		if (((LfAssetPack *)g_ptr_array_index(earlier, i))->nexus_mod == pack->nexus_mod) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "asset-packs: Nexus page %u is listed twice", pack->nexus_mod);
			return NULL;
		}
	}

	pack->file = fold(file);
	if (pack->file[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: %s: \"file\" has no letters or digits", pack->id);
		return NULL;
	}
	if (match == NULL || strcmp(match, "exact") == 0) {
		pack->match = MATCH_EXACT;
	} else if (strcmp(match, "prefix") == 0) {
		pack->match = MATCH_PREFIX;
	} else if (strcmp(match, "contains") == 0) {
		pack->match = MATCH_CONTAINS;
	} else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: %s: match \"%s\" is not exact, prefix or contains", pack->id, match);
		return NULL;
	}

	/* a requirement must be listed earlier: the table order is the load order */
	for (i = 0; pack->requires[i] != NULL; i++) {
		if (lookup_in(earlier, pack->requires[i]) == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "asset-packs: %s requires \"%s\", which is not listed before it",
			            pack->id, pack->requires[i]);
			return NULL;
		}
	}
	return g_steal_pointer(&pack);
}

LfAssetCatalog *
lf_asset_catalog_new_from_tables(
	LfTables  *tables,
	GError   **error
){
	g_autoptr(LfAssetCatalog) self = NULL;
	g_autoptr(GVariant) domain = NULL;
	g_autoptr(GVariant) rows = NULL;
	GVariant *data;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_TABLES(tables), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	data = lf_tables_get_data(tables, LF_ASSET_CATALOG_TABLE);
	if (data == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no \"" LF_ASSET_CATALOG_TABLE "\" table");
		return NULL;
	}
	if (!g_variant_is_of_type(data, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "asset-packs: data is not a mapping");
		return NULL;
	}

	self = (LfAssetCatalog *)g_object_new(LF_TYPE_ASSET_CATALOG, NULL);
	domain = member(data, "game-domain");
	if (domain == NULL || !g_variant_is_of_type(domain, G_VARIANT_TYPE_STRING) ||
	    g_variant_get_string(domain, NULL)[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "asset-packs: \"game-domain\" must be a string");
		return NULL;
	}
	self->domain = g_variant_dup_string(domain, NULL);

	rows = member(data, "packs");
	if (rows == NULL || !g_variant_is_of_type(rows, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "asset-packs: \"packs\" must be a list");
		return NULL;
	}
	n = g_variant_n_children(rows);
	for (i = 0; i < n; i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) row = NULL;
		LfAssetPack *pack;

		boxed = g_variant_get_child_value(rows, i);
		row = g_variant_get_variant(boxed);
		pack = read_pack(row, self->packs, self->domain, error);
		if (pack == NULL)
			return NULL;
		g_ptr_array_add(self->packs, pack);
	}
	return g_steal_pointer(&self);
}

LfAssetCatalog *
lf_asset_catalog_get_default(void)
{
	static LfAssetCatalog *catalog = NULL;
	static gsize once = 0;

	if (g_once_init_enter(&once)) {
		g_autoptr(GError) error = NULL;

		catalog = lf_asset_catalog_new_from_tables(lf_tables_get_default(), &error);
		if (catalog == NULL)
			g_message("assets: the built-in catalogue is unusable: %s", error->message);
		g_once_init_leave(&once, 1);
	}
	return catalog;
}

const gchar *
lf_asset_catalog_get_game_domain(LfAssetCatalog *self)
{
	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	return self->domain;
}

GPtrArray *
lf_asset_catalog_get_packs(LfAssetCatalog *self)
{
	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	return self->packs;
}

LfAssetPack *
lf_asset_catalog_lookup(
	LfAssetCatalog *self,
	const gchar    *id
){
	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	return lookup_in(self->packs, id);
}

LfAssetPack *
lf_asset_catalog_lookup_mod(
	LfAssetCatalog *self,
	guint           nexus_mod
){
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	for (i = 0; i < self->packs->len; i++) {
		LfAssetPack *pack;

		pack = (LfAssetPack *)g_ptr_array_index(self->packs, i);
		if (pack->nexus_mod == nexus_mod)
			return pack;
	}
	return NULL;
}

/* marks @pack and, recursively, what it requires */
static void
mark_wanted(
	LfAssetCatalog *self,
	LfAssetPack    *pack,
	GHashTable     *wanted
){
	guint i;

	if (g_hash_table_contains(wanted, pack))
		return;
	g_hash_table_add(wanted, pack);
	for (i = 0; pack->requires[i] != NULL; i++) {
		LfAssetPack *required;

		required = lookup_in(self->packs, pack->requires[i]);
		if (required != NULL)
			mark_wanted(self, required, wanted);
	}
}

GPtrArray *
lf_asset_catalog_resolve(
	LfAssetCatalog  *self,
	const gchar     *list,
	GError         **error
){
	g_autoptr(GHashTable) wanted = NULL;
	g_auto(GStrv) words = NULL;
	GPtrArray *out;
	guint named;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	wanted = g_hash_table_new(g_direct_hash, g_direct_equal);
	words = g_strsplit(list != NULL ? list : "", ",", -1);
	named = 0;
	for (i = 0; words[i] != NULL; i++) {
		gchar *word;
		LfAssetPack *pack;
		guint j;

		word = g_strstrip(words[i]);
		if (word[0] == '\0')
			continue;
		named++;
		if (strcmp(word, "all") == 0) {
			for (j = 0; j < self->packs->len; j++)
				mark_wanted(self, (LfAssetPack *)g_ptr_array_index(self->packs, j), wanted);
			continue;
		}
		pack = lookup_in(self->packs, word);
		if (pack == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "unknown asset pack \"%s\" (librefall --list-assets lists them)", word);
			return NULL;
		}
		mark_wanted(self, pack, wanted);
	}
	if (named == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "no asset pack named (give \"all\" or pack ids separated by commas)");
		return NULL;
	}

	/* the catalogue order already puts requirements first */
	out = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < self->packs->len; i++) {
		LfAssetPack *pack;

		pack = (LfAssetPack *)g_ptr_array_index(self->packs, i);
		if (g_hash_table_contains(wanted, pack))
			g_ptr_array_add(out, g_object_ref(pack));
	}
	return out;
}

/* digits only, at least one */
static gboolean
all_digits(const gchar *text)
{
	const gchar *p;

	if (text == NULL || text[0] == '\0')
		return FALSE;
	for (p = text; *p != '\0'; p++) {
		if (!g_ascii_isdigit(*p))
			return FALSE;
	}
	return TRUE;
}

LfAssetPack *
lf_asset_catalog_infer_file(
	LfAssetCatalog  *self,
	const gchar     *file_name,
	gchar          **version
){
	static const gchar * const extensions[] = { ".7z", ".zip", ".rar", NULL };
	g_autofree gchar *base = NULL;
	g_auto(GStrv) parts = NULL;
	gsize stem;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_ASSET_CATALOG(self), NULL);
	if (version != NULL)
		*version = NULL;
	if (file_name == NULL)
		return NULL;

	/* the extension must be one Nexus serves */
	base = g_path_get_basename(file_name);
	stem = 0;
	for (i = 0; extensions[i] != NULL; i++) {
		gsize length;

		length = strlen(extensions[i]);
		if (strlen(base) > length &&
		    g_ascii_strcasecmp(base + strlen(base) - length, extensions[i]) == 0) {
			stem = strlen(base) - length;
			break;
		}
	}
	if (stem == 0)
		return NULL;
	base[stem] = '\0';

	/* <name>-<mod>-<version parts>-<timestamp>: the last part is the
	 * upload time, the first numeric part naming a catalogue page is the
	 * mod (the name itself may hold dashes and numbers) */
	parts = g_strsplit(base, "-", -1);
	n = g_strv_length(parts);
	if (n < 3 || !all_digits(parts[n - 1]))
		return NULL;
	for (i = 1; i + 1 < n; i++) {
		LfAssetPack *pack;
		guint64 number;

		if (!all_digits(parts[i]))
			continue;
		number = g_ascii_strtoull(parts[i], NULL, 10);
		if (number == 0 || number > G_MAXUINT)
			continue;
		pack = lf_asset_catalog_lookup_mod(self, (guint)number);
		if (pack == NULL)
			continue;
		if (version != NULL && i + 2 < n) {
			g_autofree gchar **slice = NULL;
			guint k;

			/* Nexus writes the version's dots as dashes */
			slice = g_new0(gchar *, n - i - 1);
			for (k = i + 1; k + 1 < n; k++)
				slice[k - i - 1] = parts[k];
			*version = g_strjoinv(".", slice);
		}
		return pack;
	}
	return NULL;
}
