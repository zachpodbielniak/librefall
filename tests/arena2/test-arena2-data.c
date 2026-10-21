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
#include "formats/lf-items-file-private.h"
#include "combat/lf-combat-private.h"
#include "combat/lf-casting-private.h"
#include "ui/windows/chargen/lf-chargen-private.h"
#include "media/lf-video-player-private.h"
#include "magic/effects/lf-effects-c-private.h"
#include "items/lf-magic-items-private.h"
#include "entity/lf-npc-private.h"
#include "talk/lf-talk-private.h"
#include "economy/lf-economy-private.h"
#include "items/lf-items-private.h"

#include <libregnum.h>
#include <yaml-glib.h>
#include <glib/gstdio.h>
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

/* --- media: VID, FLC, MIDI.BSA --- */

/* frames decoded per VID; covers several key/delta cycles cheaply */
#define MEDIA_VID_FRAMES (48)

static guint32
pixels_hash(LfIndexedImage *image)
{
	const guint8 *px;
	gsize n;
	gsize i;
	guint32 h;

	px = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), &n);
	h = 2166136261u;
	for (i = 0; i < n; i++)
		h = (h ^ px[i]) * 16777619u;
	return h;
}

/*
 * test_media_vid:
 * Every VID opens (the whole stream is validated), has the header's
 * frame count and Daggerfall's frame sizes, and its first frames hash
 * the same decoded forwards and decoded backwards (which replays the
 * stream from the start for every frame).
 */
static void
test_media_vid(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	names = list_files("*.VID");
	g_assert_cmpuint(names->len, >=, 17);
	for (i = 0; i < names->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autoptr(LfVidFile) vid = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) audio = NULL;
		guint32 hashes[MEDIA_VID_FRAMES];
		guint n;
		guint f;
		gboolean drawn;

		name = (const gchar *)g_ptr_array_index(names, i);
		path = g_build_filename(arena2, name, NULL);
		vid = lf_vid_file_new_from_file(path, &error);
		if (vid == NULL)
			g_error("%s: %s", name, error->message);

		g_assert_cmpuint(lf_vid_file_get_frame_count(vid), ==,
		                 lf_vid_file_get_header_frame_count(vid));
		g_assert_true(lf_vid_file_get_width(vid) == 320 || lf_vid_file_get_width(vid) == 256);
		g_assert_cmpuint(lf_vid_file_get_height(vid), ==, 200);
		audio = lf_vid_file_get_audio(vid);
		g_assert_cmpuint(g_bytes_get_size(audio), >, 0);
		g_assert_cmpfloat(lf_vid_file_get_duration(vid), >, 1.0);

		n = MIN(lf_vid_file_get_frame_count(vid), MEDIA_VID_FRAMES);
		drawn = FALSE;
		for (f = 0; f < n; f++) {
			g_autoptr(LfIndexedImage) image = NULL;
			const guint8 *px;
			gsize size;
			gsize p;

			image = lf_vid_file_decode_frame(vid, f, &error);
			if (image == NULL)
				g_error("%s frame %u: %s", name, f, error->message);
			hashes[f] = pixels_hash(image);
			px = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), &size);
			for (p = 0; p < size && !drawn; p++)
				drawn = px[p] != 0;
		}
		g_assert_true(drawn);
		for (f = n; f-- > 0;) {
			g_autoptr(LfIndexedImage) image = NULL;

			image = lf_vid_file_decode_frame(vid, f, &error);
			g_assert_no_error(error);
			if (pixels_hash(image) != hashes[f])
				g_error("%s frame %u: hash differs between decodes", name, f);
		}
		g_test_message("%s: %ux%u, %u frames, %.2f s, %" G_GSIZE_FORMAT " samples",
		               name, lf_vid_file_get_width(vid), lf_vid_file_get_height(vid),
		               lf_vid_file_get_frame_count(vid), lf_vid_file_get_duration(vid),
		               g_bytes_get_size(audio));
	}
}

/*
 * test_media_flc:
 * Every Daedra FLC decodes completely, frame hashes are stable across
 * a rewind, and the ring frame turns the last frame back into frame 0
 * (which only holds when every delta chunk decodes correctly).
 */
static void
test_media_flc(void)
{
	g_autoptr(GPtrArray) names = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;

	names = list_files("*.FLC");
	g_assert_cmpuint(names->len, ==, 16);
	for (i = 0; i < names->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autoptr(LfFlcFile) flc = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GArray) hashes = NULL;
		guint frames;
		guint f;

		name = (const gchar *)g_ptr_array_index(names, i);
		path = g_build_filename(arena2, name, NULL);
		flc = lf_flc_file_new_from_file(path, &error);
		if (flc == NULL)
			g_error("%s: %s", name, error->message);
		g_assert_cmpuint(lf_flc_file_get_width(flc), ==, 320);
		g_assert_cmpuint(lf_flc_file_get_height(flc), ==, 200);
		g_assert_true(lf_flc_file_has_ring_frame(flc));

		frames = lf_flc_file_get_frame_count(flc);
		hashes = g_array_new(FALSE, FALSE, sizeof(guint32));
		for (f = 0; f <= frames; f++) {
			g_autoptr(LfIndexedImage) image = NULL;
			guint32 h;

			image = lf_flc_file_decode_frame(flc, f, &error);
			if (image == NULL)
				g_error("%s frame %u: %s", name, f, error->message);
			h = pixels_hash(image);
			g_array_append_val(hashes, h);
		}
		if (g_array_index(hashes, guint32, frames) != g_array_index(hashes, guint32, 0))
			g_error("%s: ring frame does not reproduce frame 0", name);

		for (f = 0; f < frames; f++) {
			g_autoptr(LfIndexedImage) image = NULL;

			image = lf_flc_file_decode_frame(flc, f, &error);
			g_assert_no_error(error);
			if (pixels_hash(image) != g_array_index(hashes, guint32, f))
				g_error("%s frame %u: hash differs between decodes", name, f);
		}
		g_test_message("%s: %u frames, %.3f s per frame", name, frames,
		               lf_flc_file_get_frame_delay(flc));
	}
}

/*
 * test_media_midi:
 * Every MIDI.BSA song converts to an SMF that re-parses strictly, has
 * one track per HMI track plus the conductor, keeps every note, leaves
 * none hanging and carries its loop as markers.  Note totals per
 * channel are logged.
 */
static void
test_media_midi(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMidiBsa) midi = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) names = NULL;
	guint channel_notes[16];
	guint total;
	guint loops;
	guint i;
	guint ch;

	if (require_arena2() == NULL)
		return;

	path = data_path("MIDI.BSA");
	midi = lf_midi_bsa_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_midi_bsa_get_count(midi), ==, 131);

	names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	memset(channel_notes, 0, sizeof(channel_notes));
	total = 0;
	loops = 0;
	for (i = 0; i < lf_midi_bsa_get_count(midi); i++) {
		g_autoptr(LfHmiFile) hmi = NULL;
		g_autoptr(GBytes) smf = NULL;
		g_autoptr(LfSmfInfo) info = NULL;
		gchar *song;
		const gchar *record;

		record = lf_midi_bsa_get_record_name(midi, i);
		song = lf_midi_bsa_get_song_name(midi, i);
		g_assert_true(g_hash_table_add(names, song));
		g_assert_cmpint(lf_midi_bsa_find_song(midi, song), ==, (gint)i);

		hmi = lf_midi_bsa_get_hmi(midi, i, &error);
		if (hmi == NULL)
			g_error("%s: %s", record, error->message);
		g_assert_cmpuint(lf_hmi_file_get_ticks_per_second(hmi), ==, 120);

		smf = lf_hmi_file_to_smf(hmi);
		info = lf_smf_info_new_from_bytes(smf, &error);
		if (info == NULL)
			g_error("%s: converted SMF does not parse: %s", record, error->message);
		g_assert_cmpuint(lf_smf_info_get_format(info), ==, 1);
		g_assert_cmpuint(lf_smf_info_get_track_count(info), ==,
		                 lf_hmi_file_get_track_count(hmi) + 1);
		g_assert_cmpuint(lf_smf_info_get_division(info), ==, LF_HMI_SMF_DIVISION);
		g_assert_cmpuint(lf_smf_info_get_note_count(info, -1), ==,
		                 lf_hmi_file_get_note_count(hmi));
		g_assert_cmpuint(lf_smf_info_get_note_count(info, -1), >, 0);
		g_assert_cmpuint(lf_smf_info_get_hanging_note_count(info), ==, 0);
		g_assert_cmpuint(lf_smf_info_get_length(info), ==, lf_hmi_file_get_length(hmi));
		g_assert_cmpfloat_with_epsilon(lf_smf_info_get_duration(info),
		                               lf_hmi_file_get_duration(hmi), 1e-6);
		g_assert_cmpfloat(lf_smf_info_get_duration(info), >, 5.0);
		g_assert_cmpuint(lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER), ==,
		                 lf_hmi_file_get_loop_start(hmi) >= 0 ? 1 : 0);
		g_assert_cmpuint(lf_smf_info_get_marker_count(info, LF_HMI_LOOP_END_MARKER), ==,
		                 lf_hmi_file_get_loop_end(hmi) >= 0 ? 1 : 0);
		if (lf_hmi_file_get_loop_start(hmi) >= 0)
			loops++;

		for (ch = 0; ch < 16; ch++)
			channel_notes[ch] += lf_smf_info_get_note_count(info, (gint)ch);
		total += lf_smf_info_get_note_count(info, -1);
	}

	g_test_message("MIDI.BSA: %u songs (%u looping), %u notes",
	               lf_midi_bsa_get_count(midi), loops, total);
	for (ch = 0; ch < 16; ch++) {
		if (channel_notes[ch] > 0)
			g_test_message("  channel %2u: %u notes", ch + 1, channel_notes[ch]);
	}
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
		g_ptr_array_add(argv, (gpointer)"--no-sound");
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
	/* the queued quests run on the user's QBN/QRC (M6 contract) */
	g_assert_null(lf_session_get_pending_quests(session)[0]);
	g_assert_cmpuint(lf_quest_machine_find_quest(lf_session_get_quest_machine(session), "_TUTOR__"), >, 0);
	g_assert_cmpuint(lf_quest_machine_find_quest(lf_session_get_quest_machine(session), "_BRISIEN"), >, 0);

	/* a second of headless play stays in the dungeon */
	g_assert_true(lf_session_run_headless(session, 60, &error));
	g_assert_cmpuint(lf_session_get_tick_count(session), ==, 60);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
}

/* --- M6 talk (U6.4): TEXT.RSC records, macros, a conversation --- */

/*
 * The records the talk system reads exist in the user's TEXT.RSC and
 * expand without leaving a macro of the global table behind; a
 * conversation with a person in Privateer's Hold greets, lists topics
 * and answers "where am I" and "any news" (contents are not checked:
 * no Bethesda text in the repository).
 */
static void
test_talk_records(void)
{
	static const guint required[] = {
		10, 11, 200, 1400, 1401, 1457, 7205, 7206, 7207, 7208, 7209, 7211,
		7212, 7213, 7214, 7215, 7216, 7217, 7218, 7219, 7220, 7221, 7222, 7223,
		7225, 7226, 7227, 7231, 7232, 7233, 7332, 7333, 8075, 8076, 8077, 8078
	};
	static const gchar *const globals[] = {
		"%pcn", "%pcf", "%cn", "%crn", "%reg", "%tim", "%dat", "%ra", "%hnr", "%jok", NULL
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfNpc) npc = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) about = NULL;
	g_autofree gchar *greeting = NULL;
	LfTalkManager *talk;
	LfMacros *macros;
	LfTextRsc *text;
	guint checked;
	guint i;
	guint r;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	macros = lf_session_get_macros(session);
	text = lf_macros_get_text(macros);
	g_assert_nonnull(text);

	/* every record: present, and its expansion keeps no global macro */
	checked = 0;
	for (r = 0; r < G_N_ELEMENTS(required); r++) {
		g_autofree gchar *expanded = NULL;

		expanded = lf_macros_expand_record(macros, required[r], NULL, &error);
		g_assert_no_error(error);
		g_assert_nonnull(expanded);
		for (i = 0; globals[i] != NULL; i++) {
			const gchar *at;

			at = strstr(expanded, globals[i]);
			/* "%cn" is a prefix of nothing else in the table; "%reg" may
			 * be followed by letters only in another macro */
			if (at != NULL && !g_ascii_isalnum(at[strlen(globals[i])]))
				g_error("record %u keeps %s: macro not expanded", required[r], globals[i]);
		}
		checked++;
	}
	/* every answer of DFU's answer tables (directions or not, knows or
	 * not, five social groups, three reaction levels) */
	for (r = 0; r < 2 * 2 * 5 * 3; r++) {
		g_autoptr(GPtrArray) tokens = NULL;
		guint id;

		id = lf_talk_answer_record((r & 1) != 0, (r & 2) != 0, (gint)((r / 4) % 5), (gint)(r / 20));
		tokens = lf_text_rsc_get_tokens(text, id, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(tokens->len, >, 0);
		checked++;
	}
	for (r = 0; r < 27; r++) {
		g_autoptr(GPtrArray) tokens = NULL;

		tokens = lf_text_rsc_get_tokens(text, lf_talk_greeting_record(r), &error);
		g_assert_no_error(error);
		checked++;
	}
	g_test_message("talk: %u TEXT.RSC records checked", checked);

	/* a conversation in the dungeon */
	talk = lf_session_get_talk(session);
	npc = lf_npc_new(LF_NPC_KIND_STATIC, 0x7a1c);
	lf_npc_set_name(npc, "Arena2 Tester");
	lf_npc_set_appearance(npc, LF_RACE_BRETON, LF_MOBILE_GENDER_MALE, -1, -1, 0);
	g_assert_true(lf_talk_manager_begin(talk, npc, &error));
	g_assert_no_error(error);
	greeting = lf_talk_manager_get_greeting(talk);
	g_assert_nonnull(greeting);
	g_assert_cmpuint(strlen(greeting), >, 0);
	about = lf_talk_manager_get_topics(talk, LF_TALK_QUESTION_ORGANIZATION);
	g_assert_cmpuint(about->len, >=, 2);
	for (i = 0; i < 2; i++) {
		g_autofree gchar *question = NULL;
		g_autofree gchar *answer = NULL;

		question = lf_talk_manager_get_question(talk, g_ptr_array_index(about, i), LF_TALK_TONE_POLITE);
		answer = lf_talk_manager_ask(talk, g_ptr_array_index(about, i), LF_TALK_TONE_POLITE, &error);
		g_assert_no_error(error);
		g_assert_nonnull(question);
		g_assert_nonnull(answer);
		g_assert_null(strstr(answer, "%pcn"));
		g_test_message("talk: \"%s\" -> %zu characters", lf_enum_to_nick(LF_TYPE_TALK_QUESTION,
		               (gint)((const LfTalkTopic *)g_ptr_array_index(about, i))->question), strlen(answer));
	}
	lf_talk_manager_end(talk);
}

/* --- M3 rules (U3.2): formulas over the real careers --- */

/*
 * Every career of CLASS*.CFG and MONSTER.BSA goes through the rules: the
 * built-in tables cover every monster (an enemy group row per ENEMYnnn
 * record), and health, magicka, fatigue and skill advancement stay in
 * sane ranges for every class.  At least one career must be checked.
 */
static void
test_rules_careers(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *monster_path = NULL;
	guint checked;
	guint i;

	if (require_arena2() == NULL)
		return;

	g_assert_true(lf_tables_has_table(lf_tables_get_default(), "mobiles"));
	random = lf_random_new(1);
	checked = 0;

	vfs = lf_vfs_new(arena2);
	classes = lf_class_file_load_classes(vfs, &error);
	if (classes == NULL) {
		g_test_message("classes unavailable: %s", error->message);
		g_clear_error(&error);
	} else {
		for (i = 0; i < classes->len; i++) {
			LfCareer *career;
			g_autoptr(LfPlayer) player = NULL;
			gint level;
			gint health;

			career = (LfCareer *)g_ptr_array_index(classes, i);
			if (career == NULL)
				continue;
			g_test_message("class %u %s", i, career->name);
			g_assert_cmpint(career->hit_points_per_level, >, 0);
			for (level = 1; level <= 20; level++) {
				health = lf_formulas_roll_max_health(level, career->attributes[LF_ATTRIBUTE_ENDURANCE],
				                                     career->hit_points_per_level, random);
				g_assert_cmpint(health, >=, 25 + career->hit_points_per_level + (level - 1));
				health = lf_formulas_roll_enemy_class_max_health(level, career->hit_points_per_level,
				                                                 random);
				g_assert_cmpint(health, >=, 10 + level);
				g_assert_cmpint(health, <=, 10 + level * career->hit_points_per_level);
			}
			g_assert_cmpint(lf_formulas_spell_points(career->attributes[LF_ATTRIBUTE_INTELLIGENCE],
			                                         career->spell_point_multiplier_value), >=, 0);
			g_assert_cmpint(lf_formulas_max_fatigue(career->attributes[LF_ATTRIBUTE_STRENGTH],
			                                        career->attributes[LF_ATTRIBUTE_ENDURANCE]), >, 0);
			g_assert_cmpint(lf_formulas_skill_uses_for_advancement(50, 2,
			                                                       career->advancement_multiplier, 1), >, 0);
			player = lf_player_new("Rules", career);
			g_assert_cmpint(lf_formulas_level_up_skill_sum(LF_ENTITY(player)), >=, 0);
			checked++;
		}
	}

	monster_path = data_path("MONSTER.BSA");
	if (monster_path != NULL) {
		g_autoptr(LfMonsterFile) monsters = NULL;

		monsters = lf_monster_file_new_from_file(monster_path, &error);
		if (monsters == NULL) {
			g_test_message("MONSTER.BSA unavailable: %s", error->message);
			g_clear_error(&error);
		} else {
			for (i = 0; i < 128; i++) {
				g_autoptr(LfCareer) career = NULL;
				g_autofree gchar *path = NULL;
				g_autofree gchar *group = NULL;

				if (!lf_monster_file_has_monster(monsters, i))
					continue;
				career = lf_monster_file_get_career(monsters, i, &error);
				g_assert_no_error(error);
				g_assert_nonnull(career);
				/* every monster of the file has its group row */
				path = g_strdup_printf("monsters/%u/group", i);
				group = lf_tables_lookup_string(lf_tables_get_default(), "mobiles", path);
				g_test_message("monster %u %s: %s", i, career->name, group);
				g_assert_nonnull(group);
				checked++;
			}
		}
	}
	g_assert_cmpuint(checked, >, 0);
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

/* --- quests (QBN logic, QRC text) --- */

/* the QRC message ids an action names: its message field and "message" constants */
static void
check_action_messages(
	const gchar       *name,
	LfQrcFile         *qrc,
	const LfQbnAction *action
){
	LfQbnOpcodeInfo info;
	guint k;

	if (action->message != LF_QBN_NO_MESSAGE && lf_qrc_file_find_record(qrc, action->message) < 0)
		g_error("%s: action names missing message %u", name, action->message);
	g_assert_true(lf_qbn_opcode_lookup(action->opcode, &info));
	for (k = 0; k < action->n_args; k++) {
		if (g_strcmp0(info.roles[k], "message") == 0 &&
		    lf_qrc_file_find_record(qrc, (guint)action->args[k].value) < 0)
			g_error("%s: %s names missing message %d", name, info.name, action->args[k].value);
	}
}

/*
 * test_quests:
 * Every QBN decodes with no anomaly at all (every opcode in the table,
 * every argument of the expected kind, every reference in range, no
 * unparsed byte, symbol tables hashing to their records); every QRC
 * decodes and tokenizes without unknown codes; every message a quest
 * names exists in its QRC.  The UQ.1 success bar.
 */
static void
test_quests(void)
{
	g_autoptr(GPtrArray) qbns = NULL;
	g_autoptr(GPtrArray) qrcs = NULL;
	guint64 actions;
	guint with_qrc;
	guint i;

	if (require_arena2() == NULL)
		return;

	qbns = list_files("*.QBN");
	g_assert_cmpuint(qbns->len, >=, 200);
	actions = 0;
	with_qrc = 0;
	for (i = 0; i < qbns->len; i++) {
		const gchar *name;
		g_autofree gchar *path = NULL;
		g_autofree gchar *stem = NULL;
		g_autofree gchar *qrc_name = NULL;
		g_autofree gchar *qrc_path = NULL;
		g_autoptr(LfQbnFile) qbn = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;
		const gchar * const *anomalies;
		guint a;

		name = (const gchar *)g_ptr_array_index(qbns, i);
		path = g_build_filename(arena2, name, NULL);
		qbn = lf_qbn_file_new_from_file(path, &error);
		g_assert_no_error(error);
		anomalies = lf_qbn_file_get_anomalies(qbn);
		if (anomalies[0] != NULL)
			g_error("%s: %s", name, anomalies[0]);
		g_assert_cmpuint(lf_qbn_file_get_unparsed_bytes(qbn), ==, 0);
		actions += lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION);

		stem = g_strndup(name, strlen(name) - 4);
		qrc_name = g_strconcat(stem, ".QRC", NULL);
		qrc_path = lf_fs_find_child_ci(arena2, qrc_name);
		if (qrc_path == NULL)
			continue;
		qrc = lf_qrc_file_new_from_file(qrc_path, &error);
		g_assert_no_error(error);
		with_qrc++;
		for (a = 0; a < lf_qbn_file_get_section_count(qbn, LF_QBN_SECTION_ACTION); a++)
			check_action_messages(name, qrc, lf_qbn_file_get_action(qbn, a));
	}
	g_test_message("%u QBN files, %" G_GUINT64_FORMAT " actions, %u with a QRC",
	               qbns->len, actions, with_qrc);

	qrcs = list_files("*.QRC");
	g_assert_cmpuint(qrcs->len, >=, 200);
	for (i = 0; i < qrcs->len; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(LfQrcFile) qrc = NULL;
		g_autoptr(GError) error = NULL;
		guint m;

		path = g_build_filename(arena2, (const gchar *)g_ptr_array_index(qrcs, i), NULL);
		qrc = lf_qrc_file_new_from_file(path, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_qrc_file_get_record_count(qrc), >, 0);
		for (m = 0; m < lf_qrc_file_get_record_count(qrc); m++) {
			g_autoptr(GPtrArray) tokens = NULL;
			guint t;

			tokens = lf_qrc_file_get_tokens(qrc, m, &error);
			g_assert_no_error(error);
			for (t = 0; t < tokens->len; t++)
				g_assert_cmpint(((const LfTextToken *)g_ptr_array_index(tokens, t))->type, !=,
				                LF_TEXT_TOKEN_OTHER);
		}
	}
}

/* ------------------------------------------------------------------ */
/* M3 (U3.1): CLASS*.CFG, CLASSES.DAT, MONSTER.BSA, FALL.EXE              */

/*
 * The FALL.EXE releases data/tables/fall-exe-versions.yaml lists (U3.1
 * measured them): the SHA-256 identifies the file, the offset is where
 * its item table starts whichever detection step found it.
 */
static const struct {
	const gchar *name;
	const gchar *sha256;
	gint64       offset;
} m3_known_fall_exe[] = {
	{ "1.07.213", "0c89487dc2e08f5a811c548d509d873fc7c868c6ab5b191cdca087ccff4c1bea", 1796138 },
	{ "1.0-cd", "ee37d9e5ab6fdf052b6968c52e03e4149bbfe51a199613fb5e837f48cb062b53", 1769726 },
};

