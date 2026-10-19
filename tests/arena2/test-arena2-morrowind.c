/*
 * test-arena2-morrowind.c - the opt-in Morrowind readers against the
 * player's own Morrowind install (M9 U9.4, make test-arena2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Uses LIBREFALL_MORROWIND or the autodetected install (Steam, Flatpak
 * Steam, GOG, Wine) and skips every case when none is found; Morrowind
 * data is never required and never committed.  The install is found
 * from the user's home, then every test runs with isolated XDG
 * directories.
 *
 * The milestone exit check: every NIF and KF of every archive (most of
 * all Morrowind.bsa) parses and becomes a mesh or an animation without
 * an error; the counts and the time are printed as test messages.
 */

#include <librefall.h>
#include "mw/lf-tga-private.h"
#include <math.h>
#include <string.h>

static LfMwInstall *install = NULL;

static LfMwInstall *
require_install(void)
{
	if (install == NULL)
		g_test_skip("no Morrowind install (set LIBREFALL_MORROWIND or install it; it is optional)");
	return install;
}

static LfMwVfs *
open_vfs(void)
{
	g_autoptr(GError) error = NULL;
	LfMwVfs *vfs;

	vfs = lf_mw_vfs_new_for_install(install, &error);
	g_assert_no_error(error);
	return vfs;
}

static void
test_install(void)
{
	const gchar * const *archives;
	const gchar * const *masters;

	if (require_install() == NULL)
		return;
	g_assert_true(lf_mw_install_is_valid(install));
	archives = lf_mw_install_get_archives(install);
	masters = lf_mw_install_get_masters(install);
	g_assert_true(g_str_has_suffix(archives[0], "Morrowind.bsa") ||
	              g_str_has_suffix(archives[0], "morrowind.bsa"));
	g_assert_cmpuint(g_strv_length((gchar **)masters), >=, 1);
	g_test_message("Morrowind data: %s (%u masters, %u archives)",
	               lf_mw_install_get_data_path(install), g_strv_length((gchar **)masters),
	               g_strv_length((gchar **)archives));
}

/* every archive entry's stored hash is the hash of its name */
static void
test_bsa_hashes(void)
{
	g_autoptr(LfMwVfs) vfs = NULL;
	guint a;

	if (require_install() == NULL)
		return;
	vfs = open_vfs();
	for (a = 0; a < lf_mw_vfs_get_archive_count(vfs); a++) {
		LfMwBsa *bsa = lf_mw_vfs_get_archive(vfs, a);
		guint i;

		g_assert_cmpuint(lf_mw_bsa_get_count(bsa), >, 0);
		for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
			guint32 lo;
			guint32 hi;
			guint32 stored_lo;
			guint32 stored_hi;

			lf_mw_bsa_hash_name(lf_mw_bsa_get_name(bsa, i), &lo, &hi);
			lf_mw_bsa_get_hash(bsa, i, &stored_lo, &stored_hi);
			g_assert_cmpuint(lo, ==, stored_lo);
			g_assert_cmpuint(hi, ==, stored_hi);
			g_assert_cmpint(lf_mw_bsa_find(bsa, lf_mw_bsa_get_name(bsa, i)), >=, 0);
		}
	}
}

