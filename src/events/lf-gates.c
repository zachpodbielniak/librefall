/*
 * lf-gates.c - Oblivion gates: a timed world event near towns
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.4 (docs/events/gates.org).  Our own design, inspired by
 * the Oblivion gates of The Elder Scrolls IV; no code or data of that
 * game.  The parts:
 *
 * - the scheduler: game time in windows of gates.interval-hours; each
 *   window's draw is a hash of the seed and the window (pure,
 *   lf_gates_schedule_window()), consumed in order; a gate opens only
 *   when none is open and the cooldown has passed, at a town of the
 *   region the player is in (lf_gates_pick_town());
 * - the open gate: its town, its times, its raids, its plane (a custom
 *   dungeon grown on the first visit), the sigil and the warden;
 * - the portal: south of the town's last block row in the street; the
 *   player walking into it (or the activate key on it) enters the plane;
 * - the plane: Daedra from the roster of the gate's level, scaled on
 *   entity-spawned; the sigil stone in the keep block; taking it rewards
 *   and closes the gate;
 * - the raids: every gates.raid-hours Daedra come out of the portal when
 *   the player is near, else the town is struck out of sight.
 *
 * Activation (the activate key) only marks what to do: entering and
 * leaving a plane change the space, which happens on the next
 * post-update rather than inside the activation's own dispatch.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"

#include <math.h>
#include <string.h>

#define GATES_DATA_KEY "lf-gates"

/* the reward container's load ids: outside every other range */
#define REWARD_LOAD_ID_BASE (G_GUINT64_CONSTANT(0xFA7E000000000000))

/* the warden stands this far from the sigil stone */
#define WARDEN_OFFSET (1.8f)

/* raiders spread round the portal */
#define RAID_SPREAD (3.0f)

/* windows the scheduler looks back after a long rest or a journey */
#define MAX_CATCH_UP (64)

/* hours */
#define HOUR (G_GUINT64_CONSTANT(3600))

G_DEFINE_ENUM_TYPE(LfGateCloseReason, lf_gate_close_reason,
	G_DEFINE_ENUM_VALUE(LF_GATE_CLOSE_SIGIL, "sigil"),
	G_DEFINE_ENUM_VALUE(LF_GATE_CLOSE_COLLAPSED, "collapsed"),
	G_DEFINE_ENUM_VALUE(LF_GATE_CLOSE_SCRIPT, "script"))

/* --- LfGate --- */

LfGate *
lf_gate_ref(LfGate *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_gate_unref(LfGate *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->town);
	g_free(self->region_name);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfGate, lf_gate, lf_gate_ref, lf_gate_unref)

/* --- pure rules --- */

/* splitmix64: the scheduler's hash */
static guint64
mix64(guint64 value)
{
	value += G_GUINT64_CONSTANT(0x9E3779B97F4A7C15);
	value = (value ^ (value >> 30)) * G_GUINT64_CONSTANT(0xBF58476D1CE4E5B9);
	value = (value ^ (value >> 27)) * G_GUINT64_CONSTANT(0x94D049BB133111EB);
	return value ^ (value >> 31);
}

gboolean
lf_gates_schedule_window(
	guint32  seed,
	guint64  window,
	guint    chance,
	guint64  window_seconds,
	guint64 *out_offset
){
	guint64 draw;
	guint64 offset;

	draw = mix64(((guint64)seed << 32) ^ mix64(window ^ G_GUINT64_CONSTANT(0x6A7E5)));
	/* the gate opens somewhere in the window's first nine tenths */
	offset = window_seconds > 0 ? mix64(draw) % MAX(G_GUINT64_CONSTANT(1), window_seconds * 9 / 10) : 0;
	if (out_offset != NULL)
		*out_offset = offset;
	return (guint)(draw % 1000) < MIN(chance, 1000u);
}

guint
lf_gates_pick_town(
	guint32 seed,
	guint64 window,
	gint    region,
	guint   n_towns
){
	if (n_towns == 0)
		return 0;
	return (guint)(mix64(mix64((guint64)seed ^ ((guint64)(guint32)region << 40)) ^ window) % n_towns);
}

void
lf_gates_scale(
	gint     level,
	guint    party_size,
	gdouble *out_health,
	gdouble *out_damage
){
	gdouble health;
	gdouble damage;
	gint past;
	guint party;

	g_return_if_fail(out_health != NULL && out_damage != NULL);

	past = MAX(level, 1) - 1;
	party = MAX(party_size, 1u) - 1;
	health = 1.0 + 0.04 * (gdouble)past;
	damage = 1.0 + 0.03 * (gdouble)(past / 2);
	health *= 1.0 + 0.7 * (gdouble)party;
	damage *= 1.0 + 0.1 * (gdouble)party;
	*out_health = health;
	*out_damage = damage;
}

/*
 * The rosters (Daggerfall's mobile ids, data/tables/enemies.yaml): imp
 * 1, frost Daedra 25, fire Daedra 26, Daedroth 27, Daedra Seducer 29,
 * Daedra Lord 31, the atronachs 35 (fire), 36 (iron), 37 (flesh), 38
 * (ice).  Early planes are imps with a rare fire atronach (the
 * atronachs stand at level 16 in Daggerfall's table); the Daedra proper
 * come as the player grows.
 */
static const gint roster_low[] = { 1, 1, 1, 1, 35 };
static const gint roster_mid[] = { 1, 35, 37, 1 };
static const gint roster_high[] = { 35, 36, 37, 38, 25, 26 };
static const gint roster_top[] = { 25, 26, 27, 29, 36 };

const gint *
lf_gates_roster_for_level(
	gint   level,
	guint *n_mobiles
){
	g_return_val_if_fail(n_mobiles != NULL, NULL);

	if (level < 5) {
		*n_mobiles = G_N_ELEMENTS(roster_low);
		return roster_low;
	}
	if (level < 10) {
		*n_mobiles = G_N_ELEMENTS(roster_mid);
		return roster_mid;
	}
	if (level < 16) {
		*n_mobiles = G_N_ELEMENTS(roster_high);
		return roster_high;
	}
	*n_mobiles = G_N_ELEMENTS(roster_top);
	return roster_top;
}

gint
lf_gates_warden_for_level(gint level)
{
	if (level < 8)
		return 27;  /* Daedroth */
	if (level < 14)
		return 29;  /* Daedra Seducer */
	return 31;      /* Daedra Lord */
}

/* the four grid steps */
static const gint steps[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

static guint
strv_length0(const gchar * const *strv)
{
	return strv != NULL ? g_strv_length((gchar **)strv) : 0;
}

LfCustomDungeon *
lf_gates_generate_plane(
	guint32              seed,
	const gchar         *tag,
	const gchar * const *interior,
	const gchar * const *borders,
	guint                n_blocks,
	gint                *out_keep_x,
	gint                *out_keep_z
){
	g_autoptr(LfCustomDungeon) plane = NULL;
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GArray) cells = NULL;
	g_autoptr(GArray) distance = NULL;
	guint n_interior;
	guint n_borders;
	guint guard;
	guint keep;
	guint head;
	guint i;
	gint d;

	n_interior = strv_length0(interior);
	n_borders = strv_length0(borders);
	if (n_interior == 0 || n_blocks < 2)
		return NULL;
	n_blocks = MIN(n_blocks, (guint)LF_CUSTOM_DUNGEON_MAX_BLOCKS / 4);
	plane = lf_custom_dungeon_new(tag);
	if (plane == NULL)
		return NULL;
	random = lf_random_new(mix64((guint64)seed ^ G_GUINT64_CONSTANT(0x0B11F10)));

	/* --- 1. grow the interior: the start, then beside random laid blocks --- */
	cells = g_array_new(FALSE, FALSE, sizeof(gint) * 2);
	{
		gint start[2] = { 0, 0 };

		g_array_append_val(cells, start);
		lf_custom_dungeon_add_block(plane, 0, 0, TRUE, interior[lf_random_range(random, 0, (gint)n_interior)]);
	}
	guard = 0;
	while (cells->len < n_blocks && guard++ < 10000) {
		const gint *from;
		gint cell[2];

		from = (const gint *)(cells->data + sizeof(gint) * 2 * (guint)lf_random_range(random, 0, (gint)cells->len));
		d = lf_random_range(random, 0, 4);
		cell[0] = from[0] + steps[d][0];
		cell[1] = from[1] + steps[d][1];
		if (lf_custom_dungeon_find_block(plane, cell[0], cell[1]) >= 0)
			continue;
		g_array_append_val(cells, cell);
		lf_custom_dungeon_add_block(plane, cell[0], cell[1], FALSE,
		                            interior[lf_random_range(random, 0, (gint)n_interior)]);
	}

	/* --- 2. the keep: the farthest interior block from the start (BFS) --- */
	distance = g_array_new(FALSE, FALSE, sizeof(gint));
	g_array_set_size(distance, cells->len);
	for (i = 0; i < cells->len; i++)
		g_array_index(distance, gint, i) = -1;
	g_array_index(distance, gint, 0) = 0;
	{
		g_autoptr(GArray) queue = NULL;

		queue = g_array_new(FALSE, FALSE, sizeof(guint));
		head = 0;
		i = 0;
		g_array_append_val(queue, i);
		while (head < queue->len) {
			const gint *cell;
			guint at;

			at = g_array_index(queue, guint, head++);
			cell = (const gint *)(cells->data + sizeof(gint) * 2 * at);
			for (d = 0; d < 4; d++) {
				guint j;

				for (j = 0; j < cells->len; j++) {
					const gint *other;

					other = (const gint *)(cells->data + sizeof(gint) * 2 * j);
					if (other[0] == cell[0] + steps[d][0] && other[1] == cell[1] + steps[d][1] &&
					    g_array_index(distance, gint, j) < 0) {
						g_array_index(distance, gint, j) = g_array_index(distance, gint, at) + 1;
						g_array_append_val(queue, j);
					}
				}
			}
		}
	}
	keep = 0;
	for (i = 1; i < cells->len; i++) {
		if (g_array_index(distance, gint, i) > g_array_index(distance, gint, keep))
			keep = i;
	}
	if (out_keep_x != NULL)
		*out_keep_x = ((const gint *)(cells->data + sizeof(gint) * 2 * keep))[0];
	if (out_keep_z != NULL)
		*out_keep_z = ((const gint *)(cells->data + sizeof(gint) * 2 * keep))[1];

	/* --- 3. borders on every open edge --- */
	if (n_borders > 0) {
		for (i = 0; i < cells->len; i++) {
			const gint *cell;

			cell = (const gint *)(cells->data + sizeof(gint) * 2 * i);
			for (d = 0; d < 4; d++) {
				gint x;
				gint z;

				x = cell[0] + steps[d][0];
				z = cell[1] + steps[d][1];
				if (lf_custom_dungeon_find_block(plane, x, z) >= 0)
					continue;
				lf_custom_dungeon_add_block(plane, x, z, FALSE,
				                            borders[lf_random_range(random, 0, (gint)n_borders)]);
			}
		}
	}
	return (LfCustomDungeon *)g_steal_pointer(&plane);
}

