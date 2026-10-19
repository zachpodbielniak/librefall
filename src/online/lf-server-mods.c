/*
 * lf-server-mods.c - server-side mods: the mod host inside the realm
 * server
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M16 unit U16.5.  The pieces:
 *
 *   host      an LfModHost on the server side over a private LfConfig
 *             (mods.search-paths = [mods-dir]) and the server's own
 *             LfHookBus; lf_mod_host_set_server_side() keeps the
 *             account's player mods out and loads only mods-allow
 *   commands  two tables (player slash commands, console commands) of
 *             C callbacks; the script API (lf-script-api-server.c)
 *             registers script functions through them
 *   ticks     one LrgScriptScheduler per mod with a tick function, its
 *             frame budget mod-tick-budget: a tick task that is still
 *             running after its update ran over (a strike), a failed
 *             one suspends the mod
 *   state     per mod: a declared version, conversion steps, the text;
 *             read and converted with LrgSaveMigrator on first use,
 *             written at save
 *
 * Suspensions requested while a mod's code runs (busy > 0) wait until
 * that code returned, because unloading closes the mod's context (and,
 * for crispy C or native mods, its module).
 */

#include "librefall.h"

#include <math.h>
#include <string.h>
#include <libregnum.h>

G_DEFINE_ENUM_TYPE(LfServerModState, lf_server_mod_state,
	G_DEFINE_ENUM_VALUE(LF_SERVER_MOD_STATE_LOADED, "loaded"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_MOD_STATE_SUSPENDED, "suspended"),
	G_DEFINE_ENUM_VALUE(LF_SERVER_MOD_STATE_FAILED, "failed"))

/* the key on the server's bus under which the script API finds us */
#define LF_SERVER_MODS_BUS_KEY "lf-server-mods"

/* the record's sections */
#define STATE_SECTION "state"
#define META_SECTION  "meta"
#define META_VERSION  (1)

typedef struct {
	LfServerStateStepFunc func;
	gpointer              user_data;
	GDestroyNotify        destroy;
} Step;

typedef struct {
	gchar              *id;
	LfServerModState    state;
	gchar              *reason;

	/* the tick */
	gchar              *tick_function;
	LrgScriptScheduler *scheduler;     /* owned, NULL without a tick */
	LrgScriptTask      *task;          /* owned: the tick running now */
	guint               strikes;
	guint               command_failures;
	guint               hook_strikes;  /* the gaps unit: hook handlers over budget in a row */

	/* the state */
	guint               state_version;
	GHashTable         *steps;         /* from -> Step* */
	gboolean            state_read;
	gboolean            state_blocked; /* stored newer or unconvertible */
	gchar              *state_error;
	gchar              *state_text;
	gboolean            state_dirty;
} ModEntry;

typedef struct {
	gchar               *owner;
	gchar               *name;
	gchar               *help;
	LfServerCommandFunc  func;
	gpointer             user_data;
	GDestroyNotify       destroy;
} Command;

struct _LfServerMods {
	GObject       parent_instance;
	LfServer     *server;      /* weak pointer: the server owns us */
	LfConfig     *config;      /* owned, the host's private configuration */
	LfHookBus    *hooks;       /* owned, the server's bus */
	LfModHost    *host;        /* owned */
	LfVfs        *vfs;         /* owned: the mods' data overlays (M19 integration), no ARENA2 */
	GHashTable   *mods;        /* id -> ModEntry* */
	GPtrArray    *order;       /* ids in load order */
	GHashTable   *commands;    /* name -> Command*: player slash commands */
	GHashTable   *console;     /* name -> Command*: console commands */
	guint         busy;        /* depth of mod code running now */
	GPtrArray    *pending;     /* "id\nreason" suspensions waiting for busy == 0 */
	guint64       tick_number;
	guint64       hook_overruns; /* the gaps unit: hook handlers over the budget */
};

G_DEFINE_FINAL_TYPE(LfServerMods, lf_server_mods, G_TYPE_OBJECT)

enum {
	SIGNAL_MOD_SUSPENDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void flush_pending(LfServerMods *self);

/* ------------------------------------------------------------------ */
/* Book-keeping                                                       */

static void
step_free(gpointer data)
{
	Step *step;

	step = (Step *)data;
	if (step->destroy != NULL)
		step->destroy(step->user_data);
	g_free(step);
}

static void
command_free(gpointer data)
{
	Command *command;

	command = (Command *)data;
	if (command->destroy != NULL)
		command->destroy(command->user_data);
	g_free(command->owner);
	g_free(command->name);
	g_free(command->help);
	g_free(command);
}

static void
mod_entry_free(gpointer data)
{
	ModEntry *entry;

	entry = (ModEntry *)data;
	if (entry->scheduler != NULL)
		lrg_script_scheduler_drop_all(entry->scheduler);
	g_clear_object(&entry->task);
	g_clear_object(&entry->scheduler);
	g_hash_table_unref(entry->steps);
	g_free(entry->id);
	g_free(entry->reason);
	g_free(entry->tick_function);
	g_free(entry->state_error);
	g_free(entry->state_text);
	g_free(entry);
}

static ModEntry *
mod_entry_new(const gchar *id)
{
	ModEntry *entry;

	entry = g_new0(ModEntry, 1);
	entry->id = g_strdup(id);
	entry->state = LF_SERVER_MOD_STATE_LOADED;
	entry->state_version = 1;
	entry->steps = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, step_free);
	return entry;
}

/* a loaded mod's entry, or NULL with an error */
static ModEntry *
require_loaded(
	LfServerMods  *self,
	const gchar   *owner,
	GError       **error
){
	ModEntry *entry;

	entry = owner != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, owner) : NULL;
	if (entry == NULL || entry->state != LF_SERVER_MOD_STATE_LOADED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s is not a loaded server mod",
		            owner != NULL ? owner : "(none)");
		return NULL;
	}
	return entry;
}

/* removes every command @owner registered from @table */
static void
remove_owner_commands(
	GHashTable  *table,
	const gchar *owner
){
	GHashTableIter iter;
	gpointer value;

	g_hash_table_iter_init(&iter, table);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (g_strcmp0(((Command *)value)->owner, owner) == 0)
			g_hash_table_iter_remove(&iter);
	}
}

/* ------------------------------------------------------------------ */
/* State                                                              */

typedef struct {
	Step  *step;   /* borrowed from the entry while the migrator runs */
	guint  from;
} StepCall;

/* LrgSaveSectionStepFunc: the mod's step on the section's text */
static GVariant *
section_step(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	StepCall *call;
	const gchar *text;
	g_autofree gchar *converted = NULL;
	GVariantDict dict;

	call = (StepCall *)user_data;
	if (!g_variant_lookup(state, "text", "&s", &text)) {
		g_set_error(error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_STEP_FAILED,
		            "mod state v%u has no text", call->from);
		return NULL;
	}
	converted = call->step->func(text, call->from, call->step->user_data, error);
	if (converted == NULL) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_STEP_FAILED,
			            "mod state step %u -> %u returned nothing", call->from, call->from + 1);
		return NULL;
	}
	if (!g_utf8_validate(converted, -1, NULL)) {
		g_set_error(error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_STEP_FAILED,
		            "mod state step %u -> %u returned invalid UTF-8", call->from, call->from + 1);
		return NULL;
	}
	g_variant_dict_init(&dict, state);
	g_variant_dict_insert(&dict, "text", "s", converted);
	return g_variant_dict_end(&dict);
}

