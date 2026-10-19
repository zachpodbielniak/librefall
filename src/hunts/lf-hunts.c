/*
 * lf-hunts.c - hunts in a session: the boards, the hunt, the vendor
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.3.  The prey system of World of Warcraft's later
 * expansions (a named target at a chosen difficulty, followed from its
 * signs, harrying and ambushing its hunter, paying in a currency of its
 * own) in librefall's own rules: the boards are seeded per character,
 * location and day; a hunt's geometry (the lair, the signs) lives in
 * Daggerfall world coordinates and is walked in the exterior; torment
 * runs on the game clock; the rewards use the M11 gear tiers.  See
 * docs/entity/hunts.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "items/lf-items-private.h"

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>

#define HUNTS_DATA_KEY  "lf-hunts"
#define PREY_DATA_KEY   "lf-hunt-prey"
#define MINION_DATA_KEY "lf-hunt-minion"
#define CITY_WATCH_ID   (146)
#define DAY_SECONDS     (86400)

/* a prey's strength before LfRevenants (-1100) and LfFoes (-1000) look */
#define SPAWN_PRIORITY  (-1150)

/* the vendor's wares */
typedef struct {
	const gchar *label;
	gint         cost;
	gint         kind;       /* 0 the lure, 1 a weapon, 2 armour */
	LfItemTier   tier;
} Ware;

static const Ware wares[] = {
	{ "Hunter's lure",    10, 0, LF_ITEM_TIER_NONE },
	{ "Rare weapon",      20, 1, LF_ITEM_TIER_RARE },
	{ "Rare armour",      20, 2, LF_ITEM_TIER_RARE },
	{ "Epic weapon",      60, 1, LF_ITEM_TIER_EPIC },
	{ "Epic armour",      60, 2, LF_ITEM_TIER_EPIC },
	{ "Legendary weapon", 150, 1, LF_ITEM_TIER_LEGENDARY }
};

enum {
	HOOK_SPAWNED,
	HOOK_DIED,
	HOOK_REVENANT_ENDED,
	HOOK_REVENANT_RETURNED,
	HOOK_PLAYER_DIED,
	HOOK_POST_UPDATE,
	HOOK_MOVE_SPEED,
	HOOK_TO_HIT,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	HOOK_TOPIC,      /* gaps (G10): "Any news?" carries the hunt's rumours */
	HOOK_ACTIVATE,   /* gaps (G10): the town's bulletin boards carry the hunters' notices */
	N_HOOKS
};

enum {
	SIGNAL_STARTED,
	SIGNAL_SIGN_FOUND,
	SIGNAL_REVEALED,
	SIGNAL_TORMENTED,
	SIGNAL_AMBUSHED,
	SIGNAL_STOOD,
	SIGNAL_ENDED,
	SIGNAL_CHANGED,
	SIGNAL_BOARD_REQUESTED,  /* gaps (G10) */
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* one found sign */
typedef struct {
	LfHuntSignKind kind;
	gdouble        x;
	gdouble        z;
} Sign;

/* the hunt under way */
typedef struct {
	guint     id;
	LfPrey   *prey;             /* owned */
	gdouble   start_x;          /* the board, world units */
	gdouble   start_z;
	gdouble   lair_x;
	gdouble   lair_z;
	GArray   *signs;            /* Sign, found ones in order */
	guint     torments;
	guint64   next_torment;     /* game seconds, 0 none */
	guint64   started;
	guint64   hobble_until;
	guint64   unnerve_until;
	gint      stash;
	guint     ambush_attempts;
	gboolean  close;            /* inside the close zone (the roll is spent) */
	guint64   prey_load_id;     /* its foe, 0 not standing */
	gchar    *prey_space;       /* the space key it stands in */
	/* gaps (G10, hunts.dungeon-lairs): the dungeon the lair is in, found
	 * from the lair's map pixel (not saved: the lair's place finds it again) */
	gboolean  dungeon_checked;
	gboolean  in_dungeon;
	gint      dungeon_mx;
	gint      dungeon_my;
	gchar    *dungeon_name;
} Hunt;

struct _LfHunts {
	GObject     parent_instance;

	LfSession  *session;           /* weak */
	LfHookBus  *hooks;             /* owned, nullable */
	guint       hook_ids[N_HOOKS];

	/* --- the character's record --- */
	guint32     salt;
	gint        currency;
	guint       next_hunt;
	guint       completed[3];
	LfHuntArmorSlot vendor_slot;   /* the armour the vendor makes (gaps), not saved */
	GArray     *taken;             /* guint32 offer seeds */
	guint64     rumour_day;        /* the game day + 1 of the last rumour, 0 none */
	Hunt       *hunt;              /* nullable */

	/* --- transient --- */
	gboolean    spawning;          /* a prey's spawn is running */
	gboolean    spawning_minion;
	gboolean    syncing;           /* the pins are being rewritten */
	gchar      *board_space;       /* gaps (G10): the space of the bulletin board last used, nullable */
	gfloat      board_at[3];       /* its centre */
};

G_DEFINE_FINAL_TYPE(LfHunts, lf_hunts, G_TYPE_OBJECT)

static void
hunt_free(Hunt *hunt)
{
	if (hunt == NULL)
		return;
	lf_prey_unref(hunt->prey);
	g_free(hunt->dungeon_name);
	g_array_unref(hunt->signs);
	g_free(hunt->prey_space);
	g_free(hunt);
}

static Hunt *
hunt_new(void)
{
	Hunt *hunt;

	hunt = g_new0(Hunt, 1);
	hunt->signs = g_array_new(FALSE, FALSE, sizeof(Sign));
	return hunt;
}

static void
lf_hunts_dispose(GObject *object)
{
	LfHunts *self;
	guint i;

	self = LF_HUNTS(object);
	if (self->hooks != NULL) {
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
		memset(self->hook_ids, 0, sizeof(self->hook_ids));
	}
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_hunts_parent_class)->dispose(object);
}

static void
lf_hunts_finalize(GObject *object)
{
	LfHunts *self;

	self = LF_HUNTS(object);
	g_array_unref(self->taken);
	g_clear_pointer(&self->hunt, hunt_free);
	g_free(self->board_space);
	G_OBJECT_CLASS(lf_hunts_parent_class)->finalize(object);
}

static void
lf_hunts_class_init(LfHuntsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_hunts_dispose;
	object_class->finalize = lf_hunts_finalize;

	signals[SIGNAL_STARTED] = g_signal_new("started", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_PREY);
	signals[SIGNAL_SIGN_FOUND] = g_signal_new("sign-found", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                          NULL, NULL, NULL, G_TYPE_NONE, 4, LF_TYPE_PREY,
	                                          LF_TYPE_HUNT_SIGN_KIND, G_TYPE_UINT, G_TYPE_STRING);
	signals[SIGNAL_REVEALED] = g_signal_new("revealed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                        NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_PREY);
	signals[SIGNAL_TORMENTED] = g_signal_new("tormented", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                         NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_PREY,
	                                         LF_TYPE_HUNT_TORMENT, G_TYPE_STRING);
	signals[SIGNAL_AMBUSHED] = g_signal_new("ambushed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                        NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_PREY, LF_TYPE_ENEMY);
	signals[SIGNAL_STOOD] = g_signal_new("stood", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                     NULL, NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_PREY, LF_TYPE_ENEMY);
	signals[SIGNAL_ENDED] = g_signal_new("ended", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                     NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_PREY,
	                                     LF_TYPE_HUNT_OUTCOME, G_TYPE_STRING);
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);
	/* gaps (G10): a town's bulletin board was used for the hunts (documented in lf-hunts.h) */
	signals[SIGNAL_BOARD_REQUESTED] = g_signal_new("board-requested", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                               NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_hunts_init(LfHunts *self)
{
	self->taken = g_array_new(FALSE, FALSE, sizeof(guint32));
	self->next_hunt = 1;
}

/* =========================================================================
 * Options and helpers
 * ========================================================================= */

static LfConfig *
config_of(LfHunts *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfHunts     *self,
	const gchar *key,
	gboolean     fallback
){
	gboolean value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static LfEntityManager *
entities_of(LfHunts *self)
{
	return self->session != NULL ? lf_session_get_entities(self->session) : NULL;
}

static LfEntity *
player_of(LfHunts *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfWorld *
world_of(LfHunts *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static gboolean
is_loading(LfHunts *self)
{
	LfSaveGame *save;

	save = self->session != NULL ? lf_session_get_save_game(self->session) : NULL;
	return save != NULL && lf_save_game_is_loading(save);
}

/* the game clock, seconds */
static guint64
now_of(LfHunts *self)
{
	LfWorldTime *time;

	time = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return time != NULL ? lf_world_time_to_seconds(time) : 0;
}

static gint
player_level(LfHunts *self)
{
	return player_of(self) != NULL ? MAX(lf_entity_get_level(player_of(self)), 1) : 1;
}

/* the active space's key, or NULL */
static gchar *
space_key_of(LfHunts *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return NULL;
	return lf_world_get_space_key(world);
}

/* the streaming plan of the exterior, or NULL elsewhere */
static LfStreamingPlan *
plan_of(LfHunts *self)
{
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR || lf_world_get_overworld(world) == NULL)
		return NULL;
	return lf_overworld_get_streaming_plan(lf_world_get_overworld(world));
}

/* the player's world position: only outside */
static gboolean
player_world(
	LfHunts *self,
	gdouble *out_x,
	gdouble *out_z
){
	LfStreamingPlan *plan;
	gfloat feet[3];

	plan = plan_of(self);
	if (plan == NULL || player_of(self) == NULL)
		return FALSE;
	lf_entity_get_position(player_of(self), feet);
	lf_streaming_plan_engine_to_world(plan, feet, out_x, out_z);
	return TRUE;
}

/* metres between two world positions */
static gdouble
metres_between(
	gdouble ax,
	gdouble az,
	gdouble bx,
	gdouble bz
){
	gdouble dx;
	gdouble dz;

	dx = ax - bx;
	dz = az - bz;
	return sqrt(dx * dx + dz * dz) / LF_HUNT_WORLD_UNITS_PER_METRE;
}

static guint
difficulty_slot(LfHuntDifficulty difficulty)
{
	return (guint)CLAMP((gint)difficulty, 0, 2);
}

/* =========================================================================
 * Map marks
 * ========================================================================= */

/* removes every pin of ours */
static void
clear_pins(
	LfHunts   *self,
	LfMapPins *pins
){
	g_autoptr(GPtrArray) list = NULL;
	guint i;

	(void)self;
	list = lf_map_pins_list(pins);
	for (i = 0; i < list->len; i++) {
		LfMapPin *pin;

		pin = (LfMapPin *)g_ptr_array_index(list, i);
		if (pin->name != NULL && g_str_has_prefix(pin->name, LF_HUNTS_PIN_PREFIX))
			lf_map_pins_remove(pins, pin->id);
	}
}

/* adds one spot pin outside at a world position */
static guint
add_pin(
	LfHunts     *self,
	LfMapPins   *pins,
	const gchar *label,
	gdouble      x,
	gdouble      z
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	gdouble position[3];
	gfloat feet[3];
	gint map_x;
	gint map_y;

	name = g_strdup_printf("%s%s", LF_HUNTS_PIN_PREFIX, label);
	if (g_utf8_strlen(name, -1) > LF_MAP_PIN_NAME_MAX) {
		gchar *cut;

		cut = g_utf8_substring(name, 0, LF_MAP_PIN_NAME_MAX);
		g_free(name);
		name = cut;
	}
	lf_map_coords_world_coord_to_map_pixel((gint)x, (gint)z, &map_x, &map_y);
	/* the height: where the player stands outside, else the ground's origin */
	feet[1] = 0.0f;
	if (plan_of(self) != NULL && player_of(self) != NULL)
		lf_entity_get_position(player_of(self), feet);
	position[0] = x;
	position[1] = feet[1];
	position[2] = z;
	return lf_map_pins_add(pins, name, map_x, map_y, "exterior", position, &error);
}

/* the hunt's pins: the found signs, the next sign or the lair (chosen) */
static void
sync_pins(LfHunts *self)
{
	LfMapPins *pins;
	guint chosen;
	guint mark;
	guint i;
	gboolean ours;

	pins = self->session != NULL ? lf_map_pins_get_for_session(self->session) : NULL;
	if (pins == NULL || self->syncing)
		return;
	self->syncing = TRUE;

	/* the player's own chosen pin stays chosen */
	chosen = lf_map_pins_get_chosen(pins);
	ours = TRUE;
	if (chosen != 0) {
		g_autoptr(LfMapPin) pin = NULL;

		pin = lf_map_pins_get(pins, chosen);
		ours = pin == NULL || pin->name == NULL || g_str_has_prefix(pin->name, LF_HUNTS_PIN_PREFIX);
	}
	clear_pins(self, pins);
	if (self->hunt == NULL || !option_bool(self, "hunts-map-marks", TRUE) || !lf_hunts_is_enabled(self)) {
		self->syncing = FALSE;
		return;
	}
	for (i = 0; i < self->hunt->signs->len; i++) {
		g_autofree gchar *label = NULL;
		Sign *sign;

		sign = &g_array_index(self->hunt->signs, Sign, i);
		if (sign->kind == LF_HUNT_SIGN_RUMOUR)
			continue;    /* heard, not seen: no spot */
		label = g_strdup_printf("%s %u", lf_hunt_sign_kind_get_label(sign->kind), i + 1);
		add_pin(self, pins, label, sign->x, sign->z);
	}
	mark = 0;
	if (lf_hunts_is_revealed(self)) {
		mark = add_pin(self, pins, lf_prey_get_name(self->hunt->prey), self->hunt->lair_x, self->hunt->lair_z);
	} else {
		gdouble x;
		gdouble z;

		if (lf_hunts_get_next_sign(self, &x, &z))
			mark = add_pin(self, pins, "next sign", x, z);
	}
	if (mark != 0 && ours)
		lf_map_pins_set_chosen(pins, mark);
	self->syncing = FALSE;
}

static void sync_curse_hooks(LfHunts *self);

/* a change: the pins, the curses' formula handlers, the signal */
static void
touch(LfHunts *self)
{
	sync_pins(self);
	sync_curse_hooks(self);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* =========================================================================
 * Hooks out
 * ========================================================================= */

static void
emit_hook(
	LfHunts       *self,
	LfHookPoint    point,
	Hunt          *hunt,
	LfHuntOutcome  outcome,
	gint           currency,
	gint           gold,
	LfItem        *reward
){
	g_autoptr(LfHookEvent) event = NULL;
	LfPrey *prey;

	if (self->hooks == NULL)
		return;
	prey = hunt->prey;
	event = lf_hook_event_new(point);
	lf_hook_event_set_int(event, "id", hunt->id);
	lf_hook_event_set_string(event, "name", lf_prey_get_name(prey));
	lf_hook_event_set_string(event, "kind-name", lf_prey_get_kind_name(prey));
	lf_hook_event_set_int(event, "mobile-id", lf_prey_get_mobile_id(prey));
	lf_hook_event_set_int(event, "level", lf_prey_get_level(prey));
	lf_hook_event_set_string(event, "rank", lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)lf_prey_get_rank(prey)));
	lf_hook_event_set_string(event, "difficulty",
	                         lf_enum_to_nick(LF_TYPE_HUNT_DIFFICULTY, (gint)lf_prey_get_difficulty(prey)));
	lf_hook_event_set_int(event, "revenant", lf_prey_get_revenant_id(prey));
	lf_hook_event_set_int(event, "signs", lf_hunt_signs_needed(lf_prey_get_difficulty(prey)));
	if (point == LF_HOOK_HUNT_ENDED) {
		lf_hook_event_set_string(event, "outcome", lf_enum_to_nick(LF_TYPE_HUNT_OUTCOME, (gint)outcome));
		lf_hook_event_set_int(event, "signs-found", hunt->signs->len);
		lf_hook_event_set_int(event, "currency", currency);
		lf_hook_event_set_int(event, "gold", gold);
		if (reward != NULL) {
			/* lf_item_get_name() is (transfer full) */
			g_autofree gchar *reward_name = lf_item_get_name(reward);

			lf_hook_event_set_string(event, "reward", reward_name);
			lf_hook_event_set_string(event, "tier",
			                         lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)lf_item_get_tier(reward)));
		}
	}
	lf_hook_bus_emit(self->hooks, event);
}

/* =========================================================================
 * Lookups
 * ========================================================================= */

LfHunts *
lf_hunts_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfHunts *)g_object_get_data(G_OBJECT(session), HUNTS_DATA_KEY);
}

