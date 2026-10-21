/*
 * lf-sandbox.c - --sandbox: the game's and the server's sandbox policy
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tooling lane.  The mechanisms are libregnum's (LrgSandbox); this file decides
 * what librefall may touch.  The rule of thumb: everything the game reads
 * is read-only, and the only places it writes are the save directory and
 * the saved variables of the scripting runtime (the per-mod directories
 * and the UI addons' account variables).  The configuration directory in
 * particular stays read-only: it holds config.c, which the next run
 * compiles and runs unsandboxed, so a compromised session must not be
 * able to change it.  See docs/sandbox/sandbox.org.
 */

#include "librefall.h"

#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <glib/gstdio.h>

G_DEFINE_ENUM_TYPE(LfSandboxBubblewrap, lf_sandbox_bubblewrap,
	G_DEFINE_ENUM_VALUE(LF_SANDBOX_BUBBLEWRAP_NEVER, "never"),
	G_DEFINE_ENUM_VALUE(LF_SANDBOX_BUBBLEWRAP_AUTO, "auto"),
	G_DEFINE_ENUM_VALUE(LF_SANDBOX_BUBBLEWRAP_ALWAYS, "always"))

/* set once lf_sandbox_apply() succeeded; main-thread only */
static gboolean sandbox_active = FALSE;

/* the system directories every GLib/GL program reads (those that do not
 * exist on a distribution are skipped when the sandbox is applied) */
static const gchar * const system_read_paths[] = {
	"/usr", "/etc", "/opt", "/lib", "/lib32", "/lib64", "/bin", "/sbin",
	"/sys", "/proc", "/nix/store", "/gnu/store", "/var/cache/fontconfig",
	"/var/lib/flatpak/exports/share", NULL
};

/* device nodes and directories a game opens: the GPU (DRI, NVIDIA, AMD
 * compute), sound, input and HID devices (controllers, headsets) and the
 * usual character devices; never the whole /dev (terminals, disks) */
static const gchar * const device_names[] = {
	"dri", "snd", "input", "null", "zero", "full", "random", "urandom", "kfd", NULL
};
static const gchar * const device_prefixes[] = {
	"nvidia", "hidraw", NULL
};

/* files and directories below $HOME the toolkit reads */
static const gchar * const home_read_paths[] = {
	".Xauthority", ".fonts", ".icons", ".drirc", NULL
};

/* ... and below the XDG directories */
static const gchar * const xdg_data_read[] = { "fonts", "icons", NULL };
static const gchar * const xdg_config_read[] = { "fontconfig", "pulse", "openxr", "gtk-3.0", NULL };
static const gchar * const xdg_cache_read[] = { "fontconfig", NULL };

gchar *
lf_sandbox_get_saved_variables_dir(void)
{
	return lf_profile_build_data_path(lf_profile_get_active(), "saved-variables");
}

gchar *
lf_sandbox_get_addon_variables_dir(void)
{
	return lf_profile_build_config_path(lf_profile_get_active(), "addons");
}

/* a mod id usable as one path component */
static gboolean
mod_id_is_plain(const gchar *mod_id)
{
	const gchar *c;

	if (mod_id == NULL || mod_id[0] == '\0' || strcmp(mod_id, ".") == 0 ||
	    strcmp(mod_id, "..") == 0 || strlen(mod_id) > 128)
		return FALSE;
	for (c = mod_id; *c != '\0'; c++) {
		if (!g_ascii_isalnum(*c) && *c != '.' && *c != '_' && *c != '-')
			return FALSE;
	}
	return TRUE;
}

gchar *
lf_sandbox_get_mod_saved_variables_dir(
	const gchar  *mod_id,
	GError      **error
){
	g_autofree gchar *root = NULL;
	g_autofree gchar *dir = NULL;

	if (!mod_id_is_plain(mod_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "'%s' is not a mod id (letters, digits, '.', '_' and '-')",
		            mod_id != NULL ? mod_id : "(null)");
		return NULL;
	}
	root = lf_sandbox_get_saved_variables_dir();
	dir = g_build_filename(root, "mods", mod_id, NULL);
	if (g_mkdir_with_parents(dir, 0700) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "cannot create %s: %s", dir,
		            g_strerror(errno));
		return NULL;
	}
	return g_steal_pointer(&dir);
}

/* --- policy helpers --- */