/*
 * mod_document_3_to_4:
 * A mod record of format 3 (U16.5 was written before U16.2 raised the
 * server state to format 4): the record's own sections did not change,
 * so the step only moves the envelope to format 4.  The mod's state
 * section keeps its version; the mod's own steps convert it.
 */
static gboolean
mod_document_3_to_4(
	LrgSaveDocument  *document,
	gpointer          user_data,
	GError          **error
){
	(void)user_data;
	if (!lrg_save_document_has_section(document, STATE_SECTION)) {
		g_set_error(error, LRG_SAVE_ERROR, LRG_SAVE_ERROR_STEP_FAILED,
		            "mod record format 3 without its state section");
		return FALSE;
	}
	return TRUE;
}

/* the mod's migrator: format LF_SERVER_STATE_FORMAT, its steps */
static LrgSaveMigrator *
build_migrator(
	ModEntry  *entry,
	GError   **error
){
	g_autoptr(LrgSaveMigrator) migrator = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;

	migrator = lrg_save_migrator_new();
	lrg_save_migrator_set_current_format(migrator, LF_SERVER_STATE_FORMAT);
	lrg_save_migrator_set_section_version(migrator, STATE_SECTION, entry->state_version);
	lrg_save_migrator_set_section_version(migrator, META_SECTION, META_VERSION);
	/* the record's envelope: format 3 -> 4 (the M16 integration) */
	if (!lrg_save_migrator_add_document_step(migrator, 3, "mod record: format 4 (no change)",
	                                         mod_document_3_to_4, NULL, NULL, error))
		return NULL;
	{
		guint from;

		/* M18: formats 5 .. LF_SERVER_STATE_FORMAT changed other kinds
		 * of record only; the envelope moves on, the sections stay */
		for (from = 4; from < LF_SERVER_STATE_FORMAT; from++) {
			g_autofree gchar *what = NULL;

			what = g_strdup_printf("mod record: format %u (no change)", from + 1);
			if (!lrg_save_migrator_add_document_step(migrator, from, what, mod_document_3_to_4,
			                                         NULL, NULL, error))
				return NULL;
		}
	}
	g_hash_table_iter_init(&iter, entry->steps);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_autofree gchar *description = NULL;
		StepCall *call;

		call = g_new0(StepCall, 1);
		call->step = (Step *)value;
		call->from = GPOINTER_TO_UINT(key);
		description = g_strdup_printf("%s: state %u -> %u", entry->id, call->from, call->from + 1);
		if (!lrg_save_migrator_add_section_step(migrator, STATE_SECTION, call->from, description,
		                                        section_step, call, g_free, error))
			return NULL;
	}
	return g_steal_pointer(&migrator);
}

/*
 * read_state:
 * The first read of a mod's record: converted to the declared version
 * (written back with the old record kept), or marked blocked when it is
 * newer than the mod or cannot be converted, so it is never overwritten.
 */
