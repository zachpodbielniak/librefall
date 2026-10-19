/*
 * lf-delves.c - delves: short runs through a dungeon's few blocks with
 *               tiers, affixes, rewards, a companion, keys and a journey
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org).  The session object that
 * plays the rules of lf-delve-rules.c: the board's sites, a run's
 * instance (lf_world_enter_dungeon_layout()), the foes' scaling on
 * entity-spawned (before and after #LfFoes), kills and the keeper on
 * entity-died, the blows on damage, the companion on post-update, the
 * rewards, and the "delves" save section.  The run's own stream is
 * seeded from the layout seed and the tier, so a run of a delve at a
 * tier in a week always meets the same foes.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define DELVES_DATA_KEY   "lf-delves"
#define PLAYER_LOAD_ID    (1)

/* hook priorities: the tier's scaling before foes promote (-1000), the
 * delve's own promotions after; blows after foes' scales (-100) */
#define SCALE_PRIORITY    (-1100)
#define PROMOTE_PRIORITY  (-900)
#define DAMAGE_PRIORITY   (-50)

/* the affixes' numbers */
#define SWIFT_SPEED       (20)
#define FIRE_AURA_CHANCE  (100)    /* per mille of plain foes made burning champions */
#define DARKNESS_SCALE    (0.5f)

/* a keeper out of the player's reach for this long is placed again on
 * floor the player reaches (a fall from a ledge settles first), at most
 * KEEPER_MOVES times a run; the floor is looked for at these radii round
 * the point it would stand at */
#define KEEPER_LOST_SECONDS (3.0)
#define KEEPER_CHECK_SECONDS (0.5)
#define KEEPER_MOVES (3u)
static const gfloat keeper_radii[] = { 6.0f, 16.0f, 40.0f };

/* the keeper: a champion with two powers and twice a champion's health
 * (lf_delve_foe_health_scale()); a delve without foes calls a rat */
#define KEEPER_POWERS     (2u)
#define FALLBACK_KEEPER   (0)

/* the companion's catch-up after this long out of sight */
#define LOST_SECONDS      (4.0)
#define FOLLOW_SPEED      (4.0f)
#define HEAL_BELOW        (0.75)

enum {
	HOOK_SCALE,
	HOOK_PROMOTE,
	HOOK_DIED,
	HOOK_DAMAGE,
	HOOK_POST_UPDATE,
	HOOK_SPACE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	HOOK_FINDER,
	HOOK_ACTIVATE,
	N_HOOKS
};

enum {
	SIGNAL_STARTED,
	SIGNAL_COMPLETED,
	SIGNAL_KEEPER,
	SIGNAL_COMPANION_LEVELED,
	SIGNAL_JOURNEY_LEVELED,
	SIGNAL_BOARD_ACTIVATED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* a run under way */
typedef struct {
	gboolean     active;
	gboolean     entering;        /* the instance is being entered */
	gboolean     completed;
	gboolean     restart;         /* a load: enter it again next update */
	gint         region;
	gint         location;
	gint32       map_id;
	gchar       *name;
	gchar       *space_key;       /* "dungeon:x,y:delve" */
	gint         tier;
	guint        party;
	guint        affixes;
	gboolean     bountiful;
	guint32      seed;
	LfRandom    *random;          /* the run's own stream */
	guint        foes;
	guint        reachable;       /* foes the entrance's floor reaches */
	gint         keeper_kind;     /* the strongest reachable walker's mobile id, -1 none */
	guint        kills;
	guint        objective;
	guint64      keeper;
	gboolean     keeper_coming;   /* the keeper is being spawned */
	gdouble      seconds;
	gint64       kill_xp;         /* companion experience earned by kills */
	/* M19 (U19.1): a group finder delve: its own instance tag, layout
	 * seed and size (from the tag), no gates, never saved */
	gchar       *instance;
	gboolean     group;
	guint        size;
	/* G9: the hand-made keeper, its fall, its call */
	const LfDelveKeeper *keeper_entry;  /* NULL: the promoted keeper */
	gboolean     keeper_called;   /* its minions came at half health */
	gboolean     keeper_fell;     /* keeper_feet holds where it fell */
	gfloat       keeper_feet[3];
	/* the gaps batch 2 integration: a keeper the walk cannot reach (off a
	 * ledge) stands again on floor the player reaches */
	gdouble      keeper_lost;     /* seconds it has stood out of reach */
	gdouble      keeper_check;    /* seconds until the next look */
	guint        keeper_moves;    /* re-placements this run */
	guint64      chest;           /* the reward chest's load id, 0 none */
	/* G9: a save inside the run resumes it where the player stood */
	gboolean     resume;
	gfloat       resume_feet[3];
	gfloat       resume_yaw;
	guint64      resume_companion;
} Run;

struct _LfDelves {
	GObject      parent_instance;

	LfSession   *session;        /* weak */
	LfHookBus   *hooks;          /* owned, nullable */
	guint        hook_ids[N_HOOKS];

	/* progress (saved) */
	gint         best_tier;
	guint        completions[LF_DELVE_MAX_TIER];
	gint         keys;
	gint64       journey_xp;
	LfDelveRole  role;
	gint64       companion_xp;
	gint         ranks[LF_DELVE_TALENT_COUNT];

	/* the run */
	Run          run;
	gchar       *rewards;        /* the last completion's line */
	gchar       *forget_key;     /* a left instance to forget next update */

	/* the companion in the delve */
	guint64      companion;      /* load id, 0 none */
	gboolean     spawning;       /* the companion is being spawned */
	gboolean     downed;
	gdouble      downed_left;
	gdouble      heal_clock;
	gdouble      taunt_clock;
	gdouble      lost_clock;
	/* G2: the brain that drives it (the session's bots, a guest) */
	LfBodyActor *companion_actor;  /* owned */
	guint        companion_bot;    /* the bot's id, 0 none */

