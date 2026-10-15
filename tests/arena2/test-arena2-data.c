/*
 * test-arena2-data.c - readers and builders against real Daggerfall data
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Opt-in (`make test-arena2`): uses $LIBREFALL_ARENA2 or the
 * autodetected install and skips every case when none is found.  Every
 * record of every archive is decoded; failures name the file and
 * record.  Nothing is written and no game data is copied anywhere.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

static gchar *arena2 = NULL;

/* skips the current test without data; returns the ARENA2 path */
static const gchar *
require_arena2(void)
{
	if (arena2 == NULL)
		g_test_skip("no Daggerfall data (set LIBREFALL_ARENA2 or install it)");
	return arena2;
}

/* ARENA2/@name, matched case-insensitively; NULL when absent */
static gchar *
data_path(const gchar *name)
{
	return lf_fs_find_child_ci(arena2, name);
}

/* sorted names of ARENA2 entries matching @pattern (case-insensitive glob) */
static GPtrArray *
list_files(const gchar *pattern)
{
	g_autoptr(GDir) dir = NULL;
	g_autoptr(GPatternSpec) spec = NULL;
	g_autofree gchar *upper = NULL;
	GPtrArray *names;
	const gchar *entry;

	upper = g_ascii_strup(pattern, -1);
	spec = g_pattern_spec_new(upper);
	names = g_ptr_array_new_with_free_func(g_free);
	dir = g_dir_open(arena2, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *name_up = NULL;

		name_up = g_ascii_strup(entry, -1);
		if (g_pattern_spec_match_string(spec, name_up))
			g_ptr_array_add(names, g_strdup(entry));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	return names;
}

/* --- archives --- */

static void
test_install_valid(void)
{
	g_autoptr(LfInstall) install = NULL;

	if (require_arena2() == NULL)
		return;
	install = lf_install_new(LF_INSTALL_SOURCE_ENV, arena2, NULL);
	g_assert_cmpint(lf_install_get_status(install), ==, LF_INSTALL_STATUS_VALID);
}

static void
test_bsa_archives(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	names = list_files("*.BSA");
	g_assert_cmpuint(names->len, >=, 4);
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfBsaFile) bsa = NULL;
		g_autoptr(GError) error = NULL;
		guint r;

		path = g_build_filename(arena2, (const gchar *)g_ptr_array_index(names, i), NULL);
		bsa = lf_bsa_file_new_from_file(path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_bsa_file_get_count(bsa), >, 0);
		for (r = 0; r < lf_bsa_file_get_count(bsa); r++) {
			g_autoptr(GBytes) record = NULL;

			record = lf_bsa_file_get_record(bsa, r);
			g_assert_nonnull(record);
		}
		g_test_message("%s: %u records", (const gchar *)g_ptr_array_index(names, i),
		               lf_bsa_file_get_count(bsa));
	}
}

/*
 * count_winding:
 * Adds @mesh's triangles that wind counter-clockwise (front) or
 * clockwise (back) around their stored normal in engine space.
 */
static void
count_winding(
	LfMesh  *mesh,
	guint64 *front,
	guint64 *back
){
	guint s;

	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		g_autofree guint32 *indices = NULL;
		guint n_points;
		guint n;
		guint t;

		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		indices = lf_mesh_triangulate_submesh(mesh, s, &n);
		for (t = 0; t + 2 < n; t += 3) {
			gfloat p[3][3];
			gfloat df[3];
			gfloat normal[3];
			gfloat e1[3];
			gfloat e2[3];
			gfloat dot;
			guint k;

			for (k = 0; k < 3; k++) {
				df[0] = pts[indices[t + k]].x;
				df[1] = pts[indices[t + k]].y;
				df[2] = pts[indices[t + k]].z;
				lf_coords_df_to_engine(df, p[k]);
			}
			df[0] = pts[indices[t]].nx;
			df[1] = pts[indices[t]].ny;
			df[2] = pts[indices[t]].nz;
			lf_coords_df_normal_to_engine(df, normal);
			for (k = 0; k < 3; k++) {
				e1[k] = p[1][k] - p[0][k];
				e2[k] = p[2][k] - p[0][k];
			}
			dot = (e1[1] * e2[2] - e1[2] * e2[1]) * normal[0] +
			      (e1[2] * e2[0] - e1[0] * e2[2]) * normal[1] +
			      (e1[0] * e2[1] - e1[1] * e2[0]) * normal[2];
			if (dot > 0.0f)
				(*front)++;
			else if (dot < 0.0f)
				(*back)++;
		}
	}
}

static void
test_arch3d_models(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfArch3dFile) arch3d = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint64 triangles;
	guint64 front;
	guint64 back;

	if (require_arena2() == NULL)
		return;

	path = data_path("ARCH3D.BSA");
	arch3d = lf_arch3d_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_arch3d_file_get_count(arch3d), >, 10000);

	triangles = 0;
	front = 0;
	back = 0;
	for (i = 0; i < lf_arch3d_file_get_count(arch3d); i++) {
		g_autoptr(LfMesh) mesh = NULL;

		mesh = lf_arch3d_file_get_mesh(arch3d, i, &error);
		if (mesh == NULL)
			g_error("ARCH3D.BSA record %u: %s", i, error->message);
		triangles += lf_mesh_get_triangle_count(mesh);
		count_winding(mesh, &front, &back);
	}
	g_test_message("ARCH3D.BSA: %u models, %" G_GUINT64_FORMAT " triangles "
	               "(%" G_GUINT64_FORMAT " front-facing, %" G_GUINT64_FORMAT " back-facing)",
	               lf_arch3d_file_get_count(arch3d), triangles, front, back);

	/* faces must show the side their normal points to (backface culling
	 * hid every outer wall when this was inverted) */
	g_assert_cmpuint(back * 1000, <, triangles);
}

/*
 * Physics on real models (U2.3): every ARCH3D model becomes collision
 * geometry the collision world accepts, all of them laid out on a grid
 * build one mesh, and capsules dropped onto a sample come to rest with
 * finite positions above the grid floor.
 */
