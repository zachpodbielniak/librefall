/*
 * lf-install-locator.c - find the Daggerfall data directory
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Structure: each gather_*() function appends Candidate records for one
 * launcher or convention.  Gathering only reads small metadata files and
 * lists directories; validation (lf_install_new) runs afterwards, and
 * resolution stops at the first valid autodetected candidate.
 */

#include "librefall.h"

#include <json-glib/json-glib.h>
#include <stdlib.h>
#include <string.h>

/* directory names Steam uses for Daggerfall when no manifest names it */
#define STEAM_FALLBACK_DIR "The Elder Scrolls Daggerfall"
#define STEAM_FALLBACK_DIR_ALT "The Elder Scrolls II Daggerfall"

static const gchar * const steam_fallback_dirs[] = {
	STEAM_FALLBACK_DIR,
	STEAM_FALLBACK_DIR_ALT,
	NULL
};

/* app manifests checked first, newest release first */
static const gchar * const steam_app_ids[] = {
	LF_INSTALL_STEAM_APP_ID,
	LF_INSTALL_STEAM_LEGACY_APP_ID,
	NULL
};

/* where launchers and stores put Daggerfall inside a Wine drive_c */
static const gchar * const wine_relative_paths[] = {
	"GOG Games/Daggerfall",
	"Program Files (x86)/GOG Galaxy/Games/Daggerfall",
	"Program Files/GOG Galaxy/Games/Daggerfall",
	"Program Files (x86)/Steam/steamapps/common/" STEAM_FALLBACK_DIR,
	"Program Files (x86)/Steam/steamapps/common/" STEAM_FALLBACK_DIR_ALT,
	"Program Files/Steam/steamapps/common/" STEAM_FALLBACK_DIR,
	"Program Files/Steam/steamapps/common/" STEAM_FALLBACK_DIR_ALT,
	"DAGGER",
	NULL
};

/* well-known directories relative to the home directory */
static const gchar * const home_relative_paths[] = {
	"GOG Games/Daggerfall",
	"Games/Daggerfall",
	"Games/DAGGER",
	"dosbox/DAGGER",
	"DOS/DAGGER",
	NULL
};

static const gchar * const default_system_dirs[] = {
	"/usr/share/games/daggerfall",
	"/usr/local/share/games/daggerfall",
	"/opt/daggerfall",
	NULL
};

enum {
	PROP_0,
	PROP_HOME_DIR,
	PROP_CONFIG_DIR,
	PROP_DATA_DIR,
	PROP_SYSTEM_DIRS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

typedef struct {
	LfInstallSource  source;
	gchar           *path;
	gchar           *detail;
} Candidate;

struct _LfInstallLocator {
	GObject    parent_instance;

	gchar     *home_dir;
	gchar     *config_dir;
	gchar     *data_dir;
	GStrv      system_dirs;

	gchar     *cli_path;
	gchar     *c_config_path;
	gchar     *yaml_path;
	gboolean   autodetect;
	GStrv      search_paths;
};

G_DEFINE_FINAL_TYPE(LfInstallLocator, lf_install_locator, G_TYPE_OBJECT)

/* --- candidates --- */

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

/* --- Steam (libraryfolders.vdf / appmanifest parsing) --- */

/*
 * vdf_tokenize:
 * Splits Valve KeyValues text into its quoted strings, dropping braces
 * and whitespace.  Backslash escapes inside strings are honoured.
 */
static GPtrArray *
vdf_tokenize(const gchar *text)
{
	GPtrArray *tokens;
	const gchar *p;

	tokens = g_ptr_array_new_with_free_func(g_free);
	p = text;
	while (*p != '\0') {
		GString *token;

		if (*p != '"') {
			p++;
			continue;
		}

		token = g_string_new(NULL);
		p++;
		while (*p != '\0' && *p != '"') {
			if (*p == '\\' && p[1] != '\0') {
				p++;
			}
			g_string_append_c(token, *p);
			p++;
		}
		if (*p == '"')
			p++;
		g_ptr_array_add(tokens, g_string_free(token, FALSE));
	}
	return tokens;
}

/* every value that follows a token equal to @key (case-insensitive) */
static GPtrArray *
vdf_values_for_key(
	const gchar *text,
	const gchar *key
){
	g_autoptr(GPtrArray) tokens = NULL;
	GPtrArray *values;
	guint i;

	tokens = vdf_tokenize(text);
	values = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i + 1 < tokens->len; i++) {
		if (g_ascii_strcasecmp((const gchar *)g_ptr_array_index(tokens, i), key) == 0) {
			g_ptr_array_add(values, g_strdup((const gchar *)g_ptr_array_index(tokens, i + 1)));
			i++;
		}
	}
	return values;
}

