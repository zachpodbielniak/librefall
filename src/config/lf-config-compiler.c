/*
 * lf-config-compiler.c - compile and load the C configuration
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Follows the gst/gowl design: crispy compiles config.c to a cached
 * shared object, GModule loads it and calls its entry point.  The
 * phases are kept separate (compile, resolve symbol, apply) so a
 * failure in any of them leaves the live configuration untouched.
 */

#include "librefall.h"
#include "config/lf-config-compiler-private.h"

#define CRISPY_COMPILATION
#include <crispy.h>

#include <gio/gio.h>
#include <gmodule.h>
#include <string.h>

typedef gboolean (*LfConfigInitFunc)(LfConfig *config, LfHookBus *hooks);

struct _LfConfigCompiler {
	GObject             parent_instance;

	CrispyGccCompiler  *compiler;
	CrispyFileCache    *cache;
};

G_DEFINE_FINAL_TYPE(LfConfigCompiler, lf_config_compiler, G_TYPE_OBJECT)

static void
lf_config_compiler_finalize(GObject *object)
{
	LfConfigCompiler *self;

	self = LF_CONFIG_COMPILER(object);
	g_clear_object(&self->compiler);
	g_clear_object(&self->cache);

	G_OBJECT_CLASS(lf_config_compiler_parent_class)->finalize(object);
}

static void
lf_config_compiler_class_init(LfConfigCompilerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_config_compiler_finalize;
}

static void
lf_config_compiler_init(LfConfigCompiler *self)
{
	self->compiler = NULL;
	self->cache = NULL;
}

/* --- flag discovery --- */

/*
 * run_pkg_config:
 * Captures `pkg-config ARGS` output.  Returns NULL (no error) when the
 * package is not installed, which is the normal development case.
 */
static gchar *
run_pkg_config(const gchar *args)
{
	g_autofree gchar *cmd = NULL;
	g_autofree gchar *out = NULL;
	g_autofree gchar *err = NULL;
	gint status;

	/* capture stderr: "package not found" is expected in dev builds */
	cmd = g_strdup_printf("pkg-config %s", args);
	if (!g_spawn_command_line_sync(cmd, &out, &err, &status, NULL))
		return NULL;
	if (!g_spawn_check_wait_status(status, NULL))
		return NULL;

	g_strstrip(out);
	return g_steal_pointer(&out);
}

/*
 * lf_config_compiler_get_include_flags:
 * Installed builds publish librefall-1.pc.  Development builds point at
 * the source tree: build/include/librefall (a symlink to src/) for
 * <librefall/librefall.h>, src/ itself for the sub-headers' relative
 * includes, and the vendored engine headers.  Shared with the mod host,
 * which compiles crispy C mods against the same headers.
 */
gchar *
lf_config_compiler_get_include_flags(void)
{
	gchar *flags;

	flags = run_pkg_config("--cflags librefall-1");
	if (flags != NULL)
		return flags;

#if defined(LF_DEV_INCLUDE_DIR) && defined(LF_DEV_LIBREGNUM_DIR)
	{
		g_autofree gchar *json = NULL;

		/* the engine location comes from the build (LIBREGNUM_DIR), so a
		 * worktree or out-of-tree libregnum works too; json-glib's
		 * headers too (M22: libregnum's control headers, which
		 * libregnum.h includes, use it), from pkg-config */
		json = run_pkg_config("--cflags json-glib-1.0");
		return g_strconcat(
		"-I" LF_DEV_INCLUDE_DIR
		" -I" LF_DEV_INCLUDE_DIR "/librefall"
		" -isystem " LF_DEV_LIBREGNUM_DIR "/src"
		" -isystem " LF_DEV_LIBREGNUM_DIR "/deps/graylib/src"
		" -isystem " LF_DEV_LIBREGNUM_DIR "/deps/graylib/deps/raylib/src"
		" -isystem " LF_DEV_LIBREGNUM_DIR "/deps/yaml-glib/src"
		" -isystem " LF_DEV_LIBREGNUM_DIR "/deps/crispy/src",
		json != NULL ? " " : "", json != NULL ? json : "", NULL);
	}
#else
	return g_strdup("");
#endif
}

/*
 * extract_crispy_params:
 * Returns the value of a `#define CRISPY_PARAMS "..."` line (quotes
 * stripped), or an empty string.
 */