	gboolean     section_seen;   /* the last load had the section */
};

G_DEFINE_FINAL_TYPE(LfDelves, lf_delves, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE(LfDelveSite, lf_delve_site, lf_delve_site_copy, lf_delve_site_free)

LfDelveSite *
lf_delve_site_copy(const LfDelveSite *self)
{
	LfDelveSite *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new(LfDelveSite, 1);
	*copy = *self;
	copy->name = g_strdup(self->name);
	return copy;
}

void
lf_delve_site_free(LfDelveSite *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self);
}

/* =========================================================================
 * GObject
 * ========================================================================= */

static void
run_clear(Run *run)
{
	g_clear_pointer(&run->name, g_free);
	g_clear_pointer(&run->space_key, g_free);
	g_clear_pointer(&run->instance, g_free);
	g_clear_object(&run->random);
	memset(run, 0, sizeof(*run));
}

static void drop_brain(LfDelves *self);

static void
lf_delves_dispose(GObject *object)
{
	LfDelves *self;
	guint i;

	self = LF_DELVES(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
	/* G2: the brain goes with the delves (the bots may already be gone) */
	drop_brain(self);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_delves_parent_class)->dispose(object);
}

static void
lf_delves_finalize(GObject *object)
{
	LfDelves *self;

	self = LF_DELVES(object);
	run_clear(&self->run);
	g_free(self->rewards);
	g_free(self->forget_key);
	G_OBJECT_CLASS(lf_delves_parent_class)->finalize(object);
}

static void
lf_delves_class_init(LfDelvesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_delves_dispose;
	object_class->finalize = lf_delves_finalize;

	signals[SIGNAL_STARTED] = g_signal_new("started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
	signals[SIGNAL_COMPLETED] = g_signal_new("completed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                         0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
	signals[SIGNAL_KEEPER] = g_signal_new("keeper", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                      0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
	signals[SIGNAL_COMPANION_LEVELED] = g_signal_new("companion-leveled", G_TYPE_FROM_CLASS(klass),
	                                                 G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                                 G_TYPE_NONE, 1, G_TYPE_INT);
	signals[SIGNAL_JOURNEY_LEVELED] = g_signal_new("journey-leveled", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 1, G_TYPE_INT);
	/* G9: a placed delve board (FALSE) or delve stone (TRUE) was activated */
	signals[SIGNAL_BOARD_ACTIVATED] = g_signal_new("board-activated", G_TYPE_FROM_CLASS(klass),
	                                               G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                               G_TYPE_NONE, 1, G_TYPE_BOOLEAN);
}

static void
lf_delves_init(LfDelves *self)
{
	self->role = LF_DELVE_ROLE_DAMAGE;
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static gboolean
option_bool(
	LfDelves    *self,
	const gchar *key,
	gboolean     fallback
){
	gboolean value;

	value = fallback;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), key, &value, NULL);
	return value;
}

static gint
option_int(
	LfDelves    *self,
	const gchar *key,
	gint         fallback
){
	gint value;

	value = fallback;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), key, &value, NULL);
	return value;
}

static LfWorld *
world_of(LfDelves *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static LfEntityManager *
entities_of(LfDelves *self)
{
	return self->session != NULL ? lf_session_get_entities(self->session) : NULL;
}

static LfEntity *
player_of(LfDelves *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
post(
	LfDelves    *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* the player stands in this run's instance */
/* the run's instance tag: a finder delve's own, else "delve" */
static const gchar *
run_instance(LfDelves *self)
{
	return self->run.instance != NULL ? self->run.instance : LF_DELVES_INSTANCE;
}

static gboolean
in_instance(LfDelves *self)
{
	LfWorld *world;

	world = world_of(self);
	return self->run.active && world != NULL && lf_world_get_space(world) == LF_SPACE_DUNGEON &&
	       g_strcmp0(lf_world_get_instance(world), run_instance(self)) == 0;
}

static gfloat
distance_between(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	return sqrtf((pa[0] - pb[0]) * (pa[0] - pb[0]) + (pa[1] - pb[1]) * (pa[1] - pb[1]) +
	             (pa[2] - pb[2]) * (pa[2] - pb[2]));
}

/* every record kept for a delve instance's space key goes */
static void
forget_space(
	LfDelves    *self,
	const gchar *key
){
	if (self->session == NULL || key == NULL)
		return;
	if (lf_session_get_entities(self->session) != NULL)
		lf_entity_manager_forget_space(lf_session_get_entities(self->session), key);
	if (lf_session_get_loot(self->session) != NULL)
		lf_loot_system_forget_space(lf_session_get_loot(self->session), key);
	if (lf_session_get_action_system(self->session) != NULL)
		lf_action_system_forget_space(lf_session_get_action_system(self->session), key);
	if (lf_session_get_automap(self->session) != NULL)
		lf_automap_forget_space(lf_session_get_automap(self->session), key);
}

static void
set_darkness(
	LfDelves *self,
	gboolean  dark
){
	if (self->session != NULL && lf_session_get_lighting(self->session) != NULL)
		lf_lighting_set_dungeon_scale(lf_session_get_lighting(self->session), dark ? DARKNESS_SCALE : 1.0f);
}

/* =========================================================================
 * Options, the week, the board
 * ========================================================================= */

gboolean
lf_delves_is_enabled(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	return option_bool(self, "delves-enabled", FALSE);
}

gboolean
lf_delves_board_available(LfDelves *self)
{
	LfWorld *world;
	LfSpace space;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	world = world_of(self);
	if (!lf_delves_is_enabled(self) || world == NULL)
		return FALSE;
	space = lf_world_get_space(world);
	if (space == LF_SPACE_INTERIOR)
		return TRUE;
	return space == LF_SPACE_EXTERIOR && lf_world_get_location(world) != NULL;
}

/* =========================================================================
 * G9: the placed delve board and delve stones
 * ========================================================================= */

/* the first marker of @kind in the current pixel's scene, engine space */
static gboolean
current_marker(
	LfDelves      *self,
	LfSceneMarker  kind,
	gfloat        *out
){
	LfOverworld *overworld;
	LfScene *scene;
	gfloat origin[3];
	gint x;
	gint y;

	overworld = world_of(self) != NULL ? lf_world_get_overworld(world_of(self)) : NULL;
	if (overworld == NULL || !lf_world_get_map_pixel(world_of(self), &x, &y))
		return FALSE;
	scene = lf_overworld_get_pixel_scene(overworld, x, y);
	if (scene == NULL || !lf_overworld_get_pixel_scene_origin(overworld, x, y, origin) ||
	    lf_scene_get_marker_count(scene, kind) == 0 || !lf_scene_get_marker(scene, kind, 0, out))
		return FALSE;
	out[0] += origin[0];
	out[1] += origin[1];
	out[2] += origin[2];
	return TRUE;
}

/* @at's height set to the terrain under it (kept when the terrain there
 * is not loaded) */
static void
on_ground(
	LfDelves *self,
	gfloat   *at
){
	LfOverworld *overworld;
	gfloat height;

	overworld = world_of(self) != NULL ? lf_world_get_overworld(world_of(self)) : NULL;
	if (overworld != NULL && lf_overworld_get_ground_height(overworld, at[0], at[2], &height))
		at[1] = height;
}

/* the board (index 0) and the stone (index 1) of the player's location,
 * when they stand; FALSE for a spot that does not */
static gboolean
board_spot(
	LfDelves *self,
	guint     index,
	gfloat   *out
){
	LfWorld *world;
	LfLocation *location;
	gboolean ok;

	world = world_of(self);
	if (!lf_delves_is_enabled(self) || !option_bool(self, "delves-board-object", TRUE) || world == NULL ||
	    lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;
	location = lf_world_get_location(world);
	if (location == NULL)
		return FALSE;
	if (index == 0) {
		/* the board: beside the town's first bulletin board */
		if (!current_marker(self, LF_SCENE_MARKER_BULLETIN_BOARD, out))
			return FALSE;
		out[0] += LF_DELVES_BOARD_OFFSET;
		/* the marker is the bulletin board's centre: down to the street */
		on_ground(self, out);
		return TRUE;
	}
	/* the stone: beside a delve dungeon's way in (the location's first
	 * start marker; a main story dungeon has none) */
	ok = lf_location_has_dungeon(location) &&
	     !lf_dungeon_is_main_story(lf_location_get_summary(location)->map_id) &&
	     current_marker(self, LF_SCENE_MARKER_START, out);
	if (ok) {
		out[2] += LF_DELVES_BOARD_OFFSET;
		on_ground(self, out);
	}
	return ok;
}

guint
lf_delves_get_board_spot_count(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return LF_DELVES_N_BOARD_SPOTS;
}

gboolean
lf_delves_get_board_spot(
	LfDelves *self,
	guint     index,
	gfloat   *out_position
){
	gfloat at[3];

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	if (index >= LF_DELVES_N_BOARD_SPOTS || !board_spot(self, index, at))
		return FALSE;
	if (out_position != NULL)
		memcpy(out_position, at, sizeof(at));
	return TRUE;
}

gboolean
lf_delves_activate_board(
	LfDelves     *self,
	const gfloat *eye,
	const gfloat *direction
){
	guint i;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);

	for (i = 0; i < LF_DELVES_N_BOARD_SPOTS; i++) {
		gfloat at[3];
		gfloat to[3];
		gfloat along;
		gfloat off;

		if (!board_spot(self, i, at))
			continue;
		/* the look ray's nearest approach to the board's face */
		at[1] += LF_DELVES_BOARD_HEIGHT * 0.5f;
		to[0] = at[0] - eye[0];
		to[1] = at[1] - eye[1];
		to[2] = at[2] - eye[2];
		along = to[0] * direction[0] + to[1] * direction[1] + to[2] * direction[2];
		if (along < 0.0f || along > LF_DELVES_BOARD_REACH)
			continue;
		off = sqrtf(MAX(to[0] * to[0] + to[1] * to[1] + to[2] * to[2] - along * along, 0.0f));
		if (off > LF_DELVES_BOARD_HEIGHT * 0.5f)
			continue;
		g_signal_emit(self, signals[SIGNAL_BOARD_ACTIVATED], 0, i == 1);
		return TRUE;
	}
	return FALSE;
}

/* activate: a look at a placed board or stone in reach opens the window */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;
	gfloat eye[3];
	gfloat direction[3];
	gfloat yaw;
	gfloat pitch;

	(void)event;
	self = LF_DELVES(user_data);
	if (self->session == NULL || !lf_delves_is_enabled(self))
		return FALSE;
	lf_session_get_player_position(self->session, eye);
	eye[1] += LF_DELVES_EYE_HEIGHT;
	lf_session_get_player_look(self->session, &yaw, &pitch);
	yaw = yaw * (gfloat)(G_PI / 180.0);
	pitch = pitch * (gfloat)(G_PI / 180.0);
	direction[0] = sinf(yaw) * cosf(pitch);
	direction[1] = sinf(pitch);
	direction[2] = cosf(yaw) * cosf(pitch);
	return lf_delves_activate_board(self, eye, direction);
}

guint
lf_delves_get_week(LfDelves *self)
{
	LfWorldTime *clock;

	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_delve_week_of_seconds(lf_world_time_to_seconds(clock)) : 0;
}

guint
lf_delves_get_week_affixes(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	if (!option_bool(self, "delves-affixes", TRUE))
		return 0;
	return lf_delve_week_affixes(lf_delves_get_week(self));
}

guint
lf_delves_affixes_for_tier(
	LfDelves *self,
	gint      tier
){
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return lf_delve_affixes_for_tier(lf_delves_get_week_affixes(self), lf_delves_get_week(self), tier);
}

/* the player's map pixel, or FALSE */
static gboolean
player_pixel(
	LfDelves *self,
	gint     *x,
	gint     *y
){
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;
	lf_world_get_map_pixel(world, x, y);
	return TRUE;
}

GPtrArray *
lf_delves_list_region_sites(
	LfDelves  *self,
	gint       region,
	GError   **error
){
	g_autoptr(LfRegion) reg = NULL;
	const LfLocationSummary *summaries;
	LfMapsFile *maps;
	GPtrArray *sites;
	gint bountiful;
	gint px;
	gint py;
	gboolean have_pixel;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	if (maps == NULL || region < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no region %d", region);
		return NULL;
	}
	reg = lf_maps_file_get_region(maps, (guint)region, error);
	if (reg == NULL)
		return NULL;
	have_pixel = player_pixel(self, &px, &py);
	summaries = lf_region_get_locations(reg, &n);
	sites = g_ptr_array_new_with_free_func((GDestroyNotify)lf_delve_site_free);
	for (i = 0; i < n; i++) {
		LfDelveSite *site;

		if (summaries[i].dungeon_type == LF_DUNGEON_TYPE_NO_DUNGEON ||
		    lf_dungeon_is_main_story(summaries[i].map_id))
			continue;
		site = g_new0(LfDelveSite, 1);
		site->region = region;
		site->location = (gint)i;
		site->map_id = summaries[i].map_id;
		site->map_x = summaries[i].map_pixel_x;
		site->map_y = summaries[i].map_pixel_y;
		site->name = g_strdup(summaries[i].name);
		site->distance = have_pixel ? hypot((gdouble)(site->map_x - px), (gdouble)(site->map_y - py)) : 0.0;
		g_ptr_array_add(sites, site);
	}
	bountiful = lf_delve_week_bountiful(lf_delves_get_week(self), region, sites->len);
	if (bountiful >= 0)
		((LfDelveSite *)g_ptr_array_index(sites, (guint)bountiful))->bountiful = TRUE;
	return sites;
}

static gint
compare_distance(
	gconstpointer a,
	gconstpointer b
){
	const LfDelveSite *x;
	const LfDelveSite *y;

	x = *(const LfDelveSite * const *)a;
	y = *(const LfDelveSite * const *)b;
	if (x->distance != y->distance)
		return x->distance < y->distance ? -1 : 1;
	return x->location - y->location;
}

GPtrArray *
lf_delves_list_sites(LfDelves *self)
{
	g_autoptr(GPtrArray) all = NULL;
	GPtrArray *board;
	LfMapsFile *maps;
	gint region;
	gint px;
	gint py;
	guint i;
	gboolean have_bountiful;

	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	board = g_ptr_array_new_with_free_func((GDestroyNotify)lf_delve_site_free);
	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	if (maps == NULL || !player_pixel(self, &px, &py))
		return board;
	region = lf_maps_file_get_region_for_map_pixel(maps, px, py);
	if (region < 0 && lf_world_get_location(world_of(self)) != NULL)
		region = (gint)lf_location_get_region_index(lf_world_get_location(world_of(self)));
	all = region >= 0 ? lf_delves_list_region_sites(self, region, NULL) : NULL;
	if (all == NULL)
		return board;
	g_ptr_array_sort(all, compare_distance);

	/* the nearest, the bountiful one kept in the last place if needed */
	have_bountiful = FALSE;
	for (i = 0; i < all->len && board->len < LF_DELVES_BOARD_SIZE; i++) {
		const LfDelveSite *site;

		site = (const LfDelveSite *)g_ptr_array_index(all, i);
		if (board->len == LF_DELVES_BOARD_SIZE - 1 && !have_bountiful && !site->bountiful)
			continue;
		have_bountiful = have_bountiful || site->bountiful;
		g_ptr_array_add(board, lf_delve_site_copy(site));
	}
	return board;
}

/* the dungeon of a site, checked for a delve */
static LfLocation *
delve_location(
	LfDelves  *self,
	gint       region,
	gint       location,
	GError   **error
){
	LfMapsFile *maps;
	LfLocation *loc;

	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	if (maps == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "delves: the session has no world");
		return NULL;
	}
	if (region < 0 || location < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "delves: no location %d of region %d",
		            location, region);
		return NULL;
	}
	loc = lf_maps_file_get_location(maps, (guint)region, (guint)location, error);
	if (loc == NULL)
		return NULL;
	if (!lf_location_has_dungeon(loc) || lf_dungeon_is_main_story(lf_location_get_summary(loc)->map_id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "%s is no delve (%s)",
		            lf_location_get_name(loc),
		            lf_location_has_dungeon(loc) ? "a main story dungeon" : "no dungeon");
		lf_location_unref(loc);
		return NULL;
	}
	return loc;
}

/* the delve layout of a location this week */
static LfDungeonBlock *
layout_for(
	LfDelves    *self,
	LfLocation  *location,
	guint       *out_n,
	GError     **error
){
	const LfDungeonBlock *blocks;
	guint n;
	gint kind;

	blocks = lf_location_get_dungeon_blocks(location, &n);
	/* a finder delve: the layout its tag names, the same for every member and the server */
	if (self->run.active && self->run.group)
		return lf_delve_layout_build(blocks, n, LF_DELVE_LAYOUT_KIND_SUBSET, self->run.size, self->run.seed,
		                             out_n, error);
	kind = LF_DELVE_LAYOUT_KIND_SUBSET;
	if (self->session != NULL && lf_session_get_config(self->session) != NULL)
		g_object_get(lf_session_get_config(self->session), "delves-layout", &kind, NULL);
	return lf_delve_layout_build(blocks, n, (LfDelveLayoutKind)kind,
	                             (guint)option_int(self, "delves-size", 2),
	                             lf_delve_layout_seed(lf_location_get_summary(location)->map_id,
	                                                  lf_delves_get_week(self)),
	                             out_n, error);
}

LfDungeonBlock *
lf_delves_build_layout(
	LfDelves  *self,
	gint       region,
	gint       location,
	guint     *out_n_blocks,
	GError   **error
){
	LfLocation *loc;
	LfDungeonBlock *layout;

	g_return_val_if_fail(LF_IS_DELVES(self), NULL);
	g_return_val_if_fail(out_n_blocks != NULL, NULL);

	*out_n_blocks = 0;
	loc = delve_location(self, region, location, error);
	if (loc == NULL)
		return NULL;
	layout = layout_for(self, loc, out_n_blocks, error);
	lf_location_unref(loc);
	return layout;
}

/* =========================================================================
 * The companion
 * ========================================================================= */

void
lf_delves_get_companion_stats(
	LfDelves              *self,
	LfDelveCompanionStats *out
){
	g_return_if_fail(LF_IS_DELVES(self));
	g_return_if_fail(out != NULL);

	lf_delve_companion_stats(self->role, lf_delve_companion_level(self->companion_xp), self->ranks, out);
}

LfEnemy *
lf_delves_get_companion(LfDelves *self)
{
	LfEntityManager *entities;
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	entities = entities_of(self);
	if (self->companion == 0 || entities == NULL)
		return NULL;
	entity = lf_entity_manager_find(entities, self->companion);
	return entity != NULL && LF_IS_ENEMY(entity) ? LF_ENEMY(entity) : NULL;
}

gboolean
lf_delves_is_companion_downed(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	return self->downed && lf_delves_get_companion(self) != NULL;
}

/* the companion's numbers on its figure */
static void
apply_companion_stats(
	LfDelves *self,
	LfEnemy  *enemy
){
	LfDelveCompanionStats stats;
	LfEntity *entity;
	gdouble fraction;
	gfloat green[3] = { 0.45f, 1.0f, 0.55f };

	entity = LF_ENTITY(enemy);
	lf_delves_get_companion_stats(self, &stats);
	fraction = lf_entity_get_max_health(entity) > 0
	           ? (gdouble)lf_entity_get_health(entity) / (gdouble)lf_entity_get_max_health(entity) : 1.0;
	lf_entity_set_level(entity, stats.level);
	lf_entity_set_max_health(entity, stats.max_health);
	lf_entity_set_health(entity, MAX(1, (gint)round(fraction * stats.max_health)));
	lf_enemy_set_rank(enemy, LF_FOE_RANK_PLAIN, 0, stats.damage_scale);
	lf_entity_set_name(entity, "Keldra Ashvane");
	lf_entity_set_team(entity, LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_enemy_set_hostile(enemy, FALSE);
	if (lf_enemy_get_billboard(enemy) != NULL)
		lf_mobile_billboard_set_highlight(lf_enemy_get_billboard(enemy), green);
}

/* a point beside the player, on its side away from where it looks */
static void
beside_player(
	LfDelves *self,
	gfloat   *out
){
	LfEntity *player;
	gfloat yaw;

	player = player_of(self);
	out[0] = out[1] = out[2] = 0.0f;
	if (player == NULL)
		return;
	lf_entity_get_position(player, out);
	yaw = lf_entity_get_yaw(player) * (gfloat)(G_PI / 180.0);
	out[0] -= sinf(yaw) * 1.0f;
	out[2] -= cosf(yaw) * 1.0f;
}

/*
 * keeper_floor:
 * The gaps batch 2 integration: where a keeper stands that the player
 * can walk to.  On the walk grid, the floor nearest @near that the
 * player's feet reach (lf_nav_grid_project_near() with the player as its
 * region), looked for at widening radii; failing that, floor a few
 * metres from the player towards @near, then under the player.  @out is
 * @near when there is no grid or no player (nothing to check against).
 * Returns FALSE then, or when no reachable floor was found at all.
 */
static gboolean
keeper_floor(
	LfDelves     *self,
	const gfloat *near,
	gfloat       *out
){
	LfNavGrid *grid;
	LfEntity *player;
	gfloat feet[3];
	gfloat toward[3];
	gfloat dx;
	gfloat dz;
	gfloat length;
	guint i;

	memcpy(out, near, 3 * sizeof(gfloat));
	player = player_of(self);
	grid = world_of(self) != NULL ? lf_nav_grid_ensure_for_world(world_of(self), NULL) : NULL;
	if (grid == NULL || player == NULL)
		return FALSE;
	lf_entity_get_position(player, feet);
	for (i = 0; i < G_N_ELEMENTS(keeper_radii); i++)
		if (lf_nav_grid_project_near(grid, near, feet, keeper_radii[i], out))
			return TRUE;
	/* --- none near it: a few metres from the player, its way --- */
	dx = near[0] - feet[0];
	dz = near[2] - feet[2];
	length = sqrtf(dx * dx + dz * dz);
	toward[0] = feet[0] + (length > 1e-3f ? dx / length * 4.0f : 0.0f);
	toward[1] = feet[1];
	toward[2] = feet[2] + (length > 1e-3f ? dz / length * 4.0f : 0.0f);
	if (lf_nav_grid_project_near(grid, toward, feet, 8.0f, out))
		return TRUE;
	memcpy(out, near, 3 * sizeof(gfloat));
	return FALSE;
}

/* G2: the session's bots, NULL without a session */
static LfBots *
bots_of(LfDelves *self)
{
	return self->session != NULL ? lf_bots_get_for_session(self->session) : NULL;
}

/* G2: the companion's brain goes (its body stays to the caller) */
static void
drop_brain(LfDelves *self)
{
	LfBots *bots;

	bots = bots_of(self);
	if (self->companion_bot != 0 && bots != NULL)
		(void)lf_bots_remove(bots, self->companion_bot);
	self->companion_bot = 0;
	if (self->companion_actor != NULL)
		lf_body_actor_release(self->companion_actor);
	g_clear_object(&self->companion_actor);
}

/* G2: the bot brain of the companion, NULL when it has none */
static LfBot *
companion_brain(LfDelves *self)
{
	LfBots *bots;

	bots = bots_of(self);
	return self->companion_bot != 0 && bots != NULL ? lf_bots_find(bots, self->companion_bot) : NULL;
}

static void
despawn_companion(LfDelves *self)
{
	LfEnemy *enemy;

	drop_brain(self);
	enemy = lf_delves_get_companion(self);
	if (enemy != NULL && entities_of(self) != NULL)
		lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
	self->companion = 0;
	self->downed = FALSE;
}

static void
spawn_companion(LfDelves *self)
{
	g_autoptr(GError) error = NULL;
	LfEntityManager *entities;
	LfEnemy *enemy;
	gfloat feet[3];

	entities = entities_of(self);
	despawn_companion(self);
	if (entities == NULL || !option_bool(self, "delves-companion", TRUE) || self->run.party > 1)
		return;
	beside_player(self, feet);
	self->spawning = TRUE;
	enemy = lf_entity_manager_spawn_enemy(entities, lf_delve_companion_mobile_id(self->role), feet, &error);
	self->spawning = FALSE;
	if (enemy == NULL) {
		g_message("delves: no companion: %s", error->message);
		return;
	}
	self->companion = lf_entity_get_load_id(LF_ENTITY(enemy));
	apply_companion_stats(self, enemy);
	lf_entity_set_health(LF_ENTITY(enemy), lf_entity_get_max_health(LF_ENTITY(enemy)));
	/*
	 * G2: a bot brain drives it (LfBodyActor, a guest of the session's
	 * LfBots): it walks the space's navigator to its place beside the
	 * player (ladders too with ai.climb-ladders), perceives what it sees,
	 * fights by its role, loots for the player and rests; the delve's own
	 * rules (its numbers, the healer's mending, the tank's taunt, being
	 * downed) stay here
	 */
	if (bots_of(self) != NULL) {
		LfBot *bot;
		LfBotRole role;

		role = self->role == LF_DELVE_ROLE_HEALER ? LF_BOT_ROLE_HEALER
		       : self->role == LF_DELVE_ROLE_TANK ? LF_BOT_ROLE_TANK : LF_BOT_ROLE_DAMAGE;
		self->companion_actor = lf_body_actor_new(self->session, enemy, NULL);
		bot = lf_bots_add_guest(bots_of(self), LF_ACTOR(self->companion_actor), role);
		self->companion_bot = lf_bot_get_id(bot);
	}
	self->downed = FALSE;
	self->heal_clock = 0.0;
	self->taunt_clock = 0.0;
	self->lost_clock = 0.0;
}

LfDelveRole
lf_delves_get_companion_role(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), LF_DELVE_ROLE_DAMAGE);