/* whether @name is one of @borders */
static gboolean
is_border(
	const gchar         *name,
	const gchar * const *borders
){
	guint i;

	for (i = 0; borders != NULL && borders[i] != NULL; i++) {
		if (g_ascii_strcasecmp(name, borders[i]) == 0)
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_gates_plane_is_connected(
	LfCustomDungeon      *plane,
	const gchar * const  *borders,
	GError              **error
){
	g_autoptr(GArray) reached = NULL;
	g_autoptr(GArray) queue = NULL;
	const LfDungeonBlock *blocks;
	gboolean closed;
	guint head;
	guint start;
	guint n;
	guint i;
	gint d;

	g_return_val_if_fail(plane != NULL, FALSE);

	blocks = lf_custom_dungeon_get_blocks(plane, &n);
	if (n == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the plane has no blocks");
		return FALSE;
	}
	start = n;
	for (i = 0; i < n; i++) {
		if (blocks[i].is_starting_block)
			start = i;
	}
	if (start == n) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "the plane has no starting block");
		return FALSE;
	}
	closed = strv_length0(borders) > 0;

	/* walk the interior from the start */
	reached = g_array_new(FALSE, TRUE, sizeof(gboolean));
	g_array_set_size(reached, n);
	queue = g_array_new(FALSE, FALSE, sizeof(guint));
	g_array_append_val(queue, start);
	g_array_index(reached, gboolean, start) = TRUE;
	head = 0;
	while (head < queue->len) {
		guint at;

		at = g_array_index(queue, guint, head++);
		for (d = 0; d < 4; d++) {
			gint next;

			next = lf_custom_dungeon_find_block(plane, blocks[at].x + steps[d][0], blocks[at].z + steps[d][1]);
			if (next < 0 || g_array_index(reached, gboolean, next) || is_border(blocks[next].block_name, borders))
				continue;
			g_array_index(reached, gboolean, next) = TRUE;
			g_array_append_val(queue, next);
		}
	}

	for (i = 0; i < n; i++) {
		gboolean border;
		gboolean beside_interior;

		border = is_border(blocks[i].block_name, borders);
		if (!border && !g_array_index(reached, gboolean, i)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "block %s at (%d, %d) cannot be reached from the start", blocks[i].block_name,
			            blocks[i].x, blocks[i].z);
			return FALSE;
		}
		beside_interior = FALSE;
		for (d = 0; d < 4; d++) {
			gint next;

			next = lf_custom_dungeon_find_block(plane, blocks[i].x + steps[d][0], blocks[i].z + steps[d][1]);
			if (next >= 0 && !is_border(blocks[next].block_name, borders))
				beside_interior = TRUE;
			if (!border && closed && next < 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "block %s at (%d, %d) opens onto nothing", blocks[i].block_name, blocks[i].x,
				            blocks[i].z);
				return FALSE;
			}
		}
		if (border && !beside_interior) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "border block %s at (%d, %d) closes nothing", blocks[i].block_name, blocks[i].x,
			            blocks[i].z);
			return FALSE;
		}
	}
	return TRUE;
}

/* --- the object --- */

enum {
	HOOK_POST_UPDATE,
	HOOK_ACTIVATE,
	HOOK_SPAWNED,
	HOOK_DIED,
	HOOK_NEW_GAME,
	N_HOOKS
};

enum {
	SIGNAL_OPENED,
	SIGNAL_CLOSED,
	SIGNAL_RAID,
	SIGNAL_ANNOUNCE,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* the open gate and its plane */
typedef struct {
	LfGate          *gate;       /* the fields; copied out on change */
	LfLocation      *location;   /* the town, owned, lazily read */
	LfCustomDungeon *plane;      /* owned, nullable until the first visit */
	gint             keep_x;
	gint             keep_z;
	gboolean         has_sigil;
	gfloat           sigil[3];
	gfloat           approach[3]; /* open floor near the stone (the warden, a view) */
	guint64          warden;     /* load id, 0 before it stood */
	GArray          *raiders;    /* guint64 load ids */
} OpenGate;

struct _LfGates {
	GObject      parent_instance;

	LfSession   *session;          /* weak */
	LfHookBus   *hooks;            /* owned */
	guint        hook_ids[N_HOOKS];

	/* the scheduler */
	gboolean     primed;           /* next_window was set from the clock */
	guint64      next_window;      /* the first window not drawn yet */
	guint64      cooldown_until;   /* game seconds */
	guint        next_id;
	guint        closed_count;

	OpenGate    *open;             /* nullable */
	gchar       *last_announcement;

	/* the activate key's wish, done on the next post-update */
	gboolean     pending_enter;
	gboolean     pending_sigil;
	gboolean     busy;             /* inside a transition of ours */
};

G_DEFINE_FINAL_TYPE(LfGates, lf_gates, G_TYPE_OBJECT)

static void
open_gate_free(OpenGate *open)
{
	if (open == NULL)
		return;
	lf_gate_unref(open->gate);
	g_clear_pointer(&open->location, lf_location_unref);
	g_clear_pointer(&open->plane, lf_custom_dungeon_unref);
	g_array_unref(open->raiders);
	g_free(open);
}

static void
lf_gates_dispose(GObject *object)
{
	LfGates *self;
	guint i;

	self = LF_GATES(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++) {
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
			self->hook_ids[i] = 0;
		}
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_gates_parent_class)->dispose(object);
}

static void
lf_gates_finalize(GObject *object)
{
	LfGates *self;

	self = LF_GATES(object);
	open_gate_free(self->open);
	g_free(self->last_announcement);
	G_OBJECT_CLASS(lf_gates_parent_class)->finalize(object);
}

