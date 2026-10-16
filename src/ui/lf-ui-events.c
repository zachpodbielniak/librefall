/*
 * lf-ui-events.c - the typed UI event catalogue and the hook bridge
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One static table names every UI event, its typed fields, its source
 * and (for bridged events) its hook.  LfUiEventBridge walks the table
 * once at construction and connects one late, passive handler per
 * bridged hook; each handler copies the hook's fields into a UI
 * argument bag and fires the event on the manager.
 */

#include "librefall.h"
#include "ui/lf-ui-events.h"
#include "ui/lf-ui-private.h"
#include "hooks/lf-hook-event-private.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfUiEventSource, lf_ui_event_source,
	G_DEFINE_ENUM_VALUE(LF_UI_EVENT_SOURCE_BUILTIN, "builtin"),
	G_DEFINE_ENUM_VALUE(LF_UI_EVENT_SOURCE_HOOK, "hook"),
	G_DEFINE_ENUM_VALUE(LF_UI_EVENT_SOURCE_BRIDGE, "bridge"),
	G_DEFINE_ENUM_VALUE(LF_UI_EVENT_SOURCE_ADDON_HOST, "addon-host"))

/* no hook behind the event */
#define NO_HOOK (-1)

/* one catalogue row */
typedef struct {
	const gchar     *name;
	LfUiEventSource  source;
	gint             hook;          /* LfHookPoint or NO_HOOK */
	const gchar     *fields;        /* "name:type,..." */
	const gchar     *description;
} LfUiEventInfo;

/*
 * The catalogue.  Built-in rows describe what existing code fires (the
 * bridge never fires those, so nothing is delivered twice); hook rows
 * are bridged; bridge and addon-host rows are fired by this lane's
 * code.  docs/ui/events.org mirrors this table.
 */
