/*
 * lf-little-events.c - small outdoor events, and one week in a city
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.5). Re-derived. Our events. A tick arms the clock, then
 * rolls once the gap has reached the 9 .. 14 hours it drew. The week
 * in one city is a second quest, gated by level, and it is not the
 * weather event.
 */

#include "librefall.h"

#define EVENTS_DATA_KEY "lf-little-events"
#define EVENTS_OWNER    "little-events"
#define EVENTS_TABLE    "little-events"
#define HOUR_SECONDS    (3600)
#define DAY_SECONDS     (86400)

typedef struct {
	const gchar *id;
	const gchar *title;
	const gchar *line;
} EventText;

static const EventText TEXTS[] = {
	{ "lostlane", "Lost in the Lane", "Fog has shut the lane. Walk someone back to their door." },
	{ "quietdrift", "The Quiet Drift", "Snow has stilled the square. Clear a path to the well." },
	{ "undereaves", "Under the Eaves", "Rain has driven the street under the eaves. Share a dry corner." },
	{ "greymarket", "A Grey Market", "Cloud has emptied the market. Help a stall pack up." },
	{ "opensquare", "The Open Square", "Sun has filled the square. Keep the crowd from a fight." },
	{ "weekinthecity", "A Week in the City", "One city shuts its lanes for a week." }
};

struct _LfLittleEvents {
	GObject    parent_instance;

	LfSession *session; /* weak */
	LfHookBus *hooks;   /* owned, nullable */
	gchar     *owner;
	gboolean   armed;
	gboolean   interval_set;
	gint       need_hours;
	guint64    last_seconds;
	gchar     *plague_city;
	guint64    plague_until;
};

G_DEFINE_FINAL_TYPE(LfLittleEvents, lf_little_events, G_TYPE_OBJECT)

static gboolean
option_on(LfLittleEvents *self)
{
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "quests-little-events", &on, NULL);
	return on;
}

static gboolean
settlement(gint place_type)
{
	return place_type == LF_LOCATION_TYPE_TOWN_CITY ||
	       place_type == LF_LOCATION_TYPE_TOWN_HAMLET ||
	       place_type == LF_LOCATION_TYPE_TOWN_VILLAGE;
}

static const EventText *
text_for(const gchar *id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(TEXTS); i++) {
		if (g_strcmp0(TEXTS[i].id, id) == 0)
			return &TEXTS[i];
	}
	return NULL;
}

static gchar *
table_text(
	const gchar *id,
	const gchar *field,
	const gchar *fallback
){
	g_autofree gchar *path = NULL;
	gchar *text;

	path = g_strdup_printf("%s/%s", id, field);
	text = lf_tables_lookup_string(lf_tables_get_default(), EVENTS_TABLE, path);
	if (text == NULL || text[0] == '\0') {
		g_free(text);
		return g_strdup(fallback);
	}
	return text;
}

static guint64
now_seconds(LfLittleEvents *self)
{
	LfWorldTime *clock;

	if (self->session == NULL)
		return 0;
	clock = lf_session_get_world_time(self->session);
	if (clock == NULL)
		return 0;
	return lf_world_time_to_seconds(clock);
}

static void
clear_plague(LfLittleEvents *self)
{
	g_clear_pointer(&self->plague_city, g_free);
	self->plague_until = 0;
}

static guint64
start_text(
	LfLittleEvents *self,
	const gchar    *id,
	const gchar    *extra,
	GError        **error
){
	g_autoptr(LfQuest) quest = NULL;
	g_autofree gchar *title = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *body = NULL;
	const gchar *lines[2];
	const EventText *text;
	LfQuestMachine *machine;

	text = text_for(id);
	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "little events: unknown event");
		return 0;
	}
	machine = self->session != NULL ? lf_session_get_quest_machine(self->session) : NULL;
	if (machine == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "little events: there is no quest machine");
		return 0;
	}
	if (lf_quest_machine_find_quest(machine, id) != 0)
		return lf_quest_machine_find_quest(machine, id);
	title = table_text(id, "title", text->title);
	line = table_text(id, "line", text->line);
	if (extra != NULL && extra[0] != '\0')
		body = g_strdup_printf("%s %s", line, extra);
	else
		body = g_steal_pointer(&line);
	lines[0] = body;
	lines[1] = NULL;
	quest = lf_quest_new(id, LF_QUEST_SOURCE_BUILDER);
	lf_quest_set_display_name(quest, title);
	lf_quest_add_message(quest, LF_QUEST_MSG_ID_QUEST_LOG_ENTRY, lines);
	if (lf_quest_add_task(quest, "startup", LF_QUEST_TASK_HEADLESS, -1, error) < 0)
		return 0;
	return lf_quest_machine_start_quest(machine, quest, error);
}

