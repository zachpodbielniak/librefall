/*
 * lf-mod-host.c - discovers, loads and unloads librefall mods
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thin layer over libregnum's LrgModManager.  The manager parses
 * manifests, orders mods and runs entry points through LrgScripting; the
 * host walks the load order itself (one lrg_mod_manager_reload_mod() per
 * mod) so it can scope the hook bus owner, mount the mod's overlay and
 * report each failure separately.
 *
 * Single script files (`librefall --script FILE`, M2 U2.8) bypass the
 * manager: lf_mod_host_load_script_file() creates a context of the
 * backend the extension names, installs the lf.* API with owner tag
 * "script:<basename>" and runs the file.  The host keeps the context
 * until lf_mod_host_unload_mod() with that tag or its own disposal.
 */

#include "librefall.h"
#include "config/lf-config-compiler-private.h"
#include "scripting/lf-script-api-private.h"

#include <libregnum.h>

struct _LfModHost {
	GObject         parent_instance;

	LfConfig       *config;        /* owned */
	LfHookBus      *hooks;         /* owned */
	LfVfs          *vfs;           /* owned, nullable */
	LrgModManager  *manager;       /* owned */
	GPtrArray      *extra_paths;   /* gchar*, from add_search_path() */
	GPtrArray      *failures;      /* GError*, from the last load_all() */
	GHashTable     *api_errors;    /* mod id -> message, script API setup */
	GHashTable     *scripts;       /* owner tag -> LrgScripting (owned), --script files */
	GPtrArray      *script_owners; /* owner tags in load order */
	LfSession      *session;       /* weak pointer, from set_session() */
	LfGame         *game;          /* weak pointer, from set_game() */
};

G_DEFINE_FINAL_TYPE(LfModHost, lf_mod_host, G_TYPE_OBJECT)

/* --- per-mod bookkeeping --- */

/* removes everything the host or the mod registered under its id */
static void
release_mod(
	LfModHost   *self,
	const gchar *mod_id
){
	guint handlers;
	guint overlays;

	handlers = lf_hook_bus_disconnect_owner(self->hooks, mod_id);
	overlays = self->vfs != NULL ? lf_vfs_remove_overlays(self->vfs, mod_id) : 0;
	/* M8 (U8.3): the mod's slash commands, script tasks and key actions */
	if (self->session != NULL) {
		if (lf_macro_runner_get_for_session(self->session) != NULL)
			lf_macro_runner_unregister_owner(lf_macro_runner_get_for_session(self->session), mod_id);
		if (lf_key_bindings_get_for_session(self->session) != NULL)
			lf_key_bindings_remove_owner(lf_key_bindings_get_for_session(self->session), mod_id);
		/* M8 (U8.5): its achievements (their progress waits for it) */
		if (lf_achievements_get_for_session(self->session) != NULL)
			lf_achievements_remove_owner(lf_achievements_get_for_session(self->session), mod_id);
	}
	g_debug("mod %s released: %u hook handler(s), %u overlay(s)", mod_id, handlers, overlays);
}

/*
 * LrgModManager::mod-unloaded is a safety net for unloads the host did not
 * start (lrg_mod_manager_* calls made elsewhere).  The host's own unload
 * paths release a mod *before* libregnum unloads it, because unloading a
 * crispy or native mod closes its module: handlers (and their destroy
 * notifies) must be gone before their code is unmapped.  Releasing twice
 * is harmless.
 */
static void
on_mod_unloaded(
	LrgModManager *manager,
	LrgMod        *mod,
	gpointer       user_data
){
	(void)manager;
	release_mod(LF_MOD_HOST(user_data), lrg_mod_get_id(mod));
}

/*
 * prepare_crispy:
 * crispy contexts learn where librefall's headers are and cache their
 * builds under $XDG_CACHE_HOME/librefall/@cache_name.  Other backends
 * need nothing.
 */
static void
prepare_crispy(
	LrgScripting *scripting,
	const gchar  *cache_name
){
#ifdef LRG_HAS_CRISPY
	if (LRG_IS_SCRIPTING_CRISPY(scripting)) {
		g_autofree gchar *flags = NULL;
		g_autofree gchar *cache_dir = NULL;

		flags = lf_config_compiler_get_include_flags();
		if (flags[0] != '\0')
			lrg_scripting_crispy_add_cflags(LRG_SCRIPTING_CRISPY(scripting), flags);
		cache_dir = g_build_filename(g_get_user_cache_dir(), "librefall", cache_name, NULL);
		lrg_scripting_crispy_set_cache_dir(LRG_SCRIPTING_CRISPY(scripting), cache_dir);
	}
#else
	(void)scripting;
	(void)cache_name;
#endif
}

