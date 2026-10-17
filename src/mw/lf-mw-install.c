/*
 * lf-mw-install.c - find the user's own Morrowind install (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Structure mirrors lf-install-locator.c: gather_*() functions append
 * candidate paths for one launcher or convention (only metadata files
 * are read), lf_mw_install_new() examines a candidate, and resolution
 * stops at the first valid autodetected one.  Steam library discovery
 * is shared with the Daggerfall locator (vfs/lf-steam.c).
 */

#include "librefall.h"
#include "vfs/lf-steam-private.h"

#include <json-glib/json-glib.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#define MW_MASTER "Morrowind.esm"
#define MW_ARCHIVE "Morrowind.bsa"
#define MW_INI "Morrowind.ini"
#define MW_DATA_FILES "Data Files"

/* official add-ons, in release order, when no Morrowind.ini lists them */
static const gchar * const default_masters[] = {
	"Morrowind.esm", "Tribunal.esm", "Bloodmoon.esm", NULL
};
static const gchar * const default_archives[] = {
	"Morrowind.bsa", "Tribunal.bsa", "Bloodmoon.bsa", NULL
};

/* where stores and launchers put Morrowind inside a Wine drive_c */
static const gchar * const wine_relative_paths[] = {
	"GOG Games/Morrowind",
	"Program Files (x86)/GOG Galaxy/Games/Morrowind",
	"Program Files/GOG Galaxy/Games/Morrowind",
	"Program Files (x86)/Bethesda Softworks/Morrowind",
	"Program Files/Bethesda Softworks/Morrowind",
	"Program Files (x86)/Steam/steamapps/common/Morrowind",
	"Program Files/Steam/steamapps/common/Morrowind",
	NULL
};

/* well-known directories relative to the home directory */
static const gchar * const home_relative_paths[] = {
	"GOG Games/Morrowind",
	"Games/Morrowind",
	"Games/morrowind",
	NULL
};

/* --- LfMwInstall --- */

struct _LfMwInstall {
	gint             ref_count;
	LfInstallSource  source;
	gchar           *path;
	gchar           *detail;
	gchar           *data_path;
	LfInstallStatus  status;
	GStrv            missing;
	GStrv            masters;
	GStrv            archives;
};

G_DEFINE_BOXED_TYPE(LfMwInstall, lf_mw_install, lf_mw_install_ref, lf_mw_install_unref)

gchar *
lf_mw_install_find_data_files(const gchar *path)
{
	g_autofree gchar *child = NULL;
	g_autofree gchar *esm = NULL;
	g_autofree gchar *bsa = NULL;

	if (path == NULL || !g_file_test(path, G_FILE_TEST_IS_DIR))
		return NULL;

	esm = lf_fs_find_child_ci(path, MW_MASTER);
	bsa = lf_fs_find_child_ci(path, MW_ARCHIVE);
	if (esm != NULL || bsa != NULL)
		return g_strdup(path);

	child = lf_fs_find_child_ci(path, MW_DATA_FILES);
	if (child != NULL && g_file_test(child, G_FILE_TEST_IS_DIR))
		return g_steal_pointer(&child);
	return NULL;
}

/* GTree order of the zero-padded index keys */
static gint
compare_keys(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	(void)user_data;
	return strcmp((const gchar *)a, (const gchar *)b);
}

/*
 * read_ini_list:
 * The values of "<prefix>N=value" lines inside [@section] of
 * Morrowind.ini, in key order (N ascending), or NULL when the file or
 * section is missing.  The file is Windows-1252; names are ASCII.
 */