static gboolean
read_state(
	LfServerMods  *self,
	ModEntry      *entry,
	GError       **error
){
	g_autoptr(GVariant) stored = NULL;
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(LrgSaveMigrator) migrator = NULL;
	g_autoptr(GPtrArray) applied = NULL;
	g_autoptr(GError) local = NULL;
	GVariant *section;
	const gchar *text;
	guint version;
	LfServerStore *store;

	if (entry->state_read)
		return TRUE;
	if (entry->state_blocked) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INCOMPATIBLE, entry->state_error);
		return FALSE;
	}
	store = self->server != NULL ? lf_server_get_store(self->server) : NULL;
	if (store == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "server mod %s: no store", entry->id);
		return FALSE;
	}

	stored = lf_server_store_read_mod(store, entry->id, &local);
	if (stored == NULL) {
		if (g_error_matches(local, LF_ERROR, LF_ERROR_NOT_FOUND)) {
			entry->state_read = TRUE;
			return TRUE;
		}
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	document = lrg_save_document_new_from_variant(stored, &local);
	if (document == NULL || !lrg_save_document_has_section(document, STATE_SECTION))
		goto blocked;
	version = lrg_save_document_get_section_version(document, STATE_SECTION);
	if (version > entry->state_version) {
		g_clear_error(&local);
		g_set_error(&local, LF_ERROR, LF_ERROR_INCOMPATIBLE,
		            "the stored state is version %u, newer than the mod's %u", version,
		            entry->state_version);
		goto blocked;
	}
	migrator = build_migrator(entry, &local);
	if (migrator == NULL || !lrg_save_migrator_migrate_document(migrator, document, &applied, &local))
		goto blocked;
	section = lrg_save_document_get_section(document, STATE_SECTION);
	if (!g_variant_is_of_type(section, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(section, "text", "&s", &text)) {
		g_clear_error(&local);
		g_set_error(&local, LF_ERROR, LF_ERROR_INVALID_DATA, "the state has no text");
		goto blocked;
	}
	entry->state_text = g_strdup(text);

	/* converted: write it back now, the old record beside it */
	if (applied != NULL && applied->len > 0) {
		g_autoptr(GVariant) out = NULL;

		out = lrg_save_document_to_variant(document);
		if (!lf_server_store_write_mod(store, entry->id, out, stored, version, error)) {
			g_clear_pointer(&entry->state_text, g_free);
			return FALSE;
		}
		g_message("server mod %s: state converted from version %u to %u (%u steps)", entry->id,
		          version, entry->state_version, applied->len);
	}
	entry->state_read = TRUE;
	return TRUE;

blocked:
	/* never lose data: the record stays as it is, and is never written */
	entry->state_blocked = TRUE;
	g_free(entry->state_error);
	entry->state_error = g_strdup_printf("server mod %s: %s", entry->id,
	                                     local != NULL ? local->message : "damaged state");
	g_message("%s (the stored state is kept untouched)", entry->state_error);
	g_set_error_literal(error, LF_ERROR, LF_ERROR_INCOMPATIBLE, entry->state_error);
	return FALSE;
}

/* writes one mod's state when it changed */
static gboolean
save_entry(
	LfServerMods  *self,
	ModEntry      *entry,
	GError       **error
){
	g_autoptr(LrgSaveDocument) document = NULL;
	g_autoptr(GVariant) out = NULL;
	GVariantDict state;
	GVariantDict meta;
	const gchar *version;
	LfServerStore *store;

	if (!entry->state_dirty || entry->state_blocked || self->server == NULL)
		return TRUE;
	store = lf_server_get_store(self->server);
	version = NULL;
	lf_mod_host_get_mod_info(self->host, entry->id, &version, NULL, NULL, NULL);

	g_variant_dict_init(&state, NULL);
	g_variant_dict_insert(&state, "text", "s", entry->state_text != NULL ? entry->state_text : "");
	g_variant_dict_init(&meta, NULL);
	g_variant_dict_insert(&meta, "mod-version", "s", version != NULL ? version : "");
	g_variant_dict_insert(&meta, "saved", "x", g_get_real_time() / G_USEC_PER_SEC);
	document = lrg_save_document_new(LF_SERVER_STATE_FORMAT);
	lrg_save_document_set_section(document, STATE_SECTION, g_variant_dict_end(&state),
	                              entry->state_version);
	lrg_save_document_set_section(document, META_SECTION, g_variant_dict_end(&meta), META_VERSION);
	out = lrg_save_document_to_variant(document);
	if (!lf_server_store_write_mod(store, entry->id, out, NULL, 0, error))
		return FALSE;
	entry->state_dirty = FALSE;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Suspension                                                         */

static void
do_suspend(
	LfServerMods *self,
	ModEntry     *entry,
	const gchar  *reason
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;

	if (entry->state != LF_SERVER_MOD_STATE_LOADED)
		return;
	id = g_strdup(entry->id);

	/* its state first: what it had is kept */
	if (!save_entry(self, entry, &error))
		g_warning("server mod %s: %s", id, error->message);

	/* tasks, commands, then the mod (its handlers go with the unload) */
	if (entry->scheduler != NULL)
		lrg_script_scheduler_drop_all(entry->scheduler);
	g_clear_object(&entry->task);
	g_clear_object(&entry->scheduler);
	g_clear_pointer(&entry->tick_function, g_free);
	remove_owner_commands(self->commands, id);
	remove_owner_commands(self->console, id);
	lf_mod_host_unload_mod(self->host, id);

	entry->state = LF_SERVER_MOD_STATE_SUSPENDED;
	g_free(entry->reason);
	entry->reason = g_strdup(reason);
	g_message("server mod %s suspended: %s (the server goes on)", id, reason);
	g_signal_emit(self, signals[SIGNAL_MOD_SUSPENDED], 0, id, reason);
}

static void
flush_pending(LfServerMods *self)
{
	while (self->busy == 0 && self->pending->len > 0) {
		g_autofree gchar *item = NULL;
		gchar *newline;
		ModEntry *entry;

		item = (gchar *)g_ptr_array_steal_index(self->pending, 0);
		newline = strchr(item, '\n');
		if (newline == NULL)
			continue;
		*newline = '\0';
		entry = (ModEntry *)g_hash_table_lookup(self->mods, item);
		if (entry != NULL)
			do_suspend(self, entry, newline + 1);
	}
}

gboolean
lf_server_mods_suspend(
	LfServerMods *self,
	const gchar  *mod_id,
	const gchar  *reason
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(mod_id != NULL, FALSE);

	entry = (ModEntry *)g_hash_table_lookup(self->mods, mod_id);
	if (entry == NULL || entry->state != LF_SERVER_MOD_STATE_LOADED)
		return FALSE;
	g_ptr_array_add(self->pending, g_strdup_printf("%s\n%s", mod_id,
	                                               reason != NULL ? reason : "suspended"));
	flush_pending(self);
	return TRUE;
}

/*
 * on_hook_budget:
 * The gaps unit: every handler a mod connected to the realm's bus (its
 * rules, the chat filter, server-player-joined, ...) is timed by the
 * bus.  One that takes longer than mod-tick-budget is a strike of its
 * mod; mod-budget-strikes in a row suspend the mod, as an overlong tick
 * does (after the emission: lf_server_mods_suspend() waits while the bus
 * runs).  A handler cannot be cut inside its call; the strikes stop a
 * mod that keeps stalling the realm.
 */
static void
on_hook_budget(
	LfHookBus   *bus,
	const gchar *owner,
	LfHookPoint  point,
	gint64       elapsed_us,
	gpointer     user_data
){
	LfServerMods *self;
	ModEntry *entry;
	LfServerConfig *config;
	guint budget;
	guint max_strikes;

	(void)bus;
	self = LF_SERVER_MODS(user_data);
	if (owner == NULL || self->server == NULL)
		return;
	entry = (ModEntry *)g_hash_table_lookup(self->mods, owner);
	if (entry == NULL || entry->state != LF_SERVER_MOD_STATE_LOADED)
		return;
	config = lf_server_get_config(self->server);
	budget = lf_server_config_get_mod_tick_budget(config);
	if (elapsed_us <= (gint64)budget) {
		entry->hook_strikes = 0;
		return;
	}
	entry->hook_strikes++;
	self->hook_overruns++;
	max_strikes = lf_server_config_get_mod_budget_strikes(config);
	g_debug("server mod %s: its %s handler took %" G_GINT64_FORMAT " us (budget %u, strike %u)", owner,
	        lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)point), elapsed_us, budget, entry->hook_strikes);
	if (entry->hook_strikes >= max_strikes) {
		g_autofree gchar *reason = NULL;

		reason = g_strdup_printf("its %s handler ran over the budget (%" G_GINT64_FORMAT " us > %u us) %u "
		                         "times in a row", lf_enum_to_nick(LF_TYPE_HOOK_POINT, (gint)point),
		                         elapsed_us, budget, entry->hook_strikes);
		lf_server_mods_suspend(self, owner, reason);
	}
}

guint64
lf_server_mods_get_hook_overruns(LfServerMods *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MODS(self), 0);
	return self->hook_overruns;
}

/* ------------------------------------------------------------------ */
/* Life cycle                                                         */

static void
lf_server_mods_dispose(GObject *object)
{
	LfServerMods *self;

	self = LF_SERVER_MODS(object);
	if (self->host != NULL)
		lf_server_mods_unload_all(self);
	if (self->hooks != NULL)
		g_object_set_data(G_OBJECT(self->hooks), LF_SERVER_MODS_BUS_KEY, NULL);
	if (self->server != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->server), (gpointer *)&self->server);
		self->server = NULL;
	}
	g_clear_object(&self->host);
	g_clear_object(&self->vfs);
	G_OBJECT_CLASS(lf_server_mods_parent_class)->dispose(object);
}

static void
lf_server_mods_finalize(GObject *object)
{
	LfServerMods *self;

	self = LF_SERVER_MODS(object);
	g_hash_table_unref(self->commands);
	g_hash_table_unref(self->console);
	g_hash_table_unref(self->mods);
	g_ptr_array_unref(self->order);
	g_ptr_array_unref(self->pending);
	g_clear_object(&self->hooks);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_server_mods_parent_class)->finalize(object);
}

static void
lf_server_mods_class_init(LfServerModsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_server_mods_dispose;
	object_class->finalize = lf_server_mods_finalize;

	/* LfServerMods::mod-suspended (mod id, reason) */
	signals[SIGNAL_MOD_SUSPENDED] = g_signal_new("mod-suspended", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

static void
lf_server_mods_init(LfServerMods *self)
{
	self->mods = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, mod_entry_free);
	self->order = g_ptr_array_new_with_free_func(g_free);
	self->commands = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, command_free);
	self->console = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, command_free);
	self->pending = g_ptr_array_new_with_free_func(g_free);
}

/* the server's events as hook events on its bus */
static void
emit_server_event(
	LfServerMods *self,
	LfHookEvent  *event
){
	if (lf_hook_bus_get_handler_count(self->hooks, lf_hook_event_get_point(event)) == 0)
		return;
	self->busy++;
	lf_hook_bus_emit(self->hooks, event);
	self->busy--;
	flush_pending(self);
}