/*
 * unload_script:
 * Handlers go first (a crispy script's module closes with its context,
 * and its handlers' code with it), then the context.
 */
static gboolean
unload_script(
	LfModHost   *self,
	const gchar *owner
){
	g_autofree gchar *tag = NULL;
	gpointer key;

	if (!g_hash_table_lookup_extended(self->scripts, owner, &key, NULL))
		return FALSE;

	/* @owner may be the table's own key: work on a copy */
	tag = g_strdup(owner);
	release_mod(self, tag);
	g_ptr_array_remove(self->script_owners, key);
	g_hash_table_remove(self->scripts, tag);
	return TRUE;
}

/*
 * on_prepare_scripting:
 * Runs after a script mod's context exists and before its entry point:
 * crispy contexts are prepared (prepare_crispy()), then the lf.* API is
 * installed, knowing the session when the host was given one.  A
 * failure here cannot fail the load from inside the signal, so it is
 * recorded and acted on once the load returns.
 */
static void
on_prepare_scripting(
	LrgModManager *manager,
	LrgMod        *mod,
	LrgScripting  *scripting,
	gpointer       user_data
){
	LfModHost *self;
	g_autoptr(LfScriptApi) api = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *mod_id;

	(void)manager;
	self = LF_MOD_HOST(user_data);
	mod_id = lrg_mod_get_id(mod);

	prepare_crispy(scripting, "mods");
	api = lf_script_api_new(self->hooks, self->config, mod_id);
	if (self->session != NULL)
		lf_script_api_set_session(api, self->session);
	if (self->game != NULL)
		lf_script_api_set_game(api, self->game);
	if (!lf_script_api_install(api, scripting, &error))
		g_hash_table_replace(self->api_errors, g_strdup(mod_id), g_strdup(error->message));
}

/* records one failure and tells the user */
static void
record_failure(
	LfModHost   *self,
	const gchar *mod_id,
	const gchar *message
){
	g_message("mod %s failed: %s", mod_id, message);
	g_ptr_array_add(self->failures,
		g_error_new(LF_ERROR, LF_ERROR_FAILED, "%s: %s", mod_id, message));
}

/* the directory mounted for @mod: data_path from the manifest, or data/ */
static gchar *
mod_data_dir(LrgMod *mod)
{
	if (lrg_mod_get_data_path(mod) != NULL)
		return g_strdup(lrg_mod_get_data_path(mod));
	return g_build_filename(lrg_mod_get_base_path(mod), "data", NULL);
}

/*
 * load_one:
 * Mounts the mod's overlay, runs its entry point with the hook bus owner
 * set to its id and checks the script API setup.  Every failure path
 * removes whatever the mod managed to register.
 */
static gboolean
load_one(
	LfModHost *self,
	LrgMod    *mod
){
	g_autofree gchar *data_dir = NULL;
	g_autofree gchar *previous_owner = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *mod_id;
	const gchar *api_error;
	gboolean ok;

	mod_id = lrg_mod_get_id(mod);

	/* overlay first, so the entry point already sees its own files */
	data_dir = mod_data_dir(mod);
	if (self->vfs != NULL && g_file_test(data_dir, G_FILE_TEST_IS_DIR))
		lf_vfs_add_overlay(self->vfs, data_dir, mod_id);

	previous_owner = g_strdup(lf_hook_bus_get_default_owner(self->hooks));
	lf_hook_bus_set_default_owner(self->hooks, mod_id);
	ok = lrg_mod_manager_reload_mod(self->manager, mod_id, &error);
	lf_hook_bus_set_default_owner(self->hooks, previous_owner);

	if (!ok) {
		release_mod(self, mod_id);
		record_failure(self, mod_id, error != NULL ? error->message : "load failed");
		return FALSE;
	}

	/* the entry point ran without lf.*: unload and fail it */
	api_error = (const gchar *)g_hash_table_lookup(self->api_errors, mod_id);
	if (api_error != NULL) {
		g_autofree gchar *message = NULL;

		message = g_strdup_printf("script API setup failed: %s", api_error);
		release_mod(self, mod_id);
		lrg_mod_manager_unload_mod(self->manager, mod_id);
		lrg_mod_mark_failed(mod, message);
		record_failure(self, mod_id, message);
		return FALSE;
	}

	g_debug("mod %s loaded", mod_id);
	return TRUE;
}