/*
 * steam_manifest_installdir:
 * The "installdir" of an app manifest, or NULL.  With @require_name set,
 * only manifests whose "name" mentions Daggerfall count (used when
 * scanning manifests of unknown app ids).
 */
static gchar *
steam_manifest_installdir(
	const gchar *manifest,
	gboolean     require_name
){
	g_autofree gchar *contents = NULL;
	g_autoptr(GPtrArray) dirs = NULL;

	if (!g_file_get_contents(manifest, &contents, NULL, NULL))
		return NULL;

	if (require_name) {
		g_autoptr(GPtrArray) names = NULL;
		g_autofree gchar *lower = NULL;

		names = vdf_values_for_key(contents, "name");
		if (names->len == 0)
			return NULL;
		lower = g_ascii_strdown((const gchar *)g_ptr_array_index(names, 0), -1);
		if (strstr(lower, "daggerfall") == NULL)
			return NULL;
	}

	dirs = vdf_values_for_key(contents, "installdir");
	if (dirs->len == 0)
		return NULL;
	return g_strdup((const gchar *)g_ptr_array_index(dirs, 0));
}

/* adds steamapps/common/@installdir when it exists; TRUE when added */
static gboolean
add_steam_installdir(
	GPtrArray       *list,
	LfInstallSource  source,
	const gchar     *steamapps,
	const gchar     *installdir,
	const gchar     *detail
){
	g_autofree gchar *relative = NULL;
	guint before;

	before = list->len;
	relative = g_build_filename("common", installdir, NULL);
	add_if_exists(list, source, steamapps, relative, detail);
	return list->len > before;
}

/*
 * gather_steam_library:
 * Order: the known app ids' manifests, then any other manifest naming
 * Daggerfall (future re-releases), then the conventional directory
 * names.  The first hit wins so one library yields one candidate.
 */
static void
gather_steam_library(
	GPtrArray       *list,
	LfInstallSource  source,
	const gchar     *library
){
	g_autofree gchar *steamapps = NULL;
	g_autofree gchar *detail = NULL;
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;
	guint i;

	steamapps = lf_fs_find_child_ci(library, "steamapps");
	if (steamapps == NULL)
		return;

	detail = g_strdup_printf("Steam library %s", library);

	/* the app manifest names the install directory exactly */
	for (i = 0; steam_app_ids[i] != NULL; i++) {
		g_autofree gchar *name = NULL;
		g_autofree gchar *manifest = NULL;
		g_autofree gchar *installdir = NULL;

		name = g_strdup_printf("appmanifest_%s.acf", steam_app_ids[i]);
		manifest = lf_fs_find_child_ci(steamapps, name);
		if (manifest == NULL)
			continue;
		installdir = steam_manifest_installdir(manifest, FALSE);
		if (installdir != NULL &&
		    add_steam_installdir(list, source, steamapps, installdir, detail))
			return;
	}

	/* any other manifest whose app name mentions Daggerfall */
	dir = g_dir_open(steamapps, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *manifest = NULL;
		g_autofree gchar *installdir = NULL;

		if (!g_str_has_prefix(entry, "appmanifest_") || !g_str_has_suffix(entry, ".acf"))
			continue;
		manifest = g_build_filename(steamapps, entry, NULL);
		installdir = steam_manifest_installdir(manifest, TRUE);
		if (installdir != NULL &&
		    add_steam_installdir(list, source, steamapps, installdir, detail))
			return;
	}

	for (i = 0; steam_fallback_dirs[i] != NULL; i++) {
		if (add_steam_installdir(list, source, steamapps, steam_fallback_dirs[i], detail))
			return;
	}
}

