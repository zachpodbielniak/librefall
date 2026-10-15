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
	g_test_add_func("/arena2/build/daggerfall", test_build_daggerfall);
	g_test_add_func("/arena2/build/privateers-hold", test_build_privateers_hold);
	g_test_add_func("/arena2/build/sample", test_build_sample);
	g_test_add_func("/arena2/binary/views", test_binary_views);

	return g_test_run();
}