static gchar *
extract_crispy_params(const gchar *source)
{
	const gchar *pos;

	pos = source;
	while (pos != NULL && *pos != '\0') {
		const gchar *line_end;

		line_end = strchr(pos, '\n');
		if (line_end == NULL)
			line_end = pos + strlen(pos);

		if (g_str_has_prefix(pos, "#define CRISPY_PARAMS")) {
			const gchar *value;
			gchar *text;
			gsize len;

			value = pos + strlen("#define CRISPY_PARAMS");
			text = g_strndup(value, (gsize)(line_end - value));
			g_strstrip(text);

			len = strlen(text);
			if (len >= 2 && text[0] == '"' && text[len - 1] == '"') {
				gchar *unquoted;

				unquoted = g_strndup(text + 1, len - 2);
				g_free(text);
				text = unquoted;
			}
			return text;
		}

		pos = (*line_end == '\n') ? line_end + 1 : NULL;
	}

	return g_strdup("");
}

/*
 * shell_expand:
 * Expands CRISPY_PARAMS through /bin/sh so $(pkg-config ...) works,
 * re-quoting each resulting word so argument boundaries survive the
 * compiler's own word splitting.
 */
static gchar *
shell_expand(
	const gchar  *params,
	GError      **error
){
	g_autofree gchar *script = NULL;
	g_autoptr(GSubprocess) process = NULL;
	g_autoptr(GBytes) output = NULL;
	g_autoptr(GBytes) diagnostics = NULL;
	GString *flags;
	const gchar *data;
	gsize length;
	gsize offset;

	if (params == NULL || params[0] == '\0')
		return g_strdup("");

	script = g_strdup_printf("printf '%%s\\0' %s", params);
	process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
	                           G_SUBPROCESS_FLAGS_STDERR_PIPE,
	                           error, "/bin/sh", "-c", script, NULL);
	if (process == NULL ||
	    !g_subprocess_communicate(process, NULL, NULL, &output, &diagnostics, error))
		return NULL;

	if (!g_subprocess_get_successful(process)) {
		data = g_bytes_get_data(diagnostics, &length);
		g_set_error(error, LF_ERROR, LF_ERROR_COMPILE,
		            "CRISPY_PARAMS expansion failed: %.*s",
		            (gint)MIN(length, (gsize)G_MAXINT), data != NULL ? data : "");
		return NULL;
	}

	flags = g_string_new(NULL);
	data = g_bytes_get_data(output, &length);
	for (offset = 0; offset < length; ) {
		const gchar *end;
		gsize arg_len;
		g_autofree gchar *argument = NULL;
		g_autofree gchar *quoted = NULL;

		end = memchr(data + offset, '\0', length - offset);
		arg_len = end != NULL ? (gsize)(end - (data + offset)) : length - offset;
		argument = g_strndup(data + offset, arg_len);
		quoted = g_shell_quote(argument);
		g_string_append_printf(flags, "%s ", quoted);
		offset += arg_len + 1;
	}
	return g_string_free(flags, FALSE);
}

/* --- public API --- */

LfConfigCompiler *
lf_config_compiler_new(GError **error)
{
	g_autoptr(LfConfigCompiler) self = NULL;
	g_autofree gchar *cache_dir = NULL;

	self = (LfConfigCompiler *)g_object_new(LF_TYPE_CONFIG_COMPILER, NULL);

	self->compiler = crispy_gcc_compiler_new(error);
	if (self->compiler == NULL)
		return NULL;

	cache_dir = g_build_filename(g_get_user_cache_dir(), "librefall", "config", NULL);
	self->cache = crispy_file_cache_new_with_dir(cache_dir);

	return (LfConfigCompiler *)g_steal_pointer(&self);
}

gchar *
lf_config_compiler_find_source(const gchar *explicit_path)
{
	gchar *path;

	if (explicit_path != NULL) {
		g_autofree gchar *expanded = NULL;

		/* a leading ~/ is the home directory; --c-config does not save it */
		expanded = lf_fs_expand_user_path(explicit_path);
		if (g_file_test(expanded, G_FILE_TEST_IS_REGULAR))
			return (gchar *)g_steal_pointer(&expanded);
		return NULL;
	}

	/* the active profile's, then the default profile's (U8.6) */
	path = lf_profile_build_config_path(lf_profile_get_active(), "config.c");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);
	if (!lf_profile_is_default(lf_profile_get_active())) {
		path = g_build_filename(g_get_user_config_dir(), "librefall", "config.c", NULL);
		if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
			return path;
		g_free(path);
	}

	path = g_build_filename(LF_SYSCONFDIR, "librefall", "config.c", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	path = g_build_filename(lf_fs_get_install_data_dir(), "librefall", "config.c", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

#ifdef LF_DEV_PROJECT_DIR
	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "config.c", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);
#endif

	return NULL;
}

