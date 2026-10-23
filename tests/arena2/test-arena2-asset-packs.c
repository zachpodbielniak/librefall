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
 *     missing (docs/world/wod-locations.org);
 *   - with World of Daggerfall - Terrain and - Biomes, the relief
 *     applies: the open sea stays at sea level, a dock's coast reaches
 *     the water, the Wrothgarian Mountains rise above their classic
 *     heights, Dak'fron gets its dunes, our roads run flatter than the
 *     ground beside them; (the wod-bridges unit) every bridge of the
 *     Bridges lists has water under its deck where the data implies a
 *     river, no ground over its deck's foot, the parts running into a
 *     town left out, the pixel edges its corridor crosses seamless; the climate map's biomes are counted and
 *     do not rewrite the climate, their ground sets (subtropical 004, desert2 003, Hammerfell mountain
 *     104, haunted woodlands 304) resolve all 224 tiles from
 *     the bundle (none missing), and a camp's enemies and treasure spawn
 *     when its pixel streams in and leave when it streams out
 *     (docs/world/wod-terrain.org);
 *   - the pack-gaps unit: every component of every prefab is counted,
 *     handled or left out with its reason, and nothing that is seen or
 *     touched is left out (particle systems, CustomDoors, sphere and
 *     capsule colliders handled; the corpse prefab's runtime scripts
 *     left); Daggerfall's chimneys smoke; every building of World of
 *     Daggerfall's farms and docks builds its interior and one is entered
 *     from its door; the streamed enemies survive a save and a load (the
 *     killed one stays dead); no ground or rock placement stays on
 *     librefall's roads (moved off or left out, counted);
 *   - the pack-finish unit: every imported component listed, Windmills of
 *     Daggerfall's seven spinning GameObjects found, no prefab material
 *     drawn white for a texture that does not resolve; the water drawn
 *     over every bridge's and dock's pixel one surface with no ground
 *     above it;
 *   - the pack-behaviours unit: every behaviour component acted on (the
 *     material swaps with every texture they name resolving but the one
 *     the pack lacks, the winter smoke, the crop fields, the 36 crops,
 *     the troll corpse), the grass mound's winter snow, the crops in
 *     Daggerfall's and Arkbridge's fields, the winter smoke off in summer
 *     and on in winter, the villages' trees snowy in winter, a Beautiful
 *     Villages farm's field laid; every wet cell of every bridge's and
 *     dock's pixel a water volume (but a cliff's face);
 *   - the crops-parity unit: the winter plant (TEXTURE.505 record 26)
 *     in the user's data, small; DET Harvestable Crops' text database
 *     read; Daggerfall Expanded Textures' seasonal records of every
 *     crop of archive 10035 (10036 .. 10038), and the seasonal crops in
 *     Daggerfall's and Arkbridge's gardens drawn by the season; the
 *     classic crops of a town drawn as the winter plant in winter.
 *
 * Skips when no pack (or no Daggerfall data) is installed.  The bundles'
 * decoded files go to the isolated cache; nothing is committed.
 */

#include <librefall.h>
#include <libregnum.h>
#include "mod/lf-dfmod-private.h"
#include "assets/lf-prefab-models-private.h"
#include "formats/lf-mesh-private.h"
#include "world/lf-scene-private.h"
#include "world/lf-particle-fx-private.h"
#include "world/lf-wod-locations-private.h"
#include "world/lf-location-builder-private.h"
#include "world/lf-terrain-rivers-private.h"
#include "world/lf-wod-rivers-private.h"
#include "world/lf-wod-biomes-private.h"
#include "look/lf-world-look-private.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

static gchar *arena2 = NULL;
static gchar *assets_dir = NULL;
static gchar *dfu_tables = NULL;   /* Daggerfall Unity's Tables directory, when found */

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

/* whether pack @id is installed (no skip either way) */
static gboolean
pack_present(const gchar *id)
{
	g_autofree gchar *dir = NULL;

	dir = assets_dir != NULL ? g_build_filename(assets_dir, id, NULL) : NULL;
	return dir != NULL && has_dfmod(dir);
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

	/* pack gaps: the RMB Resource Pack's chimney smoke over the roofs;
	 * pack-behaviours: its 52991, DisableOutsideWinter, smokes in winter
	 * only (none of it in the summer this city was built for) */
	if (pack_present("rmb-resource-pack")) {
		LfParticleFxSet *fx;
		gfloat eye[3];
		gint64 start;
		guint s;

		fx = lf_scene_get_particles(scene);
		g_assert_nonnull(fx);
		g_assert_true(lf_particle_fx_set_get_emitter(fx, 0, eye, NULL));
		eye[1] += 2.0f;
		for (s = 0; s < 60; s++)
			lf_scene_step_particles(scene, 1.0f / 60.0f, eye);
		g_test_message("Daggerfall in summer: %u winter-only object(s), %u particles",
		               lf_scene_get_winter_only_count(scene), lf_particle_fx_set_get_particle_count(fx));
		if (lf_scene_get_winter_only_count(scene) == lf_particle_fx_set_get_emitter_count(fx))
			g_assert_cmpuint(lf_particle_fx_set_get_particle_count(fx), ==, 0);
		lf_scene_set_season(scene, LF_WORLD_SEASON_WINTER);
		start = g_get_monotonic_time();
		for (s = 0; s < 180; s++)
			lf_scene_step_particles(scene, 1.0f / 60.0f, eye);
		g_test_message("Daggerfall: %u smoke emitter(s) in %u system(s); %u near the first one emit, "
		               "%u particles after 3 s (%.3f ms a step)", lf_particle_fx_set_get_emitter_count(fx),
		               lf_particle_fx_set_get_system_count(fx), lf_particle_fx_set_get_active_emitter_count(fx),
		               lf_particle_fx_set_get_particle_count(fx),
		               (gdouble)(g_get_monotonic_time() - start) / 1000.0 / 180.0);
		g_assert_cmpuint(lf_particle_fx_set_get_emitter_count(fx), >, 0);
		g_assert_cmpuint(lf_particle_fx_set_get_particle_count(fx), >, 0);
	}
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

/*
 * The columns past the classic ones, the custom spells and the settings:
 * every set cell maps to a behaviour librefall applies, every spell a
 * spellbook or an on-hit code names can be cast (the pack's
 * SpellRecords.json merged over SPELLS.STD), and the pack's settings are
 * read.
 */
static void
check_expansion_extras(
	LfConfig       *config,
	LfVfs          *vfs,
	LfEnemyCatalog *catalog
){
	static const gchar *const columns[] = {
		"Group", "Language", "Spellbook", "OnHit", "NoBlood", "EquipmentTable", "corpse-prefab",
		"setting:DisableTrollRespawn"
	};
	g_autoptr(LfMagic) magic = NULL;
	LfEffectRegistry *registry;
	const gint *ids;
	guint n_ids;
	guint spells;
	guint castable;
	guint respawning;
	guint i;

	for (i = 0; i < G_N_ELEMENTS(columns); i++) {
		guint set;
		guint applied;

		g_assert_true(lf_enemy_expansion_get_column_report(catalog, columns[i], &set, &applied));
		g_test_message("Daggerfall Enemy Expansion: %s set by %u, %u applied", columns[i], set,
		               applied);
		g_assert_cmpuint(set, >, 0);
		/* EquipmentTable is the pack's only with Roleplay & Realism's
		 * realistic equipment, not ported: read, never applied */
		if (g_strcmp0(columns[i], "EquipmentTable") == 0)
			g_assert_cmpuint(applied, ==, 0);
		else
			g_assert_cmpuint(applied, ==, set);
	}

	/* --- the custom spells, and every spell the enemies are given --- */
	magic = lf_magic_new(config, NULL, vfs);
	registry = lf_magic_get_registry(magic);
	g_test_message("Daggerfall Enemy Expansion: %u spell records from SpellRecords.json",
	               lf_effect_registry_get_mod_spell_count(registry));
	g_assert_cmpuint(lf_effect_registry_get_mod_spell_count(registry), >=, 4);
	for (i = 500; i < 500 + lf_effect_registry_get_mod_spell_count(registry); i++) {
		g_autoptr(LfEffectBundleSettings) settings = NULL;
		g_autoptr(GError) error = NULL;

		settings = lf_effect_registry_classic_spell_settings(registry, (gint)i, &error);
		g_assert_no_error(error);
		g_assert_nonnull(settings);
	}
	ids = lf_enemy_catalog_get_ids(catalog, &n_ids);
	spells = 0;
	castable = 0;
	respawning = 0;
	for (i = 0; i < n_ids; i++) {
		const LfMobileEnemy *def;
		guint k;

		def = lf_enemy_catalog_lookup(catalog, ids[i]);
		if (def->respawn_seconds > 0.0f) {
			respawning++;
			g_assert_cmpint(def->ash_texture_archive, >, 0);
		}
		for (k = 0; def->has_spellbook && k < def->n_spellbook; k++) {
			g_autoptr(LfEffectBundleSettings) settings = NULL;
			g_autoptr(GError) error = NULL;

			spells++;
			settings = lf_effect_registry_classic_spell_settings(registry, def->spellbook[k], &error);
			if (settings != NULL)
				castable++;
			else
				g_test_message("id %d: spell %d: %s", def->id, def->spellbook[k], error->message);
		}
	}
	g_test_message("Daggerfall Enemy Expansion: %u spellbook entries, %u castable; %u enemies "
	               "whose corpse gets back up", spells, castable, respawning);
	g_assert_cmpuint(castable, ==, spells);
	g_assert_cmpuint(respawning, >, 0);
}

/*
 * The parity unit's checks: the laboratory's two tables (DefaultLaboratory
 * and DwarvenLab) as candidates, picked per dungeon; the new enemies in
 * Daggerfall Unity's own Quests-Foes table and a quest naming one; the
 * will-o'-wisp's and the hell hound's emission maps as glow layers that
 * light part of the sprite, not all of it.
 */
static void
check_expansion_parity(
	LfVfs          *vfs,
	LfAssets       *assets,
	LfEnemyCatalog *catalog
){
	static const guint glowing[] = { 1610, 1614 };
	const gint *a;
	const gint *b;
	guint na;
	guint nb;
	guint i;

	/* --- the laboratory: two candidates, both used by some dungeon --- */
	g_assert_cmpuint(lf_enemy_catalog_get_encounter_candidate_count(catalog, 9), ==, 2);
	a = lf_enemy_catalog_get_encounter_candidate(catalog, 9, 0, &na);
	b = lf_enemy_catalog_get_encounter_candidate(catalog, 9, 1, &nb);
	g_assert_nonnull(a);
	g_assert_nonnull(b);
	g_assert_true(na != nb || memcmp(a, b, na * sizeof(gint)) != 0);
	{
		gboolean seen[2] = { FALSE, FALSE };
		guint32 u;

		for (u = 0; u < 64; u++)
			seen[lf_enemy_catalog_select_dungeon_encounters(catalog, 9, u * 4099u, (gint)(u % 62))] = TRUE;
		g_assert_true(seen[0] && seen[1]);
	}
	g_test_message("Daggerfall Enemy Expansion: the laboratory has %u tables", 2u);

	/* --- the quest foes, into Daggerfall Unity's own table --- */
	if (dfu_tables != NULL) {
		g_autoptr(LfQuestDfuTables) tables = NULL;
		g_autoptr(LfQuest) quest = NULL;
		g_autoptr(GError) error = NULL;
		guint before;
		guint added;
		gint id;

		tables = lf_quest_dfu_tables_new_from_dir(dfu_tables, &error);
		g_assert_no_error(error);
		before = lf_quest_dfu_tables_get_row_count(tables, LF_QUEST_DFU_TABLE_FOES);
		added = lf_enemy_expansion_register_quest_foes(catalog, tables);
		g_test_message("Daggerfall Enemy Expansion: %u new foes named for quests (%u before)", added,
		               before);
		g_assert_cmpuint(added, >, 0);
		g_assert_cmpuint(lf_quest_dfu_tables_get_row_count(tables, LF_QUEST_DFU_TABLE_FOES), ==,
		                 before + added);
		/* a two-word foe by its underscored name, and a classic one */
		{
			const gint *ids;
			guint n_ids;
			guint k;
			gint two_word;
			g_autofree gchar *quest_name = NULL;
			g_autofree gchar *text = NULL;

			ids = lf_enemy_catalog_get_ids(catalog, &n_ids);
			two_word = -1;
			for (k = 0; k < n_ids && two_word < 0; k++) {
				const gchar *name;

				name = lf_enemy_catalog_get_name(catalog, ids[k]);
				if (ids[k] >= 256 && name != NULL && strchr(name, ' ') != NULL) {
					two_word = ids[k];
					quest_name = g_strdelimit(g_strdup(name), " ", '_');
				}
			}
			g_assert_cmpint(two_word, >=, 0);
			g_assert_true(lf_quest_dfu_tables_lookup(tables, LF_QUEST_DFU_TABLE_FOES, quest_name, "id", &id));
			text = g_strdup_printf("Quest: TDEX\nQRC:\nMessage:  1011\nx\n\nQBN:\nFoe _f_ is %s\n"
			                       "Foe _t_ is Troll\n\n\tsay 1011\n", quest_name);
			quest = lf_quest_new_from_dfu_text(text, tables, 0, NULL, &error);
			g_assert_no_error(error);
			g_assert_nonnull(quest);
			g_assert_cmpint(lf_quest_get_resource(quest, (guint)lf_quest_find_resource(quest, "f"))->foe_type,
			                ==, two_word);
			g_test_message("Daggerfall Enemy Expansion: a quest names %s (id %d)", quest_name, id);
		}
	} else {
		g_test_message("no Daggerfall Unity Tables (LIBREFALL_DFU_QUESTS): the quest foes are not checked");
	}

	/* --- the emission maps: the glow layer is the map (its colour times
	 * its alpha gives the map's colour back) over the sprite's pixels --- */
	for (i = 0; i < G_N_ELEMENTS(glowing); i++) {
		g_autoptr(GrlImage) glow = NULL;
		g_autoptr(GrlImage) source = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *map = NULL;
		const guint8 *g;
		const guint8 *m;
		gsize n;
		gsize k;
		guint lit;
		guint worst;

		map = lf_dfu_find_texture(vfs, glowing[i], 0, 0, LF_DFU_TEXTURE_MAP_EMISSION, NULL);
		g_assert_nonnull(map);
		glow = lf_assets_load_sprite_glow(assets, glowing[i], 0, 0, &error);
		g_assert_no_error(error);
		g_assert_nonnull(glow);
		source = grl_image_new_from_file(map);
		g_assert_nonnull(source);
		g_assert_cmpint(grl_image_get_width(glow), ==, grl_image_get_width(source));
		g_assert_cmpint(grl_image_get_height(glow), ==, grl_image_get_height(source));
		n = (gsize)grl_image_get_width(glow) * (gsize)grl_image_get_height(glow);
		g = grl_image_get_pixels(glow, NULL);
		m = grl_image_get_pixels(source, NULL);
		lit = 0;
		worst = 0;
		for (k = 0; k < n; k++) {
			guint c;

			if (m[k * 4 + 3] == 0) {
				g_assert_cmpuint(g[k * 4 + 3], ==, 0);
				continue;
			}
			if (g[k * 4 + 3] > 0)
				lit++;
			for (c = 0; c < 3; c++) {
				gint back;

				back = (gint)((g[k * 4 + c] * g[k * 4 + 3] + 127) / 255);
				worst = MAX(worst, (guint)ABS(back - (gint)m[k * 4 + c]));
			}
		}
		g_test_message("Daggerfall Enemy Expansion: archive %u record 0: %u pixels glow, the map "
		               "given back within %u", glowing[i], lit, worst);
		g_assert_cmpuint(lit, >, 0);
		g_assert_cmpuint(worst, <=, 2);
	}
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
	check_expansion_extras(config, vfs, catalog);
	check_expansion_parity(vfs, assets, catalog);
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
	g_test_message("World of Daggerfall streamed: %u building doors lead into interiors", stats.doors);

	g_clear_object(&overworld);
	lf_blocks_file_set_world_data(blocks, NULL);
	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}


/* removes @path and everything below it */
static void
remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = g_build_filename(path, name, NULL);

		if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
			remove_tree(child);
		else
			(void)g_remove(child);
	}
	(void)g_rmdir(path);
}