LfSession *
lf_hunts_get_session(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	return self->session;
}

gboolean
lf_hunts_is_enabled(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	return option_bool(self, "hunts-enabled", FALSE);
}

LfPrey *
lf_hunts_get_prey(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	return self->hunt != NULL ? self->hunt->prey : NULL;
}

guint
lf_hunts_get_hunt_id(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? self->hunt->id : 0;
}

guint
lf_hunts_get_signs_found(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? self->hunt->signs->len : 0;
}

guint
lf_hunts_get_signs_needed(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? lf_hunt_signs_needed(lf_prey_get_difficulty(self->hunt->prey)) : 0;
}

gboolean
lf_hunts_is_revealed(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	return self->hunt != NULL && self->hunt->signs->len >= lf_hunts_get_signs_needed(self);
}

gboolean
lf_hunts_get_sign(
	LfHunts        *self,
	guint           index,
	LfHuntSignKind *out_kind,
	gdouble        *out_x,
	gdouble        *out_z
){
	Sign *sign;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (self->hunt == NULL || index >= self->hunt->signs->len)
		return FALSE;
	sign = &g_array_index(self->hunt->signs, Sign, index);
	if (out_kind != NULL)
		*out_kind = sign->kind;
	if (out_x != NULL)
		*out_x = sign->x;
	if (out_z != NULL)
		*out_z = sign->z;
	return TRUE;
}

gboolean
lf_hunts_get_next_sign(
	LfHunts *self,
	gdouble *out_x,
	gdouble *out_z
){
	gdouble x;
	gdouble z;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (self->hunt == NULL || lf_hunts_is_revealed(self))
		return FALSE;
	lf_hunt_sign_position(lf_prey_get_seed(self->hunt->prey), self->hunt->signs->len, self->hunt->start_x,
	                      self->hunt->start_z, self->hunt->lair_x, self->hunt->lair_z, &x, &z);
	if (out_x != NULL)
		*out_x = x;
	if (out_z != NULL)
		*out_z = z;
	return TRUE;
}

gboolean
lf_hunts_get_lair(
	LfHunts *self,
	gdouble *out_x,
	gdouble *out_z
){
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (self->hunt == NULL)
		return FALSE;
	if (out_x != NULL)
		*out_x = self->hunt->lair_x;
	if (out_z != NULL)
		*out_z = self->hunt->lair_z;
	return TRUE;
}

gdouble
lf_hunts_get_search_radius(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0.0);

	if (self->hunt == NULL)
		return 0.0;
	return lf_hunt_search_radius(metres_between(self->hunt->start_x, self->hunt->start_z, self->hunt->lair_x,
	                                            self->hunt->lair_z),
	                             self->hunt->signs->len, lf_hunts_get_signs_needed(self));
}

guint
lf_hunts_get_ambush_attempts(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? self->hunt->ambush_attempts : 0;
}

guint64
lf_hunts_get_next_torment(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);

	if (self->hunt == NULL || !option_bool(self, "hunts-torment", TRUE))
		return 0;
	return self->hunt->next_torment;
}

guint
lf_hunts_get_torment_count(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? self->hunt->torments : 0;
}

guint64
lf_hunts_get_curse_left(
	LfHunts       *self,
	LfHuntTorment  torment
){
	guint64 until;
	guint64 now;

	g_return_val_if_fail(LF_IS_HUNTS(self), 0);

	if (self->hunt == NULL)
		return 0;
	if (torment == LF_HUNT_TORMENT_HOBBLE)
		until = self->hunt->hobble_until;
	else if (torment == LF_HUNT_TORMENT_UNNERVE)
		until = self->hunt->unnerve_until;
	else
		return 0;
	now = now_of(self);
	return until > now ? until - now : 0;
}

gint
lf_hunts_get_stash(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->hunt != NULL ? self->hunt->stash : 0;
}

gint
lf_hunts_get_currency(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->currency;
}