static void
on_player_joined(
	LfServer    *server,
	const gchar *account,
	const gchar *display_name,
	gpointer     user_data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)server;
	event = lf_hook_event_new(LF_HOOK_SERVER_PLAYER_JOINED);
	lf_hook_event_set_string(event, "account", account);
	lf_hook_event_set_string(event, "display-name", display_name);
	emit_server_event(LF_SERVER_MODS(user_data), event);
}

static void
on_player_left(
	LfServer    *server,
	const gchar *account,
	gpointer     user_data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)server;
	event = lf_hook_event_new(LF_HOOK_SERVER_PLAYER_LEFT);
	lf_hook_event_set_string(event, "account", account);
	emit_server_event(LF_SERVER_MODS(user_data), event);
}

static void
on_room_opened(
	LfServer     *server,
	LfServerRoom *room,
	gpointer      user_data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)server;
	event = lf_hook_event_new(LF_HOOK_SERVER_ROOM_OPENED);
	lf_hook_event_set_string(event, "room", lf_server_room_get_key(room));
	lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_ONLINE_SPACE_KIND,
	                                                        (gint)lf_server_room_get_kind(room)));
	emit_server_event(LF_SERVER_MODS(user_data), event);
}

static void
on_room_closed(
	LfServer    *server,
	const gchar *key,
	gpointer     user_data
){
	g_autoptr(LfHookEvent) event = NULL;

	(void)server;
	event = lf_hook_event_new(LF_HOOK_SERVER_ROOM_CLOSED);
	lf_hook_event_set_string(event, "room", key);
	emit_server_event(LF_SERVER_MODS(user_data), event);
}

LfServerMods *
lf_server_mods_new(LfServer *server)
{
	LfServerMods *self;
	LfServerConfig *config;
	const gchar *dir;
	const gchar *paths[2];
	g_auto(GStrv) allowed = NULL;
	g_autoptr(GPtrArray) ids = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER(server), NULL);

	self = (LfServerMods *)g_object_new(LF_TYPE_SERVER_MODS, NULL);
	self->server = server;
	g_object_add_weak_pointer(G_OBJECT(server), (gpointer *)&self->server);
	config = lf_server_get_config(server);

	/* the host's own configuration: only the server's directory */
	dir = lf_server_config_get_mods_dir(config);
	paths[0] = dir;
	paths[1] = NULL;
	self->config = lf_config_new();
	g_object_set(self->config, "mods-search-paths", dir[0] != '\0' ? paths : NULL, NULL);
	self->hooks = lf_hook_bus_new();
	g_object_set_data(G_OBJECT(self->hooks), LF_SERVER_MODS_BUS_KEY, self);
	/* the gaps unit: the mods' hook handlers under the tick's budget (the
	 * bus is the mods' own and goes with them, so no reference) */
	lf_hook_bus_set_budget_func(self->hooks, on_hook_budget, self, NULL);
	/* M19 integration: the mods' data folders are mounted as overlays of a
	 * VFS of their own (the server reads no ARENA2 through it), so their
	 * tables (a big-content.yaml) can be found like the game's */
	self->vfs = lf_vfs_new("");
	self->host = lf_mod_host_new(self->config, self->hooks, self->vfs);

	/* mods-allow: comma separated ids, blanks ignored */
	allowed = g_strsplit(lf_server_config_get_mods_allow(config), ",", -1);
	ids = g_ptr_array_new();
	for (i = 0; allowed[i] != NULL; i++) {
		g_strstrip(allowed[i]);
		if (allowed[i][0] != '\0')
			g_ptr_array_add(ids, allowed[i]);
	}
	g_ptr_array_add(ids, NULL);
	lf_mod_host_set_server_side(self->host, (const gchar * const *)ids->pdata);

	/* the server hook points */
	g_signal_connect_object(server, "player-joined", G_CALLBACK(on_player_joined), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "player-left", G_CALLBACK(on_player_left), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "room-opened", G_CALLBACK(on_room_opened), self,
	                        (GConnectFlags)0);
	g_signal_connect_object(server, "room-closed", G_CALLBACK(on_room_closed), self,
	                        (GConnectFlags)0);
	return self;
}

/* the mod's required client mods from mod.yaml (server: required-client-mods:) */
static gboolean
read_requirements(
	LfServerMods  *self,
	const gchar   *mod_id,
	GPtrArray     *out,
	GError       **error
){
	GVariant *extra;
	g_autoptr(GVariant) server = NULL;
	g_autoptr(GVariant) list = NULL;
	gsize i;

	extra = lf_mod_host_get_mod_extra(self->host, mod_id);
	server = extra != NULL ? g_variant_lookup_value(extra, "server", NULL) : NULL;
	if (server == NULL || !g_variant_is_of_type(server, G_VARIANT_TYPE_VARDICT))
		return TRUE;
	list = g_variant_lookup_value(server, "required-client-mods", NULL);
	if (list == NULL)
		return TRUE;
	if (!g_variant_is_of_type(list, G_VARIANT_TYPE("av"))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "server: required-client-mods must be a list");
		return FALSE;
	}
	for (i = 0; i < g_variant_n_children(list); i++) {
		g_autoptr(GVariant) boxed = NULL;
		g_autoptr(GVariant) item = NULL;
		const gchar *text;

		boxed = g_variant_get_child_value(list, i);
		item = g_variant_get_variant(boxed);
		text = g_variant_is_of_type(item, G_VARIANT_TYPE_STRING) ? g_variant_get_string(item, NULL)
		                                                          : NULL;
		if (!lf_online_mod_requirement_parse(text, NULL, NULL)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "server: required-client-mods: '%s' is not ID or ID >= VERSION",
			            text != NULL ? text : "(not text)");
			return FALSE;
		}
		if (out != NULL)
			g_ptr_array_add(out, g_strdup(text));
	}
	return TRUE;
}

