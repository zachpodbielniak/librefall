/*
 * lf-big-content.c - the offline game's big content: the core
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4.  The ledger and its effects on the formulas, the
 * Firmament's points, rewards, the options, the save section, the
 * /content command and the window scheduler the Elite Gates and the
 * serpent share.  See lf-big-content.h and docs/bigcontent/.
 */

#include "librefall.h"
#include "bigcontent/lf-big-content-private.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define BIG_CONTENT_KEY "lf-big-content"

/* the realm speaks of its serpent every second; silent this long, it is gone from view */
#define REALM_SERPENT_STALE_US (G_GINT64_CONSTANT(5) * G_USEC_PER_SEC)

G_DEFINE_FINAL_TYPE(LfBigContent, lf_big_content, G_TYPE_OBJECT)

enum {
	SIGNAL_ANNOUNCE,
	SIGNAL_EVENT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void sync_effect_hooks(LfBigContent *self);

/* ------------------------------------------------------------------ */
/* Helpers shared with the other files                                */

static LfConfig *
config_of(LfBigContent *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

gboolean
bc_option_bool(
	LfBigContent *self,
	const gchar  *name
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	value = FALSE;
	if (config != NULL)
		g_object_get(config, name, &value, NULL);
	return value;
}

gint
bc_option_int(
	LfBigContent *self,
	const gchar  *name,
	gint          fallback
){
	LfConfig *config;
	gint value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	value = fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

guint64
bc_now(LfBigContent *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0;
}

LfEntity *
bc_player(LfBigContent *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

gint
bc_player_level(LfBigContent *self)
{
	LfEntity *player;

	player = bc_player(self);
	return player != NULL ? MAX(1, lf_entity_get_level(player)) : 1;
}

void
bc_post(
	LfBigContent *self,
	const gchar  *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

void
bc_announce(
	LfBigContent *self,
	const gchar  *text
){
	g_free(self->last_announcement);
	self->last_announcement = g_strdup(text);
	g_message("big content: %s", text);
	bc_post(self, text);
	g_signal_emit(self, signals[SIGNAL_ANNOUNCE], 0, text);
}

void
bc_emit_event(
	LfBigContent *self,
	const gchar  *kind,
	const gchar  *id,
	gint          number
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_BIG_CONTENT_EVENT);
		lf_hook_event_set_string(event, "kind", kind);
		lf_hook_event_set_string(event, "id", id != NULL ? id : "");
		lf_hook_event_set_int(event, "number", number);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_EVENT], 0, kind, id != NULL ? id : "");
}

/* splitmix64 */
static guint64
mix64(guint64 x)
{
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	return x ^ (x >> 31);
}

guint64
bc_seed(
	LfBigContent *self,
	guint64       a,
	guint64       b
){
	guint64 session_seed;

	session_seed = self->session != NULL ? (guint64)lf_session_get_seed(self->session) : 0;
	return mix64(mix64(session_seed ^ 0x6d19ULL) ^ mix64(a + 0x1234567ULL) ^ (mix64(b) << 1));
}

/* ------------------------------------------------------------------ */
/* Scheduler windows (Elite Gates, the serpent)                       */

void
bc_window_free(gpointer data)
{
	BcWindow *window;

	window = (BcWindow *)data;
	g_free(window->id);
	g_free(window);
}

BcWindow *
bc_window_get(
	GPtrArray   *windows,
	const gchar *id
){
	BcWindow *window;
	guint i;

	for (i = 0; i < windows->len; i++) {
		window = (BcWindow *)g_ptr_array_index(windows, i);
		if (g_strcmp0(window->id, id) == 0)
			return window;
	}
	window = g_new0(BcWindow, 1);
	window->id = g_strdup(id);
	g_ptr_array_add(windows, window);
	return window;
}

GVariant *
bc_windows_save(GPtrArray *windows)
{
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{st}"));
	for (i = 0; i < windows->len; i++) {
		const BcWindow *window;

		window = (const BcWindow *)g_ptr_array_index(windows, i);
		g_variant_builder_add(&builder, "{st}", window->id, window->next_window);
	}
	return g_variant_builder_end(&builder);
}

gboolean
bc_windows_restore(
	GPtrArray  *out,
	GVariant   *value
){
	GVariantIter iter;
	const gchar *id;
	guint64 next;

	if (value == NULL || !g_variant_is_of_type(value, G_VARIANT_TYPE("a{st}")) ||
	    g_variant_n_children(value) > 64)
		return FALSE;
	g_variant_iter_init(&iter, value);
	while (g_variant_iter_next(&iter, "{&st}", &id, &next)) {
		BcWindow *window;

		if (id[0] == '\0' || strlen(id) > 48)
			return FALSE;
		window = g_new0(BcWindow, 1);
		window->id = g_strdup(id);
		window->next_window = next;
		g_ptr_array_add(out, window);
	}
	return TRUE;
}

/* the draw of one window: the gates' scheduler with our own seed */
gboolean
bc_window_draw(
	BcWindow *cursor,
	guint32   seed,
	guint     interval_hours,
	gint      chance,
	guint64   now
){
	guint64 window_seconds;
	guint64 current;

	window_seconds = (guint64)MAX(interval_hours, 1u) * BC_HOUR;
	current = now / window_seconds;

	/* after a long rest only the last 64 windows are looked at */
	if (current > cursor->next_window + 64)
		cursor->next_window = current - 64;
	while (cursor->next_window <= current) {
		guint64 offset;
		guint64 opens_at;
		gboolean opens;

		opens = lf_gates_schedule_window(seed, cursor->next_window, (guint)MAX(chance, 0), window_seconds,
		                                 &offset);
		if (!opens) {
			cursor->next_window++;
			continue;
		}
		opens_at = cursor->next_window * window_seconds + offset;
		if (opens_at > now)
			return FALSE;
		cursor->next_window++;
		return TRUE;
	}
	return FALSE;
}

guint64
bc_window_peek(
	const BcWindow *cursor,
	guint32         seed,
	guint           interval_hours,
	gint            chance
){
	guint64 window_seconds;
	guint64 window;
	guint i;

	window_seconds = (guint64)MAX(interval_hours, 1u) * BC_HOUR;
	window = cursor != NULL ? cursor->next_window : 0;
	/* the first window from the cursor that opens one, within a year of windows */
	for (i = 0; i < 366; i++, window++) {
		guint64 offset;

		if (lf_gates_schedule_window(seed, window, (guint)MAX(chance, 0), window_seconds, &offset))
			return window * window_seconds + offset;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Signals and the object                                             */

static void
clear_hook(
	LfBigContent *self,
	guint        *id
){
	if (*id != 0 && self->hooks != NULL)
		lf_hook_bus_disconnect(self->hooks, *id);
	*id = 0;
}

static void
lf_big_content_dispose(GObject *object)
{
	LfBigContent *self;
	guint i;

	self = LF_BIG_CONTENT(object);
	clear_hook(self, &self->hook_update);
	clear_hook(self, &self->hook_new_game);
	clear_hook(self, &self->hook_load);
	clear_hook(self, &self->hook_level_up);
	clear_hook(self, &self->hook_spawned);
	clear_hook(self, &self->hook_died);
	clear_hook(self, &self->hook_gate_closed);
	for (i = 0; i < BC_HOOK_COUNT; i++)
		clear_hook(self, &self->hook_effects[i]);
	if (self->changed_id != 0 && self->ledger != NULL)
		g_signal_handler_disconnect(self->ledger, self->changed_id);
	self->changed_id = 0;
	if (self->config != NULL)
		g_signal_handlers_disconnect_by_data(self->config, self);
	g_clear_object(&self->config);
	g_clear_object(&self->serpent);
	G_OBJECT_CLASS(lf_big_content_parent_class)->dispose(object);
}

static void
lf_big_content_finalize(GObject *object)
{
	LfBigContent *self;

	self = LF_BIG_CONTENT(object);
	if (self->remote_notify != NULL)
		self->remote_notify(self->remote_data);
	self->remote = NULL;
	self->remote_notify = NULL;
	g_clear_object(&self->ledger);
	g_clear_pointer(&self->catalogue, lf_content_catalogue_unref);
	g_clear_pointer(&self->hooks, g_object_unref);
	g_clear_pointer(&self->elite_windows, g_ptr_array_unref);
	g_clear_pointer(&self->serpent_windows, g_ptr_array_unref);
	bc_super_free_run(self->run);
	bc_elite_free_open(self->elite);
	g_free(self->last_announcement);
	g_free(self->catalogue_signature);
	bc_realm_serpent_clear(self);
	G_OBJECT_CLASS(lf_big_content_parent_class)->finalize(object);
}

static void
lf_big_content_class_init(LfBigContentClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_big_content_dispose;
	object_class->finalize = lf_big_content_finalize;
	signals[SIGNAL_ANNOUNCE] = g_signal_new("announce", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                        NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	signals[SIGNAL_EVENT] = g_signal_new("event", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                     NULL, G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_STRING);
}

static void
lf_big_content_init(LfBigContent *self)
{
	self->next_run_serial = 1;
	self->elite_windows = g_ptr_array_new_with_free_func(bc_window_free);
	self->serpent_windows = g_ptr_array_new_with_free_func(bc_window_free);
}

LfBigContent *
lf_big_content_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfBigContent *)g_object_get_data(G_OBJECT(session), BIG_CONTENT_KEY);
}

LfSession *
lf_big_content_get_session(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	return self->session;
}

gboolean
lf_big_content_is_enabled(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	return bc_option_bool(self, "bigcontent-enabled");
}

guint
lf_big_content_get_party_size(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), 1);
	return (guint)CLAMP(bc_option_int(self, "bigcontent-party-size", 1), 1, LF_GROUP_SCALE_MAX_PARTY);
}

LfContentCatalogue *
lf_big_content_get_catalogue(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	return self->catalogue;
}

/* the catalogue changes under a running piece only when a mod came or
 * went: the pieces look their entries up by id and skip what is missing */
void
lf_big_content_set_catalogue(
	LfBigContent       *self,
	LfContentCatalogue *catalogue
){
	g_return_if_fail(LF_IS_BIG_CONTENT(self));
	g_return_if_fail(catalogue != NULL);

	if (catalogue == self->catalogue)
		return;
	lf_content_catalogue_ref(catalogue);
	lf_content_catalogue_unref(self->catalogue);
	self->catalogue = catalogue;
	lf_content_ledger_set_catalogue(self->ledger, catalogue);
	sync_effect_hooks(self);
}

gboolean
lf_big_content_refresh_catalogue(
	LfBigContent  *self,
	GError       **error
){
	g_autoptr(GPtrArray) paths = NULL;
	g_autoptr(GString) signature = NULL;
	g_autoptr(GError) local = NULL;
	LfContentCatalogue *catalogue;
	LfVfs *vfs;
	guint i;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* every mod's big-content.yaml, the lowest first; the files and a
	 * digest of each name what was read, so nothing is parsed twice */
	vfs = self->session != NULL ? lf_session_get_vfs(self->session) : NULL;
	paths = vfs != NULL ? lf_vfs_find_override_all(vfs, LF_BIG_CONTENT_OVERLAY_FILE, NULL)
	                    : g_ptr_array_new_with_free_func(g_free);
	signature = g_string_new(NULL);
	for (i = 0; i < paths->len; i++) {
		g_autofree gchar *text = NULL;
		g_autofree gchar *digest = NULL;
		const gchar *path;
		gsize length;

		path = (const gchar *)g_ptr_array_index(paths, i);
		if (g_file_get_contents(path, &text, &length, NULL))
			digest = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (const guchar *)text, length);
		g_string_append_printf(signature, "%s@%s;", path, digest != NULL ? digest : "unreadable");
	}
	if (self->catalogue_signature != NULL && g_strcmp0(self->catalogue_signature, signature->str) == 0)
		return TRUE;
	g_free(self->catalogue_signature);
	self->catalogue_signature = g_strdup(signature->str);
	g_ptr_array_add(paths, NULL);
	catalogue = lf_content_catalogue_parse_overlay_files(lf_content_catalogue_get_builtin(),
	                                                     (const gchar * const *)paths->pdata, &local);
	if (catalogue == NULL) {
		/* a bad mod file adds nothing: the built-in catalogue plays */
		g_warning("big content: %s; the built-in catalogue is used", local->message);
		lf_big_content_set_catalogue(self, lf_content_catalogue_get_builtin());
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}
	lf_big_content_set_catalogue(self, catalogue);
	lf_content_catalogue_unref(catalogue);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The realm's serpent (online)                                       */

void
bc_realm_serpent_set(
	LfBigContent   *self,
	const gchar    *room,
	const gchar    *id,
	const gchar    *name,
	gdouble         x,
	gdouble         z,
	guint           health,
	guint           max_health,
	LfSerpentPhase  phase
){
	BcRealmSerpent *serpent;

	serpent = &self->realm_serpent;
	if (g_strcmp0(serpent->room, room) != 0) {
		g_free(serpent->room);
		serpent->room = g_strdup(room);
	}
	if (g_strcmp0(serpent->id, id) != 0) {
		g_free(serpent->id);
		serpent->id = g_strdup(id);
	}
	if (g_strcmp0(serpent->name, name) != 0) {
		g_free(serpent->name);
		serpent->name = g_strdup(name);
	}
	serpent->up = TRUE;
	serpent->x = x;
	serpent->z = z;
	serpent->max_health = MAX(max_health, 1u);
	serpent->health = MIN(health, serpent->max_health);
	serpent->phase = phase;
	serpent->heard_us = g_get_monotonic_time();
}

void
bc_realm_serpent_set_health(
	LfBigContent *self,
	guint         health,
	guint         max_health
){
	if (!self->realm_serpent.up)
		return;
	self->realm_serpent.max_health = MAX(max_health, 1u);
	self->realm_serpent.health = MIN(health, self->realm_serpent.max_health);
	self->realm_serpent.heard_us = g_get_monotonic_time();
}

void
bc_realm_serpent_clear(LfBigContent *self)
{
	g_clear_pointer(&self->realm_serpent.room, g_free);
	g_clear_pointer(&self->realm_serpent.id, g_free);
	g_clear_pointer(&self->realm_serpent.name, g_free);
	memset(&self->realm_serpent, 0, sizeof(self->realm_serpent));
}

const BcRealmSerpent *
bc_realm_serpent_get(LfBigContent *self)
{
	if (!self->realm_serpent.up || g_get_monotonic_time() - self->realm_serpent.heard_us > REALM_SERPENT_STALE_US)
		return NULL;
	return &self->realm_serpent;
}

gboolean
lf_big_content_get_realm_serpent(
	LfBigContent  *self,
	gchar        **out_room,
	gchar        **out_name,
	gdouble       *out_x,
	gdouble       *out_z,
	guint         *out_health,
	guint         *out_max_health
){
	const BcRealmSerpent *serpent;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	serpent = bc_realm_serpent_get(self);
	if (out_room != NULL)
		*out_room = serpent != NULL ? g_strdup(serpent->room) : NULL;
	if (out_name != NULL)
		*out_name = serpent != NULL ? g_strdup(serpent->name) : NULL;
	if (out_x != NULL)
		*out_x = serpent != NULL ? serpent->x : 0.0;
	if (out_z != NULL)
		*out_z = serpent != NULL ? serpent->z : 0.0;
	if (out_health != NULL)
		*out_health = serpent != NULL ? serpent->health : 0;
	if (out_max_health != NULL)
		*out_max_health = serpent != NULL ? serpent->max_health : 0;
	return serpent != NULL;
}

/* ------------------------------------------------------------------ */
/* Shared world quests: what counts                                   */

/* the world quest templates the realm's boards roll from (the built-in data on both sides) */
static GPtrArray *
world_quest_templates(void)
{
	static GPtrArray *parsed = NULL;

	if (g_once_init_enter(&parsed)) {
		g_autoptr(GError) error = NULL;
		GPtrArray *list;

		list = lf_world_quest_templates_parse(lf_world_quest_templates_builtin_text(), -1, NULL, &error);
		if (list == NULL) {
			g_warning("big content: the world quest templates: %s", error->message);
			list = g_ptr_array_new();
		}
		g_once_init_leave(&parsed, list);
	}
	return parsed;
}

const LfWorldQuestTemplate *
bc_world_quest_template_find(const gchar *id)
{
	GPtrArray *list;
	guint i;

	list = world_quest_templates();
	for (i = 0; id != NULL && i < list->len; i++) {
		const LfWorldQuestTemplate *template;

		template = (const LfWorldQuestTemplate *)g_ptr_array_index(list, i);
		if (g_strcmp0(template->id, id) == 0)
			return template;
	}
	return NULL;
}

gboolean
bc_world_quest_template_fits(
	const LfWorldQuestTemplate *template,
	gboolean                    kill,
	gint                        mobile,
	gint                        group,
	gint                        index
){
	gboolean fits;
	guint i;

	if (template == NULL)
		return FALSE;
	if (kill && (template->kind == LF_WORLD_QUEST_KIND_KILL || template->kind == LF_WORLD_QUEST_KIND_CLEAR_CAMP ||
	             template->kind == LF_WORLD_QUEST_KIND_DEFEND)) {
		/* a quest with no listed foes takes any; else the kill's mobile must be one of them */
		fits = template->foes->len == 0;
		for (i = 0; i < template->foes->len; i++)
			if (g_array_index(template->foes, gint, i) == mobile)
				fits = TRUE;
		return fits;
	}
	return !kill && template->kind == LF_WORLD_QUEST_KIND_GATHER && template->item_group >= 0 &&
	       template->item_group == group && template->item_index == index;
}

LfContentLedger *
lf_big_content_get_ledger(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	return self->ledger;
}

const gchar *
lf_big_content_get_last_announcement(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	return self->last_announcement;
}

/* ------------------------------------------------------------------ */
/* The effects on the formulas                                        */

static gint
effect_of(
	LfBigContent        *self,
	LfContentEffectKind  kind
){
	if (!lf_big_content_is_enabled(self))
		return 0;
	/* on a realm the realm's ledger is the character's */
	if (self->has_remote_effects)
		return (guint)kind < (guint)LF_CONTENT_EFFECT_COUNT ? self->remote_effects[kind] : 0;
	return lf_content_ledger_get_effect(self->ledger, kind);
}

void
lf_big_content_set_remote(
	LfBigContent            *self,
	LfBigContentRemoteFunc   func,
	gpointer                 user_data,
	GDestroyNotify           notify
){
	g_return_if_fail(LF_IS_BIG_CONTENT(self));

	if (self->remote_notify != NULL)
		self->remote_notify(self->remote_data);
	self->remote = func;
	self->remote_data = user_data;
	self->remote_notify = notify;
	/* leaving the realm gives the local ledger its effects back */
	if (func == NULL) {
		self->has_remote_effects = FALSE;
		sync_effect_hooks(self);
	}
}

void
lf_big_content_set_remote_effects(
	LfBigContent *self,
	const gint   *amounts
){
	guint i;

	g_return_if_fail(LF_IS_BIG_CONTENT(self));

	self->has_remote_effects = amounts != NULL;
	for (i = 0; i < (guint)LF_CONTENT_EFFECT_COUNT; i++)
		self->remote_effects[i] = amounts != NULL ? CLAMP(amounts[i], -100, 1000) : 0;
	sync_effect_hooks(self);
}

gboolean
lf_big_content_run_remote(
	LfBigContent *self,
	const gchar  *command
){
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(command != NULL, FALSE);

	return self->remote != NULL && self->remote(self, command, self->remote_data);
}

gboolean
lf_big_content_harpoon_action(LfBigContent *self)
{
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	if (!lf_big_content_is_enabled(self))
		return FALSE;
	if (lf_big_content_run_remote(self, "harpoon"))
		return TRUE;
	if (lf_big_content_harpoon(self, &error) > 0)
		return TRUE;
	if (error != NULL)
		bc_post(self, error->message);
	return FALSE;
}

/* @value more by @percent, never below zero */
static gint
percent_more(
	gint value,
	gint percent
){
	gdouble scaled;

	scaled = round((gdouble)value * (100.0 + (gdouble)percent) / 100.0);
	return (gint)CLAMP(scaled, 0.0, 2000000000.0);
}

static gboolean
on_to_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_TO_HIT);
	if (amount != 0 && lf_hook_event_get_boolean(event, "player", FALSE))
		lf_hook_event_set_int(event, "value", lf_hook_event_get_int(event, "value", 0) + amount);
	return FALSE;
}