static gboolean
on_poll(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_little_events_poll(LF_LITTLE_EVENTS(user_data));
	return FALSE;
}

static void
lf_little_events_dispose(GObject *object)
{
	LfLittleEvents *self;

	self = LF_LITTLE_EVENTS(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_little_events_parent_class)->dispose(object);
}

static void
lf_little_events_finalize(GObject *object)
{
	LfLittleEvents *self;

	self = LF_LITTLE_EVENTS(object);
	g_free(self->owner);
	g_free(self->plague_city);
	G_OBJECT_CLASS(lf_little_events_parent_class)->finalize(object);
}

static void
lf_little_events_class_init(LfLittleEventsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_little_events_dispose;
	object_class->finalize = lf_little_events_finalize;
}

static void
lf_little_events_init(LfLittleEvents *self)
{
	(void)self;
}

LfLittleEvents *
lf_little_events_attach(LfSession *session)
{
	LfLittleEvents *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_little_events_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfLittleEvents *)g_object_new(LF_TYPE_LITTLE_EVENTS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), EVENTS_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", EVENTS_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                         on_poll, self, NULL, 0);
	}
	return self;
}

LfLittleEvents *
lf_little_events_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfLittleEvents *)g_object_get_data(G_OBJECT(session), EVENTS_DATA_KEY);
}

const gchar *
lf_little_events_decide(
	gint place_type,
	gint weather,
	gint gap_hours,
	gint interval_draw,
	gint chance_die
){
	gint need;

	if (!settlement(place_type))
		return NULL;
	if (interval_draw < 0)
		interval_draw = 0;
	if (interval_draw > LF_LITTLE_EVENTS_GAP_SPAN)
		interval_draw = LF_LITTLE_EVENTS_GAP_SPAN;
	need = LF_LITTLE_EVENTS_GAP_MIN + interval_draw;
	if (gap_hours < need)
		return NULL;
	if (chance_die != 1 && chance_die != 2)
		return NULL;
	switch ((LfWeatherType)weather) {
	case LF_WEATHER_TYPE_FOG:
		return "lostlane";
	case LF_WEATHER_TYPE_SNOW:
		return "quietdrift";
	case LF_WEATHER_TYPE_RAIN:
	case LF_WEATHER_TYPE_THUNDER:
		return "undereaves";
	case LF_WEATHER_TYPE_CLOUDY:
	case LF_WEATHER_TYPE_OVERCAST:
		return "greymarket";
	case LF_WEATHER_TYPE_SUNNY:
		return "opensquare";
	default:
		return NULL;
	}
}

gboolean
lf_little_events_apply(
	LfLittleEvents  *self,
	gint             place_type,
	gint             weather,
	gint             gap_hours,
	gint             interval_draw,
	gint             chance_die,
	GError         **error
){
	const gchar *id;

	g_return_val_if_fail(LF_IS_LITTLE_EVENTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self))
		return FALSE;
	id = lf_little_events_decide(place_type, weather, gap_hours, interval_draw, chance_die);
	if (id == NULL)
		return FALSE;
	return start_text(self, id, NULL, error) != 0;
}

