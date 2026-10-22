/*
 * test-arena2-asset-packs.c - the installed asset packs' world data (opt-in)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`).  The asset packs `librefall --fetch-assets`
 * installed (Beautiful Cities, Beautiful Villages, World of Daggerfall,
 * Fishguard, Fixed Desert Architecture, ...; docs/assets/fetching.org)
 * are read from $LIBREFALL_ASSETS_DIR (`make test-arena2` sets it to the
 * player's $XDG_DATA_HOME/librefall/assets before its runner isolates
 * the XDG directories) or, when unset, $XDG_DATA_HOME/librefall/assets,
 * resolved before g_test_init() isolates the directories (like the
 * ARENA2 autodetection).  Their
 * .dfmod bundles are discovered and mounted through LfDfmodLibrary as
 * the game does at startup, and:
 *
 *   - every world-data file of every bundle loads (none ignored: custom
 *     flat archives, record lists past 255, FullSerializer's lenient
 *     JSON), with overrides from Beautiful Cities and Beautiful
 *     Villages when they are installed;
 *   - the city of Daggerfall builds with them, and every custom flat its
 *     blocks name finds its image in the mounted packs, decoded (BC7
 *     included; none left in a format not decoded); every model id its
 *     blocks name is drawn (from ARCH3D or a pack's prefab: none skipped);
 *   - every prefab of every pack reads (Daggerfall Unity's
 *     MeshReplacement; counted per pack: read fully, with references
 *     that do not resolve, drawing nothing), and a village with Beautiful
 *     Villages' blocks draws its prefabs;
 *   - with Reanimated Animals, every animal record of TEXTURE.201 takes
 *     its frames from the pack (more than the classic record for some),
 *     each frame decoding;
 *   - with Daggerfall Enemy Expansion and foes.expansion on, every new
 *     enemy id of the pack joins the catalog and resolves its sprites for
 *     every animation state it has (move, attack, hurt, idle, the ranged
 *     and spell records, the corpse), none left out or missing;
 *   - with World of Daggerfall, every location prefab and placement list
 *     reads (no row skipped, every placement's prefab found), every
 *     object of every placed prefab resolves (models, the packs' prefabs,
 *     flats, RMB blocks, nested prefabs), and streaming the 5 x 5 around
 *     Daggerfall and twelve pixels east builds its locations with none
 *     missing (docs/world/wod-locations.org).
 *
 * Skips when no pack (or no Daggerfall data) is installed.  The bundles'
 * decoded files go to the isolated cache; nothing is committed.
 */

#include <librefall.h>
#include <libregnum.h>
#include "mod/lf-dfmod-private.h"

#include <string.h>

static gchar *arena2 = NULL;
static gchar *assets_dir = NULL;

/* whether @dir (an asset pack) holds a .dfmod anywhere below it */
static gboolean
has_dfmod(const gchar *dir)
{
	g_autoptr(GDir) d = NULL;
	const gchar *name;

	d = g_dir_open(dir, 0, NULL);
	while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(dir, name, NULL);
		g_autofree gchar *lower = g_ascii_strdown(name, -1);

		if (g_str_has_suffix(lower, ".dfmod"))
			return TRUE;
		if (g_file_test(path, G_FILE_TEST_IS_DIR) && has_dfmod(path))
			return TRUE;
	}
	return FALSE;
}

/* the installed packs that carry bundles; NULL (skipped) when none */
static GPtrArray *
installed_packs(void)
{
	g_autoptr(GDir) d = NULL;
	GPtrArray *packs;
	const gchar *name;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return NULL;
	}
	packs = g_ptr_array_new_with_free_func(g_free);
	d = assets_dir != NULL ? g_dir_open(assets_dir, 0, NULL) : NULL;
	while (d != NULL && (name = g_dir_read_name(d)) != NULL) {
		g_autofree gchar *path = g_build_filename(assets_dir, name, NULL);

		if (g_file_test(path, G_FILE_TEST_IS_DIR) && has_dfmod(path))
			g_ptr_array_add(packs, g_strdup(name));
	}
	if (packs->len == 0) {
		g_ptr_array_unref(packs);
		g_test_skip("no asset packs with .dfmod bundles installed "
		            "(librefall --fetch-assets, or set LIBREFALL_ASSETS_DIR)");
		return NULL;
	}
	g_ptr_array_sort(packs, (GCompareFunc)g_strcmp0);
	return packs;
}

