/*
 * lf-sound-events.c - the game's sound effects requested from hooks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U3.8 (audio).  Ports Daggerfall Unity's PlayerFootsteps (footsteps,
 * falls, hits and pain voice of the player), EnemySounds (attract
 * sounds), DaggerfallActionDoor (door sounds) and DaggerfallAction
 * (action record sounds), plus DaggerfallEntity.GetRaceGenderPainSound
 * (MIT, Copyright (C) 2009-2023 Daggerfall Workshop, original author
 * Gavin Clayton).  Every sound becomes lf_session_play_sound(); LfSfx
 * plays them.  See docs/audio/sound-events.org.
 */

#include "librefall.h"
#include "audio/lf-sound-events-private.h"

#include <math.h>

/* hook owner tag of every handler this object connects */
#define SOUND_EVENTS_OWNER "lf-sound-events"

/* DFU MobileTypes.Knight_CityWatch: the only class enemy with sounds */
#define CITY_WATCH_MOBILE_ID (146)

/* sounds come from the chest of an enemy, not its feet */
#define ENEMY_SOUND_HEIGHT (0.9f)

/* seed mixer so the sound stream differs from the gameplay stream */
#define SOUND_SEED_SALT (0x5f3759dfu)

/* one action door of the active scene, as seen on the previous tick */
typedef struct {
	LfSceneObject *door;     /* borrowed: the scene holds it */
	gboolean       moving;
	gboolean       open;
} DoorState;

/* attract timer of one enemy (DFU EnemySounds.waitTime/waitCounter) */
typedef struct {
	gfloat   wait;
	gfloat   counter;
	gboolean seen;           /* alive in this tick's scan */
} AttractState;

struct _LfSoundEvents {
	GObject         parent_instance;

	LfSession      *session;      /* weak */
	LfSoundLibrary *library;      /* owned, nullable */
	LfHookBus      *hooks;        /* owned */
	GArray         *handler_ids;  /* guint: hook handlers to remove */
	GRand          *rand;

	/* the player whose hurt sounds play */
	LfEntity       *player;       /* owned */
	gulong          damaged_id;

	/* footsteps (DFU PlayerFootsteps) */
	gboolean        have_last;
	gfloat          last_x;
	gfloat          last_z;
	gfloat          distance;
	gboolean        alternate;
	gboolean        ignore_landing;
	gint            climate;      /* CLIMATE.PAK value, -1 unknown */

	/* doors of the active scene */
	LfScene        *door_scene;   /* owned */
	guint           door_object_count;
	GArray         *doors;        /* DoorState */

	/* monsters: load id -> AttractState */
	GHashTable     *attract;
};

G_DEFINE_FINAL_TYPE(LfSoundEvents, lf_sound_events, G_TYPE_OBJECT)

/* ---------------------------------------------------------------- */
/* helpers                                                            */
/* ---------------------------------------------------------------- */

/* the request itself: the session announces it, LfSfx plays it */
static void
request(
	LfSoundEvents *self,
	gint           clip,
	const gfloat  *position,
	gfloat         volume
){
	if (self->session == NULL || clip < 0)
		return;
	lf_session_play_sound(self->session, clip, position, volume);
}

/* uniform integer in [begin, end) from the sound stream */
static gint
rand_range(
	LfSoundEvents *self,
	gint           begin,
	gint           end
){
	return g_rand_int_range(self->rand, begin, end);
}

static void
release_player(LfSoundEvents *self)
{
	if (self->player != NULL && self->damaged_id != 0)
		g_signal_handler_disconnect(self->player, self->damaged_id);
	self->damaged_id = 0;
	g_clear_object(&self->player);
}

static void
reset_doors(LfSoundEvents *self)
{
	g_clear_object(&self->door_scene);
	self->door_object_count = 0;
	g_array_set_size(self->doors, 0);
}

/* ---------------------------------------------------------------- */
/* the player hurt (PlayerFootsteps.PlayWeapon(less)HitSound,         */
/* RemoveHealth)                                                      */
/* ---------------------------------------------------------------- */

/*
 * lf_sound_events_get_pain_clip:
 * GetRaceGenderPainSound for Races.Breton: men always BretonMalePain2;
 * women NordFemalePain2 when heavy, else RedguardFemalePain1 or
 * DarkElfFemalePain1 at random.
 */