/* every class decodes; CLASSES.DAT answers every finished questionnaire */
static void
test_m3_classes(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GBytes) questionnaire = NULL;
	g_autoptr(GError) error = NULL;
	guint warrior;
	guint rogue;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	classes = lf_class_file_load_classes(vfs, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(classes->len, ==, LF_CLASS_FILE_CLASS_COUNT);
	for (i = 0; i < classes->len; i++) {
		const LfCareer *career;

		career = (const LfCareer *)g_ptr_array_index(classes, i);
		g_assert_nonnull(career);
		g_assert_cmpuint(strlen(career->name), >, 0);
		g_assert_cmpint(career->hit_points_per_level, >, 0);
		g_assert_cmpfloat(career->advancement_multiplier, >=, 0.3);
		g_assert_cmpfloat(career->advancement_multiplier, <=, 3.0);
		g_assert_cmpint(lf_class_file_find_class(classes, career->name), <=, (gint)i);
	}

	/* the classic questionnaire: all warrior / all mage answers */
	questionnaire = lf_vfs_map_arena2(vfs, "CLASSES.DAT", &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_class_file_questionnaire_class(questionnaire, 10, 0, 0, NULL), ==, 17);
	g_assert_cmpint(lf_class_file_questionnaire_class(questionnaire, 0, 0, 10, NULL), ==, 0);
	for (warrior = 0; warrior <= 10; warrior++) {
		for (rogue = 0; rogue + warrior <= 10; rogue++) {
			gint result;

			result = lf_class_file_questionnaire_class(questionnaire, warrior, rogue,
			                                           10 - warrior - rogue, &error);
			g_assert_no_error(error);
			g_assert_nonnull(g_ptr_array_index(classes, (guint)result));
		}
	}
}

/* all 43 monster careers decode (ids 0 .. 42), every record is listed */
static void
test_m3_monsters(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(GError) error = NULL;
	guint careers;
	guint i;

	if (require_arena2() == NULL)
		return;
	path = data_path("MONSTER.BSA");
	g_assert_nonnull(path);
	monsters = lf_monster_file_new_from_file(path, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_monster_file_get_count(monsters), >, LF_MONSTER_FILE_MONSTER_COUNT);

	careers = 0;
	for (i = 0; i < LF_MONSTER_FILE_MONSTER_COUNT; i++) {
		g_autoptr(LfCareer) career = NULL;

		g_assert_true(lf_monster_file_has_monster(monsters, i));
		career = lf_monster_file_get_career(monsters, i, &error);
		if (error != NULL)
			g_printerr("# ENEMY%03u.CFG: %s\n", i, error->message);
		g_assert_no_error(error);
		g_assert_cmpuint(strlen(career->name), >, 0);
		g_assert_cmpint(career->hit_points_per_level, >, 0);
		careers++;
	}
	g_assert_cmpuint(careers, ==, LF_MONSTER_FILE_MONSTER_COUNT);
	g_assert_false(lf_monster_file_has_monster(monsters, LF_MONSTER_FILE_MONSTER_COUNT));
}

/* checks one FALL.EXE: 288 templates and the version detection */
static void
check_fall_exe(const gchar *path)
{
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *version;
	const gchar *sha256;
	gboolean known;
	gboolean tables;
	guint i;

	items = lf_items_file_new_from_file(path, &error);
	if (error != NULL)
		g_printerr("# %s: %s\n", path, error->message);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_items_file_get_count(items), ==, LF_ITEMS_FILE_ITEM_COUNT);
	for (i = 0; i < LF_ITEMS_FILE_ITEM_COUNT; i++) {
		const LfItemTemplate *t;

		t = lf_items_file_get_template(items, i);
		g_assert_cmpint(t->index, ==, (gint)i);
		g_assert_cmpuint(strlen(t->name), >, 0);
		g_assert_cmpfloat(t->base_weight, >=, 0.0);
		g_assert_cmpint(t->base_price, >=, 0);
	}

	version = lf_items_file_get_version(items);
	sha256 = lf_items_file_get_sha256(items);
	tables = lf_tables_has_table(lf_tables_get_default(), "fall-exe-versions");
	g_test_message("%s: version %s, offset %" G_GINT64_FORMAT ", sha256 %s",
	               path, version, lf_items_file_get_offset(items), sha256);
	known = FALSE;
	for (i = 0; i < G_N_ELEMENTS(m3_known_fall_exe); i++) {
		if (g_strcmp0(sha256, m3_known_fall_exe[i].sha256) != 0)
			continue;
		known = TRUE;
		g_assert_cmpint(lf_items_file_get_offset(items), ==, m3_known_fall_exe[i].offset);
		/* the version table answers once LfTables loads it (U3.2) */
		g_assert_cmpstr(version, ==, tables ? m3_known_fall_exe[i].name
		                                    : LF_ITEMS_FILE_VERSION_SCANNED);
	}
	if (!known) {
		g_test_message("%s is not in fall-exe-versions.yaml (found by the scan)", path);
		return;
	}

	/* step 1 on its own: the rows of fall-exe-versions.yaml as GVariant */
	{
		g_autoptr(GMappedFile) mapped = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GVariant) versions = NULL;
		g_autoptr(LfItemsFile) by_table = NULL;
		GVariantBuilder list;

		mapped = g_mapped_file_new(path, FALSE, &error);
		g_assert_no_error(error);
		bytes = g_mapped_file_get_bytes(mapped);
		g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
		for (i = 0; i < G_N_ELEMENTS(m3_known_fall_exe); i++) {
			GVariantBuilder row;
			gint64 size;

			/* each row's size is the size of the file it was measured on */
			size = g_strcmp0(sha256, m3_known_fall_exe[i].sha256) == 0
			       ? (gint64)g_bytes_get_size(bytes) : -1;
			g_variant_builder_init(&row, G_VARIANT_TYPE_VARDICT);
			g_variant_builder_add(&row, "{sv}", "name", g_variant_new_string(m3_known_fall_exe[i].name));
			g_variant_builder_add(&row, "{sv}", "size", g_variant_new_int64(size));
			g_variant_builder_add(&row, "{sv}", "sha256", g_variant_new_string(m3_known_fall_exe[i].sha256));
			g_variant_builder_add(&row, "{sv}", "offset", g_variant_new_int64(m3_known_fall_exe[i].offset));
			g_variant_builder_add(&list, "v", g_variant_builder_end(&row));
		}
		versions = g_variant_ref_sink(g_variant_builder_end(&list));
		by_table = lf_items_file_new_from_bytes_with_versions(bytes, versions, &error);
		g_assert_no_error(error);
		g_assert_true(g_strcmp0(lf_items_file_get_version(by_table), LF_ITEMS_FILE_VERSION_SCANNED) != 0);
		g_assert_cmpint(lf_items_file_get_offset(by_table), ==, lf_items_file_get_offset(items));
		for (i = 0; i < LF_ITEMS_FILE_ITEM_COUNT; i++)
			g_assert_cmpstr(lf_items_file_get_template(by_table, i)->name, ==,
			                lf_items_file_get_template(items, i)->name);
	}
}

/* FALL.EXE beside the autodetected ARENA2, and the other copies of the install */
static void
test_m3_items(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *dagger = NULL;
	g_autofree gchar *df = NULL;
	g_autofree gchar *cd = NULL;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	path = lf_items_file_find(vfs);
	g_assert_nonnull(path);
	check_fall_exe(path);

	/* Steam ships the CD image too: DF/DFCD/DAGGER/FALL.EXE */
	dagger = g_path_get_dirname(arena2);
	df = g_path_get_dirname(dagger);
	cd = lf_fs_resolve_ci(df, "DFCD/DAGGER/FALL.EXE");
	if (cd != NULL && g_strcmp0(cd, path) != 0)
		check_fall_exe(cd);
}

/* =========================================================================
 * M3, U3.4 (items): templates, loot and starting gear over the real data
 * ========================================================================= */

/*
 * real_item_templates:
 * The template table over the user's FALL.EXE and the built-in
 * item-groups table, or NULL with the test skipped when the install has
 * no FALL.EXE next to ARENA2.
 */
static LfItemTemplateTable *
real_item_templates(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfItemsFile) items = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *fall_exe = NULL;
	LfItemTemplateTable *table;

	vfs = lf_vfs_new(arena2);
	fall_exe = lf_items_file_find(vfs);
	if (fall_exe == NULL) {
		g_test_skip("FALL.EXE not found next to ARENA2");
		return NULL;
	}
	items = lf_items_file_new_from_file(fall_exe, &error);
	g_assert_no_error(error);
	g_assert_true(lf_tables_has_table(lf_tables_get_default(), "item-groups"));
	table = lf_item_template_table_new(items, lf_tables_get_default(), &error);
	g_assert_no_error(error);
	g_assert_nonnull(table);
	return table;
}

/* every group index resolves to a real template; rules agree with it */
static void
test_m3_item_templates(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(GError) error = NULL;
	gint group;

	if (require_arena2() == NULL)
		return;
	table = real_item_templates();
	if (table == NULL)
		return;

	for (group = LF_ITEM_GROUP_DRUGS; group <= LF_ITEM_GROUP_CURRENCY; group++) {
		guint count;
		guint i;

		count = lf_item_template_table_get_group_count(table, (LfItemGroup)group);
		for (i = 0; i < count; i++) {
			const LfItemTemplate *template;
			gint index;

			index = lf_item_template_table_lookup(table, (LfItemGroup)group, (gint)i);
			template = lf_item_template_table_get_template(table, index);
			g_assert_nonnull(template);
			g_assert_cmpint(template->index, ==, index);
			g_assert_true(template->name != NULL && template->name[0] != '\0');
		}
	}
	g_assert_cmpint(lf_item_template_table_get_group(table, 276, NULL), ==, LF_ITEM_GROUP_CURRENCY);
	/* weapons and armor have weight, condition and a price in every release */
	for (group = 0; group < 19; group++) {
		const LfItemTemplate *template;

		template = lf_item_template_table_get_template(table,
			lf_item_template_table_lookup(table, LF_ITEM_GROUP_WEAPONS, group));
		g_assert_cmpfloat(template->base_weight, >, 0.0);
		g_assert_cmpint(template->base_price, >, 0);
	}

	/* the quick-start character's gear */
	random = lf_random_new(1);
	player = lf_player_new("Tester", NULL);
	g_assert_true(lf_item_builder_assign_starting_gear(table, LF_ENTITY(player), 1, TRUE, random, &error));
	g_assert_no_error(error);
	g_assert_nonnull(lf_equip_table_get_item(lf_entity_get_equipment(LF_ENTITY(player)),
	                                         LF_EQUIP_SLOT_RIGHT_HAND));
	g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), ==, 100);
}

/* every dungeon type's treasure rolls with the built-in loot table */
static void
test_m3_loot(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfLootGenerator) generator = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GError) error = NULL;
	gint dungeon_type;

	if (require_arena2() == NULL)
		return;
	table = real_item_templates();
	if (table == NULL)
		return;
	generator = lf_loot_generator_new(table, lf_tables_get_default(), &error);
	g_assert_no_error(error);

	random = lf_random_new(12345);
	for (dungeon_type = 0; dungeon_type < 19; dungeon_type++) {
		g_autoptr(LfItemCollection) items = NULL;
		guint i;

		items = lf_item_collection_new();
		lf_loot_generator_generate_treasure(generator, dungeon_type, 10, random, items);
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			g_autofree gchar *name = NULL;

			name = lf_item_get_name(lf_item_collection_get_item(items, i));
			g_assert_true(name != NULL && name[0] != '\0');
		}
	}
}

/* a new game in Privateer's Hold: item templates, treasure piles, looting */
static void
test_m3_privateers_hold_loot(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	LfLootSystem *loot;
	guint i;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_session_get_item_templates(session));
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	loot = lf_session_get_loot(session);
	g_printerr("# Privateer's Hold: %u treasure piles\n", lf_loot_system_get_count(loot));
	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *pile;
		gint archive;

		pile = lf_loot_system_get_container(loot, i);
		lf_container_get_texture(pile, &archive, NULL);
		g_assert_cmpint(archive, ==, 216);
		g_assert_true(lf_container_is_generated(pile));
	}
	if (lf_loot_system_get_count(loot) > 0) {
		LfEntity *player;
		gint gold;
		guint before;

		player = LF_ENTITY(lf_session_get_player(session));
		gold = lf_entity_get_gold(player);
		before = lf_item_collection_get_count(lf_entity_get_items(player));
		lf_loot_system_take_all(loot, lf_loot_system_get_container(loot, 0));
		g_assert_true(lf_entity_get_gold(player) > gold ||
		              lf_item_collection_get_count(lf_entity_get_items(player)) > before);
	}
}



/* ===================================================================== */
/* M3, U3.3: entities and enemies on real data                            */
/* ===================================================================== */

/*
 * yaml_to_variant:
 * The GVariant shape LfTables gives a YAML node (mappings a{sv},
 * sequences av, integers x, floats d, booleans b, strings s), so the
 * repository's data/tables can feed lf_enemy_catalog_new_from_data()
 * here whatever state the table loader is in.
 */
static GVariant *
yaml_to_variant(YamlNode *node)
{
	GVariantBuilder builder;
	const gchar *text;
	gint64 number;
	gdouble real;
	gchar *end;
	guint i;

	switch (yaml_node_get_node_type(node)) {
	case YAML_NODE_MAPPING: {
		YamlMapping *mapping;

		mapping = yaml_node_get_mapping(node);
		g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
		for (i = 0; i < yaml_mapping_get_size(mapping); i++)
			g_variant_builder_add(&builder, "{sv}", yaml_mapping_get_key(mapping, i),
			                      yaml_to_variant(yaml_mapping_get_value(mapping, i)));
		return g_variant_builder_end(&builder);
	}
	case YAML_NODE_SEQUENCE: {
		YamlSequence *sequence;

		sequence = yaml_node_get_sequence(node);
		g_variant_builder_init(&builder, G_VARIANT_TYPE("av"));
		for (i = 0; i < yaml_sequence_get_length(sequence); i++)
			g_variant_builder_add(&builder, "v",
			                      yaml_to_variant(yaml_sequence_get_element(sequence, i)));
		return g_variant_builder_end(&builder);
	}
	case YAML_NODE_SCALAR:
		text = yaml_node_get_scalar(node);
		if (g_strcmp0(text, "true") == 0 || g_strcmp0(text, "false") == 0)
			return g_variant_new_boolean(g_strcmp0(text, "true") == 0);
		if (g_ascii_string_to_signed(text, 10, G_MININT64, G_MAXINT64, &number, NULL))
			return g_variant_new_int64(number);
		real = g_ascii_strtod(text, &end);
		if (end != text && *end == '\0')
			return g_variant_new_double(real);
		return g_variant_new_string(text);
	case YAML_NODE_NULL:
	default:
		return g_variant_new_maybe(G_VARIANT_TYPE_VARIANT, NULL);
	}
}

/* the `data` node of data/tables/@name.yaml of this source tree */
static GVariant *
repository_table(const gchar *name)
{
	g_autoptr(YamlParser) parser = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *file = NULL;
	g_autofree gchar *path = NULL;
	YamlMapping *root;

	dir = g_path_get_dirname(__FILE__);
	file = g_strconcat(name, ".yaml", NULL);
	path = g_build_filename(dir, "..", "..", "data", "tables", file, NULL);
	parser = yaml_parser_new();
	if (!yaml_parser_load_from_file(parser, path, &error))
		g_error("%s: %s", path, error->message);
	root = yaml_node_get_mapping(yaml_parser_get_root(parser));
	g_assert_nonnull(root);
	return g_variant_ref_sink(yaml_to_variant(yaml_mapping_get_member(root, "data")));
}

/*
 * arena2_catalog:
 * The enemy catalog of the repository tables with the user's
 * MONSTER.BSA and CLASS*.CFG where their readers can read them.
 */
static LfEnemyCatalog *
arena2_catalog(World *w)
{
	g_autoptr(GVariant) enemies = NULL;
	g_autoptr(GVariant) encounters = NULL;
	g_autoptr(LfMonsterFile) monsters = NULL;
	g_autoptr(GPtrArray) classes = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *monster_path = NULL;
	LfEnemyCatalog *catalog;

	enemies = repository_table("enemies");
	encounters = repository_table("encounters");
	monster_path = data_path("MONSTER.BSA");
	if (monster_path != NULL)
		monsters = lf_monster_file_new_from_file(monster_path, NULL);
	classes = lf_class_file_load_classes(w->vfs, NULL);
	catalog = lf_enemy_catalog_new_from_data(enemies, encounters, monsters, classes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_enemy_catalog_get_count(catalog), ==, 61);
	return catalog;
}

/*
 * Privateer's Hold: entering the dungeon spawns its RDB enemies; every
 * enemy has a sprite archive in the user's data (its records, frame
 * counts and sizes load, its front view and corpse textures decode),
 * walkers stand on the floor, and a few seconds of AI keep them inside
 * the dungeon.
 */
static void
test_entities_privateers_hold(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfWorldTime) clock = NULL;
	g_autoptr(LfWorld) world = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEntityManager) manager = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GString) names = NULL;
	LfArrivalPoint arrival;
	guint fixed;
	guint random_markers;
	guint count;
	guint i;
	guint r;
	guint l;

	if (!world_open(&w))
		return;
	catalog = arena2_catalog(&w);
	config = lf_config_new();
	clock = lf_world_time_new();
	world = lf_world_new(config, w.hooks, w.assets, w.maps, w.blocks, NULL, clock);
	random = lf_random_new(1);
	manager = lf_entity_manager_new(config, w.hooks, world, catalog, random);
	player = lf_player_new("Tester", NULL);
	lf_entity_manager_set_player(manager, player);

	g_assert_true(lf_maps_file_find_location(w.maps, NULL, "Privateer's Hold", &r, &l, &error));
	location = lf_maps_file_get_location(w.maps, r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
	g_assert_no_error(error);

	/* --- the markers and what they placed --- */
	fixed = 0;
	random_markers = 0;
	for (i = 0; i < lf_scene_get_spawn_count(lf_world_get_scene(world)); i++) {
		const LfSceneSpawn *spawn;

		spawn = lf_scene_get_spawn(lf_world_get_scene(world), i);
		if (spawn->kind == LF_SPAWN_KIND_FIXED_ENEMY)
			fixed++;
		else if (spawn->kind == LF_SPAWN_KIND_RANDOM_ENEMY)
			random_markers++;
	}
	count = lf_entity_manager_get_count(manager);
	g_assert_cmpuint(count, >, 0);
	g_assert_cmpuint(count, <=, fixed + random_markers);

	/* --- every enemy's sprite is real data --- */
	names = g_string_new(NULL);
	for (i = 0; i < count; i++) {
		LfEntity *entity;
		LfMobileBillboard *billboard;
		const LfMobileEnemy *definition;
		guint width;
		guint height;
		gfloat feet[3];
		gfloat ground;

		entity = lf_entity_manager_get_entity(manager, i);
		g_assert_true(LF_IS_ENEMY(entity));
		billboard = lf_enemy_get_billboard(LF_ENEMY(entity));
		definition = lf_enemy_get_definition(LF_ENEMY(entity));
		if (lf_mobile_billboard_get_record_count(billboard) < 5)
			g_error("%s (mobile %d): sprite archive %d has %u records", lf_entity_get_name(entity),
			        definition->id, lf_mobile_billboard_get_archive(billboard),
			        lf_mobile_billboard_get_record_count(billboard));
		g_assert_true(lf_assets_get_texture_size(w.assets, (guint)lf_mobile_billboard_get_archive(billboard),
		                                         0, &width, &height, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(width * height, >, 0);
		g_assert_true(lf_assets_get_texture_size(w.assets, (guint)definition->corpse_texture_archive,
		                                         (guint)definition->corpse_texture_record,
		                                         &width, &height, &error));
		g_assert_no_error(error);
		{
			g_autoptr(GrlImage) image = NULL;

			image = lf_assets_load_texture_image(w.assets,
			                                     (guint)lf_mobile_billboard_get_archive(billboard),
			                                     0, 0, TRUE, &error);
			g_assert_no_error(error);
			g_assert_nonnull(image);
		}

		/* walkers stand on a floor */
		lf_entity_get_position(entity, feet);
		if (definition->behaviour == LF_MOBILE_BEHAVIOUR_GENERAL) {
			feet[1] += 0.1f;
			g_assert_true(lf_collision_world_probe_ground(lf_world_get_collision(world), feet, 0.5f,
			                                              &ground));
		}
		g_string_append_printf(names, "%s%s(%d)", i > 0 ? ", " : "", lf_entity_get_name(entity),
		                       definition->id);
	}
	g_test_message("Privateer's Hold: %u fixed + %u random markers, %u enemies: %s", fixed,
	               random_markers, count, names->str);

	/* --- a few seconds of AI with the player at the start --- */
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_entity_set_position(LF_ENTITY(player), arrival.position);
	for (i = 0; i < 5 * 60; i++)
		lf_entity_manager_update(manager, 1.0f / 60.0f);
	for (i = 0; i < count; i++) {
		gfloat feet[3];

		lf_entity_get_position(lf_entity_manager_get_entity(manager, i), feet);
		g_assert_true(isfinite(feet[0]) && isfinite(feet[1]) && isfinite(feet[2]));
		g_assert_cmpfloat(feet[1], >, arrival.position[1] - 200.0f);
	}

	/* --- saving and re-entering keeps the same enemies --- */
	{
		g_autoptr(GVariant) state = NULL;

		lf_entity_die(lf_entity_manager_get_entity(manager, 0), NULL);
		state = lf_entity_manager_save_state(manager);
		g_assert_true(lf_world_enter_dungeon(world, location, FALSE, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_entity_manager_get_count(manager), ==, count);
		g_assert_cmpuint(lf_entity_manager_get_alive_count(manager), ==, count - 1);
		g_assert_true(lf_entity_manager_restore_state(manager, state, NULL, &error));
		g_assert_no_error(error);
		g_assert_cmpuint(lf_entity_manager_get_alive_count(manager), ==, count - 1);
	}

	g_clear_object(&manager);
	world_close(&w);
}

/*
 * The session's own catalog (built-in tables, MONSTER.BSA, CLASS*.CFG):
 * once the M3 readers and tables have landed, a new game in Privateer's
 * Hold has enemies.
 */
static void
test_entities_session(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	g_assert_nonnull(lf_session_get_enemies(session));
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_entity_manager_get_count(lf_session_get_entities(session)), >, 0);
	g_assert_true(lf_session_run_headless(session, 120, &error));
	g_assert_no_error(error);
}

/* --- M3 (U3.5): first-person weapons --- */

/*
 * test_combat_weapon_cifs:
 * Every WEAPONxx.CIF the weapon view uses (all weapon types, magic
 * variants included) holds the records WeaponBasics plays, with at
 * least the frames each state steps through; every frame decodes,
 * fits the classic 320x200 view and, laid out on a 1920x1080 window,
 * stays on screen vertically.  The metal palette swaps keep every
 * frame decodable.
 */
static void
test_combat_weapon_cifs(void)
{
	gint type;

	if (require_arena2() == NULL)
		return;

	for (type = LF_WEAPON_TYPE_LONG_BLADE; type <= LF_WEAPON_TYPE_WERECREATURE; type++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfCifRciFile) cif = NULL;
		g_autofree gchar *path = NULL;
		const gchar *name;
		gint state;

		name = lf_weapon_view_get_cif_name((LfWeaponType)type);
		g_assert_nonnull(name);
		path = data_path(name);
		if (path == NULL)
			g_error("%s: missing (weapon type %d)", name, type);
		cif = lf_cif_rci_file_new_from_file(path, &error);
		if (cif == NULL)
			g_error("%s: %s", name, error->message);

		for (state = LF_WEAPON_STATE_IDLE; state <= LF_WEAPON_STATE_STRIKE_UP; state++) {
			const LfWeaponAnim *anim;
			guint width;
			guint height;
			guint frames;
			gint frame;
			gfloat rect[4];

			anim = lf_weapon_view_get_anim((LfWeaponType)type, (LfWeaponState)state);
			if ((guint)anim->record >= lf_cif_rci_file_get_record_count(cif))
				g_error("%s: state %d plays missing record %d", name, state, anim->record);
			frames = lf_cif_rci_file_get_frame_count(cif, (guint)anim->record);
			g_assert_true(lf_cif_rci_file_get_size(cif, (guint)anim->record, &width, &height));
			if (frames < (guint)MIN(anim->frames, LF_MELEE_STRIKE_FRAMES) || width == 0 ||
			    height == 0 || width > 320 || height > 200)
				g_error("%s record %d: %u frames of %ux%u", name, anim->record, frames,
				        width, height);

			for (frame = 0; frame < (gint)frames; frame++) {
				g_autoptr(LfIndexedImage) image = NULL;
				g_autoptr(GError) frame_error = NULL;

				image = lf_cif_rci_file_get_frame(cif, (guint)anim->record, (guint)frame,
				                                  &frame_error);
				if (image == NULL)
					g_error("%s record %d frame %d: %s", name, anim->record, frame,
					        frame_error->message);
			}

			lf_weapon_view_layout(anim, (LfWeaponState)state, FALSE, (gint)width, (gint)height,
			                      1920.0f, 1080.0f, rect);
			g_assert_cmpfloat(rect[1], >=, 0.0f);
			g_assert_cmpfloat_with_epsilon(rect[1] + rect[3], 1080.0f, 1e-2f);
			lf_weapon_view_layout(anim, (LfWeaponState)state, TRUE, (gint)width, (gint)height,
			                      1920.0f, 1080.0f, rect);
			g_assert_cmpfloat(rect[1], >=, 0.0f);
		}
	}
}

/* --- M3 (U3.6): save games on real data --- */

/*
 * A new game in Privateer's Hold is saved into a temporary directory,
 * the player walks off, leaves the dungeon and the save is loaded: the
 * dungeon, the position, the look and the clock come back, and saving
 * again writes the same world and actions.  The temporary directory
 * keeps the developer's own saves out of it.
 */
static void
test_save_round_trip(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GPtrArray) slots = NULL;
	g_autofree gchar *dir = NULL;
	LfSaveGame *save;
	LfWorld *world;
	gfloat feet[3];
	gfloat after[3];
	gfloat yaw;
	gfloat pitch;
	guint64 seconds;
	guint i;
	static const gchar * const slots_written[] = { "arena2-test", LF_SAVE_AUTO_SLOT, NULL };

	if (require_arena2() == NULL)
		return;

	dir = g_dir_make_tmp("lf-arena2-saves-XXXXXX", &error);
	g_assert_no_error(error);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 3, "debug-fixed-dt", 0.0166, "saves-dir", dir, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	save = lf_session_get_save_game(session);
	world = lf_session_get_world(session);
	g_assert_cmpstr(lf_save_game_get_directory(save), ==, dir);

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 30, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);

	lf_session_get_player_position(session, feet);
	lf_session_set_player_look(session, 45.0f, -10.0f);
	seconds = lf_world_time_to_seconds(lf_session_get_world_time(session));
	g_assert_true(lf_save_game_save(save, "arena2-test", LF_SAVE_KIND_MANUAL, "Real data",
	                                &error));
	g_assert_no_error(error);

	/* away: out of the dungeon (an autosave), an hour later */
	g_assert_true(lf_world_exit_interior(world, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 10, &error));
	lf_world_time_from_seconds(lf_session_get_world_time(session), seconds + 3600);

	g_assert_true(lf_save_game_load(save, "arena2-test", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(world), ==, LF_SPACE_DUNGEON);
	g_assert_cmpstr(lf_location_get_name(lf_world_get_location(world)), ==, "Privateer's Hold");
	lf_session_get_player_position(session, after);
	g_assert_cmpmem(after, sizeof(after), feet, sizeof(feet));
	lf_session_get_player_look(session, &yaw, &pitch);
	g_assert_cmpfloat(yaw, ==, 45.0f);
	g_assert_cmpfloat(pitch, ==, -10.0f);
	g_assert_cmpuint(lf_world_time_to_seconds(lf_session_get_world_time(session)), ==, seconds);

	/* the list shows both slots; the game runs on after the load */
	slots = lf_save_game_list_slots(save, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(slots->len, ==, 2);
	g_assert_true(lf_session_run_headless(session, 30, &error));
	g_assert_no_error(error);

	for (i = 0; slots_written[i] != NULL; i++) {
		g_assert_true(lf_save_game_delete_slot(save, slots_written[i], &error));
		g_assert_no_error(error);
	}
	g_assert_cmpint(g_rmdir(dir), ==, 0);
}

/* --- audio (U3.8): DAGGER.SND clips and sound events in Privateer's Hold --- */

/* every clip decodes; the clips the game requests by name exist and sound */
static void
test_audio_sound_library(void)
{
	static const gint named[] = {
		LF_SOUND_CLIP_NORMAL_DOOR_OPEN, LF_SOUND_CLIP_NORMAL_DOOR_CLOSE,
		LF_SOUND_CLIP_DUNGEON_DOOR_OPEN, LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE,
		LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1, LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2,
		LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD1, LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD2,
		LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE1, LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2,
		LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1, LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW2,
		LF_SOUND_CLIP_FALL_DAMAGE, LF_SOUND_CLIP_FALL_HARD,
		LF_SOUND_CLIP_SWING_LOW_PITCH, LF_SOUND_CLIP_SWING_HIGH_PITCH, LF_SOUND_CLIP_SWING_MEDIUM_PITCH,
		LF_SOUND_CLIP_HIT1, LF_SOUND_CLIP_HIT1 + 4, LF_SOUND_CLIP_PARRY1, LF_SOUND_CLIP_PARRY1 + 8,
		LF_SOUND_CLIP_BRETON_MALE_PAIN2, LF_SOUND_CLIP_NORD_FEMALE_PAIN2,
		LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1, LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1,
		LF_SOUND_CLIP_GOLD_PIECES, LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP, LF_SOUND_CLIP_ARROW_HIT,
		LF_SOUND_CLIP_EQUIP_LEATHER, LF_SOUND_CLIP_EQUIP_PLATE, LF_SOUND_CLIP_PLAYER_DOOR_BASH,
		LF_SOUND_CLIP_ACTIVATE_LOCK_UNLOCK, LF_SOUND_CLIP_BODY_FALL
	};
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(GError) error = NULL;
	guint count;
	guint empty;
	guint i;

	if (require_arena2() == NULL)
		return;

	vfs = lf_vfs_new(arena2);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);
	count = lf_sound_library_get_count(library);
	g_assert_cmpuint(count, >=, 450);

	/* every record is a WAV image libregnum can read (no device needed) */
	empty = 0;
	for (i = 0; i < count; i++) {
		g_autoptr(GBytes) wav = NULL;
		g_autoptr(LrgWaveData) wave = NULL;
		const guint8 *data;
		gsize size;

		wav = lf_sound_library_get_wav(library, (gint)i, &error);
		g_assert_no_error(error);
		data = (const guint8 *)g_bytes_get_data(wav, &size);
		if (size <= LF_SND_WAV_HEADER_SIZE) {
			empty++;
			continue;
		}
		wave = lrg_wave_data_new_from_memory(".wav", data, size, &error);
		g_assert_no_error(error);
		g_assert_nonnull(wave);
		g_assert_cmpfloat_with_epsilon(lrg_wave_data_get_duration(wave),
		                               lf_sound_library_get_duration(library, (gint)i), 1e-3);
	}
	g_assert_cmpuint(empty, <, 20);

	/* the clips librefall requests are real sounds */
	for (i = 0; i < G_N_ELEMENTS(named); i++) {
		g_assert_cmpint(named[i], <, (gint)count);
		g_assert_cmpfloat(lf_sound_library_get_duration(library, named[i]), >, 0.0);
		g_assert_nonnull(lf_sound_clip_get_name(named[i]));
	}
	g_assert_cmpint(lf_sound_library_get_clip_for_id(library,
		lf_snd_file_get_record_id(lf_sound_library_get_snd_file(library),
		                          LF_SOUND_CLIP_NORMAL_DOOR_OPEN)), ==, LF_SOUND_CLIP_NORMAL_DOOR_OPEN);
}