/* every installed bundle, discovered and mounted on @vfs as main.c does */
static LfDfmodLibrary *
mount_packs(LfVfs *vfs)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	LfDfmodLibrary *library;
	GPtrArray *failures;
	guint i;

	config = lf_config_new();
	g_object_set(config, "assets-dir", assets_dir, "dfmod-autodetect", FALSE, NULL);
	library = lf_dfmod_library_new();
	g_assert_true(lf_dfmod_library_configure(library, config, &error));
	g_assert_no_error(error);
	g_assert_true(lf_dfmod_library_discover(library, &error));
	g_assert_no_error(error);
	failures = lf_dfmod_library_get_failures(library);
	for (i = 0; failures != NULL && i < failures->len; i++)
		g_test_message("bundle failure: %s", ((GError *)g_ptr_array_index(failures, i))->message);
	g_assert_cmpuint(lf_dfmod_library_mount(library, vfs), >, 0);
	return library;
}

/* the overrides @owner wins, over every kind */
static guint
count_owned(
	LfWorldData *registry,
	const gchar *owner
){
	static const LfWorldDataKind kinds[] = {
		LF_WORLD_DATA_KIND_BLOCK, LF_WORLD_DATA_KIND_LOCATION, LF_WORLD_DATA_KIND_NEW_LOCATION,
		LF_WORLD_DATA_KIND_BUILDING, LF_WORLD_DATA_KIND_STATIONS
	};
	guint n;
	guint k;

	n = 0;
	for (k = 0; k < G_N_ELEMENTS(kinds); k++) {
		g_auto(GStrv) keys = lf_world_data_list(registry, kinds[k]);
		guint i;

		for (i = 0; keys[i] != NULL; i++) {
			g_autofree gchar *who = lf_world_data_get_owner(registry, kinds[k], keys[i]);

			if (g_strcmp0(who, owner) == 0)
				n++;
		}
	}
	return n;
}

static void
test_packs_world_data(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	LfWorldData *registry;
	GPtrArray *failures;
	GPtrArray *mods;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	for (i = 0; i < packs->len; i++)
		g_test_message("pack %s", (const gchar *)g_ptr_array_index(packs, i));

	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	registry = lf_world_data_get_for_vfs(vfs);

	/* the overrides each bundle won */
	mods = lf_dfmod_library_get_mods(library);
	for (i = 0; i < mods->len; i++) {
		g_autofree gchar *owner = NULL;
		const gchar *name;
		guint n;

		name = lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(mods, i));
		owner = g_strconcat("dfmod:", name, NULL);
		n = count_owned(registry, owner);
		g_test_message("%s: %u world-data override(s)", name, n);
		if (g_ascii_strcasecmp(name, "beautiful cities") == 0 ||
		    g_ascii_strcasecmp(name, "beautiful villages") == 0)
			g_assert_cmpuint(n, >, 0);
	}

	/* nothing a bundle carries is ignored */
	failures = lf_world_data_get_failures(registry);
	for (i = 0; i < failures->len; i++)
		g_test_message("ignored: %s", ((GError *)g_ptr_array_index(failures, i))->message);
	g_test_message("%u world-data file(s) ignored", failures->len);
	g_assert_cmpuint(failures->len, ==, 0);

	lf_dfmod_library_unmount(library, vfs);
}

/* what a custom flat lacking an image is: a bundle lists the image but
 * cannot decode it (its reason), or no pack has it at all */
static const gchar *
listed_reason(
	LfDfmodLibrary *library,
	gint            archive,
	gint            record
){
	g_autofree gchar *name = NULL;
	GPtrArray *mods;
	guint i;

	name = g_strdup_printf("%d_%d-0", archive, record);
	mods = lf_dfmod_library_get_mods(library);
	for (i = 0; i < mods->len; i++) {
		LfDfmodAsset *asset;

		asset = lf_dfmod_find_asset_by_name((LfDfmod *)g_ptr_array_index(mods, i), name);
		if (asset != NULL && lf_dfmod_asset_get_reason(asset) != NULL)
			return lf_dfmod_asset_get_reason(asset);
	}
	return NULL;
}

typedef struct {
	guint custom;      /* custom flat records in the blocks */
	guint undecoded;   /* their image is in a bundle in a format not decoded */
	guint missing;     /* no pack has their image */
} CustomCount;

/* counts the custom flats of @flats */
static void
count_custom(
	LfAssets              *assets,
	LfDfmodLibrary        *library,
	const LfRmbFlatRecord *flats,
	guint                  n,
	CustomCount           *count
){
	guint i;

	for (i = 0; i < n; i++) {
		const gchar *reason;

		if (!lf_assets_is_custom_archive(assets, (guint)flats[i].texture_archive))
			continue;
		count->custom++;
		if (lf_assets_get_flat_frame_count(assets, (guint)flats[i].texture_archive,
		                                   (guint)flats[i].texture_record) > 0)
			continue;
		reason = listed_reason(library, flats[i].texture_archive, flats[i].texture_record);
		if (reason != NULL) {
			count->undecoded++;
			g_test_message("custom flat %d-%d: its bundle image is not decoded (%s)",
			               flats[i].texture_archive, flats[i].texture_record, reason);
		} else {
			count->missing++;
			g_test_message("custom flat %d-%d: no pack has an image", flats[i].texture_archive,
			               flats[i].texture_record);
		}
	}
}

