/*
 * lf-spirit.c - WoW style death: release, ghost, spirit healers, stones
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M21 unit U21.6.  See lf-spirit.h and docs/combat/death.org.  The state
 * machine is alive -> dead (the player-died hook, with death.mode spirit
 * and no activities.permadeath) -> ghost (lf_spirit_release()) -> alive
 * (a resurrection at the corpse, at the healer, or an accepted offer).
 * The ghost is the live player entity under god mode with a mark the enemy
 * AI, the melee, the casting, the activation, rest and travel code read
 * through lf_spirit_session_is_ghost().
 *
 * Saved: section "spirit" version 1 (lf_spirit_save_state()).
 */

#include "librefall.h"
#include "feel/lf-combat-feel.h"
#include "save/lf-save-migrations-private.h"
#include "spirit/lf-spirit-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define SPIRIT_DATA_KEY     "lf-spirit"
#define GHOST_MARK_KEY      "lf-spirit-ghost"

/* the state variant of a place: space, map x y, block x y, record, x y z, yaw */
#define PLACE_TYPE          "(siiiiidddd)"
#define STONE_TYPE          "(sdddsb)"

/* a walk lights at most this many checkpoint stones in one space */
#define STONES_PER_SPACE    (48)

G_DEFINE_ENUM_TYPE(LfSpiritState, lf_spirit_state,
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_STATE_ALIVE, "alive"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_STATE_DEAD, "dead"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_STATE_GHOST, "ghost"))

G_DEFINE_ENUM_TYPE(LfSpiritHow, lf_spirit_how,
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_HOW_CORPSE, "corpse"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_HOW_HEALER, "healer"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_HOW_OFFER, "offer"))

G_DEFINE_ENUM_TYPE(LfSpiritSightKind, lf_spirit_sight_kind,
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SIGHT_CORPSE, "corpse"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SIGHT_HEALER, "healer"),
	G_DEFINE_ENUM_VALUE(LF_SPIRIT_SIGHT_STONE, "stone"))

G_DEFINE_BOXED_TYPE(LfSpiritSight, lf_spirit_sight, lf_spirit_sight_copy, lf_spirit_sight_free)
G_DEFINE_BOXED_TYPE(LfSpiritPlace, lf_spirit_place, lf_spirit_place_copy, lf_spirit_place_free)
G_DEFINE_BOXED_TYPE(LfSpiritStone, lf_spirit_stone, lf_spirit_stone_copy, lf_spirit_stone_free)

LfSpiritPlace *
lf_spirit_place_copy(const LfSpiritPlace *self)
{
	LfSpiritPlace *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfSpiritPlace, 1);
	*copy = *self;
	copy->space = g_strdup(self->space != NULL ? self->space : "none");
	return copy;
}

void
lf_spirit_place_free(LfSpiritPlace *self)
{
	if (self == NULL)
		return;
	g_free(self->space);
	g_free(self);
}

LfSpiritStone *
lf_spirit_stone_copy(const LfSpiritStone *self)
{
	LfSpiritStone *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfSpiritStone, 1);
	*copy = *self;
	copy->space = g_strdup(self->space != NULL ? self->space : "none");
	copy->name = g_strdup(self->name != NULL ? self->name : "");
	return copy;
}

void
lf_spirit_stone_free(LfSpiritStone *self)
{
	if (self == NULL)
		return;
	g_free(self->space);
	g_free(self->name);
	g_free(self);
}

LfSpiritSight *
lf_spirit_sight_copy(const LfSpiritSight *self)
{
	LfSpiritSight *copy;

	g_return_val_if_fail(self != NULL, NULL);

	copy = g_new0(LfSpiritSight, 1);
	*copy = *self;
	copy->name = g_strdup(self->name != NULL ? self->name : "");
	return copy;
}

void
lf_spirit_sight_free(LfSpiritSight *self)
{
	if (self == NULL)
		return;
	g_free(self->name);
	g_free(self);
}

/* the upright cylinder a sight is picked by: height and radius */
static void
sight_shape(
	LfSpiritSightKind  kind,
	gdouble           *height,
	gdouble           *radius
){
	switch (kind) {
	case LF_SPIRIT_SIGHT_CORPSE:
		*height = 0.9;
		*radius = 1.0;
		break;
	case LF_SPIRIT_SIGHT_STONE:
		*height = 1.8;
		*radius = 0.7;
		break;
	case LF_SPIRIT_SIGHT_HEALER:
	default:
		*height = 2.2;
		*radius = 0.7;
		break;
	}
}

/*
 * lf_spirit_sight_pick:
 * Ray against upright cylinders: the ray's closest approach to each
 * sight's axis over the ground plane, then the height there.  An eye
 * inside a cylinder (the ghost standing on its stone) does not meet it.
 */
gint
lf_spirit_sight_pick(
	GPtrArray    *sights,
	const gfloat *eye,
	const gfloat *direction,
	gdouble       reach,
	gdouble      *out_distance
){
	gdouble best_t;
	gint best;
	guint i;

	g_return_val_if_fail(eye != NULL && direction != NULL, -1);

	if (out_distance != NULL)
		*out_distance = -1.0;
	best = -1;
	best_t = G_MAXDOUBLE;
	for (i = 0; sights != NULL && i < sights->len; i++) {
		const LfSpiritSight *sight;
		gdouble height;
		gdouble radius;
		gdouble px;
		gdouble pz;
		gdouble dxz;
		gdouble t;
		gdouble qx;
		gdouble qy;
		gdouble qz;

		sight = (const LfSpiritSight *)g_ptr_array_index(sights, i);
		sight_shape(sight->kind, &height, &radius);
		px = (gdouble)sight->position[0] - (gdouble)eye[0];
		pz = (gdouble)sight->position[2] - (gdouble)eye[2];
		/* standing in it (the ghost put on its stone) is not touching it */
		if (hypot(px, pz) <= radius)
			continue;

		/* --- the closest approach over the ground plane --- */
		dxz = (gdouble)direction[0] * direction[0] + (gdouble)direction[2] * direction[2];
		t = dxz > 1e-9 ? (px * direction[0] + pz * direction[2]) / dxz : 0.0;
		t = MAX(t, 0.0);
		/* the reach is to its near side */
		if (t - radius > reach)
			continue;
		qx = (gdouble)eye[0] + direction[0] * t;
		qy = (gdouble)eye[1] + direction[1] * t;
		qz = (gdouble)eye[2] + direction[2] * t;
		if (hypot(qx - sight->position[0], qz - sight->position[2]) > radius)
			continue;
		if (qy < (gdouble)sight->position[1] - 0.3 || qy > (gdouble)sight->position[1] + height)
			continue;
		if (t < best_t) {
			best_t = t;
			best = (gint)i;
		}
	}
	if (best >= 0 && out_distance != NULL)
		*out_distance = best_t;
	return best;
}

enum {
	HOOK_DIED,
	HOOK_SPACE,
	HOOK_POST_UPDATE,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	HOOK_MOVE_SPEED,   /* connected only while a ghost walks */
	N_HOOKS
};

