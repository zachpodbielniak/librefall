/*
 * test-asset-packs.c - the asset catalogue, store, Nexus client and loaders
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic: the XDG directories are isolated, NEXUS_API_KEY is unset,
 * archives are written here with libarchive, and "Nexus Mods" is a
 * SoupServer on 127.0.0.1 (a random port, its own thread and main
 * context) reached through assets.nexus-url.  Nothing contacts the real
 * site and no real key is read.
 *
 * What is checked: the built-in catalogue (unique ids, requirements
 * listed earlier, options that exist, the file choice, dependency
 * expansion, archive name inference); nxm:// parsing; installing a .zip
 * and a .7z, reinstalling atomically, refusing traversal, absolute
 * paths, escaping links, writing through a link and the size cap with
 * no partial pack left; a premium fetch end to end (the key reaches the
 * API only), a free account's message and the nxm:// install, HTTP
 * errors and malformed JSON as GErrors; the CLI (--fetch-assets exit
 * statuses, --assets-dir and assets.dir); and the loaders: .dfmod
 * directories, the world-pack check, the enemy sprites and the animal
 * frames from installed packs.
 */

#include <librefall.h>
#include <libsoup/soup.h>
#include <glib/gstdio.h>

#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#ifdef LF_HAS_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#include "fixtures/lf-test-packs.h"
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-dfmod.h"

#define TEST_KEY "test-key-not-real"
#define NXM_KEY "nxm-link-key"

/* ------------------------------------------------------------------ */
/* Archives                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
	const gchar *path;
	gchar        kind;  /* 'f' file, 'd' directory, 'l' symlink, 'h' hard link */
	const gchar *data;  /* file contents, or the link target */
	gsize        size;  /* 0: strlen(data) */
} Entry;

#ifdef LF_HAS_LIBARCHIVE
/* writes @entries as a zip, 7z or tar (pax) archive */
static void
write_archive(
	const gchar *path,
	const gchar *format,
	const Entry *entries,
	guint        n
){
	struct archive *a;
	guint i;

	a = archive_write_new();
	if (strcmp(format, "zip") == 0)
		g_assert_cmpint(archive_write_set_format_zip(a), ==, ARCHIVE_OK);
	else if (strcmp(format, "7z") == 0)
		g_assert_cmpint(archive_write_set_format_7zip(a), ==, ARCHIVE_OK);
	else
		g_assert_cmpint(archive_write_set_format_pax_restricted(a), ==, ARCHIVE_OK);
	g_assert_cmpint(archive_write_open_filename(a, path), ==, ARCHIVE_OK);
	for (i = 0; i < n; i++) {
		struct archive_entry *entry;
		gsize size;

		entry = archive_entry_new();
		archive_entry_set_pathname(entry, entries[i].path);
		size = 0;
		switch (entries[i].kind) {
		case 'd':
			archive_entry_set_filetype(entry, AE_IFDIR);
			archive_entry_set_perm(entry, 0755);
			break;
		case 'l':
			archive_entry_set_filetype(entry, AE_IFLNK);
			archive_entry_set_perm(entry, 0777);
			archive_entry_set_symlink(entry, entries[i].data);
			break;
		case 'h':
			archive_entry_set_filetype(entry, AE_IFREG);
			archive_entry_set_perm(entry, 0644);
			archive_entry_set_hardlink(entry, entries[i].data);
			archive_entry_set_size(entry, 0);
			break;
		default:
			size = entries[i].size != 0 ? entries[i].size : strlen(entries[i].data);
			archive_entry_set_filetype(entry, AE_IFREG);
			archive_entry_set_perm(entry, 0644);
			archive_entry_set_size(entry, (la_int64_t)size);
			break;
		}
		g_assert_cmpint(archive_write_header(a, entry), ==, ARCHIVE_OK);
		if (size > 0)
			g_assert_cmpint(archive_write_data(a, entries[i].data, size), ==, (la_ssize_t)size);
		archive_entry_free(entry);
	}
	g_assert_cmpint(archive_write_close(a), ==, ARCHIVE_OK);
	archive_write_free(a);
}
#endif