/* the steepest rise of a sample between its four neighbours, metres per metre */
static gfloat
sample_slope(
	LfTerrainSample *sample,
	gint             x,
	gint             y
){
	gfloat scale;
	gfloat dx;
	gfloat dy;

	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample) /
	        (2.0f * LF_TERRAIN_SIZE / (gfloat)(LF_TERRAIN_HEIGHTMAP_DIM - 1));
	dx = (lf_terrain_sample_get_height(sample, x + 1, y) - lf_terrain_sample_get_height(sample, x - 1, y)) *
	     scale;
	dy = (lf_terrain_sample_get_height(sample, x, y + 1) - lf_terrain_sample_get_height(sample, x, y - 1)) *
	     scale;
	return sqrtf(dx * dx + dy * dy);
}

/* the lowest and highest height of a sample, metres */
static void
sample_range(
	LfTerrainSample *sample,
	gfloat          *low,
	gfloat          *high
){
	gfloat scale;
	gint x;
	gint y;

	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	*low = G_MAXFLOAT;
	*high = -G_MAXFLOAT;
	for (y = 0; y < LF_TERRAIN_HEIGHTMAP_DIM; y++) {
		for (x = 0; x < LF_TERRAIN_HEIGHTMAP_DIM; x++) {
			gfloat h;

			h = lf_terrain_sample_get_height(sample, x, y) * scale;
			*low = MIN(*low, h);
			*high = MAX(*high, h);
		}
	}
}

static LfTerrainSample *
take_sample(
	LfTerrainSampler *sampler,
	gint              x,
	gint              y
){
	g_autoptr(GError) error = NULL;
	LfTerrainSample *sample;

	sample = lf_terrain_sampler_sample(sampler, x, y, &error);
	g_assert_no_error(error);
	g_assert_nonnull(sample);
	return sample;
}

static guint
count_enemies(LfEntityManager *manager)
{
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < lf_entity_manager_get_count(manager); i++)
		if (LF_IS_ENEMY(lf_entity_manager_get_entity(manager, i)))
			n++;
	return n;
}

/* map pixel (@x, @y) of @sampler, sampled once into @cache */
static LfTerrainSample *
cached_sample(
	GHashTable       *cache,
	LfTerrainSampler *sampler,
	gint              x,
	gint              y
){
	LfTerrainSample *sample;
	gpointer key;

	key = GINT_TO_POINTER(y * LF_MAP_PIXEL_WIDTH + x + 1);
	sample = (LfTerrainSample *)g_hash_table_lookup(cache, key);
	if (sample == NULL) {
		sample = take_sample(sampler, x, y);
		g_hash_table_insert(cache, key, sample);
	}
	return sample;
}

/* the cache's values: a sample, or NULL for a pixel that did not sample */
static void
sample_unref_null(gpointer data)
{
	if (data != NULL)
		lf_terrain_sample_unref((LfTerrainSample *)data);
}

/* map pixel (@x, @y) of @sampler sampled once into @cache; every pixel
 * samples (a region grown by world data once read MAPS.BSA's own
 * records at wrong offsets, and three pixels near (120, 260) failed) */
static LfTerrainSample *
cached_try(
	GHashTable       *cache,
	LfTerrainSampler *sampler,
	gint              x,
	gint              y
){
	LfTerrainSample *sample;
	gpointer key;

	key = GINT_TO_POINTER(y * LF_MAP_PIXEL_WIDTH + x + 1);
	if (g_hash_table_lookup_extended(cache, key, NULL, (gpointer *)&sample))
		return sample;
	{
		g_autoptr(GError) error = NULL;

		sample = lf_terrain_sampler_sample(sampler, x, y, &error);
		g_assert_no_error(error);
		g_assert_nonnull(sample);
	}
	g_hash_table_insert(cache, key, sample);
	return sample;
}


/*
 * WaterCheck (pack-finish):
 * The water the world look draws over a sample: its river and pond
 * levels (lf_world_look_river_water()), then the raised water tiles
 * (lf_world_look_raised_water()).  A raised cell must have no ground of
 * its four corners above the water at any of them (the light and dark
 * triangles of World of Daggerfall's rivers were such ground); a river
 * or pond cell is a shore cell when a corner's ground stands above its
 * water (the bank, by design), counted.
 */
typedef struct {
	guint  samples;
	guint  raised;
	guint  river;
	guint  shore;
	guint  bad;
	gfloat worst;    /* the most ground over water in a raised cell, metres */
	/* pack-behaviours: the water volumes (lf_world_look_fill_inland_water()) */
	guint  regions;  /* regions laid over the samples */
	guint  covered;  /* wet cells whose middle is under a region's surface */
	guint  missing;  /* wet cells without one */
	guint  cliffs;   /* wet cells over a cliff's face (no volume by design) */
	guint  divable;  /* wet cells 2 m deep or more at their lowest corner */
	gfloat deepest;  /* metres */
} WaterCheck;

static void
water_check(
	LfTerrainSample *sample,
	WaterCheck      *check
){
	g_autofree gfloat *wy = NULL;
	g_autofree guint8 *cells = NULL;
	g_autofree guint8 *river = NULL;
	const gfloat *heights;
	gfloat scale;
	gint k;
	gint c;

	check->samples++;
	/* pack-behaviours: the sample's water volumes, every wet cell covered */
	{
		g_autoptr(LfConfig) config = lf_config_new();
		g_autoptr(LfWorldLook) look = lf_world_look_new(config);
		g_autoptr(LfWater) water = lf_water_new();
		g_autofree gfloat *vy = NULL;
		g_autofree guint8 *vcells = NULL;
		g_autofree guint8 *volumes = NULL;
		const gdouble origin[3] = { 0.0, 0.0, 0.0 };
		const gfloat *h;
		gfloat vscale;
		gint mx;
		gint my;
		gint vk;
		gint vc;

		lf_terrain_sample_get_map_pixel(sample, &mx, &my);
		lf_world_look_pixel_loaded(look, mx, my, sample);
		check->regions += lf_world_look_fill_inland_water(look, water, origin, (gdouble)mx * LF_TERRAIN_SIZE,
		                                                  (gdouble)my * LF_TERRAIN_SIZE,
		                                                  (gdouble)(mx + 1) * LF_TERRAIN_SIZE - 0.01,
		                                                  (gdouble)(my + 1) * LF_TERRAIN_SIZE - 0.01,
		                                                  LF_WATER_INLAND_LEVEL);
		(void)lf_world_look_river_water(sample, &vy, &vcells);
		(void)lf_world_look_raised_water(sample, &vy, &vcells);
		volumes = lf_world_look_volume_cells(sample, vy, vcells);
		h = lf_terrain_sample_get_heights(sample, NULL);
		vscale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
		for (vk = 0; vcells != NULL && vk < LF_TERRAIN_TILEMAP_DIM; vk++) {
			for (vc = 0; vc < LF_TERRAIN_TILEMAP_DIM; vc++) {
				gfloat probe[3];
				gfloat surface;
				gfloat lowest;
				gint corner;

				if (vcells[(gsize)vk * LF_TERRAIN_TILEMAP_DIM + vc] == 0)
					continue;
				probe[0] = (gfloat)((gdouble)mx * LF_TERRAIN_SIZE + ((gdouble)vc + 0.5) * LF_TERRAIN_TILE_SIZE);
				probe[1] = 0.0f;
				probe[2] = (gfloat)((gdouble)my * LF_TERRAIN_SIZE + ((gdouble)vk + 0.5) * LF_TERRAIN_TILE_SIZE);
				if (!lf_water_get_surface(water, probe, &surface)) {
					if (volumes != NULL && volumes[(gsize)vk * LF_TERRAIN_TILEMAP_DIM + vc] == 0)
						check->cliffs++;
					else
						check->missing++;
					continue;
				}
				check->covered++;
				lowest = G_MAXFLOAT;
				for (corner = 0; corner < 4; corner++)
					lowest = MIN(lowest, h[(gsize)(LF_TERRAIN_HEIGHTMAP_DIM - 1 - (vk + corner / 2)) *
					                      LF_TERRAIN_HEIGHTMAP_DIM + vc + corner % 2] * vscale);
				if (surface - lowest >= 2.0f)
					check->divable++;
				check->deepest = MAX(check->deepest, surface - lowest);
			}
		}
	}
	(void)lf_world_look_river_water(sample, &wy, &cells);
	if (cells != NULL)
		river = g_memdup2(cells, (gsize)LF_TERRAIN_TILEMAP_DIM * LF_TERRAIN_TILEMAP_DIM);
	(void)lf_world_look_raised_water(sample, &wy, &cells);
	if (cells == NULL)
		return;
	heights = lf_terrain_sample_get_heights(sample, NULL);
	scale = LF_TERRAIN_MAX_HEIGHT * lf_terrain_sample_get_terrain_scale(sample);
	for (k = 0; k < LF_TERRAIN_TILEMAP_DIM; k++) {
		for (c = 0; c < LF_TERRAIN_TILEMAP_DIM; c++) {
			gboolean is_river;
			gfloat over;
			gint a;
			gint b;

			if (cells[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] == 0)
				continue;
			is_river = river != NULL && river[(gsize)k * LF_TERRAIN_TILEMAP_DIM + c] != 0;
			/* the most any corner's ground stands over any corner's water */
			over = -G_MAXFLOAT;
			for (a = 0; a < 4; a++) {
				gfloat w = wy[(gsize)(k + a / 2) * LF_TERRAIN_HEIGHTMAP_DIM + c + a % 2];

				for (b = 0; b < 4; b++) {
					gfloat g = heights[(gsize)(LF_TERRAIN_HEIGHTMAP_DIM - 1 - (k + b / 2)) *
					                   LF_TERRAIN_HEIGHTMAP_DIM + c + b % 2] * scale;

					over = MAX(over, g - w);
				}
			}
			if (is_river) {
				check->river++;
				if (over > 0.0f)
					check->shore++;
				continue;
			}
			check->raised++;
			/* 5 cm over the highest ground; a hair of rounding allowed */
			if (over > -0.049f) {
				check->bad++;
				check->worst = MAX(check->worst, over);
			}
		}
	}
}