static const LfUiEventInfo catalogue[] = {
	/* --- fired by the game, the HUD and the built-in windows --- */
	{ "PLAYER_ENTERING_WORLD", LF_UI_EVENT_SOURCE_BUILTIN, LF_HOOK_WORLD_READY,
	  "title:string,game:object,session:object",
	  "the first view of a run is ready (world-ready)" },
	{ "SPACE_CHANGED", LF_UI_EVENT_SOURCE_BUILTIN, LF_HOOK_SPACE_CHANGED,
	  "space:string,previous:string,location-name:string,region-name:string,map-x:int,"
	  "map-y:int,x:double,y:double,z:double,yaw:double",
	  "the world finished a transition (space-changed)" },
	{ "PLAYER_MESSAGE", LF_UI_EVENT_SOURCE_BUILTIN, NO_HOOK,
	  "text:string",
	  "a message reached the HUD message line" },
	{ "WINDOW_OPENED", LF_UI_EVENT_SOURCE_BUILTIN, NO_HOOK,
	  "window:string",
	  "a built-in window opened (LfUiWindowKind nick)" },
	{ "WINDOW_CLOSED", LF_UI_EVENT_SOURCE_BUILTIN, NO_HOOK,
	  "window:string",
	  "a built-in window closed (LfUiWindowKind nick)" },
	{ "LOOT_OPENED", LF_UI_EVENT_SOURCE_BUILTIN, NO_HOOK,
	  "container-load-id:string,container-name:string,kind:string",
	  "the loot window opened on a container" },
	{ "INVENTORY_CHANGED", LF_UI_EVENT_SOURCE_BUILTIN, LF_HOOK_INVENTORY_CHANGED,
	  "reason:string,load-id:string",
	  "an inventory changed while the built-in windows are installed" },
	{ "PLAYER_DEAD", LF_UI_EVENT_SOURCE_BUILTIN, NO_HOOK,
	  "killer-name:string,killer:object",
	  "the player died, before the death screen opens" },

	/* --- bridged hooks (LfUiEventBridge) --- */
	{ "NEW_GAME", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_NEW_GAME,
	  "map-x:int,map-y:int,space:string,location-name:string,region-name:string,"
	  "character-name:string,character-class:string,quick-character:bool,tutorial:bool",
	  "a new game put the player at the start (new-game)" },
	{ "CHARACTER_CREATED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_CHARACTER_CREATED,
	  "name:string,race:string,gender:string,class:string,reflexes:string,class-index:int,"
	  "custom-class:bool,player:object",
	  "character creation finished (character-created)" },
	{ "LOCATION_ENTERED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_LOCATION_ENTER,
	  "location-name:string,region-name:string,map-x:int,map-y:int",
	  "the player entered a location's area (location-enter)" },
	{ "LOCATION_LEFT", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_LOCATION_EXIT,
	  "location-name:string,region-name:string,map-x:int,map-y:int",
	  "the player left a location's map pixel (location-exit)" },
	{ "MAP_PIXEL_CHANGED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_MAP_PIXEL_CHANGED,
	  "map-x:int,map-y:int,climate:int,climate-name:string",
	  "the player crossed a world map pixel (map-pixel-changed)" },
	{ "TIME_OF_DAY_CHANGED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_TIME_OF_DAY,
	  "hour:int,day:int,month:int,year:int",
	  "the in-game hour changed (time-of-day)" },
	{ "WEATHER_CHANGED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_WEATHER_CHANGED,
	  "weather:string",
	  "the weather changed (weather-changed)" },
	{ "CAMERA_MODE_CHANGED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_CAMERA_MODE_CHANGED,
	  "mode:string,previous:string",
	  "the camera mode switched (camera-mode-changed)" },
	{ "DOOR_OPENED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_DOOR_OPENED,
	  "load-id:int,open:bool,lock-level:int,x:double,y:double,z:double",
	  "an action door finished opening or closing (door-opened)" },
	{ "ACTION_TRIGGERED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_ACTION_TRIGGERED,
	  "load-id:int,action:string,model-id:int,chain-index:int,magnitude:int,index:int,"
	  "x:double,y:double,z:double",
	  "one link of an RDB action chain ran (action-triggered)" },
	{ "ENTITY_SPAWNED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_ENTITY_SPAWNED,
	  "load-id:int,mobile-id:int,kind:string,name:string,x:double,y:double,z:double,"
	  "restored:bool",
	  "an entity joined the active space (entity-spawned)" },
	{ "ENTITY_DIED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_ENTITY_DIED,
	  "load-id:int,kind:string,name:string,mobile-id:int,killer-load-id:int,x:double,"
	  "y:double,z:double",
	  "an entity's health reached 0 (entity-died)" },
	{ "ITEM_PICKED_UP", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_ITEM_PICKED_UP,
	  "uid:int,template:int,group:string,group-index:int,name:string,count:int,"
	  "container-load-id:int",
	  "the player took an item (item-picked-up)" },
	{ "PLAYER_LEVEL_UP", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_LEVEL_UP,
	  "level:int,previous-level:int,health-gained:int",
	  "the player gained a level (level-up)" },
	{ "REST_ENDED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_REST_END,
	  "mode:string,reason:string,hours:int",
	  "a rest or loiter ended (rest-end)" },
	{ "GAME_SAVED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_SAVE_SLOT_WRITTEN,
	  "slot:string,kind:string,path:string,description:string",
	  "a save slot was written to disk (save-slot-written)" },
	{ "GAME_LOADED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_LOAD,
	  "slot:string,kind:string",
	  "a save slot was restored (load); save-handler fields come along" },
	{ "MUSIC_CHANGED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_MUSIC_CHANGED,
	  "playlist:string,song:string,environment:string",
	  "the song manager changed the music (music-changed)" },
	{ "VIDEO_STARTED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_VIDEO_STARTED,
	  "name:string,width:int,height:int,duration:double",
	  "a cinematic started (video-started)" },
	{ "VIDEO_FINISHED", LF_UI_EVENT_SOURCE_HOOK, LF_HOOK_VIDEO_FINISHED,
	  "name:string,skipped:bool,position:double",
	  "a cinematic ended or was skipped (video-finished)" },

	/* --- computed by the bridge --- */
	{ LF_UI_EVENT_PLAYER_VITALS_CHANGED, LF_UI_EVENT_SOURCE_BRIDGE, NO_HOOK,
	  "health:int,max-health:int,fatigue:int,max-fatigue:int,magicka:int,max-magicka:int",
	  "the player's health, fatigue or magicka changed" },
	{ LF_UI_EVENT_PLAYER_GOLD_CHANGED, LF_UI_EVENT_SOURCE_BRIDGE, NO_HOOK,
	  "gold:int,previous:int",
	  "the player's gold changed" },

	/* --- the addon host --- */
	{ LF_UI_EVENT_ADDON_LOADED, LF_UI_EVENT_SOURCE_ADDON_HOST, NO_HOOK,
	  "addon:string",
	  "an addon finished loading (scripts ran, frames exist)" },
	{ LF_UI_EVENT_ADDON_UNLOADED, LF_UI_EVENT_SOURCE_ADDON_HOST, NO_HOOK,
	  "addon:string",
	  "an addon is about to unload" },
	{ LF_UI_EVENT_SAVED_VARIABLES_LOADED, LF_UI_EVENT_SOURCE_ADDON_HOST, NO_HOOK,
	  "scope:string",
	  "a save game restored the character saved variables" }
};