void
lf_hunts_set_currency(
	LfHunts *self,
	gint     marks
){
	g_return_if_fail(LF_IS_HUNTS(self));

	self->currency = MAX(marks, 0);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

guint
lf_hunts_get_completed(
	LfHunts          *self,
	LfHuntDifficulty  difficulty
){
	g_return_val_if_fail(LF_IS_HUNTS(self), 0);
	return self->completed[difficulty_slot(difficulty)];
}

/* =========================================================================
 * The board
 * ========================================================================= */

gboolean
lf_hunts_board_available(LfHunts *self)
{
	LfWorld *world;
	gint type;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (!lf_hunts_is_enabled(self))
		return FALSE;
	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;
	if (option_bool(self, "hunts-board-anywhere", FALSE))
		return TRUE;
	/* gaps (G10): standing at the town bulletin board the hunts were read at */
	if (self->board_space != NULL && self->session != NULL && lf_session_get_player(self->session) != NULL) {
		g_autofree gchar *space = space_key_of(self);
		gfloat feet[3];
		gfloat dx;
		gfloat dz;

		lf_session_get_player_position(self->session, feet);
		dx = feet[0] - self->board_at[0];
		dz = feet[2] - self->board_at[2];
		if (g_strcmp0(space, self->board_space) == 0 &&
		    dx * dx + dz * dz <= LF_HUNTS_BOARD_REACH * LF_HUNTS_BOARD_REACH)
			return TRUE;
	}
	if (!lf_world_get_interior(world, NULL, &type))
		return FALSE;
	return type == LF_BUILDING_TYPE_TAVERN || type == LF_BUILDING_TYPE_GUILD_HALL;
}

gboolean
lf_hunts_use_board(
	LfHunts      *self,
	const gfloat *centre
){
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	g_return_val_if_fail(centre != NULL, FALSE);

	if (!lf_hunts_is_enabled(self))
		return FALSE;
	g_free(self->board_space);
	self->board_space = space_key_of(self);
	memcpy(self->board_at, centre, sizeof(self->board_at));
	g_signal_emit(self, signals[SIGNAL_BOARD_REQUESTED], 0);
	return TRUE;
}

gboolean
lf_hunts_get_board_point(
	LfHunts *self,
	gfloat  *out_centre
){
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (self->board_space == NULL)
		return FALSE;
	if (out_centre != NULL)
		memcpy(out_centre, self->board_at, sizeof(self->board_at));
	return TRUE;
}

/*
 * on_activate:
 * Gaps (G10, U13.3): the hunt board as a world object.  With hunts on, a
 * town's bulletin board in reach (lf_bulletin_board_find(); the
 * activities' bounty boards answered before, at -5) carries the hunters'
 * notices beside the news: the click is spent and board-requested asks
 * the windows to offer both.  Out of reach the bulletin boards say so.
 */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	gfloat point[3];
	gfloat centre[3];

	self = LF_HUNTS(user_data);
	if (self->session == NULL || !lf_hunts_is_enabled(self) || !lf_hook_event_get_boolean(event, "hit", FALSE) ||
	    lf_hook_event_get_int(event, "load-id", -1) != -1 ||
	    lf_hook_event_get_double(event, "distance", 1e9) > LF_ACTIVATION_NPC_DISTANCE)
		return FALSE;
	point[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	point[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	point[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	if (!lf_bulletin_board_find(self->session, point, centre))
		return FALSE;
	return lf_hunts_use_board(self, centre);
}

/* the player's location: its map pixel and the pixel's middle in world units */
static gboolean
board_place(
	LfHunts *self,
	gint    *out_map_x,
	gint    *out_map_y,
	gdouble *out_x,
	gdouble *out_z
){
	LfWorld *world;
	gint map_x;
	gint map_y;
	gint wx;
	gint wz;

	world = world_of(self);
	if (world == NULL || !lf_world_get_map_pixel(world, &map_x, &map_y) || map_x < 0 || map_y < 0)
		return FALSE;
	lf_map_coords_map_pixel_to_world_coord(map_x, map_y, &wx, &wz);
	if (out_map_x != NULL)
		*out_map_x = map_x;
	if (out_map_y != NULL)
		*out_map_y = map_y;
	if (out_x != NULL)
		*out_x = (gdouble)wx + 16384.0;
	if (out_z != NULL)
		*out_z = (gdouble)wz + 16384.0;
	return TRUE;
}

static gboolean
is_taken(
	LfHunts *self,
	guint32  seed
){
	guint i;

	for (i = 0; i < self->taken->len; i++)
		if (g_array_index(self->taken, guint32, i) == seed)
			return TRUE;
	return FALSE;
}

/* a prey's kind for a seed: the catalog's foes up to eight levels over
 * the player (the city watch never), else any */
static gint
pick_kind(
	LfHunts *self,
	guint32  seed,
	gint     level
){
	LfEnemyCatalog *catalog;
	const gint *ids;
	g_autoptr(GArray) fit = NULL;
	g_autoptr(GArray) any = NULL;
	GArray *from;
	guint count;
	guint i;

	catalog = self->session != NULL ? lf_session_get_enemies(self->session) : NULL;
	if (catalog == NULL)
		return -1;
	ids = lf_enemy_catalog_get_ids(catalog, &count);
	fit = g_array_new(FALSE, FALSE, sizeof(gint));
	any = g_array_new(FALSE, FALSE, sizeof(gint));
	for (i = 0; i < count; i++) {
		const LfMobileEnemy *definition;

		if (ids[i] == CITY_WATCH_ID)
			continue;
		definition = lf_enemy_catalog_lookup(catalog, ids[i]);
		if (definition == NULL)
			continue;
		g_array_append_val(any, ids[i]);
		if (definition->level <= level + 8)
			g_array_append_val(fit, ids[i]);
	}
	from = fit->len > 0 ? fit : any;
	if (from->len == 0)
		return -1;
	return g_array_index(from, gint, lf_hunt_hash(seed, 0x6b696e64u, 0) % from->len);
}

/* an offer's seed: the character, the location, the day, the slot */
static guint32
offer_seed(
	LfHunts *self,
	gint     map_x,
	gint     map_y,
	guint64  day,
	guint    slot
){
	return lf_hunt_hash(self->salt, (guint32)(map_x + map_y * 1000), (guint32)(day * 8u + slot));
}

/* the board: fresh prey (NULL difficulty: normal), then the ledger's */
static GPtrArray *
build_board(
	LfHunts          *self,
	LfHuntDifficulty  difficulty
){
	GPtrArray *offers;
	LfEnemyCatalog *catalog;
	LfRevenants *revenants;
	guint64 day;
	gint map_x;
	gint map_y;
	gint level;
	guint slot;

	offers = g_ptr_array_new_with_free_func((GDestroyNotify)lf_prey_unref);
	if (!board_place(self, &map_x, &map_y, NULL, NULL))
		return offers;
	catalog = lf_session_get_enemies(self->session);
	day = now_of(self) / DAY_SECONDS;
	level = player_level(self);

	/* --- the day's prey --- */
	for (slot = 0; catalog != NULL && slot < LF_HUNTS_BOARD_PREY; slot++) {
		const gchar *kind_name;
		guint32 seed;
		gint kind;

		seed = offer_seed(self, map_x, map_y, day, slot);
		if (is_taken(self, seed))
			continue;
		kind = pick_kind(self, seed, level);
		if (kind < 0)
			break;
		kind_name = lf_enemy_catalog_get_name(catalog, kind);
		g_ptr_array_add(offers, lf_prey_new(seed, kind, kind_name, kind >= 128, level, difficulty));
	}

	/* --- the ledger's living revenants that bide --- */
	revenants = lf_revenants_get_for_session(self->session);
	if (revenants != NULL) {
		g_autoptr(GPtrArray) list = NULL;
		guint added;
		guint i;

		list = lf_revenants_list(revenants);
		added = 0;
		for (i = 0; i < list->len && added < LF_HUNTS_BOARD_REVENANTS; i++) {
			LfRevenant *revenant;
			gint grade_level;

			revenant = (LfRevenant *)g_ptr_array_index(list, i);
			if (lf_revenant_get_state(revenant) != LF_REVENANT_STATE_BIDING)
				continue;
			if (self->hunt != NULL && lf_prey_get_revenant_id(self->hunt->prey) == lf_revenant_get_id(revenant))
				continue;
			grade_level = lf_revenant_level_for_grade(lf_revenant_get_level(revenant),
			                                          lf_revenant_get_grade(revenant));
			g_ptr_array_add(offers,
			                lf_prey_new_revenant(lf_revenant_get_id(revenant), lf_revenant_get_seed(revenant),
			                                     lf_revenant_get_name(revenant),
			                                     lf_revenant_get_mobile_id(revenant),
			                                     lf_revenant_get_kind_name(revenant),
			                                     lf_revenant_is_humanoid(revenant), grade_level,
			                                     lf_revenant_rank_for_grade(lf_revenant_get_rank(revenant),
			                                                                lf_revenant_get_grade(revenant)),
			                                     difficulty));
			added++;
		}
	}
	return offers;
}

GPtrArray *
lf_hunts_list_board(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	return build_board(self, LF_HUNT_DIFFICULTY_NORMAL);
}

LfPrey *
lf_hunts_get_offer(
	LfHunts          *self,
	guint             index,
	LfHuntDifficulty  difficulty
){
	g_autoptr(GPtrArray) offers = NULL;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);

	offers = build_board(self, difficulty);
	if (index >= offers->len)
		return NULL;
	return lf_prey_ref((LfPrey *)g_ptr_array_index(offers, index));
}

LfPrey *
lf_hunts_accept(
	LfHunts           *self,
	guint              index,
	LfHuntDifficulty   difficulty,
	GError           **error
){
	g_autoptr(LfPrey) prey = NULL;
	Hunt *hunt;
	guint32 seed;
	gdouble dx;
	gdouble dz;
	guint64 interval;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (self->hunt != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are already hunting %s",
		            lf_prey_get_name(self->hunt->prey));
		return NULL;
	}
	if (difficulty < LF_HUNT_DIFFICULTY_NORMAL || difficulty > LF_HUNT_DIFFICULTY_NIGHTMARE) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown difficulty %d", (gint)difficulty);
		return NULL;
	}
	prey = lf_hunts_get_offer(self, index, difficulty);
	if (prey == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the board has no offer %u", index);
		return NULL;
	}

	/* --- the hunt: from the board, to a lair set by the seed --- */
	hunt = hunt_new();
	hunt->id = self->next_hunt++;
	hunt->prey = g_steal_pointer(&prey);
	board_place(self, NULL, NULL, &hunt->start_x, &hunt->start_z);
	seed = lf_prey_get_seed(hunt->prey);
	lf_hunt_lair_offset(seed, &dx, &dz);
	hunt->lair_x = hunt->start_x + dx;
	hunt->lair_z = hunt->start_z + dz;
	hunt->started = now_of(self);
	interval = lf_hunt_torment_interval(difficulty, seed, 0);
	hunt->next_torment = interval > 0 ? hunt->started + interval : 0;
	self->hunt = hunt;
	if (lf_prey_get_revenant_id(hunt->prey) == 0) {
		g_array_append_val(self->taken, seed);
		if (self->taken->len > LF_HUNTS_TAKEN_MAX)
			g_array_remove_index(self->taken, 0);
	}
	emit_hook(self, LF_HOOK_HUNT_STARTED, hunt, LF_HUNT_OUTCOME_NONE, 0, 0, NULL);
	g_signal_emit(self, signals[SIGNAL_STARTED], 0, hunt->prey);
	touch(self);
	return self->hunt != NULL ? self->hunt->prey : NULL;
}

/* =========================================================================
 * Signs
 * ========================================================================= */

/* the compass point from a found sign to what comes next */
static const gchar *
bearing_on(
	LfHunts *self,
	gdouble  from_x,
	gdouble  from_z
){
	gdouble x;
	gdouble z;

	if (!lf_hunts_get_next_sign(self, &x, &z)) {
		x = self->hunt->lair_x;
		z = self->hunt->lair_z;
	}
	if (metres_between(from_x, from_z, x, z) < LF_HUNT_SIGN_FIND_METRES)
		return "here";
	return lf_hunt_bearing(x - from_x, z - from_z);
}

/* --- gaps (G10): lairs in dungeons (hunts.dungeon-lairs) --- */

#define DUNGEON_LAIR_PIXELS (2)

static gboolean
is_dungeon_type(LfLocationType type)
{
	return type == LF_LOCATION_TYPE_DUNGEON_LABYRINTH || type == LF_LOCATION_TYPE_DUNGEON_KEEP ||
	       type == LF_LOCATION_TYPE_DUNGEON_RUIN || type == LF_LOCATION_TYPE_GRAVEYARD ||
	       type == LF_LOCATION_TYPE_COVEN;
}

/*
 * hunt_dungeon:
 * The dungeon nearest the lair, within DUNGEON_LAIR_PIXELS map pixels of
 * the lair's (the square round it, the nearest first, then the lowest
 * row and column): the prey lairs in it.  FALSE with the option off, no
 * world maps, or none near.  Asked once a hunt (and again after a load).
 */
static gboolean
hunt_dungeon(LfHunts *self)
{
	LfWorld *world;
	LfMapsFile *maps;
	gint cx;
	gint cy;
	gint best;
	gint dx;
	gint dy;

	if (self->hunt == NULL || !option_bool(self, "hunts-dungeon-lairs", FALSE))
		return FALSE;
	if (self->hunt->dungeon_checked)
		return self->hunt->in_dungeon;
	world = world_of(self);
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return FALSE;   /* asked again once there is a world */
	self->hunt->dungeon_checked = TRUE;
	lf_map_coords_world_coord_to_map_pixel((gint)self->hunt->lair_x, (gint)self->hunt->lair_z, &cx, &cy);
	best = G_MAXINT;
	for (dy = -DUNGEON_LAIR_PIXELS; dy <= DUNGEON_LAIR_PIXELS; dy++) {
		for (dx = -DUNGEON_LAIR_PIXELS; dx <= DUNGEON_LAIR_PIXELS; dx++) {
			g_autoptr(LfLocation) location = NULL;
			const LfLocationSummary *summary;
			guint region;
			guint index;

			if (dx * dx + dy * dy >= best ||
			    !lf_maps_file_find_location_at_map_pixel(maps, cx + dx, cy + dy, &region, &index, NULL))
				continue;
			location = lf_maps_file_get_location(maps, region, index, NULL);
			summary = location != NULL ? lf_location_get_summary(location) : NULL;
			if (summary == NULL || !is_dungeon_type(summary->location_type))
				continue;
			best = dx * dx + dy * dy;
			self->hunt->in_dungeon = TRUE;
			self->hunt->dungeon_mx = cx + dx;
			self->hunt->dungeon_my = cy + dy;
			g_free(self->hunt->dungeon_name);
			self->hunt->dungeon_name = g_strdup(lf_location_get_name(location));
		}
	}
	return self->hunt->in_dungeon;
}