static void
test_packs_wod_terrain(void)
{
	static const gint ARCHIVES[4] = { 3, 4, 104, 304 };
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfTerrainSampler) classic = NULL;
	g_autoptr(LfTerrainSampler) sampler = NULL;
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *woods_path = NULL;
	LfWodTerrain *terrain;
	LfWodBiomes *biomes;
	guint changed;
	guint missing;
	guint from_pack;
	guint a;
	gint64 start;
	gdouble classic_ms;
	gdouble wod_ms;
	gint x;
	gint y;

	if (!pack_installed("world-of-daggerfall"))
		return;

	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	woods_path = lf_fs_find_child_ci(arena2, "WOODS.WLD");
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	if (lf_maps_file_get_climate_pak(maps) == NULL) {
		g_autofree gchar *pak_path = lf_fs_find_child_ci(arena2, "CLIMATE.PAK");
		g_autoptr(LfPakFile) pak = lf_pak_file_new_from_file(pak_path, &error);

		g_assert_no_error(error);
		lf_maps_file_set_climate_pak(maps, pak);
	}

	/* --- the packs read --- */
	start = g_get_monotonic_time();
	terrain = lf_wod_terrain_get_for_vfs(vfs);
	biomes = lf_wod_biomes_get_for_vfs(vfs);
	g_test_message("World of Daggerfall - Terrain and - Biomes read in %.2f s",
	               (gdouble)(g_get_monotonic_time() - start) / 1e6);
	g_assert_nonnull(terrain);
	g_assert_true(lf_wod_terrain_is_complete(terrain));
	g_assert_cmpuint(lf_wod_terrain_get_generator_count(terrain), >=, 10);
	g_assert_true(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_ROAD));
	g_assert_true(lf_wod_terrain_has_map(terrain, LF_WOD_TERRAIN_MAP_PORT));
	g_assert_nonnull(biomes);
	g_test_message("climate map: %u savanna, %u heath, %u river pixels",
	               lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_SAVANNA),
	               lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_HEATH),
	               lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_RIVER));
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_SAVANNA), >, 10000);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_HEATH), >, 5000);
	g_assert_cmpuint(lf_wod_biomes_get_biome_count(biomes, LF_WOD_BIOME_RIVER), >, 3000);

	/* --- the 224 tiles: every record of the four sets from the bundle --- */
	missing = 0;
	from_pack = 0;
	for (a = 0; a < G_N_ELEMENTS(ARCHIVES); a++) {
		gint r;

		g_assert_cmpuint(lf_wod_biomes_get_tile_count(biomes, ARCHIVES[a]), ==,
		                 LF_WOD_BIOMES_TILE_RECORDS);
		for (r = 0; r < LF_WOD_BIOMES_TILE_RECORDS; r++) {
			g_autoptr(GrlImage) image = NULL;
			g_autoptr(GError) failure = NULL;
			g_autofree gchar *rel = NULL;
			g_autofree gchar *path = NULL;
			const gchar *owner;

			rel = g_strdup_printf("Textures/%03d_%d-0.png", ARCHIVES[a], r);
			owner = NULL;
			path = lf_vfs_find_override(vfs, rel, &owner);
			if (path != NULL && owner != NULL && strstr(owner, "biomes") != NULL)
				from_pack++;
			image = lf_assets_load_texture_image(assets, (guint)ARCHIVES[a], (guint)r, 0, FALSE, &failure);
			if (image == NULL) {
				g_test_message("  tile %03d_%d: %s", ARCHIVES[a], r, failure->message);
				missing++;
			}
		}
	}
	g_test_message("ground tiles: %u of 224 from World of Daggerfall - Biomes, %u missing", from_pack,
	               missing);
	g_assert_cmpuint(missing, ==, 0);
	g_assert_cmpuint(from_pack, ==, 224);

	/* --- the climate: dilated, then the map --- */
	lf_terrain_dilate_coastal_climate(maps, 2);
	changed = lf_wod_biomes_apply_climate(biomes, maps);
	g_test_message("climate map: %u map pixels change climate", changed);
	g_assert_cmpuint(changed, ==, 0);

	classic = lf_terrain_sampler_new(woods, maps, NULL);
	sampler = lf_terrain_sampler_new(woods, maps, NULL);
	lf_terrain_sampler_set_wod_terrain(sampler, terrain);
	lf_terrain_sampler_set_wod_biomes(sampler, biomes);

	/* --- the cost of a pixel, the 10 x 10 around Daggerfall --- */
	start = g_get_monotonic_time();
	for (y = 205; y < 215; y++)
		for (x = 200; x < 210; x++)
			lf_terrain_sample_unref(take_sample(classic, x, y));
	classic_ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0 / 100.0;
	start = g_get_monotonic_time();
	for (y = 205; y < 215; y++)
		for (x = 200; x < 210; x++)
			lf_terrain_sample_unref(take_sample(sampler, x, y));
	wod_ms = (gdouble)(g_get_monotonic_time() - start) / 1000.0 / 100.0;
	g_test_message("sampling a map pixel: %.2f ms classic, %.2f ms with the relief", classic_ms, wod_ms);

	/* --- the ground sets and climates of the biomes --- */
	{
		gint found[4];
		guint k;

		for (k = 0; k < 4; k++)
			found[k] = 0;
		for (y = 0; y < LF_MAP_PIXEL_HEIGHT; y++) {
			for (x = 0; x < LF_MAP_PIXEL_WIDTH; x++) {
				gint climate;
				gint archive;

				climate = lf_maps_file_get_climate_index(maps, x, y);
				archive = lf_wod_biomes_get_ground_archive_for_region(biomes, x, y, climate,
				            lf_maps_file_get_region_for_map_pixel(maps, x, y), FALSE);
				for (k = 0; k < 4; k++)
					if (archive == ARCHIVES[k])
						found[k]++;
			}
		}
		g_test_message("ground sets: %d pixels on 003, %d on 004, %d on 104, %d on 304", found[0],
		               found[1], found[2], found[3]);
		for (k = 0; k < 4; k++)
			g_assert_cmpint(found[k], >, 0);
	}

	/* --- heights at known places --- */
	{
		g_autoptr(LfTerrainSample) sea = NULL;
		g_autoptr(LfTerrainSample) dock = NULL;
		g_autoptr(LfTerrainSample) wroth = NULL;
		g_autoptr(LfTerrainSample) wroth_c = NULL;
		g_autoptr(LfTerrainSample) dak = NULL;
		g_autoptr(LfTerrainSample) dak_c = NULL;
		g_autoptr(LfTerrainSample) peak = NULL;
		gfloat low;
		gfloat high;
		gfloat low_c;
		gfloat high_c;
		gfloat ocean;

		ocean = LF_TERRAIN_OCEAN_ELEVATION * LF_TERRAIN_DEFAULT_SCALE;
		/* the open Iliac Bay */
		sea = take_sample(sampler, 500, 260);
		sample_range(sea, &low, &high);
		g_test_message("the Iliac Bay (500, 260): %.1f .. %.1f m (sea level %.1f m)", low, high, ocean);
		g_assert_cmpfloat(high, <, ocean + 0.5f);
		/* Westhead Moor Docks' coast: water and land */
		dock = take_sample(sampler, 207, 223);
		sample_range(dock, &low, &high);
		g_test_message("Westhead Moor Docks (207, 223): %.1f .. %.1f m", low, high);
		g_assert_cmpfloat(low, <, ocean + 0.5f);
		g_assert_cmpfloat(high, >, ocean + 2.0f);
		/* the Wrothgarian Mountains */
		wroth = take_sample(sampler, 853, 71);
		wroth_c = take_sample(classic, 853, 71);
		sample_range(wroth, &low, &high);
		sample_range(wroth_c, &low_c, &high_c);
		g_test_message("Wrothgarian Mountains (853, 71): %.1f .. %.1f m, classic %.1f .. %.1f m", low, high,
		               low_c, high_c);
		/* deriv blue 129: base near 560 m, and jordan is nearly flat
		 * across this one pixel, so the published plateau sits under
		 * the classic ridge instead of over it */
		g_assert_cmpfloat(low, >, 650.0f);
		g_assert_cmpfloat(high, <, 760.0f);
		g_assert_cmpfloat(high, <, high_c);
		/* the brightest deriv texel, map pixel (130, 112), blue 246.
		 * The pixel is not all that bright, so its floor stays under
		 * the 800 m base; the crest is still well above Wrothgarian */
		peak = take_sample(sampler, 130, 112);
		sample_range(peak, &low, &high);
		g_test_message("bright deriv (130, 112): %.1f .. %.1f m", low, high);
		g_assert_cmpfloat(low, >, 700.0f);
		g_assert_cmpfloat(high, >, 880.0f);
		g_assert_cmpfloat(high, <, 950.0f);
		/* Dak'fron's dunes */
		dak = take_sample(sampler, 604, 475);
		dak_c = take_sample(classic, 604, 475);
		sample_range(dak, &low, &high);
		sample_range(dak_c, &low_c, &high_c);
		g_test_message("Dak'fron (604, 475): %.1f .. %.1f m, classic %.1f .. %.1f m; ground %d", low, high,
		               low_c, high_c, lf_terrain_sample_get_ground_archive(dak, FALSE));
		g_assert_cmpfloat(high - low, >, high_c - low_c);
	}

	/* --- pack gaps and wod-docks: every dock of the port lists stands
	 * with everything it covers (its landing, pier and boats, the measured
	 * extent) over water, its deck on the water and no ground over it; the
	 * basins that cross a pixel's edge match on both sides --- */
	if (lf_wod_locations_get_for_vfs(vfs) != NULL) {
		g_autoptr(LfBlocksFile) blocks = NULL;
		g_autoptr(LfMapsFile) docks_maps = NULL;
		g_autoptr(LfTerrainSampler) docks_sampler = NULL;
		g_autoptr(GHashTable) cache = NULL;
		g_autofree gchar *blocks_path = NULL;
		LfWodLocations *index;
		const LfWodPlacement *all;
		gfloat ocean;
		gfloat scale;
		guint n_all;
		guint measured;
		guint docks;
		guint harbours;
		guint ponds;
		guint moved;
		guint dry_docks;
		guint town_docks;
		guint buried;
		guint crossing;
		guint edges;
		guint covered_total;
		guint pier_in_town;
		WaterCheck dock_water;
		gfloat seam;
		guint first;
		gint64 start;
		guint i;

		blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
		blocks = lf_blocks_file_new_from_file(blocks_path, &error);
		g_assert_no_error(error);
		lf_blocks_file_set_world_data(blocks, lf_world_data_get_for_vfs(vfs));
		index = lf_wod_locations_get_for_vfs(vfs);
		start = g_get_monotonic_time();
		measured = lf_wod_locations_measure_docks(index, assets, blocks);
		g_test_message("dock prefabs measured: %u in %.1f ms", measured,
		               (gdouble)(g_get_monotonic_time() - start) / 1000.0);
		g_assert_cmpuint(measured, >=, 10);
		/* the locations shape the terrain as they do in a game: with the
		 * blocks and the world data's towns (World of Daggerfall's own
		 * among them), so the towns' rectangles are there */
		docks_maps = lf_maps_file_new_from_file(maps_path, &error);
		g_assert_no_error(error);
		if (lf_maps_file_get_climate_pak(docks_maps) == NULL) {
			g_autofree gchar *pak_path = lf_fs_find_child_ci(arena2, "CLIMATE.PAK");
			g_autoptr(LfPakFile) pak = lf_pak_file_new_from_file(pak_path, &error);

			g_assert_no_error(error);
			lf_maps_file_set_climate_pak(docks_maps, pak);
		}
		lf_maps_file_set_world_data(docks_maps, lf_world_data_get_for_vfs(vfs));
		lf_terrain_dilate_coastal_climate(docks_maps, 2);
		(void)lf_wod_biomes_apply_climate(biomes, docks_maps);
		docks_sampler = lf_terrain_sampler_new(woods, docks_maps, blocks);
		lf_terrain_sampler_set_wod_terrain(docks_sampler, terrain);
		lf_terrain_sampler_set_wod_biomes(docks_sampler, biomes);
		lf_terrain_sampler_set_wod_locations(docks_sampler, index);
		ocean = LF_TERRAIN_OCEAN_ELEVATION * LF_TERRAIN_DEFAULT_SCALE;
		scale = LF_TERRAIN_MAX_HEIGHT * LF_TERRAIN_DEFAULT_SCALE;
		all = lf_wod_locations_get_all_placements(index, &n_all);
		cache = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, sample_unref_null);
		docks = harbours = ponds = moved = dry_docks = town_docks = buried = crossing = edges = 0;
		covered_total = 0;
		pier_in_town = 0;
		memset(&dock_water, 0, sizeof(dock_water));
		seam = 0.0f;
		first = 0;
		start = g_get_monotonic_time();
		for (i = 0; i < n_all; i++) {
			const LfWodPlacement *p;
			LfTerrainSample *sample;
			LfWodPlacement at;
			gboolean crosses;
			guint dry;
			guint town;
			gfloat centre;
			gfloat deck;
			gint x;
			gint y;

			p = &all[i];
			if (i == 0 || all[i - 1].map_x != p->map_x || all[i - 1].map_y != p->map_y)
				first = i;
			if (p->kind != LF_WOD_PLACEMENT_PORT)
				continue;
			if (g_hash_table_size(cache) > 48)
				g_hash_table_remove_all(cache);
			sample = cached_sample(cache, docks_sampler, p->map_x, p->map_y);
			/* pack-finish: the water drawn over the dock's pixel */
			water_check(sample, &dock_water);
			/* where the terrain put the dock (moved to the coast or not) */
			at = *p;
			if (lf_terrain_sample_get_dock_move(sample, i - first, &at.terrain_x, &at.terrain_y))
				moved++;
			deck = lf_wod_locations_get_ground(index, &at, sample);
			if (deck <= ocean + 0.01f) {
				harbours++;
			} else {
				ponds++;
				/* a few ponds named, for a look in the game window */
				if (ponds <= 4)
					g_test_message("pond dock: %s at (%d, %d) tile (%d, %d), deck %.1f m", p->name, p->map_x,
					               p->map_y, at.terrain_x, at.terrain_y, deck);
			}
			docks++;
			centre = lf_terrain_sample_get_height(sample, CLAMP(at.terrain_x, 0, LF_TERRAIN_HEIGHTMAP_DIM - 1),
			                                      CLAMP(at.terrain_y, 0, LF_TERRAIN_HEIGHTMAP_DIM - 1)) * scale;
			if (centre > deck + 0.5f) {
				buried++;
				g_test_message("buried: %s at (%d, %d) tile (%d, %d): ground %.1f m over its deck", p->name,
				               p->map_x, p->map_y, at.terrain_x, at.terrain_y, centre - deck);
			}

			/* every sample it covers, in whichever pixel holds it: water
			 * over the ground (the sea's under its level, a pond's river
			 * water over the ground), or the town's own ground */
			dry = town = 0;
			crosses = FALSE;
			for (y = at.terrain_y - 96; y <= at.terrain_y + 96; y++) {
				for (x = at.terrain_x - 96; x <= at.terrain_x + 96; x++) {
					LfTerrainSample *s;
					LfTerrainRect rect;
					const gfloat *river;
					gint ox;
					gint oy;
					gint lx;
					gint ly;
					gfloat h;
					gboolean wet;

					if (!lf_wod_locations_dock_covers(index, &at, x, y))
						continue;
					covered_total++;
					/* the pixel holding (x, y): east +x, north -map_y */
					ox = x < 0 ? -1 : x > LF_TERRAIN_TILEMAP_DIM ? 1 : 0;
					oy = y < 0 ? -1 : y > LF_TERRAIN_TILEMAP_DIM ? 1 : 0;
					if (ox != 0 || oy != 0)
						crosses = TRUE;
					s = (ox == 0 && oy == 0) ? sample :
					    cached_sample(cache, docks_sampler, p->map_x + ox, p->map_y - oy);
					lx = x - ox * LF_TERRAIN_TILEMAP_DIM;
					ly = y - oy * LF_TERRAIN_TILEMAP_DIM;
					if (lf_terrain_sample_get_location_rect(s, &rect) && (gfloat)lx >= rect.x_min &&
					    (gfloat)lx <= rect.x_max && (gfloat)ly >= rect.y_min && (gfloat)ly <= rect.y_max) {
						gfloat ahead;

						/* the landing meets the town; past the dock's anchor
						 * the way it faces (the pier, the boats) never */
						ahead = (gfloat)(x - at.terrain_x) * sinf(at.rotation * (gfloat)G_PI / 180.0f) +
						        (gfloat)(y - at.terrain_y) * cosf(at.rotation * (gfloat)G_PI / 180.0f);
						if (ahead > 0.5f)
							pier_in_town++;
						town++;
						continue;
					}
					h = lf_terrain_sample_get_height(s, lx, ly) * scale;
					river = lf_terrain_sample_get_river_water(s);
					wet = h < ocean - 0.01f ||
					      (river != NULL && isfinite(river[ly * LF_TERRAIN_HEIGHTMAP_DIM + lx]) &&
					       river[ly * LF_TERRAIN_HEIGHTMAP_DIM + lx] * scale > h + 0.01f);
					if (!wet)
						dry++;
				}
			}
			if (crosses)
				crossing++;
			if (town > 0)
				town_docks++;
			if (dry > 0) {
				dry_docks++;
				g_test_message("dry: %s (%s) at (%d, %d) tile (%d, %d): %u covered sample(s) without water",
				               p->name, p->prefab, p->map_x, p->map_y, at.terrain_x, at.terrain_y, dry);
			}
			/* a basin over an edge: both sides of every edge it touches agree */
			if (crosses) {
				gint d;

				for (d = 0; d < 4; d++) {
					static const gint DX[4] = { 1, -1, 0, 0 };
					static const gint DY[4] = { 0, 0, 1, -1 };
					LfTerrainSample *other;
					const gfloat *ra;
					const gfloat *rb;
					gint k;

					other = cached_sample(cache, docks_sampler, p->map_x + DX[d], p->map_y - DY[d]);
					ra = lf_terrain_sample_get_river_water(sample);
					rb = lf_terrain_sample_get_river_water(other);
					for (k = 0; k < LF_TERRAIN_HEIGHTMAP_DIM; k++) {
						gint ax;
						gint ay;
						gint bx;
						gint by;
						gfloat va;
						gfloat vb;

						ax = DX[d] > 0 ? LF_TERRAIN_TILEMAP_DIM : DX[d] < 0 ? 0 : k;
						ay = DY[d] > 0 ? LF_TERRAIN_TILEMAP_DIM : DY[d] < 0 ? 0 : k;
						bx = DX[d] > 0 ? 0 : DX[d] < 0 ? LF_TERRAIN_TILEMAP_DIM : k;
						by = DY[d] > 0 ? 0 : DY[d] < 0 ? LF_TERRAIN_TILEMAP_DIM : k;
						seam = MAX(seam, fabsf(lf_terrain_sample_get_height(sample, ax, ay) -
						                       lf_terrain_sample_get_height(other, bx, by)) * scale);
						va = ra != NULL ? ra[ay * LF_TERRAIN_HEIGHTMAP_DIM + ax] : NAN;
						vb = rb != NULL ? rb[by * LF_TERRAIN_HEIGHTMAP_DIM + bx] : NAN;
						if (isnan(va) != isnan(vb) || (!isnan(va) && fabsf(va - vb) * scale > 0.01f))
							seam = MAX(seam, 1000.0f);
					}
					edges++;
				}
			}
		}
		g_test_message("docks: %u (%u harbours, %u ponds; %u moved out of their town or to the coast) in %.1f s; "
		               "%u covered sample(s); %u dock(s) with every covered sample off the town over water, %u "
		               "with some dry; %u with their landing on the town's ground (%u covered town sample(s) past "
		               "the anchor); %u crossing a pixel edge (%u edges compared, largest step %.3f m); %u with "
		               "ground over the deck",
		               docks, harbours, ponds, moved, (gdouble)(g_get_monotonic_time() - start) / 1e6,
		               covered_total, docks - dry_docks, dry_docks, town_docks, pier_in_town, crossing, edges,
		               seam, buried);
		g_test_message("water over the docks' %u pixel(s): %u raised cell(s), %u with ground over their "
		               "water (worst %.3f m); %u pond cell(s), %u of them shore", dock_water.samples,
		               dock_water.raised, dock_water.bad, dock_water.worst, dock_water.river, dock_water.shore);
		g_assert_cmpuint(dock_water.bad, ==, 0);
		/* pack-behaviours: every wet cell of the docks' pixels is a water volume */
		g_test_message("dock water volumes: %u region(s), %u wet cell(s) covered, %u not, %u over a cliff's face, "
		               "%u 2 m deep or more (deepest %.1f m)", dock_water.regions, dock_water.covered,
		               dock_water.missing, dock_water.cliffs, dock_water.divable, dock_water.deepest);
		g_assert_cmpuint(dock_water.missing, ==, 0);
		g_assert_cmpuint(dock_water.covered, >, 0);
		g_assert_cmpuint(docks, >, 0);
		g_assert_cmpuint(buried, ==, 0);
		g_assert_cmpuint(dry_docks, ==, 0);
		g_assert_cmpuint(pier_in_town, ==, 0);
		g_assert_cmpfloat(seam, <, 0.01f);

		/* --- the wod-bridges unit: the same network the sampler routes
		 * (a pure function of the river masks and the measured bridges),
		 * every bridge's kept span over levelled ground with water under
		 * it where a river was found or implied --- */
		{
			static const gchar *const KINDS[] = { "crossing", "along", "implied", "dry" };
			g_autoptr(LfWodRivers) rivers = NULL;
			guint kinds[LF_WOD_BRIDGE_KIND_COUNT];
			guint watered;
			guint dry_bridges;
			guint buried_bridges;
			guint trimmed;
			guint bridge_edges;
			gfloat bridge_seam;
			gfloat foot_min;
			gfloat foot_max;
			WaterCheck bridge_water;
			guint k;

			start = g_get_monotonic_time();
			rivers = lf_wod_rivers_new(lf_wod_biomes_get_river_masks(biomes), index);
			g_test_message("river network: %u line(s), %u segment(s), %u bridge(s) in %.1f ms",
			               lf_wod_rivers_get_line_count(rivers), lf_wod_rivers_get_segment_count(rivers),
			               lf_wod_rivers_get_bridge_count(rivers),
			               (gdouble)(g_get_monotonic_time() - start) / 1000.0);
			g_assert_cmpuint(lf_wod_rivers_get_bridge_count(rivers), >=, 60);
			memset(kinds, 0, sizeof(kinds));
			watered = dry_bridges = buried_bridges = trimmed = bridge_edges = 0;
			bridge_seam = 0.0f;
			foot_min = G_MAXFLOAT;
			foot_max = -G_MAXFLOAT;
			memset(&bridge_water, 0, sizeof(bridge_water));
			start = g_get_monotonic_time();
			for (k = 0; k < lf_wod_rivers_get_bridge_count(rivers); k++) {
				const LfWodBridge *b;
				const LfWodPlacement *p;
				LfTerrainSample *own;
				guint32 skip;
				guint32 kept;
				gfloat level;
				gfloat foot;
				gdouble a;
				guint wet;
				guint buried;
				guint q;
				gint dx;
				gint dy;

				b = lf_wod_rivers_get_bridge(rivers, k);
				p = &all[b->placement];
				kinds[b->kind]++;
				if (g_hash_table_size(cache) > 48)
					g_hash_table_remove_all(cache);
				own = cached_sample(cache, docks_sampler, b->map_x, b->map_y);
				/* pack-finish: the river drawn under the bridge, one surface */
				water_check(own, &bridge_water);
				g_assert_true(lf_terrain_sample_get_bridge(own, p->terrain_x, p->terrain_y, &level, &skip));
				foot = lf_wod_locations_get_ground(index, p, own);
				g_assert_cmpfloat_with_epsilon(foot, level * scale, 1e-3f);
				kept = 0;
				for (q = 0; q < b->n_parts; q++)
					if (b->part_index[q] >= 32 || (skip & (1u << b->part_index[q])) == 0)
						kept |= 1u << q;
				if (kept != lf_wod_rivers_all_parts(b))
					trimmed++;

				/* every sample under the kept span and its deck */
				wet = buried = 0;
				for (a = ceil(b->a0); a <= b->a1; a += 1.0) {
					gdouble c;

					for (c = b->c0; c <= b->c1; c += 1.0) {
						LfTerrainSample *s;
						gdouble x;
						gdouble y;
						gint px;
						gint py;
						gint lx;
						gint ly;
						gint tx;
						gint ty;
						guint rec;
						gfloat h;

						x = b->cx + a * b->ux + c * b->uy;
						y = b->cy + a * b->uy - c * b->ux;
						if (lf_wod_rivers_corridor_distance(b, kept, x, y) > 0.0)
							continue;
						px = (gint)floor(x / 128.0);
						py = LF_MAP_PIXEL_HEIGHT - (gint)floor(y / 128.0);
						lx = (gint)lround(x - (gdouble)px * 128.0);
						ly = (gint)lround(y - (gdouble)(LF_MAP_PIXEL_HEIGHT - py) * 128.0);
						/* the sample nearest, when it is under the span itself */
						if (lf_wod_rivers_corridor_distance(b, kept, (gdouble)px * 128.0 + (gdouble)lx,
						                                    (gdouble)(LF_MAP_PIXEL_HEIGHT - py) * 128.0 +
						                                    (gdouble)ly) > 0.0)
							continue;
						s = cached_try(cache, docks_sampler, px, py);
						if (s == NULL)
							continue;
						h = lf_terrain_sample_get_height(s, CLAMP(lx, 0, LF_TERRAIN_HEIGHTMAP_DIM - 1),
						                                 CLAMP(ly, 0, LF_TERRAIN_HEIGHTMAP_DIM - 1)) * scale;
						foot_min = MIN(foot_min, foot - h);
						if (h > foot + 0.5f)
							buried++;
						else
							foot_max = MAX(foot_max, foot - h);
						/* the water the terrain draws: a tile with a water corner */
						tx = CLAMP((gint)floor(x - (gdouble)px * 128.0), 0, LF_TERRAIN_TILEMAP_DIM - 1);
						ty = CLAMP((gint)floor(y - (gdouble)(LF_MAP_PIXEL_HEIGHT - py) * 128.0), 0,
						           LF_TERRAIN_TILEMAP_DIM - 1);
						rec = lf_terrain_sample_get_tile(s, tx, ty) & LF_TERRAIN_TILE_RECORD_MASK;
						if (rec == 0 || rec == 5 || rec == 6 || rec == 7 || rec == 48)
							wet++;
					}
				}
				if (buried > 0) {
					buried_bridges++;
					g_test_message("buried: bridge at (%d, %d) tile (%d, %d): %u sample(s) over its foot",
					               b->map_x, b->map_y, p->terrain_x, p->terrain_y, buried);
				}
				if (wet > 0)
					watered++;
				if (b->kind != LF_WOD_BRIDGE_DRY && wet == 0) {
					dry_bridges++;
					g_test_message("dry: %s bridge at (%d, %d) tile (%d, %d)", KINDS[b->kind], b->map_x, b->map_y,
					               p->terrain_x, p->terrain_y);
				}
				g_test_message("bridge (%d, %d) tile (%d, %d) turned %.0f: %s%s, river moved %.0f samples, "
				               "%u wet sample(s) under the deck, foot %.1f m, parts kept %x of %x", b->map_x,
				               b->map_y, p->terrain_x, p->terrain_y, p->rotation, KINDS[b->kind],
				               b->rerouted ? " (routed)" : "", b->moved, wet, foot, kept,
				               lf_wod_rivers_all_parts(b));

				/* the edges between the pixel and those around: the same */
				for (dy = -1; dy <= 1; dy++) {
					for (dx = -1; dx <= 1; dx++) {
						LfTerrainSample *s;
						LfTerrainSample *e;
						LfTerrainSample *n;
						gint i2;

						s = cached_try(cache, docks_sampler, b->map_x + dx, b->map_y + dy);
						e = cached_try(cache, docks_sampler, b->map_x + dx + 1, b->map_y + dy);
						n = cached_try(cache, docks_sampler, b->map_x + dx, b->map_y + dy - 1);
						if (s == NULL || e == NULL || n == NULL)
							continue;
						for (i2 = 0; i2 < LF_TERRAIN_HEIGHTMAP_DIM; i2++) {
							bridge_seam = MAX(bridge_seam,
							                  fabsf(lf_terrain_sample_get_height(s, LF_TERRAIN_HEIGHTMAP_DIM - 1, i2) -
							                        lf_terrain_sample_get_height(e, 0, i2)) * scale);
							bridge_seam = MAX(bridge_seam,
							                  fabsf(lf_terrain_sample_get_height(s, i2, LF_TERRAIN_HEIGHTMAP_DIM - 1) -
							                        lf_terrain_sample_get_height(n, i2, 0)) * scale);
						}
						bridge_edges += 2;
					}
				}
			}
			g_test_message("bridges: %u (%u crossing, %u along, %u implied, %u dry) in %.1f s; %u with water "
			               "under the deck, %u expected wet without; %u with ground over the foot; %u with parts "
			               "left out before a town; the deck's foot %.1f .. %.1f m over the ground under it; "
			               "%u pixel edges compared, largest step %.4f m",
			               lf_wod_rivers_get_bridge_count(rivers), kinds[LF_WOD_BRIDGE_CROSSING],
			               kinds[LF_WOD_BRIDGE_ALONG], kinds[LF_WOD_BRIDGE_IMPLIED], kinds[LF_WOD_BRIDGE_DRY],
			               (gdouble)(g_get_monotonic_time() - start) / 1e6, watered, dry_bridges,
			               buried_bridges, trimmed, foot_min, foot_max, bridge_edges, bridge_seam);
			g_test_message("water over the bridges' %u pixel(s): %u raised (river) cell(s), %u with ground "
			               "over their water (worst %.3f m); %u pond cell(s), %u of them shore",
			               bridge_water.samples, bridge_water.raised, bridge_water.bad, bridge_water.worst,
			               bridge_water.river, bridge_water.shore);
			g_assert_cmpuint(bridge_water.raised, >, 0);
			g_assert_cmpuint(bridge_water.bad, ==, 0);
			/* pack-behaviours: every wet cell of the bridges' pixels is a water volume */
			g_test_message("bridge water volumes: %u region(s), %u wet cell(s) covered, %u not, %u over a cliff's "
			               "face, %u 2 m deep or more (deepest %.1f m)", bridge_water.regions, bridge_water.covered,
			               bridge_water.missing, bridge_water.cliffs, bridge_water.divable, bridge_water.deepest);
			g_assert_cmpuint(bridge_water.missing, ==, 0);
			g_assert_cmpuint(bridge_water.covered, >, 0);
			g_assert_cmpuint(dry_bridges, ==, 0);
			g_assert_cmpuint(buried_bridges, ==, 0);
			g_assert_cmpuint(watered, ==, lf_wod_rivers_get_bridge_count(rivers) - kinds[LF_WOD_BRIDGE_DRY]);
			g_assert_cmpfloat(bridge_seam, <, 0.01f);
		}
	}

	/* --- our roads run flatter than the ground beside them --- */
	roads = lf_road_network_new_from_data(maps, woods, &error);
	g_assert_no_error(error);
	lf_terrain_sampler_set_roads(sampler, roads);
	{
		gdouble on_road;
		gdouble beside;
		guint n_on;
		guint n_beside;
		guint pixels;

		on_road = 0.0;
		beside = 0.0;
		n_on = 0;
		n_beside = 0;
		pixels = 0;
		for (y = 40; y < 200 && pixels < 40; y += 3) {
			for (x = 600; x < 950 && pixels < 40; x += 7) {
				g_autoptr(LfTerrainSample) s = NULL;
				gint tx;
				gint ty;

				if (lf_road_network_get_kind(roads, x, y) != LF_ROAD_KIND_ROAD)
					continue;
				s = take_sample(sampler, x, y);
				pixels++;
				for (ty = 2; ty < LF_TERRAIN_TILEMAP_DIM - 2; ty++) {
					for (tx = 2; tx < LF_TERRAIN_TILEMAP_DIM - 2; tx++) {
						gfloat slope;

						slope = sample_slope(s, tx, ty);
						if ((lf_terrain_sample_get_tile(s, tx, ty) & LF_TERRAIN_TILE_RECORD_MASK) == 46) {
							on_road += slope;
							n_on++;
						} else {
							beside += slope;
							n_beside++;
						}
					}
				}
			}
		}
		g_test_message("roads: %u road pixels in the north-east highlands; mean slope %.3f on the road, "
		               "%.3f beside it", pixels, on_road / MAX(n_on, 1u), beside / MAX(n_beside, 1u));
		g_assert_cmpuint(pixels, >, 0);
		/* the base follows the deriv map, so a road only holds the
		 * added noise back.  Flatter than the ground beside it; the
		 * 30 % cut belonged to the old noise-only relief */
		g_assert_cmpfloat(on_road / MAX(n_on, 1u), <, 0.85f * beside / MAX(n_beside, 1u));
	}

	g_clear_object(&sampler);
	g_clear_object(&classic);
	lf_dfmod_library_unmount(library, vfs);
}