static void
test_physics_models(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfArch3dFile) arch3d = NULL;
	g_autoptr(LfCollisionGeometry) all = NULL;
	g_autoptr(LfCollisionWorld) world = NULL;
	g_autoptr(GError) error = NULL;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gint64 t0;
	gint64 t1;
	guint count;
	guint i;
	guint dropped;
	guint grounded;

	if (require_arena2() == NULL)
		return;

	path = data_path("ARCH3D.BSA");
	arch3d = lf_arch3d_file_new_from_file(path, &error);
	g_assert_no_error(error);
	count = lf_arch3d_file_get_count(arch3d);

	all = lf_collision_geometry_new();
	world = lf_collision_world_new();
	for (i = 0; i < count; i++) {
		g_autoptr(LfMesh) mesh = NULL;
		g_autoptr(LfCollisionGeometry) single = NULL;
		LfTransform place;

		mesh = lf_arch3d_file_get_mesh(arch3d, i, &error);
		g_assert_no_error(error);

		/* every model on its own */
		single = lf_collision_geometry_new();
		lf_collision_geometry_append_mesh(single, mesh, NULL, LF_COLLISION_TAG_STATIC);
		if (!lf_collision_world_set_static(world, single, &error))
			g_error("ARCH3D.BSA record %u: %s", i, error->message);

		/* and on a 64-unit grid in one big mesh */
		lf_transform_identity(&place);
		place.m[12] = (gfloat)(i % 128) * 64.0f;
		place.m[14] = (gfloat)(i / 128) * 64.0f;
		lf_collision_geometry_append_mesh(all, mesh, &place, LF_COLLISION_TAG_STATIC);
	}

	/* a floor under the grid so every capsule lands somewhere */
	a[0] = -64.0f; a[1] = -50.0f; a[2] = -64.0f;
	b[0] = 128.0f * 64.0f; b[1] = -50.0f; b[2] = -64.0f;
	c[0] = 128.0f * 64.0f; c[1] = -50.0f; c[2] = (gfloat)(count / 128 + 1) * 64.0f;
	lf_collision_geometry_append_triangle(all, a, b, c, LF_COLLISION_TAG_STATIC);
	b[0] = -64.0f; b[2] = (gfloat)(count / 128 + 1) * 64.0f;
	lf_collision_geometry_append_triangle(all, a, c, b, LF_COLLISION_TAG_STATIC);

	t0 = g_get_monotonic_time();
	g_assert_true(lf_collision_world_set_static(world, all, &error));
	t1 = g_get_monotonic_time();
	g_assert_no_error(error);
	g_test_message("collision mesh of all %u models: %u triangles, built in %.1f ms",
	               count, lf_collision_world_get_triangle_count(world), (t1 - t0) / 1000.0);
	g_assert_cmpuint(lf_collision_world_get_triangle_count(world), ==,
	                 lf_collision_geometry_get_triangle_count(all));

	/* drop a capsule onto every 50th model */
	dropped = 0;
	grounded = 0;
	for (i = 0; i < count; i += 50) {
		gfloat feet[3];
		gfloat motion[3];
		gfloat vy;
		guint tick;
		LfCollisionMove move;

		feet[0] = (gfloat)(i % 128) * 64.0f + 0.3f;
		feet[1] = 60.0f;
		feet[2] = (gfloat)(i / 128) * 64.0f + 0.2f;
		vy = 0.0f;
		memset(&move, 0, sizeof(move));
		for (tick = 0; tick < 240; tick++) {
			vy -= 20.0f / 60.0f;
			motion[0] = 0.0f;
			motion[1] = vy / 60.0f;
			motion[2] = 0.0f;
			g_assert_true(lf_collision_world_move_capsule(world, feet, LF_PLAYER_MOTOR_RADIUS,
			                                              LF_PLAYER_MOTOR_STANDING_HEIGHT, motion,
			                                              LF_PLAYER_MOTOR_STEP_HEIGHT,
			                                              LF_PLAYER_MOTOR_MAX_SLOPE, &move));
			memcpy(feet, move.position, sizeof(feet));
			if (move.grounded)
				vy = 0.0f;
		}
		g_assert_true(isfinite(feet[0]) && isfinite(feet[1]) && isfinite(feet[2]));
		g_assert_cmpfloat(feet[1], >=, -50.05f);
		dropped++;
		if (move.grounded)
			grounded++;
	}
	g_test_message("%u capsules dropped onto models, %u came to rest on walkable ground",
	               dropped, grounded);
	g_assert_cmpuint(grounded * 2, >, dropped);
}

static void
test_blocks(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(GError) error = NULL;
	guint counts[4] = { 0, 0, 0, 0 };
	guint i;

	if (require_arena2() == NULL)
		return;

	path = data_path("BLOCKS.BSA");
	blocks = lf_blocks_file_new_from_file(path, &error);
	g_assert_no_error(error);

	for (i = 0; i < lf_blocks_file_get_count(blocks); i++) {
		LfBlockType type;
		const gchar *name;

		type = lf_blocks_file_get_block_type(blocks, i);
		name = lf_blocks_file_get_block_name(blocks, i);
		counts[type]++;
		if (type == LF_BLOCK_TYPE_RMB) {
			g_autoptr(LfRmbBlock) rmb = NULL;

			rmb = lf_blocks_file_get_rmb(blocks, i, &error);
			if (rmb == NULL)
				g_error("%s: %s", name, error->message);
		} else if (type == LF_BLOCK_TYPE_RDB) {
			g_autoptr(LfRdbBlock) rdb = NULL;

			rdb = lf_blocks_file_get_rdb(blocks, i, &error);
			if (rdb == NULL)
				g_error("%s: %s", name, error->message);
		} else if (type == LF_BLOCK_TYPE_RDI) {
			g_autoptr(GBytes) rdi = NULL;

			rdi = lf_blocks_file_get_rdi(blocks, i, &error);
			if (rdi == NULL)
				g_error("%s: %s", name, error->message);
		}
	}
	g_assert_cmpuint(counts[LF_BLOCK_TYPE_RMB], >, 0);
	g_assert_cmpuint(counts[LF_BLOCK_TYPE_RDB], >, 0);
	g_test_message("BLOCKS.BSA: %u RMB, %u RDB, %u RDI, %u other",
	               counts[LF_BLOCK_TYPE_RMB], counts[LF_BLOCK_TYPE_RDB],
	               counts[LF_BLOCK_TYPE_RDI], counts[LF_BLOCK_TYPE_UNKNOWN]);
}