/* the armour value added to a foe's chance: lower is better armour, so
 * the player's armour effect takes points off it */
static gboolean
on_armor(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_ARMOR);
	if (amount != 0 && lf_hook_event_get_boolean(event, "player", FALSE))
		lf_hook_event_set_int(event, "value", lf_hook_event_get_int(event, "value", 0) - amount);
	return FALSE;
}

static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_ATTACK_DAMAGE);
	if (amount != 0 && lf_hook_event_get_boolean(event, "player", FALSE))
		lf_hook_event_set_int(event, "value", percent_more(lf_hook_event_get_int(event, "value", 0), amount));
	return FALSE;
}

static gboolean
on_gold(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_GOLD);
	if (amount != 0)
		lf_hook_event_set_int(event, "value", percent_more(lf_hook_event_get_int(event, "value", 0), amount));
	return FALSE;
}

/* better prices: more gold when selling, less when buying */
static gboolean
on_price(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_PRICE);
	if (amount == 0)
		return FALSE;
	lf_hook_event_set_int(event, "value",
	                      percent_more(lf_hook_event_get_int(event, "value", 0),
	                                   lf_hook_event_get_boolean(event, "selling", FALSE) ? amount : -amount));
	return FALSE;
}

static gboolean
on_speed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_MOVE_SPEED);
	if (amount != 0)
		lf_hook_event_set_double(event, "value",
		                         lf_hook_event_get_double(event, "value", 0.0) * (1.0 + (gdouble)amount / 100.0));
	return FALSE;
}