static GPtrArray *
read_ini_list(
	const gchar *ini,
	const gchar *section,
	const gchar *prefix
){
	g_autofree gchar *contents = NULL;
	g_auto(GStrv) lines = NULL;
	g_autoptr(GTree) ordered = NULL;
	GPtrArray *out;
	gboolean inside;
	gboolean found;
	guint i;

	if (ini == NULL || !g_file_get_contents(ini, &contents, NULL, NULL))
		return NULL;

	ordered = g_tree_new_full(compare_keys, NULL, g_free, g_free);
	lines = g_strsplit(contents, "\n", -1);
	inside = FALSE;
	found = FALSE;
	for (i = 0; lines[i] != NULL; i++) {
		gchar *line;
		gchar *eq;
		gchar *key;
		g_autofree gchar *padded = NULL;

		line = g_strstrip(lines[i]);
		if (line[0] == '[') {
			g_autofree gchar *name = NULL;

			name = g_strdup_printf("[%s]", section);
			inside = g_ascii_strcasecmp(line, name) == 0;
			found = found || inside;
			continue;
		}
		if (!inside || g_ascii_strncasecmp(line, prefix, strlen(prefix)) != 0)
			continue;
		eq = strchr(line, '=');
		if (eq == NULL)
			continue;
		*eq = '\0';
		key = g_strstrip(line + strlen(prefix));
		if (key[0] == '\0' || !g_ascii_isdigit(key[0]))
			continue;
		/* zero-pad so "Archive 10" sorts after "Archive 9" */
		padded = g_strdup_printf("%08u", (guint)g_ascii_strtoull(key, NULL, 10));
		g_tree_replace(ordered, g_steal_pointer(&padded), g_strdup(g_strstrip(eq + 1)));
	}
	if (!found)
		return NULL;

	out = g_ptr_array_new_with_free_func(g_free);
	{
		GTreeNode *node;

		for (node = g_tree_node_first(ordered); node != NULL; node = g_tree_node_next(node))
			g_ptr_array_add(out, g_strdup((const gchar *)g_tree_node_value(node)));
	}
	return out;
}

/* full paths of @names that exist in @data (case-insensitive), once each */
static GStrv
existing_files(
	const gchar *data,
	GPtrArray   *names
){
	g_autoptr(GStrvBuilder) builder = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	builder = g_strv_builder_new();
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *full = NULL;

		full = lf_fs_find_child_ci(data, (const gchar *)g_ptr_array_index(names, i));
		if (full == NULL || g_hash_table_contains(seen, full))
			continue;
		g_hash_table_add(seen, g_strdup(full));
		g_strv_builder_add(builder, full);
	}
	return g_strv_builder_end(builder);
}

/* the official masters first, in release order */
static gint
official_rank(const gchar *path)
{
	g_autofree gchar *base = g_path_get_basename(path);
	guint i;

	for (i = 0; default_masters[i] != NULL; i++) {
		if (g_ascii_strcasecmp(base, default_masters[i]) == 0)
			return (gint)i;
	}
	return (gint)i;
}

static gint64
mtime_of(const gchar *path)
{
	GStatBuf st;

	if (g_stat(path, &st) != 0)
		return 0;
	return (gint64)st.st_mtime;
}

/*
 * compare_masters:
 * The game's load order: masters (.esm) before plugins (.esp), the
 * official masters in release order, then by modification time and
 * name.  Morrowind.ini's GameFile list only says which files are on
 * (the launcher writes it in any order).
 */
static gint
compare_masters(
	gconstpointer a,
	gconstpointer b
){
	const gchar *pa = *(const gchar * const *)a;
	const gchar *pb = *(const gchar * const *)b;
	gboolean esp_a = g_str_has_suffix(pa, ".esp") || g_str_has_suffix(pa, ".ESP");
	gboolean esp_b = g_str_has_suffix(pb, ".esp") || g_str_has_suffix(pb, ".ESP");
	gint rank_a;
	gint rank_b;
	gint64 time_a;
	gint64 time_b;

	if (esp_a != esp_b)
		return esp_a ? 1 : -1;
	rank_a = official_rank(pa);
	rank_b = official_rank(pb);
	if (rank_a != rank_b)
		return rank_a < rank_b ? -1 : 1;
	time_a = mtime_of(pa);
	time_b = mtime_of(pb);
	if (time_a != time_b)
		return time_a < time_b ? -1 : 1;
	return g_ascii_strcasecmp(pa, pb);
}

static GPtrArray *
default_list(const gchar * const *names)
{
	GPtrArray *out;
	guint i;

	out = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; names[i] != NULL; i++)
		g_ptr_array_add(out, g_strdup(names[i]));
	return out;
}