static void
lf_gates_class_init(LfGatesClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_gates_dispose;
	object_class->finalize = lf_gates_finalize;

	signals[SIGNAL_OPENED] = g_signal_new("opened", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                      NULL, G_TYPE_NONE, 1, LF_TYPE_GATE);
	signals[SIGNAL_CLOSED] = g_signal_new("closed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                      NULL, G_TYPE_NONE, 2, LF_TYPE_GATE, G_TYPE_INT);
	signals[SIGNAL_RAID] = g_signal_new("raid", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
	                                    NULL, G_TYPE_NONE, 2, LF_TYPE_GATE, G_TYPE_UINT);
	signals[SIGNAL_ANNOUNCE] = g_signal_new("announce", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                        NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_gates_init(LfGates *self)
{
	self->next_id = 1;
}

/* --- helpers --- */

static LfConfig *
config_of(LfGates *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gint
option_int(
	LfGates     *self,
	const gchar *name,
	gint         fallback
){
	LfConfig *config;
	gint value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static gboolean
option_bool(
	LfGates     *self,
	const gchar *name,
	gboolean     fallback
){
	LfConfig *config;
	gboolean value;

	config = config_of(self);
	if (config == NULL)
		return fallback;
	g_object_get(config, name, &value, NULL);
	return value;
}

static guint64
now_of(LfGates *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? lf_world_time_to_seconds(clock) : 0;
}

static LfEntity *
player_of(LfGates *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static gint
player_level(LfGates *self)
{
	LfEntity *player;

	player = player_of(self);
	return player != NULL ? MAX(1, lf_entity_get_level(player)) : 1;
}

static LfWorld *
world_of(LfGates *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static LfSpace
space_of(LfGates *self)
{
	LfWorld *world;

	world = world_of(self);
	return world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
}

static void
announce(
	LfGates     *self,
	const gchar *text
){
	g_free(self->last_announcement);
	self->last_announcement = g_strdup(text);
	g_message("gates: %s", text);
	g_signal_emit(self, signals[SIGNAL_ANNOUNCE], 0, text);
}

/* a copy of the open gate's fields, so snapshots never change */
static LfGate *
gate_copy(const LfGate *gate)
{
	LfGate *copy;

	copy = g_new0(LfGate, 1);
	*copy = *gate;
	copy->ref_count = 1;
	copy->town = g_strdup(gate->town);
	copy->region_name = g_strdup(gate->region_name);
	return copy;
}

/* the towns (cities, hamlets, villages) of a region, by location index */
static GArray *
towns_of(
	LfGates *self,
	gint     region
){
	g_autoptr(LfRegion) decoded = NULL;
	g_autoptr(GError) error = NULL;
	const LfLocationSummary *summaries;
	LfWorld *world;
	GArray *towns;
	guint n;
	guint i;

	towns = g_array_new(FALSE, FALSE, sizeof(guint));
	world = world_of(self);
	if (world == NULL || region < 0)
		return towns;
	decoded = lf_maps_file_get_region(lf_world_get_maps(world), (guint)region, &error);
	if (decoded == NULL)
		return towns;
	summaries = lf_region_get_locations(decoded, &n);
	for (i = 0; i < n; i++) {
		if (summaries[i].location_type == LF_LOCATION_TYPE_TOWN_CITY ||
		    summaries[i].location_type == LF_LOCATION_TYPE_TOWN_HAMLET ||
		    summaries[i].location_type == LF_LOCATION_TYPE_TOWN_VILLAGE)
			g_array_append_val(towns, i);
	}
	return towns;
}

/* the region the player is in, -1 at sea or before the world */
static gint
player_region(LfGates *self)
{
	LfWorld *world;
	LfLocation *location;
	gint map_x;
	gint map_y;
	gint region;

	world = world_of(self);
	if (world == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y))
		return -1;
	region = lf_maps_file_get_region_for_map_pixel(lf_world_get_maps(world), map_x, map_y);
	if (region >= 0)
		return region;
	location = lf_world_get_location(world);
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

/* the open gate's town location, read once */
static LfLocation *
gate_location(LfGates *self)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;

	if (self->open == NULL)
		return NULL;
	if (self->open->location != NULL)
		return self->open->location;
	world = world_of(self);
	if (world == NULL)
		return NULL;
	self->open->location = lf_maps_file_get_location(lf_world_get_maps(world), (guint)self->open->gate->region,
	                                                 (guint)self->open->gate->location, &error);
	if (self->open->location == NULL)
		g_message("gates: the town of gate %u: %s", self->open->gate->id, error->message);
	return self->open->location;
}

static void
emit_gate_hook(
	LfGates           *self,
	LfHookPoint        point,
	const LfGate      *gate,
	LfGateCloseReason  reason
){
	g_autoptr(LfHookEvent) event = NULL;

	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(point);
	lf_hook_event_set_int(event, "id", (gint64)gate->id);
	lf_hook_event_set_string(event, "town", gate->town != NULL ? gate->town : "");
	lf_hook_event_set_string(event, "region-name", gate->region_name != NULL ? gate->region_name : "");
	lf_hook_event_set_int(event, "region", gate->region);
	lf_hook_event_set_int(event, "location", gate->location);
	lf_hook_event_set_int(event, "map-x", gate->map_x);
	lf_hook_event_set_int(event, "map-y", gate->map_y);
	lf_hook_event_set_int(event, "level", gate->level);
	lf_hook_event_set_int(event, "party-size", option_int(self, "gates-party-size", 1));
	if (point == LF_HOOK_GATE_OPENED) {
		lf_hook_event_set_int(event, "closes-at", (gint64)gate->closes_at);
	} else {
		lf_hook_event_set_string(event, "reason", lf_enum_to_nick(LF_TYPE_GATE_CLOSE_REASON, (gint)reason));
		lf_hook_event_set_int(event, "raids", gate->raids);
		lf_hook_event_set_int(event, "slain", gate->slain);
		lf_hook_event_set_boolean(event, "entered", gate->entered);
		lf_hook_event_set_boolean(event, "warden-slain", gate->warden_slain);
	}
	lf_hook_bus_emit(self->hooks, event);
}

/* --- opening and closing --- */

/* opens a gate at (region, location) at game time @now */
static LfGate *
open_gate(
	LfGates  *self,
	gint      region,
	gint      location,
	guint64   now,
	GError  **error
){
	g_autoptr(LfRegion) decoded = NULL;
	g_autofree gchar *text = NULL;
	const LfLocationSummary *summary;
	OpenGate *open;
	LfGate *gate;
	LfWorld *world;
	gint raid_hours;

	world = world_of(self);
	if (self->open != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "gate %u is still open near %s", self->open->gate->id,
		            self->open->gate->town);
		return NULL;
	}
	if (world == NULL || region < 0 || location < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world to open a gate in");
		return NULL;
	}
	decoded = lf_maps_file_get_region(lf_world_get_maps(world), (guint)region, error);
	if (decoded == NULL)
		return NULL;
	summary = lf_region_get_location(decoded, (guint)location);
	if (summary == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "region %d has no location %d", region, location);
		return NULL;
	}

	gate = g_new0(LfGate, 1);
	gate->ref_count = 1;
	gate->id = self->next_id++;
	gate->region = region;
	gate->location = location;
	gate->town = g_strdup(summary->name);
	gate->region_name = g_strdup(lf_region_get_name(decoded));
	gate->map_x = summary->map_pixel_x;
	gate->map_y = summary->map_pixel_y;
	gate->opened_at = now;
	gate->closes_at = now + (guint64)MAX(1, option_int(self, "gates-lifetime-hours", 168)) * HOUR;
	raid_hours = option_int(self, "gates-raid-hours", 12);
	gate->next_raid = raid_hours > 0 ? now + (guint64)raid_hours * HOUR : 0;
	gate->level = player_level(self);
	gate->seed = (guint32)(mix64(((guint64)lf_session_get_seed(self->session) << 20) ^ gate->id) & 0xffffffffu);

	open = g_new0(OpenGate, 1);
	open->gate = gate;
	open->raiders = g_array_new(FALSE, FALSE, sizeof(guint64));
	self->open = open;

	emit_gate_hook(self, LF_HOOK_GATE_OPENED, gate, LF_GATE_CLOSE_SCRIPT);
	text = g_strdup_printf("An Oblivion gate has opened near %s", gate->town);
	announce(self, text);
	g_signal_emit(self, signals[SIGNAL_OPENED], 0, gate);
	return lf_gate_ref(gate);
}

/* removes the open gate's raiders still standing in the active space */
static void
remove_raiders(LfGates *self)
{
	LfEntityManager *entities;
	guint i;

	if (self->open == NULL)
		return;
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	for (i = 0; entities != NULL && i < self->open->raiders->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->open->raiders, guint64, i));
		if (entity != NULL && !lf_entity_is_dead(entity))
			lf_entity_manager_remove(entities, entity);
	}
	g_array_set_size(self->open->raiders, 0);
}

gboolean
lf_gates_close(
	LfGates           *self,
	LfGateCloseReason  reason
){
	g_autoptr(LfGate) snapshot = NULL;
	g_autofree gchar *text = NULL;
	gboolean inside;
	OpenGate *open;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	if (self->open == NULL)
		return FALSE;
	inside = lf_gates_is_in_plane(self);
	remove_raiders(self);
	open = self->open;
	self->open = NULL;
	snapshot = gate_copy(open->gate);
	open_gate_free(open);
	self->pending_enter = FALSE;
	self->pending_sigil = FALSE;
	self->cooldown_until = now_of(self) + (guint64)MAX(0, option_int(self, "gates-cooldown-hours", 48)) * HOUR;
	if (reason == LF_GATE_CLOSE_SIGIL)
		self->closed_count++;

	/* out of the plane before anyone hears of it: the plane is gone */
	if (inside) {
		g_autoptr(GError) error = NULL;

		self->busy = TRUE;
		if (!lf_world_exit_interior(world_of(self), &error))
			g_message("gates: leaving the plane of gate %u: %s", snapshot->id, error->message);
		self->busy = FALSE;
	}

	emit_gate_hook(self, LF_HOOK_GATE_CLOSED, snapshot, reason);
	switch (reason) {
	case LF_GATE_CLOSE_SIGIL:
		text = g_strdup_printf("The Oblivion gate near %s is closed", snapshot->town);
		break;
	case LF_GATE_CLOSE_COLLAPSED:
		text = g_strdup_printf("The Oblivion gate near %s has collapsed", snapshot->town);
		break;
	case LF_GATE_CLOSE_SCRIPT:
	default:
		text = g_strdup_printf("The Oblivion gate near %s has closed", snapshot->town);
		break;
	}
	announce(self, text);
	g_signal_emit(self, signals[SIGNAL_CLOSED], 0, snapshot, (gint)reason);
	return TRUE;
}

/* --- the scheduler --- */

static guint64
window_seconds(LfGates *self)
{
	return (guint64)MAX(1, option_int(self, "gates-interval-hours", 72)) * HOUR;
}

/* the draw of the windows due now, in order */
static void
run_scheduler(
	LfGates *self,
	guint64  now
){
	guint64 length;
	guint64 current;
	guint chance;

	length = window_seconds(self);
	current = now / length;
	chance = (guint)option_int(self, "gates-chance", 600);
	if (!self->primed) {
		self->next_window = current;
		self->primed = TRUE;
	}
	/* a long rest or journey: only the last windows can matter */
	if (current > MAX_CATCH_UP && self->next_window < current - MAX_CATCH_UP)
		self->next_window = current - MAX_CATCH_UP;

	while (self->next_window <= current) {
		guint64 offset;

		if (!lf_gates_schedule_window(lf_session_get_seed(self->session), self->next_window, chance, length,
		                              &offset)) {
			self->next_window++;
			continue;
		}
		/* this window's gate is not due yet */
		if (self->next_window * length + offset > now)
			break;
		/* due: it opens if nothing stands in its way, else it is lost */
		if (self->open == NULL && now >= self->cooldown_until) {
			g_autoptr(GArray) towns = NULL;
			gint region;

			region = player_region(self);
			towns = towns_of(self, region);
			if (towns->len > 0) {
				g_autoptr(GError) error = NULL;
				g_autoptr(LfGate) gate = NULL;
				guint pick;

				pick = lf_gates_pick_town(lf_session_get_seed(self->session), self->next_window, region,
				                          towns->len);
				gate = open_gate(self, region, (gint)g_array_index(towns, guint, pick), now, &error);
				if (gate == NULL)
					g_message("gates: window %" G_GUINT64_FORMAT ": %s", self->next_window, error->message);
			}
		}
		self->next_window++;
	}
}

gboolean
lf_gates_get_next_opening(
	LfGates *self,
	guint64 *out_seconds
){
	guint64 length;
	guint64 now;
	guint64 window;
	guint chance;
	guint i;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	if (self->session == NULL)
		return FALSE;
	length = window_seconds(self);
	now = now_of(self);
	chance = (guint)option_int(self, "gates-chance", 600);
	window = self->primed ? MAX(self->next_window, now / length) : now / length;
	for (i = 0; i < MAX_CATCH_UP; i++, window++) {
		guint64 offset;

		if (!lf_gates_schedule_window(lf_session_get_seed(self->session), window, chance, length, &offset))
			continue;
		if (out_seconds != NULL)
			*out_seconds = MAX(window * length + offset, now);
		return TRUE;
	}
	return FALSE;
}

/* --- the portal --- */

gboolean
lf_gates_get_position(
	LfGates *self,
	gfloat  *out_feet
){
	LfOverworld *overworld;
	LfLocation *location;
	LfWorld *world;
	gfloat origin[3];
	gfloat height;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	g_return_val_if_fail(out_feet != NULL, FALSE);

	world = world_of(self);
	if (self->open == NULL || world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR)
		return FALSE;
	overworld = lf_world_get_overworld(world);
	location = gate_location(self);
	if (overworld == NULL || location == NULL ||
	    !lf_overworld_get_pixel_scene_origin(overworld, self->open->gate->map_x, self->open->gate->map_y, origin))
		return FALSE;
	/* the middle of the town's south edge, then out (+Z is south) */
	out_feet[0] = origin[0] + (gfloat)lf_location_get_width(location) * LF_RMB_SIDE * 0.5f;
	out_feet[2] = origin[2] + LF_GATES_TOWN_DISTANCE;
	out_feet[1] = lf_overworld_get_ground_height(overworld, out_feet[0], out_feet[2], &height) ? height : origin[1];
	return TRUE;
}

/* the point of a ray nearest a vertical segment: the portal is hit when
 * the ray passes within its radius between its foot and its top */
static gboolean
ray_hits_column(
	const gfloat *eye,
	const gfloat *direction,
	const gfloat *foot,
	gfloat        radius,
	gfloat        height,
	gfloat        reach
){
	guint step;

	/* small steps along the ray: cheap and exact enough for a few metres */
	for (step = 0; step <= 40; step++) {
		gfloat t;
		gfloat p[3];
		gfloat dx;
		gfloat dz;

		t = reach * (gfloat)step / 40.0f;
		p[0] = eye[0] + direction[0] * t;
		p[1] = eye[1] + direction[1] * t;
		p[2] = eye[2] + direction[2] * t;
		dx = p[0] - foot[0];
		dz = p[2] - foot[2];
		if (dx * dx + dz * dz <= radius * radius && p[1] >= foot[1] - 0.5f && p[1] <= foot[1] + height)
			return TRUE;
	}
	return FALSE;
}

/* --- the plane --- */

gboolean
lf_gates_is_in_plane(LfGates *self)
{
	LfCustomDungeon *custom;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	world = world_of(self);
	if (world == NULL)
		return FALSE;
	custom = lf_world_get_custom_dungeon(world);
	return custom != NULL && g_str_has_prefix(lf_custom_dungeon_get_tag(custom), LF_GATES_PLANE_TAG_PREFIX);
}

LfCustomDungeon *
lf_gates_get_plane(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), NULL);
	return self->open != NULL ? self->open->plane : NULL;
}

