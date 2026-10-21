/*
 * lf-quest-certify.c - the certification harness: drive and watch quests
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M7 contract (U7.0): #LfQuestRecorder.  U7.2 (m7-certify): the actions
 * lf_quest_certify_goto(), _meet(), _defeat(), _take() and _describe(),
 * which do what the player would do at a quest step through the game's
 * own paths: fast travel (#LfTravel) and the world's doors
 * (lf_world_enter_building(), lf_world_enter_dungeon()), the quest
 * world's placement of persons, items and foes
 * (lf_quest_session_world_update()), a click on a person through the
 * NPC manager (%LF_HOOK_NPC_CLICKED), the damage path
 * (lf_entity_damage(): %LF_HOOK_DAMAGE, %LF_HOOK_ENTITY_DIED; a deferred
 * corpse is finished by the enemy's own update) and the
 * loot window's take (lf_loot_system_take()).  They read the quest
 * world's records (placements, persons, remembered items) through
 * quest/lf-quest-session-world-private.h and never set a quest task.
 * See docs/testing/certification.org.
 */

#include "librefall.h"
#include "quest/lf-quest-session-world-private.h"

#include <math.h>
#include <string.h>

/* the hook owner of the recorder's handlers */
#define RECORDER_OWNER "quest-recorder"

/* the recorder's hooks, in connection order */
static const LfHookPoint recorder_points[] = {
	LF_HOOK_QUEST_STARTED,
	LF_HOOK_QUEST_ENDED,
	LF_HOOK_QUEST_TASK_SET,
	LF_HOOK_QUEST_MESSAGE,
	LF_HOOK_QUEST_VIDEO,
	LF_HOOK_GAME_COMPLETED
};

struct _LfQuestRecorder {
	GObject     parent_instance;

	LfHookBus  *hooks;     /* owned */
	guint       handlers[G_N_ELEMENTS(recorder_points)];
	GPtrArray  *lines;     /* gchar * */
};

G_DEFINE_FINAL_TYPE(LfQuestRecorder, lf_quest_recorder, G_TYPE_OBJECT)

static void
lf_quest_recorder_dispose(GObject *object)
{
	LfQuestRecorder *self;
	guint i;

	self = LF_QUEST_RECORDER(object);
	for (i = 0; i < G_N_ELEMENTS(self->handlers); i++) {
		if (self->hooks != NULL && self->handlers[i] != 0)
			lf_hook_bus_disconnect(self->hooks, self->handlers[i]);
		self->handlers[i] = 0;
	}
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_quest_recorder_parent_class)->dispose(object);
}

static void
lf_quest_recorder_finalize(GObject *object)
{
	LfQuestRecorder *self;

	self = LF_QUEST_RECORDER(object);
	g_clear_pointer(&self->lines, g_ptr_array_unref);

	G_OBJECT_CLASS(lf_quest_recorder_parent_class)->finalize(object);
}

static void
lf_quest_recorder_class_init(LfQuestRecorderClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_quest_recorder_dispose;
	object_class->finalize = lf_quest_recorder_finalize;
}

static void
lf_quest_recorder_init(LfQuestRecorder *self)
{
	self->lines = g_ptr_array_new_with_free_func(g_free);
}

/* a string field or "" */
static const gchar *
field(
	LfHookEvent *event,
	const gchar *key
){
	const gchar *value;

	value = lf_hook_event_get_string(event, key);
	return value != NULL ? value : "";
}

/*
 * on_event:
 * One line per event; never consumes (FALSE), so a consumable
 * quest-video reaches the handlers after it.
 */
static gboolean
on_event(
	LfHookEvent *event,
	gpointer     user_data
){
	LfQuestRecorder *self;
	gchar *line;

	self = LF_QUEST_RECORDER(user_data);
	line = NULL;
	switch (lf_hook_event_get_point(event)) {
	case LF_HOOK_QUEST_STARTED:
		line = g_strdup_printf("started:%s:%" G_GINT64_FORMAT, field(event, "quest"),
		                       lf_hook_event_get_int(event, "uid", 0));
		break;
	case LF_HOOK_QUEST_ENDED:
		line = g_strdup_printf("ended:%s:%d", field(event, "quest"),
		                       lf_hook_event_get_boolean(event, "success", FALSE) ? 1 : 0);
		break;
	case LF_HOOK_QUEST_TASK_SET:
		line = g_strdup_printf("task:%s:%s:%d", field(event, "quest"), field(event, "task"),
		                       lf_hook_event_get_boolean(event, "set", FALSE) ? 1 : 0);
		break;
	case LF_HOOK_QUEST_MESSAGE:
		line = g_strdup_printf("message:%s:%" G_GINT64_FORMAT, field(event, "quest"),
		                       lf_hook_event_get_int(event, "message", -1));
		break;
	case LF_HOOK_QUEST_VIDEO:
		line = g_strdup_printf("video:%s:%s", field(event, "quest"), field(event, "video"));
		break;
	case LF_HOOK_GAME_COMPLETED:
		line = g_strdup_printf("completed:%s", field(event, "ending"));
		break;
	default:
		break;
	}
	if (line != NULL)
		g_ptr_array_add(self->lines, line);
	return FALSE;
}