static void
test_maps(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(GError) error = NULL;
	guint region;
	guint total;
	guint dungeons;
	guint r;
	guint l;

	if (require_arena2() == NULL)
		return;

	path = data_path("MAPS.BSA");
	maps = lf_maps_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_maps_file_get_region_count(maps), ==, 62);

	total = 0;
	dungeons = 0;
	for (region = 0; region < lf_maps_file_get_region_count(maps); region++) {
		g_autoptr(LfRegion) reg = NULL;
		guint i;

		reg = lf_maps_file_get_region(maps, region, &error);
		if (reg == NULL)
			g_error("region %u: %s", region, error->message);
		for (i = 0; i < lf_region_get_location_count(reg); i++) {
			g_autoptr(LfLocation) location = NULL;

			location = lf_maps_file_get_location(maps, region, i, &error);
			if (location == NULL)
				g_error("region %u location %u: %s", region, i, error->message);
			if (lf_location_has_dungeon(location))
				dungeons++;
			total++;
		}
	}
	g_assert_cmpuint(total, >, 10000);
	g_test_message("MAPS.BSA: %u locations, %u with dungeons", total, dungeons);

	/* well-known places */
	g_assert_true(lf_maps_file_find_location(maps, "Daggerfall", "Daggerfall", &r, &l, &error));
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, NULL, "Privateer's Hold", &r, &l, &error));
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, "Wayrest", "Wayrest", &r, &l, &error));
	g_assert_no_error(error);
}

static void
test_textures(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint frames;
	guint i;

	if (require_arena2() == NULL)
		return;

	names = list_files("TEXTURE.[0-9][0-9][0-9]");
	if (names->len == 0)
		names = list_files("TEXTURE.*");
	g_assert_cmpuint(names->len, >, 400);

	frames = 0;
	for (i = 0; i < names->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autoptr(LfTextureFile) tex = NULL;
		g_autoptr(GError) error = NULL;
		guint r;

		name = (const gchar *)g_ptr_array_index(names, i);
		path = g_build_filename(arena2, name, NULL);
		tex = lf_texture_file_new_from_file(path, &error);
		if (tex == NULL)
			g_error("%s: %s", name, error->message);
		for (r = 0; r < lf_texture_file_get_record_count(tex); r++) {
			guint f;

			for (f = 0; f < lf_texture_file_get_frame_count(tex, r); f++) {
				g_autoptr(LfIndexedImage) img = NULL;

				img = lf_texture_file_get_frame(tex, r, f, &error);
				if (img == NULL)
					g_error("%s record %u frame %u: %s", name, r, f, error->message);
				frames++;
			}
		}
	}
	g_test_message("%u texture archives, %u frames", names->len, frames);
}

static void
test_images(void)
{
	g_autoptr(GPtrArray) imgs = NULL;
	g_autoptr(GPtrArray) cifs = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	imgs = list_files("*.IMG");
	for (i = 0; i < imgs->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autoptr(LfImgFile) img = NULL;
		g_autoptr(LfIndexedImage) image = NULL;
		g_autoptr(GError) error = NULL;

		name = (const gchar *)g_ptr_array_index(imgs, i);
		if (!lf_img_file_is_filename_supported(name))
			continue;
		path = g_build_filename(arena2, name, NULL);
		img = lf_img_file_new_from_file(path, &error);
		if (img == NULL)
			g_error("%s: %s", name, error->message);
		image = lf_img_file_get_image(img);
		g_assert_nonnull(image);
	}

	cifs = list_files("*.CIF");
	g_ptr_array_extend_and_steal(cifs, list_files("*.RCI"));
	for (i = 0; i < cifs->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autoptr(LfCifRciFile) cif = NULL;
		g_autoptr(GError) error = NULL;
		guint r;

		name = (const gchar *)g_ptr_array_index(cifs, i);
		path = g_build_filename(arena2, name, NULL);
		cif = lf_cif_rci_file_new_from_file(path, &error);
		if (cif == NULL)
			g_error("%s: %s", name, error->message);
		for (r = 0; r < lf_cif_rci_file_get_record_count(cif); r++) {
			guint f;

			for (f = 0; f < lf_cif_rci_file_get_frame_count(cif, r); f++) {
				g_autoptr(LfIndexedImage) frame = NULL;

				frame = lf_cif_rci_file_get_frame(cif, r, f, &error);
				if (frame == NULL)
					g_error("%s record %u frame %u: %s", name, r, f, error->message);
			}
		}
	}
	g_test_message("%u IMG, %u CIF/RCI files", imgs->len, cifs->len);
}

static void
test_misc_files(void)
{
	g_autofree gchar *woods_path = NULL;
	g_autofree gchar *snd_path = NULL;
	g_autofree gchar *rsc_path = NULL;
	g_autofree gchar *flats_path = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfSndFile) snd = NULL;
	g_autoptr(LfTextRsc) rsc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) skies = NULL;
	g_autoptr(GPtrArray) fonts = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	woods_path = data_path("WOODS.WLD");
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_woods_file_get_width(woods), ==, 1000);
	g_assert_cmpuint(lf_woods_file_get_height(woods), ==, 500);

	snd_path = data_path("DAGGER.SND");
	snd = lf_snd_file_new_from_file(snd_path, &error);
	g_assert_no_error(error);
	for (i = 0; i < lf_snd_file_get_count(snd); i++) {
		g_autoptr(GBytes) samples = NULL;

		/* some SND slots are empty in the shipped data */
		samples = lf_snd_file_get_samples(snd, i, NULL);
		(void)samples;
	}

	rsc_path = data_path("TEXT.RSC");
	rsc = lf_text_rsc_new_from_file(rsc_path, &error);
	g_assert_no_error(error);
	for (i = 0; i < lf_text_rsc_get_record_count(rsc); i++) {
		g_autoptr(GPtrArray) tokens = NULL;

		tokens = lf_text_rsc_get_tokens(rsc, (guint)lf_text_rsc_index_to_id(rsc, i), &error);
		if (tokens == NULL)
			g_error("TEXT.RSC record %u: %s", i, error->message);
	}

	flats_path = data_path("FLATS.CFG");
	if (flats_path != NULL) {
		g_autoptr(LfFlatsFile) flats = NULL;

		flats = lf_flats_file_new_from_file(flats_path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_flats_file_get_count(flats), >, 0);
	}

	skies = list_files("SKY??.DAT");
	for (i = 0; i < skies->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfSkyFile) sky = NULL;
		guint r;

		path = g_build_filename(arena2, (const gchar *)g_ptr_array_index(skies, i), NULL);
		sky = lf_sky_file_new_from_file(path, &error);
		if (sky == NULL)
			g_error("%s: %s", (const gchar *)g_ptr_array_index(skies, i), error->message);
		for (r = 0; r < LF_SKY_RECORD_COUNT; r++) {
			g_autoptr(LfIndexedImage) frame = NULL;

			frame = lf_sky_file_get_frame(sky, r, 0, &error);
			if (frame == NULL)
				g_error("%s: %s", (const gchar *)g_ptr_array_index(skies, i), error->message);
		}
	}

	fonts = list_files("FONT????.FNT");
	for (i = 0; i < fonts->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfFntFile) fnt = NULL;

		path = g_build_filename(arena2, (const gchar *)g_ptr_array_index(fonts, i), NULL);
		fnt = lf_fnt_file_new_from_file(path, &error);
		if (fnt == NULL)
			g_error("%s: %s", (const gchar *)g_ptr_array_index(fonts, i), error->message);
	}
	g_test_message("%u skies, %u fonts", skies->len, fonts->len);
}