enum {
	SIGNAL_RELEASED,
	SIGNAL_RESURRECTED,
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfSpirit {
	GObject          parent_instance;

	LfSession       *session;        /* weak */
	LfHookBus       *hooks;          /* owned, nullable */
	guint            hook_ids[N_HOOKS];

	/* the death (saved) */
	LfSpiritState    state;
	gchar           *killer;
	LfSpiritPlace   *corpse;         /* nullable */
	LfSpiritPlace   *home;           /* nullable: where the ghost was put */
	gchar           *home_name;
	gboolean         home_stone;
	guint            pin_id;         /* the corpse's map pin, 0 none */
	guint            prior_chosen;   /* the chosen pin before it, 0 none */

	/* the stones (saved) */
	GPtrArray       *stones;         /* LfSpiritStone */

	/* an offered resurrection (saved) */
	gchar           *offer_from;     /* nullable */
	gdouble          offer_left;     /* seconds, 0 without a limit */

	/* runtime */
	GPtrArray       *healers;        /* built on first use */
	gboolean         healers_tried;
	gdouble          stone_clock;
	gboolean         near_corpse;    /* the last tick's, for the edge */
	gboolean         near_home;
	gboolean         section_seen;
	LfSpiritPlace   *healer_spot;    /* runtime: where the healer stands, lazily */
	gdouble          healer_asked;   /* seconds the healer's question stands */
	gulong           config_ids[2];  /* notify::death-mode, ::activities-permadeath */
	LfConfig        *config;         /* owned while connected */

	/* presentation (lf-spirit-draw.c) */
	gpointer         view;
	GDestroyNotify   view_free;

	/* the gaps unit G5: a realm that runs the death (online) */
	LfSpiritRealmFunc realm_func;
	gpointer          realm_data;
	GDestroyNotify    realm_destroy;
};

G_DEFINE_FINAL_TYPE(LfSpirit, lf_spirit, G_TYPE_OBJECT)

static void
lf_spirit_dispose(GObject *object)
{
	LfSpirit *self;
	guint i;

	self = LF_SPIRIT(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	g_clear_object(&self->hooks);
	if (self->config != NULL)
		for (i = 0; i < G_N_ELEMENTS(self->config_ids); i++)
			if (self->config_ids[i] != 0)
				g_signal_handler_disconnect(self->config, self->config_ids[i]);
	memset(self->config_ids, 0, sizeof(self->config_ids));
	g_clear_object(&self->config);
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
	if (self->realm_destroy != NULL)
		self->realm_destroy(self->realm_data);
	self->realm_func = NULL;
	self->realm_data = NULL;
	self->realm_destroy = NULL;
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_spirit_parent_class)->dispose(object);
}

static void
lf_spirit_finalize(GObject *object)
{
	LfSpirit *self;

	self = LF_SPIRIT(object);
	g_free(self->killer);
	g_free(self->home_name);
	g_free(self->offer_from);
	lf_spirit_place_free(self->corpse);
	lf_spirit_place_free(self->home);
	lf_spirit_place_free(self->healer_spot);
	g_clear_pointer(&self->stones, g_ptr_array_unref);
	g_clear_pointer(&self->healers, g_ptr_array_unref);
	G_OBJECT_CLASS(lf_spirit_parent_class)->finalize(object);
}

static void
lf_spirit_class_init(LfSpiritClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_spirit_dispose;
	object_class->finalize = lf_spirit_finalize;

	/**
	 * LfSpirit::released:
	 * @self: the spirit
	 *
	 * The dead player released the spirit and stands as a ghost.
	 */
	signals[SIGNAL_RELEASED] = g_signal_new("released", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfSpirit::resurrected:
	 * @self: the spirit
	 * @how: the #LfSpiritHow nick
	 *
	 * The player lives again.
	 */
	signals[SIGNAL_RESURRECTED] = g_signal_new("resurrected", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * LfSpirit::changed:
	 * @self: the spirit
	 *
	 * The state, the offer or the stones changed.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass),
		G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lf_spirit_init(LfSpirit *self)
{
	self->state = LF_SPIRIT_STATE_ALIVE;
	self->killer = g_strdup("");
	self->stones = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_stone_free);
}

/* =========================================================================
 * Helpers
 * ========================================================================= */

static LfConfig *
config_of(LfSpirit *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gint
option_int(
	LfSpirit    *self,
	const gchar *key,
	gint         fallback
){
	gint value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static gboolean
option_bool(
	LfSpirit    *self,
	const gchar *key
){
	gboolean value;

	value = FALSE;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static LfPlayer *
player_of(LfSpirit *self)
{
	return self->session != NULL ? lf_session_get_player(self->session) : NULL;
}

static LfWorld *
world_of(LfSpirit *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

static void
post(
	LfSpirit    *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

static void
emit_changed(LfSpirit *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

/* the gaps unit G5: a step of the death asked of the realm, which answers
 * through lf_spirit_realm_released() and lf_spirit_realm_risen() */
static gboolean
ask_realm(
	LfSpirit     *self,
	const gchar  *request,
	GError      **error
){
	if (!self->realm_func(self, request, self->realm_data)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The realm cannot be asked now.");
		return FALSE;
	}
	return TRUE;
}

/* a space key is a dungeon's (a delve's or instance's too) */
static gboolean
space_is_dungeon(const gchar *key)
{
	return key != NULL && g_str_has_prefix(key, "dungeon:");
}

/* a space key is an instance's ("dungeon:x,y:delve") */
static gboolean
space_is_instance(const gchar *key)
{
	const gchar *colon;

	colon = key != NULL ? strchr(key, ':') : NULL;
	return colon != NULL && strchr(colon + 1, ':') != NULL && space_is_dungeon(key);
}

static gboolean
space_is_exterior(const gchar *key)
{
	return g_strcmp0(key, "exterior") == 0;
}

static gboolean
space_is_interior(const gchar *key)
{
	return key != NULL && g_str_has_prefix(key, "interior:");
}

/* the player's engine position, (0 0 0) without a session */
static void
player_feet(
	LfSpirit *self,
	gfloat   *out
){
	out[0] = 0.0f;
	out[1] = 0.0f;
	out[2] = 0.0f;
	if (self->session != NULL)
		lf_session_get_player_position(self->session, out);
}

/*
 * place_at:
 * A place at engine position @feet in the active space, facing @yaw.
 * Outside the floating origin moves the engine's coordinates, so the
 * position is kept in Daggerfall world coordinates (as the map pins do).
 */
static LfSpiritPlace *
place_at(
	LfSpirit     *self,
	const gfloat *feet,
	gfloat        yaw
){
	LfSpiritPlace *place;
	LfWorld *world;
	LfBuildingKey key;

	world = world_of(self);
	if (world == NULL)
		return NULL;
	place = g_new0(LfSpiritPlace, 1);
	place->space = lf_world_get_space_key(world);
	place->map_x = -1;
	place->map_y = -1;
	lf_world_get_map_pixel(world, &place->map_x, &place->map_y);
	if (lf_world_get_interior(world, &key, NULL)) {
		place->block_x = (gint)key.block_x;
		place->block_y = (gint)key.block_y;
		place->record = (gint)key.record;
	}
	place->position[0] = feet[0];
	place->position[1] = feet[1];
	place->position[2] = feet[2];
	if (lf_world_get_space(world) == LF_SPACE_EXTERIOR && lf_world_get_overworld(world) != NULL)
		lf_streaming_plan_engine_to_world(lf_overworld_get_streaming_plan(lf_world_get_overworld(world)),
		                                  feet, &place->position[0], &place->position[2]);
	place->yaw = (gdouble)yaw;
	return place;
}

/* a place at the player's feet, facing its look */
static LfSpiritPlace *
place_here(LfSpirit *self)
{
	gfloat feet[3];
	gfloat yaw;

	if (world_of(self) == NULL)
		return NULL;
	player_feet(self, feet);
	yaw = 0.0f;
	lf_session_get_player_look(self->session, &yaw, NULL);
	return place_at(self, feet, yaw);
}

/*
 * place_engine:
 * The engine position of a place of the active space (an exterior place is
 * converted from world coordinates through the streaming plan).
 *
 * Returns: %FALSE when the place is not of the active space
 */
static gboolean
place_engine(
	LfSpirit            *self,
	const LfSpiritPlace *place,
	gfloat              *out
){
	g_autofree gchar *now = NULL;
	LfWorld *world;

	world = world_of(self);
	if (world == NULL || place == NULL || lf_world_get_space(world) == LF_SPACE_NONE)
		return FALSE;
	now = lf_world_get_space_key(world);
	if (g_strcmp0(now, place->space) != 0)
		return FALSE;
	if (space_is_exterior(now)) {
		if (lf_world_get_overworld(world) == NULL)
			return FALSE;
		lf_streaming_plan_world_to_engine(lf_overworld_get_streaming_plan(lf_world_get_overworld(world)),
		                                  place->position[0], place->position[2], out);
		out[1] = (gfloat)place->position[1];
		return TRUE;
	}
	out[0] = (gfloat)place->position[0];
	out[1] = (gfloat)place->position[1];
	out[2] = (gfloat)place->position[2];
	return TRUE;
}

/* the distance between two engine positions */
static gdouble
distance_between(
	const gfloat *a,
	const gfloat *b
){
	gdouble dx;
	gdouble dy;
	gdouble dz;

	dx = (gdouble)a[0] - (gdouble)b[0];
	dy = (gdouble)a[1] - (gdouble)b[1];
	dz = (gdouble)a[2] - (gdouble)b[2];
	return sqrt(dx * dx + dy * dy + dz * dz);
}

/* the player at @feet facing @yaw in the active space */
static void
stand_at(
	LfSpirit     *self,
	const gfloat *feet,
	gfloat        yaw
){
	gfloat pitch;

	lf_session_teleport_player(self->session, feet);
	pitch = 0.0f;
	lf_session_get_player_look(self->session, NULL, &pitch);
	lf_session_set_player_look(self->session, yaw, pitch);
}

/* the player at the arrival of the space the world just entered */
static void
stand_at_arrival(LfSpirit *self)
{
	LfArrivalPoint arrival;

	if (lf_world_get_arrival(lf_session_get_world(self->session), &arrival))
		stand_at(self, arrival.position, arrival.yaw);
}

/*
 * enter_instance:
 * An instance is rebuilt by its owner: a delve is entered again through
 * the run that holds it (lf_delves_reenter(); LfDelves keeps the run
 * while the corpse lies in it, lf_spirit_holds_space()).  Nothing offline
 * keeps another instance (M19's online ones are the server's).
 */
static gboolean
enter_instance(
	LfSpirit            *self,
	const LfSpiritPlace *place,
	GError             **error
){
	LfDelves *delves;

	delves = self->session != NULL ? lf_delves_get_for_session(self->session) : NULL;
	if (delves != NULL && lf_delves_in_run(delves) &&
	    g_strcmp0(lf_delves_get_run_space_key(delves), place->space) == 0)
		return lf_delves_reenter(delves, error);
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
	                    "That place is gone: it cannot be entered again from outside.");
	return FALSE;
}

/*
 * enter_place:
 * Takes the player into the space of @place: the active space is a
 * teleport; another is entered as travel does (the exterior of the
 * place's map pixel unless the player already stands there, then in
 * through the building's or the dungeon's door; an instance through its
 * owner, enter_instance()).  With @at_place the player then stands at
 * @place itself, else at the space's arrival.
 */
static gboolean
enter_place(
	LfSpirit            *self,
	const LfSpiritPlace *place,
	gboolean             at_place,
	GError             **error
){
	g_autofree gchar *now = NULL;
	gfloat feet[3];
	LfLocation *location;
	LfWorld *world;
	gint map_x;
	gint map_y;

	world = world_of(self);
	if (world == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no world.");
		return FALSE;
	}
	now = lf_world_get_space_key(world);
	if (g_strcmp0(now, place->space) != 0) {
		/* --- outside the place's location first --- */
		map_x = -1;
		map_y = -1;
		lf_world_get_map_pixel(world, &map_x, &map_y);
		if (!space_is_exterior(now) || map_x != place->map_x || map_y != place->map_y ||
		    space_is_exterior(place->space)) {
			if (!lf_world_teleport_map_pixel(world, place->map_x, place->map_y, LF_ARRIVAL_ORIGIN, error))
				return FALSE;
		}

		/* --- then in through its door --- */
		if (space_is_instance(place->space)) {
			if (!enter_instance(self, place, error))
				return FALSE;
		} else if (!space_is_exterior(place->space)) {
			location = lf_world_get_location(world);
			if (location == NULL) {
				g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "spirit: no location at %d,%d",
				            place->map_x, place->map_y);
				return FALSE;
			}
			if (space_is_dungeon(place->space)) {
				if (!lf_world_enter_dungeon(world, location, TRUE, error))
					return FALSE;
			} else if (!lf_world_enter_building(world, location, (guint)place->block_x,
			                                    (guint)place->block_y, (guint)place->record, -1, error)) {
				return FALSE;
			}
		}
	}
	if (!at_place)
		return TRUE;
	if (!place_engine(self, place, feet)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "spirit: the place is not in this space");
		return FALSE;
	}
	stand_at(self, feet, (gfloat)place->yaw);
	return TRUE;
}

/* =========================================================================
 * Options and the state
 * ========================================================================= */

gboolean
lf_spirit_is_enabled(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	/* the gaps unit G5: a realm that runs the death decides */
	if (self->realm_func != NULL)
		return TRUE;
	/* hardcore (permadeath) keeps its own death: this never applies there */
	return option_int(self, "death-mode", LF_DEATH_MODE_CLASSIC) == (gint)LF_DEATH_MODE_SPIRIT &&
	       !option_bool(self, "activities-permadeath");
}

LfSpiritState
lf_spirit_get_state(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), LF_SPIRIT_STATE_ALIVE);

	return self->state;
}

gboolean
lf_spirit_session_is_ghost(LfSession *session)
{
	LfSpirit *self;

	if (session == NULL)
		return FALSE;
	self = lf_spirit_get_for_session(session);
	return self != NULL && self->state == LF_SPIRIT_STATE_GHOST;
}

gboolean
lf_spirit_entity_is_ghost(LfEntity *entity)
{
	return entity != NULL && g_object_get_data(G_OBJECT(entity), GHOST_MARK_KEY) != NULL;
}

void
lf_spirit_entity_set_ghost(
	LfEntity *entity,
	gboolean  ghost
){
	g_return_if_fail(LF_IS_ENTITY(entity));

	g_object_set_data(G_OBJECT(entity), GHOST_MARK_KEY, ghost ? GINT_TO_POINTER(1) : NULL);
}

gboolean
lf_spirit_apply_look(
	LfSpirit      *self,
	LfColourGrade *look
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(look != NULL, FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST)
		return FALSE;
	lf_spirit_apply_ghost_look(look);
	return TRUE;
}

const LfSpiritPlace *
lf_spirit_get_corpse(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	return self->corpse;
}

const gchar *
lf_spirit_get_killer(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), "");

	return self->killer;
}

const LfSpiritPlace *
lf_spirit_get_home(
	LfSpirit     *self,
	const gchar **out_name,
	gboolean     *out_stone
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	if (out_name != NULL)
		*out_name = self->home_name != NULL ? self->home_name : "";
	if (out_stone != NULL)
		*out_stone = self->home_stone;
	return self->state == LF_SPIRIT_STATE_GHOST ? self->home : NULL;
}

/* formula-move-speed while a ghost: every speed of the motor, faster */
static gboolean
on_move_speed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSpirit *self;