LfQuestRecorder *
lf_quest_recorder_new(LfHookBus *hooks)
{
	LfQuestRecorder *self;
	guint i;

	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfQuestRecorder *)g_object_new(LF_TYPE_QUEST_RECORDER, NULL);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	/* early (low priority value): a consuming quest-video handler later
	 * in the order must not hide the request from the log */
	for (i = 0; i < G_N_ELEMENTS(recorder_points); i++)
		self->handlers[i] = lf_hook_bus_connect_full(hooks, recorder_points[i], RECORDER_OWNER,
		                                             on_event, self, NULL, -1000);
	return self;
}

/* TRUE when a line starts with @prefix (quest NULL: any quest) */
static gboolean
has_line(
	LfQuestRecorder *self,
	const gchar     *kind,
	const gchar     *quest,
	const gchar     *rest
){
	guint i;

	for (i = 0; i < self->lines->len; i++) {
		const gchar *line;
		gchar **parts;
		gboolean match;

		line = (const gchar *)g_ptr_array_index(self->lines, i);
		parts = g_strsplit(line, ":", 3);
		match = g_strv_length(parts) == 3 && g_strcmp0(parts[0], kind) == 0 &&
		        (quest == NULL || g_ascii_strcasecmp(parts[1], quest) == 0) &&
		        (rest == NULL || g_str_has_prefix(parts[2], rest));
		g_strfreev(parts);
		if (match)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_quest_recorder_has_message(
	LfQuestRecorder *self,
	const gchar     *quest,
	gint             message
){
	g_autofree gchar *id = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);

	/* exact id match: "message:Q:101" must not answer 10 */
	id = g_strdup_printf("%d", message);
	for (i = 0; i < self->lines->len; i++) {
		const gchar *line;
		gchar **parts;
		gboolean match;

		line = (const gchar *)g_ptr_array_index(self->lines, i);
		parts = g_strsplit(line, ":", 3);
		match = g_strv_length(parts) == 3 && g_strcmp0(parts[0], "message") == 0 &&
		        (quest == NULL || g_ascii_strcasecmp(parts[1], quest) == 0) &&
		        g_strcmp0(parts[2], id) == 0;
		g_strfreev(parts);
		if (match)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_quest_recorder_has_task(
	LfQuestRecorder *self,
	const gchar     *quest,
	const gchar     *task
){
	g_autofree gchar *rest = NULL;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);
	g_return_val_if_fail(task != NULL, FALSE);

	rest = g_strdup_printf("%s:1", task);
	return has_line(self, "task", quest, rest);
}

gboolean
lf_quest_recorder_has_ended(
	LfQuestRecorder *self,
	const gchar     *quest,
	gboolean        *success
){
	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), FALSE);
	g_return_val_if_fail(quest != NULL, FALSE);

	if (has_line(self, "ended", quest, "1")) {
		if (success != NULL)
			*success = TRUE;
		return TRUE;
	}
	if (has_line(self, "ended", quest, "0")) {
		if (success != NULL)
			*success = FALSE;
		return TRUE;
	}
	return FALSE;
}

gchar *
lf_quest_recorder_get_log(LfQuestRecorder *self)
{
	GString *log;
	guint i;

	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), NULL);

	log = g_string_new(NULL);
	for (i = 0; i < self->lines->len; i++) {
		if (i > 0)
			g_string_append_c(log, '\n');
		g_string_append(log, (const gchar *)g_ptr_array_index(self->lines, i));
	}
	return g_string_free(log, FALSE);
}

guint
lf_quest_recorder_get_line_count(LfQuestRecorder *self)
{
	g_return_val_if_fail(LF_IS_QUEST_RECORDER(self), 0);

	return self->lines->len;
}

void
lf_quest_recorder_clear(LfQuestRecorder *self)
{
	g_return_if_fail(LF_IS_QUEST_RECORDER(self));

	g_ptr_array_set_size(self->lines, 0);
}

/* --- acting for the player (U7.2) --- */

/* how far the player stands from a person, an enemy or a container (engine units, in reach) */
#define STAND_DISTANCE (1.2f)
/* how far above the target's feet its centre is (the aim of the click) */
#define TARGET_CENTER (0.9f)
/* how far below a stand point the floor is looked for */
#define STAND_PROBE_DROP (8.0f)
/* the most hits defeat() deals one enemy before it gives up */
#define DEFEAT_MAX_HITS (64)

/*
 * Run:
 * One quest run and, for the actions, one of its resources: what every
 * certification action looks up first.
 */
typedef struct {
	LfSession             *session;
	LfQuestMachine        *machine;
	LfQuestSessionWorld   *world;
	LfQuest               *quest;
	guint64                uid;
	guint                  resource;
	const LfQuestResource *r;
} Run;

/* a kind's nick for messages */
static const gchar *
kind_nick(LfQuestResourceKind kind)
{
	const gchar *nick;

	nick = lf_enum_to_nick(LF_TYPE_QUEST_RESOURCE_KIND, (gint)kind);
	return nick != NULL ? nick : "resource";
}

/*
 * find_run:
 * The running quest @uid and its resource @symbol of @kind (symbol
 * NULL: the run only).  LF_ERROR_NOT_FOUND for a session without
 * quests, a run that is not active, an unknown symbol or one of another
 * kind; LF_ERROR_NOT_ALLOWED while the player is dead.
 */