/* the first World of Daggerfall ground placement with a fixed enemy marker,
 * in a pixel without a classic location */
static gboolean
find_camp(
	LfWodLocations *index,
	LfMapsFile     *maps,
	gint           *out_x,
	gint           *out_y
){
	const LfWodPlacement *all;
	guint n;
	guint i;

	all = lf_wod_locations_get_all_placements(index, &n);
	for (i = 0; i < n; i++) {
		const LfWodObject *o;
		guint n_objects;
		guint k;
		guint enemies;

		if (all[i].kind != LF_WOD_PLACEMENT_GROUND || all[i].map_x < 150 || all[i].map_y < 150)
			continue;
		o = lf_wod_locations_get_prefab(index, all[i].prefab, NULL, NULL, &n_objects);
		enemies = 0;
		for (k = 0; o != NULL && k < n_objects; k++)
			if (o[k].kind == LF_WOD_OBJECT_EDITOR && o[k].record_a == 199 && o[k].record_b == 16)
				enemies++;
		if (enemies < 2)
			continue;
		if (lf_maps_file_find_location_at_map_pixel(maps, all[i].map_x, all[i].map_y, NULL, NULL, NULL))
			continue;
		*out_x = all[i].map_x;
		*out_y = all[i].map_y;
		return TRUE;
	}
	return FALSE;
}