LfMwInstall *
lf_mw_install_new(
	LfInstallSource  source,
	const gchar     *path,
	const gchar     *detail
){
	LfMwInstall *self;
	g_autoptr(GStrvBuilder) missing = NULL;
	g_autoptr(GPtrArray) masters = NULL;
	g_autoptr(GPtrArray) archives = NULL;
	g_autofree gchar *parent = NULL;
	g_autofree gchar *ini = NULL;
	g_autofree gchar *esm = NULL;
	g_autofree gchar *bsa = NULL;

	g_return_val_if_fail(path != NULL, NULL);

	self = g_new0(LfMwInstall, 1);
	self->ref_count = 1;
	self->source = source;
	self->path = g_strdup(path);
	self->detail = g_strdup(detail);
	self->data_path = lf_mw_install_find_data_files(path);

	missing = g_strv_builder_new();
	if (self->data_path == NULL) {
		self->status = LF_INSTALL_STATUS_NOT_FOUND;
		self->missing = g_strv_builder_end(missing);
		self->masters = g_new0(gchar *, 1);
		self->archives = g_new0(gchar *, 1);
		return self;
	}

	/* Morrowind.ini lives in the install root beside Data Files */
	parent = g_path_get_dirname(self->data_path);
	ini = lf_fs_find_child_ci(parent, MW_INI);

	masters = read_ini_list(ini, "Game Files", "GameFile");
	if (masters == NULL || masters->len == 0) {
		g_clear_pointer(&masters, g_ptr_array_unref);
		masters = default_list(default_masters);
	}

	/* the game always loads Morrowind.bsa, then the [Archives] list */
	archives = read_ini_list(ini, "Archives", "Archive");
	if (archives == NULL) {
		archives = default_list(default_archives);
	} else {
		g_ptr_array_insert(archives, 0, g_strdup(MW_ARCHIVE));
	}

	self->masters = existing_files(self->data_path, masters);
	qsort(self->masters, g_strv_length(self->masters), sizeof(gchar *), compare_masters);
	self->archives = existing_files(self->data_path, archives);

	esm = lf_fs_find_child_ci(self->data_path, MW_MASTER);
	bsa = lf_fs_find_child_ci(self->data_path, MW_ARCHIVE);
	if (esm == NULL)
		g_strv_builder_add(missing, MW_MASTER);
	if (bsa == NULL)
		g_strv_builder_add(missing, MW_ARCHIVE);
	self->missing = g_strv_builder_end(missing);
	self->status = (esm != NULL && bsa != NULL) ? LF_INSTALL_STATUS_VALID
	                                            : LF_INSTALL_STATUS_INCOMPLETE;
	return self;
}

LfMwInstall *
lf_mw_install_ref(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mw_install_unref(LfMwInstall *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->path);
	g_free(self->detail);
	g_free(self->data_path);
	g_strfreev(self->missing);
	g_strfreev(self->masters);
	g_strfreev(self->archives);
	g_free(self);
}

LfInstallSource
lf_mw_install_get_source(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, LF_INSTALL_SOURCE_STANDARD);
	return self->source;
}

const gchar *
lf_mw_install_get_path(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->path;
}

const gchar *
lf_mw_install_get_detail(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->detail;
}

const gchar *
lf_mw_install_get_data_path(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->data_path;
}

LfInstallStatus
lf_mw_install_get_status(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, LF_INSTALL_STATUS_NOT_FOUND);
	return self->status;
}

gboolean
lf_mw_install_is_valid(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->status == LF_INSTALL_STATUS_VALID;
}

const gchar * const *
lf_mw_install_get_missing(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (const gchar * const *)self->missing;
}

const gchar * const *
lf_mw_install_get_masters(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (const gchar * const *)self->masters;
}

const gchar * const *
lf_mw_install_get_archives(LfMwInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (const gchar * const *)self->archives;
}

gchar *
lf_mw_install_describe(LfMwInstall *self)
{
	GString *line;

	g_return_val_if_fail(self != NULL, NULL);

	line = g_string_new(NULL);
	g_string_append_printf(line, "%-15s %-10s %s",
	                       lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)self->source),
	                       lf_enum_to_nick(LF_TYPE_INSTALL_STATUS, (gint)self->status),
	                       self->data_path != NULL ? self->data_path : self->path);
	if (self->missing != NULL && self->missing[0] != NULL) {
		g_autofree gchar *joined = NULL;

		joined = g_strjoinv(", ", self->missing);
		g_string_append_printf(line, " (missing %s)", joined);
	}
	if (self->detail != NULL)
		g_string_append_printf(line, " [%s]", self->detail);
	return g_string_free(line, FALSE);
}