/* revealed in a dungeon: the lair moves to the dungeon's map pixel (its middle), so the pins and the tracker lead there */
static void
lair_to_dungeon(LfHunts *self)
{
	gint wx;
	gint wz;

	if (!hunt_dungeon(self))
		return;
	lf_map_coords_map_pixel_to_world_coord(self->hunt->dungeon_mx, self->hunt->dungeon_my, &wx, &wz);
	self->hunt->lair_x = (gdouble)wx + 16384.0;
	self->hunt->lair_z = (gdouble)wz + 16384.0;
}

gboolean
lf_hunts_get_lair_dungeon(
	LfHunts      *self,
	const gchar **out_name,
	gint         *out_map_x,
	gint         *out_map_y
){
	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (!hunt_dungeon(self))
		return FALSE;
	if (out_name != NULL)
		*out_name = self->hunt->dungeon_name;
	if (out_map_x != NULL)
		*out_map_x = self->hunt->dungeon_mx;
	if (out_map_y != NULL)
		*out_map_y = self->hunt->dungeon_my;
	return TRUE;
}

/*
 * dungeon_stand:
 * The revealed prey of a dungeon lair stands when the player is inside
 * that dungeon: at the start marker farthest from the player (deep in
 * it, away from the way in), else beside the player.
 */
static void
dungeon_stand(LfHunts *self)
{
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	LfScene *scene;
	LfEnemy *enemy;
	gfloat feet[3];
	gfloat best[3];
	gfloat far;
	gint mx;
	gint my;
	guint n;
	guint i;

	if (self->hunt == NULL || !lf_hunts_is_revealed(self) || !hunt_dungeon(self) ||
	    lf_hunts_get_prey_enemy(self) != NULL)
		return;
	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON ||
	    !lf_world_get_map_pixel(world, &mx, &my) || mx != self->hunt->dungeon_mx || my != self->hunt->dungeon_my)
		return;
	scene = lf_world_get_scene(world);
	if (scene == NULL || player_of(self) == NULL)
		return;
	lf_entity_get_position(player_of(self), feet);
	memcpy(best, feet, sizeof(best));
	best[0] += 2.0f;
	far = -1.0f;
	n = lf_scene_get_marker_count(scene, LF_SCENE_MARKER_START);
	for (i = 0; i < n; i++) {
		gfloat at[3];
		gfloat d;

		if (!lf_scene_get_marker(scene, LF_SCENE_MARKER_START, i, at))
			continue;
		d = (at[0] - feet[0]) * (at[0] - feet[0]) + (at[2] - feet[2]) * (at[2] - feet[2]);
		if (d > far) {
			far = d;
			memcpy(best, at, sizeof(best));
		}
	}
	enemy = lf_hunts_stand_prey(self, best, &error);
	if (enemy == NULL)
		g_message("hunts: the prey does not stand in its dungeon: %s", error->message);
	else if (self->hunt != NULL)
		g_signal_emit(self, signals[SIGNAL_STOOD], 0, self->hunt->prey, enemy);
}

/* the next sign is found (as @kind); its words, the signals */
static gchar *
discover(
	LfHunts        *self,
	LfHuntSignKind  kind
){
	gchar *text;
	Sign sign;
	guint index;

	index = self->hunt->signs->len;
	lf_hunts_get_next_sign(self, &sign.x, &sign.z);
	sign.kind = kind;
	g_array_append_val(self->hunt->signs, sign);
	text = lf_hunt_make_sign_text(self->hunt->prey, kind, index, bearing_on(self, sign.x, sign.z));
	g_signal_emit(self, signals[SIGNAL_SIGN_FOUND], 0, self->hunt->prey, kind, index, text);
	if (lf_hunts_is_revealed(self)) {
		/* gaps (G10): a lair in a dungeon: the lair is the dungeon's */
		lair_to_dungeon(self);
		g_signal_emit(self, signals[SIGNAL_REVEALED], 0, self->hunt->prey);
	}
	touch(self);
	return text;
}

gboolean
lf_hunts_find_signs(
	LfHunts *self,
	gdouble  world_x,
	gdouble  world_z
){
	gdouble x;
	gdouble z;
	guint index;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);

	if (self->hunt == NULL || !lf_hunts_get_next_sign(self, &x, &z))
		return FALSE;
	if (metres_between(world_x, world_z, x, z) > LF_HUNT_SIGN_FIND_METRES)
		return FALSE;
	index = self->hunt->signs->len;
	g_free(discover(self, lf_hunt_sign_kind(lf_prey_get_seed(self->hunt->prey), index, lf_hunts_get_signs_needed(self))));
	return TRUE;
}

gboolean
lf_hunts_ask_rumour(
	LfHunts  *self,
	GError  **error
){
	guint64 day;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->hunt == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not hunting anything");
		return FALSE;
	}
	if (lf_hunts_is_revealed(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you know where %s lairs already",
		            lf_prey_get_name(self->hunt->prey));
		return FALSE;
	}
	day = now_of(self) / DAY_SECONDS + 1;
	if (self->rumour_day == day) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "nobody here has heard anything new today");
		return FALSE;
	}
	self->rumour_day = day;
	g_free(discover(self, LF_HUNT_SIGN_RUMOUR));
	return TRUE;
}

/*
 * on_topic_asked:
 * Gaps (G10, U13.3): rumours beyond the board.  A townsperson asked "Any
 * news?" while a hunt runs answers with the prey's rumour, once a game day
 * (the same day the board's Rumours counts): the next sign is found as a
 * rumour and the answer is its words.  Refused (no hunt, the lair known,
 * already heard today) the answer stays the town's own news.
 */
static gboolean
on_topic_asked(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *text = NULL;
	LfHunts *self;
	guint64 day;

	self = LF_HUNTS(user_data);
	if (!lf_hunts_is_enabled(self) || self->hunt == NULL || lf_hunts_is_revealed(self) ||
	    g_strcmp0(lf_hook_event_get_string(event, "question"), "news") != 0)
		return FALSE;
	day = now_of(self) / DAY_SECONDS + 1;
	if (self->rumour_day == day)
		return FALSE;
	self->rumour_day = day;
	text = discover(self, LF_HUNT_SIGN_RUMOUR);
	if (text != NULL) {
		g_autofree gchar *answer = g_strdup_printf(LF_TR("About %s? %s"), lf_prey_get_name(self->hunt->prey), text);

		lf_hook_event_set_string(event, "answer", answer);
	}
	return FALSE;
}

/* =========================================================================
 * The prey's foe
 * ========================================================================= */

static guint
prey_mark_of(LfEnemy *enemy)
{
	return GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(enemy), PREY_DATA_KEY));
}

/* links @enemy to the hunt under way */
static void
link_prey(
	LfHunts *self,
	LfEnemy *enemy
){
	g_object_set_data(G_OBJECT(enemy), PREY_DATA_KEY, GUINT_TO_POINTER(self->hunt->id));
	self->hunt->prey_load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
	g_free(self->hunt->prey_space);
	self->hunt->prey_space = space_key_of(self);
}

LfEnemy *
lf_hunts_get_prey_enemy(LfHunts *self)
{
	LfEntityManager *entities;
	LfEntity *entity;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);

	entities = entities_of(self);
	if (self->hunt == NULL || entities == NULL || self->hunt->prey_load_id == 0)
		return NULL;
	entity = lf_entity_manager_find(entities, self->hunt->prey_load_id);
	if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
		return NULL;
	return prey_mark_of(LF_ENEMY(entity)) == self->hunt->id ? LF_ENEMY(entity) : NULL;
}

/* a board prey's strength on its fresh foe (inside its entity-spawned) */
static void
apply_prey(
	LfHunts *self,
	LfEnemy *enemy
){
	LfEntity *entity;
	LfFoes *foes;
	LfPrey *prey;
	gdouble damage;
	gint health;

	entity = LF_ENTITY(enemy);
	prey = self->hunt->prey;
	lf_entity_set_level(entity, lf_prey_get_level(prey));
	foes = lf_foes_get_for_session(self->session);
	if (foes == NULL || !lf_foes_promote(foes, enemy, lf_prey_get_rank(prey), lf_prey_get_affixes(prey)))
		lf_enemy_set_rank(enemy, lf_prey_get_rank(prey), lf_prey_get_affixes(prey), 1.0);
	health = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) *
	                           lf_hunt_health_scale(lf_prey_get_difficulty(prey))), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, health);
	lf_entity_set_health(entity, health);
	damage = lf_enemy_get_damage_scale(enemy) * lf_hunt_damage_scale(lf_prey_get_difficulty(prey));
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy), damage);
	lf_entity_set_name(entity, lf_prey_get_name(prey));
	lf_enemy_set_hostile(enemy, TRUE);
	if (foes != NULL)
		lf_foes_apply_look(foes, enemy);
	link_prey(self, enemy);
}

static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	LfEnemy *enemy;

	self = LF_HUNTS(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)) || self->hunt == NULL)
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));
	if (self->spawning && prey_mark_of(enemy) == 0 &&
	    lf_enemy_get_mobile_id(enemy) == lf_prey_get_mobile_id(self->hunt->prey)) {
		self->spawning = FALSE;
		apply_prey(self, enemy);
	} else if (self->spawning_minion) {
		g_object_set_data(G_OBJECT(enemy), MINION_DATA_KEY, GUINT_TO_POINTER(self->hunt->id));
		lf_entity_set_level(LF_ENTITY(enemy), MAX(lf_prey_get_level(self->hunt->prey) - 3, 1));
	}
	return FALSE;
}

/* the revenant prey's ledger, or NULL */
static LfRevenants *
ledger_of(LfHunts *self)
{
	return self->session != NULL ? lf_revenants_get_for_session(self->session) : NULL;
}