/* the exit check: every NIF and KF reads, builds and animates */
static void
test_every_nif(void)
{
	g_autoptr(LfMwVfs) vfs = NULL;
	guint a;

	if (require_install() == NULL)
		return;
	vfs = open_vfs();
	for (a = 0; a < lf_mw_vfs_get_archive_count(vfs); a++) {
		LfMwBsa *bsa = lf_mw_vfs_get_archive(vfs, a);
		gint64 start = g_get_monotonic_time();
		guint nifs = 0;
		guint kfs = 0;
		guint failed = 0;
		guint64 blocks = 0;
		guint64 triangles = 0;
		guint submeshes = 0;
		guint skinned = 0;
		guint tracks = 0;
		guint i;

		for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
			const gchar *name = lf_mw_bsa_get_name(bsa, i);
			g_autoptr(GBytes) data = NULL;
			g_autoptr(LfMwNif) nif = NULL;
			g_autoptr(GError) error = NULL;
			gboolean kf = g_str_has_suffix(name, ".kf");

			if (!kf && !g_str_has_suffix(name, ".nif"))
				continue;
			if (kf)
				kfs++;
			else
				nifs++;
			data = lf_mw_bsa_get_data(bsa, i);
			nif = lf_mw_nif_new_from_bytes(data, name, &error);
			if (nif != NULL) {
				blocks += lf_mw_nif_get_block_count(nif);
				if (kf) {
					g_autoptr(LfMwAnimation) anim = lf_mw_animation_new_from_nif(nif, &error);

					if (anim != NULL) {
						tracks += lf_mw_animation_get_track_count(anim);
						g_assert_true(lf_mw_animation_is_sequence(anim));
					}
				} else {
					g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, &error);
					guint s;

					for (s = 0; mesh != NULL && s < lf_mw_mesh_get_submesh_count(mesh); s++) {
						submeshes++;
						skinned += lf_mw_mesh_is_submesh_skinned(mesh, s) ? 1 : 0;
					}
					if (mesh != NULL)
						triangles += lf_mw_mesh_get_triangle_count(mesh);
				}
			}
			if (error != NULL) {
				failed++;
				g_test_message("FAILED %s", error->message);
			}
		}
		g_test_message("archive %u: %u NIF + %u KF files, %u failed, %" G_GUINT64_FORMAT
		               " blocks, %u submeshes (%u skinned), %" G_GUINT64_FORMAT
		               " triangles, %u tracks, %.0f ms", a, nifs, kfs, failed, blocks,
		               submeshes, skinned, triangles, tracks,
		               (gdouble)(g_get_monotonic_time() - start) / 1000.0);
		g_assert_cmpuint(failed, ==, 0);
		if (a == 0) {
			/* Morrowind.bsa holds thousands of meshes */
			g_assert_cmpuint(nifs, >, 1000);
			g_assert_cmpuint(kfs, >, 0);
			g_assert_cmpuint(skinned, >, 0);
		}
	}
}

static gboolean
same_matrix(
	const gfloat *a,
	const gfloat *b
){
	guint k;

	for (k = 0; k < 16; k++) {
		/* translations are in world units, the rest unitless */
		gfloat tolerance = (k >= 12 && k < 15) ? 0.5f : 0.01f;

		if (fabsf(a[k] - b[k]) > tolerance)
			return FALSE;
	}
	return TRUE;
}

static void
mat_mul(
	gfloat       *out,
	const gfloat *a,
	const gfloat *b
){
	guint row;
	guint col;
	guint k;

	for (col = 0; col < 4; col++) {
		for (row = 0; row < 4; row++) {
			gfloat sum = 0.0f;

			for (k = 0; k < 4; k++)
				sum += a[k * 4 + row] * b[col * 4 + k];
			out[col * 4 + row] = sum;
		}
	}
}

/*
 * The body part meshes (meshes/b/) store their bind pose: every bone of
 * a skinned shape must give the same skinning matrix world(bone) *
 * inverse_bind(bone).  Reading NIF rotations transposed breaks this for
 * most shapes, so the test pins the matrix convention to the real data.
 */
static void
test_bind_pose(void)
{
	g_autoptr(LfMwVfs) vfs = NULL;
	g_auto(GStrv) bodies = NULL;
	guint shapes = 0;
	guint agree = 0;
	guint i;

	if (require_install() == NULL)
		return;
	vfs = open_vfs();
	bodies = lf_mw_vfs_list(vfs, "meshes/b/", ".nif");
	for (i = 0; bodies[i] != NULL; i++) {
		g_autoptr(LfMwNif) nif = lf_mw_vfs_load_nif(vfs, bodies[i], NULL);
		g_autoptr(LfMwMesh) mesh = NULL;
		guint s;

		g_assert_nonnull(nif);
		mesh = lf_mw_mesh_new_from_nif(nif, NULL);
		g_assert_nonnull(mesh);
		for (s = 0; s < lf_mw_mesh_get_submesh_count(mesh); s++) {
			const gint *bones;
			guint n_bones;
			gfloat first[16];
			gboolean ok = TRUE;
			guint b;

			if (!lf_mw_mesh_is_submesh_skinned(mesh, s))
				continue;
			bones = lf_mw_mesh_get_submesh_bones(mesh, s, &n_bones);
			for (b = 0; b < n_bones; b++) {
				gfloat m[16];

				mat_mul(m, lf_mw_mesh_get_node_world(mesh, (guint)bones[b]),
				        lf_mw_mesh_get_submesh_inverse_bind(mesh, s, b));
				if (b == 0)
					memcpy(first, m, sizeof m);
				else if (!same_matrix(first, m))
					ok = FALSE;
			}
			shapes++;
			agree += ok ? 1 : 0;
		}
	}
	g_test_message("body parts: %u skinned shapes, %u with a consistent bind pose", shapes, agree);
	g_assert_cmpuint(shapes, >, 100);
	g_assert_cmpuint(agree * 100, >=, shapes * 99);
}