static gboolean
on_cost(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_SPELL_COST);
	if (amount != 0 && lf_hook_event_get_boolean(event, "player", FALSE))
		lf_hook_event_set_int(event, "value",
		                      percent_more(lf_hook_event_get_int(event, "value", 0), -MIN(amount, 90)));
	return FALSE;
}

static gboolean
on_magnitude(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint amount;

	self = LF_BIG_CONTENT(user_data);
	amount = effect_of(self, LF_CONTENT_EFFECT_SPELL_MAGNITUDE);
	if (amount != 0 && lf_hook_event_get_boolean(event, "player", FALSE))
		lf_hook_event_set_int(event, "value", percent_more(lf_hook_event_get_int(event, "value", 0), amount));
	return FALSE;
}

/* a formula hook wanted only while its effect is on: the bus runs the
 * formulas' fast path when no handler is connected */
static void
want_effect_hook(
	LfBigContent        *self,
	guint                slot,
	LfHookPoint          point,
	LfHookFunc           func,
	LfContentEffectKind  kind
){
	gboolean wanted;

	wanted = self->hooks != NULL && effect_of(self, kind) != 0;
	if (wanted && self->hook_effects[slot] == 0)
		self->hook_effects[slot] = lf_hook_bus_connect_full(self->hooks, point, LF_BIG_CONTENT_OWNER, func,
		                                                    self, NULL, 50);
	else if (!wanted)
		clear_hook(self, &self->hook_effects[slot]);
}