	return self->role;
}

void
lf_delves_set_companion_role(
	LfDelves    *self,
	LfDelveRole  role
){
	g_return_if_fail(LF_IS_DELVES(self));
	g_return_if_fail(role >= LF_DELVE_ROLE_HEALER && role <= LF_DELVE_ROLE_DAMAGE);

	if (self->role == role)
		return;
	self->role = role;
	/* another figure for another role */
	if (lf_delves_get_companion(self) != NULL && in_instance(self))
		spawn_companion(self);
}

gint64
lf_delves_get_companion_xp(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->companion_xp;
}

gint
lf_delves_get_companion_level(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 1);

	return lf_delve_companion_level(self->companion_xp);
}

gint
lf_delves_add_companion_xp(
	LfDelves *self,
	gint64    xp
){
	LfEnemy *enemy;
	gint before;
	gint after;
	gint level;

	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	if (xp <= 0)
		return 0;
	before = lf_delve_companion_level(self->companion_xp);
	self->companion_xp = MIN(self->companion_xp + xp, G_MAXINT64 / 2);
	after = lf_delve_companion_level(self->companion_xp);
	for (level = before + 1; level <= after; level++) {
		g_autofree gchar *text = NULL;

		text = g_strdup_printf(LF_TR("Your companion reached level %d."), level);
		post(self, text);
		g_signal_emit(self, signals[SIGNAL_COMPANION_LEVELED], 0, level);
	}
	enemy = lf_delves_get_companion(self);
	if (after > before && enemy != NULL)
		apply_companion_stats(self, enemy);
	return after - before;
}

gint
lf_delves_get_talent_rank(
	LfDelves    *self,
	const gchar *talent
){
	gint index;

	g_return_val_if_fail(LF_IS_DELVES(self), -1);

	index = lf_delve_talent_find(talent);
	return index >= 0 ? self->ranks[index] : -1;
}

gint
lf_delves_get_free_talent_points(LfDelves *self)
{
	gint spent;
	guint i;

	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	spent = 0;
	for (i = 0; i < LF_DELVE_TALENT_COUNT; i++)
		spent += self->ranks[i];
	return MAX(0, lf_delve_companion_talent_points(lf_delve_companion_level(self->companion_xp)) - spent);
}

gboolean
lf_delves_spend_talent(
	LfDelves     *self,
	const gchar  *talent,
	GError      **error
){
	LfEnemy *enemy;
	gint index;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	index = lf_delve_talent_find(talent);
	if (index < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no companion talent \"%s\"",
		            talent != NULL ? talent : "(null)");
		return FALSE;
	}
	if (self->ranks[index] >= LF_DELVE_TALENT_MAX_RANK) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "%s is at its highest rank",
		            lf_delve_talent_get_name((guint)index));
		return FALSE;
	}
	if (lf_delves_get_free_talent_points(self) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no talent point to spend");
		return FALSE;
	}
	self->ranks[index]++;
	enemy = lf_delves_get_companion(self);
	if (enemy != NULL)
		apply_companion_stats(self, enemy);
	return TRUE;
}

void
lf_delves_reset_talents(LfDelves *self)
{
	LfEnemy *enemy;

	g_return_if_fail(LF_IS_DELVES(self));

	memset(self->ranks, 0, sizeof(self->ranks));
	enemy = lf_delves_get_companion(self);
	if (enemy != NULL)
		apply_companion_stats(self, enemy);
}

/* =========================================================================
 * Keys and the journey
 * ========================================================================= */

gint
lf_delves_get_keys(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->keys;
}

gint
lf_delves_add_keys(
	LfDelves *self,
	gint      count
){
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	self->keys = CLAMP(self->keys + count, 0, LF_DELVE_MAX_KEYS);
	return self->keys;
}

gint64
lf_delves_get_journey_xp(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->journey_xp;
}

gint
lf_delves_get_journey_level(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return lf_delve_journey_level(self->journey_xp);
}

/* one reward piece of @tier at @item_level into @into (the reward
 * chest's items), or the player's pack when NULL */
static LfItem *
give_piece_into(
	LfDelves          *self,
	LfItemTier         tier,
	gint               item_level,
	LfRandom          *random,
	LfItemCollection  *into
){
	g_autoptr(LfItem) item = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfGear *gear;

	player = player_of(self);
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (player == NULL || templates == NULL)
		return NULL;
	if (lf_random_range(random, 0, 2) == 0)
		item = lf_item_builder_create_random_weapon(templates, lf_entity_get_level(player),
		                                            lf_entity_get_gender(player), random);
	else
		item = lf_item_builder_create_random_armor(templates, lf_entity_get_level(player),
		                                           lf_entity_get_gender(player), random);
	if (item == NULL)
		return NULL;
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL && tier != LF_ITEM_TIER_NONE)
		lf_gear_apply_tier(gear, item, tier, CLAMP(item_level, 1, 100), random);
	return lf_item_collection_add(into != NULL ? into : lf_entity_get_items(player), item);
}

/* one reward piece into the player's pack */
static LfItem *
give_piece(
	LfDelves   *self,
	LfItemTier  tier,
	gint        item_level,
	LfRandom   *random
){
	return give_piece_into(self, tier, item_level, random, NULL);
}

static LfRandom *
reward_random(LfDelves *self)
{
	if (self->run.random != NULL)
		return self->run.random;
	return self->session != NULL ? lf_session_get_random(self->session) : NULL;
}

gint
lf_delves_add_journey_xp(
	LfDelves *self,
	gint64    xp
){
	LfEntity *player;
	gint before;
	gint after;
	gint level;

	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	if (xp <= 0)
		return 0;
	before = lf_delve_journey_level(self->journey_xp);
	self->journey_xp = MIN(self->journey_xp + xp, G_MAXINT64 / 2);
	after = lf_delve_journey_level(self->journey_xp);
	player = player_of(self);
	for (level = before + 1; level <= after; level++) {
		g_autofree gchar *text = NULL;
		LfItemTier tier;
		gint gold;
		gint keys;

		lf_delve_journey_reward(level, &gold, &keys, &tier);
		if (player != NULL)
			lf_entity_set_gold(player, lf_entity_get_gold(player) + gold);
		lf_delves_add_keys(self, keys);
		if (tier != LF_ITEM_TIER_NONE && reward_random(self) != NULL)
			give_piece(self, tier, 5 * level, reward_random(self));
		text = g_strdup_printf(LF_TR("Delve journey level %d: %d gold%s%s."), level, gold,
		                       keys > 0 ? LF_TR(", a key") : "", tier != LF_ITEM_TIER_NONE ? LF_TR(", a cache") : "");
		post(self, text);
		g_signal_emit(self, signals[SIGNAL_JOURNEY_LEVELED], 0, level);
	}
	return after - before;
}