/* --- LfMwLocator --- */

enum {
	PROP_0,
	PROP_HOME_DIR,
	PROP_CONFIG_DIR,
	PROP_DATA_DIR,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

typedef struct {
	LfInstallSource  source;
	gchar           *path;
	gchar           *detail;
} Candidate;

struct _LfMwLocator {
	GObject   parent_instance;

	gchar    *home_dir;
	gchar    *config_dir;
	gchar    *data_dir;

	gchar    *cli_path;
	gchar    *c_config_path;
	gchar    *yaml_path;
	gboolean  autodetect;
};

G_DEFINE_FINAL_TYPE(LfMwLocator, lf_mw_locator, G_TYPE_OBJECT)

static void
candidate_free(gpointer data)
{
	Candidate *c;

	c = (Candidate *)data;
	g_free(c->path);
	g_free(c->detail);
	g_free(c);
}

static void
add_candidate(
	GPtrArray       *list,
	LfInstallSource  source,
	const gchar     *path,
	const gchar     *detail
){
	Candidate *c;

	if (path == NULL || path[0] == '\0')
		return;

	c = g_new0(Candidate, 1);
	c->source = source;
	c->path = g_strdup(path);
	c->detail = g_strdup(detail);
	g_ptr_array_add(list, c);
}

/* adds base/relative (resolved case-insensitively) when it exists */
static void
add_if_exists(
	GPtrArray       *list,
	LfInstallSource  source,
	const gchar     *base,
	const gchar     *relative,
	const gchar     *detail
){
	g_autofree gchar *path = NULL;

	if (base == NULL || !g_file_test(base, G_FILE_TEST_IS_DIR))
		return;

	path = lf_fs_resolve_ci(base, relative);
	if (path != NULL && g_file_test(path, G_FILE_TEST_IS_DIR))
		add_candidate(list, source, path, detail);
}

/*
 * gather_steam:
 * Per library: the app manifest of 22320, any manifest naming Morrowind,
 * then steamapps/common/Morrowind.  The first hit per library wins.
 */
static void
gather_steam(
	LfMwLocator *self,
	GPtrArray   *list
){
	g_autoptr(GPtrArray) libraries = NULL;
	guint i;

	libraries = lf_steam_list_libraries(self->home_dir);
	for (i = 0; i < libraries->len; i++) {
		LfSteamLibrary *library;
		g_autofree gchar *steamapps = NULL;
		g_autofree gchar *manifest = NULL;
		g_autofree gchar *installdir = NULL;
		g_autofree gchar *detail = NULL;
		g_autoptr(GDir) dir = NULL;
		const gchar *entry;
		guint before;

		library = (LfSteamLibrary *)g_ptr_array_index(libraries, i);
		steamapps = lf_fs_find_child_ci(library->path, "steamapps");
		if (steamapps == NULL)
			continue;
		detail = g_strdup_printf("Steam library %s", library->path);
		before = list->len;

		manifest = lf_fs_find_child_ci(steamapps, "appmanifest_" LF_MW_STEAM_APP_ID ".acf");
		if (manifest != NULL)
			installdir = lf_steam_manifest_installdir(manifest, NULL);

		dir = g_dir_open(steamapps, 0, NULL);
		while (installdir == NULL && dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *other = NULL;

			if (!g_str_has_prefix(entry, "appmanifest_") || !g_str_has_suffix(entry, ".acf"))
				continue;
			other = g_build_filename(steamapps, entry, NULL);
			installdir = lf_steam_manifest_installdir(other, "morrowind");
		}

		if (installdir != NULL) {
			g_autofree gchar *relative = NULL;

			relative = g_build_filename("common", installdir, NULL);
			add_if_exists(list, library->source, steamapps, relative, detail);
		}
		if (list->len == before)
			add_if_exists(list, library->source, steamapps, "common/Morrowind", detail);
	}
}

/* every GOG install Heroic tracks whose directory holds Morrowind data */
static void
gather_heroic_config(
	GPtrArray       *list,
	LfInstallSource  source,
	const gchar     *heroic_config
){
	g_autofree gchar *installed = NULL;
	g_autoptr(JsonParser) parser = NULL;
	JsonNode *root;
	JsonArray *array;
	guint i;

	installed = g_build_filename(heroic_config, "gog_store", "installed.json", NULL);
	if (!g_file_test(installed, G_FILE_TEST_IS_REGULAR))
		return;

	parser = json_parser_new();
	if (!json_parser_load_from_file(parser, installed, NULL))
		return;
	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root) ||
	    !json_object_has_member(json_node_get_object(root), "installed"))
		return;
	array = json_object_get_array_member(json_node_get_object(root), "installed");
	if (array == NULL)
		return;

	for (i = 0; i < json_array_get_length(array); i++) {
		JsonNode *element;
		JsonObject *game;
		const gchar *install_path;
		g_autofree gchar *data = NULL;

		element = json_array_get_element(array, i);
		if (!JSON_NODE_HOLDS_OBJECT(element))
			continue;
		game = json_node_get_object(element);
		if (!json_object_has_member(game, "install_path"))
			continue;
		install_path = json_object_get_string_member(game, "install_path");
		if (install_path == NULL)
			continue;
		data = lf_mw_install_find_data_files(install_path);
		if (data != NULL)
			add_candidate(list, source, install_path, installed);
	}
}