static void
allow_read(
	LrgSandbox  *sandbox,
	const gchar *path
){
	if (path != NULL && path[0] != '\0' && g_path_is_absolute(path))
		lrg_sandbox_allow_path(sandbox, path, LRG_SANDBOX_ACCESS_READ);
}

/* read-write, creating the directory first: a rule on a missing path is
 * skipped, and nothing could create it once the sandbox is applied */
static void
allow_write_dir(
	LrgSandbox  *sandbox,
	const gchar *path
){
	if (path == NULL || path[0] == '\0' || !g_path_is_absolute(path))
		return;
	if (g_mkdir_with_parents(path, 0700) != 0)
		g_message("sandbox: cannot create %s: %s; it stays unwritable", path, g_strerror(errno));
	lrg_sandbox_allow_path(sandbox, path, LRG_SANDBOX_ACCESS_READ | LRG_SANDBOX_ACCESS_WRITE);
}

static void
allow_under(
	LrgSandbox          *sandbox,
	const gchar         *base,
	const gchar * const *names
){
	guint i;

	if (base == NULL)
		return;
	for (i = 0; names[i] != NULL; i++) {
		g_autofree gchar *path = g_build_filename(base, names[i], NULL);

		allow_read(sandbox, path);
	}
}

/* the GPU, sound and input devices present now */
static void
allow_devices(LrgSandbox *sandbox)
{
	g_autoptr(GDir) dir = NULL;
	const gchar *name;
	guint i;

	for (i = 0; device_names[i] != NULL; i++) {
		g_autofree gchar *path = g_build_filename("/dev", device_names[i], NULL);

		lrg_sandbox_allow_path(sandbox, path, LRG_SANDBOX_ACCESS_DEVICE);
	}
	dir = g_dir_open("/dev", 0, NULL);
	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		for (i = 0; device_prefixes[i] != NULL; i++) {
			if (g_str_has_prefix(name, device_prefixes[i])) {
				g_autofree gchar *path = g_build_filename("/dev", name, NULL);

				lrg_sandbox_allow_path(sandbox, path, LRG_SANDBOX_ACCESS_DEVICE);
			}
		}
	}
	/* POSIX shared memory (sound servers, some GL drivers): a tmpfs,
	 * gone at reboot, so not a place to persist anything */
	lrg_sandbox_allow_path(sandbox, "/dev/shm", LRG_SANDBOX_ACCESS_READ | LRG_SANDBOX_ACCESS_WRITE);
}

/* the display server, sound server and session bus sockets */
static void
allow_sockets(LrgSandbox *sandbox)
{
	const gchar *runtime;
	const gchar *xauthority;

	runtime = g_get_user_runtime_dir();
	if (runtime != NULL && g_path_is_absolute(runtime))
		lrg_sandbox_allow_path(sandbox, runtime,
		                       LRG_SANDBOX_ACCESS_READ | LRG_SANDBOX_ACCESS_CONNECT);
	lrg_sandbox_allow_path(sandbox, "/tmp/.X11-unix",
	                       LRG_SANDBOX_ACCESS_READ | LRG_SANDBOX_ACCESS_CONNECT);
	xauthority = g_getenv("XAUTHORITY");
	allow_read(sandbox, xauthority);
}