/* --- GObject --- */

static void
lf_mod_host_dispose(GObject *object)
{
	LfModHost *self;

	self = LF_MOD_HOST(object);

	/* --script files first: they were loaded last */
	if (self->scripts != NULL) {
		while (self->script_owners->len > 0) {
			g_autofree gchar *owner = NULL;

			owner = g_strdup((const gchar *)g_ptr_array_index(self->script_owners,
			                                                  self->script_owners->len - 1));
			unload_script(self, owner);
		}
	}
	lf_mod_host_set_session(self, NULL);
	lf_mod_host_set_game(self, NULL);

	/* unload while hooks, VFS and the manager are all still here */
	if (self->manager != NULL) {
		lf_mod_host_unload_all(self);
		g_signal_handlers_disconnect_by_data(self->manager, self);
		g_clear_object(&self->manager);
	}
	g_clear_object(&self->vfs);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);

	G_OBJECT_CLASS(lf_mod_host_parent_class)->dispose(object);
}

static void
lf_mod_host_finalize(GObject *object)
{
	LfModHost *self;

	self = LF_MOD_HOST(object);
	g_ptr_array_unref(self->extra_paths);
	g_ptr_array_unref(self->failures);
	g_hash_table_unref(self->api_errors);
	g_hash_table_unref(self->scripts);
	g_ptr_array_unref(self->script_owners);

	G_OBJECT_CLASS(lf_mod_host_parent_class)->finalize(object);
}

static void
lf_mod_host_class_init(LfModHostClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_mod_host_dispose;
	object_class->finalize = lf_mod_host_finalize;
}

static void
lf_mod_host_init(LfModHost *self)
{
	self->extra_paths = g_ptr_array_new_with_free_func(g_free);
	self->failures = g_ptr_array_new_with_free_func((GDestroyNotify)g_error_free);
	self->api_errors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	/* the owner tag string is shared by the table key and script_owners */
	self->scripts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
	self->script_owners = g_ptr_array_new();
}

/* --- public API --- */

LfModHost *
lf_mod_host_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
){
	LfModHost *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);
	g_return_val_if_fail(vfs == NULL || LF_IS_VFS(vfs), NULL);

	self = (LfModHost *)g_object_new(LF_TYPE_MOD_HOST, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	self->vfs = vfs != NULL ? (LfVfs *)g_object_ref(vfs) : NULL;

	/* a private manager: the libregnum singleton is not ours to configure */
	self->manager = lrg_mod_manager_new();
	g_signal_connect(self->manager, "mod-unloaded", G_CALLBACK(on_mod_unloaded), self);
	g_signal_connect(self->manager, "mod-prepare-scripting",
	                 G_CALLBACK(on_prepare_scripting), self);
	return self;
}

void
lf_mod_host_add_search_path(
	LfModHost   *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_MOD_HOST(self));
	g_return_if_fail(path != NULL);

	g_ptr_array_add(self->extra_paths, g_strdup(path));
}

gchar **
lf_mod_host_get_search_paths(LfModHost *self)
{
	g_auto(GStrv) configured = NULL;
	GPtrArray *paths;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), NULL);

	/* user mods first: on duplicate ids the first discovered mod wins */
	paths = g_ptr_array_new();
	g_ptr_array_add(paths, g_build_filename(g_get_user_data_dir(), "librefall", "mods", NULL));

	g_object_get(self->config, "mods-search-paths", &configured, NULL);
	for (i = 0; configured != NULL && configured[i] != NULL; i++) {
		if (configured[i][0] != '\0')
			g_ptr_array_add(paths, lf_fs_expand_home(configured[i], g_get_home_dir()));
	}
	for (i = 0; i < self->extra_paths->len; i++)
		g_ptr_array_add(paths, g_strdup((const gchar *)g_ptr_array_index(self->extra_paths, i)));

	g_ptr_array_add(paths, NULL);
	return (gchar **)g_ptr_array_free(paths, FALSE);
}