static void
gather_heroic(
	LfMwLocator *self,
	GPtrArray   *list
){
	g_autofree gchar *native = NULL;
	g_autofree gchar *flatpak = NULL;

	native = g_build_filename(self->config_dir, "heroic", NULL);
	gather_heroic_config(list, LF_INSTALL_SOURCE_HEROIC, native);
	flatpak = g_build_filename(self->home_dir, ".var", "app",
	                           "com.heroicgameslauncher.hgl", "config", "heroic", NULL);
	gather_heroic_config(list, LF_INSTALL_SOURCE_HEROIC_FLATPAK, flatpak);
}

static void
gather_prefix(
	GPtrArray   *list,
	const gchar *prefix
){
	g_autofree gchar *drive_c = NULL;
	g_autofree gchar *detail = NULL;
	guint i;

	drive_c = lf_fs_find_child_ci(prefix, "drive_c");
	if (drive_c == NULL || !g_file_test(drive_c, G_FILE_TEST_IS_DIR))
		return;

	detail = g_strdup_printf("Wine prefix %s", prefix);
	for (i = 0; wine_relative_paths[i] != NULL; i++)
		add_if_exists(list, LF_INSTALL_SOURCE_WINE, drive_c, wine_relative_paths[i], detail);
}

static void
gather_prefix_dir(
	GPtrArray   *list,
	const gchar *parent
){
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	dir = g_dir_open(parent, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *prefix = NULL;

		prefix = g_build_filename(parent, entry, NULL);
		if (g_file_test(prefix, G_FILE_TEST_IS_DIR))
			gather_prefix(list, prefix);
	}
}

static void
gather_wine(
	LfMwLocator *self,
	GPtrArray   *list
){
	g_autofree gchar *wine = NULL;
	g_autofree gchar *bottles = NULL;
	g_autofree gchar *bottles_flatpak = NULL;
	g_autofree gchar *lutris_games = NULL;

	wine = g_build_filename(self->home_dir, ".wine", NULL);
	gather_prefix(list, wine);
	bottles = g_build_filename(self->data_dir, "bottles", "bottles", NULL);
	gather_prefix_dir(list, bottles);
	bottles_flatpak = g_build_filename(self->home_dir, ".var", "app", "com.usebottles.bottles",
	                                   "data", "bottles", "bottles", NULL);
	gather_prefix_dir(list, bottles_flatpak);
	lutris_games = g_build_filename(self->home_dir, "Games", NULL);
	gather_prefix_dir(list, lutris_games);
}