/* the game's own read-only data: install, mods, packs, caches, config */
static void
allow_game_data(
	LrgSandbox  *sandbox,
	LfConfig    *config,
	const gchar *arena2
){
	g_auto(GStrv) mod_paths = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *exe = NULL;
	gchar *value = NULL;
	guint i;
	static const gchar * const path_keys[] = {
		"morrowind-path", "dfmod-mods-dir", "dfmod-dfu-path", "replacements-dir",
		"audio-soundfont", "dfmod-vorbis-setups", "assets-dir", "assets-nexus-key-file", NULL
	};

	/* ARENA2 and the install around it: FALL.EXE (item templates) and
	 * the classic SAVE0 .. SAVE5 directories live beside ARENA2 */
	allow_read(sandbox, arena2);
	if (arena2 != NULL && g_path_is_absolute(arena2)) {
		g_autofree gchar *install = g_path_get_dirname(arena2);

		if (strcmp(install, "/") != 0)
			allow_read(sandbox, install);
	}
	for (i = 0; path_keys[i] != NULL; i++) {
		g_autofree gchar *expanded = NULL;

		g_object_get(config, path_keys[i], &value, NULL);
		if (value != NULL) {
			expanded = lf_fs_expand_home(value, g_get_home_dir());
			allow_read(sandbox, expanded);
		}
		g_clear_pointer(&value, g_free);
	}
	g_object_get(config, "mods-search-paths", &mod_paths, NULL);
	for (i = 0; mod_paths != NULL && mod_paths[i] != NULL; i++) {
		g_autofree gchar *expanded = lf_fs_expand_home(mod_paths[i], g_get_home_dir());

		allow_read(sandbox, expanded);
	}

	/* the user's and the profile's directories (mods, packs, config.c's
	 * cache, compiled crispy mods): readable, never writable */
	path = g_build_filename(g_get_user_data_dir(), "librefall", NULL);
	allow_read(sandbox, path);
	g_clear_pointer(&path, g_free);
	path = g_build_filename(g_get_user_config_dir(), "librefall", NULL);
	allow_read(sandbox, path);
	g_clear_pointer(&path, g_free);
	path = g_build_filename(g_get_user_cache_dir(), "librefall", NULL);
	allow_read(sandbox, path);
	g_clear_pointer(&path, g_free);
	allow_read(sandbox, lf_profile_get_config_dir(lf_profile_get_active()));
	allow_read(sandbox, lf_profile_get_data_dir(lf_profile_get_active()));

	/* the installed data, a relocated (AppImage) install, the build tree
	 * of a development build, and the program's own directory */
	path = g_build_filename(lf_fs_get_install_data_dir(), "librefall", NULL);
	allow_read(sandbox, path);
	g_clear_pointer(&path, g_free);
	allow_read(sandbox, g_getenv("APPDIR"));
	if (g_file_test(LF_DEV_PROJECT_DIR, G_FILE_TEST_IS_DIR))
		allow_read(sandbox, LF_DEV_PROJECT_DIR);
	if (g_file_test(LF_DEV_LIBREGNUM_DIR, G_FILE_TEST_IS_DIR))
		allow_read(sandbox, LF_DEV_LIBREGNUM_DIR);
	exe = g_file_read_link("/proc/self/exe", NULL);
	if (exe != NULL) {
		g_autofree gchar *bin_dir = g_path_get_dirname(exe);
		g_autofree gchar *prefix = g_path_get_dirname(bin_dir);

		/* <prefix>/bin/librefall: the prefix's lib and share */
		if (strcmp(prefix, "/") != 0)
			allow_read(sandbox, prefix);
		else
			allow_read(sandbox, bin_dir);
	}
}

LrgSandbox *
lf_sandbox_new_game_policy(
	LfConfig          *config,
	const gchar       *arena2,
	LrgSandboxNetwork  network,
	guint16            port
){
	g_autoptr(LrgSandbox) sandbox = NULL;
	g_auto(GStrv) write_paths = NULL;
	g_autofree gchar *saves = NULL;
	g_autofree gchar *saved_variables = NULL;
	g_autofree gchar *addon_variables = NULL;
	gboolean require_landlock;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);

	sandbox = lrg_sandbox_new();

	/* --- read-only: the system, the toolkit's files, the game's data --- */
	for (i = 0; system_read_paths[i] != NULL; i++)
		lrg_sandbox_allow_path(sandbox, system_read_paths[i], LRG_SANDBOX_ACCESS_READ);
	allow_under(sandbox, g_get_home_dir(), home_read_paths);
	allow_under(sandbox, g_get_user_data_dir(), xdg_data_read);
	allow_under(sandbox, g_get_user_config_dir(), xdg_config_read);
	allow_under(sandbox, g_get_user_cache_dir(), xdg_cache_read);
	{
		const gchar * const *data_dirs = g_get_system_data_dirs();

		for (i = 0; data_dirs[i] != NULL; i++)
			allow_read(sandbox, data_dirs[i]);
	}
	allow_game_data(sandbox, config, arena2);

	/* --- devices and sockets --- */
	allow_devices(sandbox);
	allow_sockets(sandbox);

	/* --- read-write: saves and the saved variables, nothing else --- */
	g_object_get(config,
	             "saves-dir", &saves,
	             "sandbox-write-paths", &write_paths,
	             "sandbox-require-landlock", &require_landlock,
	             NULL);
	if (saves == NULL)
		saves = lf_save_game_default_directory();
	allow_write_dir(sandbox, saves);
	saved_variables = lf_sandbox_get_saved_variables_dir();
	allow_write_dir(sandbox, saved_variables);
	addon_variables = lf_sandbox_get_addon_variables_dir();
	allow_write_dir(sandbox, addon_variables);
	/* M22: the control sockets' directory (librefallctl, agents): bubblewrap
	 * binds it writable so the socket made inside is the host's, and the
	 * socket file can be removed when the game ends */
	{
		g_autofree gchar *control = lrg_control_runtime_dir(LF_CONTROL_APP);

		allow_write_dir(sandbox, control);
	}
	for (i = 0; write_paths != NULL && write_paths[i] != NULL; i++) {
		g_autofree gchar *expanded = NULL;
		g_autofree gchar *absolute = NULL;

		if (write_paths[i][0] == '\0')
			continue;
		/* "~/x" is below the home, a relative path below the working
		 * directory (`-s sandbox.write-paths=.` in a shell) */
		expanded = lf_fs_expand_home(write_paths[i], g_get_home_dir());
		absolute = g_canonicalize_filename(expanded, NULL);
		allow_write_dir(sandbox, absolute);
	}

	/* --- network and programs --- */
	lrg_sandbox_set_network(sandbox, network);
	if (network == LRG_SANDBOX_NETWORK_CLIENT && port != 0) {
		lrg_sandbox_allow_port(sandbox, port);
		lrg_sandbox_allow_port(sandbox, 53);  /* DNS for the server's name */
	}
	lrg_sandbox_set_allow_exec(sandbox, FALSE);
	lrg_sandbox_set_require_landlock(sandbox, require_landlock);
	return g_steal_pointer(&sandbox);
}