guint
lf_mod_host_discover(
	LfModHost  *self,
	GError    **error
){
	LrgModLoader *loader;
	g_auto(GStrv) paths = NULL;
	g_auto(GStrv) disabled = NULL;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), 0);

	loader = lrg_mod_manager_get_loader(self->manager);
	lrg_mod_loader_clear_search_paths(loader);
	paths = lf_mod_host_get_search_paths(self);
	for (i = 0; paths[i] != NULL; i++)
		lrg_mod_loader_add_search_path(loader, paths[i]);

	/* discovery drops every mod; unload them the safe way first */
	lf_mod_host_unload_all(self);
	g_hash_table_remove_all(self->api_errors);
	count = lrg_mod_manager_discover(self->manager, error);

	/* mods.disabled is applied by id; unknown ids are harmless */
	g_object_get(self->config, "mods-disabled", &disabled, NULL);
	for (i = 0; disabled != NULL && disabled[i] != NULL; i++)
		lrg_mod_manager_disable_mod(self->manager, disabled[i]);

	return count;
}

gboolean
lf_mod_host_load_all(
	LfModHost  *self,
	GError    **error
){
	g_autoptr(GPtrArray) order = NULL;
	g_autoptr(LfHookEvent) loaded = NULL;
	gboolean enabled;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), FALSE);

	g_ptr_array_set_size(self->failures, 0);
	g_object_get(self->config, "mods-enabled", &enabled, NULL);

	/* --- each mod in dependency order; failures never stop the walk --- */
	order = enabled ? lrg_mod_manager_get_load_order(self->manager)
	                : g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < order->len; i++) {
		const gchar *mod_id;
		LrgMod *mod;

		mod_id = (const gchar *)g_ptr_array_index(order, i);
		mod = lrg_mod_manager_get_mod(self->manager, mod_id);
		if (mod == NULL || !lrg_mod_is_enabled(mod) || lrg_mod_is_loaded(mod))
			continue;

		/* invalid manifests are discovered already failed */
		if (lrg_mod_get_state(mod) == LRG_MOD_STATE_FAILED) {
			record_failure(self, mod_id, lrg_mod_get_error(mod) != NULL
			               ? lrg_mod_get_error(mod) : "invalid mod");
			continue;
		}
		load_one(self, mod);
	}

	/* --- everyone may react once all mods are in --- */
	loaded = lf_hook_event_new(LF_HOOK_MODS_LOADED);
	lf_hook_event_set_int(loaded, "count", (gint64)lf_mod_host_get_loaded_count(self));
	lf_hook_bus_emit(self->hooks, loaded);

	if (self->failures->len > 0) {
		g_autoptr(GString) summary = NULL;

		summary = g_string_new(NULL);
		g_string_printf(summary, "%u mod(s) failed:", self->failures->len);
		for (i = 0; i < self->failures->len; i++)
			g_string_append_printf(summary, "%s %s", i > 0 ? ";" : "",
			                       ((GError *)g_ptr_array_index(self->failures, i))->message);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_FAILED, summary->str);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_mod_host_unload_mod(
	LfModHost   *self,
	const gchar *mod_id
){
	g_return_val_if_fail(LF_IS_MOD_HOST(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);

	if (unload_script(self, mod_id))
		return TRUE;
	if (!lrg_mod_manager_is_mod_loaded(self->manager, mod_id))
		return FALSE;

	/* hooks first: the unload may close the mod's module */
	release_mod(self, mod_id);
	lrg_mod_manager_unload_mod(self->manager, mod_id);
	return TRUE;
}

void
lf_mod_host_unload_all(LfModHost *self)
{
	g_autoptr(GPtrArray) ids = NULL;
	GPtrArray *loaded;
	guint i;

	g_return_if_fail(LF_IS_MOD_HOST(self));

	/* copy the ids: unloading edits the manager's list */
	loaded = lrg_mod_manager_get_loaded_mods(self->manager);
	ids = g_ptr_array_new_with_free_func(g_free);
	for (i = 0; i < loaded->len; i++)
		g_ptr_array_add(ids, g_strdup(lrg_mod_get_id((LrgMod *)g_ptr_array_index(loaded, i))));

	/* reverse load order: dependents go before their dependencies */
	for (i = ids->len; i > 0; i--)
		lf_mod_host_unload_mod(self, (const gchar *)g_ptr_array_index(ids, i - 1));
}

gchar **
lf_mod_host_list_mods(LfModHost *self)
{
	g_autoptr(GPtrArray) order = NULL;
	GPtrArray *ids;
	guint i;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), NULL);

	order = lrg_mod_manager_get_load_order(self->manager);
	ids = g_ptr_array_new();
	for (i = 0; i < order->len; i++)
		g_ptr_array_add(ids, g_strdup((const gchar *)g_ptr_array_index(order, i)));
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