static gboolean
find_run(
	LfSession            *session,
	guint64               uid,
	const gchar          *symbol,
	LfQuestResourceKind   kind,
	Run                  *run,
	GError              **error
){
	gint index;

	memset(run, 0, sizeof(*run));
	run->session = session;
	run->uid = uid;
	run->machine = lf_session_get_quest_machine(session);
	run->world = lf_session_get_quest_world(session);
	if (run->machine == NULL || run->world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: the session runs no quests");
		return FALSE;
	}
	run->quest = lf_quest_machine_get_quest(run->machine, uid);
	if (run->quest == NULL ||
	    lf_quest_machine_get_status(run->machine, uid) != LF_QUEST_STATUS_ACTIVE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "certify: no running quest with uid %" G_GUINT64_FORMAT, uid);
		return FALSE;
	}
	if (lf_session_is_player_dead(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "certify: the player is dead and cannot act");
		return FALSE;
	}
	if (symbol == NULL)
		return TRUE;
	index = lf_quest_find_resource(run->quest, symbol);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: %s has no resource %s",
		            lf_quest_get_name(run->quest), symbol);
		return FALSE;
	}
	run->resource = (guint)index;
	run->r = lf_quest_get_resource(run->quest, run->resource);
	if (run->r->kind != kind) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: %s of %s is a %s, not a %s",
		            symbol, lf_quest_get_name(run->quest), kind_nick(run->r->kind),
		            kind_nick(kind));
		return FALSE;
	}
	return TRUE;
}

/* two bindings name the same site (kind, map pixel, building) */
static gboolean
same_site(
	const LfQuestBinding *a,
	const LfQuestBinding *b
){
	return a->site_kind == b->site_kind && a->map_x == b->map_x && a->map_y == b->map_y &&
	       (a->site_kind != LF_QUEST_SITE_BUILDING || a->building == b->building);
}

/* a site's readable form for messages: "dungeon Name at 12,34" */
static gchar *
site_text(const LfQuestBinding *site)
{
	const gchar *kind;

	kind = lf_enum_to_nick(LF_TYPE_QUEST_SITE_KIND, (gint)site->site_kind);
	return g_strdup_printf("%s %s at %d,%d", kind != NULL ? kind : "?",
	                       site->name != NULL ? site->name : "?", site->map_x, site->map_y);
}

/*
 * place_at_arrival:
 * Puts the player at the world's arrival point of the space just
 * entered, facing its heading (what the session and the script API do
 * after a transition; idempotent).
 */
static void
place_at_arrival(LfSession *session)
{
	LfArrivalPoint arrival;
	gfloat pitch;

	if (!lf_world_get_arrival(lf_session_get_world(session), &arrival))
		return;
	lf_session_teleport_player(session, arrival.position);
	lf_session_get_player_look(session, NULL, &pitch);
	lf_session_set_player_look(session, arrival.yaw, pitch);
}

/*
 * stand_near:
 * Stands the player STAND_DISTANCE from @target (feet) on the side the
 * player is on, feet on the floor found below, looking at the target's
 * centre: the player has walked up to it and a click is in reach.
 */
static void
stand_near(
	LfSession    *session,
	const gfloat *target
){
	LfCollisionWorld *collision;
	gfloat feet[3];
	gfloat spot[3];
	gfloat probe[3];
	gfloat center[3];
	gfloat eye[3];
	gfloat height;
	gfloat yaw;
	gdouble dx;
	gdouble dz;
	gdouble dy;
	gdouble length;

	/* --- the direction from the target towards the player --- */
	lf_session_get_player_position(session, feet);
	dx = (gdouble)(feet[0] - target[0]);
	dz = (gdouble)(feet[2] - target[2]);
	length = sqrt(dx * dx + dz * dz);
	if (length < 1e-3) {
		lf_session_get_player_look(session, &yaw, NULL);
		dx = -sin((gdouble)yaw * G_PI / 180.0);
		dz = -cos((gdouble)yaw * G_PI / 180.0);
		length = 1.0;
	}
	spot[0] = target[0] + (gfloat)(dx / length * (gdouble)STAND_DISTANCE);
	spot[1] = target[1];
	spot[2] = target[2] + (gfloat)(dz / length * (gdouble)STAND_DISTANCE);

	/* --- feet on the floor below the spot, when the collision world has one --- */
	collision = lf_world_get_collision(lf_session_get_world(session));
	probe[0] = spot[0];
	probe[1] = target[1] + TARGET_CENTER;
	probe[2] = spot[2];
	if (collision != NULL &&
	    lf_collision_world_probe_ground(collision, probe, STAND_PROBE_DROP, &height))
		spot[1] = height;
	lf_session_teleport_player(session, spot);

	/* --- look from the eye at the target's centre --- */
	center[0] = target[0];
	center[1] = target[1] + TARGET_CENTER;
	center[2] = target[2];
	eye[0] = spot[0];
	eye[1] = spot[1] + LF_PLAYER_MOTOR_EYE_OFFSET;
	eye[2] = spot[2];
	dx = (gdouble)(center[0] - eye[0]);
	dy = (gdouble)(center[1] - eye[1]);
	dz = (gdouble)(center[2] - eye[2]);
	lf_session_set_player_look(session, (gfloat)(atan2(dx, dz) * 180.0 / G_PI),
	                           (gfloat)(atan2(dy, sqrt(dx * dx + dz * dz)) * 180.0 / G_PI));
}