gchar *
lf_config_compiler_compile(
	LfConfigCompiler  *self,
	const gchar       *source_path,
	gboolean           force,
	GError           **error
){
	g_autofree gchar *source = NULL;
	g_autofree gchar *raw_params = NULL;
	g_autofree gchar *expanded = NULL;
	g_autofree gchar *lf_flags = NULL;
	g_autofree gchar *extra_flags = NULL;
	g_autofree gchar *hash = NULL;
	g_autofree gchar *so_path = NULL;
	g_autoptr(GError) local = NULL;
	CrispyCacheProvider *cache;

	g_return_val_if_fail(LF_IS_CONFIG_COMPILER(self), NULL);
	g_return_val_if_fail(source_path != NULL, NULL);

	if (!g_file_get_contents(source_path, &source, NULL, error))
		return NULL;

	raw_params = extract_crispy_params(source);
	expanded = shell_expand(raw_params, error);
	if (expanded == NULL)
		return NULL;

	lf_flags = lf_config_compiler_get_include_flags();
	extra_flags = g_strdup_printf("%s %s", lf_flags, expanded);

	/* the hash covers source, flags and compiler version, so editing
	 * any of them invalidates the cached object */
	cache = CRISPY_CACHE_PROVIDER(self->cache);
	hash = crispy_cache_provider_compute_hash(cache, source, -1, extra_flags,
		crispy_compiler_get_version(CRISPY_COMPILER(self->compiler)));
	so_path = crispy_cache_provider_get_path(cache, hash);

	if (!force && crispy_cache_provider_has_valid(cache, hash, source_path)) {
		g_debug("C config cache hit: %s", so_path);
		return g_steal_pointer(&so_path);
	}

	g_debug("C config compile: %s -> %s", source_path, so_path);
	if (!crispy_compiler_compile_shared(CRISPY_COMPILER(self->compiler),
	                                    source_path, so_path, extra_flags, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_COMPILE,
		            "compiling %s failed: %s", source_path, local->message);
		return NULL;
	}

	return g_steal_pointer(&so_path);
}

gboolean
lf_config_compiler_load(
	LfConfigCompiler  *self,
	const gchar       *so_path,
	LfConfig          *config,
	LfHookBus         *hooks,
	GError           **error
){
	GModule *module;
	gpointer symbol;
	LfConfigInitFunc init_func;
	g_autoptr(LfConfig) backup = NULL;
	gboolean ok;

	g_return_val_if_fail(LF_IS_CONFIG_COMPILER(self), FALSE);
	g_return_val_if_fail(so_path != NULL, FALSE);
	g_return_val_if_fail(LF_IS_CONFIG(config), FALSE);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), FALSE);

	module = g_module_open(so_path, G_MODULE_BIND_LAZY | G_MODULE_BIND_LOCAL);
	if (module == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_COMPILE,
		            "cannot open %s: %s", so_path, g_module_error());
		return FALSE;
	}

	if (!g_module_symbol(module, LF_CONFIG_INIT_SYMBOL, &symbol) || symbol == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "%s does not export %s()", so_path, LF_CONFIG_INIT_SYMBOL);
		/* nothing ran yet, so unloading is safe */
		g_module_close(module);
		return FALSE;
	}

	/* the config may register GTypes, idle sources or hook callbacks
	 * that point into its code; it must never be unloaded */
	g_module_make_resident(module);

	backup = lf_config_copy(config);
	lf_hook_bus_set_default_owner(hooks, LF_CONFIG_OWNER);

	init_func = (LfConfigInitFunc)symbol;
	ok = init_func(config, hooks);

	lf_hook_bus_set_default_owner(hooks, NULL);

	if (!ok) {
		/* roll back: restore options, drop the config's handlers */
		lf_config_assign(config, backup);
		lf_hook_bus_disconnect_owner(hooks, LF_CONFIG_OWNER);
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "%s() in %s returned FALSE; C configuration not applied",
		            LF_CONFIG_INIT_SYMBOL, so_path);
		return FALSE;
	}

	return TRUE;
}