/*
 * collect_rdb_names:
 * BLOCKS.BSA's dungeon blocks: the border ("B") blocks, and the interior
 * ones a plane grows from: the plain dungeon blocks ("N", "L", "S"),
 * else (a BLOCKS.BSA without them) every block that is not a border.
 * Water ("W") and special ("M") blocks are left out when plain ones
 * exist: a plane is fought on dry floors.
 */
static void
collect_rdb_names(
	LfBlocksFile  *blocks,
	GPtrArray    **out_interior,
	GPtrArray    **out_borders
){
	GPtrArray *plain;
	GPtrArray *other;
	GPtrArray *borders;
	guint i;

	plain = g_ptr_array_new();
	other = g_ptr_array_new();
	borders = g_ptr_array_new();
	for (i = 0; i < lf_blocks_file_get_count(blocks); i++) {
		const gchar *name;
		gchar letter;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RDB)
			continue;
		name = lf_blocks_file_get_block_name(blocks, i);
		if (name == NULL)
			continue;
		letter = g_ascii_toupper(name[0]);
		if (letter == 'B')
			g_ptr_array_add(borders, (gpointer)name);
		else if (letter == 'N' || letter == 'L' || letter == 'S')
			g_ptr_array_add(plain, (gpointer)name);
		else
			g_ptr_array_add(other, (gpointer)name);
	}
	if (plain->len > 0) {
		g_ptr_array_unref(other);
	} else {
		g_ptr_array_unref(plain);
		plain = other;
	}
	g_ptr_array_add(plain, NULL);
	g_ptr_array_add(borders, NULL);
	*out_interior = plain;
	*out_borders = borders;
}

LfCustomDungeon *
lf_gates_make_plane(
	LfBlocksFile  *blocks,
	guint32        seed,
	const gchar   *tag,
	gint           level,
	guint          n_blocks,
	gint          *out_keep_x,
	gint          *out_keep_z,
	GError       **error
){
	g_autoptr(GPtrArray) interior = NULL;
	g_autoptr(GPtrArray) borders = NULL;
	LfCustomDungeon *plane;
	const gint *roster;
	guint n;
	guint i;

	g_return_val_if_fail(blocks != NULL, NULL);
	g_return_val_if_fail(tag != NULL, NULL);

	collect_rdb_names(blocks, &interior, &borders);
	plane = lf_gates_generate_plane(seed, tag, (const gchar * const *)interior->pdata,
	                                 (const gchar * const *)borders->pdata, n_blocks, out_keep_x, out_keep_z);
	if (plane == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "BLOCKS.BSA has no dungeon blocks for a plane");
		return NULL;
	}
	roster = lf_gates_roster_for_level(level, &n);
	for (i = 0; i < n; i++)
		lf_custom_dungeon_add_roster(plane, roster[i]);
	return plane;
}

/* the open gate's plane, grown on the first visit */
static gboolean
ensure_plane(
	LfGates  *self,
	GError  **error
){
	g_autofree gchar *tag = NULL;

	if (self->open->plane != NULL)
		return TRUE;
	tag = g_strdup_printf("%s%u", LF_GATES_PLANE_TAG_PREFIX, self->open->gate->id);
	self->open->plane = lf_gates_make_plane(lf_world_get_blocks(world_of(self)), self->open->gate->seed, tag,
	                                        self->open->gate->level,
	                                        (guint)option_int(self, "gates-plane-blocks", 5),
	                                        &self->open->keep_x, &self->open->keep_z, error);
	return self->open->plane != NULL;
}

/* a candidate marker of the sigil and its rank (lower first) */
typedef struct {
	gfloat key;
	guint  index;
} SigilCandidate;

static gint
compare_candidates(
	gconstpointer a,
	gconstpointer b
){
	const SigilCandidate *x;
	const SigilCandidate *y;

	x = (const SigilCandidate *)a;
	y = (const SigilCandidate *)b;
	if (x->key < y->key)
		return -1;
	return x->key > y->key ? 1 : 0;
}

/*
 * clear_line:
 * Whether nothing stands between a chest-high point and the stone's
 * chest-high centre: cast from @from towards @stone and ignore what is
 * within a pace of the stone itself (its spot may hold a marker's
 * object), so only a wall or a pillar on the way counts.
 */
static gboolean
clear_line(
	LfCollisionWorld *collision,
	const gfloat     *from,
	const gfloat     *stone
){
	LfCollisionHit hit;
	gfloat direction[3];
	gfloat length;

	direction[0] = stone[0] - from[0];
	direction[1] = stone[1] - from[1];
	direction[2] = stone[2] - from[2];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (length < 1e-3f)
		return TRUE;
	if (!lf_collision_world_raycast(collision, from, direction, length, &hit))
		return TRUE;
	return hit.distance > length - 0.75f;
}

/*
 * find_approach:
 * Open floor before the stone (its floor is self->open->sigil[1] here):
 * the nearest other marker 2.5 .. 12 m away on the same floor in clear
 * sight of the stone, else a point 3 or 2 m away in one of sixteen
 * directions with floor under it and nothing between, else the stone's
 * own spot.  The warden stands between it and the stone; scripts and
 * the window shots look at the stone from it.
 */