static void
sync_effect_hooks(LfBigContent *self)
{
	want_effect_hook(self, BC_HOOK_TO_HIT, LF_HOOK_FORMULA_TO_HIT, on_to_hit, LF_CONTENT_EFFECT_TO_HIT);
	want_effect_hook(self, BC_HOOK_ARMOR, LF_HOOK_FORMULA_ARMOR, on_armor, LF_CONTENT_EFFECT_ARMOR);
	want_effect_hook(self, BC_HOOK_DAMAGE, LF_HOOK_FORMULA_ATTACK_DAMAGE, on_damage,
	                 LF_CONTENT_EFFECT_ATTACK_DAMAGE);
	want_effect_hook(self, BC_HOOK_GOLD, LF_HOOK_FORMULA_GOLD, on_gold, LF_CONTENT_EFFECT_GOLD);
	want_effect_hook(self, BC_HOOK_PRICE, LF_HOOK_FORMULA_PRICE, on_price, LF_CONTENT_EFFECT_PRICE);
	want_effect_hook(self, BC_HOOK_SPEED, LF_HOOK_FORMULA_MOVE_SPEED, on_speed, LF_CONTENT_EFFECT_MOVE_SPEED);
	want_effect_hook(self, BC_HOOK_COST, LF_HOOK_FORMULA_SPELL_COST, on_cost, LF_CONTENT_EFFECT_SPELL_COST);
	want_effect_hook(self, BC_HOOK_MAGNITUDE, LF_HOOK_FORMULA_SPELL_MAGNITUDE, on_magnitude,
	                 LF_CONTENT_EFFECT_SPELL_MAGNITUDE);
}