LrgSandbox *
lf_sandbox_new_server_policy(
	guint16              port,
	const gchar         *state_dir,
	const gchar * const *read_paths,
	gboolean             require_landlock
){
	LrgSandbox *sandbox;
	guint i;

	sandbox = lrg_sandbox_new();
	for (i = 0; system_read_paths[i] != NULL; i++)
		lrg_sandbox_allow_path(sandbox, system_read_paths[i], LRG_SANDBOX_ACCESS_READ);
	lrg_sandbox_allow_path(sandbox, "/dev/null", LRG_SANDBOX_ACCESS_DEVICE);
	lrg_sandbox_allow_path(sandbox, "/dev/urandom", LRG_SANDBOX_ACCESS_DEVICE);
	lrg_sandbox_allow_path(sandbox, "/dev/random", LRG_SANDBOX_ACCESS_DEVICE);
	for (i = 0; read_paths != NULL && read_paths[i] != NULL; i++)
		allow_read(sandbox, read_paths[i]);
	allow_write_dir(sandbox, state_dir);
	lrg_sandbox_set_network(sandbox, LRG_SANDBOX_NETWORK_SERVER);
	lrg_sandbox_allow_port(sandbox, port);
	lrg_sandbox_set_allow_exec(sandbox, FALSE);
	lrg_sandbox_set_require_landlock(sandbox, require_landlock);
	return sandbox;
}

gchar *
lf_sandbox_get_server_state_dir(LfServer *server)
{
	g_autofree gchar *absolute = NULL;
	const gchar *location;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	location = lf_server_store_get_location(lf_server_get_store(server));
	/* a database file: its directory holds the journal and the WAL too */
	if (location != NULL && location[0] != '\0' && strcmp(location, ":memory:") != 0 &&
	    !g_str_has_prefix(location, "postgres:")) {
		absolute = g_canonicalize_filename(location, NULL);
		return g_path_get_dirname(absolute);
	}
	/* PostgreSQL (its connection is open before the lock) or in memory:
	 * nothing local to write but an empty state directory */
	return g_build_filename(g_get_user_state_dir(), "librefall-server", NULL);
}

LrgSandbox *
lf_sandbox_new_server_policy_for(
	LfServer    *server,
	const gchar *config_file,
	gboolean     require_landlock
){
	g_autofree gchar *state_dir = NULL;
	g_autofree gchar *config_path = NULL;
	g_autofree gchar *mods_path = NULL;
	const gchar *read_paths[3];
	const gchar *mods_dir;
	guint n;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	state_dir = lf_sandbox_get_server_state_dir(server);
	n = 0;
	if (config_file != NULL && config_file[0] != '\0') {
		config_path = g_canonicalize_filename(config_file, NULL);
		read_paths[n++] = config_path;
	}
	mods_dir = lf_server_config_get_mods_dir(lf_server_get_config(server));
	if (mods_dir != NULL && mods_dir[0] != '\0') {
		mods_path = g_canonicalize_filename(mods_dir, NULL);
		read_paths[n++] = mods_path;
	}
	read_paths[n] = NULL;
	return lf_sandbox_new_server_policy((guint16)lf_server_get_port(server), state_dir,
	                                    read_paths, require_landlock);
}