gint
lf_sound_events_get_pain_clip(
	LfMobileGender gender,
	gboolean       heavy,
	guint          roll
){
	if (gender != LF_MOBILE_GENDER_FEMALE)
		return LF_SOUND_CLIP_BRETON_MALE_PAIN2;
	if (heavy)
		return LF_SOUND_CLIP_NORD_FEMALE_PAIN2;
	return (roll % 2u) == 0 ? LF_SOUND_CLIP_REDGUARD_FEMALE_PAIN1 :
	                          LF_SOUND_CLIP_DARK_ELF_FEMALE_PAIN1;
}

/*
 * on_player_damaged:
 * A hit from another entity sounds like a weapon (Hit1..Hit5) or a
 * weaponless blow (Hit3..Hit4); then, 40 % of the time, the voice.
 * Both are flat: they happen at the listener.
 */
static void
on_player_damaged(
	LfEntity       *player,
	gint            amount,
	LfDamageSource  source,
	LfEntity       *attacker,
	gpointer        user_data
){
	LfSoundEvents *self;
	gboolean heavy;
	gint max_health;

	self = LF_SOUND_EVENTS(user_data);
	if (amount <= 0)
		return;

	if (attacker != NULL && attacker != player) {
		if (source == LF_DAMAGE_SOURCE_MELEE)
			request(self, LF_SOUND_CLIP_HIT1 + rand_range(self, 0, 5), NULL, 1.0f);
		else if (source == LF_DAMAGE_SOURCE_HAND_TO_HAND)
			request(self, LF_SOUND_CLIP_HIT1 + rand_range(self, 2, 4), NULL, 1.0f);
		else if (source == LF_DAMAGE_SOURCE_RANGED)
			request(self, LF_SOUND_CLIP_ARROW_HIT, NULL, 1.0f);
	}

	/* falls have their own sound (player-landed) */
	if (source == LF_DAMAGE_SOURCE_FALL)
		return;

	if (rand_range(self, 1, 101) > LF_SOUND_EVENTS_PAIN_CHANCE)
		return;
	max_health = lf_entity_get_max_health(player);
	heavy = amount >= max_health / 4;
	request(self,
	        lf_sound_events_get_pain_clip(lf_entity_get_gender(player), heavy,
	                                      (guint)rand_range(self, 0, 2)),
	        NULL, 1.0f);
}

/* follows lf_session_set_player(): the current player's damaged signal */
static void
track_player(LfSoundEvents *self)
{
	LfPlayer *current;

	current = lf_session_get_player(self->session);
	if ((gpointer)current == (gpointer)self->player)
		return;

	release_player(self);
	if (current == NULL)
		return;
	self->player = (LfEntity *)g_object_ref(current);
	self->damaged_id = g_signal_connect(self->player, "damaged",
	                                    G_CALLBACK(on_player_damaged), self);
}

/* ---------------------------------------------------------------- */
/* footsteps (PlayerFootsteps.FixedUpdate)                            */
/* ---------------------------------------------------------------- */