static void
test_packs_wod_spawns(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfWorld *world;
	LfWodLocations *index;
	guint here;
	guint away;
	guint back;
	guint piles;
	gint x;
	gint y;

	if (!pack_installed("world-of-daggerfall"))
		return;

	saves = g_dir_make_tmp("lf-arena2-wod-spawns-XXXXXX", &error);
	g_assert_no_error(error);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, "saves-dir", saves,
	             "saves-autosave", FALSE, "saves-autosave-on-transition", FALSE,
	             "assets-dir", assets_dir, "world-view-distance", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	world = lf_session_get_world(session);

	index = lf_wod_locations_get_for_vfs(vfs);
	g_assert_nonnull(index);
	x = -1;
	y = -1;
	g_assert_true(find_camp(index, lf_world_get_maps(world), &x, &y));

	g_assert_true(lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	here = count_enemies(lf_session_get_entities(session));
	piles = lf_loot_system_get_count(lf_session_get_loot(session));
	g_assert_true(lf_world_teleport_map_pixel(world, x + 20, y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	away = count_enemies(lf_session_get_entities(session));
	g_assert_true(lf_world_teleport_map_pixel(world, x, y, LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	back = count_enemies(lf_session_get_entities(session));
	g_test_message("World of Daggerfall camp at (%d, %d): %u enemies and %u containers around it; "
	               "%u enemies twenty pixels east; %u again on return", x, y, here, piles, away, back);
	g_assert_cmpuint(here, >=, 2);
	g_assert_cmpuint(back, ==, here);

	/* pack gaps: one killed, the game saved; away, loaded: the camp comes
	 * back with the killed one still dead */
	{
		LfEntityManager *manager;
		LfSaveGame *save;
		guint dead;
		guint i;

		manager = lf_session_get_entities(session);
		for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
			LfEntity *entity = lf_entity_manager_get_entity(manager, i);

			if (LF_IS_ENEMY(entity) && lf_entity_get_health(entity) > 0) {
				lf_entity_damage(entity, 100000, LF_DAMAGE_SOURCE_FALL, NULL);
				break;
			}
		}
		save = lf_session_get_save_game(session);
		g_assert_true(lf_save_game_save(save, "wod-camp", LF_SAVE_KIND_MANUAL, "Camp", &error));
		g_assert_no_error(error);
		g_assert_true(lf_world_teleport_map_pixel(world, x + 20, y, LF_ARRIVAL_ORIGIN, &error));
		g_assert_no_error(error);
		g_assert_true(lf_save_game_load(save, "wod-camp", &error));
		g_assert_no_error(error);
		manager = lf_session_get_entities(session);
		dead = 0;
		for (i = 0; i < lf_entity_manager_get_count(manager); i++) {
			LfEntity *entity = lf_entity_manager_get_entity(manager, i);

			if (LF_IS_ENEMY(entity) && lf_entity_get_health(entity) <= 0)
				dead++;
		}
		g_test_message("World of Daggerfall camp saved and loaded: %u enemies, %u of them dead",
		               count_enemies(manager), dead);
		g_assert_cmpuint(count_enemies(manager), ==, here);
		g_assert_cmpuint(dead, ==, 1);
	}

	/* pack gaps: a farm's building entered from its door, and left */
	{
		const LfWodPlacement *all;
		guint n_all;
		guint i;
		gboolean entered;

		entered = FALSE;
		all = lf_wod_locations_get_all_placements(index, &n_all);
		for (i = 0; i < n_all && !entered; i++) {
			LfScene *scene;
			guint k;

			if (!g_str_has_prefix(all[i].prefab, "WOD_Farm") || all[i].map_x < 150 || all[i].map_y < 150 ||
			    lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(world), all[i].map_x,
			                                           all[i].map_y, NULL, NULL, NULL))
				continue;
			g_assert_true(lf_world_teleport_map_pixel(world, all[i].map_x, all[i].map_y, LF_ARRIVAL_ORIGIN,
			                                          &error));
			g_assert_no_error(error);
			scene = lf_overworld_get_pixel_scene(lf_world_get_overworld(world), all[i].map_x, all[i].map_y);
			for (k = 0; scene != NULL && k < lf_scene_get_object_count(scene) && !entered; k++) {
				LfSceneObject *door = lf_scene_get_object(scene, k);
				LfActivationResult result;

				if (lf_scene_object_get_interior(door) == NULL)
					continue;
				g_assert_true(lf_activation_activate_object(lf_session_get_activation(session), door,
				                                            &result, &error));
				g_assert_no_error(error);
				g_assert_cmpint(result.outcome, ==, LF_ACTIVATION_OUTCOME_ENTERED_BUILDING);
				g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
				g_test_message("World of Daggerfall farm at (%d, %d): entered %s (%s)", all[i].map_x,
				               all[i].map_y, lf_world_get_custom_interior(world),
				               lf_location_get_name(lf_world_get_location(world)));
				g_assert_true(lf_world_exit_interior(world, &error));
				g_assert_no_error(error);
				g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
				entered = TRUE;
			}
		}
		g_assert_true(entered);
	}

	g_clear_object(&session);
	lf_dfmod_library_unmount(library, vfs);
	remove_tree(saves);
}

/* ------------------------------------------------------------------ */
/* the pack-gaps unit                                                 */
/* ------------------------------------------------------------------ */

/* the components no prefab of the installed packs may leave out unless
 * they change nothing seen or touched: Daggerfall Unity's runtime
 * scripts on the enemy expansion's corpse prefab (librefall's own
 * corpses carry the entity and its effects) */
static const gchar *const LEFT_OUT_OK[] = { "DaggerfallEntityBehaviour", "EntityEffectManager", NULL };

static gboolean
left_out_ok(const gchar *type)
{
	guint i;

	for (i = 0; LEFT_OUT_OK[i] != NULL; i++)
		if (g_strcmp0(type, LEFT_OUT_OK[i]) == 0)
			return TRUE;
	return FALSE;
}

/* adds @n to @table's count of @key */
static void
tally(
	GHashTable  *table,
	const gchar *key,
	guint        n
){
	gpointer old;

	old = g_hash_table_lookup(table, key);
	g_hash_table_replace(table, g_strdup(key), GUINT_TO_POINTER(GPOINTER_TO_UINT(old) + n));
}

static void
test_packs_prefab_components(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(GHashTable) handled = NULL;
	g_autoptr(GHashTable) left = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	g_autoptr(GHashTable) imported = NULL;
	GPtrArray *mods;
	guint bad;
	guint billboards;
	guint spinning;
	guint unresolved_textures;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	mods = lf_dfmod_library_get_mods(library);
	handled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	left = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	imported = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	billboards = 0;
	spinning = 0;
	unresolved_textures = 0;

	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;
		GPtrArray *assets_list;
		guint k;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		assets_list = lf_dfmod_get_assets(mod);
		for (k = 0; k < assets_list->len; k++) {
			g_autoptr(LfDfmodPrefab) prefab = NULL;
			g_autoptr(GError) error = NULL;
			LfDfmodAsset *a;
			gboolean billboard;
			guint c;

			a = (LfDfmodAsset *)g_ptr_array_index(assets_list, k);
			if (lf_dfmod_asset_get_kind(a) != LF_DFMOD_ASSET_PREFAB)
				continue;
			billboard = FALSE;
			(void)lf_dfmod_prefab_name_model(lf_dfmod_asset_get_name(a), NULL, &billboard);
			if (billboard)
				billboards++;
			prefab = lf_dfmod_load_prefab(mod, a, mods, &error);
			g_assert_no_error(error);
			tally(handled, "MeshRenderer", prefab->parts->len);
			tally(handled, "ParticleSystem", prefab->particles->len);
			tally(handled, "CustomDoor", prefab->doors->len);
			/* pack-finish: the components the mod builder moved into
			 * <prefab>.imported, the spinning GameObjects among them, and
			 * every material whose texture did not resolve (drawn white) */
			for (c = 0; c < prefab->imported->len; c++) {
				g_auto(GStrv) words = NULL;

				words = g_strsplit((const gchar *)g_ptr_array_index(prefab->imported, c), " on ", 2);
				tally(imported, words[0], 1);
			}
			spinning += prefab->n_spinning;
			for (c = 0; c < prefab->parts->len; c++) {
				const LfDfmodPrefabPart *part;
				gchar clip_note[32];
				guint s;

				part = (const LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, c);
				clip_note[0] = '\0';
				if (part->spin != NULL && part->spin->sound_clip >= 0)
					g_snprintf(clip_note, sizeof(clip_note), ", clip %d", part->spin->sound_clip);
				if (part->spin != NULL)
					g_test_message("spins: %s on %s (%s), about %s %c, %g turns a minute%s%s",
					               part->spin->behaviour, part->node, lf_dfmod_get_name(mod),
					               part->spin->world ? "world" : "local",
					               "XYZ"[part->spin->axis], part->spin->rpm,
					               part->spin->clock == LF_DFMOD_SPIN_CLOCK_WORKDAY ? " by day" : "",
					               clip_note);
				for (s = 0; s < part->materials->len; s++) {
					const LfDfmodMaterial *m;

					m = (const LfDfmodMaterial *)g_ptr_array_index(part->materials, s);
					if (m == NULL || m->missing == NULL)
						continue;
					unresolved_textures++;
					g_test_message("texture fallback: %s slot %u of %s (%s): %s", m->name, s, part->node,
					               lf_dfmod_get_name(mod), m->missing);
				}
			}
			for (c = 0; c < prefab->colliders->len; c++) {
				static const gchar *const kinds[] = { "MeshCollider", "BoxCollider", "SphereCollider",
				                                      "CapsuleCollider" };
				const LfDfmodPrefabCollider *collider;

				collider = (const LfDfmodPrefabCollider *)g_ptr_array_index(prefab->colliders, c);
				tally(handled, kinds[collider->kind], 1);
			}
			for (c = 0; c < prefab->skipped->len; c++) {
				g_auto(GStrv) words = NULL;
				const gchar *what;

				what = (const gchar *)g_ptr_array_index(prefab->skipped, c);
				words = g_strsplit(what, " on ", 2);
				tally(left, words[0], 1);
				if (!left_out_ok(words[0]))
					g_test_message("left out: %s in %s (%s)", what, lf_dfmod_asset_get_name(a),
					               lf_dfmod_get_name(mod));
			}
		}
	}

	g_hash_table_iter_init(&iter, handled);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_test_message("components handled: %s %u", (const gchar *)key, GPOINTER_TO_UINT(value));
	bad = 0;
	g_hash_table_iter_init(&iter, left);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_test_message("components left out: %s %u%s", (const gchar *)key, GPOINTER_TO_UINT(value),
		               left_out_ok((const gchar *)key) ? " (runtime script, nothing seen or touched)" : "");
		if (!left_out_ok((const gchar *)key))
			bad += GPOINTER_TO_UINT(value);
	}
	g_test_message("billboard prefabs (not drawn; no installed one has a mesh): %u", billboards);
	g_assert_cmpuint(bad, ==, 0);
	g_hash_table_iter_init(&iter, imported);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_test_message("imported components: %s %u%s", (const gchar *)key, GPOINTER_TO_UINT(value),
		               lf_dfmod_spin_behaviour((const gchar *)key) != NULL ? " (spins)" : "");
	g_test_message("spinning GameObjects: %u; materials drawn white for a texture that does not resolve: %u",
	               spinning, unresolved_textures);
	g_assert_cmpuint(unresolved_textures, ==, 0);
	/* Windmills of Daggerfall: 41600 and 41620's Blade, 41601's Plank_Gear
	 * and Roller, 41600_Desert's sails, 41623 and Mill turn */
	if (pack_present("windmills"))
		g_assert_cmpuint(spinning, ==, 7);

	/* the smoke prefabs as models: the RMB Resource Pack's chimney smoke
	 * by its id, World of Daggerfall's by its name */
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	if (pack_present("rmb-resource-pack")) {
		g_autoptr(GError) error = NULL;
		LfMesh *m;

		m = lf_assets_get_mesh(assets, 52991, &error);
		g_assert_no_error(error);
		g_assert_nonnull(m);
		g_assert_nonnull(lf_mesh_get_particles(m));
		g_assert_cmpuint(lf_mesh_get_particles(m)->len, ==, 1);
		g_assert_nonnull(((LfParticleFxDef *)g_ptr_array_index(lf_mesh_get_particles(m), 0))->image);
	}
	if (pack_present("windmills")) {
		g_autoptr(GError) error = NULL;
		const LfMeshSpinner *sails;
		LfMesh *m;

		/* the farm windmill: its sails turn about a level hub, the tower
		 * collides alone */
		m = lf_assets_get_mesh(assets, 41600, &error);
		g_assert_no_error(error);
		g_assert_nonnull(lf_mesh_get_spinners(m));
		g_assert_cmpuint(lf_mesh_get_spinners(m)->len, ==, 1);
		sails = (const LfMeshSpinner *)g_ptr_array_index(lf_mesh_get_spinners(m), 0);
		g_assert_true(sails->world_axis);
		g_assert_cmpfloat(fabsf(sails->axis[0]), <, 0.01f);
		g_assert_cmpfloat(fabsf(sails->axis[1]), <, 0.01f);
		g_assert_cmpfloat(fabsf(sails->axis[2]), >, 0.99f);
		g_assert_cmpfloat(fabsf(sails->rpm - (-13.0f / 6.0f)), <, 0.01f);
		g_assert_cmpint(sails->sound_clip, ==, 11);
		g_assert_cmpuint(lf_mesh_get_triangle_count(sails->mesh), >, 0);
		g_assert_cmpuint(lf_mesh_get_triangle_count(lf_mesh_get_collision_mesh(m)), ==, 332);
		g_test_message("windmill 41600: %u still triangle(s), sails %u triangle(s) about (%.2f %.2f %.2f) "
		               "through (%.2f %.2f %.2f) m", lf_mesh_get_triangle_count(m),
		               lf_mesh_get_triangle_count(sails->mesh), sails->axis[0], sails->axis[1], sails->axis[2],
		               sails->pivot[0], sails->pivot[1], sails->pivot[2]);
	}
	if (pack_present("world-of-daggerfall")) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMesh) m = NULL;

		m = lf_model_registry_get_named_prefab(lf_assets_get_model_registry(assets), "FX_Smoke", &error);
		g_assert_no_error(error);
		g_assert_nonnull(m);
		g_assert_nonnull(lf_mesh_get_particles(m));
	}
	lf_dfmod_library_unmount(library, vfs);
}

/* World of Daggerfall's farms and docks: every building record of every
 * block the placed prefabs name builds its interior; per placement, how
 * many buildings can be entered; one entered from its door in a game */
static void
count_blocks(
	LfWodLocations *index,
	const gchar    *prefab,
	GHashTable     *out,
	guint           depth
){
	const LfWodObject *o;
	guint n;
	guint k;

	o = lf_wod_locations_get_prefab(index, prefab, NULL, NULL, &n);
	for (k = 0; o != NULL && k < n && depth < 8; k++) {
		if (o[k].kind == LF_WOD_OBJECT_BLOCK)
			g_hash_table_add(out, g_strdup(o[k].name));
		else if (o[k].kind == LF_WOD_OBJECT_LOCATION)
			count_blocks(index, o[k].name, out, depth + 1);
	}
}