	self = LF_SPIRIT(user_data);
	if (self->state == LF_SPIRIT_STATE_GHOST)
		lf_hook_event_set_double(event, "value",
		                         lf_spirit_ghost_speed(lf_hook_event_get_double(event, "value", 0.0)));
	return FALSE;
}

/* the ghost's run: the speed hook is connected only while it is needed */
static void
want_speed_hook(
	LfSpirit *self,
	gboolean  want
){
	if (self->hooks == NULL)
		return;
	if (want && self->hook_ids[HOOK_MOVE_SPEED] == 0)
		self->hook_ids[HOOK_MOVE_SPEED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_FORMULA_MOVE_SPEED,
			LF_SPIRIT_HOOK_OWNER, on_move_speed, self, NULL, 0);
	else if (!want && self->hook_ids[HOOK_MOVE_SPEED] != 0) {
		lf_hook_bus_disconnect(self->hooks, self->hook_ids[HOOK_MOVE_SPEED]);
		self->hook_ids[HOOK_MOVE_SPEED] = 0;
	}
}

/* the ghost's marks on the player: god mode, the enemy AI's mark, the run */
static void
apply_ghost_marks(
	LfSpirit *self,
	gboolean  ghost
){
	LfPlayer *player;
	gboolean god;

	want_speed_hook(self, ghost);
	player = player_of(self);
	if (player == NULL)
		return;
	if (ghost) {
		lf_spirit_entity_set_ghost(LF_ENTITY(player), TRUE);
		lf_player_set_god_mode(player, TRUE);
		/* a ghost keeps no weapon in hand */
		lf_player_set_weapon_ready(player, FALSE);
	} else {
		lf_spirit_entity_set_ghost(LF_ENTITY(player), FALSE);
		god = FALSE;
		if (config_of(self) != NULL)
			g_object_get(config_of(self), "debug-god-mode", &god, NULL);
		lf_player_set_god_mode(player, god);
	}
}

/* the corpse's pin: added at the release, gone at the resurrection */
static void
mark_corpse(LfSpirit *self)
{
	g_autoptr(GError) error = NULL;
	LfMapPins *pins;

	pins = self->session != NULL ? lf_map_pins_get_for_session(self->session) : NULL;
	if (pins == NULL || self->corpse == NULL || self->pin_id != 0)
		return;
	self->prior_chosen = lf_map_pins_get_chosen(pins);
	self->pin_id = lf_map_pins_add(pins, LF_SPIRIT_CORPSE_PIN, self->corpse->map_x, self->corpse->map_y,
	                               self->corpse->space, self->corpse->position, &error);
	if (self->pin_id == 0) {
		g_message("spirit: no pin for the corpse: %s", error->message);
		return;
	}
	lf_map_pins_set_chosen(pins, self->pin_id);
}

static void
unmark_corpse(LfSpirit *self)
{
	LfMapPins *pins;

	pins = self->session != NULL ? lf_map_pins_get_for_session(self->session) : NULL;
	if (pins != NULL && self->pin_id != 0) {
		lf_map_pins_remove(pins, self->pin_id);
		/* the pin chosen before the death comes back */
		if (self->prior_chosen != 0)
			lf_map_pins_set_chosen(pins, self->prior_chosen);
	}
	self->pin_id = 0;
	self->prior_chosen = 0;
}

void
lf_spirit_reset(LfSpirit *self)
{
	g_return_if_fail(LF_IS_SPIRIT(self));

	apply_ghost_marks(self, FALSE);
	self->state = LF_SPIRIT_STATE_ALIVE;
	g_free(self->killer);
	self->killer = g_strdup("");
	g_clear_pointer(&self->corpse, lf_spirit_place_free);
	g_clear_pointer(&self->home, lf_spirit_place_free);
	g_free(self->home_name);
	self->home_name = NULL;
	self->home_stone = FALSE;
	self->pin_id = 0;
	self->prior_chosen = 0;
	g_ptr_array_set_size(self->stones, 0);
	g_clear_pointer(&self->offer_from, g_free);
	self->offer_left = 0.0;
	self->stone_clock = 0.0;
	self->near_corpse = FALSE;
	self->near_home = FALSE;
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);
	self->healer_asked = 0.0;
	emit_changed(self);
}

/* =========================================================================
 * The corpse and the ghost's ranges
 * ========================================================================= */

/*
 * corpse_reach:
 * Where the ghost has to be to resurrect at the corpse, as an engine
 * position of the active space: the corpse itself when it lies in this
 * space, else (a corpse inside a building or dungeon, the ghost outside)
 * the start of the corpse's location in the exterior.
 *
 * Returns: %FALSE without a corpse or when it cannot be reached from here
 */
static gboolean
corpse_reach(
	LfSpirit *self,
	gfloat   *out,
	gboolean *out_elsewhere
){
	LfWorld *world;
	LfOverworld *overworld;

	if (out_elsewhere != NULL)
		*out_elsewhere = FALSE;
	if (self->corpse == NULL || world_of(self) == NULL)
		return FALSE;
	if (place_engine(self, self->corpse, out))
		return TRUE;

	/* the corpse lies in another space: through its door */
	world = world_of(self);
	overworld = lf_world_get_space(world) == LF_SPACE_EXTERIOR ? lf_world_get_overworld(world) : NULL;
	if (overworld == NULL || space_is_exterior(self->corpse->space) || self->corpse->map_x < 0)
		return FALSE;
	if (!lf_overworld_get_map_pixel_start(overworld, self->corpse->map_x, self->corpse->map_y, out))
		return FALSE;
	if (out_elsewhere != NULL)
		*out_elsewhere = TRUE;
	return TRUE;
}

gboolean
lf_spirit_get_corpse_direction(
	LfSpirit *self,
	gdouble  *out_bearing,
	gdouble  *out_distance,
	gboolean *out_elsewhere
){
	gfloat reach[3];
	gfloat feet[3];
	gdouble bearing;
	gboolean elsewhere;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	if (!corpse_reach(self, reach, &elsewhere))
		return FALSE;
	player_feet(self, feet);
	/* a compass bearing, clockwise from north: east is engine +X, north
	 * engine -Z (docs/world/coordinates.org); the look's yaw towards it is
	 * 180 - bearing */
	bearing = atan2((gdouble)reach[0] - (gdouble)feet[0], (gdouble)feet[2] - (gdouble)reach[2]) *
	          180.0 / G_PI;
	if (bearing < 0.0)
		bearing += 360.0;
	if (out_bearing != NULL)
		*out_bearing = bearing;
	if (out_distance != NULL)
		*out_distance = distance_between(reach, feet);
	if (out_elsewhere != NULL)
		*out_elsewhere = elsewhere;
	return TRUE;
}

gboolean
lf_spirit_can_resurrect_at_corpse(LfSpirit *self)
{
	gdouble distance;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST ||
	    !lf_spirit_get_corpse_direction(self, NULL, &distance, NULL))
		return FALSE;
	return distance <= (gdouble)option_int(self, "death-spirit-corpse-radius", 30);
}

gboolean
lf_spirit_can_resurrect_at_healer(LfSpirit *self)
{
	gfloat home[3];
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST || self->home == NULL ||
	    !place_engine(self, self->home, home))
		return FALSE;
	player_feet(self, feet);
	return distance_between(home, feet) <= LF_SPIRIT_HOME_RADIUS;
}

/* =========================================================================
 * Stones
 * ========================================================================= */

/* the stones of one space, as an engine position array (three floats each) */
static gfloat *
stone_positions(
	LfSpirit    *self,
	const gchar *space,
	guint       *out_count
){
	GArray *flat;
	guint i;

	flat = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (i = 0; i < self->stones->len; i++) {
		const LfSpiritStone *stone;
		gfloat p[3];

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
		if (g_strcmp0(stone->space, space) != 0)
			continue;
		p[0] = (gfloat)stone->position[0];
		p[1] = (gfloat)stone->position[1];
		p[2] = (gfloat)stone->position[2];
		g_array_append_vals(flat, p, 3);
	}
	*out_count = flat->len / 3;
	return (gfloat *)(gpointer)g_array_free(flat, FALSE);
}

/* the stone at index @n among the stones of @space */
static const LfSpiritStone *
stone_of_space(
	LfSpirit    *self,
	const gchar *space,
	guint        n
){
	guint i;

	for (i = 0; i < self->stones->len; i++) {
		const LfSpiritStone *stone;

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
		if (g_strcmp0(stone->space, space) != 0)
			continue;
		if (n-- == 0)
			return stone;
	}
	return NULL;
}

static guint
stone_count_of(
	LfSpirit    *self,
	const gchar *space
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < self->stones->len; i++)
		if (g_strcmp0(((const LfSpiritStone *)g_ptr_array_index(self->stones, i))->space, space) == 0)
			count++;
	return count;
}

/* the oldest checkpoint of the whole list goes when it grows past the cap */
static void
trim_stones(LfSpirit *self)
{
	guint i;

	while (self->stones->len > LF_SPIRIT_MAX_STONES) {
		for (i = 0; i < self->stones->len; i++)
			if (!((const LfSpiritStone *)g_ptr_array_index(self->stones, i))->entrance)
				break;
		if (i >= self->stones->len)
			i = 0;
		g_ptr_array_remove_index(self->stones, i);
	}
}

/* adds a stone to @space (no checks) */
static LfSpiritStone *
push_stone(
	LfSpirit     *self,
	const gchar  *space,
	const gchar  *name,
	const gfloat *position,
	gboolean      entrance
){
	LfSpiritStone *stone;
	g_autofree gchar *label = NULL;

	if (name == NULL) {
		label = g_strdup_printf("Checkpoint stone %u", stone_count_of(self, space));
		name = label;
	}
	stone = g_new0(LfSpiritStone, 1);
	stone->space = g_strdup(space);
	stone->position[0] = position[0];
	stone->position[1] = position[1];
	stone->position[2] = position[2];
	stone->name = g_strdup(name);
	stone->entrance = entrance;
	g_ptr_array_add(self->stones, stone);
	trim_stones(self);
	emit_changed(self);
	return stone;
}

gboolean
lf_spirit_add_stone(
	LfSpirit     *self,
	const gchar  *name,
	const gfloat *position
){
	g_autofree gchar *space = NULL;
	gfloat feet[3];
	LfWorld *world;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	world = world_of(self);
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON)
		return FALSE;
	space = lf_world_get_space_key(world);
	if (position == NULL) {
		player_feet(self, feet);
		position = feet;
	}
	push_stone(self, space, name, position, FALSE);
	return TRUE;
}

GPtrArray *
lf_spirit_get_stones(
	LfSpirit    *self,
	const gchar *space
){
	g_autofree gchar *here = NULL;
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	if (space == NULL && world_of(self) != NULL) {
		here = lf_world_get_space_key(world_of(self));
		space = here;
	}
	out = g_ptr_array_new();
	for (i = 0; i < self->stones->len; i++) {
		LfSpiritStone *stone;

		stone = (LfSpiritStone *)g_ptr_array_index(self->stones, i);
		if (g_strcmp0(stone->space, space) == 0)
			g_ptr_array_add(out, stone);
	}
	return out;
}