static void
on_audio_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	g_array_append_val((GArray *)user_data, clip);
}

/*
 * Privateer's Hold: the action records' sound ids resolve to clips, the
 * player's footsteps on its floors are stone, and every requested clip
 * exists.
 */
static void
test_audio_privateers_hold(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfSoundLibrary) library = NULL;
	g_autoptr(LfSoundEvents) events = NULL;
	g_autoptr(GArray) heard = NULL;
	g_autoptr(GError) error = NULL;
	LfScene *scene;
	LfMotorInput input;
	guint sounding;
	guint steps;
	guint turn;
	guint i;

	if (require_arena2() == NULL)
		return;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	library = lf_sound_library_new(vfs, &error);
	g_assert_no_error(error);
	heard = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_audio_sound), heard);
	events = lf_sound_events_new(session, library);

	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);

	/* action records with a sound id map to a clip */
	scene = lf_world_get_scene(lf_session_get_world(session));
	sounding = 0;
	for (i = 0; i < lf_scene_get_object_count(scene); i++) {
		const LfSceneObjectAction *action;

		action = lf_scene_object_get_action(lf_scene_get_object(scene, i));
		if (action == NULL || action->sound_index <= 0)
			continue;
		if (lf_sound_library_get_clip_for_id(library, (guint32)action->sound_index) >= 0)
			sounding++;
	}
	g_test_message("Privateer's Hold: %u actions with a sound", sounding);
	g_assert_cmpuint(sounding, >, 0);

	/* walk around for a while, turning at walls: stone footsteps */
	memset(&input, 0, sizeof(input));
	input.forward = 1.0f;
	lf_session_set_player_input(session, &input);
	for (turn = 0; turn < 8; turn++) {
		lf_session_set_player_look(session, (gfloat)(turn * 45), 0.0f);
		g_assert_true(lf_session_run_headless(session, 90, &error));
	}
	lf_session_set_player_input(session, NULL);

	steps = 0;
	for (i = 0; i < heard->len; i++) {
		gint clip;

		clip = g_array_index(heard, gint, i);
		g_assert_cmpint(clip, <, (gint)lf_sound_library_get_count(library));
		g_assert_cmpfloat(lf_sound_library_get_duration(library, clip), >, 0.0);
		if (clip == LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1 || clip == LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2)
			steps++;
	}
	g_test_message("Privateer's Hold: %u sounds, %u footsteps", heard->len, steps);
	g_assert_cmpuint(steps, >, 0);
}

/* --- UI (U3.7): the M3 windows on the user's art --- */

/*
 * test_ui_m3_windows:
 * The window art decodes at the sizes the layouts assume; the windows
 * install on a real session (classic skin), open, and the paper doll's
 * body and head land inside the 110x184 doll.
 */
static void
test_ui_m3_windows(void)
{
	static const struct {
		const gchar *source;
		guint        width;
		guint        height;
	} art[] = {
		{ "classic:INVE00I0.IMG", 320, 200 },
		{ "classic:INVE01I0.IMG", 320, 200 },
		{ "classic:DIE_00I0.IMG", 320, 200 },
		{ "classic:INVE00I0.IMG#226,58,31,14", 31, 14 },
		{ "classic:SCBG00I0.IMG#8,7,110,184", 110, 184 }
	};
	static const gchar *const doll_parts[] = { "InventoryWindowDollBody", "InventoryWindowDollHead" };
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfUiSkinClassic *classic;
	LfUiRect doll;
	guint width;
	guint height;
	guint i;

	if (require_arena2() == NULL)
		return;
	saves = g_dir_make_tmp("lf-arena2-saves-XXXXXX", NULL);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "saves-dir", saves, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	ui = lf_ui_manager_new(config, hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, lf_session_get_assets(session), &error));
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(lf_ui_manager_get_skin(ui));
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		if (!lf_ui_skin_classic_get_image_size(classic, art[i].source, &width, &height, &error))
			g_error("%s: %s", art[i].source, error->message);
		g_assert_cmpuint(width, ==, art[i].width);
		g_assert_cmpuint(height, ==, art[i].height);
	}
	/* the list arrows: 9 wide, both arrows (rows 0..15 and 136..151) inside */
	for (i = 0; i < 2; i++) {
		g_assert_true(lf_ui_skin_classic_get_image_size(classic, i == 0 ? "classic:INVE06I0.IMG"
		                                                : "classic:INVE07I0.IMG",
		                                                &width, &height, &error));
		g_assert_cmpuint(width, >=, 9);
		g_assert_cmpuint(height, >=, 152);
	}
	/* the options panel fits under the 40-pixel offset; the container icons exist */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:OPTN00I0.IMG",
	                                                &width, &height, &error));
	g_test_message("OPTN00I0.IMG: %ux%u", width, height);
	g_assert_cmpuint(width, <=, 320);
	g_assert_cmpuint(height, <=, 160);
	for (i = 0; i <= 10; i++) {
		g_autofree gchar *icon = g_strdup_printf("cif:INVE16I0.CIF/%u/0", i);

		if (!lf_ui_skin_classic_get_image_size(classic, icon, &width, &height, &error))
			g_error("%s: %s", icon, error->message);
	}

	/* the windows on the real session */
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_INVENTORY));
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_true(lf_ui_frame_get_rect(lf_ui_manager_get_frame(ui, "InventoryWindowPaperDoll"), &doll));
	for (i = 0; i < G_N_ELEMENTS(doll_parts); i++) {
		LfUiFrame *part;
		LfUiRect rect;

		part = lf_ui_manager_get_frame(ui, doll_parts[i]);
		g_assert_true(lf_ui_frame_is_shown(part));
		g_assert_true(lf_ui_frame_get_rect(part, &rect));
		g_test_message("%s: %.0f,%.0f %.0fx%.0f in the doll", doll_parts[i],
		               (gdouble)(rect.x - doll.x), (gdouble)(rect.y - doll.y),
		               (gdouble)rect.width, (gdouble)rect.height);
		g_assert_cmpfloat(rect.x, >=, doll.x);
		g_assert_cmpfloat(rect.y, >=, doll.y);
		g_assert_cmpfloat(rect.x + rect.width, <=, doll.x + doll.width);
		g_assert_cmpfloat(rect.y + rect.height, <=, doll.y + doll.height);
	}
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_PAUSE));
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_true(lf_ui_windows_handle_action(ui, "pause"));
	g_assert_false(lf_ui_windows_any_open(ui));

	/* the save and load windows over a real save of this session */
	g_assert_true(lf_save_game_save(lf_session_get_save_game(session), "arena2-ui",
	                                LF_SAVE_KIND_MANUAL, "Arena2 UI", &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SAVE));
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "SaveLoadWindowMain")));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "SaveLoadWindowNameBackground")));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
	                "SaveLoadWindowGo"))), ==, "Save");
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_LOAD));
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_false(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_SAVE));
	g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
	                "SaveLoadWindowGo"))), ==, "Load");
	{
		LfUiFrame *slot;

		/* the slot is listed under its description; picking it shows details */
		slot = lf_ui_manager_get_frame(ui, "SaveLoadWindowSlot0");
		g_assert_true(lf_ui_frame_is_shown(slot));
		g_assert_cmpstr(lf_ui_button_get_text(LF_UI_BUTTON(slot)), ==, "Arena2 UI");
		g_assert_true(lf_ui_button_click(LF_UI_BUTTON(slot), 0));
		g_test_message("load window details: %s / %s",
		               lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
		                   "SaveLoadWindowDetail1"))),
		               lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
		                   "SaveLoadWindowDetail2"))));
		g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
		                "SaveLoadWindowDetail2"))), ==, "Privateer's Hold");
	}
	/* loading the slot from the window closes every window */
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "SaveLoadWindowGo")), 0));
	g_assert_false(lf_ui_windows_any_open(ui));
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);
	g_assert_true(lf_save_game_delete_slot(lf_session_get_save_game(session), "arena2-ui", &error));
	g_assert_no_error(error);

	g_clear_object(&ui);
	g_clear_object(&session);
	g_rmdir(saves);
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

/* --- U5.2a (m5-effects-a): Destruction and Restoration against SPELLS.STD --- */

/* the classic groups of DFU's Effects/Destruction and Effects/Restoration */
static gboolean
effects_a_group(gint type)
{
	switch (type) {
	case 1:   /* continuous damage */
	case 3:   /* cure */
	case 4:   /* damage */
	case 5:   /* disintegrate */
	case 7:   /* drain */
	case 9:   /* fortify attribute */
	case 10:  /* heal */
	case 11:  /* transfer */
	case 18:  /* regenerate */
	case 20:  /* spell absorption */
	case 26:  /* free action */
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * every slot of the user's standard spells in the two schools maps to a
 * registered effect, and every spell made only of them converts and
 * lands on a synthetic pair of players (self spells on the caster)
 * without failing
 */
static void
test_m5_effects_a(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GError) error = NULL;
	guint slots;
	guint whole;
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
	registry = lf_effect_registry_new_builtin();
	lf_effect_registry_set_standard_spells(registry, spells);

	slots = 0;
	whole = 0;
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record;
		gboolean only_ours;
		guint e;

		record = lf_spells_std_get_record(spells, i);
		only_ours = TRUE;
		for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++) {
			const LfSpellEffect *slot;
			g_autoptr(LfEffectEntry) entry = NULL;

			slot = lf_spell_record_get_effect(record, e);
			if (slot->type < 0)
				continue;
			if (!effects_a_group(slot->type)) {
				only_ours = FALSE;
				continue;
			}
			entry = lf_effect_registry_record_to_entry(registry, slot);
			if (entry == NULL)
				g_error("spell %u '%s' slot %u (%d/%d) has no effect", record->index,
				        record->name, e, slot->type, slot->subtype);
			slots++;
		}
		if (!only_ours)
			continue;

		/* the whole spell converts and lands */
		{
			g_autoptr(LfEffectBundleSettings) settings = NULL;
			g_autoptr(LfEffectBundle) bundle = NULL;
			g_autoptr(LfPlayer) caster = NULL;
			g_autoptr(LfPlayer) target = NULL;
			LfEntity *host;
			guint r;

			settings = lf_effect_registry_classic_spell_settings(registry, record->index, &error);
			g_assert_no_error(error);
			caster = lf_player_new("Caster", NULL);
			target = lf_player_new("Target", NULL);
			host = settings->target == LF_EFFECT_TARGET_CASTER ? LF_ENTITY(caster) :
			       LF_ENTITY(target);
			bundle = lf_effect_bundle_new(settings, LF_ENTITY(caster));
			lf_effect_manager_receive_spell(lf_entity_get_effects(host), bundle);
			for (r = 0; r < 5; r++) {
				lf_effect_manager_magic_round(lf_entity_get_effects(host));
				lf_effect_manager_update(lf_entity_get_effects(host), 0.1);
			}
			whole++;
		}
	}
	g_test_message("SPELLS.STD: %u Destruction/Restoration slots mapped, %u spells of only "
	               "those cast", slots, whole);
	g_assert_cmpuint(slots, >, 0);
}

/* --- U5.2c (m5-effects-c): enchantments, curses, artifacts on real data --- */

/* the SPELLS.STD of the install, NULL (and a skip) without one */
static LfSpellsStd *
effects_c_spells(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellsStd *spells;

	path = lf_spells_std_find(arena2);
	if (path == NULL) {
		g_test_skip("SPELLS.STD is absent from this install");
		return NULL;
	}
	spells = lf_spells_std_new_from_file(path, &error);
	g_assert_no_error(error);
	return spells;
}

/*
 * Every spell the cast-when enchantments offer (enchantment-effects.yaml)
 * and every curse spell (diseases.yaml) exists in the user's SPELLS.STD,
 * so the item maker offers DFU's full lists; with the spells loaded the
 * effects' settings name them after the user's data.
 */
static void
test_effects_c_spells(void)
{
	static const gchar *const keys[] = { "CastWhenUsed", "CastWhenHeld", "CastWhenStrikes" };
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GArray) common = NULL;
	guint offered;
	guint k;
	guint i;

	if (require_arena2() == NULL)
		return;
	spells = effects_c_spells();
	if (spells == NULL)
		return;

	offered = 0;
	for (k = 0; k < G_N_ELEMENTS(keys); k++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GVariant) list = NULL;

		path = g_strdup_printf("%s/spells", keys[k]);
		list = lf_tables_lookup(lf_tables_get_default(), "enchantment-effects", path);
		g_assert_nonnull(list);
		for (i = 0; i < g_variant_n_children(list); i++) {
			g_autofree gchar *id_path = NULL;
			const LfSpellRecord *record;
			gint id;

			id_path = g_strdup_printf("%s/spells/%u/0", keys[k], i);
			id = lf_effects_c_table_int("enchantment-effects", id_path, -1);
			record = lf_spells_std_lookup(spells, id);
			g_assert_nonnull(record);
			g_assert_cmpstr(record->name, !=, "");
			g_assert_cmpint(lf_effects_c_enchantment_cost(keys[k], id), >, 0);
			offered++;
		}
	}
	g_assert_cmpuint(offered, ==, 36 + 25 + 12);

	/* the curses' spells */
	g_assert_nonnull(lf_spells_std_lookup(spells,
	                                      lf_effects_c_table_int("diseases", "lycanthropy/spell", -1)));
	common = lf_effects_c_table_ints("diseases", "vampirism/common-spells");
	g_assert_cmpuint(common->len, ==, 3);
	for (i = 0; i < common->len; i++)
		g_assert_nonnull(lf_spells_std_lookup(spells, g_array_index(common, gint, i)));
	for (i = 150; i <= 158; i++) {
		g_autofree gchar *path = NULL;
		g_autoptr(GArray) clan = NULL;
		guint j;

		path = g_strdup_printf("vampirism/clan-spells/%u", i);
		clan = lf_effects_c_table_ints("diseases", path);
		for (j = 0; j < clan->len; j++)
			g_assert_nonnull(lf_spells_std_lookup(spells, g_array_index(clan, gint, j)));
	}
	g_test_message("enchantments offer %u standard spells", offered);
}

/*
 * Every enchantment of every MAGIC.DEF template is one the Enchanting and
 * Special effects implement (DFU leaves vision and walking problems
 * unimplemented): its classic type maps to a registered effect, a spell
 * parameter to a standard spell, an artifact power to its effect key.
 */
static void
test_effects_c_magic_def(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) by_type = NULL;
	g_auto(GStrv) keys = NULL;
	LfEffectRegistry *registry;
	guint mapped;
	guint powers;
	guint i;

	if (require_arena2() == NULL)
		return;
	spells = effects_c_spells();
	if (spells == NULL)
		return;
	path = data_path("MAGIC.DEF");
	magic = lf_magic_def_new_from_file(path, &error);
	g_assert_no_error(error);

	/* classic type -> enchantment effect key, from the effects' offers */
	registry = lf_effect_registry_get_default();
	by_type = g_hash_table_new(g_direct_hash, g_direct_equal);
	keys = lf_effect_registry_get_keys(registry);
	for (i = 0; keys[i] != NULL; i++) {
		g_autoptr(GPtrArray) offers = NULL;

		offers = lf_effect_get_enchantment_settings(lf_effect_registry_get_template(registry,
		                                                                            keys[i]));
		if (offers != NULL && offers->len > 0)
			g_hash_table_insert(by_type, GINT_TO_POINTER(
				((const LfEnchantmentSettings *)g_ptr_array_index(offers, 0))->classic_type),
				keys[i]);
	}
	/* the spell enchantments offer nothing without a session's spells */
	g_hash_table_insert(by_type, GINT_TO_POINTER(LF_ENCHANTMENT_TYPE_CAST_WHEN_USED), "CastWhenUsed");
	g_hash_table_insert(by_type, GINT_TO_POINTER(LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD), "CastWhenHeld");
	g_hash_table_insert(by_type, GINT_TO_POINTER(LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES),
	                    "CastWhenStrikes");
	g_hash_table_insert(by_type, GINT_TO_POINTER(LF_ENCHANTMENT_TYPE_SOUL_BOUND), "SoulBound");

	mapped = 0;
	powers = 0;
	for (i = 0; i < lf_magic_def_get_count(magic); i++) {
		const LfMagicItemTemplate *t;
		guint e;

		t = lf_magic_def_get_template(magic, i);
		for (e = 0; e < LF_MAGIC_ITEM_ENCHANTMENT_COUNT; e++) {
			gint type;
			gint param;

			type = t->enchantment_types[e];
			param = t->enchantment_params[e];
			if (type < 0 || type == LF_ENCHANTMENT_TYPE_VISION_PROBLEMS ||
			    type == LF_ENCHANTMENT_TYPE_WALKING_PROBLEMS)
				continue;
			if (type == LF_ENCHANTMENT_TYPE_SPECIAL_ARTIFACT_EFFECT) {
				const gchar *key;

				g_assert_cmpint(param, >=, 0);
				g_assert_cmpint(param, <, LF_EFFECTS_C_ARTIFACT_COUNT);
				key = lf_effects_c_artifact_key(param);
				if (key != NULL) {
					g_assert_true(lf_effect_registry_has_key(registry, key));
					powers++;
				}
				continue;
			}
			g_assert_nonnull(g_hash_table_lookup(by_type, GINT_TO_POINTER(type)));
			if (type <= LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES)
				g_assert_nonnull(lf_spells_std_lookup(spells, param));
			mapped++;
		}
	}
	g_assert_cmpuint(mapped, >, 0);
	g_assert_cmpuint(powers, >=, 9);
	g_test_message("MAGIC.DEF: %u enchantments mapped, %u artifact powers", mapped, powers);
}