LfEnemy *
lf_hunts_stand_prey(
	LfHunts       *self,
	const gfloat  *feet,
	GError       **error
){
	LfEntityManager *entities;
	LfEntity *player;
	LfEnemy *enemy;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	g_return_val_if_fail(feet != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	if (self->hunt == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not hunting anything");
		return NULL;
	}
	if (lf_hunts_get_prey_enemy(self) != NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s stands already", lf_prey_get_name(self->hunt->prey));
		return NULL;
	}
	entities = entities_of(self);
	if (entities == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the session has no entities");
		return NULL;
	}

	/* --- a revenant stands through its ledger, as strong as its grade --- */
	if (lf_prey_get_revenant_id(self->hunt->prey) != 0) {
		LfRevenants *revenants;

		revenants = ledger_of(self);
		if (revenants == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the session has no feud ledger");
			return NULL;
		}
		enemy = lf_revenants_stand(revenants, lf_prey_get_revenant_id(self->hunt->prey), feet, error);
		if (enemy == NULL)
			return NULL;
		link_prey(self, enemy);
	} else {
		self->spawning = TRUE;
		enemy = lf_entity_manager_spawn_enemy(entities, lf_prey_get_mobile_id(self->hunt->prey), feet, error);
		if (enemy != NULL && self->spawning) {
			/* no hook bus reached us */
			self->spawning = FALSE;
			apply_prey(self, enemy);
		}
		self->spawning = FALSE;
		if (enemy == NULL)
			return NULL;
	}
	player = player_of(self);
	if (lf_enemy_get_ai(enemy) != NULL && player != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(enemy), player);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return enemy;
}

/* engine feet at a world position (the player's height), outside only */
static gboolean
feet_at(
	LfHunts *self,
	gdouble  x,
	gdouble  z,
	gfloat  *feet
){
	LfStreamingPlan *plan;
	gfloat here[3];

	plan = plan_of(self);
	if (plan == NULL || player_of(self) == NULL)
		return FALSE;
	lf_entity_get_position(player_of(self), here);
	lf_streaming_plan_world_to_engine(plan, x, z, feet);
	feet[1] = here[1];
	return TRUE;
}

LfEnemy *
lf_hunts_ambush(
	LfHunts  *self,
	GError  **error
){
	LfEntity *player;
	LfEnemy *enemy;
	gfloat feet[3];
	gfloat away[2];
	gfloat length;
	gdouble px;
	gdouble pz;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	player = player_of(self);
	if (self->hunt == NULL || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not hunting anything");
		return NULL;
	}

	/* --- behind the player: away from the lair (its approach), else -X --- */
	lf_entity_get_position(player, feet);
	away[0] = -1.0f;
	away[1] = 0.0f;
	if (player_world(self, &px, &pz)) {
		gfloat lair[3];

		if (feet_at(self, self->hunt->lair_x, self->hunt->lair_z, lair)) {
			away[0] = feet[0] - lair[0];
			away[1] = feet[2] - lair[2];
		}
	}
	length = sqrtf(away[0] * away[0] + away[1] * away[1]);
	if (length < 1e-3f) {
		away[0] = -1.0f;
		away[1] = 0.0f;
		length = 1.0f;
	}
	feet[0] += away[0] / length * 4.0f;
	feet[2] += away[1] / length * 4.0f;
	enemy = lf_hunts_stand_prey(self, feet, error);
	if (enemy == NULL)
		return NULL;

	/* --- it strikes first --- */
	lf_entity_damage(player, lf_hunt_ambush_blow(lf_prey_get_difficulty(self->hunt->prey),
	                                             lf_entity_get_max_health(player)),
	                 LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(enemy));
	if (self->hunt != NULL)
		g_signal_emit(self, signals[SIGNAL_AMBUSHED], 0, self->hunt->prey, enemy);
	return enemy;
}

/* =========================================================================
 * Torment
 * ========================================================================= */

/* may foes stand here (the wilderness, a dungeon)? */
static gboolean
foes_may_stand(LfHunts *self)
{
	LfWorld *world;
	LfSpace space;

	world = world_of(self);
	space = world != NULL ? lf_world_get_space(world) : LF_SPACE_NONE;
	/* gaps (G10): hunts.minions-indoors: the brood follows its quarry into a building */
	if (space == LF_SPACE_INTERIOR && option_bool(self, "hunts-minions-indoors", FALSE))
		return TRUE;
	return space == LF_SPACE_EXTERIOR || space == LF_SPACE_DUNGEON;
}

/* its minions round the player */
static guint
send_minions(LfHunts *self)
{
	LfEntityManager *entities;
	LfEntity *player;
	gfloat feet[3];
	gfloat ring;
	guint count;
	guint sent;
	guint i;

	entities = entities_of(self);
	player = player_of(self);
	if (entities == NULL || player == NULL)
		return 0;
	lf_entity_get_position(player, feet);
	count = MIN(lf_hunt_minion_count(lf_prey_get_difficulty(self->hunt->prey)), LF_HUNT_MINIONS_MAX);
	/* a room is small: indoors they come in at three metres, not seven */
	ring = world_of(self) != NULL && lf_world_get_space(world_of(self)) == LF_SPACE_INTERIOR ? 3.0f : 7.0f;
	sent = 0;
	for (i = 0; i < count; i++) {
		LfEnemy *minion;
		gfloat spot[3];
		gfloat angle;

		angle = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)count;
		spot[0] = feet[0] + cosf(angle) * ring;
		spot[1] = feet[1];
		spot[2] = feet[2] + sinf(angle) * ring;
		self->spawning_minion = TRUE;
		minion = lf_entity_manager_spawn_enemy(entities, lf_prey_get_mobile_id(self->hunt->prey), spot, NULL);
		self->spawning_minion = FALSE;
		if (minion == NULL)
			break;
		lf_enemy_set_hostile(minion, TRUE);
		if (lf_enemy_get_ai(minion) != NULL)
			lf_enemy_ai_set_target(lf_enemy_get_ai(minion), player);
		sent++;
	}
	return sent;
}

LfHuntTorment
lf_hunts_torment(
	LfHunts  *self,
	GError  **error
){
	g_autofree gchar *text = NULL;
	LfHuntDifficulty difficulty;
	LfHuntTorment torment;
	LfEntity *player;
	const gchar *name;
	guint64 now;
	guint64 interval;
	guint32 seed;

	g_return_val_if_fail(LF_IS_HUNTS(self), LF_HUNT_TORMENT_MINIONS);
	g_return_val_if_fail(error == NULL || *error == NULL, LF_HUNT_TORMENT_MINIONS);

	if (self->hunt == NULL || lf_prey_get_difficulty(self->hunt->prey) == LF_HUNT_DIFFICULTY_NORMAL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no hard or nightmare hunt is under way");
		return LF_HUNT_TORMENT_MINIONS;
	}
	difficulty = lf_prey_get_difficulty(self->hunt->prey);
	seed = lf_prey_get_seed(self->hunt->prey);
	name = lf_prey_get_name(self->hunt->prey);
	torment = lf_hunt_torment_kind(difficulty, seed, self->hunt->torments);
	if (torment == LF_HUNT_TORMENT_MINIONS && !foes_may_stand(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "its minions wait for you outside");
		return torment;
	}
	now = now_of(self);
	player = player_of(self);

	/* --- what it does --- */
	switch (torment) {
	case LF_HUNT_TORMENT_MINIONS:
		send_minions(self);
		text = g_strdup_printf(LF_TR("%s sends its brood after you!"), name);
		break;
	case LF_HUNT_TORMENT_HOBBLE:
		self->hunt->hobble_until = now + LF_HUNT_DEBUFF_SECONDS;
		text = g_strdup_printf(LF_TR("A curse of %s drags at your legs. You are hobbled."), name);
		break;
	case LF_HUNT_TORMENT_UNNERVE:
		self->hunt->unnerve_until = now + LF_HUNT_DEBUFF_SECONDS;
		text = g_strdup_printf(LF_TR("You feel %s watching you. Your hands will not steady."), name);
		break;
	case LF_HUNT_TORMENT_THEFT:
	default: {
		gint gold;
		gint amount;

		gold = player != NULL ? lf_entity_get_gold(player) : 0;
		amount = lf_hunt_theft_amount(difficulty, gold, lf_prey_get_level(self->hunt->prey));
		if (amount > 0 && player != NULL) {
			lf_entity_set_gold(player, gold - amount);
			self->hunt->stash += amount;
			text = g_strdup_printf(LF_TR("Something cut your purse: %d gold is gone. %s laughs from the dark."),
			                       amount, name);
		} else {
			text = g_strdup_printf(LF_TR("%s rifles your pack in the night, but finds no gold."), name);
		}
		break;
	}
	}

	/* --- the next one --- */
	self->hunt->torments++;
	interval = lf_hunt_torment_interval(difficulty, seed, self->hunt->torments);
	self->hunt->next_torment = interval > 0 ? now + interval : 0;
	g_signal_emit(self, signals[SIGNAL_TORMENTED], 0, self->hunt->prey, torment, text);
	touch(self);
	return torment;
}

/* the curses on the formulas */
static gboolean
on_move_speed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;

	self = LF_HUNTS(user_data);
	if (lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_HOBBLE) > 0)
		lf_hook_event_set_double(event, "value", lf_hook_event_get_double(event, "value", 0.0) *
		                         LF_HUNT_HOBBLE_SCALE);
	return FALSE;
}

static gboolean
on_to_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;

	self = LF_HUNTS(user_data);
	if (lf_hook_event_get_boolean(event, "player", FALSE) &&
	    lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_UNNERVE) > 0)
		lf_hook_event_set_int(event, "value", lf_hook_event_get_int(event, "value", 0) - LF_HUNT_UNNERVE_TO_HIT);
	return FALSE;
}

/*
 * the formula handlers are connected only while a curse lasts: a formula
 * builds its hook event only when someone listens (the move speed runs
 * every physics step)
 */
static guint connect_hook(LfHunts *self, LfHookPoint point, LfHookFunc func, gint priority);

static void
sync_curse_hooks(LfHunts *self)
{
	gboolean hobbled;
	gboolean unnerved;

	if (self->hooks == NULL)
		return;
	hobbled = lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_HOBBLE) > 0;
	unnerved = lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_UNNERVE) > 0;
	if (hobbled && self->hook_ids[HOOK_MOVE_SPEED] == 0)
		self->hook_ids[HOOK_MOVE_SPEED] = connect_hook(self, LF_HOOK_FORMULA_MOVE_SPEED, on_move_speed, 0);
	else if (!hobbled && self->hook_ids[HOOK_MOVE_SPEED] != 0) {
		lf_hook_bus_disconnect(self->hooks, self->hook_ids[HOOK_MOVE_SPEED]);
		self->hook_ids[HOOK_MOVE_SPEED] = 0;
	}
	if (unnerved && self->hook_ids[HOOK_TO_HIT] == 0)
		self->hook_ids[HOOK_TO_HIT] = connect_hook(self, LF_HOOK_FORMULA_TO_HIT, on_to_hit, 0);
	else if (!unnerved && self->hook_ids[HOOK_TO_HIT] != 0) {
		lf_hook_bus_disconnect(self->hooks, self->hook_ids[HOOK_TO_HIT]);
		self->hook_ids[HOOK_TO_HIT] = 0;
	}
}

/* =========================================================================
 * The end
 * ========================================================================= */

/* the DFU Armor template indices of a vendor slot: Cuirass 0, Gauntlets 1, Greaves 2, Left and Right
 * Pauldron 3 and 4, Helm 5, Boots 6, Buckler 7, Round, Kite and Tower Shield 8 .. 10 */
static gint
slot_template(
	LfHuntArmorSlot slot,
	LfRandom       *random
){
	switch (slot) {
	case LF_HUNT_ARMOR_CUIRASS:
		return 0;
	case LF_HUNT_ARMOR_GAUNTLETS:
		return 1;
	case LF_HUNT_ARMOR_GREAVES:
		return 2;
	case LF_HUNT_ARMOR_PAULDRON:
		return 3 + lf_random_range(random, 0, 2);
	case LF_HUNT_ARMOR_HELM:
		return 5;
	case LF_HUNT_ARMOR_BOOTS:
		return 6;
	case LF_HUNT_ARMOR_SHIELD:
		return 7 + lf_random_range(random, 0, 4);
	case LF_HUNT_ARMOR_ANY:
	default:
		return -1;
	}
}

/* the kill's piece of gear: a weapon or armour of the tier at its level; armour in the vendor's slot when
 * one is chosen (@slot) */
static LfItem *
make_piece(
	LfHunts         *self,
	gint             kind,
	LfItemTier       tier,
	guint64          seed,
	LfHuntArmorSlot  slot
){
	g_autoptr(LfRandom) random = NULL;
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfMobileGender gender;
	LfItem *item;
	LfGear *gear;
	gint level;

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL)
		return NULL;
	player = player_of(self);
	level = player_level(self);
	gender = player != NULL ? lf_entity_get_gender(player) : LF_MOBILE_GENDER_MALE;
	random = lf_random_new(seed);
	item = NULL;
	if (kind == 2 && slot != LF_HUNT_ARMOR_ANY) {
		g_autoptr(GError) error = NULL;
		gint template_index;

		/* the group index of the piece in the armour group: the DFU Armor order */
		template_index = slot_template(slot, random);
		item = lf_item_new_with_gender(templates, LF_ITEM_GROUP_ARMOR, template_index,
		                               lf_formulas_random_armor_material(level, random),
		                               gender == LF_MOBILE_GENDER_FEMALE, &error);
		if (item == NULL)
			g_warning("hunts: the vendor's %s: %s", lf_hunt_armor_slot_get_label(slot), error->message);
	}
	if (item == NULL)
		item = kind == 2 ? lf_item_builder_create_random_armor(templates, level, gender, random)
		                 : lf_item_builder_create_random_weapon(templates, level, gender, random);
	if (item == NULL)
		return NULL;
	gear = lf_gear_get_for_session(self->session);
	if (gear == NULL || !lf_gear_apply_tier(gear, item, tier, CLAMP(level, 1, 100), random))
		lf_item_set_tier(item, tier);
	return item;
}