static void
gather_steam_root(
	GPtrArray       *list,
	GHashTable      *seen_libraries,
	LfInstallSource  source,
	const gchar     *root
){
	static const gchar * const vdf_locations[] = {
		"steamapps/libraryfolders.vdf",
		"config/libraryfolders.vdf",
		NULL
	};
	g_autoptr(GPtrArray) libraries = NULL;
	guint i;

	if (!g_file_test(root, G_FILE_TEST_IS_DIR))
		return;

	libraries = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(libraries, g_strdup(root));

	/* additional libraries (other drives) from libraryfolders.vdf */
	for (i = 0; vdf_locations[i] != NULL; i++) {
		g_autofree gchar *vdf = NULL;
		g_autofree gchar *contents = NULL;
		g_autoptr(GPtrArray) paths = NULL;
		guint j;

		vdf = lf_fs_resolve_ci(root, vdf_locations[i]);
		if (vdf == NULL || !g_file_get_contents(vdf, &contents, NULL, NULL))
			continue;

		paths = vdf_values_for_key(contents, "path");
		for (j = 0; j < paths->len; j++)
			g_ptr_array_add(libraries, g_strdup((const gchar *)g_ptr_array_index(paths, j)));
	}

	for (i = 0; i < libraries->len; i++) {
		const gchar *library;
		g_autofree gchar *canonical = NULL;

		library = (const gchar *)g_ptr_array_index(libraries, i);

		/* ~/.steam/steam is usually a symlink to ~/.local/share/Steam;
		 * visit each real library once */
		canonical = realpath(library, NULL);
		if (canonical == NULL)
			continue;
		if (g_hash_table_contains(seen_libraries, canonical))
			continue;
		g_hash_table_add(seen_libraries, g_strdup(canonical));

		gather_steam_library(list, source, library);
	}
}

static void
gather_steam(
	LfInstallLocator *self,
	GPtrArray        *list
){
	static const gchar * const native_roots[] = {
		".local/share/Steam", ".steam/steam", ".steam/root", NULL
	};
	static const gchar * const flatpak_roots[] = {
		".var/app/com.valvesoftware.Steam/.local/share/Steam",
		".var/app/com.valvesoftware.Steam/.steam/steam",
		NULL
	};
	g_autoptr(GHashTable) seen = NULL;
	guint i;

	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	for (i = 0; native_roots[i] != NULL; i++) {
		g_autofree gchar *root = NULL;

		root = g_build_filename(self->home_dir, native_roots[i], NULL);
		gather_steam_root(list, seen, LF_INSTALL_SOURCE_STEAM, root);
	}
	for (i = 0; flatpak_roots[i] != NULL; i++) {
		g_autofree gchar *root = NULL;

		root = g_build_filename(self->home_dir, flatpak_roots[i], NULL);
		gather_steam_root(list, seen, LF_INSTALL_SOURCE_STEAM_FLATPAK, root);
	}
}

/* --- Heroic (GOG) --- */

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
	if (!json_parser_load_from_file(parser, installed, NULL)) {
		g_debug("install locator: cannot parse %s", installed);
		return;
	}

	root = json_parser_get_root(parser);
	if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
		return;
	if (!json_object_has_member(json_node_get_object(root), "installed"))
		return;

	array = json_object_get_array_member(json_node_get_object(root), "installed");
	if (array == NULL)
		return;

	/* every GOG install is a candidate: validation recognizes Daggerfall
	 * by its ARENA2 contents, not by an app id that may change */
	for (i = 0; i < json_array_get_length(array); i++) {
		JsonNode *element;
		JsonObject *game;
		const gchar *install_path;
		g_autofree gchar *arena2 = NULL;

		element = json_array_get_element(array, i);
		if (!JSON_NODE_HOLDS_OBJECT(element))
			continue;
		game = json_node_get_object(element);
		if (!json_object_has_member(game, "install_path"))
			continue;

		install_path = json_object_get_string_member(game, "install_path");
		if (install_path != NULL)
			arena2 = lf_install_find_arena2(install_path);
		if (arena2 != NULL) {
			g_autofree gchar *detail = NULL;

			detail = g_strdup_printf("Heroic %s", installed);
			add_candidate(list, source, install_path, detail);
		}
	}
}