static void
find_approach(
	LfCollisionWorld      *collision,
	LfScene               *scene,
	GArray                *candidates,
	guint                  chosen,
	const gfloat          *sigil,
	gfloat                *approach
){
	gfloat chest[3];
	gfloat best;
	gboolean found;
	guint i;

	memcpy(approach, sigil, 3 * sizeof(gfloat));
	if (collision == NULL)
		return;
	chest[0] = sigil[0];
	chest[1] = sigil[1] + 1.0f;
	chest[2] = sigil[2];

	/* a marker on the floor, in sight */
	best = G_MAXFLOAT;
	found = FALSE;
	for (i = 0; i < candidates->len; i++) {
		const LfSceneSpawn *spawn;
		gfloat probe[3];
		gfloat floor;
		gfloat d;

		if (i == chosen)
			continue;
		spawn = lf_scene_get_spawn(scene, g_array_index(candidates, SigilCandidate, i).index);
		d = hypotf(spawn->position[0] - sigil[0], spawn->position[2] - sigil[2]);
		probe[0] = spawn->position[0];
		probe[1] = spawn->position[1] + 0.5f;
		probe[2] = spawn->position[2];
		if (d < 2.5f || d > 12.0f || d >= best ||
		    !lf_collision_world_probe_ground(collision, probe, 4.0f, &floor) ||
		    fabsf(floor - sigil[1]) > 1.0f)
			continue;
		probe[1] = floor + 1.0f;
		if (!clear_line(collision, probe, chest))
			continue;
		best = d;
		approach[0] = spawn->position[0];
		approach[1] = floor;
		approach[2] = spawn->position[2];
		found = TRUE;
	}
	if (found)
		return;

	/* a point round the stone */
	for (i = 0; i < 32; i++) {
		gfloat angle;
		gfloat distance;
		gfloat point[3];
		gfloat floor;

		angle = (gfloat)(i % 16) * (gfloat)G_PI / 8.0f;
		distance = i < 16 ? 3.0f : 2.0f;
		point[0] = chest[0] + cosf(angle) * distance;
		point[1] = chest[1];
		point[2] = chest[2] + sinf(angle) * distance;
		if (!clear_line(collision, point, chest) ||
		    !lf_collision_world_probe_ground(collision, point, 2.0f, &floor) ||
		    fabsf(floor - sigil[1]) > 0.6f)
			continue;
		approach[0] = point[0];
		approach[1] = floor;
		approach[2] = point[2];
		return;
	}
}

/*
 * lf_gates_locate_sigil (the search):
 * The sigil stone stands on the floor at the keep block's marker
 * nearest the middle of its markers (a block's markers float a little
 * over its floors); a marker with no floor under it (one over a pit or
 * in a wall) gives way to the next nearest.  A keep without markers
 * falls back to the markers farthest from the arrival, then to the
 * arrival itself, so every plane can be closed.
 */
gboolean
lf_gates_locate_sigil(
	LfWorld *world,
	gint     keep_x,
	gint     keep_z,
	gfloat  *out_sigil,
	gfloat  *out_approach
){
	g_autoptr(GArray) candidates = NULL;
	LfCollisionWorld *collision;
	LfArrivalPoint arrival;
	LfScene *scene;
	gfloat centre[3] = { 0.0f, 0.0f, 0.0f };
	gfloat sigil[3];
	gfloat approach[3];
	gboolean placed;
	guint chosen;
	guint in_keep;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_WORLD(world), FALSE);
	g_return_val_if_fail(out_sigil != NULL, FALSE);

	scene = lf_world_get_scene(world);
	if (scene == NULL || !lf_world_get_arrival(world, &arrival))
		return FALSE;
	collision = lf_world_get_collision(world);
	n = lf_scene_get_spawn_count(scene);

	/* --- the keep's markers and their middle --- */
	in_keep = 0;
	for (i = 0; i < n; i++) {
		const LfSceneSpawn *spawn;

		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->block_x != keep_x || spawn->block_z != keep_z)
			continue;
		centre[0] += spawn->position[0];
		centre[1] += spawn->position[1];
		centre[2] += spawn->position[2];
		in_keep++;
	}
	if (in_keep > 0) {
		centre[0] /= (gfloat)in_keep;
		centre[1] /= (gfloat)in_keep;
		centre[2] /= (gfloat)in_keep;
	}

	/* --- the candidates in order --- */
	candidates = g_array_new(FALSE, FALSE, sizeof(SigilCandidate));
	for (i = 0; i < n; i++) {
		const LfSceneSpawn *spawn;
		SigilCandidate candidate;
		gfloat dx;
		gfloat dy;
		gfloat dz;

		spawn = lf_scene_get_spawn(scene, i);
		if (in_keep > 0) {
			if (spawn->block_x != keep_x || spawn->block_z != keep_z)
				continue;
			dx = spawn->position[0] - centre[0];
			dy = spawn->position[1] - centre[1];
			dz = spawn->position[2] - centre[2];
			candidate.key = dx * dx + dy * dy + dz * dz;
		} else {
			dx = spawn->position[0] - arrival.position[0];
			dz = spawn->position[2] - arrival.position[2];
			candidate.key = -(dx * dx + dz * dz);
		}
		candidate.index = i;
		g_array_append_val(candidates, candidate);
	}
	g_array_sort(candidates, compare_candidates);

	/* --- the first with a floor under it --- */
	placed = FALSE;
	chosen = 0;
	for (i = 0; i < candidates->len && !placed; i++) {
		const LfSceneSpawn *spawn;
		gfloat probe[3];
		gfloat floor;

		spawn = lf_scene_get_spawn(scene, g_array_index(candidates, SigilCandidate, i).index);
		probe[0] = spawn->position[0];
		probe[1] = spawn->position[1] + 0.5f;
		probe[2] = spawn->position[2];
		if (collision != NULL && lf_collision_world_probe_ground(collision, probe, 4.0f, &floor)) {
			sigil[0] = spawn->position[0];
			sigil[1] = floor;
			sigil[2] = spawn->position[2];
			placed = TRUE;
			chosen = i;
		}
	}
	if (!placed && candidates->len > 0) {
		const LfSceneSpawn *spawn;

		spawn = lf_scene_get_spawn(scene, g_array_index(candidates, SigilCandidate, 0).index);
		memcpy(sigil, spawn->position, sizeof(sigil));
		placed = TRUE;
	}
	if (!placed)
		memcpy(sigil, arrival.position, sizeof(sigil));

	/* --- the approach: open floor before the stone --- */
	find_approach(collision, scene, candidates, chosen, sigil, approach);
	g_debug("gates: sigil in keep (%d, %d) of %u markers at %.1f %.1f %.1f, approached from "
	        "%.1f %.1f %.1f", keep_x, keep_z, in_keep, sigil[0], sigil[1], sigil[2], approach[0], approach[1],
	        approach[2]);
	/* the stone floats at chest height over the floor */
	out_sigil[0] = sigil[0];
	out_sigil[1] = sigil[1] + 1.0f;
	out_sigil[2] = sigil[2];
	if (out_approach != NULL)
		memcpy(out_approach, approach, sizeof(approach));
	return TRUE;
}

void
lf_gates_warden_feet(
	const gfloat *sigil,
	const gfloat *approach,
	gfloat       *out_feet
){
	gfloat dx;
	gfloat dz;
	gfloat length;

	g_return_if_fail(sigil != NULL && approach != NULL && out_feet != NULL);

	/* between the stone and its approach: on the open floor before it */
	dx = approach[0] - sigil[0];
	dz = approach[2] - sigil[2];
	length = sqrtf(dx * dx + dz * dz);
	if (length < 1e-3f) {
		dx = 1.0f;
		dz = 0.0f;
		length = 1.0f;
	}
	out_feet[0] = sigil[0] + dx / length * MIN(WARDEN_OFFSET, length);
	out_feet[1] = sigil[1] - 1.0f;
	out_feet[2] = sigil[2] + dz / length * MIN(WARDEN_OFFSET, length);
}

/* the open gate's sigil and approach in its plane (lf_gates_locate_sigil()) */
static void
find_sigil(LfGates *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world != NULL &&
	    lf_gates_locate_sigil(world, self->open->keep_x, self->open->keep_z, self->open->sigil,
	                          self->open->approach))
		self->open->has_sigil = TRUE;
}

/* scales a Daedra of the gate's level for gates.party-size */
static void
scale_daedra(
	LfGates *self,
	LfEnemy *enemy,
	gint     level
){
	LfEntity *entity;
	gdouble health;
	gdouble damage;
	gint value;

	entity = LF_ENTITY(enemy);
	lf_gates_scale(level, (guint)option_int(self, "gates-party-size", 1), &health, &damage);
	value = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * health), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, value);
	lf_entity_set_health(entity, value);
	if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_PLAIN)
		lf_enemy_set_rank(enemy, LF_FOE_RANK_PLAIN, 0, damage);
	else
		lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
		                  lf_enemy_get_damage_scale(enemy) * damage);
	lf_enemy_set_hostile(enemy, TRUE);
}

/* the keep's warden at the sigil, once per plane */
static void
raise_warden(LfGates *self)
{
	g_autofree gchar *name = NULL;
	LfEntityManager *entities;
	LfEntity *player;
	LfEnemy *warden;
	LfFoes *foes;
	gfloat feet[3];

	if (self->open->warden != 0 || !self->open->has_sigil || self->open->gate->warden_slain)
		return;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return;
	lf_gates_warden_feet(self->open->sigil, self->open->approach, feet);
	warden = lf_entity_manager_spawn_enemy(entities, lf_gates_warden_for_level(self->open->gate->level), feet,
	                                       NULL);
	if (warden == NULL)
		return;
	self->open->warden = lf_entity_get_load_id(LF_ENTITY(warden));
	foes = lf_foes_get_for_session(self->session);
	if (foes != NULL)
		lf_foes_promote(foes, warden, LF_FOE_RANK_CHAMPION,
		                (1u << LF_FOE_AFFIX_SHIELDING) | (1u << LF_FOE_AFFIX_FIRE_AURA));
	name = g_strdup_printf("%s, Warden of the Sigil", lf_enemy_get_kind_name(warden));
	lf_entity_set_name(LF_ENTITY(warden), name);
	player = player_of(self);
	if (player != NULL && lf_enemy_get_ai(warden) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(warden), player);
}