/* --- builders --- */

typedef struct {
	LfVfs        *vfs;
	LfHookBus    *hooks;
	LfAssets     *assets;
	LfBlocksFile *blocks;
	LfMapsFile   *maps;
} World;

static gboolean
world_open(World *w)
{
	g_autofree gchar *blocks_path = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autoptr(GError) error = NULL;

	if (require_arena2() == NULL)
		return FALSE;
	w->vfs = lf_vfs_new(arena2);
	w->hooks = lf_hook_bus_new();
	w->assets = lf_assets_new(w->vfs, w->hooks);
	blocks_path = data_path("BLOCKS.BSA");
	maps_path = data_path("MAPS.BSA");
	w->blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	w->maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	return TRUE;
}

static void
world_close(World *w)
{
	g_clear_object(&w->maps);
	g_clear_object(&w->blocks);
	g_clear_object(&w->assets);
	g_clear_object(&w->hooks);
	g_clear_object(&w->vfs);
}

/* builds a location's exterior or dungeon; returns the scene */
static LfScene *
build(
	World       *w,
	const gchar *region,
	const gchar *name,
	gboolean     dungeon
){
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfClimateSettings climate;
	LfBuildOptions options;
	LfScene *scene;
	guint r;
	guint l;

	g_assert_true(lf_maps_file_find_location(w->maps, region, name, &r, &l, &error));
	location = lf_maps_file_get_location(w->maps, r, l, &error);
	g_assert_no_error(error);
	lf_location_get_climate_settings(location, &climate);
	lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);

	scene = lf_scene_new(w->assets, w->hooks);
	if (dungeon) {
		if (!lf_dungeon_builder_build(scene, w->blocks, location, NULL, &options, &error))
			g_error("dungeon of %s: %s", name, error->message);
	} else if (!lf_location_builder_build(scene, w->blocks, location, &options, &error)) {
		g_error("%s: %s", name, error->message);
	}
	return scene;
}

static void
test_build_daggerfall(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;

	if (!world_open(&w))
		return;
	scene = build(&w, "Daggerfall", "Daggerfall", FALSE);
	g_assert_cmpuint(lf_scene_get_flat_count(scene), >, 100);
	g_assert_cmpuint(lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START), >=, 1);
	world_close(&w);
}

static void
test_build_privateers_hold(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;

	if (!world_open(&w))
		return;
	scene = build(&w, NULL, "Privateer's Hold", TRUE);
	g_assert_cmpuint(lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START), ==, 1);
	world_close(&w);
}

/*
 * ray_hits_triangles:
 * Brute-force Moller-Trumbore over a triangle soup (double-sided); the
 * nearest hit distance along the unit @dir, or -1 when nothing is hit
 * within @max_distance.
 */
static gfloat
ray_hits_triangles(
	LfCollisionGeometry *geometry,
	const gfloat        *origin,
	const gfloat        *dir,
	gfloat               max_distance
){
	const gfloat *v;
	guint n_floats;
	gfloat best;
	guint t;

	best = -1.0f;
	v = lf_collision_geometry_get_vertices(geometry, &n_floats);
	for (t = 0; v != NULL && t + 9 <= n_floats; t += 9) {
		gfloat e1[3];
		gfloat e2[3];
		gfloat p[3];
		gfloat q[3];
		gfloat s[3];
		gfloat det;
		gfloat u;
		gfloat w;
		gfloat d;
		guint k;

		for (k = 0; k < 3; k++) {
			e1[k] = v[t + 3 + k] - v[t + k];
			e2[k] = v[t + 6 + k] - v[t + k];
			s[k] = origin[k] - v[t + k];
		}
		p[0] = dir[1] * e2[2] - dir[2] * e2[1];
		p[1] = dir[2] * e2[0] - dir[0] * e2[2];
		p[2] = dir[0] * e2[1] - dir[1] * e2[0];
		det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
		if (fabsf(det) < 1e-9f)
			continue;
		u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
		if (u < 0.0f || u > 1.0f)
			continue;
		q[0] = s[1] * e1[2] - s[2] * e1[1];
		q[1] = s[2] * e1[0] - s[0] * e1[2];
		q[2] = s[0] * e1[1] - s[1] * e1[0];
		w = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) / det;
		if (w < 0.0f || u + w > 1.0f)
			continue;
		d = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
		if (d >= 0.0f && d <= max_distance && (best < 0.0f || d < best))
			best = d;
	}
	return best;
}

/* "kind:model:load-id:next" of every object, for comparing two builds */
static gchar *
describe_objects(LfScene *scene)
{
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		const LfSceneObjectAction *action;

		object = lf_scene_get_object(scene, i);
		action = lf_scene_object_get_action(object);
		g_string_append_printf(out, "%d:%u:%" G_GUINT64_FORMAT ":%" G_GUINT64_FORMAT "\n",
		                       (gint)lf_scene_object_get_kind(object),
		                       lf_scene_object_get_model_id(object),
		                       lf_scene_object_get_load_id(object),
		                       action != NULL ? action->next_load_id : 0);
	}
	return g_string_free(out, FALSE);
}

/*
 * test_privateers_hold_geometry:
 * The opening dungeon has collision, action objects and doors, an exit
 * door, action links that resolve inside the scene, ids that repeat
 * from build to build, and a floor under its start marker.
 */