static void
gather_standard(
	LfMwLocator *self,
	GPtrArray   *list
){
	g_autofree gchar *xdg = NULL;
	guint i;

	xdg = g_build_filename(self->data_dir, "librefall", "morrowind", NULL);
	add_candidate(list, LF_INSTALL_SOURCE_STANDARD, xdg, NULL);
	for (i = 0; home_relative_paths[i] != NULL; i++)
		add_if_exists(list, LF_INSTALL_SOURCE_STANDARD, self->home_dir,
		              home_relative_paths[i], NULL);
}

static gboolean
autodetect_enabled(LfMwLocator *self)
{
	const gchar *value;

	value = g_getenv(LF_INSTALL_NO_AUTODETECT_ENV);
	if (value != NULL && value[0] != '\0' && g_strcmp0(value, "0") != 0)
		return FALSE;
	return self->autodetect;
}

static GPtrArray *
gather_explicit(LfMwLocator *self)
{
	GPtrArray *list;
	const gchar *env;

	list = g_ptr_array_new_with_free_func(candidate_free);
	env = g_getenv(LF_MW_INSTALL_ENV);
	if (env != NULL && env[0] != '\0') {
		g_auto(GStrv) parts = NULL;
		guint i;

		parts = g_strsplit(env, ":", -1);
		for (i = 0; parts[i] != NULL; i++) {
			g_autofree gchar *path = NULL;

			path = lf_fs_expand_home(parts[i], self->home_dir);
			add_candidate(list, LF_INSTALL_SOURCE_ENV, path, LF_MW_INSTALL_ENV);
		}
	}
	add_candidate(list, LF_INSTALL_SOURCE_CLI, self->cli_path, "command line");
	add_candidate(list, LF_INSTALL_SOURCE_C_CONFIG, self->c_config_path, "config.c");
	add_candidate(list, LF_INSTALL_SOURCE_YAML_CONFIG, self->yaml_path, "morrowind.path");
	return list;
}

static GPtrArray *
gather_autodetect(LfMwLocator *self)
{
	GPtrArray *list;

	list = g_ptr_array_new_with_free_func(candidate_free);
	gather_steam(self, list);
	gather_heroic(self, list);
	gather_wine(self, list);
	gather_standard(self, list);
	return list;
}