/* the model ids a build left out (lf_assets_skip_missing_model()'s message) */
static guint skipped_models = 0;

static void
count_skipped(
	const gchar    *domain,
	GLogLevelFlags  level,
	const gchar    *message,
	gpointer        data
){
	(void)domain;
	(void)level;
	(void)data;
	if (strstr(message, "skipped (no mounted bundle has its prefab)") != NULL)
		skipped_models++;
	g_test_message("%s", message);
}

static void
test_packs_daggerfall_city(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	LfWorldData *registry;
	LfClimateSettings climate;
	LfBuildOptions options;
	gboolean built;
	CustomCount count;
	guint drawn;
	guint x;
	guint y;
	guint r;
	guint l;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;

	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	registry = lf_world_data_get_for_vfs(vfs);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	lf_blocks_file_set_world_data(blocks, registry);
	lf_maps_file_set_world_data(maps, registry);

	g_assert_true(lf_maps_file_find_location(maps, NULL, "Daggerfall", &r, &l, &error));
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);

	/* the blocks the city draws, with the packs' overrides */
	memset(&count, 0, sizeof(count));
	for (y = 0; y < lf_location_get_height(location); y++) {
		for (x = 0; x < lf_location_get_width(location); x++) {
			g_autoptr(LfRmbBlock) block = NULL;
			const LfRmbFlatRecord *flats;
			guint n_subs;
			guint n;
			guint s;

			g_assert_true(lf_dungeon_exteriors_take_block(blocks, location, x, y,
			                                              LF_DUNGEON_EXTERIOR_MODE_CLASSIC,
			                                              options.climate, FALSE, &block, NULL,
			                                              &error));
			g_assert_no_error(error);
			if (block == NULL)
				continue;
			flats = lf_rmb_block_get_misc_flats(block, &n);
			count_custom(assets, library, flats, n, &count);
			lf_rmb_block_get_subrecords(block, &n_subs);
			for (s = 0; s < n_subs; s++) {
				flats = lf_rmb_block_get_flats(block, s, LF_RMB_BLOCK_PART_EXTERIOR, &n);
				count_custom(assets, library, flats, n, &count);
				flats = lf_rmb_block_get_flats(block, s, LF_RMB_BLOCK_PART_INTERIOR, &n);
				count_custom(assets, library, flats, n, &count);
			}
		}
	}

	/* the build: every custom flat drawn from its pack image, every model
	 * id drawn (ARCH3D, or the prefab of a pack) */
	scene = lf_scene_new(assets, hooks);
	lf_model_registry_set_climate(lf_assets_get_model_registry(assets), TRUE, options.climate,
	                              LF_WORLD_SEASON_SUMMER);
	skipped_models = 0;
	{
		guint handler;
		gint64 start;

		handler = g_log_set_handler("Librefall", G_LOG_LEVEL_MESSAGE, count_skipped, NULL);
		start = g_get_monotonic_time();
		built = lf_location_builder_build(scene, blocks, location, &options, &error);
		g_test_message("Daggerfall built in %.2f s", (gdouble)(g_get_monotonic_time() - start) / 1e6);
		g_log_remove_handler("Librefall", handler);
	}
	g_assert_no_error(error);
	g_assert_true(built);
	g_test_message("Daggerfall: %u model(s) from prefabs, %u model id(s) skipped",
	               lf_model_registry_get_prefab_count(lf_assets_get_model_registry(assets)),
	               skipped_models);
	g_assert_cmpuint(skipped_models, ==, 0);
	g_assert_cmpuint(lf_model_registry_get_prefab_count(lf_assets_get_model_registry(assets)), >, 0);
	drawn = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;

		lf_scene_get_flat(scene, i, &archive, NULL, NULL);
		if (lf_assets_is_custom_archive(assets, archive))
			drawn++;
	}
	g_test_message("Daggerfall: %u flat(s) drawn, %u of them custom; its blocks name %u custom flat "
	               "record(s): %u in a bundle format not decoded, %u with no image anywhere",
	               lf_scene_get_flat_count(scene), drawn, count.custom, count.undecoded,
	               count.missing);
	g_assert_cmpuint(drawn, >, 0);
	g_assert_cmpuint(count.missing, ==, 0);
	/* the packs' BC7 flats (1210-13 ...) decode since libregnum's BC7
	 * decoder; crunched images would still be listed here */
	g_assert_cmpuint(count.undecoded, ==, 0);

	lf_blocks_file_set_world_data(blocks, NULL);
	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}