/*
 * entrance_position:
 * The dungeon's entrance in the active space: its enter marker (the
 * exit door's side, where a walk in arrives), else its start marker, on
 * the ground below it; else the arrival.  Works whenever the space was
 * entered, so a dungeon entered before death.mode was spirit still gets
 * its stone at the door, not where the player happened to arrive.
 */
static gboolean
entrance_position(
	LfSpirit *self,
	gfloat   *out
){
	LfArrivalPoint arrival;
	LfCollisionWorld *collision;
	LfScene *scene;
	LfWorld *world;
	gfloat height;

	world = world_of(self);
	if (world == NULL)
		return FALSE;
	scene = lf_world_get_scene(world);
	if (scene != NULL && (lf_scene_get_marker(scene, LF_SCENE_MARKER_ENTER, 0, out) ||
	                      lf_scene_get_marker(scene, LF_SCENE_MARKER_START, 0, out))) {
		collision = lf_world_get_collision(world);
		if (collision != NULL && lf_collision_world_probe_ground(collision, out, 4.0f, &height))
			out[1] = height;
		return TRUE;
	}
	if (!lf_world_get_arrival(world, &arrival))
		return FALSE;
	out[0] = arrival.position[0];
	out[1] = arrival.position[1];
	out[2] = arrival.position[2];
	return TRUE;
}

/* the space's entrance stone, lit once (TRUE when one stands now) */
static gboolean
light_entrance(LfSpirit *self)
{
	g_autofree gchar *space = NULL;
	LfWorld *world;
	gfloat at[3];
	guint i;

	world = world_of(self);
	/* the gaps unit G5: the realm lights its rooms' stones and names them */
	if (world == NULL || lf_world_get_space(world) != LF_SPACE_DUNGEON || self->realm_func != NULL)
		return FALSE;
	space = lf_world_get_space_key(world);
	for (i = 0; i < self->stones->len; i++) {
		const LfSpiritStone *stone;

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
		if (stone->entrance && g_strcmp0(stone->space, space) == 0)
			return TRUE;
	}
	if (!entrance_position(self, at))
		return FALSE;
	push_stone(self, space, "Entrance stone", at, TRUE);
	return TRUE;
}

/*
 * on_space:
 * A dungeon entered lights its entrance stone (once; the stones of the
 * classic dungeons are kept); the stones of instances other than the one
 * entered are forgotten (a delve is rebuilt every run), except the
 * instance a corpse lies in (the ghost may run back into it).
 */
static gboolean
on_space(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autofree gchar *space = NULL;
	LfSpirit *self;
	LfWorld *world;
	guint i;

	(void)event;
	self = LF_SPIRIT(user_data);
	world = world_of(self);
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);
	if (world == NULL || !lf_spirit_is_enabled(self))
		return FALSE;
	space = lf_world_get_space_key(world);

	/* --- instances left are forgotten --- */
	for (i = self->stones->len; i > 0; i--) {
		const LfSpiritStone *stone;

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i - 1);
		if (space_is_instance(stone->space) && g_strcmp0(stone->space, space) != 0 &&
		    !(self->corpse != NULL && g_strcmp0(self->corpse->space, stone->space) == 0))
			g_ptr_array_remove_index(self->stones, i - 1);
	}

	/* --- the entrance stone --- */
	light_entrance(self);
	return FALSE;
}

/* death.mode (or permadeath) changed: a dungeon the player stands in
 * gets its entrance stone the moment the mode becomes spirit */
static void
on_mode_notify(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfSpirit *self;

	(void)config;
	(void)pspec;
	self = LF_SPIRIT(user_data);
	if (lf_spirit_is_enabled(self))
		light_entrance(self);
}

/* a walk in a dungeon lights a checkpoint where no stone is near */
static void
light_checkpoint(LfSpirit *self)
{
	g_autofree gchar *space = NULL;
	LfWorld *world;
	LfPlayer *player;
	gfloat feet[3];
	guint i;

	world = world_of(self);
	player = player_of(self);
	if (world == NULL || player == NULL || lf_entity_is_dead(LF_ENTITY(player)) ||
	    lf_world_get_space(world) != LF_SPACE_DUNGEON || self->realm_func != NULL)
		return;
	space = lf_world_get_space_key(world);
	if (stone_count_of(self, space) >= STONES_PER_SPACE)
		return;
	player_feet(self, feet);
	for (i = 0; i < self->stones->len; i++) {
		const LfSpiritStone *stone;
		gfloat p[3];

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
		if (g_strcmp0(stone->space, space) != 0)
			continue;
		p[0] = (gfloat)stone->position[0];
		p[1] = (gfloat)stone->position[1];
		p[2] = (gfloat)stone->position[2];
		if (distance_between(p, feet) < LF_SPIRIT_STONE_SPACING)
			return;
	}
	push_stone(self, space, NULL, feet, FALSE);
	post(self, "A resurrection stone answers your passing.");
}

/* =========================================================================
 * Healers
 * ========================================================================= */

GPtrArray *
lf_spirit_get_healers(LfSpirit *self)
{
	g_autoptr(GError) error = NULL;
	LfMapsFile *maps;

	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	if (self->healers != NULL || self->healers_tried)
		return self->healers;
	maps = world_of(self) != NULL ? lf_world_get_maps(world_of(self)) : NULL;
	if (maps == NULL)
		return NULL;
	self->healers_tried = TRUE;
	self->healers = lf_spirit_healers_collect(maps, &error);
	if (self->healers == NULL)
		g_message("spirit: no healers: %s", error->message);
	return self->healers;
}

/* =========================================================================
 * Sights: the corpse, the spirit healer, the stones
 * ========================================================================= */

/*
 * healer_engine:
 * Where the ghost's spirit healer stands in the active space: in front
 * of the place the release put the ghost (its home, facing the way the
 * arrival faces), %LF_SPIRIT_HEALER_DISTANCE away or a little before
 * the first wall, on the ground.  Worked out once per space and kept as
 * a place (world coordinates outside, so the floating origin cannot move
 * it).
 *
 * Returns: %FALSE for no ghost, a stone home or a home elsewhere
 */
static gboolean
healer_engine(
	LfSpirit *self,
	gfloat   *out
){
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat home[3];
	gfloat origin[3];
	gfloat direction[3];
	gfloat height;
	gdouble distance;
	gdouble yaw;

	if (self->state != LF_SPIRIT_STATE_GHOST || self->home == NULL || self->home_stone ||
	    !place_engine(self, self->home, home))
		return FALSE;
	if (self->healer_spot != NULL && place_engine(self, self->healer_spot, out))
		return TRUE;

	/* --- ahead of the arrival, short of a wall --- */
	yaw = self->home->yaw * G_PI / 180.0;
	direction[0] = (gfloat)sin(yaw);
	direction[1] = 0.0f;
	direction[2] = (gfloat)cos(yaw);
	origin[0] = home[0];
	origin[1] = home[1] + 1.0f;
	origin[2] = home[2];
	distance = LF_SPIRIT_HEALER_DISTANCE;
	collision = lf_world_get_collision(world_of(self));
	if (collision != NULL &&
	    lf_collision_world_raycast(collision, origin, direction, (gfloat)distance + 0.8f, &hit))
		distance = MAX((gdouble)hit.distance - 0.8, 1.2);
	out[0] = home[0] + direction[0] * (gfloat)distance;
	out[1] = home[1];
	out[2] = home[2] + direction[2] * (gfloat)distance;

	/* --- on the ground --- */
	origin[0] = out[0];
	origin[1] = home[1] + 1.5f;
	origin[2] = out[2];
	if (collision != NULL && lf_collision_world_probe_ground(collision, origin, 4.0f, &height))
		out[1] = height;
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);
	self->healer_spot = place_at(self, out, (gfloat)(self->home->yaw + 180.0));
	return TRUE;
}

static void
add_sight(
	GPtrArray         *sights,
	LfSpiritSightKind  kind,
	const gfloat      *position,
	guint              archive,
	guint              record,
	gfloat             scale,
	gboolean           home,
	const gchar       *name
){
	LfSpiritSight *sight;

	sight = g_new0(LfSpiritSight, 1);
	sight->kind = kind;
	sight->position[0] = position[0];
	sight->position[1] = position[1];
	sight->position[2] = position[2];
	sight->archive = archive;
	sight->record = record;
	sight->scale = scale;
	sight->home = home;
	sight->name = g_strdup(name != NULL ? name : "");
	g_ptr_array_add(sights, sight);
}

GPtrArray *
lf_spirit_get_sights(LfSpirit *self)
{
	g_autofree gchar *space = NULL;
	GPtrArray *sights;
	gfloat at[3];
	guint i;

	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	sights = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_sight_free);
	if (world_of(self) == NULL || lf_world_get_space(world_of(self)) == LF_SPACE_NONE)
		return sights;
	space = lf_world_get_space_key(world_of(self));

	/* --- the corpse, while there is one --- */
	if (self->state != LF_SPIRIT_STATE_ALIVE && self->corpse != NULL && place_engine(self, self->corpse, at))
		add_sight(sights, LF_SPIRIT_SIGHT_CORPSE, at, LF_SPIRIT_CORPSE_ARCHIVE, LF_SPIRIT_CORPSE_RECORD,
		          1.0f, FALSE, LF_SPIRIT_CORPSE_PIN);

	/* --- the healer: only the dead see it --- */
	if (healer_engine(self, at))
		add_sight(sights, LF_SPIRIT_SIGHT_HEALER, at, LF_SPIRIT_HEALER_ARCHIVE, LF_SPIRIT_HEALER_RECORD,
		          1.15f, TRUE, self->home_name);

	/* --- the stones of this space --- */
	if (lf_spirit_is_enabled(self) || self->state != LF_SPIRIT_STATE_ALIVE) {
		for (i = 0; i < self->stones->len; i++) {
			const LfSpiritStone *stone;
			gboolean home;

			stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
			if (g_strcmp0(stone->space, space) != 0)
				continue;
			at[0] = (gfloat)stone->position[0];
			at[1] = (gfloat)stone->position[1];
			at[2] = (gfloat)stone->position[2];
			home = self->state == LF_SPIRIT_STATE_GHOST && self->home_stone && self->home != NULL &&
			       g_strcmp0(self->home->space, space) == 0 &&
			       fabs(self->home->position[0] - stone->position[0]) < 0.5 &&
			       fabs(self->home->position[2] - stone->position[2]) < 0.5;
			add_sight(sights, LF_SPIRIT_SIGHT_STONE, at, LF_SPIRIT_STONE_ARCHIVE, LF_SPIRIT_STONE_RECORD,
			          1.8f, home, stone->name);
		}
	}
	return sights;
}

gboolean
lf_spirit_is_healer_asking(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	return self->state == LF_SPIRIT_STATE_GHOST && self->healer_asked > 0.0;
}

/* a stone the ghost touches becomes its home before it rises there */
static void
home_at_stone(
	LfSpirit            *self,
	const LfSpiritSight *sight
){
	g_clear_pointer(&self->home, lf_spirit_place_free);
	self->home = place_at(self, sight->position, 0.0f);
	g_free(self->home_name);
	self->home_name = g_strdup(sight->name);
	self->home_stone = TRUE;
}