/* skips the test when this build cannot unpack archives */
static gboolean
need_libarchive(void)
{
#ifdef LF_HAS_LIBARCHIVE
	g_assert_true(lf_asset_store_can_extract());
	return TRUE;
#else
	g_assert_false(lf_asset_store_can_extract());
	g_test_skip("built without libarchive");
	return FALSE;
#endif
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* the names in @dir (sorted), for "nothing was left behind" checks */
static gchar *
dir_listing(const gchar *dir)
{
	g_autoptr(GPtrArray) names = NULL;
	GDir *handle;
	const gchar *entry;

	names = g_ptr_array_new_with_free_func(g_free);
	handle = g_dir_open(dir, 0, NULL);
	if (handle != NULL) {
		while ((entry = g_dir_read_name(handle)) != NULL)
			g_ptr_array_add(names, g_strdup(entry));
		g_dir_close(handle);
	}
	g_ptr_array_sort(names, compare_names);
	g_ptr_array_add(names, NULL);
	return g_strjoinv(",", (gchar **)names->pdata);
}

static gchar *
read_text(const gchar *path)
{
	gchar *text = NULL;

	if (!g_file_get_contents(path, &text, NULL, NULL))
		return NULL;
	return text;
}

/* ------------------------------------------------------------------ */
/* The catalogue                                                       */
/* ------------------------------------------------------------------ */

static void
test_catalog_builtin(void)
{
	LfAssetCatalog *catalog;
	GPtrArray *packs;
	g_autoptr(GHashTable) seen = NULL;
	g_autoptr(LfConfig) config = NULL;
	guint i;

	catalog = lf_asset_catalog_get_default();
	g_assert_nonnull(catalog);
	g_assert_cmpstr(lf_asset_catalog_get_game_domain(catalog), ==, "daggerfallunity");
	packs = lf_asset_catalog_get_packs(catalog);
	g_assert_cmpuint(packs->len, ==, 15);
	seen = g_hash_table_new(g_str_hash, g_str_equal);
	config = lf_config_new();
	for (i = 0; i < packs->len; i++) {
		LfAssetPack *pack;
		const gchar * const *requires;
		const gchar *option;
		guint j;

		pack = (LfAssetPack *)g_ptr_array_index(packs, i);
		g_assert_false(g_hash_table_contains(seen, lf_asset_pack_get_id(pack)));
		/* a requirement resolves, and it comes earlier (the load order) */
		requires = lf_asset_pack_get_requires(pack);
		for (j = 0; requires[j] != NULL; j++) {
			g_assert_nonnull(lf_asset_catalog_lookup(catalog, requires[j]));
			g_assert_true(g_hash_table_contains(seen, requires[j]));
		}
		g_hash_table_add(seen, (gpointer)lf_asset_pack_get_id(pack));
		g_assert_true(lf_asset_catalog_lookup_mod(catalog, lf_asset_pack_get_nexus_mod(pack)) == pack);
		/* the option that turns it on is a real option */
		option = lf_asset_pack_get_option(pack);
		if (option != NULL) {
			g_autofree gchar *property = g_strdup(option);

			g_strdelimit(property, ".", '-');
			g_assert_nonnull(g_object_class_find_property(G_OBJECT_GET_CLASS(config), property));
		}
	}
	/* Finding My Religion is a code mod: not in the catalogue */
	g_assert_null(lf_asset_catalog_lookup_mod(catalog, 344));
	g_assert_cmpstr(lf_asset_pack_get_option(lf_asset_catalog_lookup(catalog, "enemy-expansion")), ==,
	                "foes.expansion");
	g_assert_cmpstr(lf_asset_pack_get_option(lf_asset_catalog_lookup(catalog, "dream")), ==,
	                "world-pack.dream");
	g_assert_cmpuint(lf_asset_pack_get_nexus_mod(lf_asset_catalog_lookup(catalog, "dream")), ==, 5);
}

static gint
index_of(
	GPtrArray   *packs,
	const gchar *id
){
	guint i;

	for (i = 0; i < packs->len; i++) {
		if (g_strcmp0(lf_asset_pack_get_id((LfAssetPack *)g_ptr_array_index(packs, i)), id) == 0)
			return (gint)i;
	}
	return -1;
}

static void
test_catalog_resolve(void)
{
	LfAssetCatalog *catalog;
	g_autoptr(GPtrArray) cities = NULL;
	g_autoptr(GPtrArray) all = NULL;
	g_autoptr(GPtrArray) two = NULL;
	g_autoptr(GPtrArray) world = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *none;

	catalog = lf_asset_catalog_get_default();
	cities = lf_asset_catalog_resolve(catalog, "beautiful-cities", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(cities->len, ==, 8);
	g_assert_cmpint(index_of(cities, "beautiful-cities"), ==, 7);
	g_assert_cmpint(index_of(cities, "rmb-resource-pack"), >=, 0);
	g_assert_cmpint(index_of(cities, "windmills"), <, index_of(cities, "beautiful-cities"));
	g_assert_cmpint(index_of(cities, "new-paintings"), <, index_of(cities, "beautiful-cities"));
	g_assert_cmpint(index_of(cities, "world-of-daggerfall"), ==, -1);

	world = lf_asset_catalog_resolve(catalog, "world-of-daggerfall,expanded-textures", &error);
	g_assert_no_error(error);
	/*
	 * World of Daggerfall requires the villages pack, and that pack
	 * requires Rosy's Resources, New Paintings, the windmills, the
	 * harvestable crops and Fixed Desert Architecture.  Catalogue
	 * order puts every requirement first, so expanded textures is
	 * third.
	 */
	g_assert_cmpuint(world->len, ==, 9);
	g_assert_cmpint(index_of(world, "rmb-resource-pack"), ==, 0);
	g_assert_cmpint(index_of(world, "expanded-textures"), ==, 2);
	g_assert_cmpint(index_of(world, "rosys-resources"), <, index_of(world, "beautiful-villages"));
	g_assert_cmpint(index_of(world, "new-paintings"), <, index_of(world, "beautiful-villages"));
	g_assert_cmpint(index_of(world, "beautiful-villages"), <, index_of(world, "world-of-daggerfall"));
	g_assert_cmpint(index_of(world, "beautiful-cities"), ==, -1);

	all = lf_asset_catalog_resolve(catalog, "all", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(all->len, ==, 15);

	two = lf_asset_catalog_resolve(catalog, " fishguard , windmills ,", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(two->len, ==, 2);
	g_assert_cmpint(index_of(two, "windmills"), <, index_of(two, "fishguard"));

	none = lf_asset_catalog_resolve(catalog, "windmills,no-such-pack", &error);
	g_assert_null(none);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "no-such-pack"));
	g_clear_error(&error);
	none = lf_asset_catalog_resolve(catalog, " , ", &error);
	g_assert_null(none);
	g_assert_error(error, LF_ERROR, LF_ERROR_CONFIG);
}

static LfNexusFile *
nexus_file(
	guint        id,
	const gchar *name,
	const gchar *category,
	gint64       uploaded
){
	LfNexusFile *file;

	file = g_new0(LfNexusFile, 1);
	file->file_id = id;
	file->name = g_strdup(name);
	file->category = g_strdup(category);
	file->uploaded = uploaded;
	file->version = g_strdup_printf("v%u", id);
	return file;
}

static void
test_catalog_files(void)
{
	LfAssetCatalog *catalog;
	LfAssetPack *wod;
	LfAssetPack *windmills;
	LfAssetPack *rosy;
	LfAssetPack *paintings;
	LfAssetPack *det;
	LfAssetPack *enemies;
	LfAssetPack *dream;
	g_autoptr(GPtrArray) files = NULL;
	g_autofree gchar *url = NULL;
	g_autofree gchar *tab = NULL;
	LfNexusFile *picked;

	catalog = lf_asset_catalog_get_default();
	wod = lf_asset_catalog_lookup(catalog, "world-of-daggerfall");
	windmills = lf_asset_catalog_lookup(catalog, "windmills");
	rosy = lf_asset_catalog_lookup(catalog, "rosys-resources");
	paintings = lf_asset_catalog_lookup(catalog, "new-paintings");
	det = lf_asset_catalog_lookup(catalog, "expanded-textures");
	enemies = lf_asset_catalog_lookup(catalog, "enemy-expansion");
	dream = lf_asset_catalog_lookup(catalog, "dream");

	g_assert_true(lf_asset_pack_matches_file(wod, "World of Daggerfall"));
	g_assert_true(lf_asset_pack_matches_file(wod, "World of Daggerfall 1.3"));
	g_assert_false(lf_asset_pack_matches_file(wod, "World of Daggerfall - Android"));
	g_assert_false(lf_asset_pack_matches_file(wod, "World of Daggerfall (OSX)"));
	g_assert_true(lf_asset_pack_matches_file(windmills, "Windmills of Daggerfall (Windows)(Linux)(Mac)"));
	g_assert_false(lf_asset_pack_matches_file(windmills, "Windmills of Daggerfall (Android)"));
	/* a typographic apostrophe folds away like the plain one */
	g_assert_true(lf_asset_pack_matches_file(rosy, "Rosy\xe2\x80\x99s Resources (Linux)"));
	g_assert_false(lf_asset_pack_matches_file(rosy, "Rosy's Resources (Windows)"));
	g_assert_true(lf_asset_pack_matches_file(paintings, "New Paintings"));
	g_assert_false(lf_asset_pack_matches_file(paintings, "New Paintings HD"));
	g_assert_true(lf_asset_pack_matches_file(det, "DET - Standard release"));
	g_assert_false(lf_asset_pack_matches_file(enemies, "Daggerfall Enemy Expansion Sans Spiders"));
	g_assert_true(lf_asset_pack_matches_file(enemies, "Daggerfall Enemy Expansion"));
	g_assert_true(lf_asset_pack_matches_file(dream, "B) DREAM 2026 v2.0 - Linux"));
	g_assert_false(lf_asset_pack_matches_file(dream, "A) DREAM 2026 v2.0 - Windows"));
	g_assert_false(lf_asset_pack_matches_file(dream, "B) DREAM - MCP 2026 - Linux"));
	g_assert_false(lf_asset_pack_matches_file(dream, "DREAM 90s Linux"));

	/* the newest MAIN file that matches */
	files = g_ptr_array_new_with_free_func((GDestroyNotify)lf_nexus_file_free);
	g_ptr_array_add(files, nexus_file(1, "World of Daggerfall", "MAIN", 100));
	g_ptr_array_add(files, nexus_file(2, "World of Daggerfall", "OLD_VERSION", 900));
	g_ptr_array_add(files, nexus_file(3, "World of Daggerfall - Android", "MAIN", 800));
	g_ptr_array_add(files, nexus_file(4, "World of Daggerfall", "MAIN", 500));
	g_ptr_array_add(files, nexus_file(5, "Something Else", "MAIN", 700));
	picked = lf_nexus_pick_file(wod, files);
	g_assert_nonnull(picked);
	g_assert_cmpuint(picked->file_id, ==, 4);
	g_assert_null(lf_nexus_pick_file(windmills, files));

	url = lf_asset_pack_files_url(wod, 4);
	g_assert_cmpstr(url, ==, "https://www.nexusmods.com/daggerfallunity/mods/249?tab=files&file_id=4");
	tab = lf_asset_pack_files_url(wod, 0);
	g_assert_cmpstr(tab, ==, "https://www.nexusmods.com/daggerfallunity/mods/249?tab=files");
}

static void
test_catalog_infer(void)
{
	LfAssetCatalog *catalog;
	LfAssetPack *pack;
	gchar *version;

	catalog = lf_asset_catalog_get_default();
	pack = lf_asset_catalog_infer_file(catalog, "/downloads/World of Daggerfall-249-1-3-1-1700000000.7z",
	                                   &version);
	g_assert_nonnull(pack);
	g_assert_cmpstr(lf_asset_pack_get_id(pack), ==, "world-of-daggerfall");
	g_assert_cmpstr(version, ==, "1.3.1");
	g_free(version);

	/* a name with dashes and numbers of its own */
	pack = lf_asset_catalog_infer_file(catalog, "DET - Standard release-307-2-0-1690000000.ZIP", &version);
	g_assert_nonnull(pack);
	g_assert_cmpstr(lf_asset_pack_get_id(pack), ==, "expanded-textures");
	g_assert_cmpstr(version, ==, "2.0");
	g_free(version);

	pack = lf_asset_catalog_infer_file(catalog, "Village of Fishguard-584-1700000000.rar", &version);
	g_assert_nonnull(pack);
	g_assert_cmpstr(lf_asset_pack_get_id(pack), ==, "fishguard");
	g_assert_null(version);

	g_assert_null(lf_asset_catalog_infer_file(catalog, "random.7z", NULL));
	g_assert_null(lf_asset_catalog_infer_file(catalog, "Mystery-99999-1-0-1700000000.7z", NULL));
	g_assert_null(lf_asset_catalog_infer_file(catalog, "World of Daggerfall-249-1-3-1700000000.tar.exe", NULL));
	g_assert_null(lf_asset_catalog_infer_file(catalog, "World of Daggerfall-249-1-3-now.7z", NULL));
}

static void
test_nxm_parse(void)
{
	g_autoptr(GError) error = NULL;
	gchar *key;
	gint64 expires;
	guint mod;
	guint file;

	g_assert_true(lf_nexus_parse_nxm("nxm://daggerfallunity/mods/249/files/1234?key=abc&expires=1700000000&user_id=9",
	                                 "daggerfallunity", &mod, &file, &key, &expires, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(mod, ==, 249);
	g_assert_cmpuint(file, ==, 1234);
	g_assert_cmpstr(key, ==, "abc");
	g_assert_cmpint(expires, ==, 1700000000);
	g_free(key);

	/* a premium link carries no key */
	g_assert_true(lf_nexus_parse_nxm("nxm://DaggerfallUnity/mods/33/files/7", "daggerfallunity",
	                                 &mod, &file, &key, &expires, &error));
	g_assert_null(key);
	g_assert_cmpint(expires, ==, 0);

	g_assert_false(lf_nexus_parse_nxm("nxm://skyrim/mods/1/files/2", "daggerfallunity",
	                                  &mod, &file, &key, &expires, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(lf_nexus_parse_nxm("https://daggerfallunity/mods/1/files/2", NULL,
	                                  &mod, &file, &key, &expires, &error));
	g_clear_error(&error);
	g_assert_false(lf_nexus_parse_nxm("nxm://daggerfallunity/mods/x/files/2", NULL,
	                                  &mod, &file, &key, &expires, &error));
	g_clear_error(&error);
	g_assert_false(lf_nexus_parse_nxm("nxm://daggerfallunity/mods/1/files/2/extra", NULL,
	                                  &mod, &file, &key, &expires, &error));
	g_clear_error(&error);
	g_assert_false(lf_nexus_parse_nxm("nxm://daggerfallunity/mods/1/files/2?key=k&expires=soon", NULL,
	                                  &mod, &file, &key, &expires, &error));
	g_assert_null(key);
	g_clear_error(&error);
	g_assert_false(lf_nexus_parse_nxm(NULL, NULL, &mod, &file, NULL, NULL, &error));
	g_clear_error(&error);
}

/* ------------------------------------------------------------------ */
/* The store                                                           */
/* ------------------------------------------------------------------ */

static void
test_store_dirs(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *fallback = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *home = NULL;
	g_autofree gchar *from_yaml = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(GPtrArray) none = NULL;

	config = lf_config_new();
	fallback = lf_asset_store_default_dir(config);
	expected = g_build_filename(g_get_user_data_dir(), "librefall", "assets", NULL);
	g_assert_cmpstr(fallback, ==, expected);

	/* -s assets.dir=~/x and the YAML key both expand the home directory */
	g_assert_true(lf_config_set_from_string(config, "assets.dir", "~/lf-assets", &error));
	g_assert_no_error(error);
	home = lf_asset_store_default_dir(config);
	g_free(expected);
	expected = g_build_filename(g_get_home_dir(), "lf-assets", NULL);
	g_assert_cmpstr(home, ==, expected);
	g_assert_true(lf_config_load_yaml_data(config, "assets:\n  dir: /srv/lf-assets\n", -1, &error));
	g_assert_no_error(error);
	from_yaml = lf_asset_store_default_dir(config);
	g_assert_cmpstr(from_yaml, ==, "/srv/lf-assets");

	store = lf_asset_store_new("/no/such/lf-assets-dir");
	none = lf_asset_store_list_installed(store, lf_asset_catalog_get_default());
	g_assert_cmpuint(none->len, ==, 0);
	g_assert_null(lf_asset_store_get_manifest(store, "windmills"));
	g_assert_null(lf_asset_store_get_manifest(store, "../etc"));
}

#ifdef LF_HAS_LIBARCHIVE
static const Entry pack_v1[] = {
	{ "Windmills/", 'd', NULL, 0 },
	{ "Windmills/windmills.txt", 'f', "first", 0 },
	{ "Windmills/WorldData/note.txt", 'f', "world", 0 },
	{ "./Windmills/old.txt", 'f', "old", 0 }
};

static const Entry pack_v2[] = {
	{ "Windmills\\windmills.txt", 'f', "second", 0 },
	{ "Windmills/new.txt", 'f', "new", 0 }
};
#endif

static void
install_format(const gchar *format)
{
#ifdef LF_HAS_LIBARCHIVE
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *archive = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *listing = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(LfAssetManifest) reread = NULL;
	g_autoptr(GPtrArray) installed = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) world = NULL;

	root = g_dir_make_tmp("lf-asset-install-XXXXXX", NULL);
	dir = g_build_filename(root, "assets", NULL);
	name = g_strdup_printf("Windmills of Daggerfall-33-1-0-1700000000.%s", format);
	archive = g_build_filename(root, name, NULL);
	write_archive(archive, format, pack_v1, G_N_ELEMENTS(pack_v1));

	store = lf_asset_store_new(dir);
	manifest = lf_asset_store_install_archive(store, "windmills", archive, 33, 77, NULL, "1.0", &error);
	g_assert_no_error(error);
	g_assert_nonnull(manifest);
	g_assert_cmpstr(manifest->id, ==, "windmills");
	g_assert_cmpuint(manifest->file_id, ==, 77);
	g_assert_cmpstr(manifest->file_name, ==, name);

	path = g_build_filename(dir, "windmills", "Windmills", "windmills.txt", NULL);
	text = read_text(path);
	g_assert_cmpstr(text, ==, "first");

	reread = lf_asset_store_get_manifest(store, "windmills");
	g_assert_nonnull(reread);
	g_assert_cmpuint(reread->nexus_mod, ==, 33);
	g_assert_cmpuint(reread->file_id, ==, 77);
	g_assert_cmpstr(reread->version, ==, "1.0");
	g_assert_cmpstr(reread->file_name, ==, name);
	g_assert_cmpint(reread->installed, >, 0);

	installed = lf_asset_store_list_installed(store, lf_asset_catalog_get_default());
	g_assert_cmpuint(installed->len, ==, 1);
	world = lf_asset_store_find_dirs_named(store, "windmills", "worlddata");
	g_assert_cmpuint(g_strv_length(world), ==, 1);
	g_assert_true(g_str_has_suffix(world[0], "Windmills/WorldData"));

	/* only the pack: no staging directory is left */
	listing = dir_listing(dir);
	g_assert_cmpstr(listing, ==, "windmills");
	lf_td_rm_rf(root);
#else
	(void)format;
	need_libarchive();
#endif
}

static void
test_store_zip(void)
{
	if (need_libarchive())
		install_format("zip");
}

static void
test_store_7z(void)
{
	if (need_libarchive())
		install_format("7z");
}

static void
test_store_reinstall(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry broken[] = {
		{ "Windmills/fine.txt", 'f', "fine", 0 },
		{ "../escape.txt", 'f', "bad", 0 }
	};
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *v1 = NULL;
	g_autofree gchar *v2 = NULL;
	g_autofree gchar *v3 = NULL;
	g_autofree gchar *old_file = NULL;
	g_autofree gchar *new_file = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *listing = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) first = NULL;
	g_autoptr(LfAssetManifest) second = NULL;
	g_autoptr(LfAssetManifest) third = NULL;
	g_autoptr(LfAssetManifest) kept = NULL;
	g_autoptr(GError) error = NULL;

	if (!need_libarchive())
		return;
	root = g_dir_make_tmp("lf-asset-reinstall-XXXXXX", NULL);
	dir = g_build_filename(root, "assets", NULL);
	v1 = g_build_filename(root, "v1.zip", NULL);
	v2 = g_build_filename(root, "v2.zip", NULL);
	v3 = g_build_filename(root, "v3.tar", NULL);
	write_archive(v1, "zip", pack_v1, G_N_ELEMENTS(pack_v1));
	write_archive(v2, "zip", pack_v2, G_N_ELEMENTS(pack_v2));
	write_archive(v3, "tar", broken, G_N_ELEMENTS(broken));
	store = lf_asset_store_new(dir);

	first = lf_asset_store_install_archive(store, "windmills", v1, 33, 1, NULL, "1.0", &error);
	g_assert_no_error(error);
	second = lf_asset_store_install_archive(store, "windmills", v2, 33, 2, NULL, "2.0", &error);
	g_assert_no_error(error);
	g_assert_cmpuint(second->file_id, ==, 2);

	/* the old tree is gone, not merged; a backslash path became a directory */
	old_file = g_build_filename(dir, "windmills", "Windmills", "old.txt", NULL);
	new_file = g_build_filename(dir, "windmills", "Windmills", "windmills.txt", NULL);
	g_assert_false(g_file_test(old_file, G_FILE_TEST_EXISTS));
	text = read_text(new_file);
	g_assert_cmpstr(text, ==, "second");

	/* a broken update leaves the installed version as it was */
	third = lf_asset_store_install_archive(store, "windmills", v3, 33, 3, NULL, "3.0", &error);
	g_assert_null(third);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	kept = lf_asset_store_get_manifest(store, "windmills");
	g_assert_nonnull(kept);
	g_assert_cmpuint(kept->file_id, ==, 2);
	g_free(text);
	text = read_text(new_file);
	g_assert_cmpstr(text, ==, "second");
	listing = dir_listing(dir);
	g_assert_cmpstr(listing, ==, "windmills");
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

#ifdef LF_HAS_LIBARCHIVE
/* @entries must fail to install and leave nothing behind */
static void
assert_refused(
	const gchar *label,
	const Entry *entries,
	guint        n,
	guint64      max_bytes
){
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *archive = NULL;
	g_autofree gchar *listing = NULL;
	g_autofree gchar *outside = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(GError) error = NULL;

	g_test_message("refused: %s", label);
	root = g_dir_make_tmp("lf-asset-refuse-XXXXXX", NULL);
	dir = g_build_filename(root, "assets", NULL);
	archive = g_build_filename(root, "bad.tar", NULL);
	write_archive(archive, "tar", entries, n);
	store = lf_asset_store_new(dir);
	if (max_bytes != 0)
		lf_asset_store_set_limits(store, max_bytes, 0);
	manifest = lf_asset_store_install_archive(store, "fishguard", archive, 584, 0, NULL, NULL, &error);
	g_assert_null(manifest);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_null(lf_asset_store_get_manifest(store, "fishguard"));
	listing = dir_listing(dir);
	g_assert_cmpstr(listing, ==, "");
	/* nothing escaped next to the assets directory */
	g_free(listing);
	listing = dir_listing(root);
	g_assert_cmpstr(listing, ==, "assets,bad.tar");
	outside = g_build_filename(g_get_tmp_dir(), "lf-abs-escape.txt", NULL);
	g_assert_false(g_file_test(outside, G_FILE_TEST_EXISTS));
	lf_td_rm_rf(root);
}
#endif

static void
test_store_refuses(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry dotdot[] = {
		{ "pack/ok.txt", 'f', "ok", 0 },
		{ "pack/../../escape.txt", 'f', "bad", 0 }
	};
	static const Entry absolute[] = {
		{ "pack/ok.txt", 'f', "ok", 0 },
		{ "/tmp/lf-abs-escape.txt", 'f', "bad", 0 }
	};
	static const Entry link_out[] = {
		{ "pack/ok.txt", 'f', "ok", 0 },
		{ "pack/up", 'l', "../..", 0 }
	};
	static const Entry link_absolute[] = {
		{ "pack/etc", 'l', "/etc", 0 }
	};
	/* a downward link is allowed, but nothing is written through it */
	static const Entry write_through[] = {
		{ "pack/real/", 'd', NULL, 0 },
		{ "pack/alias", 'l', "real", 0 },
		{ "pack/alias/file.txt", 'f', "through", 0 }
	};
	static const Entry hardlink_out[] = {
		{ "pack/ok.txt", 'f', "ok", 0 },
		{ "pack/copy.txt", 'h', "../outside.txt", 0 }
	};
	static const Entry too_big[] = {
		{ "pack/big.txt", 'f', "0123456789abcdef", 0 }
	};

	if (!need_libarchive())
		return;
	assert_refused("..", dotdot, G_N_ELEMENTS(dotdot), 0);
	assert_refused("absolute", absolute, G_N_ELEMENTS(absolute), 0);
	assert_refused("link out", link_out, G_N_ELEMENTS(link_out), 0);
	assert_refused("absolute link", link_absolute, G_N_ELEMENTS(link_absolute), 0);
	assert_refused("write through a link", write_through, G_N_ELEMENTS(write_through), 0);
	assert_refused("hard link out", hardlink_out, G_N_ELEMENTS(hardlink_out), 0);
	assert_refused("size cap", too_big, G_N_ELEMENTS(too_big), 8);
#else
	need_libarchive();
#endif
}

static void
test_store_links_inside(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry fine[] = {
		{ "pack/data/a.txt", 'f', "alpha", 0 },
		{ "pack/copy.txt", 'h', "pack/data/a.txt", 0 },
		{ "pack/alias.txt", 'l', "data/a.txt", 0 }
	};
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *archive = NULL;
	g_autofree gchar *copy = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(GError) error = NULL;

	if (!need_libarchive())
		return;
	root = g_dir_make_tmp("lf-asset-links-XXXXXX", NULL);
	dir = g_build_filename(root, "assets", NULL);
	archive = g_build_filename(root, "fine.tar", NULL);
	write_archive(archive, "tar", fine, G_N_ELEMENTS(fine));
	store = lf_asset_store_new(dir);
	manifest = lf_asset_store_install_archive(store, "fishguard", archive, 584, 0, NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(manifest);
	copy = g_build_filename(manifest->path, "pack", "copy.txt", NULL);
	text = read_text(copy);
	g_assert_cmpstr(text, ==, "alpha");
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

/* ------------------------------------------------------------------ */
/* A fake Nexus Mods                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
	GMutex        lock;
	GCond         cond;
	gboolean      ready;
	GThread      *thread;
	GMainContext *context;
	GMainLoop    *loop;
	gchar        *base;

	/* behaviour */
	gboolean      premium;
	gboolean      files_error;
	gboolean      files_malformed;
	gboolean      refuse_key;
	GBytes       *archive;

	/* what was seen */
	gchar        *api_key;
	gboolean      cdn_saw_key;
	gchar        *nxm_key;
	guint         downloads;
} FakeNexus;

static void
respond(
	SoupServerMessage *message,
	guint              status,
	const gchar       *body
){
	soup_server_message_set_status(message, status, NULL);
	soup_server_message_set_response(message, "application/json", SOUP_MEMORY_COPY, body, strlen(body));
}

static void
fake_handle(
	SoupServer        *server,
	SoupServerMessage *message,
	const gchar       *path,
	GHashTable        *query,
	gpointer           user_data
){
	FakeNexus *fake;
	SoupMessageHeaders *headers;
	const gchar *key;

	(void)server;
	fake = (FakeNexus *)user_data;
	headers = soup_server_message_get_request_headers(message);
	key = soup_message_headers_get_one(headers, "apikey");

	if (g_str_has_prefix(path, "/cdn/")) {
		gconstpointer data;
		gsize size;

		g_mutex_lock(&fake->lock);
		fake->downloads++;
		if (key != NULL)
			fake->cdn_saw_key = TRUE;
		g_mutex_unlock(&fake->lock);
		data = g_bytes_get_data(fake->archive, &size);
		soup_server_message_set_status(message, 200, NULL);
		soup_server_message_set_response(message, "application/octet-stream", SOUP_MEMORY_COPY,
		                                 (const gchar *)data, size);
		return;
	}

	g_mutex_lock(&fake->lock);
	g_free(fake->api_key);
	fake->api_key = g_strdup(key);
	g_mutex_unlock(&fake->lock);
	if (fake->refuse_key || g_strcmp0(key, TEST_KEY) != 0) {
		respond(message, 401, "{\"message\":\"Please provide a valid API Key\"}");
		return;
	}
	if (g_strcmp0(path, "/v1/users/validate.json") == 0) {
		respond(message, 200, fake->premium ?
		        "{\"user_id\":1,\"name\":\"tester\",\"is_premium\":true,\"is_supporter\":true}" :
		        "{\"user_id\":1,\"name\":\"tester\",\"is_premium\":false,\"is_supporter\":false}");
		return;
	}
	if (g_strcmp0(path, "/v1/games/daggerfallunity/mods/33/files.json") == 0) {
		if (fake->files_error) {
			respond(message, 500, "{\"message\":\"boom\"}");
			return;
		}
		if (fake->files_malformed) {
			respond(message, 200, "{\"files\": [ {\"file_id\": ");
			return;
		}
		respond(message, 200,
		        "{\"files\":["
		        "{\"file_id\":9,\"name\":\"Windmills of Daggerfall (Windows)(Linux)(Mac)\",\"version\":\"0.9\","
		        "\"category_name\":\"MAIN\",\"file_name\":\"Windmills-33-0-9-50.zip\",\"uploaded_timestamp\":50},"
		        "{\"file_id\":10,\"name\":\"Windmills of Daggerfall (Windows)(Linux)(Mac)\",\"version\":\"1.0\","
		        "\"category_name\":\"MAIN\",\"file_name\":\"../Windmills-33-1-0-100.zip\",\"uploaded_timestamp\":100,"
		        "\"size_in_bytes\":null},"
		        "{\"file_id\":11,\"name\":\"Windmills of Daggerfall (Android)\",\"version\":\"1.1\","
		        "\"category_name\":\"MAIN\",\"file_name\":\"Windmills-Android.zip\",\"uploaded_timestamp\":200},"
		        "{\"name\":\"no id\"},"
		        "{\"file_id\":12,\"name\":\"Windmills of Daggerfall (Windows)(Linux)(Mac)\",\"version\":\"2.0\","
		        "\"category_name\":\"OLD_VERSION\",\"uploaded_timestamp\":300}"
		        "],\"file_updates\":[]}");
		return;
	}
	if (g_str_has_prefix(path, "/v1/games/daggerfallunity/mods/33/files/") &&
	    g_str_has_suffix(path, "/download_link.json")) {
		const gchar *nxm;
		g_autofree gchar *body = NULL;

		nxm = query != NULL ? (const gchar *)g_hash_table_lookup(query, "key") : NULL;
		if (nxm != NULL) {
			g_mutex_lock(&fake->lock);
			g_free(fake->nxm_key);
			fake->nxm_key = g_strdup(nxm);
			g_mutex_unlock(&fake->lock);
		}
		if (!fake->premium && (g_strcmp0(nxm, NXM_KEY) != 0 ||
		                       g_strcmp0((const gchar *)g_hash_table_lookup(query, "expires"), "4000000000") != 0)) {
			respond(message, 403, "{\"message\":\"You don't have permission to get download links from the "
			        "API without visting nexusmods.com - this is for premium users only.\"}");
			return;
		}
		body = g_strdup_printf("[{\"name\":\"Nexus CDN\",\"short_name\":\"Nexus CDN\","
		                       "\"URI\":\"%s/cdn/windmills.zip?md5=x&expires=1\"}]", fake->base);
		respond(message, 200, body);
		return;
	}
	if (g_str_has_suffix(path, "/files.json")) {
		respond(message, 200, "{\"files\":[],\"file_updates\":[]}");
		return;
	}
	respond(message, 404, "{\"message\":\"No Mod Found\"}");
}

static gboolean
fake_quit(gpointer data)
{
	g_main_loop_quit((GMainLoop *)data);
	return G_SOURCE_REMOVE;
}

static gpointer
fake_thread(gpointer data)
{
	FakeNexus *fake;
	g_autoptr(SoupServer) server = NULL;
	g_autoptr(GError) error = NULL;
	GSList *uris;

	fake = (FakeNexus *)data;
	g_main_context_push_thread_default(fake->context);
	server = soup_server_new(NULL, NULL);
	soup_server_add_handler(server, NULL, fake_handle, fake, NULL);
	g_assert_true(soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error));
	g_assert_no_error(error);
	uris = soup_server_get_uris(server);
	g_assert_nonnull(uris);

	g_mutex_lock(&fake->lock);
	fake->base = g_strdup_printf("http://127.0.0.1:%d", g_uri_get_port((GUri *)uris->data));
	fake->ready = TRUE;
	g_cond_signal(&fake->cond);
	g_mutex_unlock(&fake->lock);
	g_slist_free_full(uris, (GDestroyNotify)g_uri_unref);

	g_main_loop_run(fake->loop);
	soup_server_disconnect(server);
	g_main_context_pop_thread_default(fake->context);
	return NULL;
}

/* the archive the CDN serves: one Windmills .txt */
static GBytes *
fake_archive(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry entries[] = {
		{ "Windmills/windmills.txt", 'f', "served", 0 }
	};
	g_autofree gchar *root = NULL;
	g_autofree gchar *path = NULL;
	gchar *data;
	gsize size;

	root = g_dir_make_tmp("lf-fake-nexus-XXXXXX", NULL);
	path = g_build_filename(root, "windmills.zip", NULL);
	write_archive(path, "zip", entries, G_N_ELEMENTS(entries));
	g_assert_true(g_file_get_contents(path, &data, &size, NULL));
	lf_td_rm_rf(root);
	return g_bytes_new_take(data, size);
#else
	return g_bytes_new_static("not an archive", 14);
#endif
}

static FakeNexus *
fake_start(gboolean premium)
{
	FakeNexus *fake;

	fake = g_new0(FakeNexus, 1);
	g_mutex_init(&fake->lock);
	g_cond_init(&fake->cond);
	fake->premium = premium;
	fake->archive = fake_archive();
	fake->context = g_main_context_new();
	fake->loop = g_main_loop_new(fake->context, FALSE);
	fake->thread = g_thread_new("fake-nexus", fake_thread, fake);
	g_mutex_lock(&fake->lock);
	while (!fake->ready)
		g_cond_wait(&fake->cond, &fake->lock);
	g_mutex_unlock(&fake->lock);
	return fake;
}

static void
fake_stop(FakeNexus *fake)
{
	GSource *source;

	source = g_idle_source_new();
	g_source_set_callback(source, fake_quit, fake->loop, NULL);
	g_source_attach(source, fake->context);
	g_source_unref(source);
	g_thread_join(fake->thread);
	g_main_loop_unref(fake->loop);
	g_main_context_unref(fake->context);
	g_bytes_unref(fake->archive);
	g_free(fake->base);
	g_free(fake->api_key);
	g_free(fake->nxm_key);
	g_mutex_clear(&fake->lock);
	g_cond_clear(&fake->cond);
	g_free(fake);
}

static LfNexusClient *
fake_client(FakeNexus *fake)
{
	g_autofree gchar *base = NULL;

	/* a trailing slash on the URL is dropped */
	base = g_strconcat(fake->base, "/", NULL);
	return lf_nexus_client_new(base, TEST_KEY, "daggerfallunity");
}

static void
test_nexus_premium(void)
{
	FakeNexus *fake;
	g_autoptr(LfNexusClient) client = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(LfAssetManifest) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *name = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *listing = NULL;
	gboolean premium;
	gboolean up_to_date;

	if (!need_libarchive())
		return;
	fake = fake_start(TRUE);
	client = fake_client(fake);
	g_assert_true(lf_nexus_client_validate(client, &premium, &name, &error));
	g_assert_no_error(error);
	g_assert_true(premium);
	g_assert_cmpstr(name, ==, "tester");
	g_assert_cmpstr(fake->api_key, ==, TEST_KEY);

	root = g_dir_make_tmp("lf-asset-fetch-XXXXXX", NULL);
	store = lf_asset_store_new(root);
	manifest = lf_nexus_client_fetch_pack(client, store, lf_asset_catalog_lookup(lf_asset_catalog_get_default(),
	                                      "windmills"), TRUE, &up_to_date, &error);
	g_assert_no_error(error);
	g_assert_nonnull(manifest);
	g_assert_false(up_to_date);
	/* the newest MAIN file for this platform, its name made safe */
	g_assert_cmpuint(manifest->file_id, ==, 10);
	g_assert_cmpstr(manifest->version, ==, "1.0");
	g_assert_cmpstr(manifest->file_name, ==, "Windmills-33-1-0-100.zip");
	file = g_build_filename(root, "windmills", "Windmills", "windmills.txt", NULL);
	text = read_text(file);
	g_assert_cmpstr(text, ==, "served");
	g_assert_cmpuint(fake->downloads, ==, 1);
	/* the CDN never gets the key */
	g_assert_false(fake->cdn_saw_key);
	listing = dir_listing(root);
	g_assert_cmpstr(listing, ==, "windmills");

	/* the same file id again: nothing downloaded */
	again = lf_nexus_client_fetch_pack(client, store, lf_asset_catalog_lookup(lf_asset_catalog_get_default(),
	                                   "windmills"), TRUE, &up_to_date, &error);
	g_assert_no_error(error);
	g_assert_true(up_to_date);
	g_assert_cmpuint(fake->downloads, ==, 1);

	lf_td_rm_rf(root);
	fake_stop(fake);
}

static void
test_nexus_free_and_nxm(void)
{
	FakeNexus *fake;
	g_autoptr(LfNexusClient) client = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) refused = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(LfAssetManifest) wrong = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	gboolean premium;

	if (!need_libarchive())
		return;
	fake = fake_start(FALSE);
	client = fake_client(fake);
	g_assert_true(lf_nexus_client_validate(client, &premium, NULL, &error));
	g_assert_false(premium);

	root = g_dir_make_tmp("lf-asset-free-XXXXXX", NULL);
	store = lf_asset_store_new(root);
	refused = lf_nexus_client_fetch_pack(client, store, lf_asset_catalog_lookup(lf_asset_catalog_get_default(),
	                                     "windmills"), FALSE, NULL, &error);
	g_assert_null(refused);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message,
	                        "https://www.nexusmods.com/daggerfallunity/mods/33?tab=files&file_id=10"));
	g_assert_nonnull(strstr(error->message, "--install-asset"));
	g_clear_error(&error);
	g_assert_cmpuint(fake->downloads, ==, 0);

	/* asking for a link anyway: HTTP 403 is "not allowed", and says why */
	g_assert_null(lf_nexus_client_get_download_link(client, 33, 10, NULL, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED);
	g_assert_nonnull(strstr(error->message, "premium"));
	g_clear_error(&error);

	/* the site's nxm:// link carries a key a free account may use */
	manifest = lf_nexus_client_install_nxm(client, store, lf_asset_catalog_get_default(),
	                                       "nxm://daggerfallunity/mods/33/files/10?key=" NXM_KEY
	                                       "&expires=4000000000&user_id=1", NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(manifest);
	g_assert_cmpstr(manifest->id, ==, "windmills");
	g_assert_cmpuint(manifest->file_id, ==, 10);
	g_assert_cmpstr(fake->nxm_key, ==, NXM_KEY);
	g_assert_false(fake->cdn_saw_key);

	/* a page that is not in the catalogue needs --asset-pack */
	wrong = lf_nexus_client_install_nxm(client, store, lf_asset_catalog_get_default(),
	                                    "nxm://daggerfallunity/mods/99999/files/1?key=k&expires=1", NULL, &error);
	g_assert_null(wrong);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	lf_td_rm_rf(root);
	fake_stop(fake);
}

static void
test_nexus_errors(void)
{
	FakeNexus *fake;
	g_autoptr(LfNexusClient) client = NULL;
	g_autoptr(LfNexusClient) nobody = NULL;
	g_autoptr(LfNexusClient) broken = NULL;
	g_autoptr(GPtrArray) files = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *target = NULL;

	fake = fake_start(TRUE);
	client = fake_client(fake);

	fake->files_error = TRUE;
	files = lf_nexus_client_list_files(client, 33, &error);
	g_assert_null(files);
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "500"));
	g_assert_nonnull(strstr(error->message, "boom"));
	g_assert_null(strstr(error->message, TEST_KEY));
	g_clear_error(&error);

	fake->files_error = FALSE;
	fake->files_malformed = TRUE;
	files = lf_nexus_client_list_files(client, 33, &error);
	g_assert_null(files);
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	fake->files_malformed = FALSE;

	/* an unknown page: 404 */
	g_assert_null(lf_nexus_client_get_download_link(client, 4242, 1, NULL, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* a wrong key: 401, and the message says the key was refused */
	nobody = lf_nexus_client_new(fake->base, "wrong", "daggerfallunity");
	g_assert_false(lf_nexus_client_validate(nobody, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_FAILED);
	g_assert_nonnull(strstr(error->message, "refused"));
	g_clear_error(&error);

	/* nothing listening, and a download link that is not http(s) */
	broken = lf_nexus_client_new("http://127.0.0.1:1", TEST_KEY, "daggerfallunity");
	g_assert_false(lf_nexus_client_validate(broken, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_IO);
	g_clear_error(&error);
	root = g_dir_make_tmp("lf-asset-dl-XXXXXX", NULL);
	target = g_build_filename(root, "x.zip", NULL);
	g_assert_false(lf_nexus_client_download(client, "file:///etc/passwd", target, 0, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);
	g_assert_false(g_file_test(target, G_FILE_TEST_EXISTS));

	lf_td_rm_rf(root);
	fake_stop(fake);
}

static void
test_nexus_key(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *file = NULL;
	gchar *key;
	gchar *source;

	config = lf_config_new();
	g_unsetenv(LF_NEXUS_KEY_ENV);
	key = lf_nexus_read_api_key(config, &source, &error);
	g_assert_null(key);
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "nexus-api-key"));
	g_clear_error(&error);

	root = g_dir_make_tmp("lf-asset-key-XXXXXX", NULL);
	file = g_build_filename(root, "key", NULL);
	g_assert_true(g_file_set_contents(file, "  file-key \nsecond line\n", -1, NULL));
	g_chmod(file, 0600);
	g_object_set(config, "assets-nexus-key-file", file, NULL);
	key = lf_nexus_read_api_key(config, &source, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(key, ==, "file-key");
	g_assert_cmpstr(source, ==, file);
	g_free(key);
	g_free(source);

	/* the variable wins over the file */
	g_setenv(LF_NEXUS_KEY_ENV, "env-key", TRUE);
	key = lf_nexus_read_api_key(config, &source, &error);
	g_assert_cmpstr(key, ==, "env-key");
	g_assert_cmpstr(source, ==, "$" LF_NEXUS_KEY_ENV);
	g_free(key);
	g_free(source);
	g_unsetenv(LF_NEXUS_KEY_ENV);

	g_assert_true(g_file_set_contents(file, "\n", -1, NULL));
	g_assert_null(lf_nexus_read_api_key(config, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	lf_td_rm_rf(root);
}

/* ------------------------------------------------------------------ */
/* The command line                                                    */
/* ------------------------------------------------------------------ */

/* build/<type>/librefall, from this test's build/<type>/tests/ */
static gchar *
binary_path(void)
{
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;

	self = g_file_read_link("/proc/self/exe", NULL);
	g_assert_nonnull(self);
	tests_dir = g_path_get_dirname(self);
	out_dir = g_path_get_dirname(tests_dir);
	return g_build_filename(out_dir, "librefall", NULL);
}

/* runs librefall with @args, the key in the environment when @key */
static gint
run_cli(
	const gchar * const *args,
	const gchar         *key,
	gchar              **out,
	gchar              **err
){
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) envp = NULL;
	gint status;
	guint i;

	argv = g_ptr_array_new_with_free_func(g_free);
	g_ptr_array_add(argv, binary_path());
	g_ptr_array_add(argv, g_strdup("--no-yaml-config"));
	g_ptr_array_add(argv, g_strdup("--no-c-config"));
	for (i = 0; args[i] != NULL; i++)
		g_ptr_array_add(argv, g_strdup(args[i]));
	g_ptr_array_add(argv, NULL);
	envp = g_get_environ();
	envp = g_environ_unsetenv(envp, LF_NEXUS_KEY_ENV);
	if (key != NULL)
		envp = g_environ_setenv(envp, LF_NEXUS_KEY_ENV, key, TRUE);
	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, envp, G_SPAWN_DEFAULT, NULL, NULL,
	                           out, err, &status, &error));
	g_assert_no_error(error);
	g_test_message("librefall stderr: %s", *err != NULL ? *err : "");
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	g_test_message("librefall ended by signal %d", WIFSIGNALED(status) ? WTERMSIG(status) : 0);
	return -1;
}

static void
test_cli(void)
{
#ifdef LF_HAS_LIBARCHIVE
	FakeNexus *fake;
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *other = NULL;
	g_autofree gchar *url = NULL;
	g_autofree gchar *set_dir = NULL;
	g_autofree gchar *archive = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	gint status;

	if (!need_libarchive())
		return;
	fake = fake_start(TRUE);
	root = g_dir_make_tmp("lf-asset-cli-XXXXXX", NULL);
	dir = g_build_filename(root, "assets", NULL);
	other = g_build_filename(root, "other", NULL);
	url = g_strdup_printf("assets.nexus-url=%s", fake->base);

	/* premium: --fetch-assets into --assets-dir, exit 0 */
	{
		const gchar *args[] = { "--fetch-assets", "windmills", "--assets-dir", dir, "-s", url, NULL };

		status = run_cli(args, TEST_KEY, &out, &err);
		g_assert_cmpint(status, ==, 0);
		g_assert_nonnull(strstr(err, "1 of 1 packs installed"));
	}
	store = lf_asset_store_new(dir);
	manifest = lf_asset_store_get_manifest(store, "windmills");
	g_assert_nonnull(manifest);
	g_assert_cmpuint(manifest->file_id, ==, 10);
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* no key: exit 12, and it says where a key goes */
	{
		const gchar *args[] = { "--fetch-assets", "windmills", "--assets-dir", dir, "-s", url, NULL };

		status = run_cli(args, NULL, &out, &err);
		g_assert_cmpint(status, ==, 12);
		g_assert_nonnull(strstr(err, "nexus-api-key"));
	}
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* an unknown id is a usage error */
	{
		const gchar *args[] = { "--fetch-assets", "nope", "--assets-dir", dir, NULL };

		status = run_cli(args, TEST_KEY, &out, &err);
		g_assert_cmpint(status, ==, 1);
	}
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* --list-assets sees --assets-dir, and -s assets.dir the same way */
	{
		const gchar *args[] = { "--list-assets", "--assets-dir", dir, NULL };

		status = run_cli(args, NULL, &out, &err);
		g_assert_cmpint(status, ==, 0);
		g_assert_nonnull(strstr(out, dir));
		g_assert_true(g_regex_match_simple("^windmills +installed +1\\.0 +10 +world-pack\\.windmills$",
		                                   out, G_REGEX_MULTILINE, 0));
		g_assert_true(g_regex_match_simple("^fishguard +not installed", out, G_REGEX_MULTILINE, 0));
	}
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);
	set_dir = g_strdup_printf("assets.dir=%s", other);
	{
		const gchar *args[] = { "--list-assets", "-s", set_dir, NULL };

		status = run_cli(args, NULL, &out, &err);
		g_assert_cmpint(status, ==, 0);
		g_assert_nonnull(strstr(out, other));
		g_assert_true(g_regex_match_simple("^windmills +not installed", out, G_REGEX_MULTILINE, 0));
	}
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* --install-asset FILE into assets.dir, the pack read from the name */
	archive = g_build_filename(root, "Village of Fishguard-584-1-2-1700000000.zip", NULL);
	write_archive(archive, "zip", pack_v1, G_N_ELEMENTS(pack_v1));
	{
		const gchar *args[] = { "--install-asset", archive, "-s", set_dir, "--list-assets", NULL };

		status = run_cli(args, NULL, &out, &err);
		g_assert_cmpint(status, ==, 0);
		g_assert_true(g_regex_match_simple("^fishguard +installed +1\\.2 +local", out, G_REGEX_MULTILINE, 0));
	}
	g_clear_pointer(&out, g_free);
	g_clear_pointer(&err, g_free);

	/* a free account: the files page is printed, exit 12 */
	fake->premium = FALSE;
	{
		const gchar *args[] = { "--fetch-assets", "fishguard,windmills", "-s", set_dir, "-s", url, NULL };

		status = run_cli(args, TEST_KEY, &out, &err);
		g_assert_cmpint(status, ==, 12);
		g_assert_nonnull(strstr(err, "mods/33?tab=files&file_id=10"));
	}

	lf_td_rm_rf(root);
	fake_stop(fake);
#else
	need_libarchive();
#endif
}

/* ------------------------------------------------------------------ */
/* The loaders                                                         */
/* ------------------------------------------------------------------ */

#ifdef LF_HAS_LIBARCHIVE
/* installs one archive of @entries as @id under @dir */
static void
install_entries(
	const gchar *dir,
	const gchar *id,
	const Entry *entries,
	guint        n
){
	g_autofree gchar *archive = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(LfAssetManifest) manifest = NULL;
	g_autoptr(GError) error = NULL;
	gint fd;

	fd = g_file_open_tmp("lf-asset-XXXXXX.zip", &archive, &error);
	g_assert_no_error(error);
	close(fd);
	g_unlink(archive);
	write_archive(archive, "zip", entries, n);
	store = lf_asset_store_new(dir);
	manifest = lf_asset_store_install_archive(store, id, archive, 0, 1, NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_nonnull(manifest);
	g_unlink(archive);
}
#endif

static void
test_loader_dfmod(void)
{
#ifdef LF_HAS_LIBARCHIVE
	g_autoptr(GBytes) bundle = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *mods_dir = NULL;
	g_autofree gchar *explicit_copy = NULL;
	g_auto(GStrv) dirs = NULL;
	Entry entries[2];
	gsize size;

	if (!need_libarchive())
		return;
	root = g_dir_make_tmp("lf-asset-dfmod-XXXXXX", NULL);
	bundle = lf_test_dfmod_standard(NULL);
	entries[0].path = "readme.txt";
	entries[0].kind = 'f';
	entries[0].data = "read me";
	entries[0].size = 0;
	entries[1].path = "Windmills/Mods/windmills.dfmod";
	entries[1].kind = 'f';
	entries[1].data = (const gchar *)g_bytes_get_data(bundle, &size);
	entries[1].size = size;
	install_entries(root, "windmills", entries, 2);

	/* the configured directory first: its copy of a bundle name is the one used */
	mods_dir = g_build_filename(root, "explicit", NULL);
	g_mkdir_with_parents(mods_dir, 0755);
	config = lf_config_new();
	g_object_set(config, "assets-dir", root, "dfmod-mods-dir", mods_dir, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	dirs = lf_dfmod_library_get_directories(library);
	g_assert_cmpuint(g_strv_length(dirs), ==, 2);
	expected = g_build_filename(root, "windmills", "Windmills", "Mods", NULL);
	g_assert_cmpstr(dirs[0], ==, mods_dir);
	g_assert_cmpstr(dirs[1], ==, expected);
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 1);
	g_assert_true(g_str_has_prefix(lf_dfmod_get_path((LfDfmod *)g_ptr_array_index(
	              lf_dfmod_library_get_mods(library), 0)), expected));

	/* the same bundle in the configured directory: that copy is used */
	explicit_copy = g_build_filename(mods_dir, "windmills.dfmod", NULL);
	g_assert_true(g_file_set_contents(explicit_copy, entries[1].data, (gssize)size, &error));
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_dfmod_library_get_mods(library)->len, ==, 1);
	g_assert_cmpstr(lf_dfmod_get_path((LfDfmod *)g_ptr_array_index(lf_dfmod_library_get_mods(library), 0)),
	                ==, explicit_copy);
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

static void
test_loader_world_packs(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry files[] = {
		{ "Windmills/blocks/readme.txt", 'f', "a block", 0 }
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *staging = NULL;

	if (!need_libarchive())
		return;
	root = g_dir_make_tmp("lf-asset-world-XXXXXX", NULL);
	config = lf_config_new();
	g_object_set(config, "assets-dir", root, "world-pack-windmills", TRUE, NULL);

	/* an interrupted fetch's staging directory is not the pack */
	staging = g_build_filename(root, ".staging-windmills-abc123", NULL);
	g_mkdir_with_parents(staging, 0755);
	g_assert_false(lf_world_packs_check(config, NULL, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_assert_nonnull(strstr(error->message, "run librefall --fetch-assets windmills"));
	g_assert_nonnull(strstr(error->message, root));
	g_clear_error(&error);

	install_entries(root, "windmills", files, G_N_ELEMENTS(files));
	g_assert_true(lf_world_packs_check(config, NULL, NULL, &error));
	g_assert_no_error(error);

	/* beautiful cities names the first missing pack it is built on */
	g_object_set(config, "world-pack-beautiful-cities", TRUE, NULL);
	g_assert_false(lf_world_packs_check(config, NULL, NULL, &error));
	g_assert_nonnull(strstr(error->message, "--fetch-assets rmb-resource-pack"));
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

static void
test_loader_enemy_sprites(void)
{
#ifdef LF_HAS_LIBARCHIVE
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(GBytes) bundle = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	Entry entry;
	LfTables *tables;
	gsize size;

	if (!need_libarchive())
		return;
	tables = lf_tables_get_default();

	/* the pack as Nexus ships it: the bundle under Mods/ */
	root = g_dir_make_tmp("lf-asset-enemy-XXXXXX", NULL);
	bundle = lf_test_packs_enemy_bundle();
	entry.path = "Enemy Expansion/Mods/test enemies.dfmod";
	entry.kind = 'f';
	entry.data = (const gchar *)g_bytes_get_data(bundle, &size);
	entry.size = size;
	install_entries(root, LF_ENEMY_EXPANSION_ASSET_PACK, &entry, 1);

	config = lf_config_new();
	g_object_set(config, "assets-dir", root, "foes-expansion", TRUE, "foes-expansion-path", "", NULL);
	catalog = lf_enemy_catalog_new(tables, NULL, NULL, &error);
	g_assert_no_error(error);
	/* no warning (it would be fatal here): the pack's bundle is read */
	g_assert_true(lf_enemy_expansion_prepare(config, NULL, tables, &catalog, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_MONSTER));
	g_assert_nonnull(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_CLASS));
	g_assert_null(lf_enemy_catalog_lookup(catalog, LF_TEST_PACKS_MISSING));
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

static void
test_loader_animal_frames(void)
{
#ifdef LF_HAS_LIBARCHIVE
	static const Entry dfu[] = {
		{ "Reanimated Animals/Textures/201_0-0.png", 'f', "png", 0 }
	};
	static const Entry named[] = {
		{ "Reanimated Animals/docs/readme.txt", 'f', "text", 0 },
		{ "Reanimated Animals/frames/horse.png", 'f', "png", 0 }
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssetStore) store = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;
	g_autofree gchar *arena2 = NULL;
	g_autofree gchar *found = NULL;
	g_autofree gchar *expected = NULL;
	g_autofree gchar *override = NULL;
	g_autofree gchar *other = NULL;
	const gchar *owner;

	if (!need_libarchive())
		return;
	root = g_dir_make_tmp("lf-asset-animals-XXXXXX", NULL);
	arena2 = lf_td_make_arena2(root);
	vfs = lf_vfs_new(arena2);
	config = lf_config_new();
	other = g_build_filename(root, "assets", NULL);
	g_object_set(config, "assets-dir", other, "look-animal-frames", "", NULL);

	/* not installed: the game's sprites */
	g_assert_true(lf_animal_frames_install(config, vfs, &error));
	g_assert_null(lf_vfs_find_override(vfs, "Textures/201_0-0.png", NULL));

	install_entries(other, LF_ANIMAL_FRAMES_ASSET_PACK, dfu, G_N_ELEMENTS(dfu));
	store = lf_asset_store_new(other);
	found = lf_animal_frames_find_in_pack(store);
	expected = g_build_filename(other, LF_ANIMAL_FRAMES_ASSET_PACK, "Reanimated Animals", NULL);
	g_assert_cmpstr(found, ==, expected);
	g_assert_true(lf_animal_frames_install(config, vfs, &error));
	g_assert_no_error(error);
	owner = NULL;
	override = lf_vfs_find_override(vfs, "Textures/201_0-0.png", &owner);
	g_assert_nonnull(override);
	g_assert_cmpstr(owner, ==, "animal-frames");

	/* frames named for the animals, without the Daggerfall Unity layout */
	install_entries(other, LF_ANIMAL_FRAMES_ASSET_PACK, named, G_N_ELEMENTS(named));
	g_free(found);
	g_free(expected);
	found = lf_animal_frames_find_in_pack(store);
	expected = g_build_filename(other, LF_ANIMAL_FRAMES_ASSET_PACK, "Reanimated Animals", "frames", NULL);
	g_assert_cmpstr(found, ==, expected);
	lf_td_rm_rf(root);
#else
	need_libarchive();
#endif
}

gint
main(
	gint    argc,
	gchar **argv
){
	/*
	 * GIO's desktop proxy resolver reads GSettings schemas, which the
	 * isolated XDG_DATA_DIRS do not have (GNOME aborts the process);
	 * the fake server is local anyway.  Set before anything uses GIO,
	 * and inherited by the librefall the CLI test starts.
	 */
	g_setenv("GIO_USE_PROXY_RESOLVER", "dummy", TRUE);
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);
	/* never the player's key, and never the real site */
	g_unsetenv(LF_NEXUS_KEY_ENV);

	g_test_add_func("/asset-packs/catalog/builtin", test_catalog_builtin);
	g_test_add_func("/asset-packs/catalog/resolve", test_catalog_resolve);
	g_test_add_func("/asset-packs/catalog/files", test_catalog_files);
	g_test_add_func("/asset-packs/catalog/infer", test_catalog_infer);
	g_test_add_func("/asset-packs/nxm/parse", test_nxm_parse);
	g_test_add_func("/asset-packs/store/dirs", test_store_dirs);
	g_test_add_func("/asset-packs/store/zip", test_store_zip);
	g_test_add_func("/asset-packs/store/7z", test_store_7z);
	g_test_add_func("/asset-packs/store/reinstall", test_store_reinstall);
	g_test_add_func("/asset-packs/store/refuses", test_store_refuses);
	g_test_add_func("/asset-packs/store/links-inside", test_store_links_inside);
	g_test_add_func("/asset-packs/nexus/key", test_nexus_key);
	g_test_add_func("/asset-packs/nexus/premium", test_nexus_premium);
	g_test_add_func("/asset-packs/nexus/free-and-nxm", test_nexus_free_and_nxm);
	g_test_add_func("/asset-packs/nexus/errors", test_nexus_errors);
	g_test_add_func("/asset-packs/cli", test_cli);
	g_test_add_func("/asset-packs/loader/dfmod", test_loader_dfmod);
	g_test_add_func("/asset-packs/loader/world-packs", test_loader_world_packs);
	g_test_add_func("/asset-packs/loader/enemy-sprites", test_loader_enemy_sprites);
	g_test_add_func("/asset-packs/loader/animal-frames", test_loader_animal_frames);
	return g_test_run();
}
