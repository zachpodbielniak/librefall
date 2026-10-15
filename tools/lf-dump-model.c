/*
 * lf-dump-model.c - lf-dump: list ARCH3D models, export one as Wavefront OBJ
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One lf-dump subcommand; registered in tools/lf-dump.h
 * (LF_DUMP_COMMANDS).  Moved out of lf-dump.c in M2 (U2.0) without
 * behaviour change.
 */

#include "lf-dump.h"

static void
print_mesh(LfMesh *mesh)
{
	gfloat min[3];
	gfloat max[3];
	guint s;

	lf_mesh_get_bounds(mesh, min, max);
	g_print("model %u: radius %.2f, %u triangles, bounds (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n",
	        lf_mesh_get_object_id(mesh), (gdouble)lf_mesh_get_radius(mesh),
	        lf_mesh_get_triangle_count(mesh),
	        (gdouble)min[0], (gdouble)min[1], (gdouble)min[2],
	        (gdouble)max[0], (gdouble)max[1], (gdouble)max[2]);

	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		guint archive;
		guint record;
		guint n_points;
		guint n_faces;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		lf_mesh_get_submesh_points(mesh, s, &n_points);
		lf_mesh_get_submesh_faces(mesh, s, &n_faces);
		g_print("  submesh %u: TEXTURE.%03u record %u, %u faces, %u points\n",
		        s, archive, record, n_faces, n_points);
	}
}

/*
 * export_obj:
 * Writes the model in engine orientation (Y up, 1/40 scale as the
 * renderer will use), one OBJ group per texture so it can be checked
 * in any modeller.
 */
static gboolean
export_obj(
	LfMesh       *mesh,
	const gchar  *path,
	GError      **error
){
	GString *obj;
	guint s;
	guint vertex_base;

	obj = g_string_new(NULL);
	g_string_append_printf(obj, "# ARCH3D model %u exported by lf-dump\n",
	                       lf_mesh_get_object_id(mesh));

	vertex_base = 1;
	for (s = 0; s < lf_mesh_get_submesh_count(mesh); s++) {
		const LfMeshPoint *pts;
		g_autofree guint32 *indices = NULL;
		guint archive;
		guint record;
		guint n_points;
		guint n_indices;
		guint i;

		lf_mesh_get_submesh_texture(mesh, s, &archive, &record);
		pts = lf_mesh_get_submesh_points(mesh, s, &n_points);
		indices = lf_mesh_triangulate_submesh(mesh, s, &n_indices);

		g_string_append_printf(obj, "g texture_%03u_%u\n", archive, record);
		for (i = 0; i < n_points; i++) {
			g_string_append_printf(obj, "v %f %f %f\n",
			                       (gdouble)(pts[i].x * 0.025f),
			                       (gdouble)(-pts[i].y * 0.025f),
			                       (gdouble)(pts[i].z * 0.025f));
			g_string_append_printf(obj, "vt %f %f\n",
			                       (gdouble)pts[i].u, (gdouble)-pts[i].v);
			g_string_append_printf(obj, "vn %f %f %f\n",
			                       (gdouble)pts[i].nx, (gdouble)-pts[i].ny,
			                       (gdouble)pts[i].nz);
		}
		for (i = 0; i + 2 < n_indices; i += 3) {
			guint a;
			guint b;
			guint c;

			a = vertex_base + indices[i];
			b = vertex_base + indices[i + 1];
			c = vertex_base + indices[i + 2];
			g_string_append_printf(obj, "f %u/%u/%u %u/%u/%u %u/%u/%u\n",
			                       a, a, a, b, b, b, c, c, c);
		}
		vertex_base += n_points;
	}

	if (!g_file_set_contents(path, obj->str, (gssize)obj->len, error)) {
		g_string_free(obj, TRUE);
		return FALSE;
	}
	g_string_free(obj, TRUE);
	return TRUE;
}

gint
lf_dump_cmd_model(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfArch3dFile) arch = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint failures;

	arch = lf_arch3d_file_new_from_file(path, &error);
	if (arch == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opts->record < 0) {
		/* summary of every model; decoding all doubles as a self-test */
		failures = 0;
		g_print("%u models\n", lf_arch3d_file_get_count(arch));
		for (i = 0; i < lf_arch3d_file_get_count(arch); i++) {
			g_autoptr(LfMesh) mesh = NULL;
			g_autoptr(GError) mesh_error = NULL;

			mesh = lf_arch3d_file_get_mesh(arch, i, &mesh_error);
			if (mesh == NULL) {
				g_printerr("lf-dump: %s\n", mesh_error->message);
				failures++;
				continue;
			}
			g_print("%6u  id %-6u %5u tris %2u textures\n", i,
			        lf_mesh_get_object_id(mesh), lf_mesh_get_triangle_count(mesh),
			        lf_mesh_get_submesh_count(mesh));
		}
		return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
	}

	{
		g_autoptr(LfMesh) mesh = NULL;

		mesh = lf_arch3d_file_get_mesh_by_id(arch, (guint32)opts->record, &error);
		if (mesh == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		print_mesh(mesh);

		if (opts->out != NULL) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *file = NULL;

			if (g_mkdir_with_parents(opts->out, 0755) != 0) {
				g_printerr("lf-dump: cannot create %s\n", opts->out);
				return LF_DUMP_EXIT_ERROR;
			}
			name = g_strdup_printf("model_%d.obj", opts->record);
			file = g_build_filename(opts->out, name, NULL);
			if (!export_obj(mesh, file, &error)) {
				g_printerr("lf-dump: %s\n", error->message);
				return LF_DUMP_EXIT_ERROR;
			}
			g_print("wrote %s\n", file);
		}
	}
	return LF_DUMP_EXIT_OK;
}