gint
lf_delves_get_best_tier(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->best_tier;
}

gboolean
lf_delves_set_best_tier(
	LfDelves  *self,
	gint       tier,
	GError   **error
){
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (tier < 0 || tier > LF_DELVE_MAX_TIER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: no tier %d (0 .. %d)", tier,
		            LF_DELVE_MAX_TIER);
		return FALSE;
	}
	/* G9: raising it past the tiers completed is a grant, allowed only
	 * with delves.grant-tiers (lowering it is always allowed) */
	if (tier > self->best_tier && !option_bool(self, "delves-grant-tiers", FALSE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "delves: tier %d was never completed (the best is %d; delves.grant-tiers allows a grant)",
		            tier, self->best_tier);
		return FALSE;
	}
	self->best_tier = tier;
	return TRUE;
}

guint
lf_delves_get_completions(
	LfDelves *self,
	gint      tier
){
	guint sum;
	guint i;

	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	if (tier >= LF_DELVE_MIN_TIER && tier <= LF_DELVE_MAX_TIER)
		return self->completions[tier - 1];
	sum = 0;
	for (i = 0; i < LF_DELVE_MAX_TIER; i++)
		sum += self->completions[i];
	return sum;
}

/* =========================================================================
 * A run
 * ========================================================================= */

gboolean
lf_delves_in_run(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	return self->run.active;
}

gint
lf_delves_get_run_tier(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.active ? self->run.tier : 0;
}

guint
lf_delves_get_run_affixes(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.active ? self->run.affixes : 0;
}

gboolean
lf_delves_get_run_bountiful(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	return self->run.active && self->run.bountiful;
}

gboolean
lf_delves_get_run_site(
	LfDelves *self,
	gint     *out_region,
	gint     *out_location
){
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	if (out_region != NULL)
		*out_region = self->run.active ? self->run.region : -1;
	if (out_location != NULL)
		*out_location = self->run.active ? self->run.location : -1;
	return self->run.active;
}

guint
lf_delves_get_run_party(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.active ? self->run.party : 0;
}

guint
lf_delves_get_run_kills(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.kills;
}

guint
lf_delves_get_run_foes(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.foes;
}

guint
lf_delves_get_run_reachable(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.reachable;
}

guint
lf_delves_get_run_objective(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.objective;
}

guint64
lf_delves_get_keeper(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), 0);

	return self->run.keeper;
}

gboolean
lf_delves_is_run_complete(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	return self->run.active && self->run.completed;
}

const gchar *
lf_delves_get_run_rewards(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	return self->rewards;
}

/* a hostile foe of the run (not the companion, not a corpse) */
static gboolean
is_run_foe(
	LfDelves *self,
	LfEntity *entity
){
	return LF_IS_ENEMY(entity) && lf_entity_get_load_id(entity) != self->companion &&
	       lf_enemy_is_hostile(LF_ENEMY(entity)) &&
	       lf_entity_get_team(entity) != LF_MOBILE_TEAM_PLAYER_ALLY;
}

static void
count_foes(LfDelves *self)
{
	LfEntityManager *entities;
	guint count;
	guint i;
	gint share;
	g_autoptr(GError) error = NULL;
	LfNavGrid *grid;
	LfEntity *player;
	gfloat from[3];
	guint reachable;
	gint best_level;

	entities = entities_of(self);
	best_level = -1;
	self->run.keeper_kind = -1;
	player = player_of(self);
	/* the objective counts the foes the entrance's floor reaches (door
	 * links included): Daggerfall's blocks hide many behind levers,
	 * secret walls and water */
	grid = world_of(self) != NULL ? lf_nav_grid_ensure_for_world(world_of(self), &error) : NULL;
	if (player != NULL)
		lf_entity_get_position(player, from);
	count = 0;
	reachable = 0;
	for (i = 0; entities != NULL && i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		gfloat at[3];

		entity = lf_entity_manager_get_entity(entities, i);
		if (lf_entity_is_dead(entity) || !is_run_foe(self, entity))
			continue;
		count++;
		lf_entity_get_position(entity, at);
		if (grid == NULL || player == NULL || lf_nav_grid_is_connected(grid, from, at)) {
			const LfMobileEnemy *definition;

			reachable++;
			/* the keeper is of the strongest kind that walks to the player */
			definition = lf_enemy_get_definition(LF_ENEMY(entity));
			if (definition != NULL && definition->behaviour == LF_MOBILE_BEHAVIOUR_GENERAL &&
			    lf_entity_get_level(entity) > best_level) {
				best_level = lf_entity_get_level(entity);
				self->run.keeper_kind = lf_enemy_get_mobile_id(LF_ENEMY(entity));
			}
		}
	}
	self->run.foes = count;
	self->run.reachable = reachable;
	/* a grid that reaches none (the start off the floor): every foe counts */
	if (reachable == 0)
		reachable = count;
	share = option_int(self, "delves-objective", 60);
	self->run.objective = reachable == 0 ? 0 : MAX(1u, (guint)ceil((gdouble)reachable * (gdouble)share / 100.0));
	self->run.objective = MIN(MIN(self->run.objective, reachable), (guint)LF_DELVES_MAX_OBJECTIVE);
}

/* the delve-started / delve-completed fields every event shares */
static LfHookEvent *
run_event(
	LfDelves    *self,
	LfHookPoint  point
){
	g_autofree gchar *affixes = NULL;
	LfHookEvent *event;

	affixes = lf_delve_affixes_to_string(self->run.affixes);
	event = lf_hook_event_new(point);
	lf_hook_event_set_int(event, "tier", self->run.tier);
	lf_hook_event_set_int(event, "region", self->run.region);
	lf_hook_event_set_int(event, "location", self->run.location);
	lf_hook_event_set_string(event, "name", self->run.name != NULL ? self->run.name : "");
	lf_hook_event_set_string(event, "affixes", affixes);
	lf_hook_event_set_boolean(event, "bountiful", self->run.bountiful);
	lf_hook_event_set_int(event, "party", self->run.party);
	lf_hook_event_set_int(event, "foes", self->run.foes);
	lf_hook_event_set_int(event, "reachable", self->run.reachable);
	lf_hook_event_set_int(event, "objective", self->run.objective);
	lf_hook_event_set_string(event, "role", lf_enum_to_nick(LF_TYPE_DELVE_ROLE, (gint)self->role));
	lf_hook_event_set_int(event, "companion-level", lf_delve_companion_level(self->companion_xp));
	return event;
}

static void summon_keeper(LfDelves *self, gint mobile_id, const gfloat *feet);
static void complete_run(LfDelves *self);

/* enter the run's instance (a new run or a restart after a load) */
static gboolean
enter_run(
	LfDelves  *self,
	GError   **error
){
	g_autofree LfDungeonBlock *layout = NULL;
	LfLocation *location;
	LfWorld *world;
	guint n;
	gboolean ok;

	world = world_of(self);
	location = delve_location(self, self->run.region, self->run.location, error);
	if (location == NULL)
		return FALSE;
	layout = layout_for(self, location, &n, error);
	if (layout == NULL) {
		lf_location_unref(location);
		return FALSE;
	}

	/* --- a fresh instance: the earlier run's records go --- */
	g_free(self->run.space_key);
	self->run.space_key = g_strdup_printf("dungeon:%d,%d:%s", lf_location_get_summary(location)->map_pixel_x,
	                                      lf_location_get_summary(location)->map_pixel_y, run_instance(self));
	forget_space(self, self->run.space_key);
	g_clear_object(&self->run.random);
	self->run.random = lf_random_new((guint64)self->run.seed * 31u + (guint64)self->run.tier);
	/* a finder delve's instance is the group's room: its records are the server's */
	if (self->run.group)
		g_debug("delves: the group's delve %s", self->run.space_key);
	self->run.kills = 0;
	self->run.keeper = 0;
	self->run.completed = FALSE;
	self->run.seconds = 0.0;
	self->run.kill_xp = 0;
	self->run.keeper_called = FALSE;
	self->run.keeper_fell = FALSE;
	self->run.chest = 0;
	self->run.keeper_lost = 0.0;
	self->run.keeper_check = 0.0;
	self->run.keeper_moves = 0;
	self->companion = 0;
	/* G9: the dungeon's hand-made keeper (delves.hand-made-keepers) */
	self->run.keeper_entry = option_bool(self, "delves-hand-made-keepers", TRUE)
	                         ? lf_delve_keeper_for_dungeon(lf_location_get_summary(location)->dungeon_type) : NULL;

	self->run.entering = TRUE;
	ok = lf_world_enter_dungeon_layout(world, location, layout, n, run_instance(self), TRUE, error);
	self->run.entering = FALSE;
	lf_location_unref(location);
	if (!ok)
		return FALSE;
	count_foes(self);
	set_darkness(self, (self->run.affixes & (1u << LF_DELVE_AFFIX_DARKNESS)) != 0);
	spawn_companion(self);
	/* a delve without foes: its keeper waits at the entrance */
	if (self->run.foes == 0) {
		gfloat feet[3];

		beside_player(self, feet);
		summon_keeper(self, FALLBACK_KEEPER, feet);
		if (self->run.keeper == G_MAXUINT64)
			complete_run(self);
	}
	return TRUE;
}

gboolean
lf_delves_start(
	LfDelves  *self,
	gint       region,
	gint       location,
	gint       tier,
	guint      party,
	GError   **error
){
	g_autoptr(GPtrArray) sites = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *text = NULL;
	LfLocation *loc;
	guint week;
	guint i;
	gboolean bountiful;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	/* --- the checks; nothing changes until the instance is entered --- */
	if (!lf_delves_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "delves are off (delves.enabled)");
		return FALSE;
	}
	if (self->run.active) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a delve run is under way (%s, tier %d)",
		            self->run.name != NULL ? self->run.name : "?", self->run.tier);
		return FALSE;
	}
	if (tier < LF_DELVE_MIN_TIER || tier > LF_DELVE_MAX_TIER) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no delve tier %d (1 .. %d)", tier, LF_DELVE_MAX_TIER);
		return FALSE;
	}
	if (!lf_delve_tier_is_open(tier, self->best_tier)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "tier %d opens once tier %d is completed",
		            tier, tier - 1);
		return FALSE;
	}
	if (lf_delve_tier_needs_key(tier) && self->keys <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "tier %d costs a delve key, and none is held", tier);
		return FALSE;
	}
	if (party < 1 || party > LF_DELVE_MAX_PARTY) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a delve takes 1 .. %d members, not %u",
		            LF_DELVE_MAX_PARTY, party);
		return FALSE;
	}
	loc = delve_location(self, region, location, error);
	if (loc == NULL)
		return FALSE;

	/* --- the week's bountiful delve of the region --- */
	week = lf_delves_get_week(self);
	bountiful = FALSE;
	sites = lf_delves_list_region_sites(self, region, NULL);
	for (i = 0; sites != NULL && i < sites->len; i++) {
		const LfDelveSite *site;

		site = (const LfDelveSite *)g_ptr_array_index(sites, i);
		if (site->location == location)
			bountiful = site->bountiful;
	}

	/* --- the run --- */
	run_clear(&self->run);
	self->run.active = TRUE;
	self->run.region = region;
	self->run.location = location;
	self->run.map_id = lf_location_get_summary(loc)->map_id;
	self->run.name = g_strdup(lf_location_get_name(loc));
	self->run.tier = tier;
	self->run.party = party;
	self->run.affixes = lf_delves_affixes_for_tier(self, tier);
	self->run.bountiful = bountiful;
	self->run.seed = lf_delve_layout_seed(self->run.map_id, week);
	lf_location_unref(loc);
	if (!enter_run(self, error)) {
		run_clear(&self->run);
		set_darkness(self, FALSE);
		return FALSE;
	}
	if (lf_delve_tier_needs_key(tier))
		lf_delves_add_keys(self, -1);

	text = g_strdup_printf(LF_TR("Delve: %s, tier %d%s. Slay %u of its %u foes to draw out its keeper."),
	                       self->run.name, tier, bountiful ? LF_TR(" (bountiful)") : "",
	                       self->run.objective, self->run.foes);
	post(self, text);
	if (self->hooks != NULL) {
		event = run_event(self, LF_HOOK_DELVE_STARTED);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_STARTED], 0, tier);
	return TRUE;
}

/* the run is over (left, a new game, a load without it) */
static void
end_run(LfDelves *self)
{
	if (!self->run.active)
		return;
	g_free(self->forget_key);
	self->forget_key = g_strdup(self->run.space_key);
	self->companion = 0;
	self->downed = FALSE;
	run_clear(&self->run);
	set_darkness(self, FALSE);
}

