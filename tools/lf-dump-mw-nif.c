/*
 * lf-dump-mw-nif.c - lf-dump: inspect a Morrowind NIF, export it
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h (M9 U9.4).
 * Prints the block tree and the renderable mesh; --out writes a
 * Wavefront OBJ, its MTL and the textures as PNG (the viewer path until
 * the M14 renderer draws Morrowind meshes); --stats on an archive reads
 * every NIF and KF in it, builds their meshes and animations, and
 * reports counts, failures and time.
 */

#include "lf-dump.h"

#include <string.h>

static void
print_mesh(LfMwMesh *mesh)
{
	gfloat min[3];
	gfloat max[3];
	guint hidden;
	guint collision;
	guint particles;
	guint i;

	lf_mw_mesh_get_skipped_counts(mesh, &hidden, &collision, &particles);
	lf_mw_mesh_get_bounds(mesh, min, max);
	g_print("mesh: %u submeshes, %u vertices, %u triangles, %u nodes; skipped %u hidden, "
	        "%u collision shapes, %u particle systems\n",
	        lf_mw_mesh_get_submesh_count(mesh), lf_mw_mesh_get_vertex_count(mesh),
	        lf_mw_mesh_get_triangle_count(mesh), lf_mw_mesh_get_node_count(mesh),
	        hidden, collision, particles);
	g_print("bounds (%.1f %.1f %.1f) - (%.1f %.1f %.1f)\n", (gdouble)min[0], (gdouble)min[1],
	        (gdouble)min[2], (gdouble)max[0], (gdouble)max[1], (gdouble)max[2]);
	for (i = 0; i < lf_mw_mesh_get_submesh_count(mesh); i++) {
		LfMwMaterial material;
		guint n_vertices;
		guint n_indices;
		guint n_bones;

		lf_mw_mesh_get_submesh_material(mesh, i, &material);
		lf_mw_mesh_get_submesh_positions(mesh, i, &n_vertices);
		lf_mw_mesh_get_submesh_indices(mesh, i, &n_indices);
		lf_mw_mesh_get_submesh_bones(mesh, i, &n_bones);
		g_print("  submesh %u \"%s\": %u vertices, %u triangles, texture %s%s%s",
		        i, lf_mw_mesh_get_submesh_name(mesh, i) != NULL ? lf_mw_mesh_get_submesh_name(mesh, i) : "",
		        n_vertices, n_indices / 3,
		        lf_mw_mesh_get_submesh_texture(mesh, i) != NULL ? lf_mw_mesh_get_submesh_texture(mesh, i) : "-",
		        material.alpha_blend ? ", blended" : "", material.alpha_test ? ", alpha tested" : "");
		if (lf_mw_mesh_is_submesh_skinned(mesh, i))
			g_print(", skinned to %u bones", n_bones);
		g_print("\n");
	}
}

/* OBJ, MTL and every texture the vfs resolves, as PNG */
static gint
export_mesh(
	LfMwMesh    *mesh,
	const gchar *label,
	const gchar *path,
	const gchar *out
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwVfs) vfs = NULL;
	g_autofree gchar *base = NULL;
	g_autofree gchar *obj = NULL;
	g_autofree gchar *mtl = NULL;
	gchar *dot;
	guint i;

	if (!lf_dump_prepare_out(out))
		return LF_DUMP_EXIT_ERROR;
	base = g_path_get_basename(label);
	dot = strrchr(base, '.');
	if (dot != NULL)
		*dot = '\0';
	obj = g_strdup_printf("%s/%s.obj", out, base);
	mtl = g_strdup_printf("%s.mtl", base);
	if (!lf_mw_mesh_write_obj(mesh, obj, mtl, &error)) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	g_print("wrote %s and %s\n", obj, mtl);

	vfs = lf_dump_mw_vfs(path);
	for (i = 0; i < lf_mw_mesh_get_submesh_count(mesh); i++) {
		const gchar *texture = lf_mw_mesh_get_submesh_texture(mesh, i);
		g_autoptr(GrlImage) image = NULL;
		g_autoptr(GError) tex_error = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *png = NULL;
		gchar *slash;

		if (texture == NULL)
			continue;
		image = lf_mw_texture_load_image(vfs, texture, &tex_error);
		if (image == NULL) {
			g_print("  texture %s: %s\n", texture, tex_error->message);
			continue;
		}
		name = g_strdelimit(g_strdup(texture), "\\", '/');
		slash = strrchr(name, '/');
		png = g_strdup(slash != NULL ? slash + 1 : name);
		dot = strrchr(png, '.');
		if (dot != NULL)
			*dot = '\0';
		{
			g_autofree gchar *file = g_strdup_printf("%s/%s.png", out, png);

			if (grl_image_export(image, file))
				g_print("wrote %s\n", file);
			else
				g_print("  texture %s: cannot write %s\n", texture, file);
		}
	}
	return LF_DUMP_EXIT_OK;
}