/* every prefab of every pack, read as MeshReplacement would use it */
static void
test_packs_prefabs(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	GPtrArray *mods;
	guint total;
	guint failed_total;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	mods = lf_dfmod_library_get_mods(library);

	total = 0;
	failed_total = 0;
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;
		GPtrArray *assets;
		guint prefabs;
		guint full;
		guint partial;
		guint failed;
		guint empty;
		guint models;
		guint k;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		assets = lf_dfmod_get_assets(mod);
		prefabs = full = partial = failed = empty = models = 0;
		for (k = 0; k < assets->len; k++) {
			g_autoptr(LfDfmodPrefab) prefab = NULL;
			g_autoptr(GError) error = NULL;
			LfDfmodAsset *a;

			a = (LfDfmodAsset *)g_ptr_array_index(assets, k);
			if (lf_dfmod_asset_get_kind(a) != LF_DFMOD_ASSET_PREFAB)
				continue;
			prefabs++;
			if (lf_dfmod_asset_get_reason(a) == NULL)
				models++;
			prefab = lf_dfmod_load_prefab(mod, a, mods, &error);
			if (prefab == NULL) {
				failed++;
				g_test_message("%s: prefab %s does not read: %s", lf_dfmod_get_name(mod),
				               lf_dfmod_asset_get_name(a), error->message);
				continue;
			}
			if (prefab->unresolved == 0)
				full++;
			else
				partial++;
			if (prefab->n_triangles == 0)
				empty++;
		}
		if (prefabs == 0)
			continue;
		g_test_message("%s: %u prefab(s) (%u named after a model id): %u read fully, %u with "
		               "unresolved references, %u failed; %u draw nothing",
		               lf_dfmod_get_name(mod), prefabs, models, full, partial, failed, empty);
		total += prefabs;
		failed_total += failed;
	}
	g_test_message("%u prefab(s) in the packs, %u failed", total, failed_total);
	g_assert_cmpuint(failed_total, ==, 0);
}

/* a village of the Daggerfall region drawing Beautiful Villages' blocks:
 * every model id drawn, some from prefabs */
static void
test_packs_village(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfRegion) region = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	LfDfmod *villages;
	LfWorldData *registry;
	GPtrArray *mods;
	guint built;
	guint r;
	guint l;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	villages = NULL;
	mods = lf_dfmod_library_get_mods(library);
	for (i = 0; i < mods->len; i++) {
		if (g_ascii_strcasecmp(lf_dfmod_get_name((LfDfmod *)g_ptr_array_index(mods, i)),
		                       "beautiful villages") == 0)
			villages = (LfDfmod *)g_ptr_array_index(mods, i);
	}
	if (villages == NULL) {
		g_test_skip("Beautiful Villages is not installed");
		lf_dfmod_library_unmount(library, vfs);
		return;
	}
	registry = lf_world_data_get_for_vfs(vfs);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	lf_blocks_file_set_world_data(blocks, registry);
	lf_maps_file_set_world_data(maps, registry);

	/* the first three villages of the Daggerfall region with a block of
	 * Beautiful Villages */
	g_assert_true(lf_maps_file_find_location(maps, NULL, "Daggerfall", &r, &l, &error));
	region = lf_maps_file_get_region(maps, r, &error);
	g_assert_no_error(error);
	built = 0;
	for (l = 0; l < lf_region_get_location_count(region) && built < 3; l++) {
		g_autoptr(LfLocation) location = NULL;
		g_autoptr(LfScene) scene = NULL;
		const gchar * const *names;
		LfClimateSettings climate;
		LfBuildOptions options;
		gboolean overridden;
		guint handler;
		guint before;
		guint n;
		guint k;

		if (lf_region_get_location(region, l)->location_type != LF_LOCATION_TYPE_TOWN_VILLAGE)
			continue;
		location = lf_maps_file_get_location(maps, r, l, &error);
		g_assert_no_error(error);
		names = lf_location_get_block_names(location, &n);
		overridden = FALSE;
		for (k = 0; k < n && !overridden; k++)
			overridden = names[k] != NULL && lf_dfmod_find_asset_by_name(villages, names[k]) != NULL;
		if (!overridden)
			continue;

		lf_location_get_climate_settings(location, &climate);
		lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);
		lf_model_registry_set_climate(lf_assets_get_model_registry(assets), TRUE, options.climate,
		                              LF_WORLD_SEASON_SUMMER);
		scene = lf_scene_new(assets, hooks);
		before = lf_model_registry_get_prefab_count(lf_assets_get_model_registry(assets));
		skipped_models = 0;
		handler = g_log_set_handler("Librefall", G_LOG_LEVEL_MESSAGE, count_skipped, NULL);
		g_assert_true(lf_location_builder_build(scene, blocks, location, &options, &error));
		g_log_remove_handler("Librefall", handler);
		g_assert_no_error(error);
		g_test_message("%s: %u new model(s) from prefabs, %u model id(s) skipped",
		               lf_location_get_name(location),
		               lf_model_registry_get_prefab_count(lf_assets_get_model_registry(assets)) - before,
		               skipped_models);
		g_assert_cmpuint(skipped_models, ==, 0);
		built++;
	}
	g_assert_cmpuint(built, >, 0);
	g_assert_cmpuint(lf_model_registry_get_prefab_count(lf_assets_get_model_registry(assets)), >, 0);

	lf_blocks_file_set_world_data(blocks, NULL);
	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}