static void
on_ledger_changed(
	LfContentLedger *ledger,
	gpointer         user_data
){
	(void)ledger;
	sync_effect_hooks(LF_BIG_CONTENT(user_data));
}

static void
on_option_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	(void)config;
	(void)pspec;
	sync_effect_hooks(LF_BIG_CONTENT(user_data));
}

/* ------------------------------------------------------------------ */
/* Sigils, points and the Firmament                                   */

const gchar *
lf_big_content_give_sigil(
	LfBigContent  *self,
	const gchar   *set_id,
	guint64        seed,
	GError       **error
){
	g_autofree gchar *line = NULL;
	const LfSigilPiece *piece;
	const LfSigilSet *set;
	const gchar *id;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (!lf_big_content_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "big content is off (bigcontent.enabled)");
		return NULL;
	}
	id = lf_content_ledger_roll_sigil(self->ledger, set_id, seed);
	if (id == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sigil set \"%s\"", set_id != NULL ? set_id : "");
		return NULL;
	}
	if (!lf_content_ledger_add_sigil(self->ledger, id, 1, error))
		return NULL;
	set = NULL;
	piece = lf_content_catalogue_find_sigil_piece(self->catalogue, id, &set);
	line = g_strdup_printf(LF_TR("You find a sigil: %s (%s)."), piece->name, set->name);
	bc_post(self, line);
	bc_emit_event(self, "sigil", id, (gint)lf_content_ledger_get_sigil_count(self->ledger, id));
	return piece->id;
}

void
lf_big_content_add_points(
	LfBigContent *self,
	guint         points,
	const gchar  *reason
){
	g_autofree gchar *line = NULL;

	g_return_if_fail(LF_IS_BIG_CONTENT(self));

	if (points == 0 || !lf_big_content_is_enabled(self))
		return;
	lf_content_ledger_add_points(self->ledger, points);
	line = g_strdup_printf(LF_TR("The Firmament grants %u point(s) (%s)."), points,
	                       reason != NULL ? reason : "the realm's work");
	bc_post(self, line);
	bc_emit_event(self, "points", reason, (gint)points);
}

gboolean
lf_big_content_unlock(
	LfBigContent  *self,
	const gchar   *node_id,
	GError       **error
){
	g_autofree gchar *line = NULL;
	const LfFirmamentNode *node;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	if (!lf_big_content_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "big content is off (bigcontent.enabled)");
		return FALSE;
	}
	if (!lf_content_ledger_unlock_node(self->ledger, node_id, error))
		return FALSE;
	node = lf_content_catalogue_find_node(self->catalogue, node_id);
	line = g_strdup_printf(LF_TR("A star of the Firmament lights: %s."), node->name);
	bc_post(self, line);
	return TRUE;
}

gboolean
lf_big_content_respec(
	LfBigContent  *self,
	GError       **error
){
	g_autofree gchar *line = NULL;
	LfEntity *player;
	guint spent;
	gint price;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	if (!lf_big_content_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "big content is off (bigcontent.enabled)");
		return FALSE;
	}
	spent = lf_content_ledger_get_points_spent(self->ledger);
	price = bc_option_int(self, "bigcontent-respec-gold", LF_CONTENT_RESPEC_GOLD) * (gint)spent;
	player = bc_player(self);
	if (player != NULL && lf_entity_get_gold(player) < price) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "taking the stars back costs %d gold", price);
		return FALSE;
	}
	if (player != NULL && price > 0)
		lf_entity_set_gold(player, lf_entity_get_gold(player) - price);
	lf_content_ledger_respec(self->ledger);
	line = g_strdup_printf(LF_TR("The stars go dark: %u point(s) are yours to spend again."), spent);
	bc_post(self, line);
	return TRUE;
}

/* a Firmament point every bigcontent.points-per-levels levels */
static gboolean
on_level_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gint every;
	gint level;

	self = LF_BIG_CONTENT(user_data);
	every = bc_option_int(self, "bigcontent-points-per-levels", 5);
	level = lf_hook_event_get_int(event, "level", 0);
	if (lf_big_content_is_enabled(self) && every > 0 && level > 1 && level % every == 0)
		lf_big_content_add_points(self, 1, "a new level");
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* Rewards                                                            */

/* a weapon or armour piece of @tier at the player's level */
static gchar *
give_gear(
	LfBigContent *self,
	LfItemTier    tier,
	LfRandom     *random
){
	g_autoptr(LfItem) item = NULL;
	LfItemTemplateTable *templates;
	LfItemGroup group;
	LfEntity *player;
	LfGear *gear;
	gint count;
	gint level;

	player = bc_player(self);
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (player == NULL || templates == NULL)
		return NULL;
	group = lf_random_range(random, 0, 2) == 0 ? LF_ITEM_GROUP_WEAPONS : LF_ITEM_GROUP_ARMOR;
	count = (gint)lf_item_template_table_get_group_count(templates, group);
	if (count <= 0)
		return NULL;
	item = lf_item_new(templates, group, lf_random_range(random, 0, count), NULL);
	if (item == NULL)
		return NULL;
	level = MAX(1, lf_entity_get_level(player));
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL && lf_gear_is_eligible(gear, item))
		lf_gear_apply_tier(gear, item, tier, level, random);
	lf_item_collection_add(lf_entity_get_items(player), item);
	return lf_item_get_name(item);
}