static void
gather_heroic(
	LfInstallLocator *self,
	GPtrArray        *list
){
	g_autofree gchar *native = NULL;
	g_autofree gchar *flatpak = NULL;
	g_autofree gchar *games = NULL;
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	native = g_build_filename(self->config_dir, "heroic", NULL);
	gather_heroic_config(list, LF_INSTALL_SOURCE_HEROIC, native);

	flatpak = g_build_filename(self->home_dir, ".var", "app",
	                           "com.heroicgameslauncher.hgl", "config", "heroic", NULL);
	gather_heroic_config(list, LF_INSTALL_SOURCE_HEROIC_FLATPAK, flatpak);

	/* Heroic's default install root, for installs it no longer tracks */
	games = g_build_filename(self->home_dir, "Games", "Heroic", NULL);
	dir = g_dir_open(games, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *lower = NULL;

		lower = g_ascii_strdown(entry, -1);
		if (strstr(lower, "daggerfall") != NULL) {
			g_autofree gchar *path = NULL;

			path = g_build_filename(games, entry, NULL);
			add_candidate(list, LF_INSTALL_SOURCE_HEROIC, path, "Heroic games directory");
		}
	}
}

/* --- Wine, Bottles, Lutris prefixes --- */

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

/* treats every subdirectory of @parent as a possible prefix */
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
	LfInstallLocator *self,
	GPtrArray        *list
){
	g_autofree gchar *wine = NULL;
	g_autofree gchar *bottles = NULL;
	g_autofree gchar *bottles_flatpak = NULL;
	g_autofree gchar *lutris_games = NULL;

	wine = g_build_filename(self->home_dir, ".wine", NULL);
	gather_prefix(list, wine);

	bottles = g_build_filename(self->data_dir, "bottles", "bottles", NULL);
	gather_prefix_dir(list, bottles);

	bottles_flatpak = g_build_filename(self->home_dir, ".var", "app",
	                                   "com.usebottles.bottles", "data",
	                                   "bottles", "bottles", NULL);
	gather_prefix_dir(list, bottles_flatpak);

	/* Lutris installs each game into ~/Games/<slug> with its prefix there */
	lutris_games = g_build_filename(self->home_dir, "Games", NULL);
	gather_prefix_dir(list, lutris_games);
}

/* --- Daggerfall Unity's configured path --- */

static void
gather_dfu(
	LfInstallLocator *self,
	GPtrArray        *list
){
	g_autofree gchar *ini = NULL;
	g_autofree gchar *contents = NULL;
	g_auto(GStrv) lines = NULL;
	guint i;

	ini = g_build_filename(self->config_dir, "unity3d", "Daggerfall Workshop",
	                       "Daggerfall Unity", "settings.ini", NULL);
	if (!g_file_get_contents(ini, &contents, NULL, NULL))
		return;

	/* "MyDaggerfallPath = /path/to/ARENA2" inside [Daggerfall] */
	lines = g_strsplit(contents, "\n", -1);
	for (i = 0; lines[i] != NULL; i++) {
		gchar *line;
		gchar *eq;

		line = g_strstrip(lines[i]);
		if (!g_str_has_prefix(line, "MyDaggerfallPath"))
			continue;
		eq = strchr(line, '=');
		if (eq == NULL)
			continue;

		add_candidate(list, LF_INSTALL_SOURCE_DFU, g_strstrip(eq + 1), ini);
		return;
	}
}

/* --- configured search paths and well-known directories --- */

static void
gather_search_paths(
	LfInstallLocator *self,
	GPtrArray        *list
){
	guint i;

	for (i = 0; self->search_paths != NULL && self->search_paths[i] != NULL; i++) {
		g_autofree gchar *path = NULL;

		path = lf_fs_expand_home(self->search_paths[i], self->home_dir);
		add_candidate(list, LF_INSTALL_SOURCE_SEARCH_PATH, path, "arena2.search-paths");
	}
}