gboolean
lf_server_mods_load(
	LfServerMods  *self,
	GError       **error
){
	g_auto(GStrv) ids = NULL;
	g_autoptr(GError) local = NULL;
	g_autoptr(GString) failures = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);

	if (lf_server_config_get_mods_dir(lf_server_get_config(self->server))[0] == '\0')
		return TRUE;
	lf_mod_host_discover(self->host, &local);
	if (local != NULL)
		g_message("server mods: %s", local->message);
	g_clear_error(&local);

	/* every allowed mod has its entry before its entry point runs: the
	 * entry point registers commands, ticks and state steps */
	ids = lf_mod_host_list_mods(self->host);
	for (i = 0; ids[i] != NULL; i++) {
		ModEntry *entry;

		if (!lf_mod_host_is_enabled(self->host, ids[i]) ||
		    g_hash_table_contains(self->mods, ids[i]))
			continue;
		entry = mod_entry_new(ids[i]);
		g_hash_table_insert(self->mods, entry->id, entry);
		g_ptr_array_add(self->order, g_strdup(ids[i]));
	}

	self->busy++;
	lf_mod_host_load_all(self->host, NULL);
	self->busy--;

	/* loaded, or failed (what a failed entry point registered goes) */
	failures = g_string_new(NULL);
	for (i = 0; i < self->order->len; i++) {
		const gchar *id;
		const gchar *state;
		const gchar *why;
		ModEntry *entry;

		id = (const gchar *)g_ptr_array_index(self->order, i);
		entry = (ModEntry *)g_hash_table_lookup(self->mods, id);
		if (entry->state != LF_SERVER_MOD_STATE_LOADED)
			continue;
		state = NULL;
		why = NULL;
		lf_mod_host_get_mod_info(self->host, id, NULL, NULL, &state, &why);
		if (!lf_mod_host_is_loaded(self->host, id)) {
			g_free(entry->reason);
			entry->reason = g_strdup(why != NULL ? why : state != NULL ? state : "did not load");
			if (entry->scheduler != NULL)
				lrg_script_scheduler_drop_all(entry->scheduler);
			g_clear_object(&entry->task);
			g_clear_object(&entry->scheduler);
			g_clear_pointer(&entry->tick_function, g_free);
			remove_owner_commands(self->commands, id);
			remove_owner_commands(self->console, id);
			entry->state = LF_SERVER_MOD_STATE_FAILED;
		} else if (!read_requirements(self, id, NULL, &local)) {
			/* a bad manifest is the mod's failure, never the server's */
			lf_server_mods_suspend(self, id, local->message);
			entry->state = LF_SERVER_MOD_STATE_FAILED;
			g_clear_error(&local);
		} else {
			g_message("server mod %s loaded", id);
			continue;
		}
		g_message("server mod %s failed: %s", id, entry->reason);
		g_string_append_printf(failures, "%s%s: %s", failures->len > 0 ? "; " : "", id,
		                       entry->reason);
	}
	flush_pending(self);
	if (failures->len > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "server mods failed: %s", failures->str);
		return FALSE;
	}
	return TRUE;
}

void
lf_server_mods_unload_all(LfServerMods *self)
{
	g_autoptr(GError) error = NULL;
	guint i;

	g_return_if_fail(LF_IS_SERVER_MODS(self));

	if (!lf_server_mods_save(self, &error))
		g_warning("server mods: %s", error->message);
	for (i = 0; i < self->order->len; i++) {
		ModEntry *entry;

		entry = (ModEntry *)g_hash_table_lookup(self->mods, g_ptr_array_index(self->order, i));
		if (entry == NULL)
			continue;
		if (entry->scheduler != NULL)
			lrg_script_scheduler_drop_all(entry->scheduler);
		g_clear_object(&entry->task);
		g_clear_object(&entry->scheduler);
	}
	g_hash_table_remove_all(self->commands);
	g_hash_table_remove_all(self->console);
	if (self->host != NULL)
		lf_mod_host_unload_all(self->host);
}

/* ------------------------------------------------------------------ */
/* Accessors                                                          */

LfHookBus *
lf_server_mods_get_hooks(LfServerMods *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);
	return self->hooks;
}

GPtrArray *
lf_server_mods_find_data_files(
	LfServerMods *self,
	const gchar  *relative
){
	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);
	g_return_val_if_fail(relative != NULL, NULL);

	return lf_vfs_find_override_all(self->vfs, relative, NULL);
}

LfModHost *
lf_server_mods_get_host(LfServerMods *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);
	return self->host;
}

LfServer *
lf_server_mods_get_server(LfServerMods *self)
{
	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);
	return self->server;
}

gchar **
lf_server_mods_list(LfServerMods *self)
{
	GPtrArray *ids;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);

	ids = g_ptr_array_new();
	for (i = 0; i < self->order->len; i++)
		g_ptr_array_add(ids, g_strdup((const gchar *)g_ptr_array_index(self->order, i)));
	g_ptr_array_add(ids, NULL);
	return (gchar **)g_ptr_array_free(ids, FALSE);
}

LfServerModState
lf_server_mods_get_state(
	LfServerMods  *self,
	const gchar   *mod_id,
	const gchar  **reason
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), LF_SERVER_MOD_STATE_FAILED);

	entry = mod_id != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, mod_id) : NULL;
	if (reason != NULL)
		*reason = entry != NULL ? entry->reason : "not an allowed server mod";
	return entry != NULL ? entry->state : LF_SERVER_MOD_STATE_FAILED;
}

guint
lf_server_mods_get_strikes(
	LfServerMods *self,
	const gchar  *mod_id
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), 0);

	entry = mod_id != NULL ? (ModEntry *)g_hash_table_lookup(self->mods, mod_id) : NULL;
	return entry != NULL ? entry->strikes : 0;
}

/* ------------------------------------------------------------------ */
/* Manifest and rules                                                 */

gchar **
lf_server_mods_list_rules(LfServerMods *self)
{
	GPtrArray *rules;
	gint point;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);

	rules = g_ptr_array_new();
	for (point = 0; point < LF_HOOK_LAST; point++) {
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_HOOK_POINT, point);
		if (lf_online_rule_is_valid(nick) &&
		    lf_hook_bus_get_handler_count(self->hooks, (LfHookPoint)point) > 0)
			g_ptr_array_add(rules, g_strdup(nick));
	}
	g_ptr_array_add(rules, NULL);
	return (gchar **)g_ptr_array_free(rules, FALSE);
}

static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

GVariant *
lf_server_mods_build_manifest(LfServerMods *self)
{
	GVariantBuilder mods;
	GVariantBuilder rules;
	GVariantBuilder commands;
	g_auto(GStrv) rule_list = NULL;
	g_autoptr(GPtrArray) names = NULL;
	GHashTableIter iter;
	gpointer key;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);

	g_variant_builder_init(&mods, G_VARIANT_TYPE("a(sssas)"));
	for (i = 0; i < self->order->len; i++) {
		g_autoptr(GPtrArray) required = NULL;
		const gchar *id;
		const gchar *version;
		const gchar *description;
		GVariantBuilder list;
		ModEntry *entry;
		guint j;

		id = (const gchar *)g_ptr_array_index(self->order, i);
		entry = (ModEntry *)g_hash_table_lookup(self->mods, id);
		if (entry == NULL || entry->state != LF_SERVER_MOD_STATE_LOADED)
			continue;
		version = NULL;
		lf_mod_host_get_mod_info(self->host, id, &version, NULL, NULL, NULL);
		description = lf_mod_host_get_mod_description(self->host, id);
		required = g_ptr_array_new_with_free_func(g_free);
		read_requirements(self, id, required, NULL);
		g_variant_builder_init(&list, G_VARIANT_TYPE_STRING_ARRAY);
		for (j = 0; j < required->len; j++)
			g_variant_builder_add(&list, "s", (const gchar *)g_ptr_array_index(required, j));
		/* the description is cut to the wire's limit, at a character */
		{
			g_autofree gchar *cut = NULL;

			cut = g_utf8_make_valid(description != NULL ? description : "", -1);
			if (strlen(cut) > 256) {
				gchar *end;

				end = g_utf8_find_prev_char(cut, cut + 256);
				if (end != NULL)
					*end = '\0';
			}
			g_variant_builder_add(&mods, "(sss@as)", id, version != NULL ? version : "", cut,
			                      g_variant_builder_end(&list));
		}
	}

	g_variant_builder_init(&rules, G_VARIANT_TYPE_STRING_ARRAY);
	rule_list = lf_server_mods_list_rules(self);
	for (i = 0; rule_list[i] != NULL; i++)
		g_variant_builder_add(&rules, "s", rule_list[i]);

	g_variant_builder_init(&commands, G_VARIANT_TYPE("a(ss)"));
	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->commands);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, key);
	g_ptr_array_sort(names, compare_strings);
	for (i = 0; i < names->len; i++) {
		Command *command;

		command = (Command *)g_hash_table_lookup(self->commands, g_ptr_array_index(names, i));
		g_variant_builder_add(&commands, "(ss)", command->name,
		                      command->help != NULL ? command->help : "");
	}
	return g_variant_ref_sink(g_variant_new("(a(sssas)asa(ss))", &mods, &rules, &commands));
}