/* --- U4.8 (m4-video): cinematics through LfVideoPlayer --- */

/*
 * the intro (DFU's new game wizard order) opens through the VFS, shows
 * frames of at most 320x200 that change, carries sound, and its first seconds play
 * headless at 30 Hz
 */
static void
test_m4_video_intro(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	const gchar * const *names;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	names = lf_front_end_get_intro_videos();
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(LfVideoPlayer) player = NULL;
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) first = NULL;
		gboolean changed;
		guint width;
		guint height;
		guint step;

		player = lf_video_player_new_from_vfs(vfs, names[i], &error);
		g_assert_no_error(error);
		lf_video_player_get_size(player, &width, &height);
		/* ANIM*.VID are 320x200; DAG2.VID is narrower */
		g_assert_cmpuint(width, >, 0);
		g_assert_cmpuint(width, <=, 320);
		g_assert_cmpuint(height, >, 0);
		g_assert_cmpuint(height, <=, 200);
		g_assert_cmpfloat(lf_video_player_get_duration(player), >, 1.0);
		g_assert_cmpuint(lf_video_player_get_audio_length(player), >, 0);
		first = g_bytes_ref(lf_video_player_get_frame_rgba(player));
		g_assert_cmpuint(g_bytes_get_size(first), ==, (gsize)width * height * 4);

		/* three seconds at 30 Hz: the clock moves, frames follow it */
		changed = FALSE;
		for (step = 0; step < 90 && !lf_video_player_is_finished(player); step++) {
			guint frame;

			lf_video_player_advance(player, 1.0 / 30.0);
			frame = lf_video_player_get_frame_index(player);
			g_assert_cmpfloat(lf_video_player_get_position(player), >=,
			                  lf_video_player_get_frame_start(player, frame));
			if (!g_bytes_equal(first, lf_video_player_get_frame_rgba(player)))
				changed = TRUE;
		}
		g_assert_cmpuint(lf_video_player_get_frame_index(player), >, 0);
		g_assert_true(changed);
		g_test_message("%s: %ux%u, %u frames, %.2f s, frame %u after %.2f s",
		               names[i], width, height, lf_video_player_get_frame_count(player),
		               lf_video_player_get_duration(player),
		               lf_video_player_get_frame_index(player),
		               lf_video_player_get_position(player));
	}

	/* the sequence plays all three, skipping each after its first frames */
	{
		g_autoptr(LfVideoSequence) sequence = NULL;
		guint steps;

		sequence = lf_video_sequence_new(vfs, NULL, names);
		steps = 0;
		while (lf_video_sequence_advance(sequence, 1.0 / 30.0)) {
			LfVideoPlayer *current;

			current = lf_video_sequence_get_current(sequence);
			if (current != NULL && lf_video_player_get_frame_index(current) >= 5)
				lf_video_sequence_skip(sequence);
			g_assert_cmpuint(++steps, <, 10000);
		}
		g_assert_cmpuint(lf_video_sequence_get_played_count(sequence), ==, 3);
		g_assert_true(lf_video_sequence_was_skipped(sequence));
	}
}

/* every VID and FLC plays to its end headless (all frames decoded) */
static void
test_m4_video_all(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GPtrArray) names = NULL;
	gdouble total;
	guint i;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	names = list_files("*.VID");
	g_ptr_array_extend_and_steal(names, list_files("*.FLC"));
	total = 0.0;
	for (i = 0; i < names->len; i++) {
		const gchar *name = (const gchar *)names->pdata[i];
		g_autoptr(LfVideoPlayer) player = NULL;
		g_autoptr(GError) error = NULL;
		guint steps;

		player = lf_video_player_new_from_vfs(vfs, name, &error);
		if (error != NULL)
			g_error("%s: %s", name, error->message);
		steps = 0;
		while (!lf_video_player_is_finished(player)) {
			lf_video_player_advance(player, 0.25);
			g_assert_cmpuint(++steps, <, 100000);
		}
		g_assert_false(lf_video_player_was_skipped(player));
		g_assert_cmpuint(lf_video_player_get_frame_index(player), ==,
		                 lf_video_player_get_frame_count(player) - 1);
		total += lf_video_player_get_duration(player);
	}
	g_test_message("%u cinematics, %.1f s in all", names->len, total);
}

/* =========================================================================
 * M4 music and ambience (U4.4 / U4.5, m4-music)
 * ========================================================================= */

/*
 * a system SoundFont when one is installed (the candidates of
 * LfMusicPlayer); NULL otherwise
 */
static gchar *
m4_music_soundfont(void)
{
	const gchar * const *candidates;
	guint i;

	candidates = lf_music_player_get_soundfont_candidates();
	for (i = 0; candidates[i] != NULL; i++) {
		if (g_file_test(candidates[i], G_FILE_TEST_IS_REGULAR))
			return g_strdup(candidates[i]);
	}
	return NULL;
}

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
/* little-endian field and chunk helpers of m4_music_sine_sf2() */
static void
m4_sf2_u16(
	GByteArray *b,
	guint       v
){
	guint8 bytes[2];

	bytes[0] = (guint8)(v & 0xff);
	bytes[1] = (guint8)((v >> 8) & 0xff);
	g_byte_array_append(b, bytes, 2);
}

static void
m4_sf2_chunk(
	GByteArray   *b,
	const gchar  *id,
	const guint8 *data,
	guint         size
){
	g_byte_array_append(b, (const guint8 *)id, 4);
	m4_sf2_u16(b, size & 0xffff);
	m4_sf2_u16(b, size >> 16);
	g_byte_array_append(b, data, size);
}

/*
 * m4_music_sine_sf2:
 * Without a system SoundFont the real songs still go through the
 * synthesizer with an invented one-preset bank: a looped sine (the same
 * layout as the hermetic fixture lf_tm4_sf2()).
 */
static GBytes *
m4_music_sine_sf2(void)
{
	g_autoptr(GByteArray) smpl = NULL;
	g_autoptr(GByteArray) pdta = NULL;
	g_autoptr(GByteArray) sdta = NULL;
	GByteArray *riff;
	guint8 record[46];
	guint i;

	smpl = g_byte_array_new();
	for (i = 0; i < 4410; i++)
		m4_sf2_u16(smpl, (guint)(guint16)(gint16)(26000.0 * sin(2.0 * G_PI * (gdouble)(i % 441) / 441.0)));
	for (i = 0; i < 46; i++)
		m4_sf2_u16(smpl, 0);
	sdta = g_byte_array_new();
	g_byte_array_append(sdta, (const guint8 *)"sdta", 4);
	m4_sf2_chunk(sdta, "smpl", smpl->data, smpl->len);

	pdta = g_byte_array_new();
	g_byte_array_append(pdta, (const guint8 *)"pdta", 4);
	{
		guint8 phdr[76];

		memset(phdr, 0, sizeof(phdr));
		memcpy(phdr, "Sine", 4);
		memcpy(phdr + 38, "EOP", 3);
		phdr[38 + 24] = 1;                         /* EOP bag index 1 */
		m4_sf2_chunk(pdta, "phdr", phdr, sizeof(phdr));
	}
	m4_sf2_chunk(pdta, "pbag", (const guint8 *)"\0\0\0\0\1\0\0\0", 8);
	memset(record, 0, sizeof(record));
	m4_sf2_chunk(pdta, "pmod", record, 10);
	m4_sf2_chunk(pdta, "pgen", (const guint8 *)"\x29\0\0\0\0\0\0\0", 8);   /* instrument 0 */
	{
		guint8 inst[44];

		memset(inst, 0, sizeof(inst));
		memcpy(inst, "SineInst", 8);
		memcpy(inst + 22, "EOI", 3);
		inst[22 + 20] = 1;
		m4_sf2_chunk(pdta, "inst", inst, sizeof(inst));
	}
	m4_sf2_chunk(pdta, "ibag", (const guint8 *)"\0\0\0\0\2\0\0\0", 8);
	m4_sf2_chunk(pdta, "imod", record, 10);
	/* sample mode: loop; sample 0; terminal */
	m4_sf2_chunk(pdta, "igen", (const guint8 *)"\x36\0\1\0\x35\0\0\0\0\0\0\0", 12);
	{
		guint8 shdr[92];

		memset(shdr, 0, sizeof(shdr));
		memcpy(shdr, "Sine", 4);
		shdr[24] = 0x3a;                          /* end: 4410, little-endian */
		shdr[25] = 0x11;
		shdr[32] = 0x3a;                          /* loop end: 4410 */
		shdr[33] = 0x11;
		shdr[36] = 0x44;                          /* 44100 Hz */
		shdr[37] = 0xac;
		shdr[40] = 60;                            /* root key */
		shdr[44] = 1;                             /* mono sample */
		memcpy(shdr + 46, "EOS", 3);
		m4_sf2_chunk(pdta, "shdr", shdr, sizeof(shdr));
	}

	riff = g_byte_array_new();
	{
		g_autoptr(GByteArray) body = g_byte_array_new();

		g_byte_array_append(body, (const guint8 *)"sfbk", 4);
		m4_sf2_chunk(body, "LIST", sdta->data, sdta->len);
		m4_sf2_chunk(body, "LIST", pdta->data, pdta->len);
		m4_sf2_chunk(riff, "RIFF", body->data, body->len);
	}
	return g_byte_array_free_to_bytes(riff);
}
#endif

/*
 * Every song of every playlist of data/tables/music.yaml (General MIDI
 * and FM lists) is a MIDI.BSA record that converts to an SMF with loop
 * markers.  With a system SoundFont every one of them also renders
 * through LrgMidiSynth to a non-silent signal.
 */
static void
test_m4_music_playlists(void)
{
	g_autoptr(LfMidiBsa) midi = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfMusic) music = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) checked = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *soundfont = NULL;
	gint playlist;
	guint rendered;
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	g_autoptr(LrgMidiSynth) synth = NULL;
	g_autofree gfloat *buffer = NULL;
#endif

	if (require_arena2() == NULL)
		return;
	path = data_path("MIDI.BSA");
	midi = lf_midi_bsa_new_from_file(path, &error);
	g_assert_no_error(error);
	config = lf_config_new();
	hooks = lf_hook_bus_new();
	music = lf_music_new(config, hooks, lf_tables_get_default());
	checked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	soundfont = m4_music_soundfont();
#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
	synth = lrg_midi_synth_new(LRG_MIDI_SYNTH_DEFAULT_SAMPLE_RATE);
	if (soundfont != NULL) {
		g_assert_true(lrg_midi_synth_load_soundfont(synth, soundfont, &error));
	} else {
		g_autoptr(GBytes) sine = m4_music_sine_sf2();

		g_test_message("no system SoundFont (Fedora: fluid-soundfont-gm): an invented sine bank");
		g_assert_true(lrg_midi_synth_load_soundfont_bytes(synth, sine, &error));
	}
	g_assert_no_error(error);
	buffer = g_new0(gfloat, 2 * 44100);
#else
	g_test_message("libregnum without LrgMidiSynth: synthesis not checked");
#endif

	rendered = 0;
	for (playlist = LF_MUSIC_PLAYLIST_DUNGEON; playlist <= LF_MUSIC_PLAYLIST_KNIGHT; playlist++) {
		guint alternate;

		for (alternate = 0; alternate < 2; alternate++) {
			const gchar * const *songs;
			guint i;

			songs = lf_music_get_playlist_songs(music, (LfMusicPlaylist)playlist, alternate == 1);
			g_assert_nonnull(songs);
			for (i = 0; songs[i] != NULL; i++) {
				g_autoptr(GBytes) smf = NULL;
				g_autoptr(LfSmfInfo) info = NULL;
				gint index;

				if (g_hash_table_contains(checked, songs[i]))
					continue;
				g_hash_table_add(checked, g_strdup(songs[i]));

				index = lf_midi_bsa_find_song(midi, songs[i]);
				if (index < 0)
					g_error("music.yaml: %s is not in MIDI.BSA", songs[i]);
				smf = lf_midi_bsa_get_smf(midi, (guint)index, &error);
				g_assert_no_error(error);
				info = lf_smf_info_new_from_bytes(smf, &error);
				g_assert_no_error(error);
				g_assert_cmpuint(lf_smf_info_get_marker_count(info, LF_HMI_LOOP_START_MARKER), >=, 1);

#ifdef LRG_AUDIO_HAS_MIDI_SYNTH
				if (synth != NULL) {
					gdouble sum;
					guint f;

					g_assert_true(lrg_midi_synth_play(synth, smf, TRUE, 0.0, &error));
					g_assert_no_error(error);
					/* four seconds: some songs start with a rest */
					sum = 0.0;
					for (f = 0; f < 4; f++) {
						guint k;

						lrg_midi_synth_render(synth, buffer, 44100);
						for (k = 0; k < 2 * 44100; k++)
							sum += fabs((gdouble)buffer[k]);
					}
					if (sum <= 0.0)
						g_error("%s renders silence", songs[i]);
					rendered++;
				}
#endif
			}
		}
	}
	g_test_message("%u distinct playlist songs checked, %u rendered",
	               g_hash_table_size(checked), rendered);
	g_assert_cmpuint(g_hash_table_size(checked), >=, 100);
}

/* a session in the opening dungeon: song manager, ambience, then Daggerfall */
static void
test_m4_music_session(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GHashTable) environments = NULL;
	const LfLocationSummary *summary;
	LfMusic *music;
	LfAmbience *ambience;
	LfWorld *world;
	LfBlocksFile *blocks;
	guint r;
	guint l;
	guint bx;
	guint by;
	guint visited;

	if (require_arena2() == NULL)
		return;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, "debug-fixed-dt", 0.0166, "world-view-distance", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	music = lf_session_get_music(session);
	ambience = lf_session_get_ambience(session);
	world = lf_session_get_world(session);

	/* Privateer's Hold: the dungeon list, the dungeon's ambience */
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 120, &error));
	g_assert_cmpint(lf_music_get_current_environment(music), ==, LF_MUSIC_ENVIRONMENT_DUNGEON_INTERIOR);
	g_assert_cmpint(lf_music_get_playlist(music), ==, LF_MUSIC_PLAYLIST_DUNGEON);
	g_assert_true(g_strv_contains(lf_music_get_playlist_songs(music, LF_MUSIC_PLAYLIST_DUNGEON, FALSE),
	                              lf_music_get_song(music)));
	g_assert_cmpint(lf_ambience_get_preset(ambience), ==, LF_AMBIENT_PRESET_DUNGEON);
	g_assert_true(lf_session_run_headless(session, 60 * 40, &error));
	g_assert_cmpuint(lf_ambience_get_played_count(ambience), >=, 1);

	/* Daggerfall: the buildings of the city map to their lists */
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), "Daggerfall", "Daggerfall",
	                                         &r, &l, &error));
	city = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	summary = lf_location_get_summary(city);
	g_assert_true(lf_world_teleport_map_pixel(world, summary->map_pixel_x, summary->map_pixel_y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);

	environments = g_hash_table_new(g_direct_hash, g_direct_equal);
	blocks = lf_world_get_blocks(world);
	visited = 0;
	for (by = 0; by < lf_location_get_height(city); by++) {
		for (bx = 0; bx < lf_location_get_width(city); bx++) {
			g_autoptr(LfRmbBlock) block = NULL;
			const LfRmbBuildingData *data;
			const gchar *name;
			guint index;
			guint count;
			guint subrecords;
			guint record;

			name = lf_blocks_file_check_name(blocks, lf_location_get_block_name(city, bx, by));
			if (name == NULL || !lf_blocks_file_find_block(blocks, name, &index))
				continue;
			block = lf_blocks_file_get_rmb(blocks, index, NULL);
			if (block == NULL)
				continue;
			data = lf_rmb_block_get_building_data(block, &count);
			(void)lf_rmb_block_get_subrecords(block, &subrecords);
			for (record = 0; record < count && record < subrecords; record++) {
				LfMusicEnvironment environment;
				gint type;

				type = (gint)data[record].building_type;
				if (type != LF_BUILDING_TYPE_TEMPLE && type != LF_BUILDING_TYPE_GUILD_HALL &&
				    type != LF_BUILDING_TYPE_TAVERN && type != LF_BUILDING_TYPE_PALACE &&
				    type != LF_BUILDING_TYPE_ARMORER)
					continue;
				if (!lf_world_enter_building(world, city, bx, by, record, -1, &error)) {
					g_clear_error(&error);
					continue;
				}
				visited++;
				environment = lf_music_get_environment(session);
				g_hash_table_add(environments, GINT_TO_POINTER((gint)environment));
				switch (type) {
				case LF_BUILDING_TYPE_TAVERN:
					g_assert_cmpint(environment, ==, LF_MUSIC_ENVIRONMENT_TAVERN);
					break;
				case LF_BUILDING_TYPE_ARMORER:
					g_assert_cmpint(environment, ==, LF_MUSIC_ENVIRONMENT_SHOP);
					break;
				case LF_BUILDING_TYPE_PALACE:
					g_assert_cmpint(environment, ==, LF_MUSIC_ENVIRONMENT_PALACE);
					break;
				case LF_BUILDING_TYPE_GUILD_HALL:
					g_assert_true(environment == LF_MUSIC_ENVIRONMENT_MAGES_GUILD ||
					              environment == LF_MUSIC_ENVIRONMENT_INTERIOR);
					g_assert_cmpint(environment == LF_MUSIC_ENVIRONMENT_MAGES_GUILD, ==,
					                data[record].faction_id == 40);
					break;
				default:
					g_test_message("temple faction %u -> %s", (guint)data[record].faction_id,
					               lf_enum_to_nick(LF_TYPE_MUSIC_ENVIRONMENT, (gint)environment));
					break;
				}
				g_assert_true(lf_world_exit_interior(world, &error));
				g_assert_no_error(error);
			}
		}
	}
	g_test_message("Daggerfall: %u buildings entered", visited);
	g_assert_cmpuint(visited, >=, 5);
	g_assert_true(g_hash_table_contains(environments, GINT_TO_POINTER(LF_MUSIC_ENVIRONMENT_TAVERN)));
	/* the city's temples resolve to an aligned temple list */
	g_assert_true(g_hash_table_contains(environments, GINT_TO_POINTER(LF_MUSIC_ENVIRONMENT_TEMPLE_GOOD)) ||
	              g_hash_table_contains(environments, GINT_TO_POINTER(LF_MUSIC_ENVIRONMENT_TEMPLE_NEUTRAL)) ||
	              g_hash_table_contains(environments, GINT_TO_POINTER(LF_MUSIC_ENVIRONMENT_TEMPLE_BAD)));
}

/* Castle Daggerfall's halls are castle blocks: the castle list, no ambience */
static void
test_m4_music_castle(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	guint r;
	guint l;

	if (require_arena2() == NULL)
		return;

	config = lf_config_new();
	g_object_set(config, "debug-seed", 3, "debug-fixed-dt", 0.0166, "world-view-distance", 1, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	world = lf_session_get_world(session);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	/* the city's dungeon is Castle Daggerfall */
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), "Daggerfall",
	                                         "Daggerfall", &r, &l, &error));
	castle = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_enter_dungeon(world, castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 90, &error));
	g_test_message("Castle Daggerfall entrance: %s",
	               lf_enum_to_nick(LF_TYPE_MUSIC_ENVIRONMENT,
	                               (gint)lf_music_get_current_environment(lf_session_get_music(session))));
	g_assert_cmpint(lf_music_get_current_environment(lf_session_get_music(session)), ==,
	                LF_MUSIC_ENVIRONMENT_CASTLE);
	g_assert_cmpint(lf_music_get_playlist(lf_session_get_music(session)), ==, LF_MUSIC_PLAYLIST_CASTLE);
}

/* =========================================================================
 * M4 lighting (U4.6): the light records of real blocks
 * ========================================================================= */

/*
 * check_lights:
 * Every light of @scene is sane (positive radius below 60 m, positive
 * intensity and colour, flats from TEXTURE.210); returns how many of
 * @kind there are (-1 for any).
 */
static guint
check_lights(
	LfScene *scene,
	gint     kind
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < lf_scene_get_light_count(scene); i++) {
		const LfSceneLight *light;

		light = lf_scene_get_light(scene, i);
		g_assert_cmpfloat(light->radius, >, 0.0f);
		g_assert_cmpfloat(light->radius, <, 60.0f);
		g_assert_cmpfloat(light->intensity, >, 0.0f);
		g_assert_cmpfloat(light->color[0], >, 0.0f);
		if (light->kind == LF_SCENE_LIGHT_KIND_FLAT)
			g_assert_cmpint(light->texture_archive, ==, 210);
		if (kind < 0 || (gint)light->kind == kind)
			count++;
	}
	return count;
}

/* Privateer's Hold: its LIGHT objects become dungeon lights */
static void
test_lighting_privateers_hold(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;
	guint markers;
	guint flats;

	if (!world_open(&w))
		return;
	scene = build(&w, NULL, "Privateer's Hold", TRUE);
	markers = check_lights(scene, LF_SCENE_LIGHT_KIND_MARKER);
	flats = check_lights(scene, LF_SCENE_LIGHT_KIND_FLAT);
	g_test_message("Privateer's Hold: %u LIGHT objects, %u unmatched light flats", markers,
	               flats);
	g_assert_cmpuint(markers, >, 20);
	/* most light flats stand at a LIGHT object (merged) */
	g_assert_cmpuint(flats, <, markers);
	world_close(&w);
}

/* Daggerfall's blocks: every burning light flat a city light */
static void
test_lighting_daggerfall(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfScene) scene = NULL;
	guint lamps;
	guint lights;
	guint i;

	if (!world_open(&w))
		return;
	scene = build(&w, "Daggerfall", "Daggerfall", FALSE);
	lamps = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		guint archive;

		g_assert_true(lf_scene_get_flat(scene, i, &archive, NULL, NULL));
		if (archive == 210)
			lamps++;
	}
	lights = check_lights(scene, LF_SCENE_LIGHT_KIND_FLAT);
	g_test_message("Daggerfall: %u light flats, %u city lights", lamps, lights);
	g_assert_cmpuint(lights, >, 0);
	g_assert_cmpuint(lights, <=, lamps);
	world_close(&w);
}

/* Daggerfall's interiors with lamps: their lights at the Interior reach */
static void
test_lighting_interior(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *names;
	guint n_names;
	guint b;
	guint record;
	guint lit;
	guint r;
	guint l;

	if (!world_open(&w))
		return;
	g_assert_true(lf_maps_file_find_location(w.maps, "Daggerfall", "Daggerfall", &r, &l, &error));
	city = lf_maps_file_get_location(w.maps, r, l, &error);
	g_assert_no_error(error);

	/* the buildings of the city's first blocks */
	names = lf_location_get_block_names(city, &n_names);
	lit = 0;
	for (b = 0; b < n_names && b < 4; b++) {
		g_autoptr(LfRmbBlock) block = NULL;
		guint index;
		guint n_subs;

		if (names[b] == NULL || !lf_blocks_file_find_block(w.blocks, names[b], &index))
			continue;
		block = lf_blocks_file_get_rmb(w.blocks, index, &error);
		g_assert_no_error(error);
		lf_rmb_block_get_subrecords(block, &n_subs);
		for (record = 0; record < n_subs; record++) {
			g_autoptr(LfScene) scene = NULL;
			guint i;

			scene = lf_scene_new(w.assets, w.hooks);
			if (!lf_interior_builder_build(scene, block, record, NULL, &error)) {
				g_clear_error(&error);
				continue;
			}
			check_lights(scene, -1);
			for (i = 0; i < lf_scene_get_light_count(scene); i++)
				g_assert_cmpfloat_with_epsilon(lf_scene_get_light(scene, i)->radius, 10.0f, 1e-3f);
			if (lf_scene_get_light_count(scene) > 0)
				lit++;
		}
	}
	g_test_message("Daggerfall: %u lit interiors in the first blocks", lit);
	g_assert_cmpuint(lit, >, 0);
	world_close(&w);
}