static void
gather_standard(
	LfInstallLocator *self,
	GPtrArray        *list
){
	g_autofree gchar *xdg = NULL;
	guint i;

	xdg = g_build_filename(self->data_dir, "librefall", "arena2", NULL);
	add_candidate(list, LF_INSTALL_SOURCE_STANDARD, xdg, NULL);

	for (i = 0; home_relative_paths[i] != NULL; i++)
		add_if_exists(list, LF_INSTALL_SOURCE_STANDARD, self->home_dir,
		              home_relative_paths[i], NULL);

	for (i = 0; self->system_dirs != NULL && self->system_dirs[i] != NULL; i++)
		add_candidate(list, LF_INSTALL_SOURCE_STANDARD, self->system_dirs[i], NULL);
}

static gboolean
autodetect_disabled_by_env(void)
{
	const gchar *value;

	value = g_getenv(LF_INSTALL_NO_AUTODETECT_ENV);
	return value != NULL && value[0] != '\0' && g_strcmp0(value, "0") != 0;
}

/* explicit candidates, highest priority first */
static GPtrArray *
gather_explicit(LfInstallLocator *self)
{
	GPtrArray *list;
	const gchar *env;

	list = g_ptr_array_new_with_free_func(candidate_free);

	env = g_getenv(LF_INSTALL_ENV);
	if (env != NULL && env[0] != '\0') {
		g_auto(GStrv) parts = NULL;
		guint i;

		parts = g_strsplit(env, ":", -1);
		for (i = 0; parts[i] != NULL; i++) {
			g_autofree gchar *path = NULL;

			path = lf_fs_expand_home(parts[i], self->home_dir);
			add_candidate(list, LF_INSTALL_SOURCE_ENV, path, LF_INSTALL_ENV);
		}
	}

	add_candidate(list, LF_INSTALL_SOURCE_CLI, self->cli_path, "--arena2");
	add_candidate(list, LF_INSTALL_SOURCE_C_CONFIG, self->c_config_path, "config.c");
	add_candidate(list, LF_INSTALL_SOURCE_YAML_CONFIG, self->yaml_path, "arena2.path");
	return list;
}

static GPtrArray *
gather_autodetect(LfInstallLocator *self)
{
	GPtrArray *list;

	list = g_ptr_array_new_with_free_func(candidate_free);
	gather_steam(self, list);
	gather_heroic(self, list);
	gather_wine(self, list);
	gather_dfu(self, list);
	gather_search_paths(self, list);
	gather_standard(self, list);
	return list;
}

static gboolean
autodetect_enabled(LfInstallLocator *self)
{
	return self->autodetect && !autodetect_disabled_by_env();
}

/* --- GObject plumbing --- */

static void
lf_install_locator_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfInstallLocator *self;

	self = LF_INSTALL_LOCATOR(object);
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
	case PROP_SYSTEM_DIRS:
		g_value_set_boxed(value, self->system_dirs);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_install_locator_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfInstallLocator *self;

	self = LF_INSTALL_LOCATOR(object);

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
	case PROP_SYSTEM_DIRS:
		g_strfreev(self->system_dirs);
		self->system_dirs = g_value_get_boxed(value) != NULL ?
		                    g_value_dup_boxed(value) :
		                    g_strdupv((gchar **)default_system_dirs);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_install_locator_finalize(GObject *object)
{
	LfInstallLocator *self;

	self = LF_INSTALL_LOCATOR(object);
	g_free(self->home_dir);
	g_free(self->config_dir);
	g_free(self->data_dir);
	g_strfreev(self->system_dirs);
	g_free(self->cli_path);
	g_free(self->c_config_path);
	g_free(self->yaml_path);
	g_strfreev(self->search_paths);

	G_OBJECT_CLASS(lf_install_locator_parent_class)->finalize(object);
}