gboolean
lf_spirit_activate(
	LfSpirit           *self,
	const gfloat       *eye,
	const gfloat       *direction,
	LfSpiritSightKind  *out_kind,
	GError            **error
){
	g_autoptr(GPtrArray) sights = NULL;
	const LfSpiritSight *sight;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gdouble distance;
	gint index;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(eye != NULL && direction != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- the sight along the ray, not behind a wall --- */
	if (self->state != LF_SPIRIT_STATE_GHOST) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You are no ghost.");
		return FALSE;
	}
	sights = lf_spirit_get_sights(self);
	index = lf_spirit_sight_pick(sights, eye, direction, LF_SPIRIT_ACTIVATE_REACH, &distance);
	collision = world_of(self) != NULL ? lf_world_get_collision(world_of(self)) : NULL;
	if (index >= 0 && collision != NULL && distance > 0.0 &&
	    lf_collision_world_raycast(collision, eye, direction, (gfloat)distance, &hit) &&
	    (gdouble)hit.distance < distance - 0.05)
		index = -1;
	if (index < 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "Nothing of the dead is there.");
		return FALSE;
	}
	sight = (const LfSpiritSight *)g_ptr_array_index(sights, index);
	if (out_kind != NULL)
		*out_kind = sight->kind;

	switch (sight->kind) {
	case LF_SPIRIT_SIGHT_CORPSE:
		return lf_spirit_resurrect_at_corpse(self, error);
	case LF_SPIRIT_SIGHT_STONE:
		if (!sight->home)
			home_at_stone(self, sight);
		return lf_spirit_resurrect_at_healer(self, error);
	case LF_SPIRIT_SIGHT_HEALER:
	default:
		/* the first word is the healer's question, the second the answer */
		if (self->healer_asked > 0.0)
			return lf_spirit_resurrect_at_healer(self, error);
		self->healer_asked = LF_SPIRIT_HEALER_ASK_SECONDS;
		post(self, "The spirit healer: \"It is not yet your time.  I can return you to life here, but your "
		           "gear will wear and the sickness of the grave will follow you a while.  Or run back to "
		           "your body.  Speak to me again to return.\"");
		emit_changed(self);
		return TRUE;
	}
}

gboolean
lf_spirit_holds_space(
	LfSession   *session,
	const gchar *space_key
){
	LfSpirit *self;

	if (session == NULL || space_key == NULL)
		return FALSE;
	self = lf_spirit_get_for_session(session);
	return self != NULL && self->state != LF_SPIRIT_STATE_ALIVE && self->corpse != NULL &&
	       g_strcmp0(self->corpse->space, space_key) == 0;
}

gboolean
lf_spirit_enter_corpse_space(
	LfSpirit  *self,
	GError   **error
){
	g_autoptr(LfSpiritPlace) corpse = NULL;
	g_autofree gchar *message = NULL;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST || self->corpse == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are no ghost.");
		return FALSE;
	}
	/* a copy: the transition's hooks may touch the corpse */
	corpse = lf_spirit_place_copy(self->corpse);
	if (!enter_place(self, corpse, FALSE, error))
		return FALSE;
	if (space_is_instance(corpse->space)) {
		message = g_strdup("You pass back into the place where your body lies.");
		post(self, message);
	}
	emit_changed(self);
	return TRUE;
}

gboolean
lf_spirit_ghost_door(
	LfSpirit       *self,
	LfSceneObject  *door,
	gboolean       *out_handled,
	GError        **error
){
	LfWorld *world;
	gint map_x;
	gint map_y;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(out_handled != NULL, FALSE);

	*out_handled = FALSE;
	world = world_of(self);
	if (self->state != LF_SPIRIT_STATE_GHOST || self->corpse == NULL || world == NULL ||
	    !LF_IS_SCENE_OBJECT(door) || !space_is_instance(self->corpse->space) ||
	    lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    lf_scene_object_get_kind(door) != LF_SCENE_OBJECT_KIND_STATIC_DOOR ||
	    lf_scene_object_get_building(door) != NULL)
		return TRUE;
	map_x = -1;
	map_y = -1;
	lf_world_get_map_pixel(world, &map_x, &map_y);
	if (map_x != self->corpse->map_x || map_y != self->corpse->map_y)
		return TRUE;

	/* --- the dungeon's door of the instance that holds the corpse --- */
	*out_handled = TRUE;
	return lf_spirit_enter_corpse_space(self, error);
}

/* =========================================================================
 * Death
 * ========================================================================= */

static gboolean
on_died(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSpirit *self;

	self = LF_SPIRIT(user_data);
	if (!lf_spirit_is_enabled(self))
		return FALSE;

	/* --- the corpse lies where the player fell --- */
	g_clear_pointer(&self->corpse, lf_spirit_place_free);
	self->corpse = place_here(self);
	g_free(self->killer);
	self->killer = g_strdup(lf_hook_event_get_string(event, "killer-name") != NULL ?
	                        lf_hook_event_get_string(event, "killer-name") : "");
	self->state = LF_SPIRIT_STATE_DEAD;
	g_clear_pointer(&self->offer_from, g_free);
	self->offer_left = 0.0;
	emit_changed(self);
	return FALSE;
}

/* =========================================================================
 * Release
 * ========================================================================= */

/* alive again as a ghost where the release put the player */
static void
become_ghost(LfSpirit *self)
{
	LfPlayer *player;

	player = player_of(self);
	if (lf_session_is_player_dead(self->session))
		lf_session_revive_player(self->session, MAX(lf_entity_get_max_health(LF_ENTITY(player)), 1));
	lf_entity_set_fatigue(LF_ENTITY(player), lf_entity_get_max_fatigue(LF_ENTITY(player)));
	self->state = LF_SPIRIT_STATE_GHOST;
	self->near_corpse = FALSE;
	self->near_home = TRUE;
	apply_ghost_marks(self, TRUE);
	mark_corpse(self);
}

typedef struct {
	LfNavigator *navigator;
} PathData;

static gdouble
nav_path_length(
	const gfloat *from,
	const gfloat *to,
	gpointer      user_data
){
	return lf_spirit_navigator_path_length(((PathData *)user_data)->navigator, from, to);
}

/*
 * release_to_stone:
 * Dungeons, delves and instances: the stone of the space with the
 * shortest walking path from the corpse.
 */
static gboolean
release_to_stone(
	LfSpirit  *self,
	GError   **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(GError) nav_error = NULL;
	g_autofree gchar *space = NULL;
	g_autofree gfloat *positions = NULL;
	const LfSpiritStone *stone;
	PathData data;
	LfWorld *world;
	gfloat from[3];
	gfloat to[3];
	gdouble length;
	guint count;
	gint index;

	world = world_of(self);
	space = lf_world_get_space_key(world);
	player_feet(self, from);

	/* --- a dungeon entered before the option was on: its entrance
	 * stone is lit now, at its door (the markers), lazily --- */
	light_entrance(self);
	positions = stone_positions(self, space, &count);
	if (count == 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no resurrection stone here.");
		return FALSE;
	}

	/* --- the shortest walk, by the space's navigator --- */
	data.navigator = lf_navigator_ensure_for_world(world, &nav_error);
	length = -1.0;
	index = lf_spirit_stone_choose(data.navigator != NULL ? nav_path_length : NULL, &data, from,
	                               positions, count, &length);
	if (index < 0) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no resurrection stone here.");
		return FALSE;
	}
	stone = stone_of_space(self, space, (guint)index);
	to[0] = positions[index * 3];
	to[1] = positions[index * 3 + 1];
	to[2] = positions[index * 3 + 2];

	/* --- the mods' say: another stone --- */
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SPIRIT_HEALER);
		lf_hook_event_set_subject(event, G_OBJECT(player_of(self)));
		lf_hook_event_set_string(event, "kind", "stone");
		lf_hook_event_set_string(event, "name", stone->name);
		lf_hook_event_set_int(event, "index", index);
		lf_hook_event_set_double(event, "length", length);
		lf_hook_event_set_double(event, "x", to[0]);
		lf_hook_event_set_double(event, "y", to[1]);
		lf_hook_event_set_double(event, "z", to[2]);
		lf_hook_event_set_boolean(event, "cancel", FALSE);
		lf_hook_bus_emit(self->hooks, event);
		if (lf_hook_event_get_boolean(event, "cancel", FALSE)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			                    "Something keeps the spirit from the stones.");
			return FALSE;
		}
		to[0] = (gfloat)lf_hook_event_get_double(event, "x", to[0]);
		to[1] = (gfloat)lf_hook_event_get_double(event, "y", to[1]);
		to[2] = (gfloat)lf_hook_event_get_double(event, "z", to[2]);
		g_free(self->home_name);
		self->home_name = g_strdup(lf_hook_event_get_string(event, "name") != NULL ?
		                           lf_hook_event_get_string(event, "name") : stone->name);
	} else {
		g_free(self->home_name);
		self->home_name = g_strdup(stone->name);
	}

	/* --- the ghost stands at the stone --- */
	stand_at(self, to, 0.0f);
	self->home_stone = TRUE;
	g_clear_pointer(&self->home, lf_spirit_place_free);
	self->home = place_here(self);
	return TRUE;
}

/*
 * release_to_healer:
 * Everywhere else: the spirit healer closest by travel from the corpse's
 * map pixel (the pixel of the location a building or a dungeon belongs to).
 */