/* whether the asset pack @id is installed (with a .dfmod); skips when not */
static gboolean
pack_installed(const gchar *id)
{
	g_autofree gchar *dir = NULL;

	if (arena2 == NULL) {
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
		return FALSE;
	}
	dir = assets_dir != NULL ? g_build_filename(assets_dir, id, NULL) : NULL;
	if (dir == NULL || !has_dfmod(dir)) {
		g_test_skip("the asset pack is not installed (librefall --fetch-assets)");
		return FALSE;
	}
	return TRUE;
}

/* Reanimated Animals: every TEXTURE.201 record animates from the pack */
static void
test_packs_animals(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfAssets) assets = NULL;
	LfTextureFile *file;
	guint records;
	guint more;
	guint frames_total;
	guint r;

	if (!pack_installed("reanimated-animals"))
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	assets = lf_assets_new(vfs, NULL);
	file = lf_assets_get_texture_file(assets, 201, NULL);
	g_assert_nonnull(file);
	records = lf_texture_file_get_record_count(file);
	more = 0;
	frames_total = 0;
	for (r = 0; r < records; r++) {
		guint classic;
		guint replaced;
		guint f;

		classic = lf_texture_file_get_frame_count(file, r);
		replaced = lf_assets_get_replacement_frame_count(assets, 201, r);
		g_test_message("TEXTURE.201 record %u: %u classic frame(s), %u from the pack", r, classic,
		               replaced);
		g_assert_cmpuint(replaced, >, 0);
		g_assert_cmpuint(lf_assets_get_flat_frame_count(assets, 201, r), ==, replaced);
		if (replaced > classic)
			more++;
		for (f = 0; f < replaced; f++) {
			g_autoptr(GrlImage) image = NULL;
			g_autoptr(GError) error = NULL;

			image = lf_assets_load_texture_image(assets, 201, r, f, TRUE, &error);
			g_assert_no_error(error);
			g_assert_nonnull(image);
		}
		frames_total += replaced;
	}
	g_test_message("Reanimated Animals: %u record(s), %u frame(s), %u with more frames than the "
	               "classic record", records, frames_total, more);
	g_assert_cmpuint(more, >, 0);
	lf_dfmod_library_unmount(library, vfs);
}

/* the five records of a state starting at @base, each with frames */
static guint
check_state(
	LfAssets            *assets,
	const LfMobileEnemy *def,
	guint                archive,
	guint                records,
	guint                base,
	const gchar         *state
){
	guint missing;
	guint r;

	missing = 0;
	for (r = base; r < base + 5; r++) {
		if (r >= records || lf_assets_get_flat_frame_count(assets, archive, r) == 0) {
			g_test_message("id %d archive %u: %s record %u missing", def->id, archive, state, r);
			missing++;
		}
	}
	return missing;
}