gboolean
lf_delves_start_group(
	LfDelves     *self,
	gint          region,
	gint          location,
	gint          tier,
	guint         party,
	const gchar  *instance,
	guint32       seed,
	guint         size,
	GError      **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *text = NULL;
	LfLocation *loc;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	/* the realm chose the tier and the group: no gates and no keys here */
	if (!lf_delves_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_UNSUPPORTED, "delves are off (delves.enabled)");
		return FALSE;
	}
	if (self->run.active) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "a delve run is under way (%s, tier %d)",
		            self->run.name != NULL ? self->run.name : "?", self->run.tier);
		return FALSE;
	}
	if (tier < LF_DELVE_MIN_TIER || tier > LF_DELVE_MAX_TIER || party < 1 || party > LF_DELVE_MAX_PARTY ||
	    instance == NULL || instance[0] == '\0' || size < 1 || size > 4) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no such group delve (tier %d, %u members)", tier, party);
		return FALSE;
	}
	loc = delve_location(self, region, location, error);
	if (loc == NULL)
		return FALSE;
	run_clear(&self->run);
	self->run.active = TRUE;
	self->run.group = TRUE;
	self->run.instance = g_strdup(instance);
	self->run.size = size;
	self->run.region = region;
	self->run.location = location;
	self->run.map_id = lf_location_get_summary(loc)->map_id;
	self->run.name = g_strdup(lf_location_get_name(loc));
	self->run.tier = tier;
	self->run.party = party;
	self->run.affixes = lf_delves_affixes_for_tier(self, tier);
	self->run.seed = seed;
	lf_location_unref(loc);
	if (!enter_run(self, error)) {
		run_clear(&self->run);
		set_darkness(self, FALSE);
		return FALSE;
	}
	text = g_strdup_printf(LF_TR("Group delve: %s, tier %d, %u strong."), self->run.name, tier, party);
	post(self, text);
	if (self->hooks != NULL) {
		event = run_event(self, LF_HOOK_DELVE_STARTED);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_STARTED], 0, tier);
	return TRUE;
}

/*
 * finder-enter (M19 U19.1): the group finder takes the player into a
 * delve instance: the run starts with the instance's tag, the layout its
 * tag names and the group's size, so the room the client reports is the
 * group's and its layout is the server's.  Not a delve, or delves off:
 * the finder enters the classic dungeon.
 */
static gboolean
on_finder_enter(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfDelves *self;
	LfMapsFile *maps;
	const gchar *tag;
	guint region;
	guint location;
	guint tier;
	guint party;
	guint32 seed;
	guint size;
	gint x;
	gint y;

	self = LF_DELVES(user_data);
	tag = lf_hook_event_get_string(event, "instance");
	if (g_strcmp0(lf_hook_event_get_string(event, "kind"), "delve") != 0 || !lf_delves_is_enabled(self) ||
	    !lf_finder_parse_delve_tag(tag, &tier, &party, &seed, &size))
		return FALSE;
	x = (gint)lf_hook_event_get_int(event, "map-x", -1);
	y = (gint)lf_hook_event_get_int(event, "map-y", -1);
	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	if (maps == NULL || !lf_maps_file_find_location_at_map_pixel(maps, x, y, &region, &location, &error)) {
		g_message("delves: no group delve at %d,%d: %s", x, y, error != NULL ? error->message : "no world");
		return FALSE;
	}
	if (self->run.active)
		lf_delves_leave(self, NULL);
	if (!lf_world_teleport_map_pixel(world_of(self), x, y, LF_ARRIVAL_ORIGIN, &error) ||
	    !lf_delves_start_group(self, (gint)region, (gint)location, (gint)tier, party, tag, seed, size, &error)) {
		g_message("delves: the group delve %s: %s", tag, error->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_delves_leave(
	LfDelves  *self,
	GError   **error
){
	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	if (!self->run.active) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no delve run to leave");
		return FALSE;
	}
	if (in_instance(self)) {
		despawn_companion(self);
		if (!lf_world_exit_interior(world_of(self), error))
			return FALSE;
	}
	end_run(self);
	return TRUE;
}

/*
 * lf_delves_reenter:
 * The run's layout again (the same week's seed), without forgetting the
 * instance's records: the entity manager, the loot, the doors and the
 * automap give back the instance as it was left.
 */
gboolean
lf_delves_reenter(
	LfDelves  *self,
	GError   **error
){
	g_autofree LfDungeonBlock *layout = NULL;
	LfLocation *location;
	guint n;
	gboolean ok;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);

	if (!self->run.active) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no delve run to enter again");
		return FALSE;
	}
	if (in_instance(self))
		return TRUE;
	location = delve_location(self, self->run.region, self->run.location, error);
	if (location == NULL)
		return FALSE;
	layout = layout_for(self, location, &n, error);
	if (layout == NULL) {
		lf_location_unref(location);
		return FALSE;
	}
	self->run.entering = TRUE;
	ok = lf_world_enter_dungeon_layout(world_of(self), location, layout, n, LF_DELVES_INSTANCE, TRUE, error);
	self->run.entering = FALSE;
	lf_location_unref(location);
	if (!ok)
		return FALSE;
	set_darkness(self, (self->run.affixes & (1u << LF_DELVE_AFFIX_DARKNESS)) != 0);
	return TRUE;
}

const gchar *
lf_delves_get_run_space_key(LfDelves *self)
{
	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	return self->run.active ? self->run.space_key : NULL;
}

/* M21 (U21.6): a WoW style death's corpse in the run keeps it while the
 * ghost is outside */
static gboolean
held_by_corpse(LfDelves *self)
{
	return self->session != NULL && self->run.space_key != NULL &&
	       lf_spirit_holds_space(self->session, self->run.space_key);
}

/* the keeper comes where the last foe fell */
static void
summon_keeper(
	LfDelves     *self,
	gint          mobile_id,
	const gfloat *feet
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *id = NULL;
	LfEnemy *keeper;

	self->run.keeper_coming = TRUE;
	keeper = NULL;
	/* G9: a hand-made keeper stands as its own kind when the game has it
	 * (else in the body the delve chose, with its name and powers) */
	if (self->run.keeper_entry != NULL) {
		g_autoptr(GError) own = NULL;

		keeper = lf_entity_manager_spawn_enemy(entities_of(self), self->run.keeper_entry->mobile_id, feet, &own);
		if (keeper == NULL)
			g_debug("delves: %s stands in another body: %s", self->run.keeper_entry->name, own->message);
	}
	if (keeper == NULL)
		keeper = lf_entity_manager_spawn_enemy(entities_of(self), mobile_id, feet, &error);
	self->run.keeper_coming = FALSE;
	if (keeper == NULL) {
		/* no keeper (an unknown kind): the run completes without one */
		g_message("delves: no keeper: %s", error->message);
		self->run.keeper = G_MAXUINT64;
		return;
	}
	self->run.keeper = lf_entity_get_load_id(LF_ENTITY(keeper));
	post(self, LF_TR("The delve's keeper stirs."));
	id = g_strdup_printf("%" G_GUINT64_FORMAT, self->run.keeper);
	g_signal_emit(self, signals[SIGNAL_KEEPER], 0, id);
}

/* the rewards of a completed run */
static void
complete_run(LfDelves *self)
{
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GString) line = NULL;
	LfItemCollection *chest_items;
	LfDelveTier row;
	LfEntity *player;
	LfRandom *random;
	LfItemTier tier;
	gboolean coffer;
	gint gold;
	gint pieces;
	gint keys_before;
	gint64 journey;
	gint i;

	if (self->run.completed)
		return;
	self->run.completed = TRUE;
	lf_delve_tier_get(self->run.tier, &row);
	player = player_of(self);
	random = reward_random(self);
	line = g_string_new(NULL);
	keys_before = self->keys;

	/* --- gear and gold of the tier; the bountiful coffer for a key --- */
	pieces = row.pieces;
	gold = row.gold;
	tier = row.reward_tier;
	coffer = self->run.bountiful && self->keys > 0;
	if (coffer) {
		self->keys--;
		pieces++;
		gold *= 2;
		tier = (LfItemTier)MIN((gint)tier + 1, (gint)LF_ITEM_TIER_LEGENDARY);
	}
	/* G9 (delves.reward-chest): the rewards lie in a chest where the
	 * keeper fell (beside the player without a keeper), not in the pack */
	chest_items = NULL;
	if (option_bool(self, "delves-reward-chest", TRUE) && self->session != NULL &&
	    lf_session_get_loot(self->session) != NULL && lf_session_get_item_templates(self->session) != NULL) {
		g_autoptr(LfItem) purse = NULL;
		LfContainer *chest;
		gfloat at[3];

		if (self->run.keeper_fell)
			memcpy(at, self->run.keeper_feet, sizeof(at));
		else
			beside_player(self, at);
		purse = lf_item_new_gold(lf_session_get_item_templates(self->session), gold);
		if (purse != NULL) {
			chest = lf_loot_system_add_pile(lf_session_get_loot(self->session), purse, at,
			                                LF_TR("Delve reward chest"));
			if (chest != NULL) {
				chest_items = lf_container_get_items(chest);
				self->run.chest = lf_container_get_load_id(chest);
			}
		}
	}
	for (i = 0; random != NULL && i < pieces; i++)
		give_piece_into(self, i == 0 || !coffer ? row.reward_tier : tier, row.item_level + (coffer ? 5 : 0),
		                random, chest_items);
	if (player != NULL && chest_items == NULL)
		lf_entity_set_gold(player, lf_entity_get_gold(player) + gold);
	g_string_append_printf(line, "%d %s piece%s, %d gold", pieces, lf_item_tier_get_label(row.reward_tier),
	                       pieces == 1 ? "" : "s", gold);
	if (chest_items != NULL)
		g_string_append(line, LF_TR(" in the reward chest"));
	if (coffer)
		g_string_append(line, ", the bountiful coffer");
	else if (self->run.bountiful)
		g_string_append(line, " (the bountiful coffer needs a key)");

	/* --- keys, progress, the journey, the companion --- */
	if (self->run.tier >= LF_DELVE_KEY_EARN_TIER)
		lf_delves_add_keys(self, 1);
	if (self->keys > keys_before - (coffer ? 1 : 0))
		g_string_append(line, LF_TR(", a key"));
	self->best_tier = MAX(self->best_tier, self->run.tier);
	self->completions[self->run.tier - 1]++;
	journey = row.journey_xp;
	if (self->run.bountiful)
		journey += journey / 2;
	g_string_append_printf(line, ", %" G_GINT64_FORMAT " journey", journey);
	lf_delves_add_journey_xp(self, journey);
	if (self->run.party <= 1 && option_bool(self, "delves-companion", TRUE))
		lf_delves_add_companion_xp(self, row.companion_xp + self->run.kill_xp);

	g_free(self->rewards);
	self->rewards = g_string_free(g_steal_pointer(&line), FALSE);
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf(LF_TR("Delve complete (tier %d): %s."), self->run.tier, self->rewards);
		post(self, text);
	}
	if (self->hooks != NULL) {
		event = run_event(self, LF_HOOK_DELVE_COMPLETED);
		lf_hook_event_set_int(event, "kills", self->run.kills);
		lf_hook_event_set_double(event, "seconds", self->run.seconds);
		lf_hook_event_set_int(event, "keys", self->keys);
		lf_hook_event_set_int(event, "journey-level", lf_delve_journey_level(self->journey_xp));
		lf_hook_event_set_boolean(event, "coffer", coffer);
		lf_hook_event_set_string(event, "rewards", self->rewards);
		lf_hook_bus_emit(self->hooks, event);
	}
	g_signal_emit(self, signals[SIGNAL_COMPLETED], 0, self->run.tier);
}

/* =========================================================================
 * Hooks: spawns, deaths, blows
 * ========================================================================= */

/* entity-spawned, before foes: the tier's level, health, damage and the
 * affixes' numbers on every fresh foe of the run */
static gboolean
on_spawn_scale(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;
	LfEntity *entity;
	LfEnemy *enemy;
	LfEntity *player;
	gdouble health;
	gdouble damage;
	gint max;

	self = LF_DELVES(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)) || self->spawning || !in_instance(self) ||
	    lf_hook_event_get_boolean(event, "restored", FALSE))
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));
	entity = LF_ENTITY(enemy);
	if (!lf_enemy_is_hostile(enemy) || lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;

	player = player_of(self);
	lf_entity_set_level(entity, lf_delve_tier_foe_level(self->run.tier,
	                                                     player != NULL ? lf_entity_get_level(player) : 1,
	                                                     lf_entity_get_level(entity)));
	health = lf_delve_foe_health_scale(self->run.tier, self->run.party, self->run.affixes,
	                                   self->run.keeper_coming);
	max = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * health), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, max);
	lf_entity_set_health(entity, max);
	damage = lf_delve_foe_damage_scale(self->run.tier, self->run.affixes);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  lf_enemy_get_damage_scale(enemy) * damage);
	if ((self->run.affixes & (1u << LF_DELVE_AFFIX_SWIFT)) != 0)
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_SPEED,
		                                  MIN(100, lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_SPEED) +
		                                           SWIFT_SPEED));
	return FALSE;
}