/* DFU WeatherManager.IsSnowFreeClimate */
static gboolean
is_snow_free_climate(gint climate)
{
	switch (climate) {
	case LF_CLIMATE_DESERT:
	case LF_CLIMATE_DESERT2:
	case LF_CLIMATE_RAINFOREST:
	case LF_CLIMATE_SUBTROPICAL:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * lf_sound_events_get_footstep_clips:
 * Dungeon stone, building wood, outside: snow in winter unless the
 * climate never sees snow.
 */
void
lf_sound_events_get_footstep_clips(
	LfSoundEvents *self,
	gint          *out_first,
	gint          *out_second
){
	LfSpace space;
	gint first;
	gint second;

	g_return_if_fail(LF_IS_SOUND_EVENTS(self));

	first = LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE1;
	second = LF_SOUND_CLIP_PLAYER_FOOTSTEP_STONE2;

	space = self->session != NULL ? lf_world_get_space(lf_session_get_world(self->session)) :
	                                LF_SPACE_NONE;
	if (space == LF_SPACE_INTERIOR) {
		first = LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD1;
		second = LF_SOUND_CLIP_PLAYER_FOOTSTEP_WOOD2;
	} else if (space == LF_SPACE_EXTERIOR) {
		if (lf_world_time_get_season(lf_session_get_world_time(self->session)) == LF_WORLD_SEASON_WINTER &&
		    !is_snow_free_climate(self->climate)) {
			first = LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW1;
			second = LF_SOUND_CLIP_PLAYER_FOOTSTEP_SNOW2;
		} else {
			first = LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE1;
			second = LF_SOUND_CLIP_PLAYER_FOOTSTEP_OUTSIDE2;
		}
	}

	if (out_first != NULL)
		*out_first = first;
	if (out_second != NULL)
		*out_second = second;
}

/* M14 (U14.6): immersive footsteps own the stride (audio.footsteps) */
static LfFootsteps *
immersive_footsteps(LfSoundEvents *self)
{
	LfFootsteps *footsteps;

	if (self->session == NULL)
		return NULL;
	footsteps = lf_footsteps_get_for_session(self->session);
	return footsteps != NULL && lf_footsteps_owns_stride(footsteps) ? footsteps : NULL;
}

/* one step, alternating the pair; flat as in DFU (customAudioSource) */
static void
play_step(
	LfSoundEvents *self,
	gfloat         volume
){
	LfFootsteps *footsteps;
	gint first;
	gint second;

	footsteps = immersive_footsteps(self);
	if (footsteps != NULL) {
		(void)lf_footsteps_play_step(footsteps, volume);
		return;
	}
	lf_sound_events_get_footstep_clips(self, &first, &second);
	request(self, self->alternate ? second : first, NULL, volume);
	self->alternate = !self->alternate;
}

/*
 * update_footsteps:
 * Accumulates horizontal distance while the motor walks on the ground;
 * a step every LF_SOUND_EVENTS_STEP_DISTANCE.  Airborne, noclip, dead
 * or idle players make no steps; a jump of the feet larger than
 * LF_SOUND_EVENTS_TELEPORT_DISTANCE restarts the count silently.
 */
static void
update_footsteps(LfSoundEvents *self)
{
	LfPlayerMotor *motor;
	LfMotorState state;
	gfloat feet[3];
	gfloat dx;
	gfloat dz;
	gfloat moved;
	gfloat volume;

	motor = lf_session_get_player_motor(self->session);
	if (motor == NULL)
		return;

	lf_player_motor_get_position(motor, feet);
	if (!self->have_last) {
		self->have_last = TRUE;
		self->last_x = feet[0];
		self->last_z = feet[2];
		self->distance = 0.0f;
		return;
	}

	dx = feet[0] - self->last_x;
	dz = feet[2] - self->last_z;
	moved = sqrtf(dx * dx + dz * dz);
	self->last_x = feet[0];
	self->last_z = feet[2];

	state = lf_player_motor_get_state(motor);
	if (lf_session_is_player_dead(self->session) || state == LF_MOTOR_STATE_NOCLIP ||
	    moved > LF_SOUND_EVENTS_TELEPORT_DISTANCE) {
		self->distance = 0.0f;
		return;
	}
	if (state != LF_MOTOR_STATE_WALK && state != LF_MOTOR_STATE_RUN &&
	    state != LF_MOTOR_STATE_SNEAK && state != LF_MOTOR_STATE_CROUCH)
		return;
	if (!lf_player_motor_is_grounded(motor))
		return;
	/* M7 (movement lane request 9): wading or on a flooded floor the
	 * movement's splash is the step (DFU swaps the clips) */
	if (lf_player_motor_get_water_depth(motor) != LF_WATER_DEPTH_NONE)
		return;

	/* the immersive stride runs on its own clock (LfFootsteps) */
	if (immersive_footsteps(self) != NULL) {
		self->distance = 0.0f;
		return;
	}

	self->distance += moved;
	if (self->distance <= LF_SOUND_EVENTS_STEP_DISTANCE)
		return;

	/* IsMovingLessThanHalfSpeed: sneaking and crouching are quiet */
	volume = LF_SOUND_EVENTS_FOOTSTEP_VOLUME;
	if (state == LF_MOTOR_STATE_SNEAK || state == LF_MOTOR_STATE_CROUCH)
		volume *= 0.5f;
	play_step(self, volume);
	self->distance = 0.0f;
}

/*
 * on_player_landed:
 * DFU AcrobatMotor: damage -> FallDamage, a fall beyond half the
 * damage threshold -> FallHard, any other landing a footstep (lost
 * grounding regained).  The first landing after a space change or a
 * new attach is silent (ignoreLostGrounding).
 */
static gboolean
on_player_landed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;
	gdouble fall;
	gint64 damage;

	self = LF_SOUND_EVENTS(user_data);
	if (self->session == NULL)
		return FALSE;

	fall = lf_hook_event_get_double(event, "fall-distance", 0.0);
	damage = lf_hook_event_get_int(event, "damage", 0);
	self->distance = 0.0f;

	if (self->ignore_landing) {
		self->ignore_landing = FALSE;
		return FALSE;
	}

	if (damage > 0)
		request(self, LF_SOUND_CLIP_FALL_DAMAGE, NULL, LF_SOUND_EVENTS_FOOTSTEP_VOLUME);
	else if (fall > (gdouble)(LF_PLAYER_MOTOR_FALL_DAMAGE_THRESHOLD / 2.0f))
		request(self, LF_SOUND_CLIP_FALL_HARD, NULL, LF_SOUND_EVENTS_FOOTSTEP_VOLUME);
	else
		play_step(self, LF_SOUND_EVENTS_FOOTSTEP_VOLUME);
	return FALSE;
}

/* ---------------------------------------------------------------- */
/* doors (DaggerfallActionDoor.Open/Close)                            */
/* ---------------------------------------------------------------- */

/* (re)collects the action doors when the action system's scene changed */
static void
collect_doors(
	LfSoundEvents *self,
	LfScene       *scene
){
	guint count;
	guint i;

	count = scene != NULL ? lf_scene_get_object_count(scene) : 0;
	if (scene == self->door_scene && count == self->door_object_count)
		return;

	reset_doors(self);
	if (scene == NULL)
		return;
	self->door_scene = (LfScene *)g_object_ref(scene);
	self->door_object_count = count;

	for (i = 0; i < count; i++) {
		LfSceneObject *object;
		DoorState state;

		object = lf_scene_get_object(scene, i);
		if (object == NULL || lf_scene_object_get_kind(object) != LF_SCENE_OBJECT_KIND_DOOR)
			continue;
		state.door = object;
		state.moving = FALSE;
		state.open = lf_scene_object_get_open(object);
		g_array_append_val(self->doors, state);
	}
}

/*
 * update_doors:
 * A door whose swing started since the last tick: closed -> opening
 * plays the open sound, open -> closing the close sound, at the door.
 * Dungeons use DFU's SetDungeonDoorSounds, other spaces the normal
 * (interior) door sounds.
 */
static void
update_doors(LfSoundEvents *self)
{
	LfActionSystem *actions;
	gboolean dungeon;
	guint i;

	actions = lf_session_get_action_system(self->session);
	if (actions == NULL)
		return;
	collect_doors(self, lf_action_system_get_scene(actions));
	if (self->doors->len == 0)
		return;

	dungeon = lf_world_get_space(lf_session_get_world(self->session)) == LF_SPACE_DUNGEON;

	for (i = 0; i < self->doors->len; i++) {
		DoorState *state;
		gboolean moving;

		state = &g_array_index(self->doors, DoorState, i);
		moving = lf_action_system_is_moving(actions, state->door);

		if (moving && !state->moving) {
			gfloat position[3];
			gint clip;

			lf_scene_object_get_position(state->door, position);
			if (state->open)
				clip = dungeon ? LF_SOUND_CLIP_DUNGEON_DOOR_CLOSE : LF_SOUND_CLIP_NORMAL_DOOR_CLOSE;
			else
				clip = dungeon ? LF_SOUND_CLIP_DUNGEON_DOOR_OPEN : LF_SOUND_CLIP_NORMAL_DOOR_OPEN;
			request(self, clip, position, 1.0f);
		}

		state->moving = moving;
		if (!moving)
			state->open = lf_action_system_is_open(actions, state->door);
	}
}

/* ---------------------------------------------------------------- */
/* monsters (EnemySounds)                                             */
/* ---------------------------------------------------------------- */

static void
start_waiting(
	LfSoundEvents *self,
	AttractState  *state
){
	state->wait = (gfloat)rand_range(self, LF_SOUND_EVENTS_ATTRACT_MIN_DELAY,
	                                 LF_SOUND_EVENTS_ATTRACT_MAX_DELAY + 1);
	state->counter = 0.0f;
}

/* IgnoreHumanSounds: class enemies are mute, except the city watch */
static gboolean
has_attract_sounds(gint id)
{
	if ((id & 128) != 0 && id != CITY_WATCH_MOBILE_ID)
		return FALSE;
	return TRUE;
}

/*
 * attract_volume:
 * SetVolumeScale: full volume unless the collision world (static
 * geometry and closed doors) blocks the line from the enemy to the
 * player's eyes.
 */
static gfloat
attract_volume(
	LfSoundEvents *self,
	const gfloat  *source,
	const gfloat  *ears
){
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat direction[3];
	gfloat length;

	collision = lf_world_get_collision(lf_session_get_world(self->session));
	if (collision == NULL)
		return 1.0f;

	direction[0] = ears[0] - source[0];
	direction[1] = ears[1] - source[1];
	direction[2] = ears[2] - source[2];
	length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] +
	               direction[2] * direction[2]);
	if (length < 1e-3f)
		return 1.0f;
	direction[0] /= length;
	direction[1] /= length;
	direction[2] /= length;

	if (lf_collision_world_raycast(collision, source, direction, length, &hit) &&
	    hit.distance < length - 0.05f)
		return LF_SOUND_EVENTS_MUFFLED_VOLUME;
	return 1.0f;
}

