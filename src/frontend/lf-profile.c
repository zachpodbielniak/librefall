/*
 * lf-profile.c - player profiles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 unit U8.6.  A profile is two directories (configuration and data)
 * computed from the XDG directories when the object is made; the
 * default profile's are librefall's historic paths, so a plain run
 * reads and writes exactly what it always did.  Deleting moves the two
 * directories aside instead of removing them (a player's saves are
 * never lost).  See docs/frontend/profiles.org.
 */

#include "librefall.h"

#include <errno.h>
#include <string.h>
#include <glib/gstdio.h>

#define PROFILES_DIR "profiles"
#define DELETED_DIR  "deleted-profiles"

struct _LfProfile {
	GObject  parent_instance;

	gchar   *name;
	gchar   *config_dir;
	gchar   *data_dir;
};

G_DEFINE_FINAL_TYPE(LfProfile, lf_profile, G_TYPE_OBJECT)

/* the process's profile (lf_profile_get_active()); main-thread only */
static LfProfile *active_profile = NULL;

/* the profile to restart into (lf_profile_request_switch()) */
static gchar *requested_switch = NULL;

static void
lf_profile_finalize(GObject *object)
{
	LfProfile *self;

	self = LF_PROFILE(object);
	g_free(self->name);
	g_free(self->config_dir);
	g_free(self->data_dir);

	G_OBJECT_CLASS(lf_profile_parent_class)->finalize(object);
}

static void
lf_profile_class_init(LfProfileClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_profile_finalize;
}

static void
lf_profile_init(LfProfile *self)
{
	self->name = NULL;
	self->config_dir = NULL;
	self->data_dir = NULL;
}

/*
 * lf_profile_name_is_valid:
 * Letters, digits, '-' and '_', a letter or digit first, at most
 * LF_PROFILE_NAME_MAX bytes; "default" only in that spelling.
 */
gboolean
lf_profile_name_is_valid(
	const gchar  *name,
	GError      **error
){
	gsize length;
	gsize i;

	if (name == NULL || name[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a profile needs a name");
		return FALSE;
	}
	length = strlen(name);
	if (length > LF_PROFILE_NAME_MAX) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "profile name '%s' is longer than %d characters", name, LF_PROFILE_NAME_MAX);
		return FALSE;
	}
	if (!g_ascii_isalnum(name[0])) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "profile name '%s' must start with a letter or a digit", name);
		return FALSE;
	}
	for (i = 0; i < length; i++) {
		if (!g_ascii_isalnum(name[i]) && name[i] != '-' && name[i] != '_') {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "profile name '%s' may only hold letters, digits, '-' and '_'", name);
			return FALSE;
		}
	}
	/* "Default" and friends would share the default's meaning */
	if (g_ascii_strcasecmp(name, LF_PROFILE_DEFAULT) == 0 && strcmp(name, LF_PROFILE_DEFAULT) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "profile name '%s' is reserved (the default profile is '%s')", name,
		            LF_PROFILE_DEFAULT);
		return FALSE;
	}
	return TRUE;
}

LfProfile *
lf_profile_new(
	const gchar  *name,
	GError      **error
){
	LfProfile *self;

	if (name == NULL)
		name = LF_PROFILE_DEFAULT;
	if (!lf_profile_name_is_valid(name, error))
		return NULL;

	self = (LfProfile *)g_object_new(LF_TYPE_PROFILE, NULL);
	self->name = g_strdup(name);
	if (strcmp(name, LF_PROFILE_DEFAULT) == 0) {
		/* the historic paths: existing files stay where they are */
		self->config_dir = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
		self->data_dir = g_build_filename(g_get_user_data_dir(), "librefall", NULL);
	} else {
		self->config_dir = g_build_filename(g_get_user_config_dir(), "librefall", PROFILES_DIR, name, NULL);
		self->data_dir = g_build_filename(g_get_user_data_dir(), "librefall", PROFILES_DIR, name, NULL);
	}
	return self;
}

const gchar *
lf_profile_get_name(LfProfile *self)
{
	g_return_val_if_fail(LF_IS_PROFILE(self), NULL);
	return self->name;
}

gboolean
lf_profile_is_default(LfProfile *self)
{
	g_return_val_if_fail(LF_IS_PROFILE(self), FALSE);
	return strcmp(self->name, LF_PROFILE_DEFAULT) == 0;
}