guint
lf_big_content_give_reward(
	LfBigContent          *self,
	const LfContentReward *reward,
	gint                   level,
	guint                  party_size,
	const gchar           *source,
	guint64                seed,
	const gchar          **out_sigil
){
	g_autoptr(LfRandom) random = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *piece_name = NULL;
	LfGroupScale scale;
	LfEntity *player;
	gdouble gold;
	gint tier;
	guint bonus;
	gchar *name;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), 0);
	g_return_val_if_fail(reward != NULL, 0);

	if (out_sigil != NULL)
		*out_sigil = NULL;
	random = lf_random_new(seed);
	lf_group_scale_compute(party_size, level, &scale);
	player = bc_player(self);

	/* gold: a level's worth, and the group's loot scale */
	gold = floor((gdouble)reward->gold_per_level * (gdouble)MAX(level, 1) * scale.loot + 0.5);
	if (player != NULL && gold > 0.0)
		lf_entity_set_gold(player, lf_entity_get_gold(player) + (gint)gold);

	/* a gear piece of the reward's tier, a step or two higher for a big group */
	bonus = lf_group_scale_tier_bonus(party_size);
	tier = MIN(reward->tier + (gint)bonus, (gint)LF_ITEM_TIER_LEGENDARY);
	name = give_gear(self, (LfItemTier)tier, random);
	if (name != NULL) {
		g_free(piece_name);
		piece_name = name;
	}

	/* a sigil by chance */
	if (reward->sigil_set != NULL && lf_random_range(random, 0, 1000) < reward->sigil_chance) {
		const gchar *id;

		id = lf_big_content_give_sigil(self, reward->sigil_set, (guint64)lf_random_next_u32(random), NULL);
		if (out_sigil != NULL)
			*out_sigil = id;
	}

	/* the Firmament's share */
	if (reward->points > 0)
		lf_big_content_add_points(self, reward->points, source);

	line = g_strdup_printf(LF_TR("Reward: %d gold%s%s."), (gint)gold, piece_name != NULL ? ", " : "",
	                       piece_name != NULL ? piece_name : "");
	bc_post(self, line);
	if (source != NULL)
		lf_content_ledger_add_clear(self->ledger, source);
	return (guint)gold;
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

GVariant *
lf_big_content_save_state(LfBigContent *self)
{
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);

	g_variant_dict_init(&dict, NULL);
	{
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) ledger = lf_content_ledger_save_state(self->ledger);

		g_variant_dict_insert_value(&dict, "ledger", ledger);
	}
	g_variant_dict_insert(&dict, "next-run", "u", (guint32)self->next_run_serial);
	g_variant_dict_insert_value(&dict, "super", bc_super_save(self));
	g_variant_dict_insert_value(&dict, "elite", bc_elite_save(self));
	g_variant_dict_insert_value(&dict, "serpent", bc_serpent_save(self));
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

gboolean
lf_big_content_restore_state(
	LfBigContent  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(LfContentLedger) ledger = NULL;
	g_autoptr(GVariant) ledger_state = NULL;
	g_autoptr(GVariant) super_state = NULL;
	g_autoptr(GVariant) elite_state = NULL;
	g_autoptr(GVariant) serpent_state = NULL;
	g_autoptr(GPtrArray) elite_windows = NULL;
	g_autoptr(GPtrArray) serpent_windows = NULL;
	g_autoptr(LfSerpentFight) fight = NULL;
	BcSuperRun *run;
	BcEliteOpen *open;
	GVariantDict dict;
	guint32 next_run;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the state is not an a{sv}");
		return FALSE;
	}
	run = NULL;
	open = NULL;
	g_variant_dict_init(&dict, state);
	ledger_state = g_variant_dict_lookup_value(&dict, "ledger", G_VARIANT_TYPE_VARDICT);
	super_state = g_variant_dict_lookup_value(&dict, "super", G_VARIANT_TYPE_VARDICT);
	elite_state = g_variant_dict_lookup_value(&dict, "elite", G_VARIANT_TYPE_VARDICT);
	serpent_state = g_variant_dict_lookup_value(&dict, "serpent", G_VARIANT_TYPE_VARDICT);
	if (ledger_state == NULL || super_state == NULL || elite_state == NULL || serpent_state == NULL ||
	    !g_variant_dict_lookup(&dict, "next-run", "u", &next_run) || next_run == 0) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: a part of the state is missing");
		return FALSE;
	}
	g_variant_dict_clear(&dict);

	/* everything is staged before anything is taken */
	ledger = lf_content_ledger_new(self->catalogue);
	if (!lf_content_ledger_restore_state(ledger, ledger_state, error) ||
	    !bc_super_restore(self, super_state, &run, error))
		return FALSE;
	if (!bc_elite_restore(self, elite_state, &elite_windows, &open, error)) {
		bc_super_free_run(run);
		return FALSE;
	}
	if (!bc_serpent_restore(self, serpent_state, &serpent_windows, &fight, error)) {
		bc_super_free_run(run);
		bc_elite_free_open(open);
		return FALSE;
	}

	/* take it: the ledger's own object stays (its handlers are ours) */
	{
		g_autoptr(GVariant) taken = NULL;

		taken = lf_content_ledger_save_state(ledger);
		if (!lf_content_ledger_restore_state(self->ledger, taken, error)) {
			bc_super_free_run(run);
			bc_elite_free_open(open);
			return FALSE;
		}
	}
	bc_super_free_run(self->run);
	self->run = run;
	bc_elite_free_open(self->elite);
	self->elite = open;
	g_clear_pointer(&self->elite_windows, g_ptr_array_unref);
	self->elite_windows = g_steal_pointer(&elite_windows);
	g_clear_pointer(&self->serpent_windows, g_ptr_array_unref);
	self->serpent_windows = g_steal_pointer(&serpent_windows);
	g_clear_object(&self->serpent);
	self->serpent = g_steal_pointer(&fight);
	self->next_run_serial = next_run;
	self->harpoon_wait = 0.0;
	self->crew_charge = 0.0;
	sync_effect_hooks(self);
	return TRUE;
}

void
lf_big_content_reset(LfBigContent *self)
{
	g_return_if_fail(LF_IS_BIG_CONTENT(self));

	lf_content_ledger_reset(self->ledger);
	bc_super_reset(self);
	bc_elite_reset(self);
	bc_serpent_reset(self);
	self->next_run_serial = 1;
	g_clear_pointer(&self->last_announcement, g_free);
	sync_effect_hooks(self);
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_big_content_save_state(LF_BIG_CONTENT(user_data));
}

static gboolean section_loaded;

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfBigContent *self;

	(void)error;
	self = LF_BIG_CONTENT(user_data);
	section_loaded = TRUE;
	/* the mods' catalogue before the run, gates and serpent name their entries */
	(void)lf_big_content_refresh_catalogue(self, NULL);
	/* a broken section costs the big content, never the character */
	if (!lf_big_content_restore_state(self, state, &local)) {
		g_message("big content: save section skipped: %s", local->message);
		lf_big_content_reset(self);
	}
	return TRUE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	(void)lf_big_content_refresh_catalogue(LF_BIG_CONTENT(user_data), NULL);
	lf_big_content_reset(LF_BIG_CONTENT(user_data));
	return FALSE;
}

/* a save without the section is a character who never had any */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	if (!section_loaded)
		lf_big_content_reset(LF_BIG_CONTENT(user_data));
	section_loaded = FALSE;
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* The tick and the spawn and death hooks                             */