gboolean
lf_gates_enter(
	LfGates  *self,
	GError  **error
){
	g_autofree gchar *text = NULL;
	LfLocation *location;
	LfEntity *player;
	LfWorld *world;
	gfloat portal[3];
	gboolean ok;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	world = world_of(self);
	if (self->open == NULL || world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "no gate to enter from here");
		return FALSE;
	}
	location = gate_location(self);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the town of gate %u is unknown", self->open->gate->id);
		return FALSE;
	}
	if (!ensure_plane(self, error))
		return FALSE;

	/* a step out of the portal first: the way back leads beside it */
	player = player_of(self);
	if (player != NULL && lf_gates_get_position(self, portal)) {
		gfloat feet[3];
		gfloat dx;
		gfloat dz;
		gfloat length;

		lf_session_get_player_position(self->session, feet);
		dx = feet[0] - portal[0];
		dz = feet[2] - portal[2];
		length = sqrtf(dx * dx + dz * dz);
		if (length < 1e-3f) {
			dx = 0.0f;
			dz = 1.0f;
			length = 1.0f;
		}
		feet[0] = portal[0] + dx / length * (LF_GATES_PORTAL_RADIUS + 2.5f);
		feet[2] = portal[2] + dz / length * (LF_GATES_PORTAL_RADIUS + 2.5f);
		feet[1] = portal[1];
		lf_session_teleport_player(self->session, feet);
		lf_world_update(world, feet, 0.0, NULL);
	}

	self->busy = TRUE;
	ok = lf_world_enter_custom_dungeon(world, location, self->open->plane, error);
	self->busy = FALSE;
	if (!ok)
		return FALSE;
	self->open->gate->entered = TRUE;
	find_sigil(self);
	raise_warden(self);
	text = g_strdup_printf("You step into the Oblivion plane of the gate near %s", self->open->gate->town);
	announce(self, text);
	return TRUE;
}

gboolean
lf_gates_leave_plane(
	LfGates  *self,
	GError  **error
){
	gboolean ok;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	if (!lf_gates_is_in_plane(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the player is not in an Oblivion plane");
		return FALSE;
	}
	self->busy = TRUE;
	ok = lf_world_exit_interior(world_of(self), error);
	self->busy = FALSE;
	return ok;
}

gboolean
lf_gates_get_sigil_position(
	LfGates *self,
	gfloat  *out
){
	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (self->open == NULL || !self->open->has_sigil || !lf_gates_is_in_plane(self))
		return FALSE;
	memcpy(out, self->open->sigil, sizeof(self->open->sigil));
	return TRUE;
}

gboolean
lf_gates_get_sigil_approach(
	LfGates *self,
	gfloat  *out
){
	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	if (self->open == NULL || !self->open->has_sigil || !lf_gates_is_in_plane(self))
		return FALSE;
	memcpy(out, self->open->approach, sizeof(self->open->approach));
	return TRUE;
}

guint64
lf_gates_get_warden(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), 0);
	return self->open != NULL ? self->open->warden : 0;
}

/* --- the reward --- */

guint
lf_gates_give_reward(
	LfGates *self,
	gint     level
){
	g_autoptr(LfContainer) chest = NULL;
	g_autoptr(LfHookEvent) event = NULL;
	LfItemTemplateTable *templates;
	LfItemCollection *items;
	LfRandom *random;
	LfEntity *player;
	LfGear *gear;
	LfMobileGender gender;
	LfItem *best;
	gfloat feet[3];
	guint given;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_GATES(self), 0);

	player = player_of(self);
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	if (player == NULL || random == NULL)
		return 0;
	level = MAX(level, 1);
	lf_entity_set_gold(player, lf_entity_get_gold(player) + 150 + 40 * level);
	if (templates == NULL)
		return 0;

	/* --- the pieces, as a Daedra Lord's body --- */
	lf_session_get_player_position(self->session, feet);
	chest = lf_container_new(LF_CONTAINER_KIND_CORPSE, REWARD_LOAD_ID_BASE | (guint64)self->next_id, feet);
	items = lf_container_get_items(chest);
	gender = lf_entity_get_gender(player);
	count = 3 + (guint)(level / 10);
	for (i = 0; i < count; i++) {
		g_autoptr(LfItem) item = NULL;

		switch (i % 3) {
		case 0:
			item = lf_item_builder_create_random_weapon(templates, level, gender, random);
			break;
		case 1:
			item = lf_item_builder_create_random_armor(templates, level, gender, random);
			break;
		default:
			item = lf_item_builder_create_random_from_group(templates, LF_ITEM_GROUP_JEWELLERY, random);
			break;
		}
		if (item != NULL)
			lf_item_collection_add(items, item);
	}
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_LOOT_GENERATED);
		lf_hook_event_set_subject(event, G_OBJECT(chest));
		lf_hook_event_set_string(event, "kind", "corpse");
		lf_hook_event_set_int(event, "load-id", (gint64)lf_container_get_load_id(chest));
		lf_hook_event_set_int(event, "level", level);
		lf_hook_event_set_int(event, "dungeon-type", -1);
		lf_hook_event_set_int(event, "mobile-id", 31);
		lf_hook_event_set_int(event, "enemy-level", level);
		lf_hook_event_set_string(event, "rank", "champion");
		lf_hook_bus_emit(self->hooks, event);
	}

	/* --- the best piece at least rare when tiers roll --- */
	gear = lf_gear_get_for_session(self->session);
	if (gear != NULL && lf_gear_is_enabled(gear)) {
		LfItemTier top;

		top = LF_ITEM_TIER_NONE;
		best = NULL;
		for (i = 0; i < lf_item_collection_get_count(items); i++) {
			LfItem *item;

			item = lf_item_collection_get_item(items, i);
			if (lf_item_get_tier(item) > top && lf_item_get_tier(item) != LF_ITEM_TIER_ARTIFACT)
				top = lf_item_get_tier(item);
		}
		if (top < LF_ITEM_TIER_RARE) {
			for (i = 0; i < lf_item_collection_get_count(items) && best == NULL; i++) {
				LfItem *item;

				item = lf_item_collection_get_item(items, i);
				if (lf_gear_is_eligible(gear, item))
					best = item;
			}
			if (best != NULL)
				lf_gear_apply_tier(gear, best, LF_ITEM_TIER_RARE, level, random);
		}
	}
	given = lf_item_collection_get_count(items);
	lf_item_collection_transfer_all(items, lf_entity_get_items(player));
	return given;
}

gboolean
lf_gates_take_sigil(
	LfGates  *self,
	GError  **error
){
	g_autofree gchar *text = NULL;
	guint given;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);

	if (self->open == NULL || !lf_gates_is_in_plane(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "there is no sigil stone here");
		return FALSE;
	}
	given = lf_gates_give_reward(self, MAX(self->open->gate->level, player_level(self)));
	text = g_strdup_printf("You take the sigil stone: %u Daedric spoils are yours", given);
	announce(self, text);
	return lf_gates_close(self, LF_GATE_CLOSE_SIGIL);
}

/* --- raids --- */

guint
lf_gates_get_raiders(LfGates *self)
{
	LfEntityManager *entities;
	guint alive;
	guint i;

	g_return_val_if_fail(LF_IS_GATES(self), 0);

	if (self->open == NULL || self->session == NULL)
		return 0;
	entities = lf_session_get_entities(self->session);
	alive = 0;
	for (i = 0; entities != NULL && i < self->open->raiders->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->open->raiders, guint64, i));
		if (entity != NULL && !lf_entity_is_dead(entity))
			alive++;
	}
	return alive;
}

guint
lf_gates_raid(LfGates *self)
{
	g_autofree gchar *text = NULL;
	LfEntityManager *entities;
	LfEntity *player;
	const gint *roster;
	gfloat portal[3];
	gfloat feet[3];
	guint spawned;
	guint size;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_GATES(self), 0);

	if (self->open == NULL || self->session == NULL)
		return 0;
	self->open->gate->raids++;
	player = player_of(self);
	entities = lf_session_get_entities(self->session);
	spawned = 0;
	if (player != NULL && entities != NULL && lf_gates_get_position(self, portal)) {
		gfloat dx;
		gfloat dz;

		lf_session_get_player_position(self->session, feet);
		dx = feet[0] - portal[0];
		dz = feet[2] - portal[2];
		if (dx * dx + dz * dz <= LF_GATES_RAID_RANGE * LF_GATES_RAID_RANGE) {
			roster = lf_gates_roster_for_level(self->open->gate->level, &n);
			size = (guint)option_int(self, "gates-raid-size", 3);
			for (i = 0; i < size; i++) {
				gfloat angle;
				gfloat at[3];
				LfEnemy *raider;

				angle = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)MAX(size, 1u);
				at[0] = portal[0] + cosf(angle) * RAID_SPREAD;
				at[1] = portal[1];
				at[2] = portal[2] + sinf(angle) * RAID_SPREAD;
				raider = lf_entity_manager_spawn_enemy(entities, roster[(self->open->gate->raids + i) % n], at,
				                                       NULL);
				if (raider == NULL)
					continue;
				scale_daedra(self, raider, self->open->gate->level);
				if (lf_enemy_get_ai(raider) != NULL)
					lf_enemy_ai_set_target(lf_enemy_get_ai(raider), player);
				{
					guint64 id;

					id = lf_entity_get_load_id(LF_ENTITY(raider));
					g_array_append_val(self->open->raiders, id);
				}
				spawned++;
			}
		}
	}
	if (spawned > 0)
		text = g_strdup_printf("Daedra pour out of the Oblivion gate near %s!", self->open->gate->town);
	else
		text = g_strdup_printf("Daedra from the Oblivion gate raid %s", self->open->gate->town);
	announce(self, text);
	g_signal_emit(self, signals[SIGNAL_RAID], 0, self->open->gate, spawned);
	return spawned;
}