static gboolean
release_to_healer(
	LfSpirit  *self,
	GError   **error
){
	g_autoptr(LfHookEvent) event = NULL;
	const LfSpiritHealer *healer;
	LfWorld *world;
	GPtrArray *healers;
	gint map_x;
	gint map_y;
	gint target_x;
	gint target_y;
	gdouble distance;
	gboolean by_road;
	g_autofree gchar *name = NULL;

	world = world_of(self);
	map_x = self->corpse != NULL ? self->corpse->map_x : -1;
	map_y = self->corpse != NULL ? self->corpse->map_y : -1;
	healers = lf_spirit_get_healers(self);
	healer = lf_spirit_healer_choose(healers, lf_world_get_roads(world), map_x, map_y, &distance, &by_road);
	if (healer == NULL) {
		/* a world without maps: the arrival of the space is the healer */
		g_free(self->home_name);
		self->home_name = g_strdup("the place of the dead");
		self->home_stone = FALSE;
		stand_at_arrival(self);
		g_clear_pointer(&self->home, lf_spirit_place_free);
		self->home = place_here(self);
		return TRUE;
	}
	target_x = healer->map_x;
	target_y = healer->map_y;
	name = g_strdup(healer->name);

	/* --- the mods' say: another graveyard --- */
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SPIRIT_HEALER);
		lf_hook_event_set_subject(event, G_OBJECT(player_of(self)));
		lf_hook_event_set_string(event, "kind", "healer");
		lf_hook_event_set_string(event, "name", name);
		lf_hook_event_set_string(event, "site", lf_enum_to_nick(LF_TYPE_SPIRIT_SITE_KIND, (gint)healer->kind));
		lf_hook_event_set_int(event, "region", healer->region);
		lf_hook_event_set_int(event, "location", healer->location);
		lf_hook_event_set_double(event, "length", distance);
		lf_hook_event_set_boolean(event, "by-road", by_road);
		lf_hook_event_set_int(event, "map-x", target_x);
		lf_hook_event_set_int(event, "map-y", target_y);
		lf_hook_event_set_boolean(event, "cancel", FALSE);
		lf_hook_bus_emit(self->hooks, event);
		if (lf_hook_event_get_boolean(event, "cancel", FALSE)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
			                    "Something keeps the spirit from the healers.");
			return FALSE;
		}
		target_x = (gint)CLAMP(lf_hook_event_get_int(event, "map-x", target_x), 0, 999);
		target_y = (gint)CLAMP(lf_hook_event_get_int(event, "map-y", target_y), 0, 499);
		g_free(name);
		name = g_strdup(lf_hook_event_get_string(event, "name") != NULL ?
		                lf_hook_event_get_string(event, "name") : healer->name);
	}

	/* --- the ghost stands at the healer's location --- */
	if (!lf_world_teleport_map_pixel(world, target_x, target_y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	stand_at_arrival(self);
	g_free(self->home_name);
	self->home_name = g_steal_pointer(&name);
	self->home_stone = FALSE;
	g_clear_pointer(&self->home, lf_spirit_place_free);
	self->home = place_here(self);
	return TRUE;
}

gboolean
lf_spirit_release(
	LfSpirit  *self,
	GError   **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *message = NULL;
	g_autofree gchar *space = NULL;
	LfPlayer *player;
	LfWorld *world;
	gboolean ok;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	player = player_of(self);
	world = world_of(self);
	if (player == NULL || world == NULL || self->state != LF_SPIRIT_STATE_DEAD) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no spirit to release.");
		return FALSE;
	}
	/* the gaps unit G5: online the realm chooses the stone or the healer */
	if (self->realm_func != NULL)
		return ask_realm(self, "release", error);

	/* --- the mods' say --- */
	space = lf_world_get_space_key(world);
	player_feet(self, feet);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SPIRIT_RELEASE);
		lf_hook_event_set_subject(event, G_OBJECT(player));
		lf_hook_event_set_string(event, "kind", space_is_dungeon(space) ? "dungeon" :
		                         space_is_interior(space) ? "interior" : "exterior");
		lf_hook_event_set_string(event, "killer-name", self->killer);
		lf_hook_event_set_double(event, "x", feet[0]);
		lf_hook_event_set_double(event, "y", feet[1]);
		lf_hook_event_set_double(event, "z", feet[2]);
		lf_hook_event_set_boolean(event, "cancel", FALSE);
		lf_hook_bus_emit(self->hooks, event);
		if (lf_hook_event_get_boolean(event, "cancel", FALSE)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The spirit will not leave.");
			return FALSE;
		}
	}

	/* --- where: a failure leaves the player dead where it lies --- */
	if (lf_world_get_space(world) == LF_SPACE_DUNGEON)
		ok = release_to_stone(self, error);
	else
		ok = release_to_healer(self, error);
	if (!ok)
		return FALSE;
	become_ghost(self);
	message = g_strdup_printf("You release your spirit and stand at %s.  Your corpse waits where you fell.",
	                          self->home_name != NULL ? self->home_name : "the place of the dead");
	post(self, message);
	g_signal_emit(self, signals[SIGNAL_RELEASED], 0);
	emit_changed(self);
	return TRUE;
}

/* =========================================================================
 * Resurrection
 * ========================================================================= */

/*
 * resurrect:
 * The shared tail: the hook (transform: the penalties are read back),
 * the player's health, fatigue and magicka at the percent, the penalties
 * of @how, the ghost lifted.  The player stands where it already stands
 * (a corpse out of this space is entered first by the caller).
 */
static gboolean
resurrect_with(
	LfSpirit    *self,
	LfSpiritHow  how,
	gint         health_pct,
	gint         durability_pct,
	gint         debuff_seconds,
	gint         debuff_attributes,
	gboolean     ask_mods,
	GError     **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *message = NULL;
	LfCombatFeel *feel;
	LfEntity *player;
	gboolean was_dead;

	player = LF_ENTITY(player_of(self));
	feel = lf_combat_feel_get_for_session(self->session);

	/* --- the mods' say (never over a realm's numbers) --- */
	if (ask_mods && self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SPIRIT_RESURRECT);
		lf_hook_event_set_subject(event, G_OBJECT(player));
		lf_hook_event_set_string(event, "how", lf_enum_to_nick(LF_TYPE_SPIRIT_HOW, (gint)how));
		lf_hook_event_set_int(event, "health", health_pct);
		lf_hook_event_set_int(event, "durability-loss", durability_pct);
		lf_hook_event_set_int(event, "debuff-seconds", debuff_seconds);
		lf_hook_event_set_int(event, "debuff-attributes", debuff_attributes);
		lf_hook_event_set_boolean(event, "cancel", FALSE);
		lf_hook_bus_emit(self->hooks, event);
		if (lf_hook_event_get_boolean(event, "cancel", FALSE)) {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Something keeps the dead from rising.");
			return FALSE;
		}
		health_pct = (gint)CLAMP(lf_hook_event_get_int(event, "health", health_pct), 1, 100);
		durability_pct = (gint)CLAMP(lf_hook_event_get_int(event, "durability-loss", durability_pct), 0, 100);
		debuff_seconds = (gint)CLAMP(lf_hook_event_get_int(event, "debuff-seconds", debuff_seconds), 0, 86400);
		debuff_attributes = (gint)CLAMP(lf_hook_event_get_int(event, "debuff-attributes", debuff_attributes),
		                                0, 50);
	}

	/* --- alive: a dead player at the prompt rises, a ghost stops being one --- */
	was_dead = lf_session_is_player_dead(self->session);
	if (was_dead)
		lf_session_revive_player(self->session, 1);
	apply_ghost_marks(self, FALSE);
	lf_entity_set_health(player, MAX(lf_entity_get_max_health(player) * health_pct / 100, 1));
	lf_entity_set_fatigue(player, lf_entity_get_max_fatigue(player) * health_pct / 100);
	lf_entity_set_magicka(player, lf_entity_get_max_magicka(player) * health_pct / 100);

	/* --- the penalties of a healer's resurrection --- */
	if (feel != NULL && durability_pct > 0)
		lf_combat_feel_wear_worn(feel, durability_pct);
	if (feel != NULL && debuff_seconds > 0)
		lf_combat_feel_start_debuff(feel, debuff_seconds, debuff_attributes);
	lf_player_actions_notify_inventory(self->session, "resurrection", NULL);

	/* --- the death is over --- */
	unmark_corpse(self);
	self->state = LF_SPIRIT_STATE_ALIVE;
	g_clear_pointer(&self->corpse, lf_spirit_place_free);
	g_clear_pointer(&self->home, lf_spirit_place_free);
	g_free(self->home_name);
	self->home_name = NULL;
	g_clear_pointer(&self->offer_from, g_free);
	self->offer_left = 0.0;
	self->near_corpse = FALSE;
	self->near_home = FALSE;
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);
	self->healer_asked = 0.0;
	if (how == LF_SPIRIT_HOW_HEALER && debuff_seconds > 0)
		message = g_strdup("The healer's hands raise you, and the sickness of the grave clings to you.");
	else
		message = g_strdup("You rise.");
	post(self, message);
	g_signal_emit(self, signals[SIGNAL_RESURRECTED], 0, lf_enum_to_nick(LF_TYPE_SPIRIT_HOW, (gint)how));
	emit_changed(self);
	return TRUE;
}

/* the options' numbers, the mods' say */
static gboolean
resurrect(
	LfSpirit    *self,
	LfSpiritHow  how,
	GError     **error
){
	gboolean healer;

	healer = how == LF_SPIRIT_HOW_HEALER;
	return resurrect_with(self, how, option_int(self, "death-respawn-health", 50),
	                      healer ? option_int(self, "death-durability-loss", 10) : 0,
	                      healer ? option_int(self, "death-debuff-seconds", 300) : 0,
	                      healer ? option_int(self, "death-debuff-attributes", 10) : 0, TRUE, error);
}

gboolean
lf_spirit_resurrect_at_corpse(
	LfSpirit  *self,
	GError   **error
){
	g_autoptr(LfSpiritPlace) corpse = NULL;
	gfloat here[3];

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST || self->corpse == NULL) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are no ghost.");
		return FALSE;
	}
	/* the gaps unit G5: online the realm measures the way to the corpse */
	if (self->realm_func != NULL)
		return ask_realm(self, "corpse", error);
	if (!lf_spirit_can_resurrect_at_corpse(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Your corpse is too far away.");
		return FALSE;
	}

	/* --- a corpse behind a door: the ghost is taken to it --- */
	corpse = lf_spirit_place_copy(self->corpse);
	if (!place_engine(self, corpse, here) && !enter_place(self, corpse, TRUE, error))
		return FALSE;
	return resurrect(self, LF_SPIRIT_HOW_CORPSE, error);
}

gboolean
lf_spirit_resurrect_at_healer(
	LfSpirit  *self,
	GError   **error
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->state != LF_SPIRIT_STATE_GHOST) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are no ghost.");
		return FALSE;
	}
	if (self->realm_func != NULL)
		return ask_realm(self, "healer", error);
	if (!lf_spirit_can_resurrect_at_healer(self)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not at a spirit healer.");
		return FALSE;
	}
	return resurrect(self, LF_SPIRIT_HOW_HEALER, error);
}

gboolean
lf_spirit_resurrect(
	LfSpirit  *self,
	GError   **error
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->state == LF_SPIRIT_STATE_ALIVE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not dead.");
		return FALSE;
	}
	if (self->offer_from != NULL)
		return lf_spirit_accept_offer(self, error);
	if (lf_spirit_can_resurrect_at_corpse(self))
		return lf_spirit_resurrect_at_corpse(self, error);
	/* the gaps unit G5: the realm decides whether a stone or healer is near */
	if (self->realm_func != NULL && self->state == LF_SPIRIT_STATE_GHOST)
		return ask_realm(self, "healer", error);
	if (lf_spirit_can_resurrect_at_healer(self))
		return lf_spirit_resurrect_at_healer(self, error);
	g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
	                    "Run back to your corpse, or return to the spirit healer.");
	return FALSE;
}