/* --- M4 progression, rest and their windows (U4.3) --- */

/*
 * The quick-start character of the real classes levels up from tallies,
 * rests until healed in Privateer's Hold once its enemies are gone, and
 * the character sheet and rest window art (INFO00I0.IMG, REST00I0.IMG,
 * REST01I0.IMG, REST02I0.IMG) decode at the sizes the layouts assume.
 */
static void
test_m4_progression(void)
{
	static const struct {
		const gchar *source;
		guint        max_width;
		guint        max_height;
	} art[] = {
		{ "classic:INFO00I0.IMG", 320, 200 },
		{ "classic:REST00I0.IMG", 320, 150 },
		{ "classic:REST01I0.IMG", 320, 150 },
		{ "classic:REST02I0.IMG", 320, 150 }
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfUiSkinClassic *classic;
	LfProgression *progression;
	LfRest *rest;
	LfPlayer *player;
	LfCareer *career;
	LfSkill skill;
	guint width;
	guint height;
	guint guard;
	gboolean leveled;
	guint i;

	if (require_arena2() == NULL)
		return;
	saves = g_dir_make_tmp("lf-arena2-saves-XXXXXX", NULL);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "saves-dir", saves, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	progression = lf_session_get_progression(session);
	rest = lf_session_get_rest(session);
	player = lf_session_get_player(session);
	career = lf_entity_get_career(LF_ENTITY(player));
	g_assert_nonnull(career);

	/* --- a fresh character moves freely and has nothing pending --- */
	g_assert_true(lf_session_run_headless(session, 10, &error));
	g_assert_cmpfloat(lf_progression_get_encumbrance_ratio(progression), <, 1.0);
	g_assert_cmpfloat(lf_progression_get_speed_scale(progression), ==, 1.0);
	g_assert_cmpint(lf_player_motor_get_speed_attribute(lf_session_get_player_motor(session)), ==,
	                lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_SPEED));
	g_assert_cmpint(lf_progression_get_bonus_points(progression), ==, 0);

	/* --- tallies of a primary skill reach level 2 and its reward --- */
	skill = career->primary_skills[0];
	guard = 0;
	leveled = FALSE;
	while (lf_entity_get_level(LF_ENTITY(player)) < 2 && guard++ < 100) {
		gint needed;

		needed = lf_formulas_skill_uses_for_advancement(
			lf_entity_get_skill(LF_ENTITY(player), skill),
			lf_formulas_skill_advancement_multiplier(skill), career->advancement_multiplier,
			lf_entity_get_level(LF_ENTITY(player)));
		lf_player_tally_skill(player, skill, needed);
		leveled = lf_progression_check_skills(progression, lf_session_get_random(session));
	}
	g_assert_cmpint(lf_entity_get_level(LF_ENTITY(player)), ==, 2);
	g_assert_true(leveled);
	g_assert_cmpint(lf_progression_get_bonus_points(progression), >=,
	                LF_PROGRESSION_BONUS_POINTS_MIN);

	/* --- resting in Privateer's Hold once its enemies are gone heals --- */
	lf_entity_manager_clear(lf_session_get_entities(session));
	lf_entity_set_health(LF_ENTITY(player), 1);
	g_assert_true(lf_rest_start(rest, session, LF_REST_MODE_UNTIL_HEALED, 0, &error));
	g_assert_no_error(error);
	guard = 0;
	while (lf_rest_is_resting(rest) && guard++ < 100000)
		lf_session_step(session, 1.0 / 60.0);
	g_assert_false(lf_rest_is_resting(rest));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==,
	                lf_entity_get_max_health(LF_ENTITY(player)));
	g_test_message("rested %d hours to heal from 1 to %d health",
	               lf_rest_get_hours_passed(rest), lf_entity_get_max_health(LF_ENTITY(player)));

	/* --- the art and the windows --- */
	ui = lf_ui_manager_new(config, hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, lf_session_get_assets(session), &error));
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(lf_ui_manager_get_skin(ui));
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		if (!lf_ui_skin_classic_get_image_size(classic, art[i].source, &width, &height, &error))
			g_error("%s: %s", art[i].source, error->message);
		g_test_message("%s: %ux%u", art[i].source, width, height);
		g_assert_cmpuint(width, >, 0);
		g_assert_cmpuint(width, <=, art[i].max_width);
		g_assert_cmpuint(height, <=, art[i].max_height);
	}
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 1280, 800);
	/* the pending level-up points open the sheet in level-up mode */
	g_assert_true(lf_ui_windows_handle_action(ui, "character-sheet"));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "CharacterSheetBonus")));
	g_assert_cmpstr(lf_ui_font_string_get_text(LF_UI_FONT_STRING(
	                    lf_ui_manager_get_frame(ui, "CharacterSheetClass"))), ==, career->name);
	g_assert_true(lf_ui_windows_handle_action(ui, "rest"));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_REST));
	g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, "RestWindowMain")));
}

/* ------------------------------------------------------------------ */
/* M4 character creation (U4.2)                                        */
/* ------------------------------------------------------------------ */

/*
 * test_chargen_art:
 * Every picture the creation windows show decodes through the classic
 * skin at its classic size (the 320x200 screens, the popups, the
 * custom class panes, the spinners, the reflex highlight rows), every
 * race's ten heads of both genders and its bodies decode, and the race
 * map TAMRIEL2.IMG holds only the sea and the eight race colours.
 */
static void
test_chargen_art(void)
{
	static const struct {
		const gchar *source;
		guint        width;
		guint        height;
	} art[] = {
		{ "classic:TMAP00I0.IMG", 320, 200 },
		{ "classic:CHGN00I0.IMG", 320, 200 },
		{ "classic:BIOG00I0.IMG", 320, 200 },
		{ "classic:CHAR00I0.IMG", 320, 200 },
		{ "classic:CHAR01I0.IMG", 320, 200 },
		{ "classic:CHAR02I0.IMG", 320, 200 },
		{ "classic:CHAR03I0.IMG", 320, 200 },
		{ "classic:CHAR04I0.IMG", 320, 200 },
		{ "classic:CHAR05I0.IMG", 320, 200 },
		{ "classic:CUST00I0.IMG", 320, 200 },
		{ "classic:BUTN01I0.IMG", 0, 0 },
		{ "classic:BUTN02I0.IMG", 184, 168 },
		{ "classic:CUST01I0.IMG", 168, 198 },
		{ "classic:CUST02I0.IMG", 168, 31 },
		{ "classic:CUST03I0.IMG", 168, 189 },
		{ "classic:CUST08I0.IMG", 24, 9 },
		{ "classic:CHAR02I1.IMG", 0, 0 },
		{ "classic:CHAR03I1.IMG", 0, 0 },
		{ "classic:CHAR05I1.IMG", 66, 45 },
		{ "classic:CHAR05I1.IMG#0,36,66,9", 66, 9 }
	};
	g_autoptr(GError) error = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfUiSkin) skin = NULL;
	g_autoptr(GBytes) map_bytes = NULL;
	g_autoptr(LfImgFile) map = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	LfUiSkinClassic *classic;
	const guint8 *pixels;
	gsize size;
	guint seen[9];
	guint i;
	gint r;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);
	skin = lf_ui_skin_new(LF_UI_SKIN_KIND_CLASSIC, &error);
	g_assert_no_error(error);
	g_assert_true(lf_ui_skin_load(skin, assets, &error));
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(skin);

	/* --- the windows' art; 0 x 0 rows only need to decode --- */
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		guint width;
		guint height;

		if (!lf_ui_skin_classic_get_image_size(classic, art[i].source, &width, &height, &error))
			g_error("%s: %s", art[i].source, error->message);
		g_test_message("%s: %ux%u", art[i].source, width, height);
		g_assert_cmpuint(width, >, 0);
		g_assert_cmpuint(height, >, 0);
		if (art[i].width > 0) {
			g_assert_cmpuint(width, ==, art[i].width);
			g_assert_cmpuint(height, ==, art[i].height);
		}
	}

	/* --- every race's heads (ten per gender), bodies and background --- */
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autoptr(LfRaceTemplate) race = NULL;
		const gchar *files[2];
		const gchar *bodies[3];
		guint f;
		guint face;

		race = lf_race_template_lookup(lf_tables_get_default(), (LfRace)r, &error);
		g_assert_no_error(error);
		files[0] = race->heads_male;
		files[1] = race->heads_female;
		for (f = 0; f < 2; f++) {
			for (face = 0; face < LF_CHARGEN_FACE_COUNT; face++) {
				g_autofree gchar *source = g_strdup_printf("cif:%s/%u/0", files[f], face);
				guint width;
				guint height;

				if (!lf_ui_skin_classic_get_image_size(classic, source, &width, &height, &error))
					g_error("%s: %s", source, error->message);
				g_assert_cmpuint(width, >, 0);
				g_assert_cmpuint(width, <=, 64);
				g_assert_cmpuint(height, <=, 64);
			}
		}
		bodies[0] = race->body_male;
		bodies[1] = race->body_female;
		bodies[2] = race->background;
		for (f = 0; f < 3; f++) {
			g_autofree gchar *source = g_strdup_printf("classic:%s", bodies[f]);
			guint width;
			guint height;

			if (!lf_ui_skin_classic_get_image_size(classic, source, &width, &height, &error))
				g_error("%s: %s", source, error->message);
		}
	}

	/* --- TAMRIEL2.IMG: the sea (0) and the races 1 .. 8, each present --- */
	map_bytes = lf_vfs_map_arena2(vfs, "TAMRIEL2.IMG", &error);
	g_assert_no_error(error);
	map = lf_img_file_new_from_bytes(map_bytes, "TAMRIEL2.IMG", &error);
	g_assert_no_error(error);
	image = lf_img_file_get_image(map);
	g_assert_cmpuint(lf_indexed_image_get_width(image), ==, 320);
	g_assert_cmpuint(lf_indexed_image_get_height(image), ==, 200);
	pixels = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), &size);
	memset(seen, 0, sizeof(seen));
	for (i = 0; i < size; i++) {
		g_assert_cmpuint(pixels[i], <=, 8);
		seen[pixels[i]]++;
	}
	for (i = 1; i <= 8; i++)
		g_assert_cmpuint(seen[i], >, 0);
}

/*
 * test_chargen_data:
 * Creation over the real files: the class questionnaire's answer table
 * is found in FALL.EXE and equals the shipped fallback, all 40
 * questions of TEXT.RSC split into a question with a), b) and c), the
 * race and class descriptions exist, every class's biography answered
 * at random yields a backstory with every macro expanded, every race
 * and gender gets NAMEGEN names, and random characters build players.
 */
static void
test_chargen_data(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfChargen) chargen = NULL;
	g_autoptr(GError) error = NULL;
	guint8 fallback[120];
	guint q;
	gint c;
	gint r;
	guint n;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	chargen = lf_chargen_new(session);
	g_assert_true(lf_chargen_load_data(chargen, &error));
	g_assert_no_error(error);

	/* --- the answer table: FALL.EXE, equal to the fallback --- */
	g_test_message("class questionnaire table: %s", chargen->answer_source);
	g_assert_true(g_str_has_prefix(chargen->answer_source, "fall-exe"));
	g_assert_true(lf_chargen_data_load_answer_table(NULL, lf_tables_get_default(), fallback, NULL,
	                                                &error));
	g_assert_cmpmem(chargen->answer_table, 120, fallback, 120);
	g_assert_true(lf_chargen_has_class_questions(chargen));
	g_assert_true(lf_chargen_has_names(chargen));

	/* --- the 40 questions, each with its three answers --- */
	for (q = 0; q < LF_CHARGEN_QUESTION_POOL; q++) {
		g_auto(GStrv) lines = lf_chargen_data_class_question_lines(chargen->text, q);
		g_autofree gchar *joined = NULL;

		g_assert_nonnull(lines);
		joined = g_strjoinv("\n", lines);
		g_assert_nonnull(strstr(joined, "a)"));
		g_assert_nonnull(strstr(joined, "b)"));
		g_assert_nonnull(strstr(joined, "c)"));
		g_assert_null(strchr(joined, '{'));
	}

	/* --- descriptions --- */
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autofree gchar *text = lf_chargen_data_record_text(chargen,
			lf_chargen_get_race_template(chargen, (LfRace)r)->description_record);

		g_assert_nonnull(text);
		g_assert_cmpuint(strlen(text), >, 20);
	}
	for (c = 0; c < LF_CHARGEN_CLASSIC_CLASSES; c++) {
		g_autofree gchar *text = lf_chargen_data_record_text(chargen,
		                                                     LF_CHARGEN_TEXT_CLASS_DESCRIPTION + c);

		g_assert_nonnull(text);
	}

	/* --- every class: a random biography, its backstory fully expanded --- */
	for (c = 0; c < LF_CHARGEN_CLASSIC_CLASSES; c++) {
		g_autoptr(LfChargen) one = lf_chargen_new(session);
		LfCharacterDocument *doc;
		guint line;

		g_assert_true(lf_chargen_select_race(one, (LfRace)(1 + c % LF_RACE_COUNT), &error));
		g_assert_true(lf_chargen_select_gender(one, c % 2 == 0 ? LF_MOBILE_GENDER_MALE
		                                                       : LF_MOBILE_GENDER_FEMALE, &error));
		g_assert_true(lf_chargen_choose_class_method(one, FALSE, &error));
		g_assert_true(lf_chargen_select_class(one, c, &error));
		g_assert_true(lf_chargen_choose_biography_method(one, FALSE, &error));
		g_assert_no_error(error);
		doc = lf_chargen_get_document(one);
		g_assert_nonnull(doc->biography_effects);
		g_assert_nonnull(doc->backstory);
		g_assert_cmpuint(g_strv_length(doc->backstory), >, 2);
		for (line = 0; doc->backstory[line] != NULL; line++) {
			if (strchr(doc->backstory[line], '%') != NULL)
				g_error("class %d backstory line %u keeps a macro: %s", c, line,
				        doc->backstory[line]);
		}
		g_test_message("class %d (%s): %u effects, %u backstory lines", c, doc->career->name,
		               g_strv_length(doc->biography_effects), g_strv_length(doc->backstory));
	}

	/* --- names for every race and gender --- */
	for (r = LF_RACE_BRETON; r <= LF_RACE_ARGONIAN; r++) {
		g_autoptr(LfChargen) one = lf_chargen_new(session);
		guint g;

		g_assert_true(lf_chargen_select_race(one, (LfRace)r, NULL));
		for (g = 0; g < 2; g++) {
			g_autofree gchar *name = NULL;

			lf_chargen_get_document(one)->gender = g == 0 ? LF_MOBILE_GENDER_MALE
			                                              : LF_MOBILE_GENDER_FEMALE;
			name = lf_chargen_random_name(one);
			g_assert_nonnull(name);
			g_assert_cmpuint(strlen(name), >, 2);
			g_assert_true(g_utf8_validate(name, -1, NULL));
		}
	}

	/* --- random characters become players with their gear --- */
	for (n = 0; n < 24; n++) {
		g_autoptr(LfChargen) one = lf_chargen_new(session);
		g_autoptr(LfPlayer) player = NULL;
		LfCharacterDocument *doc;

		doc = lf_chargen_roll_random(one, &error);
		g_assert_no_error(error);
		player = lf_character_document_create_player(doc, session, &error);
		g_assert_no_error(error);
		g_assert_cmpstr(lf_entity_get_name(LF_ENTITY(player)), ==, doc->name);
		g_assert_cmpint(lf_entity_get_gold(LF_ENTITY(player)), >=, 100);
		g_assert_cmpuint(lf_item_collection_get_count(lf_entity_get_items(LF_ENTITY(player))), >=,
		                 3);
	}
}

/* --- M4 (U4.7): the title menu on the real art, a load from the title --- */

static void
test_m4_front_end(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfSession) writer = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfFrontEnd) front_end = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfUiSkinClassic *classic;
	guint width;
	guint height;

	if (require_arena2() == NULL)
		return;
	saves = g_dir_make_tmp("lf-arena2-frontend-XXXXXX", NULL);
	config = lf_config_new();
	/* the classic title's art (M8's default is the full menu) */
	g_object_set(config, "debug-seed", 1, "saves-dir", saves, "video-intro", FALSE,
	             "ui-main-menu", LF_MAIN_MENU_STYLE_CLASSIC, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);

	/* a save to load from the title */
	writer = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	options->quick_character = TRUE;
	g_assert_true(lf_new_game_start(writer, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_save_game_save(lf_session_get_save_game(writer), "arena2-title",
	                                LF_SAVE_KIND_MANUAL, NULL, &error));
	g_assert_no_error(error);
	g_clear_object(&writer);

	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	ui = lf_ui_manager_new(config, hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, lf_session_get_assets(session), &error));
	g_assert_no_error(error);
	classic = LF_UI_SKIN_CLASSIC(lf_ui_manager_get_skin(ui));
	/* DaggerfallStartWindow's native art is a full screen */
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:PICK03I0.IMG",
	                                                &width, &height, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(width, ==, 320);
	g_assert_cmpuint(height, ==, 200);

	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	front_end = lf_front_end_new(session);
	g_assert_true(lf_front_end_begin(front_end, &error));
	g_assert_no_error(error);
	g_assert_true(lf_front_end_attach_ui(front_end, ui, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_true(lf_ui_frame_is_visible(lf_ui_manager_get_frame(ui, "TitleMenuArt")));
	g_assert_true(lf_ui_frame_is_visible(lf_ui_manager_get_frame(ui, "TitleMenuOptions")));

	/* Load from the title: the save window lists the slot; its Load starts the game */
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, "TitleMenuLoad")), 0));
	g_assert_true(lf_ui_windows_is_open(ui, LF_UI_WINDOW_KIND_LOAD));
	lf_ui_manager_layout(ui, 1280, 800);
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
	              "SaveLoadWindowSlot0")), 0));
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
	              "SaveLoadWindowGo")), 0));
	g_assert_cmpint(lf_front_end_get_stage(front_end), ==, LF_FRONT_END_STAGE_GAME);
	g_assert_false(lf_ui_windows_any_open(ui));
	g_assert_false(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui, LF_UI_TITLE_MENU_NAME)));
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_DUNGEON);

	g_assert_true(lf_save_game_delete_slot(lf_session_get_save_game(session), "arena2-title",
	                                       &error));
	g_assert_no_error(error);
	lf_front_end_detach_ui(front_end);
	g_clear_object(&front_end);
	g_clear_object(&ui);
	g_clear_object(&session);
	g_rmdir(saves);
}

/* --- U5.2b (m5-effects-b): Alteration, Illusion, Mysticism, Thaumaturgy --- */

/* the classic effect groups of the four schools (DFU's ClassicKeys) */
static gboolean
effects_b_group(gint group)
{
	static const gint groups[] = {
		0, 2, 6, 8, 12, 13, 14, 15, 16, 17, 19, 21, 22, 23, 24, 25, 27, 28, 29, 30, 31,
		33, 34, 35, 39, 40, 43, 44
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS(groups); i++) {
		if (groups[i] == group)
			return TRUE;
	}
	return FALSE;
}

/*
 * Every SPELLS.STD effect of the U5.2b schools resolves to an effect, the
 * standard spells using only those convert to bundles, and the TEXT.RSC
 * descriptions the effects name exist in the user's data.
 */
static void
test_m5_effects_b(void)
{
	g_autofree gchar *spells_path = NULL;
	g_autofree gchar *text_path = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfTextRsc) text = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) keys = NULL;
	LfEffectRegistry *registry;
	guint mapped;
	guint i;

	if (require_arena2() == NULL)
		return;
	registry = lf_effect_registry_get_default();

	spells_path = lf_spells_std_find(arena2);
	if (spells_path == NULL) {
		g_test_skip("SPELLS.STD is absent from this install");
		return;
	}
	spells = lf_spells_std_new_from_file(spells_path, &error);
	g_assert_no_error(error);
	mapped = 0;
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record;
		guint slot;

		record = lf_spells_std_get_record(spells, i);
		for (slot = 0; slot < G_N_ELEMENTS(record->effects); slot++) {
			const LfSpellEffect *effect;

			effect = &record->effects[slot];
			if (effect->type < 0 || !effects_b_group(effect->type))
				continue;
			if (lf_effect_registry_get_template_for_record(registry, effect) == NULL)
				g_error("%s: effect %d/%d has no U5.2b template", record->name, effect->type,
				        effect->subtype);
			mapped++;
		}
	}
	g_assert_cmpuint(mapped, >, 0);

	/* the effects' TEXT.RSC records */
	text_path = data_path("TEXT.RSC");
	g_assert_nonnull(text_path);
	text = lf_text_rsc_new_from_file(text_path, &error);
	g_assert_no_error(error);
	keys = lf_effect_registry_get_keys(registry);
	for (i = 0; keys[i] != NULL; i++) {
		const LfEffectProperties *props;
		guint group;

		props = lf_effect_get_properties(lf_effect_registry_get_template(registry, keys[i]));
		lf_magic_reverse_classic_key(props->classic_key, &group, NULL, NULL);
		if (props->classic_key == 0 || !effects_b_group((gint)group) ||
		    props->spellmaker_text == LF_EFFECT_TEXT_NONE)
			continue;
		{
			g_autoptr(GBytes) maker = NULL;
			g_autoptr(GBytes) book = NULL;

			maker = lf_text_rsc_get_record_bytes_by_id(text, (guint)props->spellmaker_text,
			                                           &error);
			g_assert_no_error(error);
			g_assert_nonnull(maker);
			book = lf_text_rsc_get_record_bytes_by_id(text, (guint)props->spellbook_text, &error);
			g_assert_no_error(error);
			g_assert_nonnull(book);
		}
	}
	g_test_message("U5.2b: %u spell effects of SPELLS.STD resolve", mapped);
}

/* --- U5.5 (m5-items): magic items, enchantments, potions --- */

/*
 * every MAGIC.DEF template becomes an item over the real FALL.EXE
 * templates: artifacts (all 23 of DFU's ArtifactsSubTypes) identified,
 * found by their own name, with keyed enchantments; regular items
 * unidentified, enchanted and worth something; every SPELLS.STD spell
 * has a classic casting cost; every potion recipe's ingredients are
 * real ingredient templates
 */