/*
 * set_facts:
 * The gaps unit: a structured rule field (the facts of an entity or an
 * item the game's event held) as scalar fields "KEY-NAME" of the realm's
 * event, which carries no dictionaries: a mod reads ev:get("attacker-level").
 */
static void
set_facts(
	LfHookEvent *event,
	const gchar *prefix,
	GVariant    *facts
){
	GVariantIter iter;
	const gchar *key;
	GVariant *value;

	g_variant_iter_init(&iter, facts);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &value)) {
		g_autofree gchar *name = g_strdup_printf("%s-%s", prefix, key);

		if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
			lf_hook_event_set_int(event, name, g_variant_get_int64(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
			lf_hook_event_set_double(event, name, g_variant_get_double(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
			lf_hook_event_set_boolean(event, name, g_variant_get_boolean(value));
		else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
			lf_hook_event_set_string(event, name, g_variant_get_string(value, NULL));
		g_variant_unref(value);
	}
}

gboolean
lf_server_mods_evaluate_rule(
	LfServerMods  *self,
	const gchar   *hook,
	GVariant      *fields,
	GVariant     **value,
	GError       **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GVariant) given = NULL;
	g_autoptr(GVariant) after = NULL;
	g_autoptr(GVariant) result = NULL;
	GVariantIter iter;
	const gchar *key;
	GVariant *field;
	gint point;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(fields != NULL, FALSE);
	g_return_val_if_fail(value != NULL, FALSE);

	*value = NULL;
	if (!lf_online_rule_is_valid(hook) || !lf_enum_from_nick(LF_TYPE_HOOK_POINT, hook, &point) ||
	    lf_hook_bus_get_handler_count(self->hooks, (LfHookPoint)point) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the server does not decide %s",
		            hook != NULL ? hook : "(none)");
		return FALSE;
	}
	given = g_variant_lookup_value(fields, "value", NULL);
	if (given == NULL || (!g_variant_is_of_type(given, G_VARIANT_TYPE_INT64) &&
	                      !g_variant_is_of_type(given, G_VARIANT_TYPE_DOUBLE))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s: no numeric value", hook);
		return FALSE;
	}

	/* --- the event: the client's scalar fields, and its structured ones flattened --- */
	event = lf_hook_event_new((LfHookPoint)point);
	g_variant_iter_init(&iter, fields);
	while (g_variant_iter_next(&iter, "{&sv}", &key, &field)) {
		if (g_variant_is_of_type(field, G_VARIANT_TYPE_INT64))
			lf_hook_event_set_int(event, key, g_variant_get_int64(field));
		else if (g_variant_is_of_type(field, G_VARIANT_TYPE_DOUBLE))
			lf_hook_event_set_double(event, key, g_variant_get_double(field));
		else if (g_variant_is_of_type(field, G_VARIANT_TYPE_BOOLEAN))
			lf_hook_event_set_boolean(event, key, g_variant_get_boolean(field));
		else if (g_variant_is_of_type(field, G_VARIANT_TYPE_STRING))
			lf_hook_event_set_string(event, key, g_variant_get_string(field, NULL));
		else if (g_variant_is_of_type(field, G_VARIANT_TYPE_VARDICT))
			set_facts(event, key, field);
		g_variant_unref(field);
	}

	self->busy++;
	lf_hook_bus_emit(self->hooks, event);
	self->busy--;
	flush_pending(self);

	/* --- the value read back as the formula reads it --- */
	after = lf_hook_event_to_variant(event);
	result = g_variant_lookup_value(after, "value", NULL);
	if (g_variant_is_of_type(given, G_VARIANT_TYPE_INT64)) {
		gint64 number;

		number = g_variant_get_int64(given);
		if (result != NULL && g_variant_is_of_type(result, G_VARIANT_TYPE_INT64))
			number = g_variant_get_int64(result);
		else if (result != NULL && g_variant_is_of_type(result, G_VARIANT_TYPE_DOUBLE) &&
		         isfinite(g_variant_get_double(result)) &&
		         fabs(g_variant_get_double(result)) < 9.0e15)
			number = (gint64)floor(g_variant_get_double(result) + 0.5);
		*value = g_variant_ref_sink(g_variant_new_int64(number));
	} else {
		gdouble number;

		number = g_variant_get_double(given);
		if (result != NULL && g_variant_is_of_type(result, G_VARIANT_TYPE_DOUBLE) &&
		    isfinite(g_variant_get_double(result)))
			number = g_variant_get_double(result);
		else if (result != NULL && g_variant_is_of_type(result, G_VARIANT_TYPE_INT64))
			number = (gdouble)g_variant_get_int64(result);
		*value = g_variant_ref_sink(g_variant_new_double(number));
	}
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Commands                                                           */

gboolean
lf_server_mods_register_command(
	LfServerMods         *self,
	const gchar          *owner,
	const gchar          *name,
	const gchar          *help,
	gboolean              console,
	LfServerCommandFunc   func,
	gpointer              user_data,
	GDestroyNotify        destroy,
	GError              **error
){
	GHashTable *table;
	Command *command;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	if (!lf_online_command_name_is_valid(name) ||
	    (help != NULL && (strlen(help) > 256 || !g_utf8_validate(help, -1, NULL)))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "bad server command '%s' (lower-case letters, digits, - and _; a short help)",
		            name != NULL ? name : "");
		goto fail;
	}
	if (require_loaded(self, owner, error) == NULL)
		goto fail;
	table = console ? self->console : self->commands;
	if (g_hash_table_contains(table, name) ||
	    (console && (g_strcmp0(name, "help") == 0 || g_strcmp0(name, "mods") == 0))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the server command %s is taken", name);
		goto fail;
	}
	command = g_new0(Command, 1);
	command->owner = g_strdup(owner);
	command->name = g_strdup(name);
	command->help = g_strdup(help);
	command->func = func;
	command->user_data = user_data;
	command->destroy = destroy;
	g_hash_table_insert(table, command->name, command);
	return TRUE;

fail:
	if (destroy != NULL)
		destroy(user_data);
	return FALSE;
}

/* the console's own commands: help and mods */
static gchar *
console_builtin(
	LfServerMods *self,
	const gchar  *name
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	if (g_strcmp0(name, "mods") == 0) {
		for (i = 0; i < self->order->len; i++) {
			const gchar *id;
			const gchar *version;
			ModEntry *entry;

			id = (const gchar *)g_ptr_array_index(self->order, i);
			entry = (ModEntry *)g_hash_table_lookup(self->mods, id);
			version = NULL;
			lf_mod_host_get_mod_info(self->host, id, &version, NULL, NULL, NULL);
			g_string_append_printf(out, "%s%s %s: %s%s%s", out->len > 0 ? "\n" : "", id,
			                       version != NULL ? version : "?",
			                       lf_enum_to_nick(LF_TYPE_SERVER_MOD_STATE, (gint)entry->state),
			                       entry->reason != NULL ? " (" : "",
			                       entry->reason != NULL ? entry->reason : "");
			if (entry->reason != NULL)
				g_string_append_c(out, ')');
		}
		if (out->len == 0)
			g_string_append(out, "no server mods");
	} else {
		GHashTableIter iter;
		gpointer value;

		g_string_append(out, "help: this list\nmods: the server mods and their state");
		g_hash_table_iter_init(&iter, self->console);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			g_string_append_printf(out, "\n%s: %s (%s)", ((Command *)value)->name,
			                       ((Command *)value)->help != NULL ? ((Command *)value)->help : "",
			                       ((Command *)value)->owner);
	}
	return g_string_free(out, FALSE);
}

gboolean
lf_server_mods_run_command(
	LfServerMods  *self,
	const gchar   *account,
	const gchar   *line,
	gchar        **output,
	GError       **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *owner = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;
	const gchar *argument;
	const gchar *space;
	Command *command;
	gboolean ok;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(line != NULL, FALSE);

	if (output != NULL)
		*output = NULL;
	while (*line == ' ' || *line == '/')
		line++;
	space = strchr(line, ' ');
	name = space != NULL ? g_strndup(line, (gsize)(space - line)) : g_strdup(line);
	argument = space != NULL ? space + 1 : "";
	while (*argument == ' ')
		argument++;
	if (!lf_online_command_name_is_valid(name)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "not a command: %s", line);
		return FALSE;
	}
	if (account == NULL && (g_strcmp0(name, "help") == 0 || g_strcmp0(name, "mods") == 0)) {
		if (output != NULL)
			*output = console_builtin(self, name);
		return TRUE;
	}

	command = (Command *)g_hash_table_lookup(account == NULL ? self->console : self->commands, name);
	if (command == NULL) {
		g_autoptr(LfHookEvent) event = NULL;
		gboolean taken;

		/* nobody registered it: a server-command handler may take it */
		event = lf_hook_event_new(LF_HOOK_SERVER_COMMAND);
		lf_hook_event_set_string(event, "account", account != NULL ? account : "");
		lf_hook_event_set_string(event, "command", name);
		lf_hook_event_set_string(event, "argument", argument);
		lf_hook_event_set_boolean(event, "console", account == NULL);
		self->busy++;
		taken = lf_hook_bus_emit(self->hooks, event);
		self->busy--;
		flush_pending(self);
		if (!taken) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "unknown command: %s", name);
			return FALSE;
		}
		if (output != NULL)
			*output = g_strdup(lf_hook_event_get_string(event, "output"));
		return TRUE;
	}

	/* the command runs; its mod is suspended after it if it fails too often */
	owner = g_strdup(command->owner);
	self->busy++;
	ok = command->func(self, account, argument, &text, command->user_data, &local);
	self->busy--;
	{
		ModEntry *entry;

		entry = (ModEntry *)g_hash_table_lookup(self->mods, owner);
		if (entry != NULL && !ok) {
			entry->command_failures++;
			g_message("server mod %s: command %s failed: %s", owner, name,
			          local != NULL ? local->message : "unknown error");
			if (entry->command_failures >= LF_SERVER_MODS_COMMAND_FAILURES) {
				g_autofree gchar *reason = NULL;

				reason = g_strdup_printf("its commands failed %u times in a row",
				                         entry->command_failures);
				lf_server_mods_suspend(self, owner, reason);
			}
		} else if (entry != NULL) {
			entry->command_failures = 0;
		}
	}
	flush_pending(self);
	if (!ok) {
		if (local != NULL)
			g_propagate_error(error, g_steal_pointer(&local));
		else
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s failed", name);
		return FALSE;
	}
	if (output != NULL)
		*output = g_steal_pointer(&text);
	return TRUE;
}