static void
lf_install_locator_class_init(LfInstallLocatorClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->get_property = lf_install_locator_get_property;
	object_class->set_property = lf_install_locator_set_property;
	object_class->finalize = lf_install_locator_finalize;

	/**
	 * LfInstallLocator:home-dir:
	 *
	 * Home directory searched for launchers (default: the real home).
	 */
	properties[PROP_HOME_DIR] = g_param_spec_string("home-dir", NULL,
		"Home directory searched for launchers", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LfInstallLocator:config-dir:
	 *
	 * XDG config directory (default: g_get_user_config_dir()).
	 */
	properties[PROP_CONFIG_DIR] = g_param_spec_string("config-dir", NULL,
		"XDG config directory", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LfInstallLocator:data-dir:
	 *
	 * XDG data directory (default: g_get_user_data_dir()).
	 */
	properties[PROP_DATA_DIR] = g_param_spec_string("data-dir", NULL,
		"XDG data directory", NULL,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	/**
	 * LfInstallLocator:system-dirs:
	 *
	 * System-wide directories checked last.
	 */
	properties[PROP_SYSTEM_DIRS] = g_param_spec_boxed("system-dirs", NULL,
		"System-wide directories checked last", G_TYPE_STRV,
		G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
lf_install_locator_init(LfInstallLocator *self)
{
	self->autodetect = TRUE;
}

/* --- public API --- */

LfInstallLocator *
lf_install_locator_new(void)
{
	return (LfInstallLocator *)g_object_new(LF_TYPE_INSTALL_LOCATOR, NULL);
}

void
lf_install_locator_set_explicit(
	LfInstallLocator *self,
	LfInstallSource   source,
	const gchar      *path
){
	gchar **slot;

	g_return_if_fail(LF_IS_INSTALL_LOCATOR(self));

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
		g_critical("lf_install_locator_set_explicit: %s is not an explicit source",
		           lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)source));
		return;
	}

	g_free(*slot);
	*slot = path != NULL ? lf_fs_expand_home(path, self->home_dir) : NULL;
}

void
lf_install_locator_set_autodetect(
	LfInstallLocator *self,
	gboolean          autodetect
){
	g_return_if_fail(LF_IS_INSTALL_LOCATOR(self));
	self->autodetect = autodetect;
}

void
lf_install_locator_set_search_paths(
	LfInstallLocator    *self,
	const gchar * const *paths
){
	g_return_if_fail(LF_IS_INSTALL_LOCATOR(self));

	g_strfreev(self->search_paths);
	self->search_paths = g_strdupv((gchar **)paths);
}

/* key used to report each ARENA2 directory once */
static gchar *
dedupe_key(LfInstall *install)
{
	const gchar *path;
	gchar *real;

	path = lf_install_get_arena2_path(install);
	if (path == NULL)
		path = lf_install_get_path(install);

	real = realpath(path, NULL);
	return real != NULL ? real : g_strdup(path);
}

GPtrArray *
lf_install_locator_scan(LfInstallLocator *self)
{
	g_autoptr(GPtrArray) explicit_list = NULL;
	g_autoptr(GPtrArray) auto_list = NULL;
	g_autoptr(GHashTable) seen = NULL;
	GPtrArray *result;
	guint i;

	g_return_val_if_fail(LF_IS_INSTALL_LOCATOR(self), NULL);

	result = g_ptr_array_new_with_free_func((GDestroyNotify)lf_install_unref);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	/* explicit sources are always listed, even when broken */
	explicit_list = gather_explicit(self);
	for (i = 0; i < explicit_list->len; i++) {
		Candidate *c;
		LfInstall *install;

		c = (Candidate *)g_ptr_array_index(explicit_list, i);
		install = lf_install_new(c->source, c->path, c->detail);
		g_hash_table_add(seen, dedupe_key(install));
		g_ptr_array_add(result, install);
	}

	if (!autodetect_enabled(self))
		return result;

	/* autodetected candidates are listed only when they hold data */
	auto_list = gather_autodetect(self);
	for (i = 0; i < auto_list->len; i++) {
		Candidate *c;
		g_autoptr(LfInstall) install = NULL;
		gchar *key;

		c = (Candidate *)g_ptr_array_index(auto_list, i);
		install = lf_install_new(c->source, c->path, c->detail);
		if (lf_install_get_status(install) == LF_INSTALL_STATUS_NOT_FOUND)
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
	GError       **error,
	gboolean       any_incomplete,
	const gchar   *headline,
	GString       *checked
){
	g_set_error(error, LF_ERROR,
	            any_incomplete ? LF_ERROR_INSTALL_INCOMPLETE : LF_ERROR_INSTALL_NOT_FOUND,
	            "%s\nChecked:\n%s"
	            "Set the Daggerfall data directory with one of:\n"
	            "  " LF_INSTALL_ENV "=/path/to/DAGGER/ARENA2\n"
	            "  librefall --arena2 /path/to/DAGGER/ARENA2\n"
	            "  arena2: { path: /path/to/DAGGER/ARENA2 } in config.yaml",
	            headline, checked->str);
}

LfInstall *
lf_install_locator_resolve(
	LfInstallLocator  *self,
	GError           **error
){
	g_autoptr(GPtrArray) explicit_list = NULL;
	g_autoptr(GPtrArray) auto_list = NULL;
	g_autoptr(GString) checked = NULL;
	gboolean any_incomplete;
	LfInstallSource decisive;
	gboolean have_explicit;
	guint i;

	g_return_val_if_fail(LF_IS_INSTALL_LOCATOR(self), NULL);

	checked = g_string_new(NULL);
	any_incomplete = FALSE;

	/* 1-3: the highest-priority explicit source decides on its own */
	explicit_list = gather_explicit(self);
	have_explicit = explicit_list->len > 0;
	decisive = have_explicit ?
	           ((Candidate *)g_ptr_array_index(explicit_list, 0))->source :
	           LF_INSTALL_SOURCE_STANDARD;

	for (i = 0; i < explicit_list->len; i++) {
		Candidate *c;
		g_autoptr(LfInstall) install = NULL;
		g_autofree gchar *line = NULL;

		c = (Candidate *)g_ptr_array_index(explicit_list, i);
		if (c->source != decisive)
			break;

		install = lf_install_new(c->source, c->path, c->detail);
		if (lf_install_is_valid(install)) {
			g_info("Daggerfall data: %s (from %s)",
			       lf_install_get_arena2_path(install),
			       lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)c->source));
			return g_steal_pointer(&install);
		}

		if (lf_install_get_status(install) == LF_INSTALL_STATUS_INCOMPLETE)
			any_incomplete = TRUE;
		line = lf_install_describe(install);
		g_string_append_printf(checked, "  %s\n", line);
		g_debug("install locator: rejected %s", line);
	}

	if (have_explicit) {
		g_autofree gchar *headline = NULL;

		headline = g_strdup_printf("The Daggerfall path from %s is not usable.",
		                           lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)decisive));
		set_failure(error, any_incomplete, headline, checked);
		return NULL;
	}

	/* 4: autodetection, first valid candidate wins */
	if (!autodetect_enabled(self)) {
		set_failure(error, FALSE,
		            "No Daggerfall path is configured and autodetection is disabled.",
		            checked);
		return NULL;
	}

	auto_list = gather_autodetect(self);
	for (i = 0; i < auto_list->len; i++) {
		Candidate *c;
		g_autoptr(LfInstall) install = NULL;

		c = (Candidate *)g_ptr_array_index(auto_list, i);
		install = lf_install_new(c->source, c->path, c->detail);
		if (lf_install_is_valid(install)) {
			g_info("Daggerfall data: %s (autodetected via %s)",
			       lf_install_get_arena2_path(install),
			       lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)c->source));
			return g_steal_pointer(&install);
		}

		if (lf_install_get_status(install) == LF_INSTALL_STATUS_INCOMPLETE) {
			g_autofree gchar *line = NULL;

			any_incomplete = TRUE;
			line = lf_install_describe(install);
			g_string_append_printf(checked, "  %s\n", line);
		} else {
			g_string_append_printf(checked, "  %-15s not-found  %s\n",
			                       lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)c->source),
			                       c->path);
		}
	}

	if (auto_list->len == 0)
		g_string_append(checked, "  Steam, Heroic, Wine/Bottles/Lutris, Daggerfall Unity, "
		                         "standard directories: nothing found\n");

	set_failure(error, any_incomplete, "No usable Daggerfall installation was found.", checked);
	return NULL;
}