/* every NIF and KF of an archive: parse, build, count */
static gint
stats(const gchar *path)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(LfMwBsa) bsa = NULL;
	gint64 start;
	guint nifs;
	guint kfs;
	guint failed;
	guint64 blocks;
	guint64 triangles;
	guint submeshes;
	guint skinned;
	guint tracks;
	guint i;

	bsa = lf_mw_bsa_new_from_file(path, &error);
	if (bsa == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	start = g_get_monotonic_time();
	nifs = kfs = failed = submeshes = skinned = tracks = 0;
	blocks = triangles = 0;
	for (i = 0; i < lf_mw_bsa_get_count(bsa); i++) {
		const gchar *name = lf_mw_bsa_get_name(bsa, i);
		g_autoptr(GBytes) data = NULL;
		g_autoptr(LfMwNif) nif = NULL;
		g_autoptr(GError) nif_error = NULL;
		gboolean kf;

		kf = g_str_has_suffix(name, ".kf");
		if (!kf && !g_str_has_suffix(name, ".nif"))
			continue;
		data = lf_mw_bsa_get_data(bsa, i);
		nif = lf_mw_nif_new_from_bytes(data, name, &nif_error);
		if (nif != NULL) {
			blocks += lf_mw_nif_get_block_count(nif);
			if (kf) {
				g_autoptr(LfMwAnimation) anim = lf_mw_animation_new_from_nif(nif, &nif_error);

				if (anim != NULL)
					tracks += lf_mw_animation_get_track_count(anim);
			} else {
				g_autoptr(LfMwMesh) mesh = lf_mw_mesh_new_from_nif(nif, &nif_error);
				guint s;

				for (s = 0; mesh != NULL && s < lf_mw_mesh_get_submesh_count(mesh); s++) {
					submeshes++;
					if (lf_mw_mesh_is_submesh_skinned(mesh, s))
						skinned++;
				}
				if (mesh != NULL)
					triangles += lf_mw_mesh_get_triangle_count(mesh);
			}
		}
		if (nif_error != NULL) {
			failed++;
			g_print("FAILED %s\n", nif_error->message);
		}
		if (kf)
			kfs++;
		else
			nifs++;
	}
	g_print("%s: %u NIF and %u KF files, %u failed, %" G_GUINT64_FORMAT " blocks, %u submeshes "
	        "(%u skinned), %" G_GUINT64_FORMAT " triangles, %u animation tracks, %.0f ms\n",
	        path, nifs, kfs, failed, blocks, submeshes, skinned, triangles, tracks,
	        (gdouble)(g_get_monotonic_time() - start) / 1000.0);
	return failed == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}

gint
lf_dump_cmd_mw_nif(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *label = NULL;
	g_autofree gchar *tree = NULL;

	if (opts->stats)
		return stats(path);

	bytes = lf_dump_mw_load(opts, path, &label);
	if (bytes == NULL)
		return LF_DUMP_EXIT_ERROR;
	nif = lf_mw_nif_new_from_bytes(bytes, label, &error);
	if (nif == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	tree = lf_mw_nif_dump(nif);
	g_print("%s", tree);

	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	if (mesh == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	print_mesh(mesh);
	if (opts->out != NULL)
		return export_mesh(mesh, label, path, opts->out);
	return LF_DUMP_EXIT_OK;
}