/* --- the update --- */

void
lf_gates_update(LfGates *self)
{
	LfEntity *player;
	gfloat portal[3];
	guint64 now;
	gint raid_hours;

	g_return_if_fail(LF_IS_GATES(self));

	if (self->session == NULL || self->busy || world_of(self) == NULL)
		return;
	now = now_of(self);

	/* the activate key's wishes */
	if (self->pending_sigil) {
		self->pending_sigil = FALSE;
		lf_gates_take_sigil(self, NULL);
	}
	if (self->pending_enter) {
		g_autoptr(GError) error = NULL;

		self->pending_enter = FALSE;
		if (!lf_gates_enter(self, &error))
			g_message("gates: %s", error->message);
	}

	if (lf_gates_is_enabled(self))
		run_scheduler(self, now);
	if (self->open == NULL)
		return;

	/* the collapse, then the raids due */
	if (now >= self->open->gate->closes_at) {
		lf_gates_close(self, LF_GATE_CLOSE_COLLAPSED);
		return;
	}
	raid_hours = option_int(self, "gates-raid-hours", 12);
	if (raid_hours > 0 && self->open->gate->next_raid > 0 && now >= self->open->gate->next_raid) {
		/* the raids missed while away struck out of sight; one comes now */
		while (self->open->gate->next_raid + (guint64)raid_hours * HOUR <= now) {
			self->open->gate->raids++;
			self->open->gate->next_raid += (guint64)raid_hours * HOUR;
		}
		self->open->gate->next_raid += (guint64)raid_hours * HOUR;
		lf_gates_raid(self);
	}

	/* the warden of a plane entered through a load */
	if (lf_gates_is_in_plane(self) && !self->open->has_sigil) {
		find_sigil(self);
		raise_warden(self);
	}

	/* walking into the portal */
	player = player_of(self);
	if (player != NULL && space_of(self) == LF_SPACE_EXTERIOR && lf_gates_get_position(self, portal)) {
		gfloat feet[3];
		gfloat dx;
		gfloat dz;

		lf_session_get_player_position(self->session, feet);
		dx = feet[0] - portal[0];
		dz = feet[2] - portal[2];
		if (dx * dx + dz * dz <= LF_GATES_ENTER_RADIUS * LF_GATES_ENTER_RADIUS &&
		    fabsf(feet[1] - portal[1]) < LF_GATES_PORTAL_HEIGHT) {
			g_autoptr(GError) error = NULL;

			if (!lf_gates_enter(self, &error))
				g_message("gates: %s", error->message);
		}
	}
}

/* --- hooks --- */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGates *self;

	(void)event;
	self = LF_GATES(user_data);
	if (lf_gates_is_enabled(self) || self->open != NULL)
		lf_gates_update(self);
	return FALSE;
}

/* the activate key on the portal or on the sigil stone */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGates *self;
	gfloat eye[3];
	gfloat direction[3];
	gfloat target[3];

	(void)event;
	self = LF_GATES(user_data);
	if (self->open == NULL || self->session == NULL ||
	    !lf_session_get_player_ray(self->session, eye, direction))
		return FALSE;
	if (lf_gates_get_sigil_position(self, target)) {
		target[1] -= 1.0f;
		if (ray_hits_column(eye, direction, target, 0.6f, 2.0f, LF_GATES_REACH)) {
			self->pending_sigil = TRUE;
			return TRUE;
		}
		return FALSE;
	}
	if (lf_gates_get_position(self, target) &&
	    ray_hits_column(eye, direction, target, LF_GATES_PORTAL_RADIUS, LF_GATES_PORTAL_HEIGHT,
	                    LF_GATES_REACH + LF_GATES_PORTAL_RADIUS)) {
		self->pending_enter = TRUE;
		return TRUE;
	}
	return FALSE;
}

/* a plane's Daedra scale to the gate's level as they arrive */
static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGates *self;
	GObject *subject;

	self = LF_GATES(user_data);
	subject = (GObject *)lf_hook_event_get_subject(event);
	if (self->open == NULL || subject == NULL || !LF_IS_ENEMY(subject) ||
	    lf_hook_event_get_boolean(event, "restored", FALSE) || !lf_gates_is_in_plane(self))
		return FALSE;
	scale_daedra(self, LF_ENEMY(subject), self->open->gate->level);
	return FALSE;
}

/* the plane's dead, the warden, the raiders */
static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfGates *self;
	guint64 load_id;
	guint i;

	self = LF_GATES(user_data);
	if (self->open == NULL || !LF_IS_ENEMY(lf_hook_event_get_subject(event)))
		return FALSE;
	load_id = (guint64)lf_hook_event_get_int(event, "load-id", 0);
	for (i = 0; i < self->open->raiders->len; i++) {
		if (g_array_index(self->open->raiders, guint64, i) == load_id) {
			g_array_remove_index(self->open->raiders, i);
			return FALSE;
		}
	}
	if (!lf_gates_is_in_plane(self))
		return FALSE;
	self->open->gate->slain++;
	if (load_id != 0 && load_id == self->open->warden && !self->open->gate->warden_slain) {
		self->open->gate->warden_slain = TRUE;
		announce(self, "The warden has fallen: the sigil stone is unguarded");
	}
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_gates_reset(LF_GATES(user_data));
	return FALSE;
}

/* --- the save section --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_gates_save_state(LF_GATES(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the gates, never the character */
	if (!lf_gates_restore_state(LF_GATES(user_data), state, &local))
		g_message("gates: save section skipped: %s", local->message);
	return TRUE;
}

GVariant *
lf_gates_save_state(LfGates *self)
{
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_GATES(self), NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "primed", "b", self->primed);
	g_variant_dict_insert(&dict, "next-window", "t", self->next_window);
	g_variant_dict_insert(&dict, "cooldown-until", "t", self->cooldown_until);
	g_variant_dict_insert(&dict, "next-id", "u", self->next_id);
	g_variant_dict_insert(&dict, "closed", "u", self->closed_count);
	if (self->open != NULL) {
		const LfGate *gate;
		GVariantDict open;
		GVariantBuilder raiders;
		guint i;

		gate = self->open->gate;
		g_variant_dict_init(&open, NULL);
		g_variant_dict_insert(&open, "id", "u", gate->id);
		g_variant_dict_insert(&open, "region", "i", (gint32)gate->region);
		g_variant_dict_insert(&open, "location", "i", (gint32)gate->location);
		g_variant_dict_insert(&open, "town", "s", gate->town);
		g_variant_dict_insert(&open, "region-name", "s", gate->region_name);
		g_variant_dict_insert(&open, "map-x", "i", (gint32)gate->map_x);
		g_variant_dict_insert(&open, "map-y", "i", (gint32)gate->map_y);
		g_variant_dict_insert(&open, "opened-at", "t", gate->opened_at);
		g_variant_dict_insert(&open, "closes-at", "t", gate->closes_at);
		g_variant_dict_insert(&open, "next-raid", "t", gate->next_raid);
		g_variant_dict_insert(&open, "raids", "u", gate->raids);
		g_variant_dict_insert(&open, "level", "i", (gint32)gate->level);
		g_variant_dict_insert(&open, "seed", "u", gate->seed);
		g_variant_dict_insert(&open, "entered", "b", gate->entered);
		g_variant_dict_insert(&open, "warden-slain", "b", gate->warden_slain);
		g_variant_dict_insert(&open, "slain", "u", gate->slain);
		g_variant_dict_insert(&open, "warden", "t", self->open->warden);
		if (self->open->plane != NULL) {
			g_autoptr(GVariant) plane = NULL;

			plane = lf_custom_dungeon_to_variant(self->open->plane);
			g_variant_dict_insert_value(&open, "plane", plane);
			g_variant_dict_insert(&open, "keep-x", "i", (gint32)self->open->keep_x);
			g_variant_dict_insert(&open, "keep-z", "i", (gint32)self->open->keep_z);
		}
		if (self->open->has_sigil) {
			g_variant_dict_insert(&open, "sigil", "(ddd)", (gdouble)self->open->sigil[0],
			                      (gdouble)self->open->sigil[1], (gdouble)self->open->sigil[2]);
			g_variant_dict_insert(&open, "approach", "(ddd)", (gdouble)self->open->approach[0],
			                      (gdouble)self->open->approach[1], (gdouble)self->open->approach[2]);
		}
		g_variant_builder_init(&raiders, G_VARIANT_TYPE("at"));
		for (i = 0; i < self->open->raiders->len; i++)
			g_variant_builder_add(&raiders, "t", g_array_index(self->open->raiders, guint64, i));
		g_variant_dict_insert_value(&open, "raiders", g_variant_builder_end(&raiders));
		g_variant_dict_insert_value(&dict, "open", g_variant_dict_end(&open));
	}
	return g_variant_ref_sink(g_variant_dict_end(&dict));
}

/* a required field of a saved gate, or INVALID_DATA naming it */
static gboolean
need(
	GVariant     *dict,
	const gchar  *key,
	const gchar  *format,
	gpointer      out,
	GError      **error
){
	if (g_variant_lookup(dict, key, format, out))
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gates state: \"%s\" missing or not %s", key, format);
	return FALSE;
}