static void
test_packs_wod_buildings(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(GHashTable) enterable = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	LfWodLocations *index;
	LfWorldData *registry;
	const LfWodPlacement *all;
	GHashTableIter iter;
	gpointer key;
	guint n_all;
	guint placements;
	guint buildings;
	guint records;
	guint failed;
	guint i;

	if (!pack_installed("world-of-daggerfall"))
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	registry = lf_world_data_get_for_vfs(vfs);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	lf_blocks_file_set_world_data(blocks, registry);
	index = lf_wod_locations_get_for_vfs(vfs);
	g_assert_nonnull(index);

	/* every block the placed prefabs name, its enterable records */
	enterable = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	all = lf_wod_locations_get_all_placements(index, &n_all);
	{
		g_autoptr(GHashTable) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

		for (i = 0; i < n_all; i++)
			count_blocks(index, all[i].prefab, names, 0);
		records = 0;
		failed = 0;
		g_hash_table_iter_init(&iter, names);
		while (g_hash_table_iter_next(&iter, &key, NULL)) {
			g_autoptr(LfRmbBlock) block = NULL;
			const gchar *name;
			gboolean door_records[64];
			guint b;
			guint n_subs;
			guint r;
			guint ok;

			name = (const gchar *)key;
			if (!lf_blocks_file_find_block(blocks, name, &b)) {
				name = lf_blocks_file_check_name(blocks, (const gchar *)key);
				g_assert_true(name != NULL && lf_blocks_file_find_block(blocks, name, &b));
			}
			block = lf_blocks_file_get_rmb(blocks, b, &error);
			g_assert_no_error(error);
			lf_rmb_block_get_subrecords(block, &n_subs);

			/* the records with a building door outside (a shed or a
			 * fence without one is no building to enter) */
			{
				g_autoptr(LfScene) outside = NULL;
				LfTransform origin;
				guint o;

				outside = lf_scene_new(assets, hooks);
				lf_transform_identity(&origin);
				g_assert_true(lf_location_builder_add_rmb_placed(outside, block, &origin, "WOD",
				                                                 LF_RMB_PLACE_DOORS, NULL, &error));
				g_assert_no_error(error);
				memset(door_records, 0, sizeof(door_records));
				for (o = 0; o < lf_scene_get_object_count(outside); o++) {
					const LfBuildingKey *bk;

					bk = lf_scene_object_get_building(lf_scene_get_object(outside, o));
					if (bk != NULL && bk->record < G_N_ELEMENTS(door_records))
						door_records[bk->record] = TRUE;
				}
			}
			ok = 0;
			for (r = 0; r < n_subs; r++) {
				g_autoptr(LfScene) scene = NULL;
				g_autoptr(GError) build_error = NULL;
				gfloat at[3];

				if (lf_interior_builder_get_building_type(block, r) < 0 ||
				    r >= G_N_ELEMENTS(door_records) || !door_records[r])
					continue;
				records++;
				scene = lf_scene_new(assets, hooks);
				if (!lf_interior_builder_build(scene, block, r, NULL, &build_error) ||
				    (!lf_scene_get_start(scene, at) && !lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, at))) {
					failed++;
					g_test_message("%s building %u: no interior to enter: %s", (const gchar *)key, r,
					               build_error != NULL ? build_error->message : "no enter marker");
					continue;
				}
				ok++;
			}
			g_test_message("block %s: %u building record(s) enterable", (const gchar *)key, ok);
			g_hash_table_replace(enterable, g_strdup((const gchar *)key), GUINT_TO_POINTER(ok));
		}
	}

	/* the placements of those prefabs: their buildings over the map */
	placements = 0;
	buildings = 0;
	for (i = 0; i < n_all; i++) {
		g_autoptr(GHashTable) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		guint here;

		count_blocks(index, all[i].prefab, names, 0);
		here = 0;
		g_hash_table_iter_init(&iter, names);
		while (g_hash_table_iter_next(&iter, &key, NULL))
			here += GPOINTER_TO_UINT(g_hash_table_lookup(enterable, key));
		if (g_hash_table_size(names) == 0)
			continue;
		placements++;
		buildings += here;
	}
	g_test_message("World of Daggerfall farms and docks: %u block(s), %u building record(s) with a "
	               "door (%u without an interior); %u placements with blocks hold %u enterable buildings",
	               g_hash_table_size(enterable), records, failed, placements, buildings);
	g_assert_cmpuint(failed, ==, 0);
	g_assert_cmpuint(buildings, >, 0);

	lf_blocks_file_set_world_data(blocks, NULL);
	lf_dfmod_library_unmount(library, vfs);
}

/* a prefab's footprint (as lf-wod-locations.c's) */
static void
wod_footprint(
	LfWodLocations       *index,
	const LfWodPlacement *p,
	gfloat               *x0,
	gfloat               *x1,
	gfloat               *y0,
	gfloat               *y1
){
	gint w;
	gint h;
	guint n;
	gfloat hw;
	gfloat hh;
	gfloat c;
	gfloat s;

	(void)lf_wod_locations_get_prefab(index, p->prefab, &w, &h, &n);
	hw = (gfloat)w * 0.5f * p->scale;
	hh = (gfloat)h * 0.5f * p->scale;
	c = fabsf(cosf(p->rotation * (gfloat)G_PI / 180.0f));
	s = fabsf(sinf(p->rotation * (gfloat)G_PI / 180.0f));
	*x0 = (gfloat)p->terrain_x - (c * hw + s * hh);
	*x1 = (gfloat)p->terrain_x + (c * hw + s * hh);
	*y0 = (gfloat)p->terrain_y - (s * hw + c * hh);
	*y1 = (gfloat)p->terrain_y + (s * hw + c * hh);
}

/* whether the box covers a ribbon tile */
static gboolean
covers_ribbon(
	const guint8 *ribbon,
	gfloat        x0,
	gfloat        x1,
	gfloat        y0,
	gfloat        y1
){
	gint x;
	gint y;

	for (y = MAX((gint)floorf(y0), 0); y <= MIN((gint)ceilf(y1), LF_TERRAIN_TILEMAP_DIM - 1); y++)
		for (x = MAX((gint)floorf(x0), 0); x <= MIN((gint)ceilf(x1), LF_TERRAIN_TILEMAP_DIM - 1); x++)
			if (ribbon[y * LF_TERRAIN_TILEMAP_DIM + x] != 0)
				return TRUE;
	return FALSE;
}

/* librefall's roads against World of Daggerfall's placements over the
 * whole map: how many covered a road, how many were moved or left out,
 * none covering one afterwards; and a streamed stretch with the roads */
static void
test_packs_wod_roads(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfRoadNetwork) roads = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *woods_path = NULL;
	g_autofree guint8 *ribbon = NULL;
	LfWodLocations *index;
	LfWorldData *registry;
	const LfWodPlacement *all;
	guint n_all;
	guint covering[2];
	guint moved[2];
	guint dropped[2];
	guint after;
	gint px;
	gint py;
	guint i;

	if (!pack_installed("world-of-daggerfall"))
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	registry = lf_world_data_get_for_vfs(vfs);
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	woods_path = lf_fs_find_child_ci(arena2, "WOODS.WLD");
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	lf_maps_file_set_world_data(maps, registry);
	roads = lf_road_network_new_from_data(maps, woods, &error);
	g_assert_no_error(error);
	index = lf_wod_locations_get_for_vfs(vfs);
	g_assert_nonnull(index);

	memset(covering, 0, sizeof(covering));
	memset(moved, 0, sizeof(moved));
	memset(dropped, 0, sizeof(dropped));
	after = 0;
	px = -1;
	py = -1;
	all = lf_wod_locations_get_all_placements(index, &n_all);
	for (i = 0; i < n_all; i++) {
		const LfWodPlacement *p;
		LfWodPlacement fitted;
		LfWodRoadFit fit;
		gfloat x0;
		gfloat x1;
		gfloat y0;
		gfloat y1;
		guint k;

		p = &all[i];
		if (p->kind != LF_WOD_PLACEMENT_GROUND && p->kind != LF_WOD_PLACEMENT_OVERLAPPING)
			continue;
		/* the list is sorted by pixel: one ribbon per pixel */
		if (p->map_x != px || p->map_y != py) {
			g_clear_pointer(&ribbon, g_free);
			ribbon = lf_wod_locations_road_ribbon(roads, p->map_x, p->map_y);
			px = p->map_x;
			py = p->map_y;
		}
		if (ribbon == NULL)
			continue;
		k = p->kind == LF_WOD_PLACEMENT_GROUND ? 0 : 1;
		wod_footprint(index, p, &x0, &x1, &y0, &y1);
		if (covers_ribbon(ribbon, x0, x1, y0, y1))
			covering[k]++;
		fit = lf_wod_locations_fit_roads(index, p, ribbon, NULL, &fitted);
		if (fit == LF_WOD_ROAD_MOVED)
			moved[k]++;
		else if (fit == LF_WOD_ROAD_DROPPED)
			dropped[k]++;
		if (fit == LF_WOD_ROAD_DROPPED)
			continue;
		wod_footprint(index, &fitted, &x0, &x1, &y0, &y1);
		if (covers_ribbon(ribbon, x0, x1, y0, y1))
			after++;
	}
	g_test_message("librefall's roads: ground placements covering a road %u (moved %u, left out %u); "
	               "rocks covering a road %u (moved %u, left out %u); covering one afterwards: %u",
	               covering[0], moved[0], dropped[0], covering[1], moved[1], dropped[1], after);
	g_assert_cmpuint(after, ==, 0);
	g_assert_cmpuint(moved[0] + dropped[0], >=, covering[0]);

	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}


/* ------------------------------------------------------------------ */
/* pack-behaviours                                                    */
/* ------------------------------------------------------------------ */

/* builds the town @name of @maps for @season into a new scene, the
 * prefab models' place set as LfWorld sets it (transfer full) */
static LfScene *
build_town(
	LfAssets        *assets,
	LfHookBus       *hooks,
	LfBlocksFile    *blocks,
	LfMapsFile      *maps,
	const gchar     *name,
	LfWorldSeason    season
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;
	LfScene *scene;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(maps, NULL, name, &r, &l, &error));
	location = lf_maps_file_get_location(maps, r, l, &error);
	g_assert_no_error(error);
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, season == LF_WORLD_SEASON_WINTER ?
	                              LF_CLIMATE_SEASON_WINTER : LF_CLIMATE_SEASON_SUMMER);
	lf_model_registry_set_climate(lf_assets_get_model_registry(assets), TRUE, options.climate, season);
	lf_model_registry_set_location(lf_assets_get_model_registry(assets), TRUE, climate.world_climate,
	                               (gint)lf_location_get_region_index(location), season == LF_WORLD_SEASON_WINTER);
	scene = lf_scene_new(assets, hooks);
	/* crop fields and winter smoke read the climate while the block is built */
	lf_scene_set_rmb_climate(scene, climate.world_climate);
	lf_scene_set_season(scene, season);
	g_assert_true(lf_location_builder_build(scene, blocks, location, &options, &error));
	g_assert_no_error(error);
	return scene;
}

/* the crop flats of @scene (@crops: (archive << 16 | record) set) */
static guint
count_crop_flats(
	LfScene    *scene,
	GHashTable *crops
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;
		guint record;

		if (lf_scene_get_flat(scene, i, &archive, &record, NULL) &&
		    !lf_scene_flat_is_scenery(scene, i) &&
		    g_hash_table_contains(crops, GUINT_TO_POINTER((archive << 16) | record)))
			n++;
	}
	return n;
}

/* the flats of TEXTURE.@archive in @scene */
static guint
count_archive_flats(
	LfScene *scene,
	guint    archive
){
	guint n;
	guint i;

	n = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint a;

		if (lf_scene_get_flat(scene, i, &a, NULL, NULL) && a == archive)
			n++;
	}
	return n;
}

/* the textures the grass mound 52025 draws where the registry stands */
static guint
mound_archive(
	LfAssets *assets,
	gboolean *fixed
){
	g_autoptr(GError) error = NULL;
	LfMesh *m;
	guint archive;
	guint record;

	m = lf_assets_get_mesh(assets, 52025, &error);
	g_assert_no_error(error);
	g_assert_nonnull(m);
	g_assert_cmpuint(lf_mesh_get_submesh_count(m), >=, 1);
	lf_mesh_get_submesh_texture(m, 0, &archive, &record);
	*fixed = lf_mesh_get_submesh_fixed(m, 0);
	return archive;
}

/*
 * test_packs_behaviours:
 * Every behaviour component of the installed packs is acted on: the
 * material swaps' documents read and every texture they name resolves
 * (a mod material of that name, or a Daggerfall texture; the one slot
 * Daggerfall Expanded Textures names without shipping it is counted),
 * DisableOutsideWinter, RMBCropBillboardBatch, DETHarvestableCrop, the
 * spin behaviours and the troll corpse's components (the enemy
 * expansion's).  The grass mound swaps its texture for winter, the
 * crops stand in Daggerfall's and Arkbridge's fields, the winter smoke
 * smokes in winter only, the trees of a village go snowy in winter.
 */