/* where distributions put libdecor's plugins */
static const gchar * const libdecor_plugin_dirs[] = {
	"/usr/lib64/libdecor/plugins-1",
	"/usr/lib/libdecor/plugins-1",
	"/usr/lib/x86_64-linux-gnu/libdecor/plugins-1",
	"/usr/lib/aarch64-linux-gnu/libdecor/plugins-1",
	"/usr/lib/riscv64-linux-gnu/libdecor/plugins-1",
	NULL
};

/*
 * prepare_desktop:
 * The toolkit pieces a sandboxed window would otherwise trip over, set
 * up before the lock (and before the window opens), each only when the
 * user did not set it:
 *   - GLFW decorates Wayland windows through libdecor, whose GTK plugin
 *     (GNOME's choice) loads icons through gdk-pixbuf's glycin loaders,
 *     which start sandboxed helper programs; with execve denied that
 *     fails and GTK aborts.  LIBDECOR_PLUGIN_DIR points libdecor at a
 *     private directory holding only its cairo plugin (no GTK), or at
 *     an empty one (no decorations) when the cairo plugin is missing.
 *   - GSETTINGS_BACKEND=memory: nothing tries to write dconf's database.
 */
static void
prepare_desktop(void)
{
	g_autofree gchar *private_dir = NULL;
	guint i;

	if (g_getenv("GSETTINGS_BACKEND") == NULL)
		g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
	if (g_getenv("LIBDECOR_PLUGIN_DIR") != NULL)
		return;

	private_dir = g_build_filename(g_get_user_runtime_dir(), "librefall",
	                               "libdecor-plugins", NULL);
	if (g_mkdir_with_parents(private_dir, 0700) != 0) {
		g_debug("sandbox: cannot create %s: %s", private_dir, g_strerror(errno));
		return;
	}
	for (i = 0; libdecor_plugin_dirs[i] != NULL; i++) {
		g_autofree gchar *cairo = g_build_filename(libdecor_plugin_dirs[i], "libdecor-cairo.so", NULL);
		g_autofree gchar *link = g_build_filename(private_dir, "libdecor-cairo.so", NULL);

		if (!g_file_test(cairo, G_FILE_TEST_EXISTS))
			continue;
		g_unlink(link);
		if (symlink(cairo, link) != 0)
			g_debug("sandbox: cannot link %s: %s", link, g_strerror(errno));
		break;
	}
	g_setenv("LIBDECOR_PLUGIN_DIR", private_dir, TRUE);
}

gboolean
lf_sandbox_apply(
	LrgSandbox  *sandbox,
	GError     **error
){
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LRG_IS_SANDBOX(sandbox), FALSE);

	prepare_desktop();

	if (!lrg_sandbox_apply(sandbox, &local)) {
		g_set_error(error, LF_ERROR,
		            g_error_matches(local, LRG_SANDBOX_ERROR, LRG_SANDBOX_ERROR_UNSUPPORTED)
		                ? LF_ERROR_UNSUPPORTED : LF_ERROR_IO,
		            "--sandbox: %s", local->message);
		return FALSE;
	}
	sandbox_active = TRUE;
	return TRUE;
}

gboolean
lf_sandbox_is_active(void)
{
	return sandbox_active;
}

gchar **
lf_sandbox_build_bwrap_argv(
	LrgSandbox          *sandbox,
	const gchar         *bwrap,
	const gchar * const *argv
){
	g_auto(GStrv) inner = NULL;
	GStrvBuilder *builder;
	gchar **result;
	gboolean spliced = FALSE;
	guint i;

	g_return_val_if_fail(LRG_IS_SANDBOX(sandbox), NULL);
	g_return_val_if_fail(argv != NULL && argv[0] != NULL, NULL);

	/* splice --setenv in front of libregnum's "--" */
	inner = lrg_sandbox_build_bwrap_argv(sandbox, bwrap, argv);
	builder = g_strv_builder_new();
	for (i = 0; inner[i] != NULL; i++) {
		if (!spliced && strcmp(inner[i], "--") == 0) {
			spliced = TRUE;
			g_strv_builder_add_many(builder, "--setenv", LF_SANDBOX_OUTER_ENV, "bwrap", NULL);
		}
		g_strv_builder_add(builder, inner[i]);
	}
	result = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return result;
}