guint
lf_mod_host_get_loaded_count(LfModHost *self)
{
	g_return_val_if_fail(LF_IS_MOD_HOST(self), 0);

	return lrg_mod_manager_get_loaded_mods(self->manager)->len;
}

gboolean
lf_mod_host_is_loaded(
	LfModHost   *self,
	const gchar *mod_id
){
	g_return_val_if_fail(LF_IS_MOD_HOST(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);

	return lrg_mod_manager_is_mod_loaded(self->manager, mod_id);
}

gboolean
lf_mod_host_get_mod_info(
	LfModHost    *self,
	const gchar  *mod_id,
	const gchar **out_version,
	const gchar **out_type,
	const gchar **out_state,
	const gchar **out_error
){
	LrgMod *mod;
	LrgModManifest *manifest;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);

	mod = lrg_mod_manager_get_mod(self->manager, mod_id);
	if (mod == NULL)
		return FALSE;
	manifest = lrg_mod_get_manifest(mod);

	if (out_version != NULL)
		*out_version = lrg_mod_manifest_get_version(manifest);
	if (out_type != NULL)
		*out_type = lf_enum_to_nick(LRG_TYPE_MOD_TYPE,
		                            (gint)lrg_mod_manifest_get_mod_type(manifest));
	if (out_state != NULL) {
		/* a disabled mod that never loaded still reads "discovered" */
		*out_state = !lrg_mod_is_enabled(mod) && !lrg_mod_is_loaded(mod)
		             ? "disabled"
		             : lf_enum_to_nick(LRG_TYPE_MOD_STATE, (gint)lrg_mod_get_state(mod));
	}
	if (out_error != NULL)
		*out_error = lrg_mod_get_error(mod);
	return TRUE;
}

gpointer
lf_mod_host_get_scripting(
	LfModHost   *self,
	const gchar *mod_id
){
	LrgMod *mod;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), NULL);
	g_return_val_if_fail(mod_id != NULL, NULL);

	if (g_hash_table_contains(self->scripts, mod_id))
		return g_hash_table_lookup(self->scripts, mod_id);
	mod = lrg_mod_manager_get_mod(self->manager, mod_id);
	return mod != NULL ? lrg_mod_get_scripting(mod) : NULL;
}

GPtrArray *
lf_mod_host_get_failures(LfModHost *self)
{
	g_return_val_if_fail(LF_IS_MOD_HOST(self), NULL);

	return self->failures;
}

/* --- single script files (M2, U2.8) --- */

void
lf_mod_host_set_session(
	LfModHost *self,
	LfSession *session
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_MOD_HOST(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (self->session != session) {
		if (self->session != NULL)
			g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = session;
		if (session != NULL)
			g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	}

	/* scripts already loaded follow the new session */
	if (session == NULL || self->scripts == NULL)
		return;
	g_hash_table_iter_init(&iter, self->scripts);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfScriptApi *api;

		api = (LfScriptApi *)g_object_get_data(G_OBJECT(value), "lf-script-api");
		if (api != NULL)
			lf_script_api_set_session(api, session);
	}
}

/*
 * lf_mod_host_set_game:
 * The game counterpart of lf_mod_host_set_session(): remembered (weak)
 * for scripts loaded later and handed to the ones already loaded.
 */
void
lf_mod_host_set_game(
	LfModHost *self,
	LfGame    *game
){
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_MOD_HOST(self));
	g_return_if_fail(game == NULL || LF_IS_GAME(game));

	if (self->game != game) {
		if (self->game != NULL)
			g_object_remove_weak_pointer(G_OBJECT(self->game), (gpointer *)&self->game);
		self->game = game;
		if (game != NULL)
			g_object_add_weak_pointer(G_OBJECT(game), (gpointer *)&self->game);
	}

	/* scripts already loaded follow the new game */
	if (game == NULL || self->scripts == NULL)
		return;
	g_hash_table_iter_init(&iter, self->scripts);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		LfScriptApi *api;

		api = (LfScriptApi *)g_object_get_data(G_OBJECT(value), "lf-script-api");
		if (api != NULL)
			lf_script_api_set_game(api, game);
	}
}