static void
test_packs_behaviours(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(GHashTable) imported = NULL;
	g_autoptr(GHashTable) handled = NULL;
	g_autoptr(GHashTable) unresolved = NULL;
	g_autoptr(GHashTable) crops = NULL;
	g_autoptr(GArray) crop_list = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	GPtrArray *mods;
	LfWorldData *registry;
	guint swapped_slots[LF_DFMOD_SWAP_CLIMATES];
	guint swap_entries;
	guint swap_slots;
	guint named_slots;
	guint df_slots;
	guint regions_slots;
	guint not_handled;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	mods = lf_dfmod_library_get_mods(library);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	imported = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	handled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	unresolved = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memset(swapped_slots, 0, sizeof(swapped_slots));
	swap_entries = swap_slots = named_slots = df_slots = regions_slots = 0;

	/* --- every prefab: its imported components and what was made of them --- */
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;
		GPtrArray *list;
		guint k;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		list = lf_dfmod_get_assets(mod);
		for (k = 0; k < list->len; k++) {
			g_autoptr(LfDfmodPrefab) prefab = NULL;
			LfDfmodAsset *a;
			guint c;

			a = (LfDfmodAsset *)g_ptr_array_index(list, k);
			if (lf_dfmod_asset_get_kind(a) != LF_DFMOD_ASSET_PREFAB)
				continue;
			prefab = lf_dfmod_load_prefab(mod, a, mods, &error);
			g_assert_no_error(error);
			for (c = 0; c < prefab->imported->len; c++) {
				g_auto(GStrv) words = NULL;
				const gchar *type;
				gboolean done;

				words = g_strsplit((const gchar *)g_ptr_array_index(prefab->imported, c), " on ", 2);
				type = words[0];
				tally(imported, type, 1);
				done = (lf_dfmod_is_swap_behaviour(type) && prefab->swap != NULL) ||
				       (g_str_has_suffix(type, "DisableOutsideWinterMod") && prefab->winter_only) ||
				       (g_strcmp0(type, "RMBCropBillboardBatch") == 0 && prefab->crop_batch != NULL) ||
				       lf_dfmod_spin_behaviour(type) != NULL ||
				       /* the billboard prefabs' crops: the harvest reads them (below) */
				       g_str_has_suffix(type, "DETHarvestableCrop") ||
				       /* the troll corpse: the enemy expansion's (/enemy-expansion) */
				       strstr(type, "BestiaryTrollCorpse") != NULL;
				if (done)
					tally(handled, type, 1);
			}
			if (prefab->swap == NULL)
				continue;

			/* --- every texture the swap names, by climate and season --- */
			{
				guint e;
				guint n_sets;

				n_sets = prefab->swap->kind == LF_DFMOD_SWAP_BY_REGION ? prefab->swap->regions->len
				                                                       : LF_DFMOD_SWAP_CLIMATES;
				for (e = 0; e < n_sets; e++) {
					const LfDfmodSwapSet *set;
					guint w;

					set = prefab->swap->kind == LF_DFMOD_SWAP_BY_REGION ?
					      &((const LfDfmodSwapRegion *)g_ptr_array_index(prefab->swap->regions, e))->set :
					      &prefab->swap->climates[e];
					if (!set->present)
						continue;
					swap_entries++;
					for (w = 0; w < 2; w++) {
						const GArray *t;
						guint j;

						t = w == 0 ? set->normal : set->winter;
						for (j = 0; j < t->len; j++) {
							const LfDfmodSwapTexture *x;
							g_autoptr(LfDfmodMaterial) named = NULL;
							g_autofree gchar *name = NULL;
							guint tw;
							guint th;

							x = &g_array_index(t, LfDfmodSwapTexture, j);
							swap_slots++;
							if (prefab->swap->kind == LF_DFMOD_SWAP_BY_REGION)
								regions_slots++;
							/* the winter slot differs from the summer one */
							if (w == 1 && prefab->swap->kind == LF_DFMOD_SWAP_BY_CLIMATE &&
							    j < set->normal->len &&
							    (g_array_index(set->normal, LfDfmodSwapTexture, j).archive != x->archive ||
							     g_array_index(set->normal, LfDfmodSwapTexture, j).record != x->record))
								swapped_slots[e]++;
							name = g_strdup_printf("%d_%d-%d", x->archive, x->record, x->frame);
							named = lf_dfmod_find_named_material(mods, name);
							if (named != NULL && named->texture != NULL)
								named_slots++;
							else if (lf_assets_get_texture_size(assets, (guint)x->archive, (guint)x->record, &tw,
							                                    &th, NULL))
								df_slots++;
							else
								tally(unresolved, name, 1);
						}
					}
				}
			}
		}
	}

	/* --- the billboard prefabs' crops --- */
	crop_list = g_array_new(FALSE, TRUE, sizeof(LfDfmodCrop));
	g_array_set_clear_func(crop_list, (GDestroyNotify)lf_dfmod_crop_clear);
	for (i = 0; i < mods->len; i++)
		g_assert_cmpuint(lf_dfmod_read_crops((LfDfmod *)g_ptr_array_index(mods, i), crop_list), ==, 0);
	crops = g_hash_table_new(g_direct_hash, g_direct_equal);
	for (i = 0; i < crop_list->len; i++) {
		const LfDfmodCrop *c = &g_array_index(crop_list, LfDfmodCrop, i);

		g_hash_table_add(crops, GUINT_TO_POINTER(((guint)c->archive << 16) | (guint)c->record));
	}

	/* --- the report: every behaviour acted on --- */
	not_handled = 0;
	g_hash_table_iter_init(&iter, imported);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		guint done = GPOINTER_TO_UINT(g_hash_table_lookup(handled, key));

		g_test_message("behaviour %s: %u, %u acted on", (const gchar *)key, GPOINTER_TO_UINT(value), done);
		not_handled += GPOINTER_TO_UINT(value) - done;
	}
	g_test_message("material swaps: %u entr(ies), %u slot(s) (%u by region): %u a mod material, %u a Daggerfall "
	               "texture, %u named nowhere", swap_entries, swap_slots, regions_slots, named_slots, df_slots,
	               g_hash_table_size(unresolved));
	for (i = 0; i < LF_DFMOD_SWAP_CLIMATES; i++) {
		guint climate;
		const gchar *note;

		if (i == LF_DFMOD_SWAP_HAMMERFELL) {
			climate = 226;
			note = " (Hammerfell mountains)";
		} else if (i == LF_DFMOD_SWAP_BALFIERA) {
			climate = 226;
			note = " (Isle of Balfiera)";
		} else {
			climate = 223u + i;
			note = "";
		}
		g_test_message("winter slots differing from the summer ones, CLIMATE.PAK %u%s: %u",
		               climate, note, swapped_slots[i]);
	}
	g_hash_table_iter_init(&iter, unresolved);
	while (g_hash_table_iter_next(&iter, &key, &value))
		g_test_message("swap texture no bundle ships: %s (%u slot(s)): the prefab's own material is drawn",
		               (const gchar *)key, GPOINTER_TO_UINT(value));
	g_test_message("harvestable crops: %u kind(s)", g_hash_table_size(crops));
	g_assert_cmpuint(not_handled, ==, 0);
	if (pack_present("rmb-resource-pack")) {
		g_assert_cmpuint(GPOINTER_TO_UINT(g_hash_table_lookup(handled, "RMBRocksMaterials.RMBRocksMaterials")), ==,
		                 1027);
		g_assert_cmpuint(GPOINTER_TO_UINT(g_hash_table_lookup(handled, "RMBCropBillboardBatch")), ==, 4);
		g_assert_cmpuint(GPOINTER_TO_UINT(g_hash_table_lookup(handled,
		                                                      "DisableOutsideWinter.DisableOutsideWinterMod")),
		                 ==, 1);
	}
	if (pack_present("det-harvestable-crops"))
		g_assert_cmpuint(g_hash_table_size(crops), ==, 36);
	/* pack-close: the packs' own items (DET Harvestable Crops' eleven
	 * ingredients), each with its picture from the packs */
	{
		g_autoptr(GArray) items = g_array_new(FALSE, TRUE, sizeof(LfDfmodItemTemplate));
		guint pictures;

		g_array_set_clear_func(items, (GDestroyNotify)lf_dfmod_item_template_clear);
		for (i = 0; i < mods->len; i++)
			g_assert_cmpuint(lf_dfmod_read_item_templates((LfDfmod *)g_ptr_array_index(mods, i), items), ==, 0);
		pictures = 0;
		for (i = 0; i < items->len; i++) {
			const LfDfmodItemTemplate *t = &g_array_index(items, LfDfmodItemTemplate, i);
			g_autoptr(GrlImage) image = NULL;
			g_autoptr(GError) picture_error = NULL;
			guint c;
			gboolean named;

			image = lf_assets_load_texture_image(assets, (guint)t->world_archive, (guint)t->world_record, 0, TRUE,
			                                     &picture_error);
			if (image != NULL)
				pictures++;
			named = FALSE;
			for (c = 0; c < crop_list->len; c++)
				named = named || g_array_index(crop_list, LfDfmodCrop, c).custom == t->index;
			g_test_message("pack item %d %s: %.2f kg, %d gold, picture TEXTURE %d record %d %s%s", t->index, t->name,
			               t->weight, t->price, t->world_archive, t->world_record,
			               image != NULL ? "found" : "missing", named ? ", a crop's" : "");
		}
		if (pack_present("det-harvestable-crops")) {
			g_assert_cmpuint(items->len, ==, 11);
			g_assert_cmpuint(pictures, ==, items->len);
		}
	}
	/* only Daggerfall Expanded Textures' 10000_64 (45181's Bhoriane entry) */
	g_assert_cmpuint(g_hash_table_size(unresolved), <=, 1);

	registry = lf_world_data_get_for_vfs(vfs);
	if (pack_present("fixed-desert-architecture")) {
		g_autofree gchar *variant = NULL;
		gboolean found;

		found = FALSE;
		for (i = 0; i < mods->len; i++)
			found = found || lf_dfmod_is_fixed_desert_architecture((LfDfmod *)g_ptr_array_index(mods, i));
		g_assert_true(found);
		g_assert_true(lf_world_data_select_variant(registry, "THIEBL00.RMB.json@20-2", "_bubissidata"));
		variant = lf_world_data_get_variant(registry, "THIEBL00.RMB.json@20-2");
		g_assert_cmpstr(variant, ==, "_bubissidata");
	}
	if (pack_present("world-of-daggerfall")) {
		gboolean found;

		found = FALSE;
		for (i = 0; i < mods->len; i++)
			found = found || lf_dfmod_is_wod_biomes((LfDfmod *)g_ptr_array_index(mods, i));
		g_assert_true(found);
	}
	if (pack_present("rosys-resources")) {
		gboolean found;
		LfDfmodAsset *organ_asset;
		g_autoptr(GBytes) organ = NULL;
		g_autoptr(GError) organ_error = NULL;
		const guint8 *audio;
		gsize audio_n;
		guint asset_index;

		found = FALSE;
		organ_asset = NULL;
		for (i = 0; i < mods->len && organ_asset == NULL; i++) {
			LfDfmod *mod;
			GPtrArray *assets;

			mod = (LfDfmod *)g_ptr_array_index(mods, i);
			if (!lf_dfmod_is_rosy(mod))
				continue;
			found = TRUE;
			assets = lf_dfmod_get_assets(mod);
			for (asset_index = 0; asset_index < assets->len; asset_index++) {
				LfDfmodAsset *asset;

				asset = (LfDfmodAsset *)g_ptr_array_index(assets, asset_index);
				if (lf_dfmod_asset_get_kind(asset) != LF_DFMOD_ASSET_AUDIO)
					continue;
				if (g_ascii_strcasecmp(lf_dfmod_asset_get_name(asset), "Organ") != 0)
					continue;
				organ_asset = asset;
				organ = lf_dfmod_load_bytes(mod, asset, &organ_error);
				break;
			}
		}
		g_assert_true(found);
		g_assert_nonnull(organ_asset);
		if (organ == NULL) {
			g_assert_error(organ_error, LF_ERROR, LF_ERROR_NOT_FOUND);
			g_test_message("Organ clip has no vorbis setup header; the bytes are not asserted");
		} else {
			audio = (const guint8 *)g_bytes_get_data(organ, &audio_n);
			g_assert_cmpuint(audio_n, >=, 4);
			g_assert_true(memcmp(audio, "RIFF", 4) == 0 || memcmp(audio, "OggS", 4) == 0);
		}
	}
	blocks_path = lf_fs_find_child_ci(arena2, "BLOCKS.BSA");
	maps_path = lf_fs_find_child_ci(arena2, "MAPS.BSA");
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	lf_blocks_file_set_world_data(blocks, registry);
	lf_maps_file_set_world_data(maps, registry);

	/* --- the grass mound: woodlands' grass, its winter snow --- */
	if (pack_present("rmb-resource-pack")) {
		LfModelRegistry *models;
		gboolean fixed;

		models = lf_assets_get_model_registry(assets);
		lf_model_registry_set_location(models, TRUE, 231, -1, FALSE);
		g_assert_cmpuint(mound_archive(assets, &fixed), ==, 302);
		g_assert_true(fixed);
		lf_model_registry_set_location(models, TRUE, 231, -1, TRUE);
		g_assert_cmpuint(mound_archive(assets, &fixed), ==, 303);
		lf_model_registry_set_location(models, TRUE, 226, -1, FALSE);
		g_assert_cmpuint(mound_archive(assets, &fixed), ==, 102);
		lf_model_registry_set_location(models, TRUE, 226, -1, TRUE);
		g_assert_cmpuint(mound_archive(assets, &fixed), ==, 103);
		g_test_message("grass mound 52025: woodlands 302 / winter 303, mountain 102 / winter 103");
	}

	/* --- Daggerfall and Arkbridge: crops, winter smoke, trees in winter --- */
	{
		static const gchar *const towns[] = { "Daggerfall", "Arkbridge" };
		guint t;

		for (t = 0; t < G_N_ELEMENTS(towns); t++) {
			g_autoptr(LfScene) summer = NULL;
			g_autoptr(LfScene) winter = NULL;
			LfParticleFxSet *fx;
			guint smoke_on;
			guint k;

			summer = build_town(assets, hooks, blocks, maps, towns[t], LF_WORLD_SEASON_SUMMER);
			winter = build_town(assets, hooks, blocks, maps, towns[t], LF_WORLD_SEASON_WINTER);
			g_test_message("%s: %u crop flat(s) (%u of TEXTURE.301), %u winter-only object(s); nature: "
			               "summer 504 %u / 505 %u, winter 504 %u / 505 %u; swapped prefab meshes so far %u",
			               towns[t], count_crop_flats(summer, crops), count_archive_flats(summer, 301),
			               lf_scene_get_winter_only_count(summer), count_archive_flats(summer, 504),
			               count_archive_flats(summer, 505), count_archive_flats(winter, 504),
			               count_archive_flats(winter, 505),
			               lf_model_registry_get_swapped_count(lf_assets_get_model_registry(assets)));
			if (g_hash_table_size(crops) > 0)
				g_assert_cmpuint(count_crop_flats(summer, crops), >, 0);
			/* crops-parity: DET's seasonal crops drawn by the season, the
			 * classic crops as the winter plant in winter */
			{
				static const LfWorldSeason seasons[] = { LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SUMMER,
				                                         LF_WORLD_SEASON_FALL, LF_WORLD_SEASON_WINTER };
				static const guint grown[] = { 10035, 10036, 10037, 10038 };
				guint seasonal;
				guint classic;
				guint s;
				guint f;
				gboolean snow_picture;

				/* RMB crop fields already wear 511/22; do not dress them as DET plants */
				snow_picture = lf_assets_get_flat_frame_count(assets, 511, 22) > 0;
				classic = 0;
				for (f = 0; f < lf_scene_get_flat_count(summer); f++) {
					guint fa;

					if (lf_scene_flat_is_scenery(summer, f))
						continue;
					if (lf_scene_get_flat(summer, f, &fa, NULL, NULL) && fa == LF_HARVEST_CLASSIC_ARCHIVE) {
						lf_scene_set_flat_seasonal_look(summer, f, LF_WORLD_SEASON_WINTER,
						                                LF_HARVEST_WINTER_ARCHIVE, LF_HARVEST_WINTER_RECORD);
						classic++;
					}
				}
				seasonal = count_archive_flats(summer, 10035);
				for (s = 0; s < G_N_ELEMENTS(seasons); s++) {
					lf_scene_set_season(summer, seasons[s]);
					for (f = 0; f < lf_scene_get_flat_count(summer); f++) {
						guint fa;
						guint fr;
						guint la;
						guint lr;

						g_assert_true(lf_scene_get_flat(summer, f, &fa, &fr, NULL));
						g_assert_true(lf_scene_get_flat_look(summer, f, &la, &lr));
						if (lf_scene_flat_is_scenery(summer, f)) {
							if (seasons[s] == LF_WORLD_SEASON_WINTER && snow_picture &&
							    lf_dfmod_rmb_climate_snows(lf_scene_get_rmb_climate(summer))) {
								g_assert_cmpuint(la, ==, 511);
								g_assert_cmpuint(lr, ==, 22);
							} else {
								g_assert_cmpuint(la, ==, fa);
								g_assert_cmpuint(lr, ==, fr);
							}
						} else if (fa == 10035 && pack_present("expanded-textures")) {
							g_assert_cmpuint(la, ==, grown[s]);
							g_assert_cmpuint(lr, ==, fr);
						} else if (fa == LF_HARVEST_CLASSIC_ARCHIVE) {
							g_assert_cmpuint(la, ==, seasons[s] == LF_WORLD_SEASON_WINTER ?
							                 LF_HARVEST_WINTER_ARCHIVE : LF_HARVEST_CLASSIC_ARCHIVE);
						} else {
							g_assert_cmpuint(la, ==, fa);
						}
					}
				}
				lf_scene_set_season(summer, LF_WORLD_SEASON_SUMMER);
				g_test_message("%s: %u seasonal crop flat(s) of 10035 and %u classic crop(s) follow the seasons",
				               towns[t], seasonal, classic);
			}
			/* the classic trees go snowy in winter, as every nature flat does */
			g_assert_cmpuint(count_archive_flats(winter, 504), ==, 0);
			g_assert_cmpuint(count_archive_flats(winter, 505), ==, count_archive_flats(summer, 504));
			/* the winter smoke: off in summer, on in winter */
			fx = lf_scene_get_particles(summer);
			if (fx == NULL || lf_scene_get_winter_only_count(summer) == 0)
				continue;
			smoke_on = 0;
			lf_scene_set_season(summer, LF_WORLD_SEASON_SUMMER);
			for (k = 0; k < lf_particle_fx_set_get_emitter_count(fx); k++)
				smoke_on += lf_particle_fx_set_get_emitter_on(fx, k) ? 0 : 1;
			g_test_message("%s: %u emitter(s), %u off in summer", towns[t], lf_particle_fx_set_get_emitter_count(fx),
			               smoke_on);
			g_assert_cmpuint(smoke_on, ==, lf_scene_get_winter_only_count(summer));
			lf_scene_set_season(summer, LF_WORLD_SEASON_WINTER);
			for (k = 0; k < lf_particle_fx_set_get_emitter_count(fx); k++)
				g_assert_true(lf_particle_fx_set_get_emitter_on(fx, k));
		}
	}

	/* --- crops-parity: the winter plant, the pack's messages, DET's
	 * seasonal crops --- */
	{
		guint tw;
		guint th;
		gfloat bw;
		gfloat bh;

		/* the small snowy plant classic crops turn to in winter */
		g_assert_true(lf_assets_get_texture_size(assets, LF_HARVEST_WINTER_ARCHIVE, LF_HARVEST_WINTER_RECORD,
		                                         &tw, &th, &error));
		g_assert_no_error(error);
		g_assert_true(lf_assets_get_billboard_size(assets, LF_HARVEST_WINTER_ARCHIVE, LF_HARVEST_WINTER_RECORD,
		                                           &bw, &bh, &error));
		g_assert_no_error(error);
		g_test_message("winter plant TEXTURE.%d record %d: %ux%u texels, %.2f x %.2f m", LF_HARVEST_WINTER_ARCHIVE,
		               LF_HARVEST_WINTER_RECORD, tw, th, bw, bh);
		g_assert_cmpuint(tw, ==, 43);
		g_assert_cmpuint(th, ==, 26);
		/* small: lower than a man */
		g_assert_cmpfloat(bh, <, 1.5f);
	}
	if (pack_present("det-harvestable-crops")) {
		static const gchar *const keys[] = { "SuccessOnce", "SuccessAmount", "Failure", "LowReputation",
		                                     "TheftDetected" };
		guint found;
		guint k;

		found = 0;
		for (i = 0; i < mods->len; i++) {
			for (k = 0; k < G_N_ELEMENTS(keys); k++) {
				g_autofree gchar *text = lf_dfmod_read_text((LfDfmod *)g_ptr_array_index(mods, i), keys[k]);

				if (text == NULL)
					continue;
				found++;
				/* the placeholders the harvest fills */
				if (k == 0)
					g_assert_nonnull(strstr(text, "{0}"));
				if (k == 1)
					g_assert_true(strstr(text, "{0}") != NULL && strstr(text, "{1}") != NULL);
			}
		}
		g_test_message("DET Harvestable Crops' text database: %u of %u message(s)", found,
		               (guint)G_N_ELEMENTS(keys));
		g_assert_cmpuint(found, ==, G_N_ELEMENTS(keys));
	}
	if (pack_present("expanded-textures")) {
		guint r;
		guint a;

		/* every crop record of 10035 has its three grown records */
		for (r = 0; r < 12; r++)
			for (a = 10035; a <= 10038; a++)
				g_assert_cmpuint(lf_assets_get_flat_frame_count(assets, a, r), >=, 1);
		g_test_message("DET seasonal crops: 10035 .. 10038 records 0 .. 11 all present");
	}

	/* --- a Beautiful Villages farm: its crop field laid --- */
	if (pack_present("beautiful-villages") && pack_present("rmb-resource-pack")) {
		g_autoptr(LfRmbBlock) block = NULL;
		g_autoptr(LfScene) scene = NULL;
		LfBuildOptions options;
		guint before;
		guint index;
		guint scenery;
		guint matching;
		guint f;
		gboolean snow_picture;

		g_assert_true(lf_blocks_file_find_block(blocks, "FARMAA10.RMB", &index));
		block = lf_blocks_file_get_rmb(blocks, index, &error);
		g_assert_no_error(error);
		g_assert_nonnull(block);
		lf_build_options_init(&options);
		lf_model_registry_set_location(lf_assets_get_model_registry(assets), TRUE, 231, -1, FALSE);
		scene = lf_scene_new(assets, hooks);
		lf_scene_set_rmb_climate(scene, 231);
		lf_scene_set_season(scene, LF_WORLD_SEASON_SUMMER);
		before = count_archive_flats(scene, 301);
		g_assert_true(lf_location_builder_add_rmb(scene, block, 0, 0, &options, &error));
		g_assert_no_error(error);
		scenery = 0;
		matching = 0;
		for (f = 0; f < lf_scene_get_flat_count(scene); f++) {
			guint archive;
			guint record;

			if (!lf_scene_get_flat(scene, f, &archive, &record, NULL))
				continue;
			if (!g_hash_table_contains(crops, GUINT_TO_POINTER((archive << 16) | record)))
				continue;
			matching++;
			if (lf_scene_flat_is_scenery(scene, f))
				scenery++;
		}
		g_test_message("FARMAA10.RMB (Beautiful Villages): %u crop flat(s) of TEXTURE.301 laid, %u scenery, %u harvestable",
		               count_archive_flats(scene, 301) - before, scenery, count_crop_flats(scene, crops));
		g_assert_cmpuint(count_archive_flats(scene, 301), >, before + 100);
		g_assert_cmpuint(scenery, >, 100);
		g_assert_cmpuint(count_crop_flats(scene, crops), ==, matching - scenery);
		snow_picture = lf_assets_get_flat_frame_count(assets, 511, 22) > 0;
		if (snow_picture) {
			gboolean found;

			lf_scene_set_season(scene, LF_WORLD_SEASON_WINTER);
			found = FALSE;
			for (f = 0; f < lf_scene_get_flat_count(scene); f++) {
				guint la;
				guint lr;

				if (!lf_scene_flat_is_scenery(scene, f))
					continue;
				g_assert_true(lf_scene_get_flat_look(scene, f, &la, &lr));
				if (la == 511 && lr == 22)
					found = TRUE;
			}
			g_assert_true(found);
		}
	}

	/* --- crops-parity: a Beautiful Villages temple's garden: DET's
	 * seasonal crops (archive 10035) drawn by the season --- */
	if (pack_present("beautiful-villages") && pack_present("expanded-textures")) {
		static const LfWorldSeason seasons[] = { LF_WORLD_SEASON_SPRING, LF_WORLD_SEASON_SUMMER,
		                                         LF_WORLD_SEASON_FALL, LF_WORLD_SEASON_WINTER };
		g_autoptr(LfRmbBlock) block = NULL;
		g_autoptr(LfScene) scene = NULL;
		LfBuildOptions options;
		guint index;
		guint n;
		guint s;

		g_assert_true(lf_blocks_file_find_block(blocks, "TEMPASD0.RMB", &index));
		block = lf_blocks_file_get_rmb(blocks, index, &error);
		g_assert_no_error(error);
		g_assert_nonnull(block);
		lf_build_options_init(&options);
		scene = lf_scene_new(assets, hooks);
		g_assert_true(lf_location_builder_add_rmb(scene, block, 0, 0, &options, &error));
		g_assert_no_error(error);
		n = count_archive_flats(scene, 10035);
		g_test_message("TEMPASD0.RMB (Beautiful Villages): %u seasonal crop flat(s) of 10035, %u harvestable", n,
		               count_crop_flats(scene, crops));
		g_assert_cmpuint(n, >, 0);
		for (s = 0; s < G_N_ELEMENTS(seasons); s++) {
			guint f;
			guint drawn;

			lf_scene_set_season(scene, seasons[s]);
			drawn = 0;
			for (f = 0; f < lf_scene_get_flat_count(scene); f++) {
				guint fa;
				guint fr;
				guint la;
				guint lr;

				g_assert_true(lf_scene_get_flat(scene, f, &fa, &fr, NULL));
				if (fa != 10035)
					continue;
				g_assert_true(lf_scene_get_flat_look(scene, f, &la, &lr));
				g_assert_cmpuint(la, ==, 10035u + s);
				g_assert_cmpuint(lr, ==, fr);
				drawn++;
			}
			g_assert_cmpuint(drawn, ==, n);
		}
	}

	lf_blocks_file_set_world_data(blocks, NULL);
	lf_maps_file_set_world_data(maps, NULL);
	lf_dfmod_library_unmount(library, vfs);
}

