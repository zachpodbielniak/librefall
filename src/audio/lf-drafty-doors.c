/*
 * lf-drafty-doors.c - a quiet wind through a dungeon door opened by hand
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.4). Re-derived. No Drafty Secret Doors code, number or sample.
 *
 * door-opened carries by-hand. A lever or a switch opens with by-hand
 * false and stays silent. A hand toggle (and a bash, which is the
 * player) sets by-hand. The wind starts only in a dungeon, only while
 * the option is on, and only while the player is inside
 * audio.drafty-distance. Closing that door, leaving the range, leaving
 * the dungeon or turning the option off stops it. The clip is requested
 * once through lf_session_play_sound(); headless runs ignore the signal.
 * The sounding flag, the clip name and the gain are what tests read.
 */

#include "librefall.h"

#include <math.h>

#define DRAFTY_DATA_KEY "lf-drafty-doors"
#define DRAFTY_OWNER    "drafty-doors"
#define DRAFTY_CLIP     "ambient-wind-moan"

struct _LfDraftyDoors {
	GObject parent_instance;

	LfSession *session;    /* weak */
	LfHookBus *hooks;      /* owned, nullable */
	gchar     *owner;

	gboolean   sounding;
	gint64     load_id;
	gint       clip;
	gdouble    gain;
	gfloat     position[3];
};

G_DEFINE_FINAL_TYPE(LfDraftyDoors, lf_drafty_doors, G_TYPE_OBJECT)

static gboolean
option_on(LfDraftyDoors *self)
{
	gboolean on;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return FALSE;
	on = FALSE;
	g_object_get(lf_session_get_config(self->session), "audio-drafty-doors", &on, NULL);
	return on;
}

static gdouble
option_number(
	LfDraftyDoors *self,
	const gchar   *name,
	gdouble        fallback
){
	gdouble value;

	if (self->session == NULL || lf_session_get_config(self->session) == NULL)
		return fallback;
	value = fallback;
	g_object_get(lf_session_get_config(self->session), name, &value, NULL);
	return value;
}

static gboolean
in_dungeon(LfDraftyDoors *self)
{
	LfWorld *world;

	if (self->session == NULL)
		return FALSE;
	world = lf_session_get_world(self->session);
	return world != NULL && lf_world_get_space(world) == LF_SPACE_DUNGEON;
}

static gdouble
player_distance(LfDraftyDoors *self)
{
	gfloat feet[3];
	gdouble dx;
	gdouble dy;
	gdouble dz;

	if (self->session == NULL)
		return G_MAXDOUBLE;
	lf_session_get_player_position(self->session, feet);
	dx = (gdouble)feet[0] - (gdouble)self->position[0];
	dy = (gdouble)feet[1] - (gdouble)self->position[1];
	dz = (gdouble)feet[2] - (gdouble)self->position[2];
	return sqrt(dx * dx + dy * dy + dz * dz);
}

/* gain falls to 0 at the far edge; at or past it the loop stops */
static gboolean
gain_for(
	LfDraftyDoors *self,
	gdouble       *out_gain
){
	gdouble volume;
	gdouble reach;
	gdouble dist;
	gdouble gain;

	volume = option_number(self, "audio-drafty-volume", 0.2);
	reach = option_number(self, "audio-drafty-distance", 8.0);
	if (!(reach > 0.0))
		return FALSE;
	dist = player_distance(self);
	if (dist >= reach)
		return FALSE;
	gain = volume * (1.0 - dist / reach);
	if (gain < 0.0)
		gain = 0.0;
	*out_gain = gain;
	return TRUE;
}

static void
stop(LfDraftyDoors *self)
{
	self->sounding = FALSE;
	self->gain = 0.0;
	self->load_id = 0;
}

static void
start(
	LfDraftyDoors *self,
	gint64         load_id,
	gdouble        x,
	gdouble        y,
	gdouble        z
){
	gdouble gain;

	self->position[0] = (gfloat)x;
	self->position[1] = (gfloat)y;
	self->position[2] = (gfloat)z;
	self->load_id = load_id;
	if (!gain_for(self, &gain)) {
		stop(self);
		return;
	}
	self->clip = lf_sound_clip_from_name(DRAFTY_CLIP);
	if (self->clip == LF_SOUND_CLIP_NONE) {
		g_debug("drafty doors: clip %s is not in the game set", DRAFTY_CLIP);
		stop(self);
		return;
	}
	self->gain = gain;
	self->sounding = TRUE;
	if (self->session != NULL)
		lf_session_play_sound(self->session, self->clip, self->position, (gfloat)gain);
}