/*
 * travel_to_pixel:
 * The player leaves the building or dungeon by its door and fast
 * travels to map pixel @x, @y (lf_travel_plan() and lf_travel_execute()
 * on foot, recklessly, camping: free of charge and as fast as walking
 * goes, quests have deadlines; the trip's encounters are off, a
 * certification is not about ambushes).
 * When the travel map refuses (an enemy nearby, the sun for a vampire)
 * the harness moves the player there itself (lf_world_teleport_map_pixel())
 * and lets the trip's time pass, logging why.
 */
static gboolean
travel_to_pixel(
	LfSession  *session,
	gint        x,
	gint        y,
	GError    **error
){
	g_autoptr(GError) local = NULL;
	LfTravelOptions choices;
	LfTravelResult result;
	LfTravelPlan plan;
	LfTravel *travel;
	LfWorld *w;
	LfSpace space;
	gboolean encounters;
	gboolean planned;
	gboolean ok;
	gint px;
	gint py;

	w = lf_session_get_world(session);
	space = lf_world_get_space(w);

	/* --- out through the door first --- */
	if (space == LF_SPACE_INTERIOR || space == LF_SPACE_DUNGEON) {
		if (!lf_world_exit_interior(w, error))
			return FALSE;
		place_at_arrival(session);
	}
	if (lf_world_get_map_pixel(w, &px, &py) && px == x && py == y &&
	    lf_world_get_space(w) == LF_SPACE_EXTERIOR)
		return TRUE;

	/* --- fast travel --- */
	travel = lf_session_get_travel(session);
	if (travel == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: the session has no travel");
		return FALSE;
	}
	lf_travel_options_init(&choices);
	choices.speed_cautious = FALSE;
	choices.sleep_inn = FALSE;
	choices.travel_ship = FALSE;
	encounters = lf_travel_get_encounters(travel);
	lf_travel_set_encounters(travel, FALSE);
	planned = lf_travel_plan(travel, session, x, y, &choices, &plan, &local);
	ok = planned && lf_travel_execute(travel, session, &plan, &result, &local);
	lf_travel_set_encounters(travel, encounters);
	if (ok)
		return TRUE;
	if (!planned || !g_error_matches(local, LF_ERROR, LF_ERROR_NOT_ALLOWED)) {
		g_propagate_error(error, g_steal_pointer(&local));
		return FALSE;
	}

	/* --- the travel map said no: the harness carries the player --- */
	g_message("certify: fast travel to %d,%d refused (%s); teleporting with the trip's %d minutes",
	          x, y, local->message, plan.minutes);
	if (!lf_world_teleport_map_pixel(w, x, y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	place_at_arrival(session);
	lf_world_time_raise_time(lf_session_get_world_time(session), (gdouble)plan.minutes * 60.0);
	return TRUE;
}

/*
 * goto_site:
 * Takes the player to a bound site: travel to its town or dungeon
 * (unless the player is already at its map pixel), then in through the
 * door of its building or dungeon, then lets the quest world place what
 * waits there (lf_quest_session_world_update(): persons, items, foes).
 */
static gboolean
goto_site(
	Run                  *run,
	const LfQuestBinding *site,
	GError              **error
){
	g_autoptr(LfLocation) location = NULL;
	g_autofree gchar *text = NULL;
	LfWorld *w;
	guint bx;
	guint by;
	guint record;

	text = site_text(site);
	if (site->site_kind == LF_QUEST_SITE_NONE || site->region < 0 || site->location < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: %s is not bound to a site yet",
		            text);
		return FALSE;
	}
	w = lf_session_get_world(run->session);
	if (lf_quest_world_is_player_at(LF_QUEST_WORLD(run->world), site)) {
		lf_quest_session_world_update(run->world);
		return TRUE;
	}
	location = lf_maps_file_get_location(lf_world_get_maps(w), (guint)site->region,
	                                     (guint)site->location, error);
	if (location == NULL)
		return FALSE;

	/* --- the town or dungeon exterior --- */
	if (!travel_to_pixel(run->session, site->map_x, site->map_y, error))
		return FALSE;

	/* --- in through the door --- */
	switch (site->site_kind) {
	case LF_QUEST_SITE_BUILDING:
		if (site->building < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: %s names no building", text);
			return FALSE;
		}
		lf_building_directory_split_key(site->building, &bx, &by, &record);
		if (!lf_world_enter_building(w, location, bx, by, record, -1, error))
			return FALSE;
		place_at_arrival(run->session);
		break;
	case LF_QUEST_SITE_DUNGEON:
		if (!lf_world_enter_dungeon(w, location, FALSE, error))
			return FALSE;
		place_at_arrival(run->session);
		break;
	default:
		break;
	}

	/* --- what the quests put here appears --- */
	lf_quest_session_world_update(run->world);
	if (!lf_quest_world_is_player_at(LF_QUEST_WORLD(run->world), site)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "certify: arrived, but the quest world does not see the player at %s", text);
		return FALSE;
	}
	return TRUE;
}