/* entity-spawned, after foes: the tier's elites and champions, the fire
 * aura affix, the keeper */
static gboolean
on_spawn_promote(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;
	LfDelveTier row;
	LfEnemy *enemy;
	LfFoes *foes;
	LfFoeRank rank;
	gdouble scale;
	guint affixes;
	gint elite;
	gint champion;

	self = LF_DELVES(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)) || self->spawning || !in_instance(self) ||
	    lf_hook_event_get_boolean(event, "restored", FALSE) || self->run.random == NULL)
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));
	foes = lf_foes_get_for_session(self->session);
	if (foes == NULL || !lf_enemy_is_hostile(enemy) || lf_enemy_get_summoner(enemy) != 0 ||
	    lf_entity_get_team(LF_ENTITY(enemy)) == LF_MOBILE_TEAM_PLAYER_ALLY)
		return FALSE;

	/* --- the keeper: a champion with two powers --- */
	scale = lf_enemy_get_damage_scale(enemy);
	if (self->run.keeper_coming) {
		g_autofree gchar *name = NULL;
		const LfDelveKeeper *own;

		own = self->run.keeper_entry;
		affixes = own != NULL ? own->affixes : lf_foe_roll_affixes(KEEPER_POWERS, self->run.random);
		if ((self->run.affixes & (1u << LF_DELVE_AFFIX_FIRE_AURA)) != 0)
			affixes |= 1u << LF_FOE_AFFIX_FIRE_AURA;
		if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
			lf_foes_promote(foes, enemy, LF_FOE_RANK_CHAMPION, affixes);
		else if (own != NULL)
			lf_enemy_set_rank(enemy, LF_FOE_RANK_CHAMPION, affixes, lf_enemy_get_damage_scale(enemy));
		lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
		                  lf_enemy_get_damage_scale(enemy) * scale * (own != NULL ? own->damage_scale : 1.0));
		if (own != NULL) {
			gint health;

			/* G9: a hand-made keeper: its own name, powers and weight */
			health = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(LF_ENTITY(enemy)) * own->health_scale),
			                     1.0, 1000000.0);
			lf_entity_set_max_health(LF_ENTITY(enemy), health);
			lf_entity_set_health(LF_ENTITY(enemy), health);
			name = g_strdup_printf("%s, Keeper of the Delve", own->name);
		} else
			name = g_strdup_printf("%s, Keeper of the Delve", lf_entity_get_name(LF_ENTITY(enemy)));
		lf_entity_set_name(LF_ENTITY(enemy), name);
		return FALSE;
	}
	if (lf_enemy_get_rank(enemy) != LF_FOE_RANK_PLAIN)
		return FALSE;

	/* --- the tier's odds, more with the champions affix --- */
	lf_delve_tier_get(self->run.tier, &row);
	elite = row.elite_chance;
	champion = row.champion_chance;
	if ((self->run.affixes & (1u << LF_DELVE_AFFIX_CHAMPIONS)) != 0) {
		champion *= 2;
		elite += elite / 2;
	}
	rank = lf_foe_roll_rank(lf_entity_get_level(LF_ENTITY(enemy)), 1, elite, champion,
	                        self->run.random, &affixes);
	if ((self->run.affixes & (1u << LF_DELVE_AFFIX_FIRE_AURA)) != 0) {
		if (rank == LF_FOE_RANK_PLAIN && lf_random_range(self->run.random, 0, 1000) < FIRE_AURA_CHANCE)
			rank = LF_FOE_RANK_CHAMPION;
		if (rank == LF_FOE_RANK_CHAMPION)
			affixes |= 1u << LF_FOE_AFFIX_FIRE_AURA;
	}
	if (rank == LF_FOE_RANK_PLAIN)
		return FALSE;
	if (rank == LF_FOE_RANK_CHAMPION && affixes == 0)
		affixes = lf_foe_roll_affixes(1, self->run.random);
	if (lf_foes_promote(foes, enemy, rank, affixes))
		lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
		                  lf_enemy_get_damage_scale(enemy) * scale);
	return FALSE;
}

/* entity-died: kills, the keeper, the completion */
static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;
	LfEntity *entity;
	guint64 load_id;

	self = LF_DELVES(user_data);
	if (!in_instance(self) || lf_hook_event_get_subject(event) == NULL ||
	    !LF_IS_ENTITY(lf_hook_event_get_subject(event)))
		return FALSE;
	entity = LF_ENTITY(lf_hook_event_get_subject(event));
	load_id = lf_entity_get_load_id(entity);
	if (!LF_IS_ENEMY(entity) || load_id == self->companion)
		return FALSE;

	if (self->run.keeper != 0 && load_id == self->run.keeper) {
		lf_entity_get_position(entity, self->run.keeper_feet);
		self->run.keeper_fell = TRUE;
		complete_run(self);
		return FALSE;
	}
	if (!is_run_foe(self, entity) || self->run.completed)
		return FALSE;
	self->run.kills++;
	if (lf_delves_get_companion(self) != NULL)
		self->run.kill_xp += LF_DELVES_KILL_XP;
	if (self->run.keeper == 0 && self->run.kills >= self->run.objective) {
		gfloat feet[3];
		gfloat floor[3];

		lf_entity_get_position(entity, feet);
		/* on floor the player reaches, nearest where it fell (a flyer
		 * falls in mid-air, a foe on a ledge would stand where nobody
		 * walks: keeper_floor()) */
		if (keeper_floor(self, feet, floor))
			memcpy(feet, floor, sizeof(floor));
		summon_keeper(self, self->run.keeper_kind >= 0 ? self->run.keeper_kind
		                                               : lf_enemy_get_mobile_id(LF_ENEMY(entity)), feet);
		if (self->run.keeper == G_MAXUINT64)
			complete_run(self);
	}
	return FALSE;
}

/* damage: the companion's blows and the ones it takes, the healer's ward */
static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelveCompanionStats stats;
	LfDelves *self;
	LfEnemy *companion;
	GObject *subject;
	gint64 amount;
	gint64 attacker;
	gdouble scaled;

	self = LF_DELVES(user_data);
	companion = in_instance(self) ? lf_delves_get_companion(self) : NULL;
	if (companion == NULL)
		return FALSE;
	amount = lf_hook_event_get_int(event, "amount", 0);
	if (amount <= 0)
		return FALSE;
	lf_delves_get_companion_stats(self, &stats);
	attacker = lf_hook_event_has_field(event, "attacker-load-id")
	           ? lf_hook_event_get_int(event, "attacker-load-id", 0) : 0;
	subject = lf_hook_event_get_subject(event);
	scaled = (gdouble)amount;

	if (subject == G_OBJECT(companion)) {
		/* the player's stray blows never hurt it; a downed one takes nothing */
		if (attacker == PLAYER_LOAD_ID || self->downed) {
			lf_hook_event_set_int(event, "amount", 0);
			return FALSE;
		}
		scaled *= stats.damage_taken;
		/* it never dies: at its last hit point it goes down */
		if (scaled >= (gdouble)lf_entity_get_health(LF_ENTITY(companion))) {
			scaled = (gdouble)MAX(0, lf_entity_get_health(LF_ENTITY(companion)) - 1);
			self->downed = TRUE;
			self->downed_left = LF_DELVES_DOWNED_SECONDS;
			post(self, LF_TR("Your companion is down."));
		}
		lf_hook_event_set_int(event, "amount", (gint64)round(scaled));
		return FALSE;
	}
	if (attacker != 0 && (guint64)attacker == self->companion && self->downed) {
		lf_hook_event_set_int(event, "amount", 0);
		return FALSE;
	}
	if (subject != NULL && LF_IS_PLAYER(subject) && !self->downed && stats.player_ward < 1.0)
		lf_hook_event_set_int(event, "amount", (gint64)MAX(1.0, round(scaled * stats.player_ward)));
	return FALSE;
}

/* =========================================================================
 * The companion's tick
 * ========================================================================= */

static void
companion_tick(
	LfDelves *self,
	gdouble   delta
){
	LfDelveCompanionStats stats;
	LfEntityManager *entities;
	LfEnemyAi *ai;
	LfEntity *target;
	LfEntity *player;
	LfEntity *body;
	LfEnemy *companion;
	gfloat distance;
	guint i;

	companion = lf_delves_get_companion(self);
	player = player_of(self);
	entities = entities_of(self);
	if (companion == NULL || player == NULL || entities == NULL)
		return;
	body = LF_ENTITY(companion);
	lf_delves_get_companion_stats(self, &stats);

	/* --- always on the player's side --- */
	lf_entity_set_team(body, LF_MOBILE_TEAM_PLAYER_ALLY);
	lf_enemy_set_hostile(companion, FALSE);
	ai = lf_enemy_get_ai(companion);
	target = ai != NULL ? lf_enemy_ai_get_target(ai) : NULL;
	if (target != NULL && (LF_IS_PLAYER(target) || lf_entity_is_dead(target))) {
		lf_enemy_ai_set_target(ai, NULL);
		target = NULL;
	}

	/* --- down: no fighting until it rises (its brain holds) --- */
	if (self->downed) {
		self->downed_left -= delta;
		if (ai != NULL)
			lf_enemy_ai_set_target(ai, NULL);
		if (companion_brain(self) != NULL) {
			lf_bot_set_command(companion_brain(self), LF_BOT_COMMAND_HOLD);
			lf_actor_engage(LF_ACTOR(self->companion_actor), NULL, 0.0f);
			lf_actor_move_to(LF_ACTOR(self->companion_actor), NULL, 0.0f, FALSE);
		}
		if (self->downed_left > 0.0)
			return;
		if (companion_brain(self) != NULL)
			lf_bot_set_command(companion_brain(self), LF_BOT_COMMAND_FOLLOW);
		self->downed = FALSE;
		lf_entity_set_health(body, MAX(1, lf_entity_get_max_health(body) / 2));
		post(self, LF_TR("Your companion is back on its feet."));
	}

	/* --- the healer's mending --- */
	if (stats.heal_fraction > 0.0) {
		self->heal_clock += delta;
		if (self->heal_clock >= stats.heal_seconds) {
			gboolean healed;

			healed = FALSE;
			if ((gdouble)lf_entity_get_health(player) < HEAL_BELOW * (gdouble)lf_entity_get_max_health(player)) {
				lf_entity_set_health(player, MIN(lf_entity_get_max_health(player), lf_entity_get_health(player) +
				                     MAX(1, (gint)round(stats.heal_fraction * lf_entity_get_max_health(player)))));
				healed = TRUE;
			}
			if ((gdouble)lf_entity_get_health(body) < HEAL_BELOW * (gdouble)lf_entity_get_max_health(body)) {
				lf_entity_set_health(body, MIN(lf_entity_get_max_health(body), lf_entity_get_health(body) +
				                     MAX(1, (gint)round(stats.heal_fraction * lf_entity_get_max_health(body)))));
				healed = TRUE;
			}
			if (healed)
				self->heal_clock = 0.0;
		}
	}

	/* --- the tank's taunt: foes near it after the player turn on it --- */
	if (stats.taunt_seconds > 0.0) {
		self->taunt_clock += delta;
		if (self->taunt_clock >= stats.taunt_seconds) {
			self->taunt_clock = 0.0;
			for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
				LfEntity *foe;
				LfEnemyAi *foe_ai;

				foe = lf_entity_manager_get_entity(entities, i);
				if (foe == body || lf_entity_is_dead(foe) || !is_run_foe(self, foe) ||
				    distance_between(foe, body) > stats.taunt_range)
					continue;
				foe_ai = lf_enemy_get_ai(LF_ENEMY(foe));
				if (foe_ai != NULL && lf_enemy_ai_get_target(foe_ai) == player)
					lf_enemy_ai_set_target(foe_ai, body);
			}
		}
	}

	/* --- following: nothing to fight, keep near the player; a fight
	 * that drew it too far away is left (the player's leash) --- */
	distance = distance_between(body, player);
	if (target != NULL && distance > LF_DELVES_CATCH_UP_DISTANCE && ai != NULL) {
		lf_enemy_ai_set_target(ai, NULL);
		target = NULL;
	}
	if (target != NULL)
		return;
	if (ai != NULL && distance > LF_DELVES_FOLLOW_DISTANCE && !lf_enemy_ai_can_see(ai, entities, player))
		self->lost_clock += delta;
	else
		self->lost_clock = 0.0;
	if (distance > LF_DELVES_CATCH_UP_DISTANCE || self->lost_clock > LOST_SECONDS) {
		gfloat feet[3];

		beside_player(self, feet);
		lf_entity_set_position(body, feet);
		self->lost_clock = 0.0;
	} else if (companion_brain(self) != NULL) {
		/* G2: its brain walks it to its place along the navigator */
	} else if (distance > LF_DELVES_FOLLOW_DISTANCE) {
		gfloat from[3];
		gfloat to[3];
		gfloat step;
		gfloat flat;

		lf_entity_get_position(body, from);
		lf_entity_get_position(player, to);
		flat = sqrtf((to[0] - from[0]) * (to[0] - from[0]) + (to[2] - from[2]) * (to[2] - from[2]));
		if (flat > 0.01f) {
			step = MIN(FOLLOW_SPEED * (gfloat)delta, flat - LF_DELVES_FOLLOW_DISTANCE * 0.8f);
			if (step > 0.0f) {
				from[0] += (to[0] - from[0]) / flat * step;
				from[2] += (to[2] - from[2]) / flat * step;
				lf_entity_set_position(body, from);
				lf_entity_set_yaw(body, atan2f(to[0] - from[0], to[2] - from[2]) * (gfloat)(180.0 / G_PI));
			}
		}
	}
}