gboolean
lf_gates_restore_state(
	LfGates   *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) saved = NULL;
	OpenGate *open;
	gboolean primed;
	guint64 next_window;
	guint64 cooldown;
	guint next_id;
	guint closed;

	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gates state: expected a{sv}, got %s",
		            g_variant_get_type_string(state));
		return FALSE;
	}
	if (!need(state, "primed", "b", &primed, error) || !need(state, "next-window", "t", &next_window, error) ||
	    !need(state, "cooldown-until", "t", &cooldown, error) || !need(state, "next-id", "u", &next_id, error) ||
	    !need(state, "closed", "u", &closed, error))
		return FALSE;
	if (next_id == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "gates state: \"next-id\" is 0");
		return FALSE;
	}

	/* --- the open gate, read whole before anything changes --- */
	open = NULL;
	saved = g_variant_lookup_value(state, "open", G_VARIANT_TYPE_VARDICT);
	if (saved != NULL) {
		g_autoptr(GVariant) plane = NULL;
		g_autoptr(GVariant) raiders = NULL;
		LfGate *gate;
		const gchar *town;
		const gchar *region_name;
		gint32 region;
		gint32 location;
		gint32 map_x;
		gint32 map_y;
		gint32 level;
		gdouble sigil[3];

		gate = g_new0(LfGate, 1);
		gate->ref_count = 1;
		open = g_new0(OpenGate, 1);
		open->gate = gate;
		open->raiders = g_array_new(FALSE, FALSE, sizeof(guint64));
		if (!need(saved, "id", "u", &gate->id, error) || !need(saved, "region", "i", &region, error) ||
		    !need(saved, "location", "i", &location, error) || !need(saved, "town", "&s", &town, error) ||
		    !need(saved, "region-name", "&s", &region_name, error) || !need(saved, "map-x", "i", &map_x, error) ||
		    !need(saved, "map-y", "i", &map_y, error) || !need(saved, "opened-at", "t", &gate->opened_at, error) ||
		    !need(saved, "closes-at", "t", &gate->closes_at, error) ||
		    !need(saved, "next-raid", "t", &gate->next_raid, error) || !need(saved, "raids", "u", &gate->raids, error) ||
		    !need(saved, "level", "i", &level, error) || !need(saved, "seed", "u", &gate->seed, error) ||
		    !need(saved, "entered", "b", &gate->entered, error) ||
		    !need(saved, "warden-slain", "b", &gate->warden_slain, error) ||
		    !need(saved, "slain", "u", &gate->slain, error) || !need(saved, "warden", "t", &open->warden, error)) {
			open_gate_free(open);
			return FALSE;
		}
		if (region < 0 || location < 0 || gate->id == 0 || gate->id >= next_id) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "gates state: gate %u at region %d location %d is out of range", gate->id, region, location);
			open_gate_free(open);
			return FALSE;
		}
		gate->region = region;
		gate->location = location;
		gate->town = g_strdup(town);
		gate->region_name = g_strdup(region_name);
		gate->map_x = map_x;
		gate->map_y = map_y;
		gate->level = MAX(1, level);
		plane = g_variant_lookup_value(saved, "plane", G_VARIANT_TYPE_VARDICT);
		if (plane != NULL) {
			gint32 keep_x;
			gint32 keep_z;

			open->plane = lf_custom_dungeon_new_from_variant(plane, error);
			if (open->plane == NULL || !need(saved, "keep-x", "i", &keep_x, error) ||
			    !need(saved, "keep-z", "i", &keep_z, error)) {
				open_gate_free(open);
				return FALSE;
			}
			open->keep_x = keep_x;
			open->keep_z = keep_z;
		}
		if (g_variant_lookup(saved, "sigil", "(ddd)", &sigil[0], &sigil[1], &sigil[2])) {
			open->sigil[0] = (gfloat)sigil[0];
			open->sigil[1] = (gfloat)sigil[1];
			open->sigil[2] = (gfloat)sigil[2];
			open->has_sigil = TRUE;
			/* the approach came with the sigil (else the stone's own spot) */
			memcpy(open->approach, open->sigil, sizeof(open->approach));
			if (g_variant_lookup(saved, "approach", "(ddd)", &sigil[0], &sigil[1], &sigil[2])) {
				open->approach[0] = (gfloat)sigil[0];
				open->approach[1] = (gfloat)sigil[1];
				open->approach[2] = (gfloat)sigil[2];
			}
		}
		raiders = g_variant_lookup_value(saved, "raiders", G_VARIANT_TYPE("at"));
		if (raiders != NULL) {
			GVariantIter iter;
			guint64 id;

			g_variant_iter_init(&iter, raiders);
			while (g_variant_iter_next(&iter, "t", &id))
				g_array_append_val(open->raiders, id);
		}
	}

	/* --- commit --- */
	open_gate_free(self->open);
	self->open = open;
	self->primed = primed;
	self->next_window = next_window;
	self->cooldown_until = cooldown;
	self->next_id = next_id;
	self->closed_count = closed;
	self->pending_enter = FALSE;
	self->pending_sigil = FALSE;
	return TRUE;
}

void
lf_gates_reset(LfGates *self)
{
	g_return_if_fail(LF_IS_GATES(self));

	g_clear_pointer(&self->open, open_gate_free);
	self->primed = FALSE;
	self->next_window = 0;
	self->cooldown_until = 0;
	self->next_id = 1;
	self->closed_count = 0;
	self->pending_enter = FALSE;
	self->pending_sigil = FALSE;
	g_clear_pointer(&self->last_announcement, g_free);
}

/* --- the public object --- */

LfGates *
lf_gates_attach(LfSession *session)
{
	LfGates *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_gates_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfGates *)g_object_new(LF_TYPE_GATES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), GATES_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE,
			LF_GATES_HOOK_OWNER, on_post_update, self, NULL, 0);
		/* before the bulletin boards and the doors: the portal is in front */
		self->hook_ids[HOOK_ACTIVATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ACTIVATE,
			LF_GATES_HOOK_OWNER, on_activate, self, NULL, -100);
		self->hook_ids[HOOK_SPAWNED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED,
			LF_GATES_HOOK_OWNER, on_spawned, self, NULL, 0);
		self->hook_ids[HOOK_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_DIED,
			LF_GATES_HOOK_OWNER, on_died, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME,
			LF_GATES_HOOK_OWNER, on_new_game, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_GATES_SAVE_SECTION, LF_SAVE_VERSION_GATES, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfGates *
lf_gates_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfGates *)g_object_get_data(G_OBJECT(session), GATES_DATA_KEY);
}

LfSession *
lf_gates_get_session(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), NULL);
	return self->session;
}

gboolean
lf_gates_is_enabled(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	return option_bool(self, "gates-enabled", FALSE);
}

LfGate *
lf_gates_get_open(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), NULL);
	return self->open != NULL ? gate_copy(self->open->gate) : NULL;
}

guint
lf_gates_get_closed_count(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), 0);
	return self->closed_count;
}

LfGate *
lf_gates_open_at(
	LfGates  *self,
	gint      region,
	gint      location,
	GError  **error
){
	g_return_val_if_fail(LF_IS_GATES(self), NULL);
	if (self->session == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "the gates have no session");
		return NULL;
	}
	return open_gate(self, region, location, now_of(self), error);
}

LfGate *
lf_gates_open_near_player(
	LfGates  *self,
	GError  **error
){
	g_autoptr(GArray) towns = NULL;
	g_autoptr(LfRegion) decoded = NULL;
	LfWorld *world;
	gint region;
	gint map_x;
	gint map_y;
	gint best;
	gint best_distance;
	guint i;

	g_return_val_if_fail(LF_IS_GATES(self), NULL);

	world = world_of(self);
	region = player_region(self);
	towns = towns_of(self, region);
	if (world == NULL || towns->len == 0 || !lf_world_get_map_pixel(world, &map_x, &map_y)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the player's region has no town for a gate");
		return NULL;
	}
	decoded = lf_maps_file_get_region(lf_world_get_maps(world), (guint)region, error);
	if (decoded == NULL)
		return NULL;
	best = -1;
	best_distance = G_MAXINT;
	for (i = 0; i < towns->len; i++) {
		const LfLocationSummary *summary;
		gint distance;

		summary = lf_region_get_location(decoded, g_array_index(towns, guint, i));
		distance = ABS(summary->map_pixel_x - map_x) + ABS(summary->map_pixel_y - map_y);
		if (distance < best_distance) {
			best_distance = distance;
			best = (gint)g_array_index(towns, guint, i);
		}
	}
	return lf_gates_open_at(self, region, best, error);
}

gboolean
lf_gates_apply_look(
	LfGates       *self,
	LfColourGrade *grade
){
	g_return_val_if_fail(LF_IS_GATES(self), FALSE);
	g_return_val_if_fail(grade != NULL, FALSE);

	if (!option_bool(self, "gates-plane-tint", TRUE) || !lf_gates_is_in_plane(self))
		return FALSE;
	/* a burning sky over everything: warm, red in the light, deep red in
	 * the shadows, harsher and a little darker */
	grade->warmth = CLAMP(grade->warmth + 0.6, -1.0, 1.0);
	grade->exposure -= 0.15;
	grade->contrast *= 1.15;
	grade->saturation *= 1.2;
	grade->gain[0] *= 1.25;
	grade->gain[1] *= 0.75;
	grade->gain[2] *= 0.6;
	grade->lift[0] += 0.06;
	grade->lift[1] -= 0.02;
	grade->lift[2] -= 0.03;
	return TRUE;
}

const gchar *
lf_gates_get_last_announcement(LfGates *self)
{
	g_return_val_if_fail(LF_IS_GATES(self), NULL);
	return self->last_announcement;
}