/* decodes @record through the typed view of @type, dropping the result */
static void
decode_typed(
	const gchar  *type,
	LfMwRecord   *record,
	GError      **error
){
	if (strcmp(type, "RACE") == 0) {
		g_autoptr(LfMwRace) v = lf_mw_race_new_from_record(record, error);
	} else if (strcmp(type, "BODY") == 0) {
		g_autoptr(LfMwBodyPart) v = lf_mw_body_part_new_from_record(record, error);
	} else if (strcmp(type, "ARMO") == 0) {
		g_autoptr(LfMwArmor) v = lf_mw_armor_new_from_record(record, error);
	} else if (strcmp(type, "CLOT") == 0) {
		g_autoptr(LfMwClothing) v = lf_mw_clothing_new_from_record(record, error);
	} else if (strcmp(type, "WEAP") == 0) {
		g_autoptr(LfMwWeapon) v = lf_mw_weapon_new_from_record(record, error);
	} else if (strcmp(type, "CREA") == 0) {
		g_autoptr(LfMwCreature) v = lf_mw_creature_new_from_record(record, error);
	} else {
		g_autoptr(LfMwNpc) v = lf_mw_npc_new_from_record(record, error);
	}
}

/* every master loads and the typed records decode without an error */
static void
test_masters(void)
{
	const gchar * const *masters;
	guint m;

	if (require_install() == NULL)
		return;
	masters = lf_mw_install_get_masters(install);
	for (m = 0; masters[m] != NULL; m++) {
		static const gchar * const types[7] = { "RACE", "BODY", "ARMO", "CLOT", "WEAP", "CREA", "NPC_" };
		g_autoptr(GError) error = NULL;
		g_autoptr(LfMwEsm) esm = NULL;
		gint64 start = g_get_monotonic_time();
		guint t;

		esm = lf_mw_esm_new_from_file(masters[m], &error);
		g_assert_no_error(error);
		g_test_message("%s: %u records in %.0f ms", masters[m], lf_mw_esm_get_record_count(esm),
		               (gdouble)(g_get_monotonic_time() - start) / 1000.0);
		g_assert_cmpuint(lf_mw_esm_get_file_type(esm), ==, 1);
		for (t = 0; t < G_N_ELEMENTS(types); t++) {
			g_autoptr(GPtrArray) records = lf_mw_esm_get_records_of_type(esm, types[t]);
			guint i;

			for (i = 0; i < records->len; i++) {
				LfMwRecord *r = (LfMwRecord *)g_ptr_array_index(records, i);
				g_autoptr(GError) e = NULL;

				decode_typed(types[t], r, &e);
				if (lf_mw_record_is_deleted(r) && e != NULL)
					continue;
				g_assert_no_error(e);
			}
			if (m == 0)
				g_assert_cmpuint(records->len, >, 0);
		}
	}
}