const gchar *
lf_profile_get_config_dir(LfProfile *self)
{
	g_return_val_if_fail(LF_IS_PROFILE(self), NULL);
	return self->config_dir;
}

const gchar *
lf_profile_get_data_dir(LfProfile *self)
{
	g_return_val_if_fail(LF_IS_PROFILE(self), NULL);
	return self->data_dir;
}

gchar *
lf_profile_build_config_path(
	LfProfile   *self,
	const gchar *file
){
	g_return_val_if_fail(LF_IS_PROFILE(self), NULL);
	g_return_val_if_fail(file != NULL, NULL);
	return g_build_filename(self->config_dir, file, NULL);
}

gchar *
lf_profile_build_data_path(
	LfProfile   *self,
	const gchar *file
){
	g_return_val_if_fail(LF_IS_PROFILE(self), NULL);
	g_return_val_if_fail(file != NULL, NULL);
	return g_build_filename(self->data_dir, file, NULL);
}

gchar *
lf_profile_get_saves_dir(LfProfile *self)
{
	return lf_profile_build_data_path(self, "saves");
}

gchar *
lf_profile_get_screenshots_dir(LfProfile *self)
{
	return lf_profile_build_data_path(self, LF_PROFILE_SCREENSHOTS_DIR);
}

gboolean
lf_profile_exists(LfProfile *self)
{
	g_return_val_if_fail(LF_IS_PROFILE(self), FALSE);

	if (lf_profile_is_default(self))
		return TRUE;
	return g_file_test(self->config_dir, G_FILE_TEST_IS_DIR) ||
	       g_file_test(self->data_dir, G_FILE_TEST_IS_DIR);
}

/* mkdir -p with an LF_ERROR_IO naming the directory */
static gboolean
make_dir(
	const gchar  *dir,
	GError      **error
){
	gint saved;

	if (g_mkdir_with_parents(dir, 0755) == 0)
		return TRUE;
	saved = errno;
	g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s: %s", dir, g_strerror(saved));
	return FALSE;
}