/* lf_sound_events_attract_begin: every timer unseen until stepped */
void
lf_sound_events_attract_begin(LfSoundEvents *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SOUND_EVENTS(self));

	g_hash_table_iter_init(&iter, self->attract);
	while (g_hash_table_iter_next(&iter, NULL, &value))
		((AttractState *)value)->seen = FALSE;
}

/*
 * lf_sound_events_attract_step:
 * One living enemy for one tick.  Its timer runs even out of range (so
 * the player hears it the moment it comes near); when it expires within
 * LF_SOUND_EVENTS_ATTRACT_RADIUS of @ears the enemy barks (80 %) or
 * makes its move sound (20 %), muffled when geometry is in between, and
 * the timer restarts.  Returns the clip requested, or
 * LF_SOUND_CLIP_NONE.
 */
gint
lf_sound_events_attract_step(
	LfSoundEvents *self,
	guint64        load_id,
	gint           mobile_id,
	gint           move_sound,
	gint           bark_sound,
	const gfloat  *source,
	const gfloat  *ears,
	gfloat         delta
){
	AttractState *state;
	gfloat dx;
	gfloat dy;
	gfloat dz;
	gint clip;

	g_return_val_if_fail(LF_IS_SOUND_EVENTS(self), LF_SOUND_CLIP_NONE);
	g_return_val_if_fail(source != NULL && ears != NULL, LF_SOUND_CLIP_NONE);

	state = (AttractState *)g_hash_table_lookup(self->attract, &load_id);
	if (state == NULL) {
		guint64 *key;

		key = g_new(guint64, 1);
		*key = load_id;
		state = g_new0(AttractState, 1);
		start_waiting(self, state);
		g_hash_table_insert(self->attract, key, state);
	}
	state->seen = TRUE;
	state->counter += MAX(delta, 0.0f);

	dx = ears[0] - source[0];
	dy = ears[1] - source[1];
	dz = ears[2] - source[2];
	if (state->counter <= state->wait ||
	    dx * dx + dy * dy + dz * dz >= LF_SOUND_EVENTS_ATTRACT_RADIUS * LF_SOUND_EVENTS_ATTRACT_RADIUS)
		return LF_SOUND_CLIP_NONE;

	start_waiting(self, state);
	if (!has_attract_sounds(mobile_id))
		return LF_SOUND_CLIP_NONE;

	/* Random.value > 0.8: move, otherwise bark */
	clip = rand_range(self, 0, 100) >= 80 ? move_sound : bark_sound;
	if (clip < 0)
		return LF_SOUND_CLIP_NONE;
	request(self, clip, source, attract_volume(self, source, ears));
	return clip;
}