/* the row of @event, or NULL */
static const LfUiEventInfo *
find_info(const gchar *event)
{
	guint i;

	if (event == NULL)
		return NULL;
	for (i = 0; i < G_N_ELEMENTS(catalogue); i++) {
		if (g_strcmp0(catalogue[i].name, event) == 0)
			return &catalogue[i];
	}
	return NULL;
}

gchar **
lf_ui_events_list(void)
{
	gchar **names;
	guint i;

	names = g_new0(gchar *, G_N_ELEMENTS(catalogue) + 1);
	for (i = 0; i < G_N_ELEMENTS(catalogue); i++)
		names[i] = g_strdup(catalogue[i].name);
	return names;
}

gboolean
lf_ui_events_is_known(const gchar *event)
{
	return find_info(event) != NULL;
}

LfUiEventSource
lf_ui_events_get_source(const gchar *event)
{
	const LfUiEventInfo *info;

	info = find_info(event);
	return info != NULL ? info->source : LF_UI_EVENT_SOURCE_BUILTIN;
}

const gchar *
lf_ui_events_get_fields(const gchar *event)
{
	const LfUiEventInfo *info;

	info = find_info(event);
	return info != NULL ? info->fields : NULL;
}

const gchar *
lf_ui_events_get_description(const gchar *event)
{
	const LfUiEventInfo *info;

	info = find_info(event);
	return info != NULL ? info->description : NULL;
}

gboolean
lf_ui_events_get_hook(
	const gchar *event,
	LfHookPoint *out_point
){
	const LfUiEventInfo *info;

	info = find_info(event);
	if (info == NULL || info->hook == NO_HOOK)
		return FALSE;
	if (out_point != NULL)
		*out_point = (LfHookPoint)info->hook;
	return TRUE;
}

const gchar *
lf_ui_events_for_hook(LfHookPoint point)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(catalogue); i++) {
		if (catalogue[i].hook == (gint)point)
			return catalogue[i].name;
	}
	return NULL;
}

/*
 * field_type:
 * The declared type of @field in @fields ("a:string,b:int"), or NULL
 * when the event does not list it.  Writes into @buffer.
 */
static const gchar *
field_type(
	const gchar *fields,
	const gchar *field,
	gchar       *buffer,
	gsize        size
){
	g_auto(GStrv) pairs = NULL;
	guint i;

	pairs = g_strsplit(fields, ",", -1);
	for (i = 0; pairs[i] != NULL; i++) {
		const gchar *colon;

		colon = strchr(pairs[i], ':');
		if (colon == NULL)
			continue;
		if (strlen(field) == (gsize)(colon - pairs[i]) &&
		    strncmp(pairs[i], field, (gsize)(colon - pairs[i])) == 0) {
			g_strlcpy(buffer, colon + 1, size);
			return buffer;
		}
	}
	return NULL;
}

/* TRUE when @value holds the catalogue type @type */
static gboolean
value_has_type(
	const GValue *value,
	const gchar  *type
){
	if (g_strcmp0(type, "string") == 0)
		return G_VALUE_HOLDS_STRING(value);
	if (g_strcmp0(type, "int") == 0)
		return G_VALUE_HOLDS_INT64(value);
	if (g_strcmp0(type, "double") == 0)
		return G_VALUE_HOLDS_DOUBLE(value) || G_VALUE_HOLDS_INT64(value);
	if (g_strcmp0(type, "bool") == 0)
		return G_VALUE_HOLDS_BOOLEAN(value);
	if (g_strcmp0(type, "object") == 0)
		return G_VALUE_HOLDS_OBJECT(value);
	return FALSE;
}

/*
 * lf_ui_events_validate:
 * Unknown events pass (they are an addon's own); for catalogued ones
 * each field of the bag must be declared and typed as declared.  Ints
 * are accepted where doubles are declared (scripts often pass whole
 * numbers).
 */