gchar *
lf_spirit_describe(LfSpirit *self)
{
	static const gchar *const points[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	g_autofree gchar *where = NULL;
	gdouble bearing;
	gdouble distance;
	gboolean elsewhere;

	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	if (self->state != LF_SPIRIT_STATE_GHOST)
		return NULL;
	if (lf_spirit_get_corpse_direction(self, &bearing, &distance, &elsewhere))
		where = g_strdup_printf("%s %d m %s", elsewhere ? "Your corpse lies behind a door:" : "Your corpse lies",
		                        (gint)distance, points[((gint)floor(bearing / 45.0 + 0.5)) % 8]);
	else
		where = g_strdup("Your corpse lies out of reach");
	if (self->offer_from != NULL)
		return g_strdup_printf("Ghost: %s.  %s offers resurrection: accept.", where, self->offer_from);
	if (lf_spirit_can_resurrect_at_corpse(self))
		return g_strdup_printf("Ghost: %s.  Resurrect at your corpse.", where);
	if (self->healer_asked > 0.0 && lf_spirit_can_resurrect_at_healer(self))
		return g_strdup_printf("Ghost: %s.  The spirit healer asks: return to life here (sickness and wear)?",
		                       where);
	if (lf_spirit_can_resurrect_at_healer(self))
		return g_strdup_printf("Ghost: %s.  Resurrect at %s (sickness and wear).", where,
		                       self->home_name != NULL ? self->home_name : "the healer");
	return g_strdup_printf("Ghost: %s.", where);
}

/* =========================================================================
 * Offers
 * ========================================================================= */

gboolean
lf_spirit_offer_resurrection(
	LfSpirit    *self,
	const gchar *from,
	gdouble      seconds
){
	g_autofree gchar *message = NULL;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	if (!lf_spirit_is_enabled(self) || self->state == LF_SPIRIT_STATE_ALIVE)
		return FALSE;
	if (seconds < 0.0 || !isfinite(seconds))
		seconds = (gdouble)option_int(self, "death-spirit-offer-seconds", 60);
	g_free(self->offer_from);
	self->offer_from = g_strdup(from != NULL && from[0] != '\0' ? from : "someone");
	self->offer_left = seconds;
	message = g_strdup_printf("%s offers to resurrect you.", self->offer_from);
	post(self, message);
	emit_changed(self);
	return TRUE;
}

const gchar *
lf_spirit_get_offer(
	LfSpirit *self,
	gdouble  *out_seconds
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	if (out_seconds != NULL)
		*out_seconds = self->offer_from != NULL ? self->offer_left : 0.0;
	return self->offer_from;
}

gboolean
lf_spirit_decline_offer(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	if (self->offer_from == NULL)
		return FALSE;
	/* the gaps unit G5: the realm forgets the offer too */
	if (self->realm_func != NULL)
		(void)ask_realm(self, "decline", NULL);
	g_clear_pointer(&self->offer_from, g_free);
	self->offer_left = 0.0;
	emit_changed(self);
	return TRUE;
}

gboolean
lf_spirit_accept_offer(
	LfSpirit  *self,
	GError   **error
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->offer_from == NULL || self->state == LF_SPIRIT_STATE_ALIVE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Nobody offers to resurrect you.");
		return FALSE;
	}
	if (self->realm_func != NULL)
		return ask_realm(self, "accept", error);
	return resurrect(self, LF_SPIRIT_HOW_OFFER, error);
}

/* =========================================================================
 * The tick
 * ========================================================================= */

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSpirit *self;
	LfPlayer *player;
	gdouble delta;

	self = LF_SPIRIT(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;
	player = player_of(self);

	/* --- an offer runs out --- */
	if (self->offer_from != NULL && self->offer_left > 0.0) {
		self->offer_left = MAX(self->offer_left - delta, 0.0);
		if (self->offer_left <= 0.0) {
			g_clear_pointer(&self->offer_from, g_free);
			post(self, "The offer of resurrection lapses.");
			emit_changed(self);
		}
	}

	/* --- the healer's question runs out --- */
	if (self->healer_asked > 0.0) {
		self->healer_asked = MAX(self->healer_asked - delta, 0.0);
		if (self->healer_asked <= 0.0)
			emit_changed(self);
	}

	/* --- a walk lights stones --- */
	if (self->state == LF_SPIRIT_STATE_ALIVE && lf_spirit_is_enabled(self)) {
		self->stone_clock += delta;
		if (self->stone_clock >= LF_SPIRIT_STONE_CHECK_SECONDS) {
			self->stone_clock = 0.0;
			light_checkpoint(self);
		}
	}

	/* --- a ghost does not tire, and is told when it may rise --- */
	if (self->state == LF_SPIRIT_STATE_GHOST && player != NULL) {
		gboolean corpse_now;
		gboolean home_now;

		lf_entity_set_fatigue(LF_ENTITY(player), lf_entity_get_max_fatigue(LF_ENTITY(player)));
		corpse_now = lf_spirit_can_resurrect_at_corpse(self);
		home_now = lf_spirit_can_resurrect_at_healer(self);
		if (corpse_now && !self->near_corpse)
			post(self, "Your corpse is within reach: resurrect.");
		if (home_now && !self->near_home)
			post(self, "The spirit healer can raise you here, at a price.");
		self->near_corpse = corpse_now;
		self->near_home = home_now;
		emit_changed(self);
	}
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_spirit_reset(LF_SPIRIT(user_data));
	/* the start's own space (its transition fired before this hook) is
	 * the first one: its entrance stone is lit again */
	on_space(NULL, user_data);
	return FALSE;
}

/* after the sections: a save without "spirit" (before M21) holds no death;
 * a ghost loaded gets its marks on the new player entity */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSpirit *self;

	(void)event;
	self = LF_SPIRIT(user_data);
	if (!self->section_seen)
		lf_spirit_reset(self);
	self->section_seen = FALSE;
	/* the dead cannot be saved: a dead state against a living player is stale */
	if (self->state == LF_SPIRIT_STATE_DEAD && player_of(self) != NULL &&
	    !lf_session_is_player_dead(self->session))
		self->state = LF_SPIRIT_STATE_ALIVE;
	apply_ghost_marks(self, self->state == LF_SPIRIT_STATE_GHOST);
	emit_changed(self);
	return FALSE;
}

/* =========================================================================
 * Save
 * ========================================================================= */

static GVariant *
place_to_variant(const LfSpiritPlace *place)
{
	return g_variant_new(PLACE_TYPE, place->space, (gint32)place->map_x, (gint32)place->map_y,
	                     (gint32)place->block_x, (gint32)place->block_y, (gint32)place->record,
	                     place->position[0], place->position[1], place->position[2], place->yaw);
}

/* a place from its variant, NULL for non-finite numbers or a bad pixel */
static LfSpiritPlace *
place_from_variant(GVariant *variant)
{
	LfSpiritPlace *place;
	const gchar *space;
	gint32 values[5];
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble yaw;

	/* "&s": the text stays the variant's (PLACE_TYPE with a borrowed string) */
	g_variant_get(variant, "(&siiiiidddd)", &space, &values[0], &values[1], &values[2], &values[3], &values[4],
	              &x, &y, &z, &yaw);
	if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(yaw) || space[0] == '\0' ||
	    values[0] < -1 || values[0] > 999 || values[1] < -1 || values[1] > 499)
		return NULL;
	place = g_new0(LfSpiritPlace, 1);
	place->space = g_strdup(space);
	place->map_x = values[0];
	place->map_y = values[1];
	place->block_x = values[2];
	place->block_y = values[3];
	place->record = values[4];
	place->position[0] = x;
	place->position[1] = y;
	place->position[2] = z;
	place->yaw = yaw;
	return place;
}

GVariant *
lf_spirit_save_state(LfSpirit *self)
{
	GVariantDict dict;
	GVariantBuilder stones;
	guint i;

	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "state", "s", lf_enum_to_nick(LF_TYPE_SPIRIT_STATE, (gint)self->state));
	g_variant_dict_insert(&dict, "killer", "s", self->killer);
	if (self->corpse != NULL)
		g_variant_dict_insert_value(&dict, "corpse", place_to_variant(self->corpse));
	if (self->home != NULL)
		g_variant_dict_insert_value(&dict, "home", place_to_variant(self->home));
	g_variant_dict_insert(&dict, "home-name", "s", self->home_name != NULL ? self->home_name : "");
	g_variant_dict_insert(&dict, "home-stone", "b", self->home_stone);
	g_variant_dict_insert(&dict, "pin", "u", self->pin_id);
	g_variant_dict_insert(&dict, "prior-chosen", "u", self->prior_chosen);
	g_variant_dict_insert(&dict, "offer-from", "s", self->offer_from != NULL ? self->offer_from : "");
	g_variant_dict_insert(&dict, "offer-left", "d", self->offer_left);
	g_variant_builder_init(&stones, G_VARIANT_TYPE("a" STONE_TYPE));
	for (i = 0; i < self->stones->len; i++) {
		const LfSpiritStone *stone;

		stone = (const LfSpiritStone *)g_ptr_array_index(self->stones, i);
		g_variant_builder_add(&stones, STONE_TYPE, stone->space, stone->position[0], stone->position[1],
		                      stone->position[2], stone->name, stone->entrance);
	}
	g_variant_dict_insert_value(&dict, "stones", g_variant_builder_end(&stones));
	return g_variant_dict_end(&dict);
}

