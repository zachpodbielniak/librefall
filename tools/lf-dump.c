/*
 * lf-dump.c - inspect and export Daggerfall data files
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thin CLI over liblibrefall's format readers.  Each subcommand loads
 * one file, prints a summary, and optionally exports decoded data
 * (textures as PNG, models as Wavefront OBJ) for inspection or as a
 * starting point for mods.
 */

#include <librefall.h>
#include <graylib.h>
#include <raylib.h>   /* SetTraceLogLevel: graylib only exposes it via GrlApplication */

#include <stdio.h>
#include <string.h>

#define LF_DUMP_EXIT_OK    (0)
#define LF_DUMP_EXIT_USAGE (1)
#define LF_DUMP_EXIT_ERROR (2)

static gint      opt_record = -1;
static gint      opt_frame = -1;
static gchar    *opt_out = NULL;
static gchar    *opt_palette = NULL;
static gboolean  opt_version = FALSE;
static gboolean  opt_license = FALSE;

static GOptionEntry entries[] = {
	{ "record", 'r', 0, G_OPTION_ARG_INT, &opt_record,
	  "Only this record (texture record or model id)", "N" },
	{ "frame", 'f', 0, G_OPTION_ARG_INT, &opt_frame,
	  "Only this frame (textures)", "N" },
	{ "out", 'o', 0, G_OPTION_ARG_FILENAME, &opt_out,
	  "Export to this directory (PNG for textures, OBJ for models)", "DIR" },
	{ "palette", 'p', 0, G_OPTION_ARG_FILENAME, &opt_palette,
	  "Palette for texture export (default: ART_PAL.COL beside the file)", "FILE" },
	{ "version", 'V', 0, G_OPTION_ARG_NONE, &opt_version,
	  "Print version and exit", NULL },
	{ "license", 0, 0, G_OPTION_ARG_NONE, &opt_license,
	  "Print license information and exit", NULL },
	{ NULL }
};

static const gchar description[] =
	"Commands:\n"
	"  bsa FILE        list the records of a BSA archive\n"
	"  texture FILE    list a TEXTURE.nnn archive; export frames with --out\n"
	"  model FILE      list ARCH3D.BSA models; --record ID details one,\n"
	"                  --out exports it as Wavefront OBJ\n"
	"\n"
	"Examples:\n"
	"  lf-dump bsa ARENA2/BLOCKS.BSA\n"
	"  lf-dump texture ARENA2/TEXTURE.210 --out /tmp/tex\n"
	"  lf-dump texture ARENA2/TEXTURE.210 -r 3 -f 0 --out /tmp/tex\n"
	"  lf-dump model ARENA2/ARCH3D.BSA --record 456 --out /tmp/models\n";

static const gchar license_text[] =
	"lf-dump - part of librefall\n"
	"Copyright (C) 2026 Zach Podbielniak\n"
	"License AGPLv3+: GNU AGPL version 3 or later <https://www.gnu.org/licenses/agpl.html>\n"
	"This is free software: you are free to change and redistribute it.\n"
	"There is NO WARRANTY, to the extent permitted by law.\n";

/* --- bsa --- */