/* Daggerfall Enemy Expansion: every new id resolves every state */
static void
test_packs_enemy_expansion(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfEnemyCatalog) classic = NULL;
	g_autoptr(GError) error = NULL;
	const gint *ids;
	guint n_ids;
	guint added;
	guint missing;
	guint i;

	if (!pack_installed("enemy-expansion"))
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	assets = lf_assets_new(vfs, NULL);
	config = lf_config_new();
	g_object_set(config, "assets-dir", assets_dir, "foes-expansion", TRUE, "foes-expansion-path", "",
	             NULL);
	classic = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_enemy_expansion_prepare(config, vfs, lf_tables_get_default(), &catalog, &error));
	g_assert_no_error(error);

	ids = lf_enemy_catalog_get_ids(catalog, &n_ids);
	added = 0;
	missing = 0;
	for (i = 0; i < n_ids; i++) {
		const LfMobileEnemy *def;
		guint g;

		if (lf_enemy_catalog_lookup(classic, ids[i]) != NULL)
			continue;
		def = lf_enemy_catalog_lookup(catalog, ids[i]);
		added++;
		/* both sprite sets, each with its own records */
		for (g = 0; g < 2; g++) {
			g_autoptr(LfMobileBillboard) billboard = NULL;
			g_autoptr(GrlImage) image = NULL;
			guint archive;
			guint records;
			gint corpse_archive;
			gint corpse_record;

			billboard = lf_mobile_billboard_new(def, g == 0 ? LF_MOBILE_GENDER_MALE
			                                                 : LF_MOBILE_GENDER_FEMALE);
			if (!lf_mobile_billboard_load_records(billboard, assets, &error)) {
				g_test_message("id %d: %s", def->id, error->message);
				g_clear_error(&error);
				missing++;
				continue;
			}
			archive = (guint)lf_mobile_billboard_get_archive(billboard);
			records = lf_mobile_billboard_get_record_count(billboard);
			missing += check_state(assets, def, archive, records, 0, "move");
			missing += check_state(assets, def, archive, records, 5, "attack");
			missing += check_state(assets, def, archive, records, 10, "hurt");
			if (def->has_idle)
				missing += check_state(assets, def, archive, records, 15, "idle");
			if (def->has_ranged_attack1 || def->has_spell_animation)
				missing += check_state(assets, def, archive, records, 20, "ranged/spell");
			if (def->has_ranged_attack2)
				missing += check_state(assets, def, archive, records, 25, "ranged 2");
			image = lf_assets_load_texture_image(assets, archive, 0, 0, TRUE, &error);
			g_assert_no_error(error);
			g_assert_nonnull(image);

			/* death: the corpse record */
			corpse_archive = def->corpse_texture_archive;
			corpse_record = def->corpse_texture_record;
			if (g == 1 && def->female_corpse_texture_archive > 0) {
				corpse_archive = def->female_corpse_texture_archive;
				corpse_record = def->female_corpse_texture_record;
			}
			if (lf_assets_get_flat_frame_count(assets, (guint)corpse_archive, (guint)corpse_record) == 0) {
				g_test_message("id %d: corpse %d-%d missing", def->id, corpse_archive, corpse_record);
				missing++;
			}
		}
	}
	g_test_message("Daggerfall Enemy Expansion: %u new enemies, %u missing sprite record(s)", added,
	               missing);
	g_assert_cmpuint(added, >, 0);
	g_assert_cmpuint(missing, ==, 0);
	lf_dfmod_library_unmount(library, vfs);
}

/* ------------------------------------------------------------------ */
/* World of Daggerfall's locations                                    */
/* ------------------------------------------------------------------ */

typedef struct {
	LfWodLocations *index;
	LfAssets       *assets;
	LfBlocksFile   *blocks;
	GHashTable     *checked;   /* "kind name" already resolved */
	GHashTable     *missing;   /* "kind name" -> owner prefab */
	guint           resolved;
} WodCheck;

/* whether one object of a prefab (and every object it nests) resolves */
static void
wod_check_prefab(
	WodCheck    *c,
	const gchar *name,
	guint        depth
){
	const LfWodObject *o;
	guint n;
	guint i;

	o = lf_wod_locations_get_prefab(c->index, name, NULL, NULL, &n);
	for (i = 0; o != NULL && i < n; i++) {
		g_autofree gchar *key = NULL;
		g_autoptr(GError) error = NULL;
		gboolean ok;
		gint id;

		key = g_strdup_printf("%d %s", (gint)o[i].kind, o[i].name);
		if (g_hash_table_contains(c->checked, key))
			continue;
		ok = TRUE;
		switch (o[i].kind) {
		case LF_WOD_OBJECT_MODEL:
			ok = lf_assets_get_mesh(c->assets, (guint32)o[i].record_a, &error) != NULL;
			break;
		case LF_WOD_OBJECT_PREFAB: {
			gchar *end;

			id = (gint)g_ascii_strtoll(o[i].name, &end, 10);
			if (*end == '\0' && id > 0) {
				ok = lf_assets_get_mesh(c->assets, (guint32)id, &error) != NULL;
			} else {
				g_autoptr(LfMesh) mesh = NULL;

				mesh = lf_model_registry_get_named_prefab(lf_assets_get_model_registry(c->assets),
				                                          o[i].name, &error);
				ok = mesh != NULL;
			}
			break;
		}
		case LF_WOD_OBJECT_BILLBOARD: {
			gfloat w;
			gfloat h;

			ok = lf_assets_get_billboard_size(c->assets, (guint)o[i].record_a, (guint)o[i].record_b,
			                                  &w, &h, &error);
			break;
		}
		case LF_WOD_OBJECT_BLOCK: {
			guint index;
			const gchar *block;

			block = o[i].name;
			if (!lf_blocks_file_find_block(c->blocks, block, &index)) {
				block = lf_blocks_file_check_name(c->blocks, o[i].name);
				ok = block != NULL && lf_blocks_file_find_block(c->blocks, block, &index);
			}
			if (ok) {
				g_autoptr(LfRmbBlock) rmb = NULL;

				rmb = lf_blocks_file_get_rmb(c->blocks, index, &error);
				ok = rmb != NULL;
			}
			break;
		}
		case LF_WOD_OBJECT_LOCATION:
			ok = lf_wod_locations_get_prefab(c->index, o[i].name, NULL, NULL, &n) != NULL;
			if (ok && depth + 1 < LF_WOD_LOCATIONS_MAX_DEPTH)
				wod_check_prefab(c, o[i].name, depth + 1);
			o = lf_wod_locations_get_prefab(c->index, name, NULL, NULL, &n);
			break;
		default:
			break;
		}
		g_hash_table_add(c->checked, g_strdup(key));
		if (ok)
			c->resolved++;
		else
			g_hash_table_insert(c->missing, g_strdup(key),
			                    g_strdup_printf("%s%s%s", name, error != NULL ? ": " : "",
			                                    error != NULL ? error->message : ""));
	}
}