/* the placement (item or foe put at a site) of a run's resource, or NULL */
static LfQswPlacement *
find_placement(
	Run   *run,
	guint  resource
){
	guint i;

	for (i = 0; i < run->world->placements->len; i++) {
		LfQswPlacement *placement;

		placement = (LfQswPlacement *)g_ptr_array_index(run->world->placements, i);
		if (placement->uid == run->uid && placement->resource == resource)
			return placement;
	}
	return NULL;
}

/* the live NPC standing in the active space for a person record, or NULL */
static LfNpc *
live_person(
	LfSession   *session,
	LfQswPerson *person
){
	LfNpcManager *npcs;
	LfNpc *npc;

	npcs = lf_session_get_npcs(session);
	if (npcs == NULL || person == NULL)
		return NULL;
	npc = lf_npc_manager_find(npcs, lf_npc_get_load_id(person->npc));
	return npc != NULL && !lf_npc_is_dead(npc) ? npc : NULL;
}

/*
 * the container holding a run's quest item in the active space (its own
 * container at the item marker, or any container holding the remembered
 * item: a corpse, a pile), with the item; NULL when there is none
 */
static LfContainer *
item_container(
	Run     *run,
	LfItem **out_item
){
	g_autofree gchar *key = NULL;
	LfLootSystem *loot;
	LfContainer *container;
	guint64 *item_uid;
	guint i;

	*out_item = NULL;
	loot = lf_session_get_loot(run->session);
	if (loot == NULL)
		return NULL;
	key = g_strdup_printf("%" G_GUINT64_FORMAT ":%u", run->uid, run->resource);
	item_uid = (guint64 *)g_hash_table_lookup(run->world->items, key);

	/* --- the remembered item, wherever it lies --- */
	for (i = 0; item_uid != NULL && i < lf_loot_system_get_count(loot); i++) {
		LfItem *item;

		container = lf_loot_system_get_container(loot, i);
		item = lf_item_collection_find(lf_container_get_items(container), *item_uid);
		if (item != NULL) {
			*out_item = item;
			return container;
		}
	}

	/* --- the item's own container (gold is not remembered) --- */
	container = lf_loot_system_find(loot, LF_QUEST_ITEM_LOAD_ID(run->uid, run->resource));
	if (container != NULL && lf_item_collection_get_count(lf_container_get_items(container)) > 0) {
		*out_item = lf_item_collection_get_item(lf_container_get_items(container), 0);
		return container;
	}
	return NULL;
}

/*
 * stand_at_marker:
 * After goto: stands next to what the run put at @site (its item's
 * container, a person, a foe), the quest marker the place uses; with
 * nothing there the player stays at the door's arrival point (the
 * dungeon's start marker).
 */
static void
stand_at_marker(
	Run                  *run,
	const LfQuestBinding *site
){
	LfEntityManager *entities;
	gfloat feet[3];
	guint i;

	/* --- an item or foe placed here --- */
	for (i = 0; i < run->world->placements->len; i++) {
		LfQswPlacement *placement;
		LfLootSystem *loot;
		LfContainer *container;

		placement = (LfQswPlacement *)g_ptr_array_index(run->world->placements, i);
		if (placement->uid != run->uid || !same_site(&placement->site, site))
			continue;
		loot = lf_session_get_loot(run->session);
		container = loot != NULL
		            ? lf_loot_system_find(loot, LF_QUEST_ITEM_LOAD_ID(run->uid, placement->resource))
		            : NULL;
		if (container != NULL) {
			lf_container_get_position(container, feet);
			stand_near(run->session, feet);
			return;
		}
	}

	/* --- a person placed here --- */
	for (i = 0; i < run->world->persons->len; i++) {
		LfQswPerson *person;
		LfNpc *npc;

		person = (LfQswPerson *)g_ptr_array_index(run->world->persons, i);
		if (person->uid != run->uid || person->site.site_kind == LF_QUEST_SITE_NONE ||
		    !same_site(&person->site, site))
			continue;
		npc = live_person(run->session, person);
		if (npc != NULL) {
			lf_npc_get_position(npc, feet);
			stand_near(run->session, feet);
			return;
		}
	}

	/* --- a foe spawned here --- */
	entities = lf_session_get_entities(run->session);
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		guint64 foe_uid;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!lf_entity_is_dead(entity) &&
		    lf_quest_session_world_find_foe(run->world, lf_entity_get_load_id(entity), &foe_uid,
		                                    NULL) &&
		    foe_uid == run->uid) {
			lf_entity_get_position(entity, feet);
			stand_near(run->session, feet);
			return;
		}
	}
}

/*
 * lf_quest_certify_goto:
 * The place's binding; the trip and the door (goto_site()); the quest
 * marker (stand_at_marker()).
 */
gboolean
lf_quest_certify_goto(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	const LfQuestBinding *site;
	Run run;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(symbol != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!find_run(session, uid, symbol, LF_QUEST_RESOURCE_PLACE, &run, error))
		return FALSE;
	site = lf_quest_machine_get_binding(run.machine, uid, run.r->name);
	if (site == NULL || site->site_kind == LF_QUEST_SITE_NONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: place %s of %s is not bound yet",
		            symbol, lf_quest_get_name(run.quest));
		return FALSE;
	}
	if (!goto_site(&run, site, error))
		return FALSE;
	stand_at_marker(&run, site);
	return TRUE;
}

/*
 * an individual standing in the active space (the person of a quest
 * whose faction is an individual: a ruler in the palace), or NULL
 */