static gboolean
on_door_opened(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDraftyDoors *self;
	gboolean open;
	gboolean by_hand;
	gint64 load_id;
	gdouble x;
	gdouble y;
	gdouble z;

	self = LF_DRAFTY_DOORS(user_data);
	open = lf_hook_event_get_boolean(event, "open", FALSE);
	by_hand = lf_hook_event_get_boolean(event, "by-hand", FALSE);
	load_id = lf_hook_event_get_int(event, "load-id", 0);
	x = lf_hook_event_get_double(event, "x", 0.0);
	y = lf_hook_event_get_double(event, "y", 0.0);
	z = lf_hook_event_get_double(event, "z", 0.0);
	if (!open) {
		if (self->sounding && load_id == self->load_id)
			stop(self);
		return FALSE;
	}
	/* a lever or a switch never starts the wind, and does not stop another door */
	if (!by_hand || !option_on(self) || !in_dungeon(self))
		return FALSE;
	start(self, load_id, x, y, z);
	return FALSE;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfDraftyDoors *self;
	gdouble gain;

	(void)event;
	self = LF_DRAFTY_DOORS(user_data);
	if (!self->sounding)
		return FALSE;
	if (!option_on(self) || !in_dungeon(self) || !gain_for(self, &gain)) {
		stop(self);
		return FALSE;
	}
	self->gain = gain;
	return FALSE;
}

static gboolean
on_clear(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	stop(LF_DRAFTY_DOORS(user_data));
	return FALSE;
}

static void
lf_drafty_doors_dispose(GObject *object)
{
	LfDraftyDoors *self;

	self = LF_DRAFTY_DOORS(object);
	if (self->hooks != NULL && self->owner != NULL)
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
	g_clear_object(&self->hooks);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_drafty_doors_parent_class)->dispose(object);
}

static void
lf_drafty_doors_finalize(GObject *object)
{
	LfDraftyDoors *self;

	self = LF_DRAFTY_DOORS(object);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_drafty_doors_parent_class)->finalize(object);
}

static void
lf_drafty_doors_class_init(LfDraftyDoorsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_drafty_doors_dispose;
	object_class->finalize = lf_drafty_doors_finalize;
}

static void
lf_drafty_doors_init(LfDraftyDoors *self)
{
	self->clip = LF_SOUND_CLIP_NONE;
}

LfDraftyDoors *
lf_drafty_doors_attach(LfSession *session)
{
	LfDraftyDoors *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_drafty_doors_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfDraftyDoors *)g_object_new(LF_TYPE_DRAFTY_DOORS, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), DRAFTY_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->owner = g_strdup_printf("%s:%p", DRAFTY_OWNER, (gpointer)self);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_DOOR_OPENED, self->owner,
		                         on_door_opened, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, self->owner,
		                         on_pre_update, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, self->owner,
		                         on_clear, self, NULL, 0);
		lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, self->owner,
		                         on_clear, self, NULL, 0);
	}
	return self;
}

LfDraftyDoors *
lf_drafty_doors_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfDraftyDoors *)g_object_get_data(G_OBJECT(session), DRAFTY_DATA_KEY);
}

gboolean
lf_drafty_doors_is_sounding(LfDraftyDoors *self)
{
	g_return_val_if_fail(LF_IS_DRAFTY_DOORS(self), FALSE);

	return self->sounding;
}

const gchar *
lf_drafty_doors_get_clip_name(LfDraftyDoors *self)
{
	g_return_val_if_fail(LF_IS_DRAFTY_DOORS(self), NULL);

	if (!self->sounding)
		return NULL;
	return lf_sound_clip_get_name(self->clip);
}

gdouble
lf_drafty_doors_get_gain(LfDraftyDoors *self)
{
	g_return_val_if_fail(LF_IS_DRAFTY_DOORS(self), 0.0);

	return self->gain;
}

gdouble
lf_drafty_doors_get_pitch(LfDraftyDoors *self)
{
	g_return_val_if_fail(LF_IS_DRAFTY_DOORS(self), 0.85);

	return option_number(self, "audio-drafty-pitch", 0.85);
}