static void
test_packs_wod_locations(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfOverworld) overworld = NULL;
	g_autoptr(GHashTable) used = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *woods_path = NULL;
	LfWodLocations *index;
	const LfWodPlacement *all;
	LfWorldData *registry;
	LfWodStats stats;
	WodCheck check;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint kinds[4];
	guint n_all;
	guint i;
	gint64 start;
	gdouble worst;
	gdouble total;
	guint steps;
	gfloat pos[3];
	gfloat offset[3];

	if (!pack_installed("world-of-daggerfall"))
		return;

	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	registry = lf_world_data_get_for_vfs(vfs);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	woods_path = lf_fs_find_child_ci(arena2, "WOODS.WLD");
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	lf_blocks_file_set_world_data(blocks, registry);
	lf_maps_file_set_world_data(maps, registry);

	/* --- the index: every prefab and every row read --- */
	start = g_get_monotonic_time();
	index = lf_wod_locations_get_for_vfs(vfs);
	g_assert_nonnull(index);
	g_test_message("World of Daggerfall: index built in %.2f s",
	               (gdouble)(g_get_monotonic_time() - start) / 1e6);
	all = lf_wod_locations_get_all_placements(index, &n_all);
	memset(kinds, 0, sizeof(kinds));
	used = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < n_all; i++) {
		kinds[all[i].kind]++;
		g_hash_table_add(used, (gpointer)all[i].prefab);
	}
	g_test_message("World of Daggerfall: %u location prefabs (%u used by the lists), %u lists, "
	               "%u placements in %u map pixels (ground %u, overlapping %u, port %u, bridge %u); "
	               "%u rows skipped, %u placements without a prefab",
	               lf_wod_locations_get_prefab_count(index), g_hash_table_size(used),
	               lf_wod_locations_get_list_count(index), n_all,
	               lf_wod_locations_get_pixel_count(index), kinds[0], kinds[1], kinds[2], kinds[3],
	               lf_wod_locations_get_skipped_count(index),
	               lf_wod_locations_get_unresolved_count(index));
	g_test_message("World of Daggerfall: objects: %u models, %u billboards, %u editor markers, "
	               "%u nested prefabs, %u Unity prefabs, %u RMB blocks; %u left out",
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_MODEL),
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_BILLBOARD),
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_EDITOR),
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_LOCATION),
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_PREFAB),
	               lf_wod_locations_get_object_count(index, LF_WOD_OBJECT_BLOCK),
	               lf_wod_locations_get_skipped_object_count(index));
	g_assert_cmpuint(lf_wod_locations_get_prefab_count(index), >=, 300);
	g_assert_cmpuint(n_all, >, 300000);
	g_assert_cmpuint(lf_wod_locations_get_skipped_count(index), ==, 0);
	g_assert_cmpuint(lf_wod_locations_get_unresolved_count(index), ==, 0);

	/* --- every object of every prefab the lists place resolves --- */
	memset(&check, 0, sizeof(check));
	check.index = index;
	check.assets = assets;
	check.blocks = blocks;
	check.checked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	check.missing = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	start = g_get_monotonic_time();
	g_hash_table_iter_init(&iter, used);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		wod_check_prefab(&check, (const gchar *)key, 0);
	g_test_message("World of Daggerfall: %u distinct objects of the placed prefabs resolve, %u do "
	               "not (%.2f s)", check.resolved, g_hash_table_size(check.missing),
	               (gdouble)(g_get_monotonic_time() - start) / 1e6);
	g_hash_table_iter_init(&iter, check.missing);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_test_message("  missing %s (in %s)", (const gchar *)key, (const gchar *)value);
	g_assert_cmpuint(g_hash_table_size(check.missing), ==, 0);
	g_hash_table_unref(check.checked);
	g_hash_table_unref(check.missing);

	/* --- streamed: Daggerfall and twelve pixels east along the coast road --- */
	config = lf_config_new();
	g_object_set(config, "world-view-distance", 2, NULL);
	overworld = lf_overworld_new(config, hooks, assets, woods, maps, blocks);
	g_assert_true(lf_overworld_get_wod_locations(overworld) == index);
	{
		guint r;
		guint l;
		g_autoptr(LfLocation) daggerfall = NULL;
		gfloat at[3];

		g_assert_true(lf_maps_file_find_location(maps, NULL, "Daggerfall", &r, &l, &error));
		daggerfall = lf_maps_file_get_location(maps, r, l, &error);
		g_assert_no_error(error);
		start = g_get_monotonic_time();
		g_assert_true(lf_overworld_start_at_location(overworld, daggerfall, at, &error));
		g_assert_no_error(error);
		lf_overworld_update(overworld, at, 0.0, NULL);
		lf_overworld_load_pending(overworld);
		g_test_message("World of Daggerfall: the 5 x 5 around Daggerfall loaded in %.2f s with %u "
		               "of its locations", (gdouble)(g_get_monotonic_time() - start) / 1e6,
		               lf_overworld_get_wod_location_count(overworld));
		memcpy(pos, at, sizeof(pos));
	}
	worst = 0.0;
	total = 0.0;
	steps = 0;
	for (i = 0; i < 12 * 40; i++) {
		gint64 t;
		gdouble ms;

		/* a pixel in 40 steps; one pixel built per update at most */
		pos[0] += LF_TERRAIN_SIZE / 40.0f;
		memset(offset, 0, sizeof(offset));
		t = g_get_monotonic_time();
		lf_overworld_update(overworld, pos, 1.0 / 60.0, offset);
		ms = (gdouble)(g_get_monotonic_time() - t) / 1000.0;
		worst = MAX(worst, ms);
		total += ms;
		steps++;
		pos[0] += offset[0];
		pos[1] += offset[1];
		pos[2] += offset[2];
	}
	lf_overworld_load_pending(overworld);
	lf_overworld_get_wod_stats(overworld, &stats);
	g_test_message("World of Daggerfall streamed: %u locations built (%u left out over a town, %u "
	               "without a prefab), objects: %u models, %u billboards, %u markers, %u nested, "
	               "%u prefabs, %u blocks; %u spawns; %u missing; %u in the loaded pixels; %u pixels "
	               "built in %.2f ms on average, worst %.2f ms; update %.2f ms on average, worst %.2f ms",
	               stats.locations, stats.overlap, stats.unresolved,
	               stats.objects[LF_WOD_OBJECT_MODEL], stats.objects[LF_WOD_OBJECT_BILLBOARD],
	               stats.objects[LF_WOD_OBJECT_EDITOR], stats.objects[LF_WOD_OBJECT_LOCATION],
	               stats.objects[LF_WOD_OBJECT_PREFAB], stats.objects[LF_WOD_OBJECT_BLOCK],
	               stats.spawns, stats.missing, lf_overworld_get_wod_location_count(overworld),
	               stats.pixels, stats.build_ms / (gdouble)MAX(stats.pixels, 1u), stats.worst_ms,
	               total / (gdouble)MAX(steps, 1u), worst);
	g_assert_cmpuint(stats.locations, >, 0);
	g_assert_cmpuint(stats.missing, ==, 0);
	g_assert_cmpuint(stats.unresolved, ==, 0);

	g_clear_object(&overworld);
	lf_blocks_file_set_world_data(blocks, NULL);
	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;
	const gchar *env;

	/* resolved before the tests: env var first, then autodetection */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the packs, before the isolation moves XDG_DATA_HOME */
	env = g_getenv("LIBREFALL_ASSETS_DIR");
	if (env != NULL && env[0] != '\0')
		assets_dir = g_strdup(env);
	else
		assets_dir = g_build_filename(g_get_user_data_dir(), "librefall", "assets", NULL);

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/asset-packs/world-data", test_packs_world_data);
	g_test_add_func("/arena2/asset-packs/daggerfall-city", test_packs_daggerfall_city);
	g_test_add_func("/arena2/asset-packs/prefabs", test_packs_prefabs);
	g_test_add_func("/arena2/asset-packs/village", test_packs_village);
	g_test_add_func("/arena2/asset-packs/animals", test_packs_animals);
	g_test_add_func("/arena2/asset-packs/enemy-expansion", test_packs_enemy_expansion);
	g_test_add_func("/arena2/asset-packs/wod-locations", test_packs_wod_locations);
	return g_test_run();
}