static LfNpc *
individual_here(
	Run  *run,
	gint  faction_id
){
	const LfFactionData *faction;
	LfNpcManager *npcs;
	guint i;

	faction = faction_id > 0 ? lf_qsw_faction(run->world, faction_id) : NULL;
	npcs = lf_session_get_npcs(run->session);
	if (faction == NULL || faction->type != (gint)LF_FACTION_TYPE_INDIVIDUAL || npcs == NULL)
		return NULL;
	for (i = 0; i < lf_npc_manager_get_count(npcs); i++) {
		LfNpc *npc;

		npc = lf_npc_manager_get_npc(npcs, i);
		if (!lf_npc_is_dead(npc) && lf_npc_get_faction_id(npc) == faction_id)
			return npc;
	}
	return NULL;
}

/*
 * lf_quest_certify_meet:
 * The person's site: where the quest put them ("place npc"), else their
 * binding (the questor's hall, a home); goto_site(); then the NPC that
 * stands there for the person (or the individual of the person's
 * faction the town placed itself), walked up to and clicked in talk
 * mode through the NPC manager (npc-clicked, the quest's click).
 */
gboolean
lf_quest_certify_meet(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	const LfQuestBinding *binding;
	const LfQuestBinding *site;
	g_autofree gchar *text = NULL;
	LfQswPerson *person;
	LfNpc *npc;
	guint flags;
	gfloat feet[3];
	Run run;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(symbol != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!find_run(session, uid, symbol, LF_QUEST_RESOURCE_PERSON, &run, error))
		return FALSE;
	person = lf_qsw_find_person(run.world, uid, run.resource);
	binding = lf_quest_machine_get_binding(run.machine, uid, run.r->name);
	if (person == NULL || binding == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: person %s of %s is not bound",
		            symbol, lf_quest_get_name(run.quest));
		return FALSE;
	}
	flags = lf_quest_machine_get_resource_flags(run.machine, uid, run.r->name);
	if ((flags & (LF_QUEST_RESOURCE_FLAG_HIDDEN | LF_QUEST_RESOURCE_FLAG_DESTROYED)) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "certify: person %s of %s is hidden or gone", symbol,
		            lf_quest_get_name(run.quest));
		return FALSE;
	}

	/* --- where they are --- */
	site = person->site.site_kind != LF_QUEST_SITE_NONE ? &person->site : binding;
	if (!goto_site(&run, site, error))
		return FALSE;

	/* --- who stands there for them --- */
	npc = live_person(session, person);
	if (npc == NULL)
		npc = individual_here(&run, binding->faction_id);
	if (npc == NULL) {
		text = site_text(site);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "certify: person %s of %s (%s) does not stand at %s", symbol,
		            lf_quest_get_name(run.quest), binding->name != NULL ? binding->name : "?", text);
		return FALSE;
	}

	/* --- walk up and click in talk mode --- */
	lf_npc_get_position(npc, feet);
	stand_near(session, feet);
	if (!lf_npc_manager_click(lf_session_get_npcs(session), session, npc, LF_ACTIVATION_MODE_TALK,
	                          error)) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "certify: clicking %s did nothing",
			            symbol);
		return FALSE;
	}
	return TRUE;
}

/*
 * lf_quest_certify_defeat:
 * The foe's site (where the quest placed it) when the player is not
 * there; every living enemy the quest world spawned for the foe is
 * walked up to and struck through lf_entity_damage() by the player
 * until it dies (entity-died reaches the quest).  A body held by
 * combat.dramatic-deaths is finished by that enemy's own update.  A
 * foe whose enemies all died already succeeds.
 */