static void
read_place(
	LfLittleEvents *self,
	gint           *place_type,
	gint           *weather,
	gint           *level
){
	LfWorld *world;
	LfLocation *location;
	const LfLocationSummary *summary;
	LfWeather *sky;
	LfEntity *player;

	*place_type = -1;
	*weather = LF_WEATHER_TYPE_SUNNY;
	*level = 1;
	if (self->session == NULL)
		return;
	world = lf_session_get_world(self->session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	summary = location != NULL ? lf_location_get_summary(location) : NULL;
	if (summary != NULL)
		*place_type = (gint)summary->location_type;
	sky = lf_session_get_weather(self->session);
	if (sky != NULL)
		*weather = (gint)lf_weather_get_weather(sky);
	player = LF_ENTITY(lf_session_get_player(self->session));
	if (player != NULL)
		*level = lf_entity_get_level(player);
}

gboolean
lf_little_events_poll(LfLittleEvents *self)
{
	LfRandom *random;
	guint64 now;
	gint gap;
	gint draw;
	gint die;
	gint place;
	gint weather;
	gint level;
	gboolean started;

	g_return_val_if_fail(LF_IS_LITTLE_EVENTS(self), FALSE);

	if (!option_on(self))
		return FALSE;
	now = now_seconds(self);
	if (!self->armed) {
		self->armed = TRUE;
		self->last_seconds = now;
		return FALSE;
	}
	if (now < self->last_seconds)
		self->last_seconds = now;
	gap = (gint)((now - self->last_seconds) / HOUR_SECONDS);
	if (gap < LF_LITTLE_EVENTS_GAP_MIN)
		return FALSE;
	random = lf_session_get_random(self->session);
	if (random == NULL)
		return FALSE;
	if (!self->interval_set) {
		draw = lf_random_range(random, 0, LF_LITTLE_EVENTS_GAP_SPAN + 1);
		self->need_hours = LF_LITTLE_EVENTS_GAP_MIN + draw;
		self->interval_set = TRUE;
	}
	if (gap < self->need_hours)
		return FALSE;
	die = lf_random_range_inclusive(random, 1, 3);
	draw = self->need_hours - LF_LITTLE_EVENTS_GAP_MIN;
	self->interval_set = FALSE;
	self->last_seconds = now;
	read_place(self, &place, &weather, &level);
	started = lf_little_events_apply(self, place, weather, gap, draw, die, NULL);
	/* the week is a second roll, only on a gap that already came due */
	if (self->plague_city == NULL && level >= LF_LITTLE_EVENTS_PLAGUE_LEVEL &&
	    settlement(place) && lf_random_range_inclusive(random, 1, 4) == 1) {
		const LfLocationSummary *summary;
		LfWorld *world;
		LfLocation *location;

		world = lf_session_get_world(self->session);
		location = world != NULL ? lf_world_get_location(world) : NULL;
		summary = location != NULL ? lf_location_get_summary(location) : NULL;
		if (summary != NULL && summary->name != NULL)
			lf_little_events_begin_plague(self, level, place, summary->name, NULL);
	}
	return started;
}

gboolean
lf_little_events_begin_plague(
	LfLittleEvents  *self,
	gint             level,
	gint             place_type,
	const gchar     *city,
	GError         **error
){
	g_autofree gchar *extra = NULL;
	guint64 now;

	g_return_val_if_fail(LF_IS_LITTLE_EVENTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!option_on(self))
		return FALSE;
	if (level < LF_LITTLE_EVENTS_PLAGUE_LEVEL || !settlement(place_type))
		return FALSE;
	if (city == NULL || city[0] == '\0')
		return FALSE;
	if (self->plague_city != NULL && lf_little_events_plague_days(self) > 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "little-events: one city is already shut");
		return FALSE;
	}
	clear_plague(self);
	extra = g_strdup_printf("The city is %s.", city);
	if (start_text(self, "weekinthecity", extra, error) == 0)
		return FALSE;
	now = now_seconds(self);
	self->plague_city = g_strdup(city);
	self->plague_until = now + (guint64)LF_LITTLE_EVENTS_PLAGUE_DAYS * DAY_SECONDS;
	return TRUE;
}

const gchar *
lf_little_events_plague_city(LfLittleEvents *self)
{
	g_return_val_if_fail(LF_IS_LITTLE_EVENTS(self), NULL);

	if (lf_little_events_plague_days(self) <= 0)
		return NULL;
	return self->plague_city;
}

gint
lf_little_events_plague_days(LfLittleEvents *self)
{
	guint64 now;
	guint64 left;

	g_return_val_if_fail(LF_IS_LITTLE_EVENTS(self), 0);

	if (self->plague_city == NULL)
		return 0;
	now = now_seconds(self);
	if (now >= self->plague_until) {
		clear_plague(self);
		return 0;
	}
	left = self->plague_until - now;
	return (gint)((left + DAY_SECONDS - 1) / DAY_SECONDS);
}