/* lf_sound_events_attract_end: forget enemies that died or left */
void
lf_sound_events_attract_end(LfSoundEvents *self)
{
	GHashTableIter iter;
	gpointer value;

	g_return_if_fail(LF_IS_SOUND_EVENTS(self));

	g_hash_table_iter_init(&iter, self->attract);
	while (g_hash_table_iter_next(&iter, NULL, &value)) {
		if (!((AttractState *)value)->seen)
			g_hash_table_iter_remove(&iter);
	}
}

guint
lf_sound_events_attract_get_count(LfSoundEvents *self)
{
	g_return_val_if_fail(LF_IS_SOUND_EVENTS(self), 0);

	return g_hash_table_size(self->attract);
}

/* update_monsters: every living enemy of the entity manager */
static void
update_monsters(
	LfSoundEvents *self,
	gfloat         delta
){
	LfEntityManager *entities;
	LfPlayerMotor *motor;
	gfloat ears[3];
	guint count;
	guint i;

	entities = lf_session_get_entities(self->session);
	motor = lf_session_get_player_motor(self->session);
	if (entities == NULL || motor == NULL) {
		g_hash_table_remove_all(self->attract);
		return;
	}
	lf_player_motor_get_eye_position(motor, ears);

	lf_sound_events_attract_begin(self);
	count = lf_entity_manager_get_count(entities);
	for (i = 0; i < count; i++) {
		LfEntity *entity;
		const LfMobileEnemy *definition;
		gfloat feet[3];
		gfloat source[3];

		entity = lf_entity_manager_get_entity(entities, i);
		if (entity == NULL || !LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
			continue;
		definition = lf_enemy_get_definition(LF_ENEMY(entity));
		if (definition == NULL)
			continue;

		lf_entity_get_position(entity, feet);
		source[0] = feet[0];
		source[1] = feet[1] + ENEMY_SOUND_HEIGHT;
		source[2] = feet[2];
		lf_sound_events_attract_step(self, lf_entity_get_load_id(entity),
		                             lf_enemy_get_mobile_id(LF_ENEMY(entity)),
		                             definition->move_sound, definition->bark_sound,
		                             source, ears, delta);
	}
	lf_sound_events_attract_end(self);
}

/* ---------------------------------------------------------------- */
/* hooks                                                              */
/* ---------------------------------------------------------------- */

/* every tick, after the simulation: player, footsteps, doors, monsters */
static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;
	gdouble delta;

	self = LF_SOUND_EVENTS(user_data);
	if (self->session == NULL)
		return FALSE;

	delta = lf_hook_event_get_double(event, "delta", 0.0);
	track_player(self);
	update_footsteps(self);
	update_doors(self);
	update_monsters(self, (gfloat)MAX(delta, 0.0));
	return FALSE;
}