gboolean
lf_quest_certify_defeat(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	g_autoptr(GArray) targets = NULL;
	LfQswPlacement *placement;
	LfEntityManager *entities;
	LfEntity *player;
	guint i;
	Run run;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(symbol != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!find_run(session, uid, symbol, LF_QUEST_RESOURCE_FOE, &run, error))
		return FALSE;
	entities = lf_session_get_entities(session);
	player = (LfEntity *)lf_session_get_player(session);
	if (entities == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: no player or entities");
		return FALSE;
	}

	/* --- go where the quest put the foe --- */
	placement = find_placement(&run, run.resource);
	if (placement != NULL &&
	    !lf_quest_world_is_player_at(LF_QUEST_WORLD(run.world), &placement->site)) {
		if (!goto_site(&run, &placement->site, error))
			return FALSE;
	} else {
		lf_quest_session_world_update(run.world);
	}

	/* --- its living enemies (load ids: a death may reorder the manager) --- */
	targets = g_array_new(FALSE, FALSE, sizeof(guint64));
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		guint64 load_id;
		guint64 foe_uid;
		guint foe;

		entity = lf_entity_manager_get_entity(entities, i);
		load_id = lf_entity_get_load_id(entity);
		if (!lf_entity_is_dead(entity) &&
		    lf_quest_session_world_find_foe(run.world, load_id, &foe_uid, &foe) &&
		    foe_uid == uid && foe == run.resource)
			g_array_append_val(targets, load_id);
	}
	if (targets->len == 0) {
		if (lf_quest_machine_get_foe_kills(run.machine, uid, run.r->name) > 0)
			return TRUE;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "certify: no enemy of foe %s of %s is spawned (placed nowhere, or not created yet)",
		            symbol, lf_quest_get_name(run.quest));
		return FALSE;
	}

	/* --- fight each to death --- */
	for (i = 0; i < targets->len; i++) {
		LfEntity *enemy;
		gfloat feet[3];
		gint hits;

		enemy = lf_entity_manager_find(entities, g_array_index(targets, guint64, i));
		if (enemy == NULL || lf_entity_is_dead(enemy))
			continue;
		lf_entity_get_position(enemy, feet);
		stand_near(session, feet);
		for (hits = 0; hits < DEFEAT_MAX_HITS && !lf_entity_is_dead(enemy); hits++)
			lf_entity_damage(enemy, MAX(lf_entity_get_health(enemy), 1), LF_DAMAGE_SOURCE_MELEE,
			                 player);
		/*
		 * combat.dramatic-deaths holds an enemy at 0 health until its
		 * own update spends the knockback and grounds the body. The
		 * blows are already in. That update is the one a frame runs,
		 * and it is what fires entity-died for the quest.
		 */
		if (!lf_entity_is_dead(enemy) && LF_IS_ENEMY(enemy)) {
			LfEnemyAi *ai;
			gint steps;

			ai = lf_enemy_get_ai(LF_ENEMY(enemy));
			for (steps = 0; ai != NULL && steps < 600 && !lf_entity_is_dead(enemy); steps++)
				lf_enemy_ai_update(ai, entities, 1.0f / 60.0f);
			/*
			 * A marker in empty space never reports the body grounded,
			 * so the fall would not end. The knockback is already
			 * spent. Finish through the same commit a stopped body
			 * uses, which is what fires entity-died.
			 */
			if (!lf_entity_is_dead(enemy) && ai != NULL &&
			    lf_entity_get_health(enemy) <= 0 &&
			    lf_enemy_ai_get_knockback(ai) <= 0.0f)
				lf_dramatic_death_commit(enemy);
		}
		if (!lf_entity_is_dead(enemy)) {
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
			            "certify: an enemy of foe %s of %s survived %d hits (a damage hook?)",
			            symbol, lf_quest_get_name(run.quest), DEFEAT_MAX_HITS);
			return FALSE;
		}
	}
	return TRUE;
}

/*
 * lf_quest_certify_take:
 * An item the player carries already succeeds.  Otherwise the item's
 * site (where the quest placed it) when the player is not there; the
 * container holding it (its own at the item marker, or a corpse or pile
 * holding the remembered item) is walked up to and the item taken as
 * the loot window does (lf_loot_system_take(): item-picked-up,
 * inventory-changed).  Items a person hands over are the person's
 * (lf_quest_certify_meet()).
 */
gboolean
lf_quest_certify_take(
	LfSession    *session,
	guint64       uid,
	const gchar  *symbol,
	GError      **error
){
	LfQswPlacement *placement;
	LfContainer *container;
	LfQuestWorld *qw;
	LfItem *item;
	gfloat feet[3];
	gint gold;
	Run run;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(symbol != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!find_run(session, uid, symbol, LF_QUEST_RESOURCE_ITEM, &run, error))
		return FALSE;
	qw = LF_QUEST_WORLD(run.world);
	if (lf_quest_world_player_has_item(qw, run.quest, uid, run.resource))
		return TRUE;
	if (lf_session_get_loot(session) == NULL || lf_session_get_player(session) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "certify: no player or loot");
		return FALSE;
	}

	/* --- go where the quest put it --- */
	placement = find_placement(&run, run.resource);
	if (placement != NULL && !lf_quest_world_is_player_at(qw, &placement->site)) {
		if (!goto_site(&run, &placement->site, error))
			return FALSE;
	} else {
		lf_quest_session_world_update(run.world);
	}

	/* --- the container holding it --- */
	container = item_container(&run, &item);
	if (container == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "certify: item %s of %s lies nowhere the player can take it%s", symbol,
		            lf_quest_get_name(run.quest),
		            placement == NULL ? " (not placed: a person may hand it over)" : "");
		return FALSE;
	}
	lf_container_get_position(container, feet);
	stand_near(session, feet);
	gold = lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session)));
	if (!lf_loot_system_take(lf_session_get_loot(session), container, item)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "certify: taking item %s of %s was refused",
		            symbol, lf_quest_get_name(run.quest));
		return FALSE;
	}
	if (run.r->item_kind == LF_QUEST_ITEM_GOLD)
		return lf_entity_get_gold(LF_ENTITY(lf_session_get_player(session))) > gold ||
		       lf_quest_world_player_has_item(qw, run.quest, uid, run.resource);
	if (!lf_quest_world_player_has_item(qw, run.quest, uid, run.resource)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED,
		            "certify: item %s of %s was taken but the quest does not see it carried",
		            symbol, lf_quest_get_name(run.quest));
		return FALSE;
	}
	return TRUE;
}