static void
test_privateers_hold_geometry(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;
	g_autoptr(LfScene) again = NULL;
	g_autofree gchar *first_ids = NULL;
	g_autofree gchar *second_ids = NULL;
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat start[3];
	gfloat floor_distance;
	guint actions;
	guint doors;
	guint exits;
	guint links;
	guint i;

	if (!world_open(&w))
		return;
	scene = build(&w, NULL, "Privateer's Hold", TRUE);

	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(scene)), >, 1000);

	actions = 0;
	doors = 0;
	exits = 0;
	links = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		const LfSceneObjectAction *action;
		const LfSceneObjectStaticDoor *door;

		object = lf_scene_get_object(scene, i);
		action = lf_scene_object_get_action(object);
		door = lf_scene_object_get_static_door(object);
		if (lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_ACTION &&
		    lf_scene_object_get_model_id(object) != 0)
			actions++;
		if (lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR) {
			doors++;
			g_assert_nonnull(lf_scene_object_get_door(object));
			g_assert_nonnull(lf_scene_object_get_collision(object));
		}
		if (door != NULL && door->type == LF_STATIC_DOOR_TYPE_DUNGEON_EXIT)
			exits++;
		if (action != NULL && action->next_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE) {
			g_assert_nonnull(lf_scene_find_object(scene, action->next_load_id));
			links++;
		}
	}
	g_test_message("Privateer's Hold: %u triangles, %u objects, %u action models, "
	               "%u action doors, %u exit doors, %u links",
	               lf_collision_geometry_get_triangle_count(lf_scene_get_collision_geometry(scene)),
	               lf_scene_get_object_count(scene), actions, doors, exits, links);
	g_assert_cmpuint(actions + doors, >, 0);
	g_assert_cmpuint(doors, >, 0);
	g_assert_cmpuint(exits, >=, 1);

	/* the floor is right below the start marker (an eye-level point) */
	g_assert_true(lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, start));
	floor_distance = ray_hits_triangles(lf_scene_get_collision_geometry(scene), start, down,
	                                    10.0f);
	g_test_message("start marker %.2f above the floor", (gdouble)floor_distance);
	g_assert_cmpfloat(floor_distance, >, 0.0f);
	g_assert_cmpfloat(floor_distance, <, 5.0f);

	/* load ids are a function of the data, not of the build */
	again = build(&w, NULL, "Privateer's Hold", TRUE);
	first_ids = describe_objects(scene);
	second_ids = describe_objects(again);
	g_assert_cmpstr(first_ids, ==, second_ids);
	world_close(&w);
}

/* the city of Daggerfall: building doors carry their building keys */
static void
test_daggerfall_doors(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;
	guint keyed;
	guint i;

	if (!world_open(&w))
		return;
	scene = build(&w, "Daggerfall", "Daggerfall", FALSE);
	g_assert_cmpuint(lf_collision_geometry_get_triangle_count(
	                     lf_scene_get_collision_geometry(scene)), >, 1000);

	keyed = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		const LfBuildingKey *key;

		object = lf_scene_get_object(scene, i);
		key = lf_scene_object_get_building(object);
		if (key == NULL)
			continue;
		g_assert_cmpint(lf_scene_object_get_kind(object), ==, LF_SCENE_OBJECT_KIND_STATIC_DOOR);
		g_assert_true(lf_scene_find_building_door(scene, key, FALSE) == object);
		keyed++;
	}
	g_test_message("Daggerfall: %u building doors", keyed);
	g_assert_cmpuint(keyed, >, 50);
	world_close(&w);
}

/*
 * test_world_opening:
 * LfWorld walks the M2 opening on real data: a new game in Privateer's
 * Hold (start marker), out of the dungeon onto the exterior at the
 * Hold's map pixel, then into and out of a building of Daggerfall.
 */
static void
test_world_opening(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfWoodsFile) woods = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfLocation) hold = NULL;
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *woods_path = NULL;
	const LfLocationSummary *summary;
	LfArrivalPoint arrival;
	gboolean entered;
	gint x;
	gint y;
	guint r;
	guint l;
	guint record;

	if (!world_open(&w))
		return;
	woods_path = data_path("WOODS.WLD");
	woods = lf_woods_file_new_from_file(woods_path, &error);
	g_assert_no_error(error);
	config = lf_config_new();
	g_object_set(config, "world-view-distance", 1, NULL);
	clock = lf_world_time_new();
	world = lf_world_new(config, w.hooks, w.assets, w.maps, w.blocks, woods, clock);

	g_assert_true(lf_maps_file_find_location(w.maps, NULL, "Privateer's Hold", &r, &l, &error));
	hold = lf_maps_file_get_location(w.maps, r, l, &error);
	g_assert_no_error(error);
	summary = lf_location_get_summary(hold);

	/* new game: the start marker, facing north */
	g_assert_true(lf_world_enter_dungeon(world, hold, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	g_assert_cmpfloat(arrival.yaw, ==, 180.0f);

	/* out at the Hold's pixel, the exterior loaded around it */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);
	g_assert_true(lf_world_get_map_pixel(world, &x, &y));
	g_assert_cmpint(x, ==, summary->map_pixel_x);
	g_assert_cmpint(y, ==, summary->map_pixel_y);
	g_assert_cmpuint(lf_overworld_get_loaded_count(lf_world_get_overworld(world)), ==, 9);

	/* Daggerfall: the first building of block (0, 0) with an interior */
	g_assert_true(lf_maps_file_find_location(w.maps, "Daggerfall", "Daggerfall", &r, &l, &error));
	city = lf_maps_file_get_location(w.maps, r, l, &error);
	g_assert_no_error(error);
	summary = lf_location_get_summary(city);
	g_assert_true(lf_world_teleport_map_pixel(world, summary->map_pixel_x, summary->map_pixel_y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);

	entered = FALSE;
	for (record = 0; record < LF_RMB_MAX_SUBRECORDS && !entered; record++) {
		entered = lf_world_enter_building(world, city, 0, 0, record, -1, &error);
		g_clear_error(&error);
	}
	g_assert_true(entered);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_EXTERIOR);

	world_close(&w);
}

/* every 25th location with a dungeon, and every 25th exterior, builds */
static void
test_build_sample(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	guint region;
	guint built;
	guint seen;

	if (!world_open(&w))
		return;

	built = 0;
	seen = 0;
	for (region = 0; region < lf_maps_file_get_region_count(w.maps); region++) {
		g_autoptr(LfRegion) reg = NULL;
		g_autoptr(GError) error = NULL;
		guint i;

		reg = lf_maps_file_get_region(w.maps, region, &error);
		g_assert_no_error(error);
		for (i = 0; i < lf_region_get_location_count(reg); i++) {
			g_autoptr(LfLocation) location = NULL;
			g_autoptr(LfScene) outside = NULL;
			LfClimateSettings climate;
			LfBuildOptions options;

			if (seen++ % 25 != 0)
				continue;
			location = lf_maps_file_get_location(w.maps, region, i, &error);
			g_assert_no_error(error);
			lf_location_get_climate_settings(location, &climate);
			lf_build_options_from_climate(&options, &climate, LF_CLIMATE_SEASON_SUMMER);

			outside = lf_scene_new(w.assets, w.hooks);
			if (!lf_location_builder_build(outside, w.blocks, location, &options, &error))
				g_error("%s (%s): %s", lf_location_get_name(location),
				        lf_location_get_region_name(location), error->message);
			if (lf_location_has_dungeon(location)) {
				g_autoptr(LfScene) inside = NULL;

				inside = lf_scene_new(w.assets, w.hooks);
				if (!lf_dungeon_builder_build(inside, w.blocks, location, NULL, &options, &error))
					g_error("dungeon of %s (%s): %s", lf_location_get_name(location),
					        lf_location_get_region_name(location), error->message);
			}
			built++;
		}
	}
	g_test_message("%u sampled locations built", built);
	world_close(&w);
}