gboolean
lf_ui_events_validate(
	const gchar  *event,
	LfHookEvent  *args,
	GError      **error
){
	const LfUiEventInfo *info;
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_val_if_fail(event != NULL, FALSE);
	g_return_val_if_fail(args == NULL || LF_IS_HOOK_EVENT(args), FALSE);

	info = find_info(event);
	if (info == NULL || args == NULL)
		return TRUE;
	names = lf_hook_event_list_fields(args);
	for (i = 0; names[i] != NULL; i++) {
		const GValue *value;
		const gchar *type;
		gchar buffer[16];

		if (g_strcmp0(names[i], "event") == 0)
			continue;
		type = field_type(info->fields, names[i], buffer, sizeof(buffer));
		if (type == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "UI event %s has no field '%s' (fields: %s)", event, names[i],
			            info->fields[0] != '\0' ? info->fields : "none");
			return FALSE;
		}
		value = lf_hook_event_peek_field(args, names[i]);
		if (value == NULL || !value_has_type(value, type)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "UI event %s: field '%s' must be a %s", event, names[i], type);
			return FALSE;
		}
	}
	return TRUE;
}

/* =========================================================================
 * LfUiEventBridge
 * ========================================================================= */

struct _LfUiEventBridge {
	GObject       parent_instance;

	LfUiManager  *ui;          /* weak pointer: the manager outlives us in practice */
	LfHookBus    *hooks;       /* owned */
	LfSession    *session;     /* weak pointer */
	GArray       *handler_ids; /* guint, every hook connection */
	guint         fired;

	/* the last polled player state */
	gboolean      polled;
	gint          vitals[6];   /* health, max, fatigue, max, magicka, max */
	gint          gold;
};

G_DEFINE_FINAL_TYPE(LfUiEventBridge, lf_ui_event_bridge, G_TYPE_OBJECT)

/* one bridged hook: the bridge (unowned, the bridge disconnects first) and the row */
typedef struct {
	LfUiEventBridge     *bridge;
	const LfUiEventInfo *info;
} BridgeHandler;

/*
 * on_hook:
 * Copies the hook's fields into a UI bag and fires the row's event.
 * Never consumes or votes; transform hooks are not bridged.
 */
static gboolean
on_hook(
	LfHookEvent *event,
	gpointer     user_data
){
	BridgeHandler *handler;
	g_autoptr(LfHookEvent) args = NULL;

	handler = (BridgeHandler *)user_data;
	if (handler->bridge->ui == NULL)
		return FALSE;
	args = lf_ui_args_new();
	lf_ui_args_copy_fields(args, event);
	lf_ui_manager_fire_event(handler->bridge->ui, handler->info->name, args);
	handler->bridge->fired++;
	return FALSE;
}

/* post-update: poll the player once per tick */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_ui_event_bridge_poll(LF_UI_EVENT_BRIDGE(user_data));
	return FALSE;
}

static void
lf_ui_event_bridge_dispose(GObject *object)
{
	LfUiEventBridge *self;
	guint i;

	self = LF_UI_EVENT_BRIDGE(object);
	if (self->hooks != NULL && self->handler_ids != NULL) {
		for (i = 0; i < self->handler_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->handler_ids, guint, i));
		g_array_set_size(self->handler_ids, 0);
	}
	if (self->ui != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->ui), (gpointer *)&self->ui);
		self->ui = NULL;
	}
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_ui_event_bridge_parent_class)->dispose(object);
}

static void
lf_ui_event_bridge_finalize(GObject *object)
{
	LfUiEventBridge *self;

	self = LF_UI_EVENT_BRIDGE(object);
	g_clear_pointer(&self->handler_ids, g_array_unref);

	G_OBJECT_CLASS(lf_ui_event_bridge_parent_class)->finalize(object);
}

static void
lf_ui_event_bridge_class_init(LfUiEventBridgeClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_ui_event_bridge_dispose;
	object_class->finalize = lf_ui_event_bridge_finalize;
}

static void
lf_ui_event_bridge_init(LfUiEventBridge *self)
{
	self->handler_ids = g_array_new(FALSE, FALSE, sizeof(guint));
}

/*
 * lf_ui_event_bridge_new:
 * One handler per hook row (owner "ui-event-bridge"), at the late
 * priority so the bridge reports what earlier handlers left; the
 * post-update poller is connected once.
 */