/*
 * on_action_triggered:
 * DaggerfallAction.Play: a record with a sound id plays it at the
 * object (the id is mapped to a clip as DaggerfallAudioSource.SetSound
 * (uint) does; ids without a clip, such as text indices, stay silent).
 */
static gboolean
on_action_triggered(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;
	gfloat position[3];
	gint64 id;
	gint clip;

	self = LF_SOUND_EVENTS(user_data);
	if (self->session == NULL || self->library == NULL)
		return FALSE;

	id = lf_hook_event_get_int(event, "index", 0);
	if (id <= 0 || id > (gint64)G_MAXUINT32)
		return FALSE;
	clip = lf_sound_library_get_clip_for_id(self->library, (guint32)id);
	if (clip < 0)
		return FALSE;

	position[0] = (gfloat)lf_hook_event_get_double(event, "x", 0.0);
	position[1] = (gfloat)lf_hook_event_get_double(event, "y", 0.0);
	position[2] = (gfloat)lf_hook_event_get_double(event, "z", 0.0);
	request(self, clip, position, 1.0f);
	return FALSE;
}

/* a new space: no footstep for the arrival, new doors and enemies */
static gboolean
on_space_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;

	(void)event;
	self = LF_SOUND_EVENTS(user_data);
	self->have_last = FALSE;
	self->distance = 0.0f;
	self->ignore_landing = TRUE;
	reset_doors(self);
	g_hash_table_remove_all(self->attract);
	return FALSE;
}

/* the climate of the map pixel (snowy footsteps) */
static gboolean
on_map_pixel_changed(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;

	self = LF_SOUND_EVENTS(user_data);
	self->climate = (gint)lf_hook_event_get_int(event, "climate", -1);
	return FALSE;
}

/* gold pieces taken: the coin jingle */
static gboolean
on_item_picked_up(
	LfHookEvent *event,
	gpointer     user_data
){
	LfSoundEvents *self;

	self = LF_SOUND_EVENTS(user_data);
	if (g_strcmp0(lf_hook_event_get_string(event, "group"), "currency") == 0 &&
	    lf_hook_event_get_int(event, "group-index", -1) == 0)
		request(self, LF_SOUND_CLIP_GOLD_PIECES, NULL, 1.0f);
	return FALSE;
}