static void
lf_mw_locator_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfMwLocator *self;

	self = LF_MW_LOCATOR(object);
	switch (prop_id) {
	case PROP_HOME_DIR:
		g_value_set_string(value, self->home_dir);
		break;
	case PROP_CONFIG_DIR:
		g_value_set_string(value, self->config_dir);
		break;
	case PROP_DATA_DIR:
		g_value_set_string(value, self->data_dir);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_mw_locator_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfMwLocator *self;

	self = LF_MW_LOCATOR(object);

	/* NULL resets a directory to the real user directory */
	switch (prop_id) {
	case PROP_HOME_DIR:
		g_free(self->home_dir);
		self->home_dir = g_value_get_string(value) != NULL ?
		                 g_value_dup_string(value) : g_strdup(g_get_home_dir());
		break;
	case PROP_CONFIG_DIR:
		g_free(self->config_dir);
		self->config_dir = g_value_get_string(value) != NULL ?
		                   g_value_dup_string(value) : g_strdup(g_get_user_config_dir());
		break;
	case PROP_DATA_DIR:
		g_free(self->data_dir);
		self->data_dir = g_value_get_string(value) != NULL ?
		                 g_value_dup_string(value) : g_strdup(g_get_user_data_dir());
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_mw_locator_finalize(GObject *object)
{
	LfMwLocator *self;

	self = LF_MW_LOCATOR(object);
	g_free(self->home_dir);
	g_free(self->config_dir);
	g_free(self->data_dir);
	g_free(self->cli_path);
	g_free(self->c_config_path);
	g_free(self->yaml_path);

	G_OBJECT_CLASS(lf_mw_locator_parent_class)->finalize(object);
}

static void
lf_mw_locator_class_init(LfMwLocatorClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->get_property = lf_mw_locator_get_property;
	object_class->set_property = lf_mw_locator_set_property;
	object_class->finalize = lf_mw_locator_finalize;

	/**
	 * LfMwLocator:home-dir:
	 *
	 * Home directory searched for launchers (default: the real home).
	 */
	properties[PROP_HOME_DIR] = g_param_spec_string("home-dir", NULL,
		"Home directory searched for launchers", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LfMwLocator:config-dir:
	 *
	 * XDG config directory (default: g_get_user_config_dir()).
	 */
	properties[PROP_CONFIG_DIR] = g_param_spec_string("config-dir", NULL,
		"XDG config directory", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LfMwLocator:data-dir:
	 *
	 * XDG data directory (default: g_get_user_data_dir()).
	 */
	properties[PROP_DATA_DIR] = g_param_spec_string("data-dir", NULL,
		"XDG data directory", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
lf_mw_locator_init(LfMwLocator *self)
{
	self->autodetect = TRUE;
}

LfMwLocator *
lf_mw_locator_new(void)
{
	return (LfMwLocator *)g_object_new(LF_TYPE_MW_LOCATOR, NULL);
}

void
lf_mw_locator_set_explicit(
	LfMwLocator     *self,
	LfInstallSource  source,
	const gchar     *path
){
	gchar **slot;

	g_return_if_fail(LF_IS_MW_LOCATOR(self));

	switch (source) {
	case LF_INSTALL_SOURCE_CLI:
		slot = &self->cli_path;
		break;
	case LF_INSTALL_SOURCE_C_CONFIG:
		slot = &self->c_config_path;
		break;
	case LF_INSTALL_SOURCE_YAML_CONFIG:
		slot = &self->yaml_path;
		break;
	case LF_INSTALL_SOURCE_ENV:
	case LF_INSTALL_SOURCE_STEAM:
	case LF_INSTALL_SOURCE_STEAM_FLATPAK:
	case LF_INSTALL_SOURCE_HEROIC:
	case LF_INSTALL_SOURCE_HEROIC_FLATPAK:
	case LF_INSTALL_SOURCE_WINE:
	case LF_INSTALL_SOURCE_DFU:
	case LF_INSTALL_SOURCE_SEARCH_PATH:
	case LF_INSTALL_SOURCE_STANDARD:
	default:
		g_critical("lf_mw_locator_set_explicit: %s is not an explicit source",
		           lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)source));
		return;
	}

	g_free(*slot);
	*slot = (path != NULL && path[0] != '\0') ? lf_fs_expand_home(path, self->home_dir) : NULL;
}

void
lf_mw_locator_set_autodetect(
	LfMwLocator *self,
	gboolean     autodetect
){
	g_return_if_fail(LF_IS_MW_LOCATOR(self));
	self->autodetect = autodetect;
}

void
lf_mw_locator_apply_config(
	LfMwLocator *self,
	LfConfig    *config
){
	g_autofree gchar *path = NULL;
	gboolean autodetect;

	g_return_if_fail(LF_IS_MW_LOCATOR(self));
	g_return_if_fail(LF_IS_CONFIG(config));

	g_object_get(config, "morrowind-path", &path, "morrowind-autodetect", &autodetect, NULL);
	lf_mw_locator_set_explicit(self, LF_INSTALL_SOURCE_YAML_CONFIG, path);
	lf_mw_locator_set_autodetect(self, autodetect);
}

/* key used to report each Data Files directory once */
static gchar *
dedupe_key(LfMwInstall *install)
{
	const gchar *path;
	gchar *real;

	path = lf_mw_install_get_data_path(install);
	if (path == NULL)
		path = lf_mw_install_get_path(install);
	real = realpath(path, NULL);
	return real != NULL ? real : g_strdup(path);
}

GPtrArray *
lf_mw_locator_scan(LfMwLocator *self)
{
	g_autoptr(GPtrArray) explicit_list = NULL;
	g_autoptr(GPtrArray) auto_list = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GPtrArray *result;
	guint i;

	g_return_val_if_fail(LF_IS_MW_LOCATOR(self), NULL);

	result = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mw_install_unref);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	explicit_list = gather_explicit(self);
	for (i = 0; i < explicit_list->len; i++) {
		Candidate *c;
		LfMwInstall *install;

		c = (Candidate *)g_ptr_array_index(explicit_list, i);
		install = lf_mw_install_new(c->source, c->path, c->detail);
		g_hash_table_add(seen, dedupe_key(install));
		g_ptr_array_add(result, install);
	}

	if (!autodetect_enabled(self))
		return result;

	auto_list = gather_autodetect(self);
	for (i = 0; i < auto_list->len; i++) {
		Candidate *c;
		g_autoptr(LfMwInstall) install = NULL;
		gchar *key;

		c = (Candidate *)g_ptr_array_index(auto_list, i);
		install = lf_mw_install_new(c->source, c->path, c->detail);
		if (lf_mw_install_get_status(install) == LF_INSTALL_STATUS_NOT_FOUND)
			continue;
		key = dedupe_key(install);
		if (g_hash_table_contains(seen, key)) {
			g_free(key);
			continue;
		}
		g_hash_table_add(seen, key);
		g_ptr_array_add(result, g_steal_pointer(&install));
	}
	return result;
}

static void
set_failure(
	GError      **error,
	gboolean      any_incomplete,
	const gchar  *headline,
	GString      *checked
){
	g_set_error(error, LF_ERROR,
	            any_incomplete ? LF_ERROR_INSTALL_INCOMPLETE : LF_ERROR_INSTALL_NOT_FOUND,
	            "%s\nChecked:\n%s"
	            "Morrowind data is optional.  To use your own install, set one of:\n"
	            "  " LF_MW_INSTALL_ENV "=/path/to/Morrowind\n"
	            "  morrowind: { path: /path/to/Morrowind } in config.yaml",
	            headline, checked->len > 0 ? checked->str : "  nothing\n");
}

LfMwInstall *
lf_mw_locator_resolve(
	LfMwLocator  *self,
	GError      **error
){
	g_autoptr(GPtrArray) explicit_list = NULL;
	g_autoptr(GPtrArray) auto_list = NULL;
	g_autoptr(GString) checked = NULL;
	gboolean any_incomplete;
	LfInstallSource decisive;
	guint i;

	g_return_val_if_fail(LF_IS_MW_LOCATOR(self), NULL);

	checked = g_string_new(NULL);
	any_incomplete = FALSE;

	/* the highest-priority explicit source decides on its own */
	explicit_list = gather_explicit(self);
	if (explicit_list->len > 0) {
		g_autofree gchar *headline = NULL;

		decisive = ((Candidate *)g_ptr_array_index(explicit_list, 0))->source;
		for (i = 0; i < explicit_list->len; i++) {
			Candidate *c;
			g_autoptr(LfMwInstall) install = NULL;
			g_autofree gchar *line = NULL;

			c = (Candidate *)g_ptr_array_index(explicit_list, i);
			if (c->source != decisive)
				break;
			install = lf_mw_install_new(c->source, c->path, c->detail);
			if (lf_mw_install_is_valid(install))
				return g_steal_pointer(&install);
			if (lf_mw_install_get_status(install) == LF_INSTALL_STATUS_INCOMPLETE)
				any_incomplete = TRUE;
			line = lf_mw_install_describe(install);
			g_string_append_printf(checked, "  %s\n", line);
		}
		headline = g_strdup_printf("The Morrowind path from %s is not usable.",
		                           lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)decisive));
		set_failure(error, any_incomplete, headline, checked);
		return NULL;
	}

	if (!autodetect_enabled(self)) {
		set_failure(error, FALSE,
		            "No Morrowind path is configured and autodetection is disabled.", checked);
		return NULL;
	}

	auto_list = gather_autodetect(self);
	for (i = 0; i < auto_list->len; i++) {
		Candidate *c;
		g_autoptr(LfMwInstall) install = NULL;
		g_autofree gchar *line = NULL;

		c = (Candidate *)g_ptr_array_index(auto_list, i);
		install = lf_mw_install_new(c->source, c->path, c->detail);
		if (lf_mw_install_is_valid(install))
			return g_steal_pointer(&install);
		if (lf_mw_install_get_status(install) == LF_INSTALL_STATUS_INCOMPLETE)
			any_incomplete = TRUE;
		line = lf_mw_install_describe(install);
		g_string_append_printf(checked, "  %s\n", line);
	}

	set_failure(error, any_incomplete, "No Morrowind installation was found.", checked);
	return NULL;
}