static void
test_m5_magic_items(void)
{
	g_autoptr(LfItemTemplateTable) table = NULL;
	g_autoptr(LfMagicDef) magic = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GArray) keys = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *magic_path = NULL;
	g_autofree gchar *spells_path = NULL;
	guint artifacts;
	guint regular;
	guint recipes;
	guint i;

	if (require_arena2() == NULL)
		return;
	table = real_item_templates();
	if (table == NULL)
		return;
	magic_path = data_path("MAGIC.DEF");
	magic = lf_magic_def_new_from_file(magic_path, &error);
	g_assert_no_error(error);
	spells_path = lf_spells_std_find(arena2);
	if (spells_path != NULL) {
		spells = lf_spells_std_new_from_file(spells_path, &error);
		g_assert_no_error(error);
	}
	random = lf_random_new(5);

	/* --- the templates --- */
	g_assert_cmpuint(lf_magic_items_get_artifact_count(magic), ==, 23);
	artifacts = 0;
	regular = 0;
	for (i = 0; i < lf_magic_def_get_count(magic); i++) {
		const LfMagicItemTemplate *t;
		g_autoptr(LfItem) item = NULL;
		guint e;

		t = lf_magic_def_get_template(magic, i);
		item = lf_magic_items_create_full(magic, i, table, 10, LF_MOBILE_GENDER_MALE, spells,
		                                  NULL, random, &error);
		g_assert_no_error(error);
		g_assert_nonnull(item);
		g_assert_true(lf_item_is_enchanted(item));
		g_assert_cmpint(lf_item_get_max_condition(item), ==, t->uses);
		for (e = 0; e < lf_item_get_enchantment_count(item); e++) {
			gint type;
			gint param;

			g_assert_true(lf_item_get_enchantment(item, e, &type, &param));
			g_assert_nonnull(lf_enchant_classic_effect_key(type, param));
		}
		if (t->type != LF_MAGIC_ITEM_TYPE_REGULAR) {
			artifacts++;
			g_assert_true(lf_item_is_artifact(item));
			g_assert_true(lf_item_is_identified(item));
			g_assert_cmpint(lf_item_get_value(item), ==, t->value);
			g_assert_cmpint(lf_magic_items_find_artifact(magic, t->name), ==, (gint)i);
		} else {
			regular++;
			g_assert_false(lf_item_is_identified(item));
			if (spells != NULL)
				g_assert_cmpint(lf_item_get_value(item), >, 0);
		}
	}
	g_test_message("MAGIC.DEF: %u regular items and %u artifacts created", regular, artifacts);

	/* --- the classic casting cost of every spell --- */
	for (i = 0; spells != NULL && i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *s;

		s = lf_spells_std_get_record(spells, i);
		g_assert_cmpint(lf_enchant_classic_casting_cost(s), >=, 5);
		g_assert_cmpint(lf_enchant_spell_enchant_cost(spells, (gint)s->index), >=, 50);
	}

	/* --- recipes: real ingredient templates --- */
	registry = lf_effect_registry_new_builtin();
	recipes = lf_potion_register_recipes(registry, lf_tables_get_default());
	keys = lf_effect_registry_get_recipe_keys(registry);
	g_assert_cmpuint(keys->len, ==, recipes);
	for (i = 0; i < keys->len; i++) {
		const LfPotionRecipe *recipe;
		guint k;

		recipe = lf_effect_registry_get_recipe(registry, g_array_index(keys, gint, i));
		for (k = 0; k < recipe->ingredient_count; k++) {
			const LfItemTemplate *template;
			LfItemGroup group;

			template = lf_item_template_table_get_template(table, recipe->ingredients[k]);
			g_assert_nonnull(template);
			group = lf_item_template_table_get_group(table, recipe->ingredients[k], NULL);
			g_assert_true(template->is_ingredient || group == LF_ITEM_GROUP_GEMS);
		}
	}
	g_test_message("potion recipes indexed: %u", recipes);

	/* every transcribed recipe, registered or not, names real ingredients */
	{
		g_autoptr(GVariant) rows = NULL;
		gsize r;

		rows = lf_tables_lookup(lf_tables_get_default(), "potion-recipes", "recipes");
		g_assert_nonnull(rows);
		g_assert_cmpuint(g_variant_n_children(rows), ==, 20);
		for (r = 0; r < g_variant_n_children(rows); r++) {
			g_autoptr(GVariant) boxed = NULL;
			g_autoptr(GVariant) row = NULL;
			g_autoptr(GVariant) list = NULL;
			gsize k;

			boxed = g_variant_get_child_value(rows, r);
			row = g_variant_get_variant(boxed);
			list = g_variant_lookup_value(row, "ingredients", G_VARIANT_TYPE("av"));
			g_assert_nonnull(list);
			for (k = 0; k < g_variant_n_children(list); k++) {
				g_autoptr(GVariant) cell = NULL;
				g_autoptr(GVariant) value = NULL;
				const LfItemTemplate *template;
				LfItemGroup group;
				gint index;

				cell = g_variant_get_child_value(list, k);
				value = g_variant_get_variant(cell);
				index = (gint)g_variant_get_int64(value);
				template = lf_item_template_table_get_template(table, index);
				g_assert_nonnull(template);
				group = lf_item_template_table_get_group(table, index, NULL);
				g_assert_true(template->is_ingredient || group == LF_ITEM_GROUP_GEMS);
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* M5 casting (U5.3)                                                    */

static const LfEffectElement casting_elements[] = {
	LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_ELEMENT_COLD, LF_EFFECT_ELEMENT_POISON,
	LF_EFFECT_ELEMENT_SHOCK, LF_EFFECT_ELEMENT_MAGIC
};

/*
 * test_casting_cifs:
 * Every element's cast animation CIF holds the six records FPSSpellCasting
 * shows (one frame each, decodable), fitting the 300 x 200 design, and
 * both hands lay out on the bottom edge of a 1920 x 1080 window.
 */
static void
test_casting_cifs(void)
{
	guint e;

	if (require_arena2() == NULL)
		return;

	for (e = 0; e < G_N_ELEMENTS(casting_elements); e++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(LfCifRciFile) cif = NULL;
		g_autofree gchar *path = NULL;
		const gchar *name;
		gint step;

		name = lf_casting_anim_filename(casting_elements[e]);
		path = data_path(name);
		if (path == NULL)
			g_error("%s: missing", name);
		cif = lf_cif_rci_file_new_from_file(path, &error);
		if (cif == NULL)
			g_error("%s: %s", name, error->message);
		if (lf_cif_rci_file_get_record_count(cif) < 6)
			g_error("%s: %u records", name, lf_cif_rci_file_get_record_count(cif));
		for (step = 0; step < LF_CASTING_ANIM_STEPS; step++) {
			g_autoptr(LfIndexedImage) image = NULL;
			g_autoptr(GError) frame_error = NULL;
			gfloat left[4];
			gfloat right[4];
			guint width;
			guint height;
			gint record;

			record = lf_casting_anim_record(step);
			g_assert_true(lf_cif_rci_file_get_size(cif, (guint)record, &width, &height));
			if (width == 0 || height == 0 || width > 320 || height > 200)
				g_error("%s record %d: %ux%u", name, record, width, height);
			image = lf_cif_rci_file_get_frame(cif, (guint)record, 0, &frame_error);
			if (image == NULL)
				g_error("%s record %d: %s", name, record, frame_error->message);
			lf_casting_hand_layout(casting_elements[e], record, (gint)width, (gint)height,
			                       1920.0f, 1080.0f, FALSE, left, right);
			g_assert_cmpfloat(left[1], >=, 0.0f);
			g_assert_cmpfloat_with_epsilon(left[1] + left[3], 1080.0f, 1e-2f);
			g_assert_cmpfloat(left[0], >=, 0.0f);
			g_assert_cmpfloat(right[0] + right[2], <=, 1920.0f + 1e-2f);
		}
	}
}

/*
 * test_casting_missiles:
 * Each element's missile archive has the flying record 0 and the impact
 * record 1, with frames that decode and a billboard size.
 */
static void
test_casting_missiles(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfAssets) assets = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(GError) error = NULL;
	guint e;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	hooks = lf_hook_bus_new();
	assets = lf_assets_new(vfs, hooks);

	for (e = 0; e < G_N_ELEMENTS(casting_elements); e++) {
		LfTextureFile *file;
		guint archive;
		guint record;

		archive = lf_casting_missile_archive(casting_elements[e]);
		file = lf_assets_get_texture_file(assets, archive, &error);
		if (file == NULL)
			g_error("TEXTURE.%u: %s", archive, error->message);
		g_assert_cmpuint(lf_texture_file_get_record_count(file), >=, 2);
		for (record = 0; record < 2; record++) {
			gfloat width;
			gfloat height;
			guint frames;
			guint frame;

			frames = lf_texture_file_get_frame_count(file, record);
			if (frames == 0)
				g_error("TEXTURE.%u record %u: no frames", archive, record);
			g_assert_true(lf_assets_get_billboard_size(assets, archive, record, &width, &height,
			                                           NULL));
			g_assert_cmpfloat(width, >, 0.0f);
			g_assert_cmpfloat(height, >, 0.0f);
			for (frame = 0; frame < frames; frame++) {
				g_autoptr(GrlImage) image = NULL;

				image = lf_assets_load_texture_image(assets, archive, record, frame, TRUE, &error);
				if (image == NULL)
					g_error("TEXTURE.%u %u/%u: %s", archive, record, frame, error->message);
			}
		}
	}
}

/*
 * test_casting_enemy_spells:
 * Every spell id of data/tables/enemy-spells.yaml (monsters and class
 * sets) is a record of the user's SPELLS.STD.
 */
static void
test_casting_enemy_spells(void)
{
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	gint mobile;
	gint level;
	guint total;

	if (require_arena2() == NULL)
		return;
	path = lf_spells_std_find(arena2);
	if (path == NULL) {
		g_test_skip("this install has no SPELLS.STD");
		return;
	}
	spells = lf_spells_std_new_from_file(path, &error);
	g_assert_no_error(error);

	total = 0;
	for (mobile = 0; mobile < 160; mobile++) {
		for (level = 0; level <= (mobile >= 128 ? 21 : 0); level += 3) {
			g_autoptr(GArray) ids = NULL;
			guint i;

			ids = lf_enemy_spells_get_list(mobile, level, TRUE);
			for (i = 0; i < ids->len; i++) {
				if (lf_spells_std_lookup(spells, (guint)g_array_index(ids, gint, i)) == NULL)
					g_error("enemy %d level %d: spell %d is not in SPELLS.STD", mobile, level,
					        g_array_index(ids, gint, i));
				total++;
			}
		}
	}
	g_assert_cmpuint(total, >, 0);
	g_test_message("enemy spells: %u references found in SPELLS.STD", total);
}

/* ------------------------------------------------------------------ */
/* M5 magic windows (U5.4)                                             */
/* ------------------------------------------------------------------ */

/* the source of a texture frame of the windows */
static const gchar *
m5w_source(
	LfUiManager *ui,
	const gchar *name
){
	return lf_ui_texture_get_source(LF_UI_TEXTURE(lf_ui_manager_get_frame(ui, name)));
}

static void
m5w_click(
	LfUiManager *ui,
	const gchar *name
){
	g_assert_true(lf_ui_button_click(LF_UI_BUTTON(lf_ui_manager_get_frame(ui, name)), 0));
}

/*
 * test_m5_magic_windows:
 * The windows' art decodes at DFU's sizes (the spell icon atlas holds the
 * 69 classic icons), every standard spell of the user's SPELLS.STD shows
 * in the spellbook's buy mode with decodable icons, the starting spells
 * in the spellbook, the effects' TEXT.RSC descriptions with their macros
 * expanded, and the spellmaker's groups and settings editor.
 */
static void
test_m5_magic_windows(void)
{
	static const struct {
		const gchar *source;
		guint        width;
		guint        height;
	} art[] = {
		{ "classic:SPBK00I0.IMG", 259, 164 },
		{ "classic:SPBK01I0.IMG", 259, 164 },
		{ "classic:INFO01I0.IMG?alpha=12", 320, 200 },
		{ "classic:MASK05I0.IMG?alpha=12", 320, 200 },
		{ "classic:MASK00I0.IMG?alpha=12", 320, 200 },
		{ "classic:ITEM00I0.IMG?alpha=12", 320, 200 },
		{ "classic:ITEM01I0.IMG", 81, 36 }
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfUiManager) ui = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfUiSkinClassic *classic;
	LfSpellsStd *spells;
	LfSpellbook *book;
	guint width;
	guint height;
	guint offered;
	guint expected;
	guint described;
	guint i;

	if (require_arena2() == NULL)
		return;
	saves = g_dir_make_tmp("lf-arena2-saves-XXXXXX", NULL);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "saves-dir", saves, "debug-spellmaker-anywhere", TRUE,
	             NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	ui = lf_ui_manager_new(config, hooks);
	g_assert_true(lf_ui_manager_load_skin(ui, lf_session_get_assets(session), &error));
	g_assert_no_error(error);
	g_assert_true(lf_ui_windows_install(ui, session, &error));
	g_assert_no_error(error);
	lf_ui_manager_layout(ui, 320, 200);

	/* the art */
	classic = LF_UI_SKIN_CLASSIC(lf_ui_manager_get_skin(ui));
	for (i = 0; i < G_N_ELEMENTS(art); i++) {
		if (!lf_ui_skin_classic_get_image_size(classic, art[i].source, &width, &height, &error))
			g_error("%s: %s", art[i].source, error->message);
		g_test_message("%s: %ux%u", art[i].source, width, height);
		g_assert_cmpuint(width, ==, art[i].width);
		g_assert_cmpuint(height, ==, art[i].height);
	}

	/* DFU's alternateAlphaIndex 12: the parchment fill of the maker art
	 * is index 12, so a large part of each panel becomes transparent
	 * (the spellmaker's effect list and title: about 60 %), while the
	 * plain decode keeps it opaque */
	for (i = 2; i < 6; i++) {
		g_auto(GStrv) plain = NULL;
		GrlImage *image;
		guint cut;
		guint cut_plain;
		guint x;
		guint y;

		plain = g_strsplit(art[i].source, "?", 2);
		cut = 0;
		cut_plain = 0;
		image = lf_ui_skin_classic_load_image(classic, art[i].source, &error);
		g_assert_no_error(error);
		for (y = 0; y < art[i].height; y++) {
			for (x = 0; x < art[i].width; x++) {
				g_autoptr(GrlColor) pixel = NULL;

				pixel = grl_image_get_pixel(image, (gint)x, (gint)y);
				if (pixel->a == 0)
					cut++;
			}
		}
		image = lf_ui_skin_classic_load_image(classic, plain[0], &error);
		g_assert_no_error(error);
		for (y = 0; y < art[i].height; y++) {
			for (x = 0; x < art[i].width; x++) {
				g_autoptr(GrlColor) pixel = NULL;

				pixel = grl_image_get_pixel(image, (gint)x, (gint)y);
				if (pixel->a == 0)
					cut_plain++;
			}
		}
		g_test_message("%s: %u transparent pixels (%u with index 0)", art[i].source, cut,
		               cut_plain);
		g_assert_cmpuint(cut, >=, art[i].width * art[i].height / 10);
		g_assert_cmpuint(cut, >, cut_plain);
	}
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:ICON00I0.IMG", &width,
	                                                &height, &error));
	g_test_message("ICON00I0.IMG: %ux%u", width, height);
	g_assert_cmpuint(width, ==, 320);
	g_assert_cmpuint((height / (width / 20)) * 20, >=, 69);
	for (i = 0; i < 2; i++) {
		g_assert_true(lf_ui_skin_classic_get_image_size(classic, i == 0 ? "classic:MASK04I0.IMG"
		                                                : "classic:MASK01I0.IMG",
		                                                &width, &height, &error));
		g_test_message("MASK0%uI0.IMG: %ux%u", i == 0 ? 4 : 1, width, height);
		g_assert_cmpuint(width, >=, 40);
		g_assert_cmpuint(height, >=, 80);
	}
	g_assert_true(lf_ui_skin_classic_get_image_size(classic, "classic:PICK00I0.IMG", &width,
	                                                &height, &error));
	g_test_message("PICK00I0.IMG: %ux%u", width, height);
	g_assert_cmpuint(width, >=, 188);

	/* the starting spells are in the book */
	book = lf_entity_get_spellbook(LF_ENTITY(lf_session_get_player(session)));
	g_assert_true(lf_ui_windows_handle_action(ui, "spellbook"));
	if (lf_spellbook_get_count(book) > 0) {
		const gchar *row;

		row = lf_ui_button_get_text(LF_UI_BUTTON(lf_ui_manager_get_frame(ui,
		                                                                 "SpellbookWindowSpell0")));
		g_assert_nonnull(row);
		g_assert_true(g_str_has_suffix(row, lf_spellbook_get_spell(book, 0)->name));
	}
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLBOOK);

	/* buy mode offers every standard spell; each icon decodes, and the
	 * Damage / Heal Health descriptions come from TEXT.RSC */
	spells = lf_magic_get_spells(lf_session_get_magic(session));
	g_assert_nonnull(spells);
	expected = 0;
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		g_autoptr(LfEffectBundleSettings) spell = NULL;
		const LfSpellRecord *record;

		record = lf_spells_std_get_record(spells, i);
		if (record == NULL || record->name == NULL || record->name[0] == '!')
			continue;
		spell = lf_effect_registry_spell_to_bundle_settings(
			lf_magic_get_registry(lf_session_get_magic(session)), record, LF_BUNDLE_TYPE_SPELL,
			NULL);
		if (spell != NULL)
			expected++;
	}
	g_assert_true(lf_ui_spellbook_window_set_buy_mode(ui, TRUE));
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLBOOK));
	offered = 0;
	described = 0;
	for (i = 0; i < expected; i++) {
		g_autofree gchar *row_name = NULL;
		LfUiFrame *row;
		const gchar *group;

		/* the selection stays in view: past the 16th row it is the last */
		row_name = g_strdup_printf("SpellbookWindowSpell%u", MIN(i, 15));
		row = lf_ui_manager_get_frame(ui, row_name);
		if (lf_ui_button_get_text(LF_UI_BUTTON(row)) == NULL)
			break;
		offered++;
		if (!lf_ui_skin_classic_get_image_size(classic, m5w_source(ui, "SpellbookWindowIcon"),
		                                       &width, &height, &error))
			g_error("spell icon %s: %s", m5w_source(ui, "SpellbookWindowIcon"),
			        error->message);
		group = lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
		                                   "SpellbookWindowEffect0Group")));
		if (g_strcmp0(group, "Damage") == 0 || g_strcmp0(group, "Heal") == 0) {
			const gchar *text;

			m5w_click(ui, "SpellbookWindowEffect0");
			text = lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
			                                  "SpellbookWindowPopupText")));
			g_assert_nonnull(text);
			g_assert_null(strstr(text, "%1bm"));
			g_assert_null(strstr(text, "%bdr"));
			if (described == 0)
				g_test_message("%s", text);
			described++;
			m5w_click(ui, "SpellbookWindowPopup");
		}
		/* the arrow steps on to the next offered spell */
		if (offered >= expected)
			break;
		m5w_click(ui, "SpellbookWindowSpellDown");
	}
	g_test_message("buy mode: %u spells offered, %u described", offered, described);
	g_assert_cmpuint(offered, ==, expected);
	g_assert_cmpuint(offered, >, 0);
	g_assert_cmpuint(described, >, 0);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLBOOK);

	/* the spellmaker: groups, the settings editor's TEXT.RSC text */
	g_assert_true(lf_ui_windows_open(ui, LF_UI_WINDOW_KIND_SPELLMAKER));
	m5w_click(ui, "SpellmakerWindowAddEffect");
	for (i = 0; i < 9; i++) {
		LfUiFrame *row;
		g_autofree gchar *name = g_strdup_printf("SpellmakerWindowPickerRow%u", i);

		row = lf_ui_manager_get_frame(ui, name);
		if (g_strcmp0(lf_ui_button_get_text(LF_UI_BUTTON(row)), "Damage") == 0) {
			const gchar *text;

			m5w_click(ui, name);
			m5w_click(ui, "SpellmakerWindowPickerRow0");
			g_assert_true(lf_ui_frame_is_shown(lf_ui_manager_get_frame(ui,
			                                   "SpellmakerWindowEditor")));
			text = lf_ui_font_string_get_text(LF_UI_FONT_STRING(lf_ui_manager_get_frame(ui,
			                                  "SpellmakerWindowEditorDescription")));
			g_assert_nonnull(text);
			g_test_message("%s", text);
			break;
		}
	}
	g_assert_cmpuint(i, <, 9);
	lf_ui_windows_close(ui, LF_UI_WINDOW_KIND_SPELLMAKER);

	g_clear_object(&ui);
	g_clear_object(&session);
	g_rmdir(saves);
}

/* --- M5 integration: every standard spell is castable --- */

/*
 * The contract's bar (lf-dump effects --stats): every spell of the
 * user's SPELLS.STD converts to effects the registry implements, with
 * the one exception Daggerfall Unity shares: the Jumping spell's record
 * names effect type 32, which no effect has (DFU's Jumping is 27/255).
 */
static void
test_m5_all_spells(void)
{
	g_autofree gchar *path = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(GError) error = NULL;
	guint implemented;
	guint i;

	if (require_arena2() == NULL)
		return;
	path = lf_spells_std_find(arena2);
	if (path == NULL) {
		g_test_skip("SPELLS.STD is absent from this install");
		return;
	}
	spells = lf_spells_std_new_from_file(path, &error);
	g_assert_no_error(error);
	registry = lf_effect_registry_new_builtin();
	lf_effect_registry_set_standard_spells(registry, spells);

	implemented = 0;
	for (i = 0; i < lf_spells_std_get_count(spells); i++) {
		const LfSpellRecord *record;
		guint e;

		record = lf_spells_std_get_record(spells, i);
		if (lf_effect_registry_all_effects_implemented(registry, record)) {
			g_autoptr(LfEffectBundleSettings) settings = NULL;

			settings = lf_effect_registry_classic_spell_settings(registry, record->index,
			                                                     &error);
			g_assert_no_error(error);
			g_assert_nonnull(settings);
			implemented++;
			continue;
		}
		/* only the known Jumping record may fail */
		for (e = 0; e < LF_SPELL_EFFECT_COUNT; e++) {
			const LfSpellEffect *slot;

			slot = lf_spell_record_get_effect(record, e);
			if (slot->type >= 0 && slot->type != 32)
				g_error("spell %u '%s' has no implemented effect (slot %u: %d/%d)",
				        record->index, record->name, e, slot->type, slot->subtype);
		}
	}
	g_test_message("SPELLS.STD: %u of %u spells implemented", implemented,
	               lf_spells_std_get_count(spells));
	g_assert_cmpuint(implemented + 1, >=, lf_spells_std_get_count(spells));
}

/* --- M6 society (U6.2): factions, guilds and buildings on the real data --- */

/* the faction table of the user's FACTION.TXT */
static LfFactionTable *
m6_society_factions(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GError) error = NULL;
	LfFactionTable *table;

	vfs = lf_vfs_new(arena2);
	table = lf_faction_table_new_from_vfs(vfs, NULL, &error);
	g_assert_no_error(error);
	return table;
}

static void
test_m6_society_factions(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfFactionTable) twin = NULL;
	g_autoptr(GVariant) state = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LfRandom) random = NULL;
	guint region;
	guint provinces;

	if (require_arena2() == NULL)
		return;
	table = m6_society_factions();
	g_assert_cmpuint(lf_faction_table_get_count(table), >, 300);

	/* the guilds DFU names by id are where it expects them */
	g_assert_cmpint(lf_faction_table_get_guild_group(table, 40), ==, LF_GUILD_GROUP_MAGES_GUILD);
	g_assert_cmpint(lf_faction_table_get_guild_group(table, 41), ==, LF_GUILD_GROUP_FIGHTERS_GUILD);
	g_assert_cmpint(lf_faction_table_get_guild_group(table, 42), ==,
	                LF_GUILD_GROUP_GENERAL_POPULACE);
	g_assert_cmpint(lf_faction_table_get_faction_type(table, 21), ==, LF_FACTION_TYPE_GOD);

	/* most regions have one province faction */
	provinces = 0;
	for (region = 0; region < LF_REGION_COUNT; region++) {
		if (lf_faction_table_get_region_faction(table, (gint)region) > 0)
			provinces++;
	}
	g_assert_cmpuint(provinces, >=, 40);

	/* a guild quest's propagation reaches the whole mages tree */
	lf_faction_table_change_reputation(table, 63, 10, TRUE, "quest");
	g_assert_cmpint(lf_faction_table_get_reputation(table, 40), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, 63), ==, 10);
	g_assert_cmpint(lf_faction_table_get_reputation(table, 60), ==, 5);

	/* a year of politics stays in range and saves */
	random = lf_random_new(1);
	lf_faction_table_advance(table, 1, random);
	lf_faction_table_advance(table, 1 + 518400, random);
	state = lf_faction_table_save_state(table);
	twin = m6_society_factions();
	g_assert_true(lf_faction_table_restore_state(twin, state, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_faction_table_get_power(twin, 41), ==, lf_faction_table_get_power(table, 41));
	g_assert_cmpint(lf_faction_table_get_power(twin, 41), >=, 1);
	g_assert_cmpint(lf_faction_table_get_power(twin, 41), <=, 100);
}