/* the binary end to end: --no-window views of every kind */
static void
test_binary_views(void)
{
	static const gchar * const views[][4] = {
		{ "--location", "Daggerfall", NULL, NULL },
		{ "--dungeon", "Privateer's Hold", NULL, NULL },
		{ "--location", "Daggerfall", "--building", "0" },
		{ "--overworld", "--location", "Daggerfall", NULL }
	};
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autofree gchar *binary = NULL;
	guint v;

	if (require_arena2() == NULL)
		return;

	self = g_file_read_link("/proc/self/exe", NULL);
	g_assert_nonnull(self);
	tests_dir = g_path_get_dirname(self);   /* .../tests/arena2 */
	out_dir = g_path_get_dirname(tests_dir);
	binary = g_build_filename(out_dir, "..", "librefall", NULL);

	for (v = 0; v < G_N_ELEMENTS(views); v++) {
		g_autoptr(GPtrArray) argv = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *out = NULL;
		g_autofree gchar *err = NULL;
		g_auto(GStrv) env = NULL;
		gint status;
		guint a;

		argv = g_ptr_array_new();
		g_ptr_array_add(argv, binary);
		g_ptr_array_add(argv, (gpointer)"--no-c-config");
		g_ptr_array_add(argv, (gpointer)"--no-yaml-config");
		g_ptr_array_add(argv, (gpointer)"--no-mods");
		g_ptr_array_add(argv, (gpointer)"--no-window");
		for (a = 0; a < 4 && views[v][a] != NULL; a++)
			g_ptr_array_add(argv, (gpointer)views[v][a]);
		g_ptr_array_add(argv, NULL);

		env = g_get_environ();
		env = g_environ_setenv(env, LF_INSTALL_ENV, arena2, TRUE);
		g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, env, G_SPAWN_DEFAULT,
		                           NULL, NULL, &out, &err, &status, &error));
		g_assert_no_error(error);
		if (!g_spawn_check_wait_status(status, NULL))
			g_error("librefall %s %s failed:\n%s", views[v][0],
			        views[v][1] != NULL ? views[v][1] : "", err);
		g_test_message("%s", out);
	}
}

/* --- session and new game (U2.6) --- */

/*
 * The default new game: a session opens the real archives, the start
 * cell 109,158 resolves to Privateer's Hold, which has a dungeon, so
 * the start rule picks the dungeon; with the world's transitions in
 * place the game starts there at the start marker.
 */
static void
test_session_new_game(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	gfloat feet[3];
	gint x;
	gint y;

	if (require_arena2() == NULL)
		return;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(session);

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_resolve_start(lf_world_get_maps(lf_session_get_world(session)),
	                                        options, &x, &y, &location, &error));
	g_assert_no_error(error);
	g_assert_cmpint(x, ==, LF_NEW_GAME_DEFAULT_CELL_X);
	g_assert_cmpint(y, ==, LF_NEW_GAME_DEFAULT_CELL_Y);
	g_assert_nonnull(location);
	g_assert_cmpstr(lf_location_get_name(location), ==, "Privateer's Hold");
	g_assert_cmpint(lf_new_game_get_start_space(location, TRUE), ==, LF_SPACE_DUNGEON);

	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_world_get_arrival(lf_session_get_world(session), &arrival));
	lf_session_get_player_position(session, feet);
	g_assert_cmpmem(feet, sizeof(feet), arrival.position, sizeof(arrival.position));
	g_assert_cmpstr(lf_session_get_pending_quests(session)[0], ==, "_TUTOR__");

	/* a second of headless play stays in the dungeon */
	g_assert_true(lf_session_run_headless(session, 60, &error));
	g_assert_cmpuint(lf_session_get_tick_count(session), ==, 60);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
}

/* --- UI (U2.7): the classic skin's fonts and HUD art --- */