/* every texture the body part meshes name resolves and decodes */
static void
test_textures(void)
{
	g_autoptr(LfMwVfs) vfs = NULL;
	g_auto(GStrv) bodies = NULL;
	g_autoptr(GHashTable) seen = NULL;
	guint decoded = 0;
	guint i;

	if (require_install() == NULL)
		return;
	vfs = open_vfs();
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	bodies = lf_mw_vfs_list(vfs, "meshes/b/", ".nif");
	for (i = 0; bodies[i] != NULL; i++) {
		g_autoptr(LfMwNif) nif = lf_mw_vfs_load_nif(vfs, bodies[i], NULL);
		g_auto(GStrv) names = lf_mw_nif_get_texture_names(nif);
		guint k;

		for (k = 0; names[k] != NULL; k++) {
			g_autoptr(GError) error = NULL;
			g_autoptr(GrlImage) image = NULL;
			g_autofree gchar *path = lf_mw_texture_resolve(vfs, names[k]);

			if (path == NULL || g_hash_table_contains(seen, path))
				continue;
			image = lf_mw_texture_load_image(vfs, names[k], &error);
			g_assert_no_error(error);
			g_assert_cmpint(grl_image_get_width(image), >, 0);
			g_hash_table_add(seen, g_steal_pointer(&path));
			decoded++;
		}
	}
	g_test_message("decoded %u body part textures", decoded);
	g_assert_cmpuint(decoded, >, 10);
}

/*
 * gaps G8 (U9.4): every TGA of the archives decodes with our own reader
 * (lf_tga_decode()), to the size and, where graylib's loader also reads
 * the file, the pixels it gives.
 */
static void
test_tga_textures(void)
{
	g_autoptr(LfMwVfs) vfs = NULL;
	g_auto(GStrv) names = NULL;
	guint decoded = 0;
	guint compared = 0;
	guint ours_only = 0;
	guint i;

	if (require_install() == NULL)
		return;
	vfs = open_vfs();
	names = lf_mw_vfs_list(vfs, "textures/", ".tga");
	for (i = 0; names[i] != NULL; i++) {
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) bytes = NULL;
		g_autoptr(GrlImage) ours = NULL;
		g_autoptr(GrlImage) theirs = NULL;

		bytes = lf_mw_vfs_open(vfs, names[i], &error);
		g_assert_no_error(error);
		ours = lf_tga_decode(bytes, &error);
		g_assert_no_error(error);
		g_assert_nonnull(ours);
		decoded++;

		theirs = grl_image_new_from_memory(".tga", (const guint8 *)g_bytes_get_data(bytes, NULL),
		                                   g_bytes_get_size(bytes));
		if (theirs != NULL && grl_image_is_valid(theirs)) {
			const guint8 *a;
			const guint8 *b;
			gsize size_a = 0;
			gsize size_b = 0;
			gsize k;
			gsize wrong = 0;

			grl_image_set_format(theirs, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
			g_assert_cmpint(grl_image_get_width(ours), ==, grl_image_get_width(theirs));
			g_assert_cmpint(grl_image_get_height(ours), ==, grl_image_get_height(theirs));
			a = grl_image_get_pixels(ours, &size_a);
			b = grl_image_get_pixels(theirs, &size_b);
			g_assert_cmpuint(size_a, ==, size_b);
			for (k = 0; k < size_a; k += 4)
				if (abs((gint)a[k] - (gint)b[k]) > 1 || abs((gint)a[k + 1] - (gint)b[k + 1]) > 1 ||
				    abs((gint)a[k + 2] - (gint)b[k + 2]) > 1)
					wrong++;
			if (wrong > 0)
				g_test_message("%s: %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " pixels differ",
				               names[i], wrong, size_a / 4);
			g_assert_cmpuint(wrong, ==, 0);
			compared++;
		} else {
			ours_only++;
		}
	}
	g_test_message("decoded %u TGA textures, %u compared with graylib's loader, %u only ours",
	               decoded, compared, ours_only);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfMwLocator) locator = NULL;

	/* LIBREFALL_MORROWIND first, then autodetection, from the real home */
	locator = lf_mw_locator_new();
	install = lf_mw_locator_resolve(locator, NULL);
	if (install == NULL)
		g_printerr("# no Morrowind install found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/morrowind/install", test_install);
	g_test_add_func("/arena2/morrowind/bsa-hashes", test_bsa_hashes);
	g_test_add_func("/arena2/morrowind/every-nif", test_every_nif);
	g_test_add_func("/arena2/morrowind/bind-pose", test_bind_pose);
	g_test_add_func("/arena2/morrowind/masters", test_masters);
	g_test_add_func("/arena2/morrowind/textures", test_textures);
	g_test_add_func("/arena2/morrowind/tga-textures", test_tga_textures);

	return g_test_run();
}