static void
test_m6_society_guilds(void)
{
	g_autoptr(LfFactionTable) table = NULL;
	g_autoptr(LfGuildManager) guilds = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(GArray) services = NULL;
	LfGuild *fighters;
	LfGuild *mages;
	LfGuild *temple;
	gint rank;

	if (require_arena2() == NULL)
		return;
	table = m6_society_factions();
	guilds = lf_guild_manager_new(table, NULL);
	vfs = lf_vfs_new(arena2);

	/* the halls and their people */
	fighters = lf_guild_manager_get_guild(guilds, 41);
	mages = lf_guild_manager_get_guild(guilds, 40);
	g_assert_nonnull(fighters);
	g_assert_nonnull(mages);
	g_assert_true(lf_guild_manager_get_guild(guilds, 849) == fighters);
	g_assert_true(lf_guild_manager_get_guild(guilds, 63) == mages);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, 42), ==, LF_GUILD_KIND_THIEVES_GUILD);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, 108), ==, LF_GUILD_KIND_DARK_BROTHERHOOD);
	g_assert_null(lf_guild_manager_get_guild(guilds, 510));
	/* the eight temples' halls belong to their gods */
	temple = lf_guild_manager_get_guild(guilds, 82);
	g_assert_nonnull(temple);
	g_assert_cmpint(lf_guild_get_faction_id(temple), ==, 21);
	g_assert_true(lf_guild_manager_get_guild(guilds, 21) == temple);
	g_assert_cmpint(lf_guild_get_faction_id(lf_guild_manager_get_guild(guilds, 106)), ==, 33);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, 368), ==, LF_GUILD_KIND_KNIGHTLY_ORDER);
	g_assert_cmpint(lf_guild_manager_get_guild_kind(guilds, 419), ==, LF_GUILD_KIND_WITCHES_COVEN);
	g_assert_null(lf_guild_manager_get_guild(guilds, 844));

	/* every GuildNpcServices faction exists and offers one service */
	services = lf_guild_manager_get_npc_services(guilds, 62);
	g_assert_cmpuint(services->len, ==, 1);
	g_assert_cmpint(g_array_index(services, LfGuildService, 0), ==, LF_GUILD_SERVICE_TELEPORT);
	g_assert_nonnull(lf_faction_table_get_faction(table, 62));
	g_assert_nonnull(lf_faction_table_get_faction(table, 849));
	g_assert_nonnull(lf_faction_table_get_faction(table, 813));

	/* the rank titles of the user's FALL.EXE: ten different words per guild */
	g_assert_true(lf_guild_manager_load_names(guilds, vfs));
	for (rank = 0; rank < LF_GUILD_RANK_COUNT; rank++) {
		gint other;

		g_assert_nonnull(lf_guild_get_rank_title(fighters, rank));
		g_assert_cmpuint(strlen(lf_guild_get_rank_title(fighters, rank)), >, 2);
		for (other = 0; other < rank; other++)
			g_assert_cmpstr(lf_guild_get_rank_title(fighters, rank), !=,
			                lf_guild_get_rank_title(fighters, other));
	}
	/* the first two ranks are shared by the fighters and the mages */
	g_assert_cmpstr(lf_guild_get_rank_title(fighters, 0), ==, lf_guild_get_rank_title(mages, 0));
	g_assert_cmpstr(lf_guild_get_rank_title(fighters, 2), !=, lf_guild_get_rank_title(mages, 2));
	g_assert_nonnull(lf_guild_get_rank_title(temple, 9));
}

static void
test_m6_society_buildings(void)
{
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autoptr(LfLocation) location = NULL;
	g_autoptr(LfFactionTable) factions = NULL;
	g_autoptr(LfBuildingDirectory) directory = NULL;
	g_autoptr(GPtrArray) halls = NULL;
	g_autoptr(GPtrArray) taverns = NULL;
	g_autoptr(GPtrArray) temples = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	g_autoptr(GHashTable) names = NULL;
	guint region;
	guint index;
	guint i;
	gboolean mages_hall;

	if (require_arena2() == NULL)
		return;
	vfs = lf_vfs_new(arena2);
	maps_path = data_path("MAPS.BSA");
	blocks_path = data_path("BLOCKS.BSA");
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);
	g_assert_true(lf_maps_file_find_location(maps, NULL, "Daggerfall", &region, &index, &error));
	location = lf_maps_file_get_location(maps, region, index, &error);
	g_assert_no_error(error);
	factions = m6_society_factions();
	directory = lf_building_directory_new();
	lf_building_directory_set_data(directory, vfs);
	g_assert_true(lf_building_directory_set_location(directory, location, blocks, factions, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_building_directory_get_count(directory), >, 400);

	/* the guild halls are the guilds' and named after them */
	halls = lf_building_directory_find_by_type(directory, LF_BUILDING_TYPE_GUILD_HALL);
	g_assert_cmpuint(halls->len, >=, 2);
	mages_hall = FALSE;
	for (i = 0; i < halls->len; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(halls, i);
		if (info->faction_id == 40) {
			mages_hall = TRUE;
			g_assert_cmpstr(info->name, ==, lf_faction_table_get_name(factions, 40));
		}
	}
	g_assert_true(mages_hall);

	/* the temples after their orders, the taverns two-part names, mostly different */
	temples = lf_building_directory_find_by_type(directory, LF_BUILDING_TYPE_TEMPLE);
	g_assert_cmpuint(temples->len, >=, 1);
	for (i = 0; i < temples->len; i++)
		g_assert_nonnull(((const LfBuildingInfo *)g_ptr_array_index(temples, i))->name);
	taverns = lf_building_directory_find_by_type(directory, LF_BUILDING_TYPE_TAVERN);
	g_assert_cmpuint(taverns->len, >=, 10);
	names = g_hash_table_new(g_str_hash, g_str_equal);
	for (i = 0; i < taverns->len; i++) {
		const LfBuildingInfo *info;

		info = (const LfBuildingInfo *)g_ptr_array_index(taverns, i);
		g_assert_nonnull(info->name);
		g_assert_nonnull(strchr(info->name, ' '));
		g_assert_null(strchr(info->name, '%'));
		g_assert_true(g_str_has_prefix(info->name, "The ") || info->name[0] != '\0');
		g_hash_table_add(names, info->name);
		g_assert_cmpint(lf_building_directory_find_by_name(directory, info->name), !=,
		                LF_BUILDING_KEY_NONE);
	}
	g_assert_cmpuint(g_hash_table_size(names), >, taverns->len / 2);

	/* the qualities lie in 1 .. 20 for every named building */
	for (i = 0; i < lf_building_directory_get_count(directory); i++) {
		const LfBuildingInfo *info;

		info = lf_building_directory_get_building(directory, i);
		if (info->building_type == LF_BUILDING_TYPE_TAVERN ||
		    info->building_type == LF_BUILDING_TYPE_GENERAL_STORE) {
			g_assert_cmpint(info->quality, >=, 1);
			g_assert_cmpint(info->quality, <=, 20);
		}
	}
}

/* ------------------------------------------------------------------ */
/* M6 people (U6.3): static NPCs, townsfolk, the city watch            */
/* ------------------------------------------------------------------ */

/* a session on the real data at noon */
static LfSession *
m6_npcs_session(
	LfConfig  **out_config,
	LfHookBus **out_hooks,
	LfVfs     **out_vfs
){
	g_autoptr(GError) error = NULL;
	LfWorldTime *clock;
	LfSession *session;

	*out_config = lf_config_new();
	g_object_set(*out_config, "debug-seed", 7, "world-view-distance", 1, NULL);
	*out_hooks = lf_hook_bus_new();
	*out_vfs = lf_vfs_new(arena2);
	session = lf_session_new(*out_config, *out_hooks, *out_vfs, &error);
	g_assert_no_error(error);
	clock = lf_session_get_world_time(session);
	lf_world_time_set(clock, 405, 5, 10, 12, 0, 0.0);
	return session;
}

/* the location named @name in @region_name, NULL when absent */
static LfLocation *
m6_npcs_location(
	LfSession   *session,
	const gchar *region_name,
	const gchar *name
){
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;
	guint r;
	guint l;

	maps = lf_world_get_maps(lf_session_get_world(session));
	if (!lf_maps_file_find_location(maps, region_name, name, &r, &l, &error))
		return NULL;
	return lf_maps_file_get_location(maps, r, l, &error);
}

/*
 * Daggerfall city: its exterior people stand on their billboards, every
 * one named; by day townsfolk walk the city's grid; the buildings hold
 * their people (a shop or a guild hall among the first blocks).
 */
static void
test_m6_npcs_daggerfall(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationSummary *summary;
	LfNpcManager *npcs;
	LfWorld *world;
	guint statics;
	guint walking;
	guint inside;
	guint i;
	guint bx;
	guint by;
	guint record;

	if (require_arena2() == NULL)
		return;
	session = m6_npcs_session(&config, &hooks, &vfs);
	world = lf_session_get_world(session);
	npcs = lf_session_get_npcs(session);
	city = m6_npcs_location(session, "Daggerfall", "Daggerfall");
	g_assert_nonnull(city);
	summary = lf_location_get_summary(city);
	g_assert_true(lf_world_teleport_map_pixel(world, summary->map_pixel_x, summary->map_pixel_y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	lf_npc_manager_update(npcs, session, 0.0);

	/* --- the static people of the streets (Daggerfall's blocks have
	 * none with a faction; they are checked wherever there are) --- */
	statics = lf_npc_manager_get_count(npcs);
	for (i = 0; i < statics; i++) {
		LfNpc *npc;
		guint index;

		npc = lf_npc_manager_get_npc(npcs, i);
		g_assert_cmpint(lf_npc_get_kind(npc), ==, LF_NPC_KIND_STATIC);
		g_assert_cmpint(lf_npc_get_faction_id(npc), !=, 0);
		g_assert_nonnull(lf_npc_get_name(npc));
		g_assert_true(lf_npc_manager_get_flat_index(npcs, npc, &index));
	}
	g_test_message("Daggerfall: %u static people outside", statics);

	/* --- the grid and the townsfolk --- */
	g_assert_nonnull(lf_npc_manager_get_navigation(npcs));
	g_assert_cmpuint(lf_npc_manager_get_max_population(npcs), ==, 4 * LF_NPC_POPULATION_PER_16_BLOCKS);
	for (i = 0; i < 60 * 30; i++)
		lf_npc_manager_update(npcs, session, 1.0 / 60.0);
	g_assert_cmpuint(lf_npc_manager_get_mobile_count(npcs), >, 0);
	walking = 0;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfMobileNpc *walker;

		walker = lf_npc_manager_get_walker(npcs, lf_npc_manager_get_npc(npcs, i));
		if (walker != NULL) {
			g_assert_nonnull(lf_npc_get_name(lf_mobile_npc_get_npc(walker)));
			if (lf_mobile_npc_get_move_count(walker) > 0)
				walking++;
		}
	}
	g_assert_cmpuint(walking, >, 0);
	g_test_message("Daggerfall: %u townsfolk, %u walked a tile", lf_npc_manager_get_mobile_count(npcs),
	               walking);

	/* --- people inside: the first building with people records --- */
	inside = 0;
	for (by = 0; by < lf_location_get_height(city) && inside == 0; by++) {
		for (bx = 0; bx < lf_location_get_width(city) && inside == 0; bx++) {
			g_autoptr(LfRmbBlock) block = NULL;
			guint n_subs;

			block = lf_npc_load_rmb(lf_world_get_blocks(world), city, bx, by, &error);
			g_assert_no_error(error);
			lf_rmb_block_get_subrecords(block, &n_subs);
			for (record = 0; record < n_subs && inside == 0; record++) {
				guint n_people;

				(void)lf_rmb_block_get_people(block, record, LF_RMB_BLOCK_PART_INTERIOR, &n_people);
				if (n_people == 0 ||
				    !lf_world_enter_building(world, city, bx, by, record, -1, &error)) {
					g_clear_error(&error);
					continue;
				}
				inside = lf_npc_manager_get_count(npcs);
				g_assert_cmpuint(inside, <=, n_people);
				for (i = 0; i < inside; i++) {
					LfNpc *npc;
					guint index;

					npc = lf_npc_manager_get_npc(npcs, i);
					g_assert_cmpint(lf_npc_get_building_key(npc), ==,
					                lf_building_directory_make_key(bx, by, record));
					g_assert_nonnull(lf_npc_get_name(npc));
					g_assert_true(lf_npc_manager_get_flat_index(npcs, npc, &index));
				}
				g_test_message("Daggerfall: %u people in building (%u, %u) %u", inside, bx, by, record);
				g_assert_true(lf_world_exit_interior(world, &error));
				g_assert_no_error(error);
			}
		}
	}
	g_assert_cmpuint(inside, >, 0);
}

/* Castle Daggerfall (the city's dungeon): the court's people, named */
static void
test_m6_npcs_castle(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfLocation) castle = NULL;
	g_autoptr(GError) error = NULL;
	LfNpcManager *npcs;
	guint i;

	if (require_arena2() == NULL)
		return;
	session = m6_npcs_session(&config, &hooks, &vfs);
	npcs = lf_session_get_npcs(session);
	castle = m6_npcs_location(session, "Daggerfall", "Daggerfall");
	g_assert_nonnull(castle);
	g_assert_true(lf_location_has_dungeon(castle));
	g_assert_true(lf_world_enter_dungeon(lf_session_get_world(session), castle, FALSE, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_npc_manager_get_count(npcs), >, 0);
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;

		npc = lf_npc_manager_get_npc(npcs, i);
		g_assert_nonnull(lf_npc_get_name(npc));
		g_assert_cmpint(lf_npc_get_building_key(npc), ==, LF_BUILDING_KEY_NONE);
	}
	g_test_message("Castle Daggerfall: %u people", lf_npc_manager_get_count(npcs));
	g_assert_null(lf_npc_manager_get_navigation(npcs));
}

/* every town of a sample (each 40th location with a city) builds its grid */
static void
test_m6_npcs_grids(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMapsFile) maps = NULL;
	g_autoptr(LfBlocksFile) blocks = NULL;
	g_autofree gchar *maps_path = NULL;
	g_autofree gchar *blocks_path = NULL;
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	guint towns;
	guint walkable_towns;
	guint seen;
	guint r;

	if (require_arena2() == NULL)
		return;
	maps_path = data_path("MAPS.BSA");
	blocks_path = data_path("BLOCKS.BSA");
	maps = lf_maps_file_new_from_file(maps_path, &error);
	g_assert_no_error(error);
	blocks = lf_blocks_file_new_from_file(blocks_path, &error);
	g_assert_no_error(error);

	towns = 0;
	walkable_towns = 0;
	seen = 0;
	for (r = 0; r < lf_maps_file_get_region_count(maps); r++) {
		g_autoptr(LfRegion) region = NULL;
		guint l;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		for (l = 0; l < lf_region_get_location_count(region); l++) {
			g_autoptr(LfLocation) location = NULL;
			g_autoptr(LfCityNavigation) nav = NULL;
			guint width;
			guint height;
			guint x;
			guint y;
			gboolean walkable;

			location = lf_maps_file_get_location(maps, r, l, NULL);
			if (location == NULL || lf_location_get_width(location) == 0)
				continue;
			if (seen++ % 40 != 0)
				continue;
			nav = lf_city_navigation_new(location, blocks, origin, &error);
			g_assert_no_error(error);
			g_assert_nonnull(nav);
			lf_city_navigation_get_size(nav, &width, &height);
			g_assert_cmpuint(width, ==, MIN(lf_location_get_width(location), 8u) * 64u);
			g_assert_cmpuint(height, ==, MIN(lf_location_get_height(location), 8u) * 64u);
			walkable = FALSE;
			for (y = 0; y < height && !walkable; y++) {
				for (x = 0; x < width && !walkable; x++)
					walkable = lf_city_navigation_get_weight(nav, (gint)x, (gint)y) > 0;
			}
			towns++;
			if (walkable)
				walkable_towns++;
		}
	}
	g_assert_cmpuint(towns, >, 10);
	g_assert_cmpuint(walkable_towns, ==, towns);
	g_test_message("%u sampled towns have walkable grids", towns);
}

/* --- M6 economy (U6.5) --- */

/*
 * The furniture of Daggerfall's interiors: its shops hold shelves, its
 * houses private containers, and every piece's bounds lie inside the
 * interior the builder lays out (the economy places props exactly as
 * the interior builder does).
 */
static void
test_m6_economy_furniture(void)
{
	World w = { NULL, NULL, NULL, NULL, NULL };
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	const gchar * const *names;
	guint n_names;
	guint shelves;
	guint containers;
	guint checked;
	guint b;
	guint r;
	guint l;

	if (!world_open(&w))
		return;
	g_assert_true(lf_maps_file_find_location(w.maps, "Daggerfall", "Daggerfall", &r, &l, &error));
	city = lf_maps_file_get_location(w.maps, r, l, &error);
	g_assert_no_error(error);
	names = lf_location_get_block_names(city, &n_names);
	shelves = 0;
	containers = 0;
	checked = 0;
	for (b = 0; b < n_names; b++) {
		g_autoptr(LfRmbBlock) block = NULL;
		const LfRmbBuildingData *data;
		guint index;
		guint n_subs;
		guint n_data;
		guint record;

		if (names[b] == NULL || !lf_blocks_file_find_block(w.blocks, names[b], &index))
			continue;
		block = lf_blocks_file_get_rmb(w.blocks, index, &error);
		g_assert_no_error(error);
		lf_rmb_block_get_subrecords(block, &n_subs);
		data = lf_rmb_block_get_building_data(block, &n_data);
		for (record = 0; record < n_subs && record < n_data; record++) {
			g_autoptr(GArray) pieces = NULL;
			gint type;
			guint i;

			type = (gint)data[record].building_type;
			pieces = lf_economy_collect_furniture(block, record, 1, type, FALSE, w.assets);
			for (i = 0; i < pieces->len; i++) {
				LfEconomyFurniture *f;

				f = &g_array_index(pieces, LfEconomyFurniture, i);
				g_assert_cmpfloat(f->lo[0], <, f->hi[0]);
				g_assert_cmpfloat(f->lo[1], <=, f->hi[1]);
				g_assert_cmpfloat(f->lo[2], <, f->hi[2]);
				if (f->kind == LF_CONTAINER_KIND_SHOP_SHELVES) {
					g_assert_true(lf_economy_is_shop_type(type));
					shelves++;
				} else {
					containers++;
				}
			}

			/* a few interiors: the pieces stand inside the laid out rooms */
			if (pieces->len > 0 && checked < 6) {
				g_autoptr(LfScene) scene = NULL;
				gfloat lo[3];
				gfloat hi[3];

				scene = lf_scene_new(w.assets, w.hooks);
				if (!lf_interior_builder_build(scene, block, record, NULL, &error)) {
					g_clear_error(&error);
					continue;
				}
				lf_scene_get_bounds(scene, lo, hi);
				for (i = 0; i < pieces->len; i++) {
					LfEconomyFurniture *f;
					gint axis;

					f = &g_array_index(pieces, LfEconomyFurniture, i);
					for (axis = 0; axis < 3; axis++) {
						g_assert_cmpfloat(f->lo[axis], >=, lo[axis] - 0.5f);
						g_assert_cmpfloat(f->hi[axis], <=, hi[axis] + 0.5f);
					}
				}
				checked++;
			}
		}
	}
	g_test_message("Daggerfall: %u shelves, %u private containers, %u interiors checked",
	               shelves, containers, checked);
	g_assert_cmpuint(shelves, >, 0);
	g_assert_cmpuint(containers, >, 0);
	g_assert_cmpuint(checked, >, 0);
	world_close(&w);
}

/*
 * Commerce on the user's data: the shop quality texts of TEXT.RSC,
 * shops stocked from the real item templates (an armorer's goods are
 * armor and weapons, a general store sells a horse and a cart), real
 * prices, and a letter of credit made from the real template.
 */
static void
test_m6_economy_session(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfItemCollection) stock = NULL;
	g_autoptr(LfItem) letter = NULL;
	g_autoptr(GError) error = NULL;
	LfEconomy *economy;
	gboolean transport;
	gint quality;
	guint i;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	economy = lf_session_get_economy(session);

	/* PresentShopQuality's records */
	for (quality = 1; quality <= 20; quality += 4) {
		g_auto(GStrv) lines = NULL;

		lines = lf_economy_get_shop_quality_text(economy, quality);
		g_assert_nonnull(lines);
		g_assert_nonnull(lines[0]);
	}

	/* an armorer of quality 20 sells armor and weapons at real prices */
	stock = lf_item_collection_new();
	lf_economy_stock_shop(session, lf_economy_get_random(economy), stock, LF_BUILDING_TYPE_ARMORER, 20);
	g_assert_cmpuint(lf_item_collection_get_count(stock), >, 5);
	for (i = 0; i < lf_item_collection_get_count(stock); i++) {
		LfItem *item;

		item = lf_item_collection_get_item(stock, i);
		g_assert_true(lf_item_get_group(item) == LF_ITEM_GROUP_ARMOR ||
		              lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS);
		g_assert_cmpint(lf_trade_get_price(session, item, LF_TRADE_MODE_BUY, 20, 0), >, 0);
		g_assert_cmpint(lf_trade_get_price(session, item, LF_TRADE_MODE_SELL, 20, 0), <,
		                lf_trade_get_price(session, item, LF_TRADE_MODE_BUY, 20, 0));
	}

	/* a general store always has its horse and cart */
	lf_economy_stock_shop(session, lf_economy_get_random(economy), stock, LF_BUILDING_TYPE_GENERAL_STORE, 1);
	transport = FALSE;
	for (i = 0; i < lf_item_collection_get_count(stock); i++)
		if (lf_item_get_group(lf_item_collection_get_item(stock, i)) == LF_ITEM_GROUP_TRANSPORTATION)
			transport = TRUE;
	g_assert_true(transport);

	/* the letter of credit template */
	letter = lf_economy_new_letter_of_credit(lf_session_get_item_templates(session), 1234);
	g_assert_nonnull(letter);
	g_assert_true(lf_economy_is_letter_of_credit(letter));
	g_assert_cmpint(lf_item_get_value(letter), ==, 1234);

	/* entering a shop of Daggerfall collects its shelves (the interior-enter hook) */
	{
		g_autoptr(LfLocation) city = NULL;
		LfWorld *world;
		const gchar * const *names;
		guint n_names;
		guint width;
		guint b;
		guint r;
		guint l;
		gboolean entered;

		world = lf_session_get_world(session);
		g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), "Daggerfall", "Daggerfall", &r, &l,
		                                         &error));
		city = lf_maps_file_get_location(lf_world_get_maps(world), r, l, &error);
		g_assert_no_error(error);
		names = lf_location_get_block_names(city, &n_names);
		width = MAX(lf_location_get_width(city), 1u);
		entered = FALSE;
		for (b = 0; b < n_names && !entered; b++) {
			g_autoptr(LfRmbBlock) block = NULL;
			const LfRmbBuildingData *data;
			guint index;
			guint n_subs;
			guint n_data;
			guint record;

			if (names[b] == NULL || !lf_blocks_file_find_block(lf_world_get_blocks(world), names[b], &index))
				continue;
			block = lf_blocks_file_get_rmb(lf_world_get_blocks(world), index, &error);
			g_assert_no_error(error);
			lf_rmb_block_get_subrecords(block, &n_subs);
			data = lf_rmb_block_get_building_data(block, &n_data);
			for (record = 0; record < n_subs && record < n_data && !entered; record++) {
				g_autoptr(GArray) pieces = NULL;

				if (!lf_economy_is_shop_type((gint)data[record].building_type))
					continue;
				pieces = lf_economy_collect_furniture(block, record, 1, (gint)data[record].building_type, FALSE,
				                                      NULL);
				if (pieces->len == 0)
					continue;
				if (!lf_world_enter_building(world, city, b % width, b / width, record, -1, &error)) {
					g_clear_error(&error);
					continue;
				}
				g_assert_cmpuint(lf_economy_get_furniture(economy)->len, ==, pieces->len);
				entered = TRUE;
			}
		}
		g_assert_true(entered);
	}
}

/* ------------------------------------------------------------------ */
/* U6.6 (m6-crime): the law against the user's data                    */
/* ------------------------------------------------------------------ */

/* removes a temporary directory tree the test made */
static void
crime_remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = NULL;

		child = g_build_filename(path, entry, NULL);
		if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
			crime_remove_tree(child);
		else
			g_unlink(child);
	}
	g_rmdir(path);
}

/*
 * test_m6_crime_texts:
 * The court's TEXT.RSC records the court window reads (DFU
 * DaggerfallCourtWindow's ids) exist and decode to text.
 */