void
lf_big_content_update(
	LfBigContent *self,
	gdouble       delta
){
	g_return_if_fail(LF_IS_BIG_CONTENT(self));

	if (self->session == NULL || !lf_big_content_is_enabled(self))
		return;
	bc_elite_update(self);
	bc_super_update(self, delta);
	bc_serpent_update(self, delta);
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	gdouble delta;

	self = LF_BIG_CONTENT(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	lf_big_content_update(self, delta > 0.0 ? delta : 0.0);
	return FALSE;
}

static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;
	GObject *subject;

	self = LF_BIG_CONTENT(user_data);
	subject = (GObject *)lf_hook_event_get_subject(event);
	if (subject == NULL || !LF_IS_ENEMY(subject) || lf_hook_event_get_boolean(event, "restored", FALSE) ||
	    !lf_big_content_is_enabled(self))
		return FALSE;
	bc_super_on_spawned(self, LF_ENEMY(subject));
	bc_elite_on_spawned(self, LF_ENEMY(subject));
	return FALSE;
}

static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;

	self = LF_BIG_CONTENT(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)) || !lf_big_content_is_enabled(self))
		return FALSE;
	bc_super_on_died(self, (guint64)lf_hook_event_get_int(event, "load-id", 0));
	return FALSE;
}

static gboolean
on_gate_closed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfBigContent *self;

	self = LF_BIG_CONTENT(user_data);
	if (lf_big_content_is_enabled(self))
		bc_elite_on_gate_closed(self, event);
	return FALSE;
}

/* ------------------------------------------------------------------ */
/* /content                                                           */

static void
say(
	LfBigContent *self,
	const gchar  *format,
	...
) G_GNUC_PRINTF(2, 3);

static void
say(
	LfBigContent *self,
	const gchar  *format,
	...
){
	g_autofree gchar *text = NULL;
	va_list args;

	va_start(args, format);
	text = g_strdup_vprintf(format, args);
	va_end(args);
	bc_post(self, text);
}

static void
show_status(LfBigContent *self)
{
	g_autoptr(GPtrArray) sigils = NULL;
	g_autoptr(GPtrArray) attuned = NULL;
	const gchar *run;
	guint cleared;
	gint wing;

	sigils = lf_content_ledger_list_sigils(self->ledger);
	attuned = lf_content_ledger_list_attuned(self->ledger);
	say(self, LF_TR("Big content: %u kind(s) of sigil, %u attuned; the Firmament has %u free point(s) of %u."),
	    sigils->len, attuned->len,
	    lf_content_ledger_get_points_free(self->ledger), lf_content_ledger_get_points_earned(self->ledger));
	run = lf_big_content_get_super_run(self, &cleared, &wing);
	if (run != NULL)
		say(self, LF_TR("Super dungeon under way: %s, %u wing(s) cleared."), run, cleared);
	if (self->elite != NULL)
		say(self, LF_TR("An Elite Gate stands open (%s)."), self->elite->grade);
	if (self->serpent != NULL)
		say(self, LF_TR("%s is up: %u of %u health."), lf_serpent_fight_get_name(self->serpent),
		    lf_serpent_fight_get_health(self->serpent), lf_serpent_fight_get_max_health(self->serpent));
}

static void
show_sigils(LfBigContent *self)
{
	guint i;
	guint j;

	for (i = 0; i < lf_content_catalogue_get_sigil_set_count(self->catalogue); i++) {
		const LfSigilSet *set;

		set = lf_content_catalogue_get_sigil_set(self->catalogue, i);
		say(self, LF_TR("%s: %u of %u attuned."), set->name, lf_content_ledger_get_set_pieces(self->ledger, set->id),
		    set->pieces->len);
		for (j = 0; j < set->pieces->len; j++) {
			const LfSigilPiece *piece;
			guint count;

			piece = (const LfSigilPiece *)g_ptr_array_index(set->pieces, j);
			count = lf_content_ledger_get_sigil_count(self->ledger, piece->id);
			say(self, "  %s [%s] x%u%s", piece->id, piece->name, count,
			    lf_content_ledger_is_attuned(self->ledger, piece->id) ? " (attuned)" : "");
		}
	}
}

static void
show_firmament(LfBigContent *self)
{
	guint i;

	say(self, LF_TR("The Firmament: %u free point(s)."), lf_content_ledger_get_points_free(self->ledger));
	for (i = 0; i < lf_content_catalogue_get_node_count(self->catalogue); i++) {
		g_autofree gchar *effects = NULL;
		const LfFirmamentNode *node;
		GString *text;
		guint j;

		node = lf_content_catalogue_get_node(self->catalogue, i);
		text = g_string_new(NULL);
		for (j = 0; j < node->effects->len; j++) {
			g_autofree gchar *one = NULL;

			one = lf_content_effect_describe(&g_array_index(node->effects, LfContentEffect, j));
			g_string_append_printf(text, "%s%s", j > 0 ? ", " : "", one);
		}
		effects = g_string_free(text, FALSE);
		say(self, "  %s [%s] %u: %s%s", node->id, node->name, node->cost, effects,
		    lf_content_ledger_is_node_unlocked(self->ledger, node->id) ? " (lit)" : "");
	}
}

static void
show_dungeons(LfBigContent *self)
{
	guint i;

	for (i = 0; i < lf_content_catalogue_get_super_dungeon_count(self->catalogue); i++) {
		const LfSuperDungeonDef *def;
		gchar *key;

		def = lf_content_catalogue_get_super_dungeon(self->catalogue, i);
		key = g_strdup_printf("super:%s", def->id);
		say(self, LF_TR("%s [%s]: level %d, %u wing(s)%s."), def->name, def->id, def->min_level, def->wings->len,
		    lf_content_ledger_is_locked(self->ledger, key, bc_now(self)) ? LF_TR(", locked out") : "");
		g_free(key);
	}
}