static void
test_ui_classic_skin(void)
{
	static const struct {
		const gchar *source;
		guint        width;
		guint        height;
	} art[] = {
		{ "classic:COMPASS.IMG", 322, 14 },
		{ "classic:COMPBOX.IMG", 69, 17 },
		{ "classic:MAIN03I0.IMG", 4, 32 },
		{ "classic:MAIN04I0.IMG", 4, 32 },
		{ "classic:MAIN05I0.IMG", 4, 32 },
		{ "classic:COMPASS.IMG#129,0,64,14", 64, 14 }
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(GBytes) text_bytes = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	LfUiSkinClassic *classic;
	guint fonts_with_glyphs;
	guint i;
	gfloat w;
	gfloat h;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(skin);

	/* FONT0000.FNT .. FONT0004.FNT all load and measure */
	g_assert_true(lf_ui_skin_load(skin, assets, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_ui_skin_classic_get_font_count(classic), ==, 5);
	fonts_with_glyphs = 0;
	for (i = 0; i < 5; i++) {
		g_autofree gchar *id = g_strdup_printf("FONT%04u.FNT", i);
		LfFntFile *fnt;

		fnt = lf_ui_skin_classic_get_font(classic, id);
		g_assert_nonnull(fnt);
		g_assert_true(lf_ui_skin_measure_text(skin, id, "Privateer's Hold", &w, &h));
		g_assert_cmpfloat(h, ==, (gfloat)lf_fnt_file_get_fixed_height(fnt));
		if (w > 0.0f)
			fonts_with_glyphs++;
		g_test_message("%s: %ux%u, \"Privateer's Hold\" %.0fx%.0f", id,
		               lf_fnt_file_get_fixed_width(fnt), lf_fnt_file_get_fixed_height(fnt), w, h);
	}
	g_assert_cmpuint(fonts_with_glyphs, ==, 5);
	g_assert_cmpuint(lf_fnt_file_get_fixed_height(lf_ui_skin_classic_get_font(classic, NULL)), ==, 7);

	/* the HUD art decodes at the sizes the HUD lays out */
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		guint width;
		guint height;

		if (!lf_ui_skin_classic_get_image_size(classic, art[i].source, &width, &height, &error))
			g_error("%s: %s", art[i].source, error->message);
		g_assert_cmpuint(width, ==, art[i].width);
		g_assert_cmpuint(height, ==, art[i].height);
	}

	/* TEXT.RSC records become HUD lines (contents are not checked) */
	text_bytes = lf_vfs_map_arena2(vfs, "TEXT.RSC", &error);
	g_assert_no_error(error);
	text = lf_text_rsc_new_from_bytes(text_bytes, &error);
	g_assert_no_error(error);
	for (i = 0; i < lf_text_rsc_get_record_count(text); i++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_auto(GStrv) lines = NULL;

		tokens = lf_text_rsc_get_tokens(text, (guint)lf_text_rsc_index_to_id(text, i), NULL);
		if (tokens == NULL)
			continue;
		lines = lf_ui_hud_format_text_tokens(tokens, NULL);
		g_assert_nonnull(lines);
	}
}

/* --- chargen, faction, book and magic tables (counts and structure only) --- */

static void
test_biog_files(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint answers;
	guint effects;
	guint bad_effects;
	guint unknown;
	guint i;

	if (require_arena2() == NULL)
		return;

	names = list_files("BIOG??T0.TXT");
	g_assert_cmpuint(names->len, ==, 18);
	answers = 0;
	effects = 0;
	bad_effects = 0;
	unknown = 0;
	for (i = 0; i < names->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfBiogFile) biog = NULL;
		g_autoptr(GError) error = NULL;
		guint q;

		path = g_build_filename(arena2, (const gchar *)g_ptr_array_index(names, i), NULL);
		biog = lf_biog_file_new_from_file(path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_biog_file_get_question_count(biog), ==, LF_BIOG_QUESTION_COUNT);
		for (q = 0; q < LF_BIOG_QUESTION_COUNT; q++) {
			guint a;

			g_assert_cmpstr(lf_biog_file_get_question_line(biog, q, 0), !=, "");
			g_assert_cmpuint(lf_biog_file_get_answer_count(biog, q), >=, 2);
			for (a = 0; a < lf_biog_file_get_answer_count(biog, q); a++) {
				const gchar * const *list;
				guint e;

				answers++;
				list = lf_biog_file_get_answer_effects(biog, q, a);
				for (e = 0; list[e] != NULL; e++) {
					g_autoptr(LfBiogEffect) effect = NULL;
					g_autoptr(GError) effect_error = NULL;

					effects++;
					effect = lf_biog_effect_parse(list[e], &effect_error);
					if (effect == NULL) {
						/* DFU logs these and skips them too */
						g_assert_error(effect_error, LF_ERROR, LF_ERROR_INVALID_DATA);
						g_test_message("%s: %s", (const gchar *)g_ptr_array_index(names, i),
						               effect_error->message);
						bad_effects++;
					} else if (effect->kind == LF_BIOG_EFFECT_UNKNOWN) {
						unknown++;
					}
				}
			}
		}
	}
	g_test_message("BIOG: %u files, %u answers, %u effects (%u malformed, %u unknown)",
	               names->len, answers, effects, bad_effects, unknown);
	/* the shipped data has a single malformed skill line ("2 + 3") */
	g_assert_cmpuint(bad_effects, <=, 1);
}

static void
test_classes_dat(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfClassesDat) classes = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	path = data_path("CLASSES.DAT");
	classes = lf_classes_dat_new_from_file(path, &error);
	g_assert_no_error(error);
	for (i = 0; i < LF_CLASSES_DAT_RESULT_COUNT; i++) {
		guint w;
		guint r;
		guint m;
		gint cls;

		/* every tally covers the ten answers and selects a classic class */
		g_assert_true(lf_classes_dat_get_result(classes, i, &w, &r, &m));
		g_assert_cmpuint(w + r + m, ==, 10);
		cls = lf_classes_dat_find_class(classes, w, r, m);
		g_assert_cmpint(cls, >=, 0);
		g_assert_cmpint(cls, <=, 17);
	}
}

static void
test_namegen(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfNamegenFile) namegen = NULL;
	g_autoptr(GError) error = NULL;
	guint total;
	guint b;

	if (require_arena2() == NULL)
		return;

	path = data_path("NAMEGEN.DAT");
	namegen = lf_namegen_file_new_from_file(path, &error);
	g_assert_no_error(error);
	total = 0;
	for (b = 0; b < LF_NAME_BANK_COUNT; b++) {
		guint sets;
		guint s;

		sets = lf_namegen_file_get_set_count(namegen, (LfNameBank)b);
		g_assert_cmpuint(sets, >=, 3);
		for (s = 0; s < sets; s++) {
			const gchar * const *parts;
			guint p;

			g_assert_cmpuint(lf_namegen_file_get_part_count(namegen, (LfNameBank)b, s), >, 0);
			parts = lf_namegen_file_get_parts(namegen, (LfNameBank)b, s);
			for (p = 0; parts[p] != NULL; p++)
				total++;
		}
	}
	g_test_message("NAMEGEN.DAT: %u parts in %d banks", total, LF_NAME_BANK_COUNT);
}

static void
test_faction_txt(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfFactionFile) factions = NULL;
	g_autoptr(GError) error = NULL;
	guint roots;
	guint resolved;
	guint i;

	if (require_arena2() == NULL)
		return;

	path = data_path("FACTION.TXT");
	factions = lf_faction_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_faction_file_get_count(factions), >, 300);

	roots = 0;
	resolved = 0;
	for (i = 0; i < lf_faction_file_get_count(factions); i++) {
		const LfFactionData *f;

		f = lf_faction_file_get_faction(factions, i);
		g_assert_nonnull(f->name);
		if (f->parent == 0)
			roots++;
		else
			g_assert_nonnull(lf_faction_file_lookup(factions, f->parent));
		if (f->id >= LF_FACTION_FIRST_RESOLVED_ID)
			resolved++;
	}
	g_test_message("FACTION.TXT: %u factions, %u roots, %u renumbered duplicates",
	               lf_faction_file_get_count(factions), roots, resolved);
	g_assert_cmpuint(roots, >, 0);
}

/*
 * RUMOR.DAT belongs to classic save games (SAVEn/RUMOR.DAT next to
 * ARENA2); a fresh install has none, so this usually skips.
 */