/* PlayerEntity level up: the fanfare */
static gboolean
on_level_up(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	request(LF_SOUND_EVENTS(user_data), LF_SOUND_CLIP_ARENA_FANFARE_LEVEL_UP, NULL, 1.0f);
	return FALSE;
}

static void
connect_hook(
	LfSoundEvents *self,
	LfHookPoint    point,
	LfHookFunc     func
){
	guint id;

	/* late: gameplay handlers have run (and may have changed things) */
	id = lf_hook_bus_connect_full(self->hooks, point, SOUND_EVENTS_OWNER, func, self, NULL,
	                              LF_HOOK_PRIORITY_LATE);
	g_array_append_val(self->handler_ids, id);
}

/* ---------------------------------------------------------------- */
/* GObject                                                            */
/* ---------------------------------------------------------------- */

static void
lf_sound_events_dispose(GObject *object)
{
	LfSoundEvents *self;
	guint i;

	self = LF_SOUND_EVENTS(object);

	if (self->hooks != NULL) {
		for (i = 0; i < self->handler_ids->len; i++)
			lf_hook_bus_disconnect(self->hooks, g_array_index(self->handler_ids, guint, i));
		g_array_set_size(self->handler_ids, 0);
	}
	release_player(self);
	reset_doors(self);
	g_clear_object(&self->hooks);
	g_clear_object(&self->library);
	g_clear_weak_pointer(&self->session);
	G_OBJECT_CLASS(lf_sound_events_parent_class)->dispose(object);
}

static void
lf_sound_events_finalize(GObject *object)
{
	LfSoundEvents *self;

	self = LF_SOUND_EVENTS(object);
	g_array_unref(self->handler_ids);
	g_array_unref(self->doors);
	g_hash_table_unref(self->attract);
	g_rand_free(self->rand);
	G_OBJECT_CLASS(lf_sound_events_parent_class)->finalize(object);
}

static void
lf_sound_events_class_init(LfSoundEventsClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_sound_events_dispose;
	object_class->finalize = lf_sound_events_finalize;
}

static void
lf_sound_events_init(LfSoundEvents *self)
{
	self->handler_ids = g_array_new(FALSE, FALSE, sizeof(guint));
	self->doors = g_array_new(FALSE, FALSE, sizeof(DoorState));
	self->attract = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, g_free);
	self->climate = -1;
	self->ignore_landing = TRUE;
}

/*
 * lf_sound_events_new:
 * Connects to the session's hook bus; the player's damaged signal is
 * picked up on the first tick (and followed when the player changes).
 */
LfSoundEvents *
lf_sound_events_new(
	LfSession      *session,
	LfSoundLibrary *library
){
	LfSoundEvents *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	g_return_val_if_fail(library == NULL || LF_IS_SOUND_LIBRARY(library), NULL);

	self = (LfSoundEvents *)g_object_new(LF_TYPE_SOUND_EVENTS, NULL);
	g_set_weak_pointer(&self->session, session);
	if (library != NULL)
		self->library = (LfSoundLibrary *)g_object_ref(library);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	self->rand = g_rand_new_with_seed(lf_session_get_seed(session) ^ SOUND_SEED_SALT);

	connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update);
	connect_hook(self, LF_HOOK_ACTION_TRIGGERED, on_action_triggered);
	connect_hook(self, LF_HOOK_PLAYER_LANDED, on_player_landed);
	connect_hook(self, LF_HOOK_SPACE_CHANGED, on_space_changed);
	connect_hook(self, LF_HOOK_MAP_PIXEL_CHANGED, on_map_pixel_changed);
	connect_hook(self, LF_HOOK_ITEM_PICKED_UP, on_item_picked_up);
	connect_hook(self, LF_HOOK_LEVEL_UP, on_level_up);

	/* M14 (U14.6): the immersive footsteps and the sound beds find their
	 * replacement clips and loops in the same library */
	if (library != NULL) {
		lf_footsteps_set_library(lf_footsteps_attach(session), library);
		lf_sound_beds_set_library(lf_sound_beds_attach(session), library);
	}

	track_player(self);
	return self;
}

LfSession *
lf_sound_events_get_session(LfSoundEvents *self)
{
	g_return_val_if_fail(LF_IS_SOUND_EVENTS(self), NULL);

	return self->session;
}