LfUiEventBridge *
lf_ui_event_bridge_new(
	LfUiManager *ui,
	LfHookBus   *hooks
){
	LfUiEventBridge *self;
	guint id;
	guint i;

	g_return_val_if_fail(LF_IS_UI_MANAGER(ui), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfUiEventBridge *)g_object_new(LF_TYPE_UI_EVENT_BRIDGE, NULL);
	self->ui = ui;
	g_object_add_weak_pointer(G_OBJECT(ui), (gpointer *)&self->ui);
	self->hooks = (LfHookBus *)g_object_ref(hooks);

	for (i = 0; i < G_N_ELEMENTS(catalogue); i++) {
		BridgeHandler *handler;

		if (catalogue[i].source != LF_UI_EVENT_SOURCE_HOOK)
			continue;
		handler = g_new0(BridgeHandler, 1);
		handler->bridge = self;
		handler->info = &catalogue[i];
		id = lf_hook_bus_connect_full(hooks, (LfHookPoint)catalogue[i].hook, "ui-event-bridge",
		                              on_hook, handler, g_free, LF_HOOK_PRIORITY_LATE);
		g_array_append_val(self->handler_ids, id);
	}
	id = lf_hook_bus_connect_full(hooks, LF_HOOK_POST_UPDATE, "ui-event-bridge",
	                              on_post_update, self, NULL, LF_HOOK_PRIORITY_LATE);
	g_array_append_val(self->handler_ids, id);
	return self;
}

void
lf_ui_event_bridge_set_session(
	LfUiEventBridge *self,
	LfSession       *session
){
	g_return_if_fail(LF_IS_UI_EVENT_BRIDGE(self));
	g_return_if_fail(session == NULL || LF_IS_SESSION(session));

	if (self->session == session)
		return;
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = session;
	if (session != NULL)
		g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	self->polled = FALSE;
}

/*
 * lf_ui_event_bridge_poll:
 * The first poll (per session or player) only records; later polls
 * fire one event per kind of change with the new values.
 */
guint
lf_ui_event_bridge_poll(LfUiEventBridge *self)
{
	LfPlayer *player;
	LfEntity *entity;
	gint now[6];
	gint gold;
	guint fired;
	guint i;
	gboolean vitals_changed;

	g_return_val_if_fail(LF_IS_UI_EVENT_BRIDGE(self), 0);

	if (self->session == NULL || self->ui == NULL)
		return 0;
	player = lf_session_get_player(self->session);
	if (player == NULL)
		return 0;
	entity = LF_ENTITY(player);
	now[0] = lf_entity_get_health(entity);
	now[1] = lf_entity_get_max_health(entity);
	now[2] = lf_entity_get_fatigue(entity);
	now[3] = lf_entity_get_max_fatigue(entity);
	now[4] = lf_entity_get_magicka(entity);
	now[5] = lf_entity_get_max_magicka(entity);
	gold = lf_entity_get_gold(entity);

	if (!self->polled) {
		memcpy(self->vitals, now, sizeof(now));
		self->gold = gold;
		self->polled = TRUE;
		return 0;
	}

	fired = 0;
	vitals_changed = FALSE;
	for (i = 0; i < G_N_ELEMENTS(now); i++) {
		if (now[i] != self->vitals[i])
			vitals_changed = TRUE;
	}
	if (vitals_changed) {
		g_autoptr(LfHookEvent) args = NULL;

		args = lf_ui_args_new();
		lf_hook_event_set_int(args, "health", now[0]);
		lf_hook_event_set_int(args, "max-health", now[1]);
		lf_hook_event_set_int(args, "fatigue", now[2]);
		lf_hook_event_set_int(args, "max-fatigue", now[3]);
		lf_hook_event_set_int(args, "magicka", now[4]);
		lf_hook_event_set_int(args, "max-magicka", now[5]);
		memcpy(self->vitals, now, sizeof(now));
		lf_ui_manager_fire_event(self->ui, LF_UI_EVENT_PLAYER_VITALS_CHANGED, args);
		fired++;
	}
	if (gold != self->gold) {
		g_autoptr(LfHookEvent) args = NULL;

		args = lf_ui_args_new();
		lf_hook_event_set_int(args, "gold", gold);
		lf_hook_event_set_int(args, "previous", self->gold);
		self->gold = gold;
		lf_ui_manager_fire_event(self->ui, LF_UI_EVENT_PLAYER_GOLD_CHANGED, args);
		fired++;
	}
	self->fired += fired;
	return fired;
}

guint
lf_ui_event_bridge_get_fired_count(LfUiEventBridge *self)
{
	g_return_val_if_fail(LF_IS_UI_EVENT_BRIDGE(self), 0);

	return self->fired;
}