gboolean
lf_profile_ensure(
	LfProfile  *self,
	GError    **error
){
	g_return_val_if_fail(LF_IS_PROFILE(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	return make_dir(self->config_dir, error) && make_dir(self->data_dir, error);
}

/* whether @self's paths were made from the XDG directories of now */
static gboolean
paths_current(LfProfile *self)
{
	g_autofree gchar *config_root = NULL;

	config_root = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	return g_str_has_prefix(self->config_dir, config_root);
}

/*
 * lf_profile_get_active:
 * The XDG directories can change under a running process (GTest's
 * isolated directories, a test that sets them); the active profile then
 * is made again with the same name, so its paths follow.
 */
LfProfile *
lf_profile_get_active(void)
{
	if (active_profile != NULL && !paths_current(active_profile)) {
		LfProfile *again;

		again = lf_profile_new(active_profile->name, NULL);
		g_object_unref(active_profile);
		active_profile = again;
	}
	if (active_profile == NULL)
		active_profile = lf_profile_new(LF_PROFILE_DEFAULT, NULL);
	return active_profile;
}

void
lf_profile_set_active(LfProfile *profile)
{
	g_return_if_fail(profile == NULL || LF_IS_PROFILE(profile));

	if (profile != NULL)
		g_object_ref(profile);
	g_clear_object(&active_profile);
	active_profile = profile;
}

/* the valid names with a directory under @parent, into @names */
static void
collect_names(
	const gchar *parent,
	GHashTable  *names
){
	g_autoptr(GDir) dir = NULL;
	const gchar *entry;

	dir = g_dir_open(parent, 0, NULL);
	if (dir == NULL)
		return;
	while ((entry = g_dir_read_name(dir)) != NULL) {
		g_autofree gchar *path = g_build_filename(parent, entry, NULL);

		if (strcmp(entry, LF_PROFILE_DEFAULT) != 0 && lf_profile_name_is_valid(entry, NULL) &&
		    g_file_test(path, G_FILE_TEST_IS_DIR))
			g_hash_table_add(names, g_strdup(entry));
	}
}

static gint
compare_names(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
lf_profile_list(void)
{
	g_autoptr(GHashTable) names = NULL;
	g_autofree gchar *config_parent = NULL;
	g_autofree gchar *data_parent = NULL;
	g_autofree gpointer *keys = NULL;
	GPtrArray *out;
	guint n;
	guint i;

	names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	config_parent = g_build_filename(g_get_user_config_dir(), "librefall", PROFILES_DIR, NULL);
	data_parent = g_build_filename(g_get_user_data_dir(), "librefall", PROFILES_DIR, NULL);
	collect_names(config_parent, names);
	collect_names(data_parent, names);

	keys = g_hash_table_get_keys_as_array(names, &n);
	qsort(keys, n, sizeof(gpointer), compare_names);
	out = g_ptr_array_new();
	g_ptr_array_add(out, g_strdup(LF_PROFILE_DEFAULT));
	for (i = 0; i < n; i++)
		g_ptr_array_add(out, g_strdup((const gchar *)keys[i]));
	g_ptr_array_add(out, NULL);
	return (gchar **)g_ptr_array_free(out, FALSE);
}

LfProfile *
lf_profile_create(
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfProfile) profile = NULL;

	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	profile = lf_profile_new(name, error);
	if (profile == NULL)
		return NULL;
	if (lf_profile_exists(profile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the profile '%s' exists already", name);
		return NULL;
	}
	if (!lf_profile_ensure(profile, error))
		return NULL;
	return (LfProfile *)g_steal_pointer(&profile);
}

/* moves @from (when it exists) to @to, creating @to's parent */
static gboolean
move_aside(
	const gchar  *from,
	const gchar  *to,
	GError      **error
){
	g_autofree gchar *parent = NULL;
	gint saved;

	if (!g_file_test(from, G_FILE_TEST_IS_DIR))
		return TRUE;
	parent = g_path_get_dirname(to);
	if (!make_dir(parent, error))
		return FALSE;
	if (g_rename(from, to) == 0)
		return TRUE;
	saved = errno;
	g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot move %s to %s: %s", from, to, g_strerror(saved));
	return FALSE;
}

gboolean
lf_profile_delete(
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfProfile) profile = NULL;
	g_autoptr(GDateTime) now = NULL;
	g_autofree gchar *stamp = NULL;
	g_autofree gchar *aside = NULL;
	g_autofree gchar *config_to = NULL;
	g_autofree gchar *data_to = NULL;

	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	profile = lf_profile_new(name, error);
	if (profile == NULL)
		return FALSE;
	if (lf_profile_is_default(profile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the default profile cannot be deleted");
		return FALSE;
	}
	if (strcmp(lf_profile_get_name(lf_profile_get_active()), name) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "the profile '%s' is in use; switch to another one first", name);
		return FALSE;
	}
	if (!lf_profile_exists(profile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no profile '%s'", name);
		return FALSE;
	}

	/* deleted-profiles/NAME-YYYYmmddTHHMMSSZ/{config,data} */
	now = g_date_time_new_now_utc();
	stamp = g_date_time_format(now, "%Y%m%dT%H%M%SZ");
	aside = g_strdup_printf("%s-%s", name, stamp);
	config_to = g_build_filename(g_get_user_data_dir(), "librefall", DELETED_DIR, aside, "config", NULL);
	data_to = g_build_filename(g_get_user_data_dir(), "librefall", DELETED_DIR, aside, "data", NULL);
	if (g_file_test(config_to, G_FILE_TEST_EXISTS) || g_file_test(data_to, G_FILE_TEST_EXISTS)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s exists already; try again in a second", aside);
		return FALSE;
	}
	return move_aside(profile->config_dir, config_to, error) &&
	       move_aside(profile->data_dir, data_to, error);
}

gboolean
lf_profile_request_switch(
	const gchar  *name,
	GError      **error
){
	g_autoptr(LfProfile) profile = NULL;

	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (name == NULL) {
		g_clear_pointer(&requested_switch, g_free);
		return TRUE;
	}
	profile = lf_profile_new(name, error);
	if (profile == NULL)
		return FALSE;
	if (!lf_profile_exists(profile)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "there is no profile '%s'", name);
		return FALSE;
	}
	g_free(requested_switch);
	requested_switch = g_strdup(name);
	return TRUE;
}

const gchar *
lf_profile_get_requested_switch(void)
{
	return requested_switch;
}