/* the hunt ends: rewards for a kill, the hook, the signal */
static void
end_hunt(
	LfHunts       *self,
	LfHuntOutcome  outcome,
	LfEnemy       *enemy
){
	g_autoptr(LfItem) reward = NULL;
	g_autofree gchar *text = NULL;
	Hunt *hunt;
	LfEntity *player;
	LfHuntDifficulty difficulty;
	gint currency;
	gint gold;
	gint grade;

	hunt = self->hunt;
	self->hunt = NULL;
	player = player_of(self);
	difficulty = lf_prey_get_difficulty(hunt->prey);
	grade = 0;
	if (lf_prey_get_revenant_id(hunt->prey) != 0 && ledger_of(self) != NULL &&
	    lf_revenants_get(ledger_of(self), lf_prey_get_revenant_id(hunt->prey)) != NULL)
		grade = lf_revenant_get_grade(lf_revenants_get(ledger_of(self), lf_prey_get_revenant_id(hunt->prey)));
	currency = lf_hunt_reward_currency(difficulty, outcome, grade);
	gold = 0;

	/* --- the rewards: marks; for a kill also the bounty, the stolen gold and a piece --- */
	self->currency += currency;
	if (outcome == LF_HUNT_OUTCOME_SLAIN) {
		LfContainer *corpse;

		gold = lf_hunt_reward_gold(difficulty, lf_prey_get_level(hunt->prey)) + hunt->stash;
		if (player != NULL)
			lf_entity_set_gold(player, lf_entity_get_gold(player) + gold);
		reward = make_piece(self, (gint)(lf_prey_get_seed(hunt->prey) & 1u) + 1, lf_hunt_reward_tier(difficulty),
		                    (guint64)lf_prey_get_seed(hunt->prey) ^ 0x68756e74000000ull, LF_HUNT_ARMOR_ANY);
		if (reward != NULL) {
			lf_item_set_identified(reward, TRUE);
			corpse = enemy != NULL && lf_prey_get_revenant_id(hunt->prey) == 0 ? lf_enemy_get_corpse(enemy) : NULL;
			if (corpse != NULL)
				lf_item_collection_add(lf_container_get_items(corpse), reward);
			else if (player != NULL)
				lf_item_collection_add(lf_entity_get_items(player), reward);
		}
		self->completed[difficulty_slot(difficulty)]++;
		if (reward != NULL) {
			g_autofree gchar *reward_name = lf_item_get_name(reward);

			text = g_strdup_printf(LF_TR("%s is dead. The hunt pays %d gold and %d hunt marks, and its hoard holds %s."),
			                       lf_prey_get_name(hunt->prey), gold, currency, reward_name);
		} else
			text = g_strdup_printf(LF_TR("%s is dead. The hunt pays %d gold and %d hunt marks."),
			                       lf_prey_get_name(hunt->prey), gold, currency);
	} else if (outcome == LF_HUNT_OUTCOME_SPARED) {
		text = g_strdup_printf(LF_TR("You spared %s. The hunt pays %d hunt marks."), lf_prey_get_name(hunt->prey),
		                       currency);
	} else if (outcome == LF_HUNT_OUTCOME_ABANDONED) {
		text = g_strdup_printf(LF_TR("You give up the hunt for %s."), lf_prey_get_name(hunt->prey));
	} else {
		text = g_strdup_printf(LF_TR("The hunt for %s has failed."), lf_prey_get_name(hunt->prey));
	}
	emit_hook(self, LF_HOOK_HUNT_ENDED, hunt, outcome, currency, gold, reward);
	g_signal_emit(self, signals[SIGNAL_ENDED], 0, hunt->prey, outcome, text);
	hunt_free(hunt);
	touch(self);
}

static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	LfEnemy *enemy;

	self = LF_HUNTS(user_data);
	if (self->hunt == NULL || !LF_IS_ENEMY(lf_hook_event_get_subject(event)))
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));
	/* a revenant prey ends with its feud (revenant-ended) */
	if (prey_mark_of(enemy) != self->hunt->id || lf_prey_get_revenant_id(self->hunt->prey) != 0)
		return FALSE;
	end_hunt(self, LF_HUNT_OUTCOME_SLAIN, enemy);
	return FALSE;
}

static gboolean
on_revenant_ended(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	const gchar *end;
	LfHuntOutcome outcome;
	GObject *subject;

	self = LF_HUNTS(user_data);
	if (self->hunt == NULL || lf_prey_get_revenant_id(self->hunt->prey) == 0 ||
	    (guint)lf_hook_event_get_int(event, "id", 0) != lf_prey_get_revenant_id(self->hunt->prey))
		return FALSE;
	end = lf_hook_event_get_string(event, "end");
	if (g_strcmp0(end, "slain") == 0 || g_strcmp0(end, "lair-cleared") == 0)
		outcome = LF_HUNT_OUTCOME_SLAIN;
	else if (g_strcmp0(end, "spared") == 0)
		outcome = LF_HUNT_OUTCOME_SPARED;
	else
		outcome = LF_HUNT_OUTCOME_FAILED;
	subject = lf_hook_event_get_subject(event);
	end_hunt(self, outcome, subject != NULL && LF_IS_ENEMY(subject) ? LF_ENEMY(subject) : NULL);
	return FALSE;
}

/* a revenant prey that returned on its own counts as standing */
static gboolean
on_revenant_returned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	GObject *subject;

	self = LF_HUNTS(user_data);
	subject = lf_hook_event_get_subject(event);
	if (self->hunt == NULL || lf_prey_get_revenant_id(self->hunt->prey) == 0 || subject == NULL ||
	    !LF_IS_ENEMY(subject) ||
	    (guint)lf_hook_event_get_int(event, "id", 0) != lf_prey_get_revenant_id(self->hunt->prey))
		return FALSE;
	link_prey(self, LF_ENEMY(subject));
	return FALSE;
}

/*
 * Gaps (G10): hunts.nightmare-permanent.  A nightmare hunt that killed the
 * player fails in the running session; classic death-and-reload used to
 * restore the hunt as last saved.  The seeds of the nightmare hunts that
 * killed the account's characters are kept in the profile's data
 * directory (NIGHTMARE_FILE, one hex seed a line); a hunt restored by a
 * load whose seed is there is failed again as soon as the load is done.
 */
#define NIGHTMARE_FILE "hunt-nightmares.txt"

static gboolean
nightmare_listed(guint32 seed)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *needle = NULL;

	path = lf_profile_build_data_path(lf_profile_get_active(), NIGHTMARE_FILE);
	if (!g_file_get_contents(path, &text, NULL, NULL))
		return FALSE;
	needle = g_strdup_printf("\n%08x\n", seed);
	{
		g_autofree gchar *framed = g_strconcat("\n", text, "\n", NULL);

		return strstr(framed, needle) != NULL;
	}
}

static void
remember_nightmare(
	LfHunts *self,
	guint32  seed
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *grown = NULL;
	g_autofree gchar *dir = NULL;

	(void)self;
	if (nightmare_listed(seed))
		return;
	path = lf_profile_build_data_path(lf_profile_get_active(), NIGHTMARE_FILE);
	dir = g_path_get_dirname(path);
	(void)g_mkdir_with_parents(dir, 0755);
	if (!g_file_get_contents(path, &text, NULL, NULL))
		text = g_strdup("");
	grown = g_strdup_printf("%s%08x\n", text, seed);
	if (!g_file_set_contents(path, grown, -1, &error))
		g_warning("hunts: cannot keep the nightmare death in %s: %s", path, error->message);
}

static gboolean
on_player_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;

	(void)event;
	self = LF_HUNTS(user_data);
	if (self->hunt != NULL && lf_prey_get_difficulty(self->hunt->prey) == LF_HUNT_DIFFICULTY_NIGHTMARE) {
		/* gaps (G10): hunts.nightmare-permanent: the death is written to the account so a load cannot undo it */
		if (option_bool(self, "hunts-nightmare-permanent", FALSE))
			remember_nightmare(self, lf_prey_get_seed(self->hunt->prey));
		end_hunt(self, LF_HUNT_OUTCOME_FAILED, NULL);
	}
	return FALSE;
}

gboolean
lf_hunts_abandon(
	LfHunts  *self,
	GError  **error
){
	LfEnemy *enemy;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->hunt == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "you are not hunting anything");
		return FALSE;
	}

	/* --- its foe leaves the world (a revenant bides again) --- */
	enemy = lf_hunts_get_prey_enemy(self);
	if (enemy != NULL) {
		if (lf_prey_get_revenant_id(self->hunt->prey) != 0 && ledger_of(self) != NULL) {
			g_autoptr(GError) local = NULL;

			if (!lf_revenants_release(ledger_of(self), lf_prey_get_revenant_id(self->hunt->prey), &local))
				g_message("hunts: the revenant prey stays: %s", local->message);
		} else if (entities_of(self) != NULL) {
			g_object_set_data(G_OBJECT(enemy), PREY_DATA_KEY, NULL);
			lf_entity_manager_remove(entities_of(self), LF_ENTITY(enemy));
		}
	}
	end_hunt(self, LF_HUNT_OUTCOME_ABANDONED, NULL);
	return TRUE;
}

/* =========================================================================
 * The vendor
 * ========================================================================= */

guint
lf_hunt_vendor_get_count(void)
{
	return G_N_ELEMENTS(wares);
}

const gchar *
lf_hunt_vendor_get_label(guint index)
{
	return index < G_N_ELEMENTS(wares) ? wares[index].label : NULL;
}

gint
lf_hunt_vendor_get_cost(guint index)
{
	return index < G_N_ELEMENTS(wares) ? wares[index].cost : -1;
}

gboolean
lf_hunts_vendor_buy(
	LfHunts   *self,
	guint      index,
	LfItem   **out_item,
	GError   **error
){
	g_autoptr(LfItem) item = NULL;
	const Ware *ware;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (out_item != NULL)
		*out_item = NULL;
	if (index >= G_N_ELEMENTS(wares)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the hunt vendor has no ware %u", index);
		return FALSE;
	}
	ware = &wares[index];
	if (self->currency < ware->cost) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s costs %d hunt marks; you have %d", ware->label,
		            ware->cost, self->currency);
		return FALSE;
	}
	if (ware->kind == 0) {
		/* the lure: the next sign at once */
		if (self->hunt == NULL || lf_hunts_is_revealed(self)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a lure needs a hunt with signs left to find");
			return FALSE;
		}
		self->currency -= ware->cost;
		g_free(discover(self, LF_HUNT_SIGN_RUMOUR));
		return TRUE;
	}
	item = make_piece(self, ware->kind, ware->tier, ((guint64)self->salt << 16) ^ (guint64)now_of(self) ^ index,
	                 self->vendor_slot);
	if (item == NULL || player_of(self) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the hunt vendor has nothing to sell you");
		return FALSE;
	}
	self->currency -= ware->cost;
	lf_item_set_identified(item, TRUE);
	lf_item_collection_add(lf_entity_get_items(player_of(self)), item);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	if (out_item != NULL)
		*out_item = (LfItem *)g_object_ref(item);
	return TRUE;
}

void
lf_hunts_set_vendor_slot(
	LfHunts         *self,
	LfHuntArmorSlot  slot
){
	g_return_if_fail(LF_IS_HUNTS(self));

	self->vendor_slot = (guint)slot < LF_HUNT_ARMOR_SLOT_COUNT ? slot : LF_HUNT_ARMOR_ANY;
}

LfHuntArmorSlot
lf_hunts_get_vendor_slot(LfHunts *self)
{
	g_return_val_if_fail(LF_IS_HUNTS(self), LF_HUNT_ARMOR_ANY);

	return self->vendor_slot;
}