/* G9: a run saved inside comes back as it was: the same layout (its
 * saved seed), the instance's records kept (lf_delves_reenter()), the
 * player where it stood, the counts, the keeper and the companion */
static gboolean
resume_run(
	LfDelves  *self,
	GError   **error
){
	LfEntity *player;
	LfLocation *location;

	location = delve_location(self, self->run.region, self->run.location, error);
	if (location == NULL)
		return FALSE;
	g_free(self->run.space_key);
	self->run.space_key = g_strdup_printf("dungeon:%d,%d:%s", lf_location_get_summary(location)->map_pixel_x,
	                                      lf_location_get_summary(location)->map_pixel_y, run_instance(self));
	self->run.keeper_entry = option_bool(self, "delves-hand-made-keepers", TRUE)
	                         ? lf_delve_keeper_for_dungeon(lf_location_get_summary(location)->dungeon_type) : NULL;
	lf_location_unref(location);
	g_clear_object(&self->run.random);
	self->run.random = lf_random_new((guint64)self->run.seed * 31u + (guint64)self->run.tier);
	if (!lf_delves_reenter(self, error))
		return FALSE;
	self->run.resume = FALSE;
	player = player_of(self);
	if (player != NULL) {
		lf_session_teleport_player(self->session, self->run.resume_feet);
		lf_entity_set_yaw(player, self->run.resume_yaw);
	}
	/* the keeper and the companion as they were saved (gone: none) */
	if (self->run.keeper != 0 && self->run.keeper != G_MAXUINT64 &&
	    lf_entity_manager_find(entities_of(self), self->run.keeper) == NULL)
		self->run.keeper = 0;
	self->companion = 0;
	if (self->run.resume_companion != 0 && lf_entity_manager_find(entities_of(self), self->run.resume_companion) != NULL)
		self->companion = self->run.resume_companion;
	else
		spawn_companion(self);
	return TRUE;
}

/* G9: a hand-made keeper at half health calls its minions (once) */
static void
keeper_tick(LfDelves *self)
{
	LfEntity *keeper;
	LfEntity *player;
	gfloat feet[3];
	gint i;

	if (self->run.keeper_entry == NULL || self->run.keeper_called || self->run.keeper == 0 ||
	    self->run.keeper == G_MAXUINT64 || entities_of(self) == NULL)
		return;
	keeper = lf_entity_manager_find(entities_of(self), self->run.keeper);
	if (keeper == NULL || lf_entity_is_dead(keeper) ||
	    lf_entity_get_health(keeper) * 2 > lf_entity_get_max_health(keeper))
		return;
	self->run.keeper_called = TRUE;
	player = player_of(self);
	lf_entity_get_position(keeper, feet);
	for (i = 0; i < LF_DELVE_KEEPER_MINIONS; i++) {
		g_autoptr(GError) error = NULL;
		LfEnemy *minion;
		gfloat at[3];

		at[0] = feet[0] + (i == 0 ? 1.5f : -1.5f);
		at[1] = feet[1];
		at[2] = feet[2];
		minion = lf_entity_manager_spawn_enemy(entities_of(self), self->run.keeper_entry->minion_id, at, &error);
		if (minion == NULL)
			minion = lf_entity_manager_spawn_enemy(entities_of(self), lf_enemy_get_mobile_id(LF_ENEMY(keeper)), at,
			                                       NULL);
		if (minion == NULL)
			break;
		lf_enemy_set_summoner(minion, self->run.keeper);
		lf_enemy_set_hostile(minion, TRUE);
		if (player != NULL && lf_enemy_get_ai(minion) != NULL)
			lf_enemy_ai_set_target(lf_enemy_get_ai(minion), player);
	}
	{
		g_autofree gchar *text = NULL;

		text = g_strdup_printf(LF_TR("%s calls for aid!"), self->run.keeper_entry->name);
		post(self, text);
	}
}

/*
 * keeper_reach_tick:
 * The gaps batch 2 integration: a keeper that stands where the player's
 * walk cannot reach (it dropped off a ledge, a flyer settled in a pit)
 * for KEEPER_LOST_SECONDS is placed again on floor the player reaches
 * (keeper_floor(), nearest where it stands), at most KEEPER_MOVES times a
 * run.  Looks every KEEPER_CHECK_SECONDS; nothing without a walk grid.
 */
static void
keeper_reach_tick(
	LfDelves *self,
	gdouble   delta
){
	LfEntity *keeper;
	LfEntity *player;
	LfNavGrid *grid;
	gfloat at[3];
	gfloat feet[3];
	gfloat floor[3];

	if (self->run.keeper == 0 || self->run.keeper == G_MAXUINT64 || self->run.completed ||
	    self->run.keeper_moves >= KEEPER_MOVES || entities_of(self) == NULL)
		return;
	self->run.keeper_check -= delta;
	if (self->run.keeper_check > 0.0)
		return;
	self->run.keeper_check = KEEPER_CHECK_SECONDS;
	keeper = lf_entity_manager_find(entities_of(self), self->run.keeper);
	player = player_of(self);
	grid = world_of(self) != NULL ? lf_nav_grid_ensure_for_world(world_of(self), NULL) : NULL;
	if (keeper == NULL || lf_entity_is_dead(keeper) || player == NULL || grid == NULL)
		return;
	lf_entity_get_position(keeper, at);
	lf_entity_get_position(player, feet);
	/* the player off the floor (a jump, a swim) says nothing of the keeper */
	if (lf_nav_grid_get_region(grid, feet) == 0 || lf_nav_grid_is_connected(grid, feet, at)) {
		self->run.keeper_lost = 0.0;
		return;
	}
	self->run.keeper_lost += KEEPER_CHECK_SECONDS;
	if (self->run.keeper_lost < KEEPER_LOST_SECONDS)
		return;
	self->run.keeper_lost = 0.0;
	self->run.keeper_moves++;
	if (!keeper_floor(self, at, floor))
		return;
	lf_entity_set_position(keeper, floor);
	g_debug("delves: the keeper stood out of reach; placed again at %.1f %.1f %.1f", floor[0], floor[1], floor[2]);
}

void
lf_delves_update(
	LfDelves *self,
	gdouble   delta
){
	g_return_if_fail(LF_IS_DELVES(self));

	/* --- a left instance's records go once the space has changed --- */
	if (self->forget_key != NULL && !in_instance(self)) {
		forget_space(self, self->forget_key);
		g_clear_pointer(&self->forget_key, g_free);
	}

	/* --- a load inside a delve: the run starts again at the entrance --- */
	if (self->run.active && self->run.restart) {
		g_autoptr(GError) error = NULL;

		self->run.restart = FALSE;
		if (self->run.resume && lf_delves_is_enabled(self)) {
			if (resume_run(self, &error)) {
				post(self, LF_TR("You are back in the delve."));
				return;
			}
			/* the instance cannot come back: the run starts again */
			g_message("delves: the saved run cannot resume (%s): it starts again", error->message);
			g_clear_error(&error);
			self->run.resume = FALSE;
			self->run.seed = lf_delve_layout_seed(self->run.map_id, lf_delves_get_week(self));
		}
		if (!lf_delves_is_enabled(self) || !enter_run(self, &error)) {
			g_message("delves: the saved run cannot restart: %s",
			          error != NULL ? error->message : "delves are off");
			run_clear(&self->run);
			set_darkness(self, FALSE);
		} else {
			post(self, LF_TR("The delve stirs anew."));
		}
		return;
	}

	/* --- M21 (U21.6): a run kept for a ghost outside ends once the corpse
	 * no longer holds it (the ghost rose elsewhere) --- */
	if (self->run.active && !self->run.entering && !in_instance(self) && !held_by_corpse(self)) {
		end_run(self);
		return;
	}
	if (!in_instance(self))
		return;
	self->run.seconds += delta;
	keeper_tick(self);
	keeper_reach_tick(self, delta);
	companion_tick(self, delta);
}