static void
test_m6_crime_texts(void)
{
	static const guint ids[] = { 550, 551, 8050, 8055, 8060, 8062, 8063, 8064 };
	g_autoptr(LfTextRsc) rsc = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *rsc_path = NULL;
	guint i;

	if (require_arena2() == NULL)
		return;
	rsc_path = data_path("TEXT.RSC");
	g_assert_nonnull(rsc_path);
	rsc = lf_text_rsc_new_from_file(rsc_path, &error);
	g_assert_no_error(error);
	for (i = 0; i < G_N_ELEMENTS(ids); i++) {
		g_autoptr(GPtrArray) tokens = NULL;
		g_auto(GStrv) lines = NULL;

		tokens = lf_text_rsc_get_tokens(rsc, ids[i], &error);
		g_assert_no_error(error);
		g_assert_nonnull(tokens);
		lines = lf_ui_hud_format_text_tokens(tokens, NULL);
		g_assert_nonnull(lines);
		g_assert_nonnull(lines[0]);
		g_test_message("court text %u: %u lines", ids[i], g_strv_length(lines));
	}
}

/*
 * test_m6_crime_town:
 * A new game, then the city of Daggerfall: the law knows the town and
 * its region, the city watch exists in the enemy catalogue, a theft is
 * pursued, the arrest and a guilty plea are served.
 */
static void
test_m6_crime_town(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfLocation) city = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	LfCrimeSystem *law;
	LfWorld *world;
	LfArrivalPoint arrival;
	LfEnemy *guard;
	LfSentence sentence;
	gfloat feet[3];
	guint region;
	guint location;
	gint legal;

	if (require_arena2() == NULL)
		return;
	saves = g_dir_make_tmp("lf-arena2-crime-XXXXXX", NULL);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 3, "saves-dir", saves, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	law = lf_session_get_crime(session);
	world = lf_session_get_world(session);

	/* --- Privateer's Hold is no town --- */
	g_assert_false(lf_crime_is_player_in_town(session, FALSE, FALSE));

	/* --- the city of Daggerfall --- */
	g_assert_true(lf_maps_file_find_location(lf_world_get_maps(world), "Daggerfall", "Daggerfall",
	                                         &region, &location, &error));
	g_assert_no_error(error);
	city = lf_maps_file_get_location(lf_world_get_maps(world), region, location, &error);
	g_assert_no_error(error);
	g_assert_true(lf_world_teleport_map_pixel(world, lf_location_get_summary(city)->map_pixel_x,
	                                          lf_location_get_summary(city)->map_pixel_y,
	                                          LF_ARRIVAL_ORIGIN, &error));
	g_assert_no_error(error);
	g_assert_true(lf_world_get_arrival(world, &arrival));
	lf_session_teleport_player(session, arrival.position);
	g_assert_true(lf_session_run_headless(session, 5, &error));
	g_assert_no_error(error);
	g_assert_true(lf_crime_is_player_in_town(session, FALSE, FALSE));
	g_assert_cmpint(lf_crime_get_player_region(session), ==, (gint)region);

	/* --- the city watch of the enemy catalogue --- */
	lf_session_get_player_position(session, feet);
	feet[0] += 30.0f;
	guard = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), LF_CRIME_CITY_WATCH_MOBILE,
	                                      feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(guard);
	g_assert_cmpint(lf_entity_get_team(LF_ENTITY(guard)), ==, LF_MOBILE_TEAM_CITY_WATCH);

	/* --- a theft, the arrest, a guilty plea --- */
	legal = lf_crime_system_get_legal_reputation(law, (gint)region);
	lf_crime_system_commit(law, session, LF_CRIME_THEFT, TRUE);
	g_assert_cmpint(lf_crime_system_get_crime(law), ==, LF_CRIME_THEFT);
	g_assert_cmpint(lf_crime_system_get_legal_reputation(law, (gint)region), ==,
	                MAX(legal - lf_crime_get_reputation_loss(LF_CRIME_THEFT), LF_REPUTATION_MIN));
	g_assert_true(lf_crime_system_arrest(law, session, &error));
	g_assert_no_error(error);
	lf_entity_set_gold(LF_ENTITY(lf_session_get_player(session)), 5000);
	g_assert_true(lf_court_sentence(session, LF_COURT_PLEA_GUILTY, &sentence, &error));
	g_assert_no_error(error);
	g_test_message("court: %s, %d gold, %d days",
	               lf_enum_to_nick(LF_TYPE_PUNISHMENT, (gint)sentence.punishment),
	               sentence.fine, sentence.days);
	g_assert_true(lf_court_apply(session, &sentence, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_crime_system_get_crime(law), ==, LF_CRIME_NONE);
	g_assert_true(lf_crime_is_player_in_town(session, FALSE, FALSE));

	g_clear_object(&session);
	crime_remove_tree(saves);
}


/* --- M7 polish (U7.4): book prices --- */

/*
 * The user's BOOKS directory: every BOK file is in the catalog with a
 * title and a classic price (300 .. 800); a bookseller of the session
 * sells catalog books at those values, and buying one costs what DFU
 * charges (CalculateTradePrice on 300 .. 800 gold), far below the
 * 10 000 gold the M6 verifier saw.
 */
static void
test_m7_polish_books(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(LfItemCollection) stock = NULL;
	g_autoptr(GError) error = NULL;
	LfBookCatalog *catalog;
	LfEconomy *economy;
	guint books;
	guint i;
	gint unit;

	if (require_arena2() == NULL)
		return;
	config = lf_config_new();
	g_object_set(config, "debug-seed", 7, "debug-fixed-dt", 0.0166, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);

	catalog = lf_book_catalog_for_session(session);
	g_assert_true(lf_book_catalog_for_session(session) == catalog);
	g_assert_cmpuint(lf_book_catalog_get_count(catalog), >=, 50);
	for (i = 0; i < lf_book_catalog_get_count(catalog); i++) {
		const gchar *title;
		guint price;

		g_assert_true(lf_book_catalog_lookup(catalog, lf_book_catalog_get_id(catalog, i),
		                                     &price, &title));
		g_assert_cmpuint(price, >=, 300);
		g_assert_cmpuint(price, <=, 800);
		g_assert_nonnull(title);
		g_assert_cmpuint(strlen(title), >, 0);
	}

	economy = lf_session_get_economy(session);
	stock = lf_item_collection_new();
	lf_economy_stock_shop(session, lf_economy_get_random(economy), stock,
	                      LF_BUILDING_TYPE_BOOKSELLER, 20);
	books = 0;
	for (i = 0; i < lf_item_collection_get_count(stock); i++) {
		LfItem *item;
		guint price;

		item = lf_item_collection_get_item(stock, i);
		if (lf_item_get_group(item) != LF_ITEM_GROUP_BOOKS)
			continue;
		books++;
		g_assert_true(lf_book_catalog_lookup(catalog, lf_item_get_message(item), &price, NULL));
		g_assert_cmpint(lf_item_get_value(item), ==, (gint)price);
		/* one copy (books stack per title, as DFU's IsItemStackable) */
		unit = lf_trade_get_price(session, item, LF_TRADE_MODE_BUY, 20, 0) /
		       MAX(lf_item_get_stack_count(item), 1);
		g_assert_cmpint(unit, >, 0);
		g_assert_cmpint(unit, <, 2500);
		g_printerr("# %s (BOK%05d): value %d, %d copies, %d gold each\n",
		           lf_item_get_name(item), lf_item_get_message(item), lf_item_get_value(item),
		           lf_item_get_stack_count(item), unit);
	}
	g_assert_cmpuint(books, >, 0);
}


/* --- M7 certification harness (U7.2) --- */

/* removes a temporary directory tree (the test's saves) */
static void
cert_remove_tree(const gchar *path)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;

	dir = g_dir_open(path, 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *child = NULL;

		child = g_build_filename(path, name, NULL);
		if (g_file_test(child, G_FILE_TEST_IS_DIR) && !g_file_test(child, G_FILE_TEST_IS_SYMLINK))
			cert_remove_tree(child);
		else
			g_remove(child);
	}
	g_rmdir(path);
}

/* the uid of a quest's run in the session's machine, asserted */
static guint64
cert_uid(
	LfSession   *session,
	const gchar *name
){
	guint64 uid;

	uid = lf_quest_machine_find_quest(lf_session_get_quest_machine(session), name);
	g_assert_cmpuint(uid, >, 0);
	return uid;
}

/*
 * The certification actions on the user's data (tests/certify play the
 * whole game; this is the harness's own check): a new game in
 * Privateer's Hold; _BRISIEN described; its tavern reached from inside
 * the Hold (out through the door, fast travel, in through the tavern's
 * door); Brisienna not met before her letter's timer placed her; ten
 * days later she stands in the tavern and is clicked, and her quest's
 * "clicked" task is set by its own condition.
 */
static void
test_m7_certify_harness(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfHookBus) hooks = NULL;
	g_autoptr(LfVfs) vfs = NULL;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfNewGameOptions) options = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *text = NULL;
	const LfQuestBinding *tavern;
	LfQuestMachine *machine;
	guint64 uid;
	guint i;
	gint x;
	gint y;

	if (require_arena2() == NULL)
		return;

	saves = g_dir_make_tmp("lf-cert-saves-XXXXXX", &error);
	g_assert_no_error(error);
	config = lf_config_new();
	g_object_set(config, "debug-seed", 1, "debug-fixed-dt", 0.0166, "saves-dir", saves,
	             "debug-god-mode", TRUE, NULL);
	hooks = lf_hook_bus_new();
	vfs = lf_vfs_new(arena2);
	session = lf_session_new(config, hooks, vfs, &error);
	g_assert_no_error(error);
	options = lf_new_game_options_new_from_config(config);
	g_assert_true(lf_new_game_start(session, options, &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 60, &error));
	g_assert_no_error(error);
	machine = lf_session_get_quest_machine(session);
	uid = cert_uid(session, "_BRISIEN");

	/* the description names the run, its tasks and its tavern */
	text = lf_quest_certify_describe(session, uid);
	g_assert_nonnull(text);
	g_assert_true(g_str_has_prefix(text, "_BRISIEN (uid "));
	g_assert_nonnull(strstr(text, "place dirtypit"));
	g_assert_nonnull(strstr(text, "person P.00"));
	g_test_message("%s", text);

	/* not placed before her letter: nowhere to meet her */
	g_assert_false(lf_quest_certify_meet(session, uid, "P.00", &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	/* from inside the Hold to the tavern: door, fast travel, door */
	tavern = lf_quest_machine_get_binding(machine, uid, "dirtypit");
	g_assert_nonnull(tavern);
	g_assert_cmpint(tavern->site_kind, ==, LF_QUEST_SITE_BUILDING);
	g_assert_true(lf_quest_certify_goto(session, uid, "dirtypit", &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_world_get_space(lf_session_get_world(session)), ==, LF_SPACE_INTERIOR);
	g_assert_true(lf_world_get_map_pixel(lf_session_get_world(session), &x, &y));
	g_assert_cmpint(x, ==, tavern->map_x);
	g_assert_cmpint(y, ==, tavern->map_y);
	g_assert_true(lf_quest_world_is_player_at(LF_QUEST_WORLD(lf_session_get_quest_world(session)),
	                                          tavern));

	/* her letter's timer (one to two weeks) places her in the tavern */
	for (i = 0; i < 60 && !lf_quest_machine_is_task_set(machine, uid, "S.00"); i++) {
		lf_world_time_raise_time(lf_session_get_world_time(session), 6.0 * 3600.0);
		g_assert_true(lf_session_run_headless(session, 12, &error));
		g_assert_no_error(error);
	}
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "S.00"));
	g_assert_true(lf_quest_certify_meet(session, uid, "P.00", &error));
	g_assert_no_error(error);
	g_assert_true(lf_session_run_headless(session, 12, &error));
	g_assert_no_error(error);
	g_assert_true(lf_quest_machine_is_task_set(machine, uid, "S.03"));
	g_assert_true(lf_quest_machine_get_global(machine, 31));
	g_clear_object(&session);
	cert_remove_tree(saves);
}

/* --- M7 docs (U7.5): the user manual's claims on real data --- */

/*
 * m7_docs_run:
 * Runs build/<type>/@tool with @args (NULL-terminated) and
 * LIBREFALL_ARENA2 set to the install; returns its standard output and
 * fails the test with its standard error when it exits non-zero.
 */
static gchar *
m7_docs_run(
	const gchar         *tool,
	const gchar * const *args
){
	g_autofree gchar *self = NULL;
	g_autofree gchar *tests_dir = NULL;
	g_autofree gchar *out_dir = NULL;
	g_autofree gchar *binary = NULL;
	g_autoptr(GPtrArray) argv = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *err = NULL;
	g_auto(GStrv) env = NULL;
	gchar *out = NULL;
	gint status;
	guint a;

	self = g_file_read_link("/proc/self/exe", NULL);
	g_assert_nonnull(self);
	tests_dir = g_path_get_dirname(self);   /* .../tests/arena2 */
	out_dir = g_path_get_dirname(tests_dir);
	binary = g_build_filename(out_dir, "..", tool, NULL);

	argv = g_ptr_array_new();
	g_ptr_array_add(argv, binary);
	for (a = 0; args[a] != NULL; a++)
		g_ptr_array_add(argv, (gpointer)args[a]);
	g_ptr_array_add(argv, NULL);

	/* the isolated XDG directories of this test are inherited */
	env = g_get_environ();
	env = g_environ_setenv(env, LF_INSTALL_ENV, arena2, TRUE);
	g_assert_true(g_spawn_sync(NULL, (gchar **)argv->pdata, env, G_SPAWN_DEFAULT,
	                           NULL, NULL, &out, &err, &status, &error));
	g_assert_no_error(error);
	if (!g_spawn_check_wait_status(status, NULL))
		g_error("%s %s failed:\n%s", tool, args[0], err);
	return out;
}

/*
 * The manual (docs/manual/game-data.org, getting-started.org,
 * lf-dump.org) promises: a valid install holds ARCH3D.BSA, BLOCKS.BSA,
 * MAPS.BSA, DAGGER.SND, WOODS.WLD and at least 472 TEXTURE.nnn files;
 * --list-installs reports it valid; "--new-game --quick-start" plays
 * headless; "lf-dump texture ARENA2/TEXTURE.210" lists an archive.
 * Saves go to a temporary directory removed afterwards.
 */
static void
test_m7_docs_manual(void)
{
	static const gchar *required[] = {
		"ARCH3D.BSA", "BLOCKS.BSA", "MAPS.BSA", "DAGGER.SND", "WOODS.WLD"
	};
	g_autoptr(GPtrArray) textures = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *listing = NULL;
	g_autofree gchar *played = NULL;
	g_autofree gchar *texture = NULL;
	g_autofree gchar *dumped = NULL;
	const gchar *list_args[] = { "--no-c-config", "--no-yaml-config", "--list-installs", NULL };
	const gchar *play_args[14];
	const gchar *dump_args[3];
	guint i;

	if (require_arena2() == NULL)
		return;

	/* the validity table of game-data.org */
	for (i = 0; i < G_N_ELEMENTS(required); i++) {
		g_autofree gchar *path = NULL;

		path = data_path(required[i]);
		g_assert_nonnull(path);
	}
	textures = list_files("TEXTURE.???");
	g_assert_cmpuint(textures->len, >=, 472);

	/* librefall --list-installs: the environment's install, valid */
	listing = m7_docs_run("librefall", list_args);
	g_assert_nonnull(strstr(listing, "valid"));
	g_test_message("%s", listing);

	/* librefall --new-game --quick-start, headless, with scratch saves */
	saves = g_dir_make_tmp("lf-arena2-m7-docs-XXXXXX", &error);
	g_assert_no_error(error);
	play_args[0] = "--no-window";
	play_args[1] = "--no-yaml-config";
	play_args[2] = "--no-c-config";
	play_args[3] = "--no-mods";
	play_args[4] = "--new-game";
	play_args[5] = "--quick-start";
	play_args[6] = "--seed";
	play_args[7] = "1";
	play_args[8] = "--fixed-dt";
	play_args[9] = "0.0166";
	play_args[10] = "--frames=120";
	play_args[11] = "--saves-dir";
	play_args[12] = saves;
	play_args[13] = NULL;
	played = m7_docs_run("librefall", play_args);
	g_test_message("%s", played);

	/* lf-dump texture ARENA2/TEXTURE.210 */
	texture = data_path("TEXTURE.210");
	g_assert_nonnull(texture);
	dump_args[0] = "texture";
	dump_args[1] = texture;
	dump_args[2] = NULL;
	dumped = m7_docs_run("lf-dump", dump_args);
	g_assert_cmpuint(strlen(dumped), >, 0);

	/* the scratch save directory: whatever an autosave wrote, then itself */
	{
		g_autoptr(GDir) dir = NULL;
		const gchar *name;

		dir = g_dir_open(saves, 0, NULL);
		while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
			g_autofree gchar *path = NULL;

			path = g_build_filename(saves, name, NULL);
			g_unlink(path);
		}
		g_rmdir(saves);
	}
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfInstallLocator) locator = NULL;
	g_autoptr(LfInstall) install = NULL;

	/* resolved before the tests: env var first, then autodetection */
	locator = lf_install_locator_new();
	install = lf_install_locator_resolve(locator, NULL);
	if (install != NULL)
		arena2 = g_strdup(lf_install_get_arena2_path(install));
	else
		g_printerr("# no Daggerfall data found; every test is skipped\n");

	/* the install is found first (the user's HOME); then every test runs
	 * with isolated directories, so saves and autosaves never reach the
	 * user's own */
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/install", test_install_valid);
	g_test_add_func("/arena2/bsa", test_bsa_archives);
	g_test_add_func("/arena2/arch3d", test_arch3d_models);
	g_test_add_func("/arena2/physics/models", test_physics_models);
	g_test_add_func("/arena2/blocks", test_blocks);
	g_test_add_func("/arena2/maps", test_maps);
	g_test_add_func("/arena2/textures", test_textures);
	g_test_add_func("/arena2/images", test_images);
	g_test_add_func("/arena2/misc", test_misc_files);
	g_test_add_func("/arena2/media/vid", test_media_vid);
	g_test_add_func("/arena2/media/flc", test_media_flc);
	g_test_add_func("/arena2/media/midi", test_media_midi);
	g_test_add_func("/arena2/build/daggerfall", test_build_daggerfall);
	g_test_add_func("/arena2/build/privateers-hold", test_build_privateers_hold);
	g_test_add_func("/arena2/build/sample", test_build_sample);
	g_test_add_func("/arena2/geometry/privateers-hold", test_privateers_hold_geometry);
	g_test_add_func("/arena2/geometry/daggerfall-doors", test_daggerfall_doors);
	g_test_add_func("/arena2/world/opening", test_world_opening);
	g_test_add_func("/arena2/binary/views", test_binary_views);
	g_test_add_func("/arena2/session/new-game", test_session_new_game);
	g_test_add_func("/arena2/ui/classic-skin", test_ui_classic_skin);
	g_test_add_func("/arena2/quests", test_quests);
	g_test_add_func("/arena2/m3/classes", test_m3_classes);
	g_test_add_func("/arena2/m3/monsters", test_m3_monsters);
	g_test_add_func("/arena2/m3/items", test_m3_items);
	g_test_add_func("/arena2/rules/careers", test_rules_careers);
	g_test_add_func("/arena2/m3/item-templates", test_m3_item_templates);
	g_test_add_func("/arena2/m3/loot", test_m3_loot);
	g_test_add_func("/arena2/m3/privateers-hold-loot", test_m3_privateers_hold_loot);
	g_test_add_func("/arena2/entities/privateers-hold", test_entities_privateers_hold);
	g_test_add_func("/arena2/entities/session", test_entities_session);
	g_test_add_func("/arena2/combat/weapon-cifs", test_combat_weapon_cifs);
	g_test_add_func("/arena2/save/round-trip", test_save_round_trip);
	g_test_add_func("/arena2/audio/sound-library", test_audio_sound_library);
	g_test_add_func("/arena2/audio/privateers-hold", test_audio_privateers_hold);
	g_test_add_func("/arena2/ui/m3-windows", test_ui_m3_windows);
	g_test_add_func("/arena2/tables/biog", test_biog_files);
	g_test_add_func("/arena2/tables/classes", test_classes_dat);
	g_test_add_func("/arena2/tables/namegen", test_namegen);
	g_test_add_func("/arena2/tables/faction", test_faction_txt);
	g_test_add_func("/arena2/tables/rumor", test_rumor_dat);
	g_test_add_func("/arena2/tables/books", test_books);
	g_test_add_func("/arena2/tables/spells", test_spells_std);
	g_test_add_func("/arena2/tables/magic", test_magic_def);
	/* M5 effects (U5.2c) */
	g_test_add_func("/arena2/m5/effects-c/spells", test_effects_c_spells);
	g_test_add_func("/arena2/m5/effects-c/magic-def", test_effects_c_magic_def);
	g_test_add_func("/arena2/m4/video-intro", test_m4_video_intro);
	g_test_add_func("/arena2/m4/video-all", test_m4_video_all);
	g_test_add_func("/arena2/m4/music/playlists", test_m4_music_playlists);
	g_test_add_func("/arena2/m4/music/session", test_m4_music_session);
	g_test_add_func("/arena2/m4/music/castle", test_m4_music_castle);
	/* M4 lighting (U4.6) */
	g_test_add_func("/arena2/lighting/privateers-hold", test_lighting_privateers_hold);
	g_test_add_func("/arena2/lighting/daggerfall", test_lighting_daggerfall);
	g_test_add_func("/arena2/lighting/interior", test_lighting_interior);
	g_test_add_func("/arena2/m4/progression", test_m4_progression);
	g_test_add_func("/arena2/m4/chargen-art", test_chargen_art);
	g_test_add_func("/arena2/m4/chargen-data", test_chargen_data);
	g_test_add_func("/arena2/m4/front-end", test_m4_front_end);
	g_test_add_func("/arena2/m5/effects-a", test_m5_effects_a);
	/* M5 effects (U5.2b) */
	g_test_add_func("/arena2/m5/effects-b", test_m5_effects_b);
	g_test_add_func("/arena2/m5/magic-items", test_m5_magic_items);
	/* M5 casting (U5.3) */
	g_test_add_func("/arena2/m5/casting/cifs", test_casting_cifs);
	g_test_add_func("/arena2/m5/casting/missiles", test_casting_missiles);
	g_test_add_func("/arena2/m5/casting/enemy-spells", test_casting_enemy_spells);
	/* M5 magic windows (U5.4) */
	g_test_add_func("/arena2/m5/magic-windows", test_m5_magic_windows);
	/* M5 integration */
	g_test_add_func("/arena2/m5/all-spells", test_m5_all_spells);
	/* M6 society (U6.2) */
	g_test_add_func("/arena2/m6/society/factions", test_m6_society_factions);
	g_test_add_func("/arena2/m6/society/guilds", test_m6_society_guilds);
	g_test_add_func("/arena2/m6/society/buildings", test_m6_society_buildings);
	/* M6 people (U6.3) */
	g_test_add_func("/arena2/m6/npcs/daggerfall", test_m6_npcs_daggerfall);
	g_test_add_func("/arena2/m6/npcs/castle-daggerfall", test_m6_npcs_castle);
	g_test_add_func("/arena2/m6/npcs/grids", test_m6_npcs_grids);
	/* M6 talk (U6.4) */
	g_test_add_func("/arena2/talk/records", test_talk_records);
	/* M6 economy (U6.5) */
	g_test_add_func("/arena2/m6/economy/furniture", test_m6_economy_furniture);
	g_test_add_func("/arena2/m6/economy/session", test_m6_economy_session);
	/* U6.6 (m6-crime) */
	g_test_add_func("/arena2/m6/crime/texts", test_m6_crime_texts);
	g_test_add_func("/arena2/m6/crime/town", test_m6_crime_town);
	/* M7 polish (U7.4) */
	g_test_add_func("/arena2/m7/polish/books", test_m7_polish_books);
	/* M7 certification harness (U7.2) */
	g_test_add_func("/arena2/m7/certify/harness", test_m7_certify_harness);
	/* M7 docs (U7.5) */
	g_test_add_func("/arena2/m7/docs/manual", test_m7_docs_manual);

	return g_test_run();
}