const gchar *
lf_hunt_armor_slot_get_label(LfHuntArmorSlot slot)
{
	static const gchar *const labels[LF_HUNT_ARMOR_SLOT_COUNT] = {
		"Any piece", "Cuirass", "Gauntlets", "Greaves", "Pauldron", "Helm", "Boots", "Shield"
	};

	return (guint)slot < LF_HUNT_ARMOR_SLOT_COUNT ? labels[slot] : labels[0];
}

/* =========================================================================
 * The tick
 * ========================================================================= */

/* the walk outside: signs, the close approach, the stand */
static void
walk(LfHunts *self)
{
	gdouble px;
	gdouble pz;
	gdouble to_lair;

	if (!player_world(self, &px, &pz))
		return;
	lf_hunts_find_signs(self, px, pz);
	if (self->hunt == NULL || lf_hunts_get_prey_enemy(self) != NULL)
		return;
	to_lair = metres_between(px, pz, self->hunt->lair_x, self->hunt->lair_z);

	/* --- tracking close: one ambush roll an approach --- */
	if (to_lair <= LF_HUNT_CLOSE_METRES && !self->hunt->close) {
		guint attempt;

		self->hunt->close = TRUE;
		attempt = self->hunt->ambush_attempts++;
		if (option_bool(self, "hunts-ambush", TRUE) &&
		    lf_hunt_ambush_roll(lf_prey_get_difficulty(self->hunt->prey), lf_prey_get_seed(self->hunt->prey),
		                        attempt)) {
			g_autoptr(GError) error = NULL;

			if (lf_hunts_ambush(self, &error) == NULL)
				g_message("hunts: no ambush: %s", error->message);
			return;
		}
	} else if (to_lair > LF_HUNT_CLOSE_METRES * 1.5) {
		self->hunt->close = FALSE;
	}

	/* --- revealed and near: it stands at its lair (gaps: unless it lairs in a dungeon, where it waits) --- */
	if (lf_hunts_is_revealed(self) && to_lair <= LF_HUNT_STAND_METRES && !hunt_dungeon(self)) {
		g_autoptr(GError) error = NULL;
		LfEnemy *enemy;
		gfloat feet[3];

		if (!feet_at(self, self->hunt->lair_x, self->hunt->lair_z, feet))
			return;
		enemy = lf_hunts_stand_prey(self, feet, &error);
		if (enemy == NULL)
			g_message("hunts: the prey does not stand: %s", error->message);
		else if (self->hunt != NULL)
			g_signal_emit(self, signals[SIGNAL_STOOD], 0, self->hunt->prey, enemy);
	}
}

void
lf_hunts_update(
	LfHunts *self,
	gdouble  delta
){
	LfEntity *player;

	g_return_if_fail(LF_IS_HUNTS(self));

	if (self->hunt == NULL || !isfinite(delta) || delta <= 0.0 || is_loading(self) || !lf_hunts_is_enabled(self))
		return;
	player = player_of(self);
	if (player == NULL || lf_entity_is_dead(player))
		return;
	sync_curse_hooks(self);
	walk(self);
	/* gaps (G10): a dungeon lair's prey waits inside */
	dungeon_stand(self);

	/* --- torment on its schedule (minions wait for the wilds) --- */
	if (self->hunt != NULL && option_bool(self, "hunts-torment", TRUE) && self->hunt->next_torment != 0 &&
	    now_of(self) >= self->hunt->next_torment) {
		g_autoptr(GError) error = NULL;

		lf_hunts_torment(self, &error);
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_hunts_update(LF_HUNTS(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* =========================================================================
 * The tracker
 * ========================================================================= */

static void
add_distance(
	GPtrArray   *lines,
	const gchar *what,
	gdouble      px,
	gdouble      pz,
	gdouble      x,
	gdouble      z
){
	gdouble metres;

	metres = metres_between(px, pz, x, z);
	if (metres < LF_HUNT_SIGN_FIND_METRES)
		g_ptr_array_add(lines, g_strdup_printf("%s: here", what));
	else
		g_ptr_array_add(lines, g_strdup_printf("%s: %.0f m %s", what, metres, lf_hunt_bearing(x - px, z - pz)));
}

gchar **
lf_hunts_describe(LfHunts *self)
{
	GPtrArray *lines;
	LfPrey *prey;
	gdouble px;
	gdouble pz;
	gboolean outside;
	guint64 hobble;
	guint64 unnerve;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);

	lines = g_ptr_array_new();
	if (self->hunt == NULL) {
		g_ptr_array_add(lines, NULL);
		return (gchar **)g_ptr_array_free(lines, FALSE);
	}
	prey = self->hunt->prey;
	g_ptr_array_add(lines, g_strdup_printf("Prey: %s (%s)", lf_prey_get_name(prey),
	                                       lf_hunt_difficulty_get_label(lf_prey_get_difficulty(prey))));
	outside = player_world(self, &px, &pz);

	/* --- the signs, then the lair --- */
	if (lf_hunts_get_prey_enemy(self) != NULL) {
		g_ptr_array_add(lines, g_strdup(LF_N("It is here. Kill it!")));
	} else if (lf_hunts_is_revealed(self)) {
		if (hunt_dungeon(self))
			g_ptr_array_add(lines, g_strdup_printf(LF_TR("It lairs in %s"), self->hunt->dungeon_name));
		if (outside)
			add_distance(lines, LF_N("Its lair"), px, pz, self->hunt->lair_x, self->hunt->lair_z);
		else
			g_ptr_array_add(lines, g_strdup(LF_N("Its lair is marked on your map")));
	} else {
		gdouble x;
		gdouble z;

		g_ptr_array_add(lines, g_strdup_printf(LF_TR("Signs %u of %u, lair within %.0f m"), self->hunt->signs->len,
		                                       lf_hunts_get_signs_needed(self), lf_hunts_get_search_radius(self)));
		if (outside && lf_hunts_get_next_sign(self, &x, &z))
			add_distance(lines, LF_N("Next sign"), px, pz, x, z);
		else
			g_ptr_array_add(lines, g_strdup(LF_N("Search the wilds, or ask a board")));
	}

	/* --- what it did to the player --- */
	hobble = lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_HOBBLE);
	unnerve = lf_hunts_get_curse_left(self, LF_HUNT_TORMENT_UNNERVE);
	if (hobble > 0 || unnerve > 0) {
		GString *curse;

		curse = g_string_new("");
		if (hobble > 0)
			g_string_append_printf(curse, "Hobbled %" G_GUINT64_FORMAT ":%02" G_GUINT64_FORMAT, hobble / 3600,
			                       hobble / 60 % 60);
		if (unnerve > 0)
			g_string_append_printf(curse, "%sUnnerved %" G_GUINT64_FORMAT ":%02" G_GUINT64_FORMAT,
			                       hobble > 0 ? ", " : "", unnerve / 3600, unnerve / 60 % 60);
		g_ptr_array_add(lines, g_string_free(curse, FALSE));
	}
	if (self->hunt->stash > 0)
		g_ptr_array_add(lines, g_strdup_printf(LF_TR("It stole %d gold from you"), self->hunt->stash));
	g_ptr_array_add(lines, NULL);
	return (gchar **)g_ptr_array_free(lines, FALSE);
}

/* =========================================================================
 * Saved state
 * ========================================================================= */

static GVariant *
hunt_state(Hunt *hunt)
{
	/* lf_prey_save_state() is (transfer full): the builder takes its own reference */
	g_autoptr(GVariant) prey_state = lf_prey_save_state(hunt->prey);
	GVariantBuilder signs;
	GVariantBuilder builder;
	guint i;

	g_variant_builder_init(&signs, G_VARIANT_TYPE("a(sdd)"));
	for (i = 0; i < hunt->signs->len; i++) {
		Sign *sign;

		sign = &g_array_index(hunt->signs, Sign, i);
		g_variant_builder_add(&signs, "(sdd)", lf_enum_to_nick(LF_TYPE_HUNT_SIGN_KIND, (gint)sign->kind), sign->x,
		                      sign->z);
	}
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "id", g_variant_new_uint32(hunt->id));
	g_variant_builder_add(&builder, "{sv}", "prey", prey_state);
	g_variant_builder_add(&builder, "{sv}", "start", g_variant_new("(dd)", hunt->start_x, hunt->start_z));
	g_variant_builder_add(&builder, "{sv}", "lair", g_variant_new("(dd)", hunt->lair_x, hunt->lair_z));
	g_variant_builder_add(&builder, "{sv}", "signs", g_variant_builder_end(&signs));
	g_variant_builder_add(&builder, "{sv}", "torments", g_variant_new_uint32(hunt->torments));
	g_variant_builder_add(&builder, "{sv}", "next-torment", g_variant_new_uint64(hunt->next_torment));
	g_variant_builder_add(&builder, "{sv}", "started", g_variant_new_uint64(hunt->started));
	g_variant_builder_add(&builder, "{sv}", "hobble-until", g_variant_new_uint64(hunt->hobble_until));
	g_variant_builder_add(&builder, "{sv}", "unnerve-until", g_variant_new_uint64(hunt->unnerve_until));
	g_variant_builder_add(&builder, "{sv}", "stash", g_variant_new_int32(hunt->stash));
	g_variant_builder_add(&builder, "{sv}", "ambush-attempts", g_variant_new_uint32(hunt->ambush_attempts));
	g_variant_builder_add(&builder, "{sv}", "close", g_variant_new_boolean(hunt->close));
	g_variant_builder_add(&builder, "{sv}", "prey-load-id", g_variant_new_uint64(hunt->prey_load_id));
	g_variant_builder_add(&builder, "{sv}", "prey-space",
	                      g_variant_new_string(hunt->prey_space != NULL ? hunt->prey_space : ""));
	return g_variant_builder_end(&builder);
}

GVariant *
lf_hunts_save_state(LfHunts *self)
{
	GVariantBuilder builder;
	GVariantBuilder taken;
	guint i;

	g_return_val_if_fail(LF_IS_HUNTS(self), NULL);

	g_variant_builder_init(&taken, G_VARIANT_TYPE("au"));
	for (i = 0; i < self->taken->len; i++)
		g_variant_builder_add(&taken, "u", g_array_index(self->taken, guint32, i));
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "salt", g_variant_new_uint32(self->salt));
	g_variant_builder_add(&builder, "{sv}", "currency", g_variant_new_int32(self->currency));
	g_variant_builder_add(&builder, "{sv}", "next-hunt", g_variant_new_uint32(self->next_hunt));
	g_variant_builder_add(&builder, "{sv}", "completed",
	                      g_variant_new("(uuu)", self->completed[0], self->completed[1], self->completed[2]));
	g_variant_builder_add(&builder, "{sv}", "taken", g_variant_builder_end(&taken));
	g_variant_builder_add(&builder, "{sv}", "rumour-day", g_variant_new_uint64(self->rumour_day));
	if (self->hunt != NULL)
		g_variant_builder_add(&builder, "{sv}", "hunt", hunt_state(self->hunt));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* a typed field or an error naming it */
static GVariant *
require_field(
	GVariant            *state,
	const gchar         *key,
	const GVariantType  *type,
	GError             **error
){
	GVariant *value;

	value = g_variant_lookup_value(state, key, type);
	if (value == NULL)
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: missing or bad \"%s\"", key);
	return value;
}