gchar *
lf_server_mods_filter_chat(
	LfServerMods  *self,
	const gchar   *account,
	const gchar   *channel,
	const gchar   *text,
	gchar        **reason
){
	g_autoptr(LfHookEvent) event = NULL;
	const gchar *after;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);
	g_return_val_if_fail(text != NULL, NULL);

	if (reason != NULL)
		*reason = NULL;
	if (lf_hook_bus_get_handler_count(self->hooks, LF_HOOK_SERVER_CHAT) == 0)
		return g_strdup(text);
	event = lf_hook_event_new(LF_HOOK_SERVER_CHAT);
	lf_hook_event_set_string(event, "account", account != NULL ? account : "");
	lf_hook_event_set_string(event, "channel", channel != NULL ? channel : "say");
	lf_hook_event_set_string(event, "text", text);
	lf_hook_event_set_boolean(event, "blocked", FALSE);
	self->busy++;
	lf_hook_bus_emit(self->hooks, event);
	self->busy--;
	flush_pending(self);

	if (lf_hook_event_get_boolean(event, "blocked", FALSE)) {
		if (reason != NULL)
			*reason = g_strdup(lf_hook_event_get_string(event, "reason"));
		return NULL;
	}
	after = lf_hook_event_get_string(event, "text");
	/* a filter may not smuggle an invalid or oversized line out */
	if (after == NULL || !g_utf8_validate(after, -1, NULL) || strlen(after) > LF_ONLINE_MAX_TEXT)
		return g_strdup(text);
	return g_strdup(after);
}

/* ------------------------------------------------------------------ */
/* Ticks                                                              */

gboolean
lf_server_mods_set_tick(
	LfServerMods  *self,
	const gchar   *owner,
	const gchar   *function,
	GError       **error
){
	ModEntry *entry;
	LfServerConfig *config;
	gint64 budget;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);

	entry = require_loaded(self, owner, error);
	if (entry == NULL)
		return FALSE;
	if (function == NULL || function[0] == '\0') {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a tick needs a function name");
		return FALSE;
	}
	g_free(entry->tick_function);
	entry->tick_function = g_strdup(function);
	if (entry->scheduler == NULL) {
		config = lf_server_get_config(self->server);
		budget = (gint64)lf_server_config_get_mod_tick_budget(config);
		entry->scheduler = lrg_script_scheduler_new();
		lrg_script_scheduler_set_frame_budget_us(entry->scheduler, budget);
		/* a step that cannot be cut short fails well past the budget */
		lrg_script_scheduler_set_watchdog_us(entry->scheduler, MAX(budget * 10, (gint64)10000));
	}
#ifdef LRG_HAS_LUAJIT
	{
		gpointer scripting;

		/* compiled traces run without the count hook: a tick must be cut short */
		scripting = lf_mod_host_get_scripting(self->host, owner);
		if (scripting != NULL && LRG_IS_SCRIPTING_LUA(scripting))
			lrg_scripting_lua_set_jit_enabled(LRG_SCRIPTING_LUA(scripting), FALSE);
	}
#endif
	return TRUE;
}