/* appends one resource's line to a description */
static void
describe_resource(
	Run                   *run,
	const LfQuestResource *r,
	GString               *out
){
	const LfQuestBinding *b;
	g_autofree gchar *text = NULL;
	LfQswPlacement *placement;
	LfQswPerson *person;
	guint flags;

	b = lf_quest_machine_get_binding(run->machine, run->uid, r->name);
	flags = lf_quest_machine_get_resource_flags(run->machine, run->uid, r->name);
	g_string_append_printf(out, "  %s %s", kind_nick(r->kind), r->name);
	if (b != NULL && b->name != NULL)
		g_string_append_printf(out, " \"%s\"", b->name);
	switch (r->kind) {
	case LF_QUEST_RESOURCE_PLACE:
		if (b != NULL && b->site_kind != LF_QUEST_SITE_NONE) {
			text = site_text(b);
			g_string_append_printf(out, ": %s (region %d, location %d, building %d)%s", text,
			                       b->region, b->location, b->building,
			                       lf_quest_world_is_player_at(LF_QUEST_WORLD(run->world), b)
			                       ? ", the player is here" : "");
		} else {
			g_string_append(out, ": unbound");
		}
		break;
	case LF_QUEST_RESOURCE_PERSON:
		person = lf_qsw_find_person(run->world, run->uid, r->index);
		if (person != NULL && person->site.site_kind != LF_QUEST_SITE_NONE)
			text = site_text(&person->site);
		else if (b != NULL && b->site_kind != LF_QUEST_SITE_NONE)
			text = site_text(b);
		g_string_append_printf(out, ": %s%s, faction %d", person != NULL && person->questor
		                       ? "questor at " : (person != NULL &&
		                                          person->site.site_kind != LF_QUEST_SITE_NONE
		                                          ? "placed at " : "home "),
		                       text != NULL ? text : "nowhere", b != NULL ? b->faction_id : -1);
		break;
	case LF_QUEST_RESOURCE_ITEM:
		placement = find_placement(run, r->index);
		if (lf_quest_world_player_has_item(LF_QUEST_WORLD(run->world), run->quest, run->uid,
		                                   r->index))
			g_string_append(out, ": carried");
		else if (placement != NULL) {
			text = site_text(&placement->site);
			g_string_append_printf(out, ": placed at %s", text);
		} else {
			g_string_append(out, ": not given");
		}
		break;
	case LF_QUEST_RESOURCE_FOE:
		placement = find_placement(run, r->index);
		if (placement != NULL)
			text = site_text(&placement->site);
		g_string_append_printf(out, ": %d killed%s%s", MAX(lf_quest_machine_get_foe_kills(
		                       run->machine, run->uid, r->name), 0),
		                       text != NULL ? ", placed at " : "", text != NULL ? text : "");
		break;
	case LF_QUEST_RESOURCE_CLOCK: {
		gboolean running;
		gint remaining;

		if (lf_quest_machine_get_clock(run->machine, run->uid, r->name, &running, &remaining))
			g_string_append_printf(out, ": %s, %d s left", running ? "running" : "stopped",
			                       remaining);
		break;
	}
	default:
		break;
	}
	if (flags != 0)
		g_string_append_printf(out, " [flags 0x%x]", flags);
	g_string_append_c(out, '\n');
}

/*
 * lf_quest_certify_describe:
 * "NAME (uid U) STATUS", the set tasks and the clear ones, then one line
 * per resource: places with their site, persons where they stand,
 * items carried or placed, foes' kills, clocks.
 */
gchar *
lf_quest_certify_describe(
	LfSession *session,
	guint64    uid
){
	LfQuestMachine *machine;
	GString *out;
	GString *set;
	GString *clear;
	LfQuest *quest;
	const gchar *status;
	guint i;
	Run run;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	machine = lf_session_get_quest_machine(session);
	quest = machine != NULL ? lf_quest_machine_get_quest(machine, uid) : NULL;
	if (quest == NULL || lf_session_get_quest_world(session) == NULL)
		return NULL;
	memset(&run, 0, sizeof(run));
	run.session = session;
	run.machine = machine;
	run.world = lf_session_get_quest_world(session);
	run.quest = quest;
	run.uid = uid;

	/* --- the run --- */
	out = g_string_new(NULL);
	status = lf_enum_to_nick(LF_TYPE_QUEST_STATUS, (gint)lf_quest_machine_get_status(machine, uid));
	g_string_append_printf(out, "%s (uid %" G_GUINT64_FORMAT ") %s%s\n", lf_quest_get_name(quest), uid,
	                       status != NULL ? status : "?",
	                       lf_quest_machine_get_success(machine, uid) ? ", succeeded" : "");

	/* --- tasks --- */
	set = g_string_new(NULL);
	clear = g_string_new(NULL);
	for (i = 0; i < lf_quest_get_task_count(quest); i++) {
		const LfQuestTask *task;
		GString *list;

		task = lf_quest_get_task(quest, i);
		list = lf_quest_machine_is_task_set(machine, uid, task->name) ? set : clear;
		if (list->len > 0)
			g_string_append_c(list, ' ');
		g_string_append(list, task->name);
	}
	g_string_append_printf(out, "tasks set: %s\ntasks clear: %s\nresources:\n",
	                       set->len > 0 ? set->str : "-", clear->len > 0 ? clear->str : "-");
	g_string_free(set, TRUE);
	g_string_free(clear, TRUE);

	/* --- resources --- */
	for (i = 0; i < lf_quest_get_resource_count(quest); i++)
		describe_resource(&run, lf_quest_get_resource(quest, i), out);
	return g_string_free(out, FALSE);
}