static Hunt *
parse_hunt(
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) id = NULL;
	g_autoptr(GVariant) prey = NULL;
	g_autoptr(GVariant) start = NULL;
	g_autoptr(GVariant) lair = NULL;
	g_autoptr(GVariant) signs = NULL;
	g_autoptr(GVariant) torments = NULL;
	g_autoptr(GVariant) next_torment = NULL;
	g_autoptr(GVariant) started = NULL;
	g_autoptr(GVariant) hobble = NULL;
	g_autoptr(GVariant) unnerve = NULL;
	g_autoptr(GVariant) stash = NULL;
	g_autoptr(GVariant) attempts = NULL;
	g_autoptr(GVariant) close = NULL;
	g_autoptr(GVariant) load_id = NULL;
	g_autoptr(GVariant) space = NULL;
	GVariantIter iter;
	const gchar *nick;
	gdouble x;
	gdouble z;
	Hunt *hunt;

	if ((id = require_field(state, "id", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (prey = require_field(state, "prey", G_VARIANT_TYPE_VARDICT, error)) == NULL ||
	    (start = require_field(state, "start", G_VARIANT_TYPE("(dd)"), error)) == NULL ||
	    (lair = require_field(state, "lair", G_VARIANT_TYPE("(dd)"), error)) == NULL ||
	    (signs = require_field(state, "signs", G_VARIANT_TYPE("a(sdd)"), error)) == NULL ||
	    (torments = require_field(state, "torments", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (next_torment = require_field(state, "next-torment", G_VARIANT_TYPE_UINT64, error)) == NULL ||
	    (started = require_field(state, "started", G_VARIANT_TYPE_UINT64, error)) == NULL ||
	    (hobble = require_field(state, "hobble-until", G_VARIANT_TYPE_UINT64, error)) == NULL ||
	    (unnerve = require_field(state, "unnerve-until", G_VARIANT_TYPE_UINT64, error)) == NULL ||
	    (stash = require_field(state, "stash", G_VARIANT_TYPE_INT32, error)) == NULL ||
	    (attempts = require_field(state, "ambush-attempts", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (close = require_field(state, "close", G_VARIANT_TYPE_BOOLEAN, error)) == NULL ||
	    (load_id = require_field(state, "prey-load-id", G_VARIANT_TYPE_UINT64, error)) == NULL ||
	    (space = require_field(state, "prey-space", G_VARIANT_TYPE_STRING, error)) == NULL)
		return NULL;
	if (g_variant_get_uint32(id) == 0 || g_variant_get_int32(stash) < 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: bad hunt id or stash");
		return NULL;
	}
	hunt = hunt_new();
	hunt->prey = lf_prey_new_from_state(prey, error);
	if (hunt->prey == NULL) {
		hunt_free(hunt);
		return NULL;
	}
	hunt->id = g_variant_get_uint32(id);
	g_variant_get(start, "(dd)", &hunt->start_x, &hunt->start_z);
	g_variant_get(lair, "(dd)", &hunt->lair_x, &hunt->lair_z);
	if (!isfinite(hunt->start_x) || !isfinite(hunt->start_z) || !isfinite(hunt->lair_x) || !isfinite(hunt->lair_z)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: a position is not a number");
		hunt_free(hunt);
		return NULL;
	}
	g_variant_iter_init(&iter, signs);
	while (g_variant_iter_next(&iter, "(&sdd)", &nick, &x, &z)) {
		Sign sign;
		gint kind;

		if (!lf_enum_from_nick(LF_TYPE_HUNT_SIGN_KIND, nick, &kind) || !isfinite(x) || !isfinite(z)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: bad sign \"%s\"", nick);
			hunt_free(hunt);
			return NULL;
		}
		sign.kind = (LfHuntSignKind)kind;
		sign.x = x;
		sign.z = z;
		g_array_append_val(hunt->signs, sign);
	}
	if (hunt->signs->len > lf_hunt_signs_needed(lf_prey_get_difficulty(hunt->prey))) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: more signs than the hunt has");
		hunt_free(hunt);
		return NULL;
	}
	hunt->torments = g_variant_get_uint32(torments);
	hunt->next_torment = g_variant_get_uint64(next_torment);
	hunt->started = g_variant_get_uint64(started);
	hunt->hobble_until = g_variant_get_uint64(hobble);
	hunt->unnerve_until = g_variant_get_uint64(unnerve);
	hunt->stash = g_variant_get_int32(stash);
	hunt->ambush_attempts = g_variant_get_uint32(attempts);
	hunt->close = g_variant_get_boolean(close);
	hunt->prey_load_id = g_variant_get_uint64(load_id);
	hunt->prey_space = g_variant_get_string(space, NULL)[0] != '\0' ? g_variant_dup_string(space, NULL) : NULL;
	return hunt;
}

gboolean
lf_hunts_restore_state(
	LfHunts   *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) salt = NULL;
	g_autoptr(GVariant) currency = NULL;
	g_autoptr(GVariant) next_hunt = NULL;
	g_autoptr(GVariant) completed = NULL;
	g_autoptr(GVariant) taken = NULL;
	g_autoptr(GVariant) rumour = NULL;
	g_autoptr(GVariant) hunt_value = NULL;
	Hunt *hunt;
	gsize n;
	const guint32 *seeds;

	g_return_val_if_fail(LF_IS_HUNTS(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- everything checked before anything changes --- */
	if (state == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: expected a{sv}");
		return FALSE;
	}
	if ((salt = require_field(state, "salt", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (currency = require_field(state, "currency", G_VARIANT_TYPE_INT32, error)) == NULL ||
	    (next_hunt = require_field(state, "next-hunt", G_VARIANT_TYPE_UINT32, error)) == NULL ||
	    (completed = require_field(state, "completed", G_VARIANT_TYPE("(uuu)"), error)) == NULL ||
	    (taken = require_field(state, "taken", G_VARIANT_TYPE("au"), error)) == NULL ||
	    (rumour = require_field(state, "rumour-day", G_VARIANT_TYPE_UINT64, error)) == NULL)
		return FALSE;
	if (g_variant_get_int32(currency) < 0 || g_variant_get_uint32(next_hunt) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: bad currency or hunt counter");
		return FALSE;
	}
	hunt = NULL;
	hunt_value = g_variant_lookup_value(state, "hunt", NULL);
	if (hunt_value != NULL) {
		if (!g_variant_is_of_type(hunt_value, G_VARIANT_TYPE_VARDICT)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "hunts: \"hunt\" is not a{sv}");
			return FALSE;
		}
		hunt = parse_hunt(hunt_value, error);
		if (hunt == NULL)
			return FALSE;
	}

	/* --- applied --- */
	self->salt = g_variant_get_uint32(salt);
	self->currency = g_variant_get_int32(currency);
	self->next_hunt = MAX(g_variant_get_uint32(next_hunt), hunt != NULL ? hunt->id + 1 : 1);
	g_variant_get(completed, "(uuu)", &self->completed[0], &self->completed[1], &self->completed[2]);
	seeds = (const guint32 *)g_variant_get_fixed_array(taken, &n, sizeof(guint32));
	g_array_set_size(self->taken, 0);
	if (n > 0)
		g_array_append_vals(self->taken, seeds, (guint)MIN(n, (gsize)LF_HUNTS_TAKEN_MAX));
	self->rumour_day = g_variant_get_uint64(rumour);
	g_clear_pointer(&self->hunt, hunt_free);
	self->hunt = hunt;
	sync_curse_hooks(self);
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

/* a fresh salt for a character: the session's seed and the name */
static guint32
salt_for(
	LfHunts     *self,
	const gchar *character
){
	return lf_hunt_hash(self->session != NULL ? (guint32)lf_session_get_seed(self->session) : 0u,
	                    character != NULL ? g_str_hash(character) : 0u, 0x73616c74u);
}

void
lf_hunts_clear(LfHunts *self)
{
	g_return_if_fail(LF_IS_HUNTS(self));

	self->salt = salt_for(self, self->session != NULL ? lf_session_get_player_name(self->session) : NULL);
	self->currency = 0;
	self->next_hunt = 1;
	memset(self->completed, 0, sizeof(self->completed));
	g_array_set_size(self->taken, 0);
	self->rumour_day = 0;
	g_clear_pointer(&self->hunt, hunt_free);
	touch(self);
}

/* =========================================================================
 * Session hooks
 * ========================================================================= */

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;

	self = LF_HUNTS(user_data);
	lf_hunts_clear(self);
	self->salt = salt_for(self, lf_hook_event_get_string(event, "character-name"));
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_hunts_save_state(LF_HUNTS(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;

	(void)error;
	/* a broken section costs the hunt, never the character */
	if (!lf_hunts_restore_state(LF_HUNTS(user_data), state, &local))
		g_message("hunts: save section skipped: %s", local->message);
	return TRUE;
}

/* after a load: the standing prey relinked to its foe, the pins */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfHunts *self;
	LfEntityManager *entities;

	(void)event;
	self = LF_HUNTS(user_data);
	entities = entities_of(self);
	if (self->hunt != NULL && self->hunt->prey_load_id != 0) {
		g_autofree gchar *key = NULL;
		LfEntity *entity;

		key = space_key_of(self);
		entity = entities != NULL ? lf_entity_manager_find(entities, self->hunt->prey_load_id) : NULL;
		if (entity != NULL && LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
		    g_strcmp0(key, self->hunt->prey_space) == 0) {
			g_object_set_data(G_OBJECT(entity), PREY_DATA_KEY, GUINT_TO_POINTER(self->hunt->id));
			lf_enemy_set_hostile(LF_ENEMY(entity), TRUE);
		} else {
			/* not there: it stands again when the player comes back */
			self->hunt->prey_load_id = 0;
			g_clear_pointer(&self->hunt->prey_space, g_free);
		}
	}
	/* gaps (G10): a nightmare that already killed this account's character cannot be undone by a load */
	if (self->hunt != NULL && option_bool(self, "hunts-nightmare-permanent", FALSE) &&
	    lf_prey_get_difficulty(self->hunt->prey) == LF_HUNT_DIFFICULTY_NIGHTMARE &&
	    nightmare_listed(lf_prey_get_seed(self->hunt->prey))) {
		if (self->session != NULL)
			lf_session_post_message(self->session, "The nightmare that killed you has taken the hunt for good.");
		end_hunt(self, LF_HUNT_OUTCOME_FAILED, NULL);
	}
	touch(self);
	return FALSE;
}

static guint
connect_hook(
	LfHunts     *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	return lf_hook_bus_connect_full(self->hooks, point, LF_HUNTS_HOOK_OWNER, func, self, NULL, priority);
}

LfHunts *
lf_hunts_attach(LfSession *session)
{
	LfHunts *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_hunts_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfHunts *)g_object_new(LF_TYPE_HUNTS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), HUNTS_DATA_KEY, self, g_object_unref);
	self->salt = salt_for(self, NULL);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_SPAWNED] = connect_hook(self, LF_HOOK_ENTITY_SPAWNED, on_spawned, SPAWN_PRIORITY);
		self->hook_ids[HOOK_DIED] = connect_hook(self, LF_HOOK_ENTITY_DIED, on_died, 0);
		self->hook_ids[HOOK_REVENANT_ENDED] = connect_hook(self, LF_HOOK_REVENANT_ENDED, on_revenant_ended, 0);
		self->hook_ids[HOOK_REVENANT_RETURNED] = connect_hook(self, LF_HOOK_REVENANT_RETURNED,
		                                                      on_revenant_returned, 0);
		self->hook_ids[HOOK_PLAYER_DIED] = connect_hook(self, LF_HOOK_PLAYER_DIED, on_player_died, 0);
		self->hook_ids[HOOK_POST_UPDATE] = connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
		self->hook_ids[HOOK_NEW_GAME] = connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -90);
		self->hook_ids[HOOK_LOAD] = connect_hook(self, LF_HOOK_LOAD, on_load, -80);
		self->hook_ids[HOOK_TOPIC] = connect_hook(self, LF_HOOK_TOPIC_ASKED, on_topic_asked, 0);
		/* after the bounty boards (-5), before the news (0) */
		self->hook_ids[HOOK_ACTIVATE] = connect_hook(self, LF_HOOK_ACTIVATE, on_activate, -4);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_HUNTS_SAVE_SECTION, LF_SAVE_VERSION_HUNTS, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}