/*
 * dfmod-settings: every installed pack's modsettings read through the
 * settings API (lf_dfmod_get_settings()), each key one librefall knows
 * and wires to its consumer; the player's values set in a store, written
 * to its file and read back by a new store.
 */
typedef struct {
	const gchar      *pack;
	const gchar      *name;
	LfModSettingKind  kind;
	const gchar      *fallback;   /* the pack's default, as text */
	const gchar      *consumer;
} KnownSetting;

static const KnownSetting known_settings[] = {
	{ "det harvestable crops", "Options.GrowDays", LF_MOD_SETTING_KIND_INT, "10", "LfHarvest (live)" },
	{ "det harvestable crops", "Options.AlwaysSuccesful", LF_MOD_SETTING_KIND_BOOL, "false", "LfHarvest (live)" },
	{ "det harvestable crops", "Options.NeedReputation", LF_MOD_SETTING_KIND_BOOL, "true", "LfHarvest (live)" },
	{ "rmb resource pack", "General.CropDensity", LF_MOD_SETTING_KIND_INT, "6",
	  "crop fields laid after the change" },
	{ "daggerfall enemy expansion", "Cheat.DisableTrollRespawn", LF_MOD_SETTING_KIND_BOOL, "false",
	  "corpses that get back up (live)" },
};

static void
test_packs_settings(void)
{
	g_autoptr(GPtrArray) packs = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfDfmodLibrary) library = NULL;
	g_autoptr(LfModSettings) store = NULL;
	g_autoptr(LfModSettings) again = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *path = NULL;
	GPtrArray *mods;
	guint with_settings;
	guint keys;
	guint i;

	packs = installed_packs();
	if (packs == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	library = mount_packs(vfs);
	dir = g_dir_make_tmp("lf-arena2-settings-XXXXXX", &error);
	g_assert_no_error(error);
	path = g_build_filename(dir, LF_MOD_SETTINGS_FILE_NAME, NULL);
	store = lf_mod_settings_new();
	lf_mod_settings_set_path(store, path);

	/* --- every bundle's keys, each known and of its known type --- */
	mods = lf_dfmod_library_get_mods(library);
	with_settings = 0;
	keys = 0;
	for (i = 0; i < mods->len; i++) {
		LfDfmod *mod;
		GPtrArray *schema;
		guint k;

		mod = (LfDfmod *)g_ptr_array_index(mods, i);
		schema = lf_dfmod_get_settings(mod);
		if (schema->len == 0)
			continue;
		with_settings++;
		lf_dfmod_set_settings_store(mod, store);
		g_assert_true(lf_mod_settings_has_mod(store, lf_dfmod_get_settings_id(mod)));
		for (k = 0; k < schema->len; k++) {
			g_autofree gchar *text = NULL;
			LfModSetting *setting;
			guint n;
			gboolean known;

			setting = (LfModSetting *)g_ptr_array_index(schema, k);
			text = lf_mod_setting_format_value(setting, lf_mod_setting_get_default(setting));
			known = FALSE;
			for (n = 0; n < G_N_ELEMENTS(known_settings); n++) {
				if (g_ascii_strcasecmp(known_settings[n].pack, lf_dfmod_get_name(mod)) != 0 ||
				    g_strcmp0(known_settings[n].name, lf_mod_setting_get_name(setting)) != 0)
					continue;
				known = TRUE;
				g_assert_cmpint(lf_mod_setting_get_kind(setting), ==, known_settings[n].kind);
				g_assert_cmpstr(text, ==, known_settings[n].fallback);
				g_test_message("%s: %s = %s (%s), read by %s", lf_dfmod_get_name(mod),
				               lf_mod_setting_get_name(setting), text,
				               lf_enum_to_nick(LF_TYPE_MOD_SETTING_KIND, (gint)lf_mod_setting_get_kind(setting)),
				               known_settings[n].consumer);
			}
			if (!known)
				g_test_message("%s: %s = %s: a key librefall does not implement", lf_dfmod_get_name(mod),
				               lf_mod_setting_get_name(setting), text);
			g_assert_true(known);
			keys++;
		}
	}
	g_test_message("%u bundle(s) with settings, %u key(s)", with_settings, keys);
	g_assert_cmpuint(with_settings, >, 0);

	/* --- the known ones: the API answers the defaults, then the player's
	 * values, kept in the file and read back --- */
	for (i = 0; i < G_N_ELEMENTS(known_settings); i++) {
		g_autofree gchar *id = g_strconcat(LF_DFMOD_SETTINGS_ID_PREFIX, known_settings[i].pack, NULL);
		g_autoptr(LfDfmod) mod = lf_dfmod_lookup(id);
		const gchar *dot;

		if (mod == NULL)
			continue;
		dot = strchr(known_settings[i].name, '.');
		if (known_settings[i].kind == LF_MOD_SETTING_KIND_BOOL) {
			gboolean fallback;

			fallback = g_strcmp0(known_settings[i].fallback, "true") == 0;
			g_assert_cmpint(lf_dfmod_get_setting_boolean(mod, NULL, dot + 1, !fallback), ==, fallback);
			g_assert_true(lf_dfmod_set_setting(mod, NULL, dot + 1, g_variant_new_boolean(!fallback), &error));
		} else {
			gint64 fallback;

			fallback = g_ascii_strtoll(known_settings[i].fallback, NULL, 10);
			g_assert_cmpint(lf_dfmod_get_setting_int(mod, NULL, dot + 1, -1), ==, fallback);
			g_assert_true(lf_dfmod_set_setting(mod, NULL, dot + 1, g_variant_new_int64(fallback - 1), &error));
		}
		g_assert_no_error(error);
	}
	again = lf_mod_settings_new();
	lf_mod_settings_set_path(again, path);
	g_assert_true(lf_mod_settings_load(again, &error));
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(known_settings); i++) {
		g_autofree gchar *id = g_strconcat(LF_DFMOD_SETTINGS_ID_PREFIX, known_settings[i].pack, NULL);
		g_autoptr(LfDfmod) mod = lf_dfmod_lookup(id);
		g_autofree gchar *now = NULL;

		if (mod == NULL)
			continue;
		lf_dfmod_set_settings_store(mod, again);
		now = lf_dfmod_get_setting_string(mod, NULL, strchr(known_settings[i].name, '.') + 1);
		g_assert_cmpstr(now, !=, known_settings[i].fallback);
		lf_dfmod_set_settings_store(mod, NULL);
	}

	lf_dfmod_library_unmount(library, vfs);
	g_unlink(path);
	g_rmdir(dir);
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

	/* Daggerfall Unity's quest tables ($LIBREFALL_DFU_QUESTS, else the
	 * developer checkout), before the isolation moves HOME */
	env = g_getenv("LIBREFALL_DFU_QUESTS");
	{
		g_autofree gchar *fallback = NULL;

		fallback = g_build_filename(g_get_home_dir(), "source", "public", "games", "daggerfall",
		                            "daggerfall-unity", "Assets", "StreamingAssets", "Quests", NULL);
		dfu_tables = lf_quest_dfu_find_tables_dir(env != NULL && env[0] != '\0' ? env : fallback);
	}

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/asset-packs/world-data", test_packs_world_data);
	g_test_add_func("/arena2/asset-packs/settings", test_packs_settings);
	g_test_add_func("/arena2/asset-packs/daggerfall-city", test_packs_daggerfall_city);
	g_test_add_func("/arena2/asset-packs/prefabs", test_packs_prefabs);
	g_test_add_func("/arena2/asset-packs/village", test_packs_village);
	g_test_add_func("/arena2/asset-packs/animals", test_packs_animals);
	g_test_add_func("/arena2/asset-packs/enemy-expansion", test_packs_enemy_expansion);
	g_test_add_func("/arena2/asset-packs/wod-locations", test_packs_wod_locations);
	g_test_add_func("/arena2/asset-packs/wod-terrain", test_packs_wod_terrain);
	g_test_add_func("/arena2/asset-packs/wod-spawns", test_packs_wod_spawns);
	g_test_add_func("/arena2/asset-packs/prefab-components", test_packs_prefab_components);
	g_test_add_func("/arena2/asset-packs/behaviours", test_packs_behaviours);
	g_test_add_func("/arena2/asset-packs/wod-buildings", test_packs_wod_buildings);
	g_test_add_func("/arena2/asset-packs/wod-roads", test_packs_wod_roads);
	return g_test_run();
}