/*
 * lf_mod_host_load_script_file:
 * The --script path: pick the backend from the extension, prepare the
 * context as a script mod's (crispy flags, search path = the file's
 * directory), install lf.* with owner "script:<basename>", then run the
 * file's top level (and lrg_mod_init() when it defines one, which is how
 * crispy C files run code at load).  Every failure removes what the file
 * managed to register.
 */
gchar *
lf_mod_host_load_script_file(
	LfModHost    *self,
	const gchar  *path,
	GError      **error
){
	LrgScriptingManager *manager;
	LrgScriptLanguage language;
	g_autoptr(LrgScripting) scripting = NULL;
	g_autoptr(LfScriptApi) api = NULL;
	g_autoptr(GError) local_error = NULL;
	g_autofree gchar *basename = NULL;
	g_autofree gchar *dirname = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *previous_owner = NULL;
	gboolean ok;

	g_return_val_if_fail(LF_IS_MOD_HOST(self), NULL);
	g_return_val_if_fail(path != NULL, NULL);

	/* --- the file and its backend --- */
	if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "script %s not found", path);
		return NULL;
	}
	manager = lrg_scripting_manager_get_default();
	language = lrg_scripting_manager_language_for_path(manager, path);
	if (language != LRG_SCRIPT_LANGUAGE_LUA && language != LRG_SCRIPT_LANGUAGE_PYTHON &&
	    language != LRG_SCRIPT_LANGUAGE_GJS && language != LRG_SCRIPT_LANGUAGE_CRISPY) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: unknown script type (.lua, .py, .js or .c)", path);
		return NULL;
	}
	if (!lrg_scripting_manager_is_available(manager, language)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: %s scripting is not available in this build", path,
		            lrg_scripting_manager_get_display_name(manager, language));
		return NULL;
	}

	basename = g_path_get_basename(path);
	owner = g_strdup_printf("script:%s", basename);
	if (g_hash_table_contains(self->scripts, owner)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "%s is already loaded (unload it first)", owner);
		return NULL;
	}

	/* --- the context and the lf.* API --- */
	scripting = lrg_scripting_manager_create_context(manager, language);
	if (scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "%s: could not create a %s context",
		            path, lrg_scripting_manager_get_display_name(manager, language));
		return NULL;
	}
	dirname = g_path_get_dirname(path);
	lrg_scripting_add_search_path(scripting, dirname);
	prepare_crispy(scripting, "scripts");

	api = lf_script_api_new(self->hooks, self->config, owner);
	if (self->session != NULL)
		lf_script_api_set_session(api, self->session);
	if (self->game != NULL)
		lf_script_api_set_game(api, self->game);
	if (!lf_script_api_install(api, scripting, error)) {
		release_mod(self, owner);
		return NULL;
	}

	/* --- the file's top level, with the bus owner scoped to the script --- */
	previous_owner = g_strdup(lf_hook_bus_get_default_owner(self->hooks));
	lf_hook_bus_set_default_owner(self->hooks, owner);
	ok = lrg_scripting_load_file(scripting, path, &local_error) &&
	     (!lrg_scripting_has_function(scripting, LRG_MOD_HOOK_INIT) ||
	      lrg_scripting_call_function(scripting, LRG_MOD_HOOK_INIT, NULL, 0, NULL, &local_error));
	lf_hook_bus_set_default_owner(self->hooks, previous_owner);
	if (!ok) {
		release_mod(self, owner);
		lrg_scripting_reset(scripting);
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s: %s", path,
		            local_error != NULL ? local_error->message : "script failed");
		return NULL;
	}

	/* --- kept until unloaded; the tag string is shared with the list --- */
	{
		gchar *key;

		key = g_strdup(owner);
		g_hash_table_insert(self->scripts, key, g_steal_pointer(&scripting));
		g_ptr_array_add(self->script_owners, key);
	}
	g_debug("script %s loaded as %s", path, owner);
	return g_steal_pointer(&owner);
}
