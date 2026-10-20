/*
 * lf-install.c - a candidate Daggerfall installation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Validation mirrors Daggerfall Unity's DFValidator (MIT, Daggerfall
 * Workshop): the core archives must exist and at least 472 TEXTURE.nnn
 * files must be present.  Videos are optional, as in DFU.  librefall
 * also requires FALL.EXE, beside ARENA2 or inside it: item templates
 * live there, and a copy of ARENA2 alone is not a complete install.
 */

#include "librefall.h"

/* minimum TEXTURE.??? count of a complete install (DFValidator) */
#define LF_INSTALL_MIN_TEXTURES (472)

/* layouts below an install root, most specific first */
static const gchar * const arena2_layouts[] = {
	".",
	"ARENA2",
	"DAGGER/ARENA2",
	"DF/DAGGER/ARENA2",
	NULL
};

/* files that mark a directory as ARENA2 even when incomplete */
static const gchar * const arena2_markers[] = {
	"ARCH3D.BSA", "BLOCKS.BSA", "MAPS.BSA", NULL
};

/* files a complete ARENA2 directory needs */
static const gchar * const arena2_required[] = {
	"ARCH3D.BSA", "BLOCKS.BSA", "MAPS.BSA", "DAGGER.SND", "WOODS.WLD", NULL
};

struct _LfInstall {
	gint             ref_count;
	LfInstallSource  source;
	gchar           *path;
	gchar           *detail;
	gchar           *arena2_path;
	LfInstallStatus  status;
	GStrv            missing;
};

G_DEFINE_BOXED_TYPE(LfInstall, lf_install, lf_install_ref, lf_install_unref)

static gboolean
has_marker(const gchar *dir)
{
	guint i;

	for (i = 0; arena2_markers[i] != NULL; i++) {
		g_autofree gchar *found = NULL;

		found = lf_fs_find_child_ci(dir, arena2_markers[i]);
		if (found != NULL && g_file_test(found, G_FILE_TEST_IS_REGULAR))
			return TRUE;
	}
	return FALSE;
}

gchar *
lf_install_find_arena2(const gchar *path)
{
	guint i;

	g_return_val_if_fail(path != NULL, NULL);

	if (!g_file_test(path, G_FILE_TEST_IS_DIR))
		return NULL;

	for (i = 0; arena2_layouts[i] != NULL; i++) {
		g_autofree gchar *dir = NULL;

		dir = lf_fs_resolve_ci(path, arena2_layouts[i]);
		if (dir != NULL && g_file_test(dir, G_FILE_TEST_IS_DIR) && has_marker(dir))
			return g_steal_pointer(&dir);
	}
	return NULL;
}

/*
 * fall_exe_present:
 * FALL.EXE is not an ARENA2 child.  Steam and the CD put it in the
 * DAGGER directory beside ARENA2; a hand copy may drop it inside.
 */
static gboolean
fall_exe_present(const gchar *arena2)
{
	g_autofree gchar *parent = NULL;
	g_autofree gchar *found = NULL;

	parent = g_path_get_dirname(arena2);
	found = lf_fs_find_child_ci(parent, "FALL.EXE");
	if (found != NULL && g_file_test(found, G_FILE_TEST_IS_REGULAR))
		return TRUE;
	g_clear_pointer(&found, g_free);
	found = lf_fs_find_child_ci(arena2, "FALL.EXE");
	return found != NULL && g_file_test(found, G_FILE_TEST_IS_REGULAR);
}

/*
 * validate:
 * Fills arena2_path, status and missing from self->path.
 */
static void
validate(LfInstall *self)
{
	GPtrArray *missing;
	guint textures;
	guint i;

	missing = g_ptr_array_new_with_free_func(g_free);
	self->arena2_path = lf_install_find_arena2(self->path);

	if (self->arena2_path == NULL) {
		self->status = LF_INSTALL_STATUS_NOT_FOUND;
		g_ptr_array_add(missing, NULL);
		self->missing = (GStrv)g_ptr_array_free(missing, FALSE);
		return;
	}

	for (i = 0; arena2_required[i] != NULL; i++) {
		g_autofree gchar *found = NULL;

		found = lf_fs_find_child_ci(self->arena2_path, arena2_required[i]);
		if (found == NULL || !g_file_test(found, G_FILE_TEST_IS_REGULAR))
			g_ptr_array_add(missing, g_strdup(arena2_required[i]));
	}

	textures = lf_fs_count_matching_ci(self->arena2_path, "TEXTURE.???");
	if (textures < LF_INSTALL_MIN_TEXTURES)
		g_ptr_array_add(missing, g_strdup_printf("TEXTURE.??? (%u of %d)",
		                                         textures, LF_INSTALL_MIN_TEXTURES));

	if (!fall_exe_present(self->arena2_path))
		g_ptr_array_add(missing, g_strdup("FALL.EXE"));

	self->status = missing->len == 0 ? LF_INSTALL_STATUS_VALID
	                                 : LF_INSTALL_STATUS_INCOMPLETE;
	g_ptr_array_add(missing, NULL);
	self->missing = (GStrv)g_ptr_array_free(missing, FALSE);
}

LfInstall *
lf_install_new(
	LfInstallSource  source,
	const gchar     *path,
	const gchar     *detail
){
	LfInstall *self;

	g_return_val_if_fail(path != NULL, NULL);

	self = g_new0(LfInstall, 1);
	self->ref_count = 1;
	self->source = source;
	self->path = g_strdup(path);
	self->detail = g_strdup(detail);
	validate(self);
	return self;
}

LfInstall *
lf_install_ref(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_install_unref(LfInstall *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;

	g_free(self->path);
	g_free(self->detail);
	g_free(self->arena2_path);
	g_strfreev(self->missing);
	g_free(self);
}

LfInstallSource
lf_install_get_source(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, LF_INSTALL_SOURCE_STANDARD);
	return self->source;
}

const gchar *
lf_install_get_path(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->path;
}

const gchar *
lf_install_get_detail(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->detail;
}

const gchar *
lf_install_get_arena2_path(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return self->arena2_path;
}

LfInstallStatus
lf_install_get_status(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, LF_INSTALL_STATUS_NOT_FOUND);
	return self->status;
}

const gchar * const *
lf_install_get_missing(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return (const gchar * const *)self->missing;
}

gboolean
lf_install_is_valid(LfInstall *self)
{
	g_return_val_if_fail(self != NULL, FALSE);
	return self->status == LF_INSTALL_STATUS_VALID;
}

gchar *
lf_install_describe(LfInstall *self)
{
	GString *out;

	g_return_val_if_fail(self != NULL, NULL);

	out = g_string_new(NULL);
	g_string_append_printf(out, "%-15s %-10s %s",
	                       lf_enum_to_nick(LF_TYPE_INSTALL_SOURCE, (gint)self->source),
	                       lf_enum_to_nick(LF_TYPE_INSTALL_STATUS, (gint)self->status),
	                       self->arena2_path != NULL ? self->arena2_path : self->path);

	if (self->detail != NULL)
		g_string_append_printf(out, "  (%s)", self->detail);

	if (self->status == LF_INSTALL_STATUS_INCOMPLETE) {
		g_autofree gchar *joined = NULL;

		joined = g_strjoinv(", ", self->missing);
		g_string_append_printf(out, "  missing: %s", joined);
	}

	return g_string_free(out, FALSE);
}