static void
test_rumor_dat(void)
{
	g_autoptr(GPtrArray) found = NULL;
	g_autoptr(GDir) dir = NULL;
	g_autofree gchar *dagger = NULL;
	gchar *direct;
	const gchar *entry;
	guint i;

	if (require_arena2() == NULL)
		return;

	found = g_ptr_array_new_with_free_func(g_free);
	direct = data_path("RUMOR.DAT");
	if (direct != NULL)
		g_ptr_array_add(found, direct);
	dagger = g_path_get_dirname(arena2);
	dir = g_dir_open(dagger, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *save = NULL;
		gchar *rumor;

		if (g_ascii_strncasecmp(entry, "SAVE", 4) != 0)
			continue;
		save = g_build_filename(dagger, entry, NULL);
		rumor = lf_fs_find_child_ci(save, "RUMOR.DAT");
		if (rumor != NULL)
			g_ptr_array_add(found, rumor);
	}
	if (found->len == 0) {
		g_test_skip("no RUMOR.DAT (it only exists in classic save games)");
		return;
	}

	for (i = 0; i < found->len; i++) {
		g_autoptr(LfRumorFile) rumors = NULL;
		g_autoptr(GError) error = NULL;

		rumors = lf_rumor_file_new_from_file((const gchar *)g_ptr_array_index(found, i), &error);
		g_assert_no_error(error);
		g_test_message("%s: %u rumors", (const gchar *)g_ptr_array_index(found, i),
		               lf_rumor_file_get_count(rumors));
	}
}

static void
test_books(void)
{
	g_autofree gchar *books = NULL;
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;
	guint count;
	guint pages;
	guint naughty;

	if (require_arena2() == NULL)
		return;

	books = data_path("BOOKS");
	g_assert_nonnull(books);
	dir = g_dir_open(books, 0, NULL);
	g_assert_nonnull(dir);
	count = 0;
	pages = 0;
	naughty = 0;
	while ((entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfBookFile) book = NULL;
		g_autoptr(GError) error = NULL;
		guint p;

		if (g_ascii_strncasecmp(entry, "BOK", 3) != 0)
			continue;
		path = g_build_filename(books, entry, NULL);
		book = lf_book_file_new_from_file(path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_book_file_get_page_count(book), >, 0);
		g_assert_cmpuint(lf_book_file_get_price(book), >=, 300);
		g_assert_cmpuint(lf_book_file_get_price(book), <=, 800);
		for (p = 0; p < lf_book_file_get_page_count(book); p++) {
			g_autoptr(GPtrArray) tokens = NULL;

			tokens = lf_book_file_get_page_tokens(book, p, &error);
			g_assert_no_error(error);
		}
		count++;
		pages += lf_book_file_get_page_count(book);
		if (lf_book_file_is_naughty(book))
			naughty++;
	}
	g_test_message("BOOKS: %u books, %u pages, %u naughty", count, pages, naughty);
	g_assert_cmpuint(count, >, 80);
}

static void
test_spells_std(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	path = lf_spells_std_find(arena2);
	if (path == NULL) {
		g_test_skip("SPELLS.STD is absent from this install (ARENA2 and DAGGER probed)");
		return;
	}
	spells = lf_spells_std_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_spells_std_get_count(spells), >, 0);
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *s;

		s = lf_spells_std_get_record(spells, i);
		g_assert_true(lf_spell_record_has_effects(s));
		g_assert_cmpstr(s->name, !=, "");
		g_assert_cmpuint(s->element, <=, 4);
	}
	g_test_message("%s: %u spells", path, lf_spells_std_get_count(spells));
}

static void
test_magic_def(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(GError) error = NULL;
	guint artifacts;
	guint i;

	if (require_arena2() == NULL)
		return;

	path = data_path("MAGIC.DEF");
	magic = lf_magic_def_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_magic_def_get_count(magic), >, 0);
	artifacts = 0;
	for (i = 0; i < lf_magic_def_get_count(magic); i++) {
		const LfMagicItemTemplate *t;

		t = lf_magic_def_get_template(magic, i);
		g_assert_cmpuint(t->type, <=, LF_MAGIC_ITEM_TYPE_ARTIFACT_CLASS2);
		g_assert_cmpstr(t->name, !=, "");
		if (t->type != LF_MAGIC_ITEM_TYPE_REGULAR)
			artifacts++;
	}
	g_test_message("MAGIC.DEF: %u templates, %u artifacts", lf_magic_def_get_count(magic), artifacts);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	g_test_init(&argc, &argv, NULL);

	/* resolved before the tests: env var first, then autodetection */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	g_test_add_func("/arena2/install", test_install_valid);
	g_test_add_func("/arena2/bsa", test_bsa_archives);
	g_test_add_func("/arena2/arch3d", test_arch3d_models);
	g_test_add_func("/arena2/physics/models", test_physics_models);
	g_test_add_func("/arena2/blocks", test_blocks);
	g_test_add_func("/arena2/maps", test_maps);
	g_test_add_func("/arena2/textures", test_textures);
	g_test_add_func("/arena2/images", test_images);
	g_test_add_func("/arena2/misc", test_misc_files);
	g_test_add_func("/arena2/tables/biog", test_biog_files);
	g_test_add_func("/arena2/tables/classes", test_classes_dat);
	g_test_add_func("/arena2/tables/namegen", test_namegen);
	g_test_add_func("/arena2/tables/faction", test_faction_txt);
	g_test_add_func("/arena2/tables/rumor", test_rumor_dat);
	g_test_add_func("/arena2/tables/books", test_books);
	g_test_add_func("/arena2/tables/spells", test_spells_std);
	g_test_add_func("/arena2/tables/magic", test_magic_def);
	g_test_add_func("/arena2/build/daggerfall", test_build_daggerfall);
	g_test_add_func("/arena2/build/privateers-hold", test_build_privateers_hold);
	g_test_add_func("/arena2/build/sample", test_build_sample);
	g_test_add_func("/arena2/geometry/privateers-hold", test_privateers_hold_geometry);
	g_test_add_func("/arena2/geometry/daggerfall-doors", test_daggerfall_doors);
	g_test_add_func("/arena2/world/opening", test_world_opening);
	g_test_add_func("/arena2/binary/views", test_binary_views);
	g_test_add_func("/arena2/session/new-game", test_session_new_game);
	g_test_add_func("/arena2/ui/classic-skin", test_ui_classic_skin);

	return g_test_run();
}