static gint
cmd_bsa(const gchar *path)
{
	g_autoptr(LfBsaFile) bsa = NULL;
	g_autoptr(GError) error = NULL;
	guint i;

	bsa = lf_bsa_file_new_from_file(path, &error);
	if (bsa == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	g_print("%s: %u records, %s directory\n", lf_bsa_file_get_name(bsa),
	        lf_bsa_file_get_count(bsa),
	        lf_enum_to_nick(LF_TYPE_BSA_DIRECTORY_TYPE,
	                        (gint)lf_bsa_file_get_directory_type(bsa)));
	for (i = 0; i < lf_bsa_file_get_count(bsa); i++)
		g_print("%6u  %-16s %10" G_GSIZE_FORMAT "\n", i,
		        lf_bsa_file_get_record_name(bsa, i),
		        lf_bsa_file_get_record_size(bsa, i));
	return LF_DUMP_EXIT_OK;
}

/* --- texture --- */

static LfPalette *
load_texture_palette(
	const gchar  *texture_path,
	GError      **error
){
	g_autofree gchar *dir = NULL;
	g_autofree gchar *col = NULL;

	if (opt_palette != NULL)
		return lf_palette_new_from_file(opt_palette, error);

	dir = g_path_get_dirname(texture_path);
	col = lf_fs_find_child_ci(dir, "ART_PAL.COL");
	if (col == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no ART_PAL.COL next to %s; pass --palette", texture_path);
		return NULL;
	}
	return lf_palette_new_from_file(col, error);
}

/*
 * export_png:
 * Expands the indexed frame through the palette (index 0 transparent,
 * as Daggerfall draws flats) and writes it with graylib.
 */
static gboolean
export_png(
	LfIndexedImage  *image,
	LfPalette       *palette,
	const gchar     *path,
	GError         **error
){
	g_autoptr(GBytes) rgba = NULL;
	g_autoptr(GrlImage) out = NULL;

	rgba = lf_indexed_image_to_rgba(image, palette, LF_TRANSPARENT_INDEX);
	out = grl_image_new_from_pixels((gint)lf_indexed_image_get_width(image),
	                                (gint)lf_indexed_image_get_height(image),
	                                GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                (const guint8 *)g_bytes_get_data(rgba, NULL));
	if (out == NULL || !grl_image_export(out, path)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot write %s", path);
		return FALSE;
	}
	return TRUE;
}

static gint
cmd_texture(const gchar *path)
{
	g_autoptr(LfTextureFile) tex = NULL;
	g_autoptr(LfPalette) palette = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *base = NULL;
	guint record;
	guint failures;

	tex = lf_texture_file_new_from_file(path, &error);
	if (tex == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opt_out != NULL) {
		palette = load_texture_palette(path, &error);
		if (palette == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		if (g_mkdir_with_parents(opt_out, 0755) != 0) {
			g_printerr("lf-dump: cannot create %s\n", opt_out);
			return LF_DUMP_EXIT_ERROR;
		}
	}

	base = g_path_get_basename(path);
	g_print("%s \"%s\": %u records\n", base, lf_texture_file_get_description(tex),
	        lf_texture_file_get_record_count(tex));

	failures = 0;
	for (record = 0; record < lf_texture_file_get_record_count(tex); record++) {
		guint w;
		guint h;
		gint ox;
		gint oy;
		gint sx;
		gint sy;
		guint frames;
		guint frame;

		if (opt_record >= 0 && (guint)opt_record != record)
			continue;

		lf_texture_file_get_size(tex, record, &w, &h);
		lf_texture_file_get_offset(tex, record, &ox, &oy);
		lf_texture_file_get_scale(tex, record, &sx, &sy);
		frames = lf_texture_file_get_frame_count(tex, record);
		g_print("  %3u  %4ux%-4u frames %-3u offset %d,%d scale %d,%d\n",
		        record, w, h, frames, ox, oy, sx, sy);

		if (opt_out == NULL)
			continue;

		/* export every requested frame as <archive>_<record>-<frame>.png */
		for (frame = 0; frame < frames; frame++) {
			g_autoptr(LfIndexedImage) image = NULL;
			g_autoptr(GError) frame_error = NULL;
			g_autofree gchar *name = NULL;
			g_autofree gchar *file = NULL;

			if (opt_frame >= 0 && (guint)opt_frame != frame)
				continue;

			image = lf_texture_file_get_frame(tex, record, frame, &frame_error);
			if (image == NULL) {
				g_printerr("lf-dump: %s\n", frame_error->message);
				failures++;
				continue;
			}

			name = g_strdup_printf("%s_%u-%u.png", base, record, frame);
			file = g_build_filename(opt_out, name, NULL);
			if (!export_png(image, palette, file, &frame_error)) {
				g_printerr("lf-dump: %s\n", frame_error->message);
				failures++;
			}
		}
	}

	return failures == 0 ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}

/* --- model --- */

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

static gint
cmd_model(const gchar *path)
{
	g_autoptr(LfArch3dFile) arch = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint failures;

	arch = lf_arch3d_file_new_from_file(path, &error);
	if (arch == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}

	if (opt_record < 0) {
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

		mesh = lf_arch3d_file_get_mesh_by_id(arch, (guint32)opt_record, &error);
		if (mesh == NULL) {
			g_printerr("lf-dump: %s\n", error->message);
			return LF_DUMP_EXIT_ERROR;
		}
		print_mesh(mesh);

		if (opt_out != NULL) {
			g_autofree gchar *name = NULL;
			g_autofree gchar *file = NULL;

			if (g_mkdir_with_parents(opt_out, 0755) != 0) {
				g_printerr("lf-dump: cannot create %s\n", opt_out);
				return LF_DUMP_EXIT_ERROR;
			}
			name = g_strdup_printf("model_%d.obj", opt_record);
			file = g_build_filename(opt_out, name, NULL);
			if (!export_obj(mesh, file, &error)) {
				g_printerr("lf-dump: %s\n", error->message);
				return LF_DUMP_EXIT_ERROR;
			}
			g_print("wrote %s\n", file);
		}
	}
	return LF_DUMP_EXIT_OK;
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(GOptionContext) context = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *command;
	gint status;

	context = g_option_context_new("COMMAND FILE - inspect Daggerfall data files");
	g_option_context_set_description(context, description);
	g_option_context_add_main_entries(context, entries, NULL);
	if (!g_option_context_parse(context, &argc, &argv, &error)) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_USAGE;
	}

	/* raylib logs every file write at INFO; keep the CLI quiet */
	SetTraceLogLevel(LOG_WARNING);

	if (opt_version) {
		g_print("lf-dump %s\n", lf_get_version());
		return LF_DUMP_EXIT_OK;
	}
	if (opt_license) {
		g_print("%s", license_text);
		return LF_DUMP_EXIT_OK;
	}

	if (argc != 3) {
		g_autofree gchar *help = NULL;

		help = g_option_context_get_help(context, TRUE, NULL);
		g_printerr("%s", help);
		return LF_DUMP_EXIT_USAGE;
	}

	command = argv[1];
	if (g_strcmp0(command, "bsa") == 0)
		status = cmd_bsa(argv[2]);
	else if (g_strcmp0(command, "texture") == 0)
		status = cmd_texture(argv[2]);
	else if (g_strcmp0(command, "model") == 0)
		status = cmd_model(argv[2]);
	else {
		g_printerr("lf-dump: unknown command '%s' (bsa, texture, model)\n", command);
		status = LF_DUMP_EXIT_USAGE;
	}

	g_free(opt_out);
	g_free(opt_palette);
	return status;
}