/* a new tick task of @entry's function in its own context */
static LrgScriptTask *
new_tick_task(
	LfServerMods  *self,
	ModEntry      *entry,
	GError       **error
){
	gpointer scripting;

	scripting = lf_mod_host_get_scripting(self->host, entry->id);
	if (scripting == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no script context");
		return NULL;
	}
#ifdef LRG_HAS_LUAJIT
	if (LRG_IS_SCRIPTING_LUA(scripting))
		return lrg_script_task_lua_new_from_global(LRG_SCRIPTING_LUA(scripting),
		                                           entry->tick_function, error);
#endif
	return lrg_script_task_callback_new_for_function(LRG_SCRIPTING(scripting),
	                                                 entry->tick_function);
}

static void
tick_entry(
	LfServerMods *self,
	ModEntry     *entry,
	gdouble       step,
	guint         max_strikes
){
	g_autoptr(GError) error = NULL;
	LrgScriptTaskState state;

	if (entry->task == NULL) {
		entry->task = new_tick_task(self, entry, &error);
		if (entry->task == NULL) {
			g_autofree gchar *reason = NULL;

			reason = g_strdup_printf("its tick %s cannot run: %s", entry->tick_function,
			                         error->message);
			lf_server_mods_suspend(self, entry->id, reason);
			return;
		}
		lrg_script_task_set_owner(entry->task, entry->id);
		lrg_script_scheduler_add(entry->scheduler, entry->task);
	}

	self->busy++;
	lrg_script_scheduler_update(entry->scheduler, step);
	self->busy--;

	state = lrg_script_task_get_state(entry->task);
	if (state == LRG_SCRIPT_TASK_STATE_FAILED) {
		g_autofree gchar *reason = NULL;
		const GError *failure;

		failure = lrg_script_task_get_error(entry->task);
		reason = g_strdup_printf(failure != NULL && g_error_matches(failure, LRG_SCRIPTING_ERROR,
		                                                            LRG_SCRIPTING_ERROR_BUDGET)
		                         ? "its tick ran past the watchdog: %s" : "its tick failed: %s",
		                         failure != NULL ? failure->message : "unknown error");
		lf_server_mods_suspend(self, entry->id, reason);
		return;
	}
	if (state == LRG_SCRIPT_TASK_STATE_FINISHED || state == LRG_SCRIPT_TASK_STATE_CANCELLED) {
		g_clear_object(&entry->task);
		entry->strikes = 0;
		return;
	}

	/* still running: the budget ran out before the tick returned */
	entry->strikes++;
	if (entry->strikes >= max_strikes) {
		g_autofree gchar *reason = NULL;

		reason = g_strdup_printf("its tick ran over its budget of %u us for %u ticks in a row",
		                         lf_server_config_get_mod_tick_budget(lf_server_get_config(self->server)),
		                         entry->strikes);
		lf_server_mods_suspend(self, entry->id, reason);
	}
}

void
lf_server_mods_tick(
	LfServerMods *self,
	guint64       number,
	gdouble       step
){
	guint max_strikes;
	guint i;

	g_return_if_fail(LF_IS_SERVER_MODS(self));

	self->tick_number = number;
	if (self->server == NULL)
		return;
	max_strikes = lf_server_config_get_mod_budget_strikes(lf_server_get_config(self->server));
	for (i = 0; i < self->order->len; i++) {
		ModEntry *entry;

		entry = (ModEntry *)g_hash_table_lookup(self->mods, g_ptr_array_index(self->order, i));
		if (entry == NULL || entry->state != LF_SERVER_MOD_STATE_LOADED ||
		    entry->tick_function == NULL || entry->scheduler == NULL)
			continue;
		tick_entry(self, entry, step, max_strikes);
	}
	flush_pending(self);
}

/* ------------------------------------------------------------------ */
/* State (public)                                                     */

gboolean
lf_server_mods_state_declare(
	LfServerMods  *self,
	const gchar   *owner,
	guint          version,
	GError       **error
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);

	entry = require_loaded(self, owner, error);
	if (entry == NULL)
		return FALSE;
	if (version < 1 || version > 100000) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a state version is 1 .. 100000");
		return FALSE;
	}
	if (entry->state_read && version != entry->state_version) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "declare the state version before the state is read");
		return FALSE;
	}
	entry->state_version = version;
	return TRUE;
}

gboolean
lf_server_mods_state_add_step(
	LfServerMods           *self,
	const gchar            *owner,
	guint                   from,
	LfServerStateStepFunc   func,
	gpointer                user_data,
	GDestroyNotify          destroy,
	GError                **error
){
	ModEntry *entry;
	Step *step;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(func != NULL, FALSE);

	entry = require_loaded(self, owner, error);
	if (entry == NULL || from < 1 || g_hash_table_contains(entry->steps, GUINT_TO_POINTER(from))) {
		if (entry != NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			            "%s: a state step from version %u exists already (or the version is 0)",
			            owner, from);
		if (destroy != NULL)
			destroy(user_data);
		return FALSE;
	}
	step = g_new0(Step, 1);
	step->func = func;
	step->user_data = user_data;
	step->destroy = destroy;
	g_hash_table_insert(entry->steps, GUINT_TO_POINTER(from), step);
	return TRUE;
}

gchar *
lf_server_mods_state_get(
	LfServerMods  *self,
	const gchar   *owner,
	GError       **error
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), NULL);

	entry = require_loaded(self, owner, error);
	if (entry == NULL)
		return NULL;
	self->busy++;
	if (!read_state(self, entry, error)) {
		self->busy--;
		return NULL;
	}
	self->busy--;
	if (entry->state_text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "server mod %s has no state yet", owner);
		return NULL;
	}
	return g_strdup(entry->state_text);
}

gboolean
lf_server_mods_state_set(
	LfServerMods  *self,
	const gchar   *owner,
	const gchar   *text,
	GError       **error
){
	ModEntry *entry;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);
	g_return_val_if_fail(text != NULL, FALSE);

	entry = require_loaded(self, owner, error);
	if (entry == NULL)
		return FALSE;
	if (!g_utf8_validate(text, -1, NULL) || strlen(text) > 16 * 1024 * 1024) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "a mod's state is UTF-8 text up to 16 MiB");
		return FALSE;
	}
	/* the stored state is read first: a newer one is never overwritten */
	self->busy++;
	if (!read_state(self, entry, error)) {
		self->busy--;
		return FALSE;
	}
	self->busy--;
	g_free(entry->state_text);
	entry->state_text = g_strdup(text);
	entry->state_dirty = TRUE;
	return TRUE;
}

gboolean
lf_server_mods_save(
	LfServerMods  *self,
	GError       **error
){
	gboolean ok;
	guint i;

	g_return_val_if_fail(LF_IS_SERVER_MODS(self), FALSE);

	ok = TRUE;
	for (i = 0; i < self->order->len; i++) {
		g_autoptr(GError) local = NULL;
		ModEntry *entry;

		entry = (ModEntry *)g_hash_table_lookup(self->mods, g_ptr_array_index(self->order, i));
		if (entry != NULL && !save_entry(self, entry, &local)) {
			if (ok && error != NULL)
				*error = g_error_copy(local);
			ok = FALSE;
		}
	}
	return ok;
}