/* post-update: the tick */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_delves_update(LF_DELVES(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* space-changed: leaving the instance ends the run */
static gboolean
on_space(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;

	(void)event;
	self = LF_DELVES(user_data);
	if (self->run.active && !self->run.entering && !self->run.restart && !in_instance(self) &&
	    !held_by_corpse(self))
		end_run(self);
	return FALSE;
}

/* every character starts with no delves done */
static void
reset_progress(LfDelves *self)
{
	end_run(self);
	g_clear_pointer(&self->forget_key, g_free);
	self->best_tier = 0;
	memset(self->completions, 0, sizeof(self->completions));
	self->keys = 0;
	self->journey_xp = 0;
	self->role = LF_DELVE_ROLE_DAMAGE;
	self->companion_xp = 0;
	memset(self->ranks, 0, sizeof(self->ranks));
	g_clear_pointer(&self->rewards, g_free);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	reset_progress(LF_DELVES(user_data));
	return FALSE;
}

/* after the sections: a save without "delves" (before M12) has none done */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDelves *self;

	(void)event;
	self = LF_DELVES(user_data);
	if (!self->section_seen)
		reset_progress(self);
	self->section_seen = FALSE;
	return FALSE;
}

/* =========================================================================
 * Saves
 * ========================================================================= */

GVariant *
lf_delves_save_state(LfDelves *self)
{
	GVariantBuilder builder;
	GVariantBuilder talents;
	GVariantBuilder done;
	guint i;

	g_return_val_if_fail(LF_IS_DELVES(self), NULL);

	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "best-tier", g_variant_new_int32(self->best_tier));
	g_variant_builder_init(&done, G_VARIANT_TYPE("ai"));
	for (i = 0; i < LF_DELVE_MAX_TIER; i++)
		g_variant_builder_add(&done, "i", (gint32)self->completions[i]);
	g_variant_builder_add(&builder, "{sv}", "completions", g_variant_builder_end(&done));
	g_variant_builder_add(&builder, "{sv}", "keys", g_variant_new_int32(self->keys));
	g_variant_builder_add(&builder, "{sv}", "journey-xp", g_variant_new_int64(self->journey_xp));
	g_variant_builder_add(&builder, "{sv}", "companion-role",
	                      g_variant_new_string(lf_enum_to_nick(LF_TYPE_DELVE_ROLE, (gint)self->role)));
	g_variant_builder_add(&builder, "{sv}", "companion-xp", g_variant_new_int64(self->companion_xp));
	g_variant_builder_init(&talents, G_VARIANT_TYPE("a{si}"));
	for (i = 0; i < LF_DELVE_TALENT_COUNT; i++)
		if (self->ranks[i] > 0)
			g_variant_builder_add(&talents, "{si}", lf_delve_talent_get_id(i), (gint32)self->ranks[i]);
	g_variant_builder_add(&builder, "{sv}", "talents", g_variant_builder_end(&talents));

	/* a finder delve is the realm's: a save never restarts it alone */
	if (self->run.active && !self->run.group) {
		g_autofree gchar *affixes = NULL;
		GVariantBuilder run;

		affixes = lf_delve_affixes_to_string(self->run.affixes);
		g_variant_builder_init(&run, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&run, "{sv}", "region", g_variant_new_int32(self->run.region));
		g_variant_builder_add(&run, "{sv}", "location", g_variant_new_int32(self->run.location));
		g_variant_builder_add(&run, "{sv}", "tier", g_variant_new_int32(self->run.tier));
		g_variant_builder_add(&run, "{sv}", "party", g_variant_new_int32((gint32)self->run.party));
		g_variant_builder_add(&run, "{sv}", "affixes", g_variant_new_string(affixes));
		g_variant_builder_add(&run, "{sv}", "bountiful", g_variant_new_boolean(self->run.bountiful));
		g_variant_builder_add(&run, "{sv}", "completed", g_variant_new_boolean(self->run.completed));
		/* G9 (delves section 2): inside the instance the run resumes where
		 * the player stood, its foes as they were (their records are the
		 * entities section's, under the instance's space key) */
		g_variant_builder_add(&run, "{sv}", "resume", g_variant_new_boolean(in_instance(self)));
		if (in_instance(self)) {
			LfEntity *player;
			gfloat feet[3];
			gfloat yaw;

			player = player_of(self);
			feet[0] = feet[1] = feet[2] = 0.0f;
			yaw = 0.0f;
			if (player != NULL) {
				lf_entity_get_position(player, feet);
				yaw = lf_entity_get_yaw(player);
			}
			g_variant_builder_add(&run, "{sv}", "seed", g_variant_new_uint32(self->run.seed));
			g_variant_builder_add(&run, "{sv}", "foes", g_variant_new_int32((gint32)self->run.foes));
			g_variant_builder_add(&run, "{sv}", "reachable", g_variant_new_int32((gint32)self->run.reachable));
			g_variant_builder_add(&run, "{sv}", "objective", g_variant_new_int32((gint32)self->run.objective));
			g_variant_builder_add(&run, "{sv}", "kills", g_variant_new_int32((gint32)self->run.kills));
			g_variant_builder_add(&run, "{sv}", "keeper-kind", g_variant_new_int32(self->run.keeper_kind));
			g_variant_builder_add(&run, "{sv}", "keeper", g_variant_new_uint64(self->run.keeper));
			g_variant_builder_add(&run, "{sv}", "keeper-called", g_variant_new_boolean(self->run.keeper_called));
			g_variant_builder_add(&run, "{sv}", "seconds", g_variant_new_double(self->run.seconds));
			g_variant_builder_add(&run, "{sv}", "kill-xp", g_variant_new_int64(self->run.kill_xp));
			g_variant_builder_add(&run, "{sv}", "companion", g_variant_new_uint64(self->companion));
			g_variant_builder_add(&run, "{sv}", "feet", g_variant_new("(ddd)", (gdouble)feet[0], (gdouble)feet[1],
			                                                          (gdouble)feet[2]));
			g_variant_builder_add(&run, "{sv}", "yaw", g_variant_new_double((gdouble)yaw));
		}
		g_variant_builder_add(&builder, "{sv}", "run", g_variant_builder_end(&run));
	}
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* an integer field, or the fallback when absent; FALSE for a wrong type */
static gboolean
read_int(
	GVariant     *state,
	const gchar  *key,
	gint64        fallback,
	gint64       *out,
	GError      **error
){
	g_autoptr(GVariant) value = NULL;

	*out = fallback;
	value = g_variant_lookup_value(state, key, NULL);
	if (value == NULL)
		return TRUE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		*out = g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		*out = g_variant_get_int64(value);
	else {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: \"%s\" is %s, not an integer",
		            key, g_variant_get_type_string(value));
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_delves_restore_state(
	LfDelves  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) completions = NULL;
	g_autoptr(GVariant) talents = NULL;
	g_autoptr(GVariant) run = NULL;
	gint ranks[LF_DELVE_TALENT_COUNT];
	guint done[LF_DELVE_MAX_TIER];
	const gchar *nick;
	gint64 best;
	gint64 keys;
	gint64 journey;
	gint64 cxp;
	gint role;
	guint i;
	Run restored;

	g_return_val_if_fail(LF_IS_DELVES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	/* --- read and check everything first --- */
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: the state is %s, not a{sv}",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	if (!read_int(state, "best-tier", 0, &best, error) || !read_int(state, "keys", 0, &keys, error) ||
	    !read_int(state, "journey-xp", 0, &journey, error) ||
	    !read_int(state, "companion-xp", 0, &cxp, error))
		return FALSE;
	if (best < 0 || best > LF_DELVE_MAX_TIER || keys < 0 || journey < 0 || cxp < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "delves: a value out of range (best tier %" G_GINT64_FORMAT ", keys %" G_GINT64_FORMAT
		            ", journey %" G_GINT64_FORMAT ", companion %" G_GINT64_FORMAT ")", best, keys, journey, cxp);
		return FALSE;
	}
	role = LF_DELVE_ROLE_DAMAGE;
	if (g_variant_lookup(state, "companion-role", "&s", &nick) &&
	    !lf_enum_from_nick(LF_TYPE_DELVE_ROLE, nick, &role)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: unknown companion role \"%s\"", nick);
		return FALSE;
	}
	memset(done, 0, sizeof(done));
	completions = g_variant_lookup_value(state, "completions", G_VARIANT_TYPE("ai"));
	for (i = 0; completions != NULL && i < g_variant_n_children(completions) && i < LF_DELVE_MAX_TIER; i++) {
		gint32 count;

		g_variant_get_child(completions, i, "i", &count);
		done[i] = (guint)MAX(count, 0);
	}
	memset(ranks, 0, sizeof(ranks));
	talents = g_variant_lookup_value(state, "talents", G_VARIANT_TYPE("a{si}"));
	if (talents != NULL) {
		GVariantIter iter;
		const gchar *id;
		gint32 rank;

		g_variant_iter_init(&iter, talents);
		while (g_variant_iter_next(&iter, "{&si}", &id, &rank)) {
			gint index;

			index = lf_delve_talent_find(id);
			if (index < 0) {
				/* a talent of a later release: its point comes back */
				g_message("delves: unknown companion talent \"%s\" refunded", id);
				continue;
			}
			ranks[index] = CLAMP(rank, 0, LF_DELVE_TALENT_MAX_RANK);
		}
	}
	memset(&restored, 0, sizeof(restored));
	run = g_variant_lookup_value(state, "run", G_VARIANT_TYPE_VARDICT);
	if (run != NULL) {
		gint64 region;
		gint64 location;
		gint64 tier;
		gint64 party;
		const gchar *affixes;
		gboolean flag;

		if (!read_int(run, "region", -1, &region, error) || !read_int(run, "location", -1, &location, error) ||
		    !read_int(run, "tier", 0, &tier, error) || !read_int(run, "party", 1, &party, error))
			return FALSE;
		if (region < 0 || location < 0 || tier < LF_DELVE_MIN_TIER || tier > LF_DELVE_MAX_TIER ||
		    party < 1 || party > LF_DELVE_MAX_PARTY) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: a broken run record");
			return FALSE;
		}
		restored.region = (gint)region;
		restored.location = (gint)location;
		restored.tier = (gint)tier;
		restored.party = (guint)party;
		if (g_variant_lookup(run, "affixes", "&s", &affixes) &&
		    !lf_delve_affixes_from_string(affixes, &restored.affixes, error))
			return FALSE;
		if (g_variant_lookup(run, "bountiful", "b", &flag))
			restored.bountiful = flag;
		if (g_variant_lookup(run, "completed", "b", &flag))
			restored.completed = flag;
		/* G9: a run saved inside resumes (section 2; the step 1 -> 2
		 * writes "resume" false for an older run, which restarts) */
		if (g_variant_lookup(run, "resume", "b", &flag) && flag) {
			gint64 foes;
			gint64 reachable;
			gint64 objective;
			gint64 kills;
			gint64 kind;
			gdouble x;
			gdouble y;
			gdouble z;
			gdouble yaw;

			if (!read_int(run, "foes", -1, &foes, error) || !read_int(run, "reachable", -1, &reachable, error) ||
			    !read_int(run, "objective", -1, &objective, error) || !read_int(run, "kills", -1, &kills, error) ||
			    !read_int(run, "keeper-kind", -1, &kind, error) || !read_int(run, "kill-xp", 0, &restored.kill_xp, error))
				return FALSE;
			if (foes < 0 || reachable < 0 || objective < 0 || kills < 0 || reachable > foes ||
			    !g_variant_lookup(run, "seed", "u", &restored.seed) ||
			    !g_variant_lookup(run, "keeper", "t", &restored.keeper) ||
			    !g_variant_lookup(run, "seconds", "d", &restored.seconds) ||
			    !g_variant_lookup(run, "companion", "t", &restored.resume_companion) ||
			    !g_variant_lookup(run, "feet", "(ddd)", &x, &y, &z) ||
			    !g_variant_lookup(run, "yaw", "d", &yaw) || !isfinite(restored.seconds) || restored.seconds < 0.0 ||
			    !isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "delves: a broken run to resume");
				return FALSE;
			}
			restored.resume_feet[0] = (gfloat)x;
			restored.resume_feet[1] = (gfloat)y;
			restored.resume_feet[2] = (gfloat)z;
			restored.resume_yaw = (gfloat)yaw;
			restored.foes = (guint)foes;
			restored.reachable = (guint)reachable;
			restored.objective = (guint)objective;
			restored.kills = (guint)kills;
			restored.keeper_kind = (gint)kind;
			if (g_variant_lookup(run, "keeper-called", "b", &flag))
				restored.keeper_called = flag;
			restored.resume = TRUE;
		}
	}

	/* --- apply --- */
	end_run(self);
	self->best_tier = (gint)best;
	memcpy(self->completions, done, sizeof(done));
	self->keys = (gint)MIN(keys, (gint64)LF_DELVE_MAX_KEYS);
	self->journey_xp = journey;
	self->role = (LfDelveRole)role;
	self->companion_xp = cxp;
	memcpy(self->ranks, ranks, sizeof(ranks));
	/* points beyond what the level gives (a hand-edited save) go back */
	if (lf_delves_get_free_talent_points(self) == 0) {
		gint spent;

		spent = 0;
		for (i = 0; i < LF_DELVE_TALENT_COUNT; i++)
			spent += self->ranks[i];
		if (spent > lf_delve_companion_talent_points(lf_delve_companion_level(cxp)))
			memset(self->ranks, 0, sizeof(self->ranks));
	}
	/* an unfinished run starts again at the entrance next update; a
	 * completed one is over (its rewards were given) */
	if (run != NULL && !restored.completed) {
		self->run = restored;
		self->run.active = TRUE;
		self->run.restart = TRUE;
		if (!restored.resume)
			self->run.seed = 0;
		{
			LfLocation *loc;

			loc = delve_location(self, restored.region, restored.location, NULL);
			if (loc != NULL) {
				self->run.map_id = lf_location_get_summary(loc)->map_id;
				self->run.name = g_strdup(lf_location_get_name(loc));
				lf_location_unref(loc);
			}
		}
		/* a resumed run keeps the layout it was saved in (the week may
		 * have turned since) */
		if (!restored.resume)
			self->run.seed = lf_delve_layout_seed(self->run.map_id, lf_delves_get_week(self));
	}
	return TRUE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_delves_save_state(LF_DELVES(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfDelves *self;

	(void)error;
	self = LF_DELVES(user_data);
	self->section_seen = TRUE;
	/* a broken section costs the delve progress, never the character */
	if (!lf_delves_restore_state(self, state, &local)) {
		g_message("delves: save section skipped: %s", local->message);
		reset_progress(self);
	}
	return TRUE;
}

/* =========================================================================
 * Attach
 * ========================================================================= */

LfDelves *
lf_delves_attach(LfSession *session)
{
	LfDelves *self;
	LfSaveGame *save;
	const gchar *owner;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_delves_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfDelves *)g_object_new(LF_TYPE_DELVES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), DELVES_DATA_KEY, self, g_object_unref);
	owner = LF_DELVES_HOOK_OWNER;
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_SCALE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED, owner,
			on_spawn_scale, self, NULL, SCALE_PRIORITY);
		self->hook_ids[HOOK_PROMOTE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED, owner,
			on_spawn_promote, self, NULL, PROMOTE_PRIORITY);
		self->hook_ids[HOOK_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED, owner,
			on_died, self, NULL, 0);
		self->hook_ids[HOOK_DAMAGE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE, owner,
			on_damage, self, NULL, DAMAGE_PRIORITY);
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, owner,
			on_post_update, self, NULL, 0);
		self->hook_ids[HOOK_SPACE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, owner,
			on_space, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, owner,
			on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, owner,
			on_load, self, NULL, 0);
		/* M19 (U19.1): the group finder's delves */
		self->hook_ids[HOOK_FINDER] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_FINDER_ENTER, owner,
			on_finder_enter, self, NULL, 0);
		/* G9: the placed boards and stones, before the bulletin boards */
		self->hook_ids[HOOK_ACTIVATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE, owner,
			on_activate, self, NULL, -10);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_DELVES_SAVE_SECTION, LF_SAVE_VERSION_DELVES,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfDelves *
lf_delves_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfDelves *)g_object_get_data(G_OBJECT(session), DELVES_DATA_KEY);
}