static gboolean
cmd_content(
	LfMacroRunner  *runner,
	const gchar    *command,
	const gchar    *argument,
	gpointer        user_data,
	GError        **error
){
	g_auto(GStrv) words = NULL;
	g_autoptr(GError) refused = NULL;
	LfBigContent *self;
	const gchar *verb;
	const gchar *arg;
	gboolean ok;

	(void)runner;
	(void)command;
	(void)error;
	self = LF_BIG_CONTENT(user_data);
	/* playing on a realm: the realm answers */
	if (lf_big_content_is_enabled(self) &&
	    lf_big_content_run_remote(self, argument != NULL && *g_strstrip((gchar *)argument) != '\0' ? argument : "status"))
		return TRUE;
	words = g_strsplit_set(argument != NULL ? g_strstrip((gchar *)argument) : "", " \t", -1);
	verb = words[0] != NULL && *words[0] != '\0' ? words[0] : "status";
	arg = words[0] != NULL && words[1] != NULL ? words[1] : NULL;

	if (!lf_big_content_is_enabled(self)) {
		say(self, "%s", LF_TR("Big content is off (bigcontent.enabled)."));
		return TRUE;
	}
	ok = TRUE;
	if (g_ascii_strcasecmp(verb, "status") == 0) {
		show_status(self);
	} else if (g_ascii_strcasecmp(verb, "sigils") == 0) {
		show_sigils(self);
	} else if (g_ascii_strcasecmp(verb, "firmament") == 0) {
		show_firmament(self);
	} else if (g_ascii_strcasecmp(verb, "dungeons") == 0) {
		show_dungeons(self);
	} else if (g_ascii_strcasecmp(verb, "attune") == 0 && arg != NULL) {
		ok = lf_content_ledger_attune(self->ledger, arg, &refused);
		if (ok)
			say(self, LF_TR("Attuned %s."), arg);
	} else if (g_ascii_strcasecmp(verb, "unattune") == 0 && arg != NULL) {
		if (lf_content_ledger_unattune(self->ledger, arg))
			say(self, LF_TR("%s is no longer attuned."), arg);
		else
			say(self, LF_TR("%s is not attuned."), arg);
	} else if (g_ascii_strcasecmp(verb, "unlock") == 0 && arg != NULL) {
		ok = lf_big_content_unlock(self, arg, &refused);
	} else if (g_ascii_strcasecmp(verb, "refund") == 0 && arg != NULL) {
		ok = lf_content_ledger_refund_node(self->ledger, arg, &refused);
		if (ok)
			say(self, LF_TR("The star %s goes dark and its points are yours again."), arg);
	} else if (g_ascii_strcasecmp(verb, "respec") == 0) {
		ok = lf_big_content_respec(self, &refused);
	} else if (g_ascii_strcasecmp(verb, "enter") == 0 && arg != NULL) {
		ok = lf_big_content_enter_super(self, arg,
		                                words[2] != NULL ? (guint)g_ascii_strtoull(words[2], NULL, 10) : 0,
		                                &refused);
	} else if (g_ascii_strcasecmp(verb, "abandon") == 0) {
		if (lf_big_content_abandon_super(self))
			say(self, "%s", LF_TR("The run is abandoned."));
		else
			say(self, "%s", LF_TR("No run to abandon."));
	} else if (g_ascii_strcasecmp(verb, "elite") == 0 && arg != NULL) {
		ok = lf_big_content_open_elite_gate(self, arg, &refused);
	} else if (g_ascii_strcasecmp(verb, "serpent") == 0 && arg != NULL) {
		ok = lf_big_content_summon_serpent(self, arg, &refused);
	} else if (g_ascii_strcasecmp(verb, "harpoon") == 0) {
		ok = lf_big_content_harpoon(self, &refused) > 0 || refused == NULL;
	} else {
		say(self, "%s", LF_TR("/content [status|sigils|attune ID|unattune ID|firmament|unlock ID|refund ID|"
		                      "respec|dungeons|enter ID [WING]|abandon|elite GRADE|serpent ID|harpoon]"));
	}
	if (!ok && refused != NULL)
		bc_post(self, refused->message);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Attaching                                                          */

LfBigContent *
lf_big_content_attach(LfSession *session)
{
	LfBigContent *self;
	LfSaveGame *save;
	LfMacroRunner *runner;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_big_content_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfBigContent *)g_object_new(LF_TYPE_BIG_CONTENT, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->catalogue = lf_content_catalogue_ref(lf_content_catalogue_get_builtin());
	self->ledger = lf_content_ledger_new(self->catalogue);
	self->changed_id = g_signal_connect(self->ledger, "changed", G_CALLBACK(on_ledger_changed), self);
	g_object_set_data_full(G_OBJECT(session), BIG_CONTENT_KEY, self, g_object_unref);

	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_update = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, LF_BIG_CONTENT_OWNER,
		                                             on_post_update, self, NULL, 10);
		self->hook_new_game = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, LF_BIG_CONTENT_OWNER,
		                                               on_new_game, self, NULL, 0);
		self->hook_load = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, LF_BIG_CONTENT_OWNER, on_load,
		                                           self, NULL, 0);
		self->hook_level_up = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LEVEL_UP, LF_BIG_CONTENT_OWNER,
		                                               on_level_up, self, NULL, 0);
		/* after the gates' own scaling of a plane's Daedra (priority 0) */
		self->hook_spawned = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED, LF_BIG_CONTENT_OWNER,
		                                              on_spawned, self, NULL, 100);
		self->hook_died = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED, LF_BIG_CONTENT_OWNER,
		                                           on_died, self, NULL, 100);
		self->hook_gate_closed = lf_hook_bus_connect_full(self->hooks, LF_HOOK_GATE_CLOSED,
		                                                  LF_BIG_CONTENT_OWNER, on_gate_closed, self, NULL, 0);
	}
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->config_id = g_signal_connect(self->config, "notify", G_CALLBACK(on_option_changed), self);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_BIG_CONTENT_SAVE_SECTION, LF_SAVE_VERSION_BIG_CONTENT,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	runner = lf_macro_runner_get_for_session(session);
	if (runner != NULL) {
		g_autoptr(GError) error = NULL;

		if (!lf_macro_runner_register_command(runner, "content",
		                                      "/content [status|sigils|attune|unattune|firmament|unlock|refund|"
		                                      "respec|dungeons|enter|abandon|elite|serpent|harpoon]"
		                                      " - sigils, the Firmament and the big content (bigcontent.enabled)",
		                                      LF_BIG_CONTENT_OWNER, cmd_content, self, NULL, &error))
			g_debug("big content: no /content: %s", error->message);
	}
	/* the mods loaded so far overlay the catalogue (again at each new game and load) */
	(void)lf_big_content_refresh_catalogue(self, NULL);
	sync_effect_hooks(self);
	return self;
}