gboolean
lf_spirit_restore_state(
	LfSpirit  *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GVariant) corpse_v = NULL;
	g_autoptr(GVariant) home_v = NULL;
	g_autoptr(GVariant) stones_v = NULL;
	g_autoptr(GPtrArray) stones = NULL;
	g_autoptr(LfSpiritPlace) corpse = NULL;
	g_autoptr(LfSpiritPlace) home = NULL;
	g_autofree gchar *killer = NULL;
	g_autofree gchar *home_name = NULL;
	g_autofree gchar *offer_from = NULL;
	GVariantDict dict;
	const gchar *nick;
	const gchar *text;
	gint value;
	gboolean home_stone;
	gdouble offer_left;
	guint pin;
	guint prior;
	gsize n;
	gsize i;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit: the state is not an a{sv}");
		return FALSE;
	}
	g_variant_dict_init(&dict, state);

	/* --- the state --- */
	nick = NULL;
	if (!g_variant_dict_lookup(&dict, "state", "&s", &nick) ||
	    !lf_enum_from_nick(LF_TYPE_SPIRIT_STATE, nick, &value)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit: unknown state '%s'",
		            nick != NULL ? nick : "");
		return FALSE;
	}
	text = "";
	g_variant_dict_lookup(&dict, "killer", "&s", &text);
	killer = g_strdup(text);

	/* --- the places --- */
	corpse_v = g_variant_dict_lookup_value(&dict, "corpse", G_VARIANT_TYPE(PLACE_TYPE));
	home_v = g_variant_dict_lookup_value(&dict, "home", G_VARIANT_TYPE(PLACE_TYPE));
	if (corpse_v != NULL)
		corpse = place_from_variant(corpse_v);
	if (home_v != NULL)
		home = place_from_variant(home_v);
	if ((corpse_v != NULL && corpse == NULL) || (home_v != NULL && home == NULL) ||
	    (value != (gint)LF_SPIRIT_STATE_ALIVE && corpse == NULL) ||
	    (value == (gint)LF_SPIRIT_STATE_GHOST && home == NULL)) {
		g_variant_dict_clear(&dict);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		                    "spirit: a dead player needs its corpse and a ghost its healer");
		return FALSE;
	}
	text = "";
	g_variant_dict_lookup(&dict, "home-name", "&s", &text);
	home_name = g_strdup(text);
	home_stone = FALSE;
	g_variant_dict_lookup(&dict, "home-stone", "b", &home_stone);
	pin = 0;
	prior = 0;
	g_variant_dict_lookup(&dict, "pin", "u", &pin);
	g_variant_dict_lookup(&dict, "prior-chosen", "u", &prior);

	/* --- the offer --- */
	text = "";
	g_variant_dict_lookup(&dict, "offer-from", "&s", &text);
	offer_from = g_strdup(text);
	offer_left = 0.0;
	g_variant_dict_lookup(&dict, "offer-left", "d", &offer_left);
	if (!isfinite(offer_left) || offer_left < 0.0) {
		g_variant_dict_clear(&dict);
		g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit: a broken offer clock");
		return FALSE;
	}

	/* --- the stones --- */
	stones_v = g_variant_dict_lookup_value(&dict, "stones", G_VARIANT_TYPE("a" STONE_TYPE));
	g_variant_dict_clear(&dict);
	stones = g_ptr_array_new_with_free_func((GDestroyNotify)lf_spirit_stone_free);
	n = stones_v != NULL ? g_variant_n_children(stones_v) : 0;
	for (i = 0; i < n && i < LF_SPIRIT_MAX_STONES; i++) {
		g_autoptr(GVariant) child = NULL;
		LfSpiritStone *stone;
		const gchar *space;
		const gchar *name;
		gdouble x;
		gdouble y;
		gdouble z;
		gboolean entrance;

		child = g_variant_get_child_value(stones_v, i);
		g_variant_get(child, "(&sddd&sb)", &space, &x, &y, &z, &name, &entrance);
		if (!isfinite(x) || !isfinite(y) || !isfinite(z) || space[0] == '\0') {
			g_set_error_literal(error, LF_ERROR, LF_ERROR_INVALID_DATA, "spirit: a broken stone");
			return FALSE;
		}
		stone = g_new0(LfSpiritStone, 1);
		stone->space = g_strdup(space);
		stone->position[0] = x;
		stone->position[1] = y;
		stone->position[2] = z;
		stone->name = g_strdup(name);
		stone->entrance = entrance;
		g_ptr_array_add(stones, stone);
	}

	/* --- everything checked: apply --- */
	self->state = (LfSpiritState)value;
	g_free(self->killer);
	self->killer = g_steal_pointer(&killer);
	lf_spirit_place_free(self->corpse);
	self->corpse = (LfSpiritPlace *)g_steal_pointer(&corpse);
	lf_spirit_place_free(self->home);
	self->home = (LfSpiritPlace *)g_steal_pointer(&home);
	g_free(self->home_name);
	self->home_name = g_steal_pointer(&home_name);
	self->home_stone = home_stone;
	self->pin_id = pin;
	self->prior_chosen = prior;
	g_free(self->offer_from);
	self->offer_from = offer_from[0] != '\0' ? g_steal_pointer(&offer_from) : NULL;
	self->offer_left = offer_left;
	g_clear_pointer(&self->stones, g_ptr_array_unref);
	self->stones = (GPtrArray *)g_steal_pointer(&stones);
	self->near_corpse = FALSE;
	self->near_home = FALSE;
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);
	self->healer_asked = 0.0;
	return TRUE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	GVariantDict alive;

	(void)error;
	/* the gaps unit G5: a realm's death is the realm's record, never the
	 * game's save (offline the character lives) */
	if (LF_SPIRIT(user_data)->realm_func != NULL) {
		g_variant_dict_init(&alive, NULL);
		g_variant_dict_insert(&alive, "state", "s", "alive");
		return g_variant_dict_end(&alive);
	}
	return lf_spirit_save_state(LF_SPIRIT(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfSpirit *self;

	(void)error;
	self = LF_SPIRIT(user_data);
	self->section_seen = TRUE;
	/* a broken section costs the death state, never the character */
	if (!lf_spirit_restore_state(self, state, &local)) {
		g_message("spirit: save section skipped: %s", local->message);
		lf_spirit_reset(self);
	}
	return TRUE;
}

/* =========================================================================
 * The gaps unit G5: a realm that runs the death
 * ========================================================================= */

void
lf_spirit_set_realm(
	LfSpirit          *self,
	LfSpiritRealmFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
){
	g_return_if_fail(LF_IS_SPIRIT(self));

	if (self->realm_destroy != NULL)
		self->realm_destroy(self->realm_data);
	self->realm_func = func;
	self->realm_data = func != NULL ? user_data : NULL;
	self->realm_destroy = func != NULL ? destroy : NULL;
	/* leaving the realm leaves its death behind: offline the character lives */
	if (func == NULL && self->state != LF_SPIRIT_STATE_ALIVE) {
		if (self->session != NULL && lf_session_is_player_dead(self->session))
			lf_session_revive_player(self->session, 1);
		unmark_corpse(self);
		lf_spirit_reset(self);
	}
	emit_changed(self);
}

gboolean
lf_spirit_is_realm(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	return self->realm_func != NULL;
}

gboolean
lf_spirit_realm_died(
	LfSpirit    *self,
	const gchar *killer
){
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);

	player = player_of(self);
	if (self->realm_func == NULL || player == NULL || self->session == NULL)
		return FALSE;
	/* --- a repeated death (a log-in during it) changes nothing but the name --- */
	if (self->state == LF_SPIRIT_STATE_ALIVE) {
		/* the local player falls (the death screen, the corpse noted by on_died) */
		if (!lf_session_is_player_dead(self->session)) {
			lf_player_set_god_mode(player, FALSE);
			lf_entity_die(LF_ENTITY(player), NULL);
		}
		if (self->state != LF_SPIRIT_STATE_DEAD) {
			g_clear_pointer(&self->corpse, lf_spirit_place_free);
			self->corpse = place_here(self);
			self->state = LF_SPIRIT_STATE_DEAD;
		}
	}
	g_free(self->killer);
	self->killer = g_strdup(killer != NULL ? killer : "");
	emit_changed(self);
	return TRUE;
}

gboolean
lf_spirit_realm_released(
	LfSpirit      *self,
	gboolean       stone,
	const gchar   *name,
	gint           map_x,
	gint           map_y,
	const gfloat  *position,
	gboolean       move,
	GError       **error
){
	g_autofree gchar *message = NULL;
	LfWorld *world;

	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	world = world_of(self);
	if (self->realm_func == NULL || world == NULL || player_of(self) == NULL ||
	    self->state == LF_SPIRIT_STATE_ALIVE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no spirit to release.");
		return FALSE;
	}

	/* --- where the realm put the ghost --- */
	if (move && position == NULL && map_x >= 0 && map_y >= 0) {
		if (!lf_world_teleport_map_pixel(world, map_x, map_y, LF_ARRIVAL_ORIGIN, error))
			return FALSE;
		stand_at_arrival(self);
	} else if (move && position != NULL) {
		stand_at(self, position, 0.0f);
	}
	g_clear_pointer(&self->home, lf_spirit_place_free);
	if (position != NULL)
		self->home = place_at(self, position, 0.0f);
	else if (move || map_x < 0)
		self->home = place_here(self);
	else {
		/* a ghost restored away from its healer: the healer's map pixel */
		self->home = g_new0(LfSpiritPlace, 1);
		self->home->space = g_strdup("exterior");
		self->home->map_x = map_x;
		self->home->map_y = map_y;
	}
	g_free(self->home_name);
	self->home_name = g_strdup(name != NULL && name[0] != '\0' ? name : "the place of the dead");
	self->home_stone = stone;
	g_clear_pointer(&self->healer_spot, lf_spirit_place_free);

	/* --- the ghost (once) --- */
	if (self->state == LF_SPIRIT_STATE_DEAD) {
		become_ghost(self);
		message = g_strdup_printf("You release your spirit and stand at %s.  Your corpse waits where you fell.",
		                          self->home_name);
		post(self, message);
		g_signal_emit(self, signals[SIGNAL_RELEASED], 0);
	} else {
		apply_ghost_marks(self, TRUE);
		mark_corpse(self);
	}
	emit_changed(self);
	return TRUE;
}

gboolean
lf_spirit_realm_risen(
	LfSpirit      *self,
	LfSpiritHow    how,
	gint           health_pct,
	gint           durability_pct,
	gint           debuff_seconds,
	gint           debuff_attributes,
	const gfloat  *position,
	GError       **error
){
	g_return_val_if_fail(LF_IS_SPIRIT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->realm_func == NULL || player_of(self) == NULL || self->state == LF_SPIRIT_STATE_ALIVE) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not dead.");
		return FALSE;
	}
	if (position != NULL) {
		if (lf_session_is_player_dead(self->session))
			lf_session_revive_player(self->session, 1);
		stand_at(self, position, 0.0f);
	}
	return resurrect_with(self, how, CLAMP(health_pct, 1, 100), CLAMP(durability_pct, 0, 100),
	                      CLAMP(debuff_seconds, 0, 86400), CLAMP(debuff_attributes, 0, 50), FALSE, error);
}

void
lf_spirit_realm_offer_ended(LfSpirit *self)
{
	g_return_if_fail(LF_IS_SPIRIT(self));

	if (self->offer_from == NULL)
		return;
	g_clear_pointer(&self->offer_from, g_free);
	self->offer_left = 0.0;
	post(self, "The offer of resurrection lapses.");
	emit_changed(self);
}

void
lf_spirit_realm_set_stones(
	LfSpirit     *self,
	const gchar  *space,
	const gfloat *positions,
	guint         n_stones
){
	g_autofree gchar *here = NULL;
	guint i;

	g_return_if_fail(LF_IS_SPIRIT(self));
	g_return_if_fail(positions != NULL || n_stones == 0);

	if (space == NULL) {
		if (world_of(self) == NULL)
			return;
		here = lf_world_get_space_key(world_of(self));
		space = here;
	}
	for (i = self->stones->len; i > 0; i--)
		if (g_strcmp0(((const LfSpiritStone *)g_ptr_array_index(self->stones, i - 1))->space, space) == 0)
			g_ptr_array_remove_index(self->stones, i - 1);
	for (i = 0; i < n_stones && i < STONES_PER_SPACE; i++)
		push_stone(self, space, i == 0 ? "Entrance stone" : NULL, &positions[i * 3], i == 0);
	emit_changed(self);
}

/* =========================================================================
 * Attach
 * ========================================================================= */

LfSpirit *
lf_spirit_attach(LfSession *session)
{
	LfSpirit *self;
	LfSaveGame *save;
	const gchar *owner;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_spirit_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfSpirit *)g_object_new(LF_TYPE_SPIRIT, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), SPIRIT_DATA_KEY, self, g_object_unref);
	owner = LF_SPIRIT_HOOK_OWNER;
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_DIED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PLAYER_DIED, owner,
			on_died, self, NULL, 0);
		self->hook_ids[HOOK_SPACE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, owner,
			on_space, self, NULL, 0);
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, owner,
			on_post_update, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, owner,
			on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, owner,
			on_load, self, NULL, 0);
	}
	if (lf_session_get_config(session) != NULL) {
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
		self->config_ids[0] = g_signal_connect(self->config, "notify::death-mode",
		                                       G_CALLBACK(on_mode_notify), self);
		self->config_ids[1] = g_signal_connect(self->config, "notify::activities-permadeath",
		                                       G_CALLBACK(on_mode_notify), self);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_SPIRIT_SAVE_SECTION, LF_SAVE_VERSION_SPIRIT,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfSpirit *
lf_spirit_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfSpirit *)g_object_get_data(G_OBJECT(session), SPIRIT_DATA_KEY);
}

LfSession *
lf_spirit_get_session(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	return self->session;
}

gpointer
lf_spirit_get_view_private(LfSpirit *self)
{
	g_return_val_if_fail(LF_IS_SPIRIT(self), NULL);

	return self->view;
}

void
lf_spirit_set_view_private(
	LfSpirit       *self,
	gpointer        view,
	GDestroyNotify  view_free
){
	g_return_if_fail(LF_IS_SPIRIT(self));

	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = view;
	self->view_free = view_free;
}
