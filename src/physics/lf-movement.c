/*
 * lf-movement.c - the session side of player movement: water, breath,
 * climbing and swimming rules
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Movement lane.  Ports the parts of Daggerfall Unity's PlayerEnterExit
 * (block water, the large splash, the "cannot float" warning),
 * PlayerEntity.FixedUpdate / Update (breath and drowning, per minute
 * climbing and swimming fatigue, the Swimming tally), GuildManager.
 * DeepBreath (the guilds' longer deep breath), ClimbingMotor's
 * and RappelMotor's HUD messages and PlayerFootsteps' water sounds
 * (Daggerfall Unity, Copyright (c) Daggerfall Workshop, MIT License; see
 * docs/licenses.org).
 *
 * The movement attaches itself: hook handlers on the session's bus
 * (pre-update, post-update), signal handlers on its world (space
 * changes, origin shifts) and on its player motor (skills, modes,
 * splashes, footsteps).  The session only creates it; see
 * docs/design/lane-requests/movement.org.
 */

#include "librefall.h"
#include "save/lf-save-migrations-private.h"
#include "physics/lf-physics-private.h"
#include "magic/effects/lf-effects-b-private.h"

#include <math.h>
#include <string.h>

/* PlayerEntity: CarriedWeight * 4 > 250 is too heavy to float */
#define FLOAT_WEIGHT_FACTOR   (4.0)
#define FLOAT_WEIGHT_LIMIT    (250.0)
/* FormulaHelper.CalculateClimbingChance: the Khajiit's +30 */
#define KHAJIIT_CLIMB_BONUS   (30)
/* save section format (the section's own field; LF_SAVE_VERSION_MOVEMENT) */
#define SECTION_VERSION       (2)
/* the configuration key of DFU's AdvancedClimbing option */
#define ADVANCED_CLIMBING_KEY "enhancements-advanced-climbing"
/* M10 (U10.4): the parkour switch and its parts */
#define PARKOUR_KEY           "enhancements-parkour"

static const struct {
	const gchar    *key;
	LfParkourFlags  flag;
} parkour_keys[] = {
	{ "enhancements-parkour-mantle", LF_PARKOUR_MANTLE },
	{ "enhancements-parkour-vault", LF_PARKOUR_VAULT },
	{ "enhancements-parkour-hang", LF_PARKOUR_HANG },
	{ "enhancements-parkour-free-climb", LF_PARKOUR_FREE_CLIMB },
	{ "enhancements-parkour-climb-down", LF_PARKOUR_CLIMB_DOWN },
	{ "enhancements-parkour-leaps", LF_PARKOUR_LEAPS },
	{ "enhancements-parkour-hands", LF_PARKOUR_HANDS },
	{ "enhancements-parkour-air-climb", (LfParkourFlags)LF_PARKOUR_X_AIR_CLIMB },
	{ "enhancements-parkour-cracks", (LfParkourFlags)LF_PARKOUR_X_CRACKS },
	{ "enhancements-parkour-eave-shimmy", (LfParkourFlags)LF_PARKOUR_X_EAVE_SHIMMY },
	{ "enhancements-parkour-wall-run", (LfParkourFlags)LF_PARKOUR_X_WALL_RUN }
};

struct _LfMovement {
	GObject        parent_instance;

	LfSession     *session;        /* weak (the session owns us) */
	LfHookBus     *hooks;          /* owned */
	LfPlayerMotor *motor;          /* owned */
	LfWorld       *world;          /* owned */
	LfSaveGame    *save;           /* weak: registered section's owner */
	LfWater       *water;          /* owned, shared with the motor */

	guint          pre_hook;
	guint          post_hook;
	gulong         space_handler;
	gulong         shift_handler;
	gulong         skill_handler;
	gulong         mode_handler;
	gulong         splash_handler;
	gulong         step_handler;
	gulong         parkour_handler;   /* M10: parkour-fatigue */
	gboolean       grip_warned;       /* "Your grip is failing." once a hold */

	gdouble        tick_time;      /* seconds towards the next classic tick */
	gint           breath;         /* PlayerEntity.currentBreath */
	gint           breath_tally;   /* PlayerEntity.breathUpdateTally */
	gint64         last_minute;    /* classic minute of the last fatigue loss */
	gboolean       afloat_warned;  /* displayAfloatMessage */
	/* pack-behaviours: the inland water laid around the player */
	gboolean       inland_laid;
	gfloat         inland_centre[3];
	guint          inland_pixels;  /* the overworld's loaded pixels when laid */
	guint          inland_regions; /* the regions laid */
};

G_DEFINE_FINAL_TYPE(LfMovement, lf_movement, G_TYPE_OBJECT)

enum {
	PROP_0,
	PROP_BREATH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lf_movement_dispose(GObject *object)
{
	LfMovement *self;

	self = LF_MOVEMENT(object);
	lf_movement_detach(self);
	g_clear_object(&self->water);

	G_OBJECT_CLASS(lf_movement_parent_class)->dispose(object);
}

static void
lf_movement_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfMovement *self;

	self = LF_MOVEMENT(object);
	switch (prop_id) {
	case PROP_BREATH:
		g_value_set_int(value, self->breath);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		break;
	}
}

static void
lf_movement_class_init(LfMovementClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_movement_dispose;
	object_class->get_property = lf_movement_get_property;

	/**
	 * LfMovement:breath:
	 *
	 * Breath left under water (0 while breathing air); notifies when it
	 * changes, for a breath bar.
	 */
	properties[PROP_BREATH] = g_param_spec_int("breath", NULL, NULL, 0, G_MAXINT, 0,
	                                           G_PARAM_READABLE | G_PARAM_EXPLICIT_NOTIFY |
	                                           G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties(object_class, N_PROPS, properties);
}

static void
lf_movement_init(LfMovement *self)
{
	self->water = lf_water_new();
	self->last_minute = -1;
}

/* --- helpers --- */

static LfPlayer *
current_player(LfMovement *self)
{
	if (self->session == NULL)
		return NULL;
	return lf_session_get_player(self->session);
}

/* the player's effect flags, 0 without effects */
static guint
player_flags(LfPlayer *player)
{
	LfEffectManager *effects;

	if (player == NULL)
		return 0;
	effects = lf_entity_get_effects(LF_ENTITY(player));
	return effects != NULL ? lf_effect_manager_get_flags(effects) : 0;
}

static void
set_breath(
	LfMovement *self,
	gint        breath
){
	breath = MAX(breath, 0);
	if (breath == self->breath)
		return;
	self->breath = breath;
	g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_BREATH]);
}

static void
post(
	LfMovement  *self,
	const gchar *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

static void
play(
	LfMovement *self,
	gint        clip
){
	gfloat feet[3];

	if (self->session == NULL || self->motor == NULL)
		return;
	lf_player_motor_get_position(self->motor, feet);
	lf_session_play_sound(self->session, clip, feet, 1.0f);
}

/* --- abilities (before every tick) --- */

/*
 * lf_movement_sync:
 * The values the motors read from DFU's PlayerEntity: live skills and
 * Luck, the Khajiit climbing bonus, Athleticism and its improved form,
 * and the weight test of LevitateMotor (never in god mode).  The
 * player's effects are bound so Water Walking and the Climbing effect
 * reach the motor even when no movement effect bound them.
 */
void
lf_movement_sync(LfMovement *self)
{
	LfMotorAbilities abilities;
	LfPlayer *player;
	LfEntity *entity;
	LfCareer *career;
	guint flags;

	g_return_if_fail(LF_IS_MOVEMENT(self));

	if (self->motor == NULL)
		return;

	/* the session's dice and the advanced climbing option, when configured */
	if (self->session != NULL) {
		LfConfig *config;

		lf_player_motor_set_random(self->motor, lf_session_get_random(self->session));
		config = lf_session_get_config(self->session);
		if (config != NULL &&
		    g_object_class_find_property(G_OBJECT_GET_CLASS(config), ADVANCED_CLIMBING_KEY) != NULL) {
			gboolean advanced;

			g_object_get(config, ADVANCED_CLIMBING_KEY, &advanced, NULL);
			lf_player_motor_set_advanced_climbing(self->motor, advanced);
		}
		if (config != NULL) {
			gint gate;

			lf_player_motor_set_parkour(self->motor, lf_movement_parkour_flags(config));
			gate = 0;
			g_object_get(config, "enhancements-parkour-climb-gate", &gate, NULL);
			lf_player_motor_set_parkour_gate(self->motor, gate);
		}
		/* gaps (G10): the climbing gate says so when it turns a climb away */
		if (lf_player_motor_take_gate_refusal(self->motor))
			lf_session_post_message(self->session, "You lack the Climbing skill to scale that wall.");
	}

	player = current_player(self);
	if (player == NULL)
		return;
	entity = LF_ENTITY(player);
	flags = player_flags(player);
	if (lf_entity_get_effects(entity) != NULL &&
	    lf_player_motor_get_bound_effects(self->motor) == NULL)
		lf_player_motor_bind_effects(self->motor, lf_entity_get_effects(entity));

	lf_motor_abilities_init(&abilities);
	abilities.running = lf_entity_get_skill(entity, LF_SKILL_RUNNING);
	abilities.jumping = lf_entity_get_skill(entity, LF_SKILL_JUMPING);
	abilities.swimming = lf_entity_get_skill(entity, LF_SKILL_SWIMMING);
	abilities.climbing = lf_entity_get_skill(entity, LF_SKILL_CLIMBING);
	abilities.luck = lf_entity_get_attribute(entity, LF_ATTRIBUTE_LUCK);
	abilities.climbing_bonus = lf_player_get_race(player) == LF_RACE_KHAJIIT ? KHAJIIT_CLIMB_BONUS : 0;
	career = lf_entity_get_career(entity);
	abilities.athleticism = career != NULL && career->athleticism;
	abilities.improved_athleticism = (flags & LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM) != 0;
	abilities.overencumbered = !lf_player_get_god_mode(player) &&
	                           lf_player_get_encumbrance(player) * FLOAT_WEIGHT_FACTOR > FLOAT_WEIGHT_LIMIT;
	lf_player_motor_set_abilities(self->motor, &abilities);
	/* M10: the grip reads the body's Fatigue (god mode never tires) */
	if (lf_player_get_god_mode(player))
		lf_player_motor_set_fatigue(self->motor, 0, 0);
	else
		lf_player_motor_set_fatigue(self->motor, lf_entity_get_fatigue(entity), lf_entity_get_max_fatigue(entity));
}

LfParkourFlags
lf_movement_parkour_flags(LfConfig *config)
{
	LfParkourFlags flags;
	gboolean on;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(config), LF_PARKOUR_NONE);

	if (g_object_class_find_property(G_OBJECT_GET_CLASS(config), PARKOUR_KEY) == NULL)
		return LF_PARKOUR_NONE;
	g_object_get(config, PARKOUR_KEY, &on, NULL);
	if (!on)
		return LF_PARKOUR_NONE;
	flags = LF_PARKOUR_NONE;
	for (i = 0; i < G_N_ELEMENTS(parkour_keys); i++) {
		gboolean part;

		g_object_get(config, parkour_keys[i].key, &part, NULL);
		if (part)
			flags |= parkour_keys[i].flag;
	}
	/* parkour on with every part off still counts as on (the hands only) */
	return flags == LF_PARKOUR_NONE ? LF_PARKOUR_HANDS : flags;
}

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_movement_sync(LF_MOVEMENT(user_data));
	return FALSE;
}

/* --- breath, drowning, fatigue (after every tick) --- */

gint
lf_movement_get_max_breath(LfMovement *self)
{
	LfPlayer *player;

	g_return_val_if_fail(LF_IS_MOVEMENT(self), 0);

	player = current_player(self);
	if (player == NULL)
		return 0;
	/* DaggerfallEntity.MaxBreath */
	return lf_entity_get_attribute(LF_ENTITY(player), LF_ATTRIBUTE_ENDURANCE) / 2;
}

/*
 * deep_breath:
 * GuildManager.DeepBreath: every guild the player belongs to may
 * lengthen the breath taken when the head goes under (Kynareth's
 * temple: (10 + rank) / 10 of it, lf_guild_deep_breath()).
 */
static gint
deep_breath(
	LfMovement *self,
	gint        breath
){
	g_autoptr(GArray) memberships = NULL;
	LfGuildManager *guilds;
	guint i;

	guilds = self->session != NULL ? lf_session_get_guilds(self->session) : NULL;
	if (guilds == NULL)
		return breath;
	memberships = lf_guild_manager_get_memberships(guilds);
	for (i = 0; memberships != NULL && i < memberships->len; i++) {
		LfGuild *guild;

		guild = lf_guild_manager_get_guild(guilds, g_array_index(memberships, gint, i));
		if (guild != NULL)
			breath = lf_guild_deep_breath(guild, breath);
	}
	return breath;
}

/*
 * classic_tick:
 * PlayerEntity.FixedUpdate's breath on a classic tick: a deep breath
 * when the head goes under (with the guilds' DeepBreath bonus), one
 * point lost every 19 ticks (an Argonian keeps it half of the time),
 * drowning at 0.  Air or Water Breathing clears it.
 */
static void
classic_tick(
	LfMovement *self,
	LfPlayer   *player
){
	gboolean submerged;

	submerged = lf_player_motor_get_water_depth(self->motor) == LF_WATER_DEPTH_SUBMERGED &&
	            lf_player_motor_get_mode(self->motor) != LF_MOTOR_MODE_LEVITATE;
	if (!submerged || (player_flags(player) & LF_ENTITY_EFFECT_FLAGS_WATER_BREATHING) != 0) {
		set_breath(self, 0);
		self->breath_tally = 0;
		return;
	}

	if (self->breath == 0)
		set_breath(self, MAX(deep_breath(self, lf_movement_get_max_breath(self)), 1));
	if (self->breath_tally >= LF_MOVEMENT_BREATH_TICKS - 1) {
		gint breath;

		breath = self->breath - 1;
		if (lf_player_get_race(player) == LF_RACE_ARGONIAN && self->session != NULL &&
		    lf_session_random_int_range(self->session, 0, 2) == 1)
			breath++;
		set_breath(self, breath);
		self->breath_tally = 0;
	} else {
		self->breath_tally++;
	}

	if (self->breath <= 0 && !lf_player_get_god_mode(player) &&
	    !lf_entity_is_dead(LF_ENTITY(player))) {
		g_debug("movement: the player drowned");
		lf_entity_set_health(LF_ENTITY(player), 0);
		lf_entity_die(LF_ENTITY(player), NULL);
	}
}

/*
 * per_minute:
 * PlayerEntity.Update's per minute fatigue: climbing and swimming
 * replace the default loss (LfProgression drains the default for every
 * walking state, so only the difference is taken here); a swimmer who
 * fails a Swimming roll (never an Argonian) loses the swimming amount,
 * and every swimming minute tallies Swimming.
 */
static void
per_minute(
	LfMovement *self,
	LfPlayer   *player
){
	LfEntity *entity;
	LfCareer *career;
	LfMotorMode mode;
	gboolean athletic;
	gboolean improved;
	gint extra;

	entity = LF_ENTITY(player);
	mode = lf_player_motor_get_mode(self->motor);
	career = lf_entity_get_career(entity);
	athletic = career != NULL && career->athleticism;
	improved = (player_flags(player) & LF_ENTITY_EFFECT_FLAGS_IMPROVED_ATHLETICISM) != 0;
	extra = 0;

	if (mode == LF_MOTOR_MODE_CLIMB) {
		extra = lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_CLIMBING, athletic, improved) -
		        lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_DEFAULT, athletic, improved);
	} else if (mode == LF_MOTOR_MODE_SWIM) {
		if (lf_player_get_race(player) != LF_RACE_ARGONIAN && self->session != NULL &&
		    !lf_random_success_roll(lf_session_get_random(self->session),
		                            lf_entity_get_skill(entity, LF_SKILL_SWIMMING)))
			extra = lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_SWIMMING, athletic, improved) -
			        lf_formulas_fatigue_loss(LF_FORMULAS_FATIGUE_LOSS_DEFAULT, athletic, improved);
		lf_player_tally_skill(player, LF_SKILL_SWIMMING, 1);
	}
	if (extra > 0 && !lf_player_get_god_mode(player))
		lf_entity_set_fatigue(entity, lf_entity_get_fatigue(entity) - extra);
}

/* PlayerEnterExit: "cannot float" once while swimming overencumbered */
static void
afloat_warning(
	LfMovement *self,
	LfPlayer   *player
){
	LfMotorAbilities abilities;
	gboolean sinking;

	lf_player_motor_get_abilities(self->motor, &abilities);
	sinking = abilities.overencumbered && lf_player_motor_get_mode(self->motor) == LF_MOTOR_MODE_SWIM &&
	          (player_flags(player) & LF_ENTITY_EFFECT_FLAGS_WATER_WALKING) == 0;
	if (sinking && !self->afloat_warned) {
		post(self, "You are carrying too much to stay afloat.");
		self->afloat_warned = TRUE;
	} else if (!sinking) {
		self->afloat_warned = FALSE;
	}
}

void
lf_movement_update(
	LfMovement *self,
	gdouble     delta
){
	LfPlayer *player;
	LfRest *rest;
	LfWorldTime *clock;

	g_return_if_fail(LF_IS_MOVEMENT(self));

	player = current_player(self);
	if (player == NULL || self->motor == NULL || lf_entity_is_dead(LF_ENTITY(player)))
		return;
	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	/* classic ticks (GameManager.ClassicUpdate) */
	self->tick_time += delta;
	while (self->tick_time >= (gdouble)LF_PLAYER_MOTOR_CLASSIC_TICK) {
		self->tick_time -= (gdouble)LF_PLAYER_MOTOR_CLASSIC_TICK;
		classic_tick(self, player);
		if (lf_entity_is_dead(LF_ENTITY(player)))
			return;
	}

	/* per game minute, not while resting */
	rest = self->session != NULL ? lf_session_get_rest(self->session) : NULL;
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock != NULL) {
		gint64 minute;

		minute = (gint64)lf_world_time_to_classic(clock);
		if (self->last_minute < 0 || minute < self->last_minute) {
			self->last_minute = minute;
		} else if (minute != self->last_minute) {
			self->last_minute = minute;
			if (rest == NULL || !lf_rest_is_resting(rest))
				per_minute(self, player);
		}
	}

	afloat_warning(self, player);

	/* M10: the grip is failing (once a hold) */
	{
		LfParkourState pk;

		pk = lf_player_motor_get_parkour_state(self->motor);
		if (pk == LF_PARKOUR_STATE_HANG || pk == LF_PARKOUR_STATE_CLIMB) {
			if (!self->grip_warned && lf_player_motor_get_grip(self->motor) < LF_PARKOUR_GRIP_LOW) {
				post(self, "Your grip is failing.");
				self->grip_warned = TRUE;
			}
		} else if (pk == LF_PARKOUR_STATE_NONE) {
			self->grip_warned = FALSE;
		}
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_movement_update(LF_MOVEMENT(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* --- motor signals --- */

static void
on_skill_used(
	LfPlayerMotor *motor,
	gint           skill,
	gpointer       user_data
){
	LfMovement *self;
	LfPlayer *player;

	(void)motor;
	self = LF_MOVEMENT(user_data);
	player = current_player(self);
	if (player != NULL)
		lf_player_tally_skill(player, (LfSkill)skill, 1);
}

/* ClimbingMotor / HangingMotor / RappelMotor HUD texts */
static void
on_mode_changed(
	LfPlayerMotor *motor,
	gint           mode,
	gpointer       user_data
){
	LfMovement *self;

	(void)motor;
	self = LF_MOVEMENT(user_data);
	switch ((LfMotorMode)mode) {
	case LF_MOTOR_MODE_CLIMB:
		post(self, "Climbing mode.");
		break;
	case LF_MOTOR_MODE_HANG:
		post(self, "Hanging mode.");
		break;
	case LF_MOTOR_MODE_RAPPEL:
		post(self, "Rappel mode.");
		break;
	case LF_MOTOR_MODE_GROUND:
	case LF_MOTOR_MODE_SWIM:
	case LF_MOTOR_MODE_LEVITATE:
	case LF_MOTOR_MODE_NOCLIP:
	case LF_MOTOR_MODE_PARKOUR:
	default:
		break;
	}
}

static void
on_splash(
	LfPlayerMotor *motor,
	gpointer       user_data
){
	(void)motor;
	play(LF_MOVEMENT(user_data), LF_SOUND_CLIP_SPLASH_LARGE);
}

/*
 * on_footstep:
 * PlayerFootsteps' water clips: SplashSmall swimming (classic's
 * submerged "footstep", played all the time in water), SplashSmallLow
 * wading.  Dry steps stay with LfSoundEvents.
 */
static void
on_footstep(
	LfPlayerMotor *motor,
	gint           depth,
	gdouble        volume,
	gpointer       user_data
){
	LfMovement *self;
	gfloat feet[3];

	self = LF_MOVEMENT(user_data);
	if (self->session == NULL || depth == LF_WATER_DEPTH_NONE)
		return;
	lf_player_motor_get_position(motor, feet);
	lf_session_play_sound(self->session,
	                      depth == LF_WATER_DEPTH_SHALLOW ? LF_SOUND_CLIP_SPLASH_SMALL_LOW
	                                                      : LF_SOUND_CLIP_SPLASH_SMALL,
	                      feet, (gfloat)volume);
}

/* --- water --- */

/*
 * lf_movement_refresh_water:
 * DaggerfallDungeon: the dungeon builder put each block's water level
 * into the collision sink as water-tagged planes, which the world's
 * collision keeps as water rectangles; exteriors and interiors have
 * none (exterior water is the terrain tile,
 * lf_player_motor_set_on_water_tile()).
 */
void
lf_movement_refresh_water(LfMovement *self)
{
	LfCollisionWorld *collision;

	g_return_if_fail(LF_IS_MOVEMENT(self));

	collision = self->world != NULL ? lf_world_get_collision(self->world) : NULL;
	if (collision != NULL)
		lf_collision_world_fill_water(collision, self->water);
	else
		lf_water_clear(self->water);
	if (self->motor != NULL)
		lf_player_motor_set_water(self->motor, self->water);
}

static void
on_space_changed(
	LfWorld  *world,
	gint      space,
	gint      previous,
	gpointer  user_data
){
	LfMovement *self;

	(void)world;
	(void)space;
	(void)previous;
	self = LF_MOVEMENT(user_data);
	lf_movement_refresh_water(self);
	/* a new space starts breathing air (PlayerEnterExit clears its flags) */
	set_breath(self, 0);
	self->breath_tally = 0;
}

/* the collision world moved its static chunks, their water with them */
static void
on_origin_shifted(
	LfWorld  *world,
	gfloat    x,
	gfloat    y,
	gfloat    z,
	gpointer  user_data
){
	(void)world;
	(void)x;
	(void)y;
	(void)z;
	lf_movement_refresh_water(LF_MOVEMENT(user_data));
}

void
lf_movement_lay_inland_water(
	LfMovement  *self,
	LfOverworld *overworld
){
	gfloat feet[3];
	gfloat dx;
	gfloat dz;
	guint loaded;

	g_return_if_fail(LF_IS_MOVEMENT(self));

	/* outside the streamed world: none */
	if (overworld == NULL || self->motor == NULL) {
		if (self->inland_laid) {
			(void)lf_water_remove_level(self->water, LF_WATER_INLAND_LEVEL);
			self->inland_laid = FALSE;
		}
		return;
	}
	lf_player_motor_get_position(self->motor, feet);
	loaded = lf_overworld_get_loaded_count(overworld);
	dx = feet[0] - self->inland_centre[0];
	dz = feet[2] - self->inland_centre[2];
	/* laid again when the player walked away from where it was laid,
	 * pixels streamed, or something cleared it (a space change, a
	 * floating origin shift, the sea's surface) */
	if (self->inland_laid && dx * dx + dz * dz < LF_MOVEMENT_INLAND_STEP * LF_MOVEMENT_INLAND_STEP &&
	    loaded == self->inland_pixels &&
	    lf_water_count_level(self->water, LF_WATER_INLAND_LEVEL) == self->inland_regions)
		return;
	(void)lf_water_remove_level(self->water, LF_WATER_INLAND_LEVEL);
	self->inland_regions = lf_overworld_fill_inland_water(overworld, self->water, feet, LF_MOVEMENT_INLAND_RADIUS,
	                                                      LF_WATER_INLAND_LEVEL);
	self->inland_laid = TRUE;
	self->inland_pixels = loaded;
	memcpy(self->inland_centre, feet, sizeof(feet));
	if (self->motor != NULL)
		lf_player_motor_set_water(self->motor, self->water);
}

LfWater *
lf_movement_get_water(LfMovement *self)
{
	g_return_val_if_fail(LF_IS_MOVEMENT(self), NULL);

	return self->water;
}

gint
lf_movement_get_breath(LfMovement *self)
{
	g_return_val_if_fail(LF_IS_MOVEMENT(self), 0);

	return self->breath;
}

void
lf_movement_set_breath(
	LfMovement *self,
	gint        breath
){
	g_return_if_fail(LF_IS_MOVEMENT(self));

	set_breath(self, CLAMP(breath, 0, MAX(lf_movement_get_max_breath(self), 0)));
}

/* M10: parkour spends the player's Fatigue */
static void
on_parkour_fatigue(
	LfPlayerMotor *motor,
	gint           amount,
	gpointer       user_data
){
	LfMovement *self;
	LfPlayer *player;
	LfEntity *entity;

	(void)motor;
	self = LF_MOVEMENT(user_data);
	player = current_player(self);
	if (player == NULL || amount <= 0 || lf_player_get_god_mode(player))
		return;
	entity = LF_ENTITY(player);
	lf_entity_set_fatigue(entity, MAX(0, lf_entity_get_fatigue(entity) - amount));
}

/* --- save section --- */

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	LfMovement *self;
	GVariantBuilder builder;
	g_autoptr(GVariant) motor = NULL;

	self = LF_MOVEMENT(user_data);
	if (self->motor == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "movement: no player motor");
		return NULL;
	}
	/* RappelMotor's prevent-save condition */
	if (!lf_player_motor_can_save(self->motor)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "cannot save while rappelling");
		return NULL;
	}
	motor = lf_player_motor_save_state(self->motor);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "version", g_variant_new_int32(SECTION_VERSION));
	g_variant_builder_add(&builder, "{sv}", "motor", motor);
	g_variant_builder_add(&builder, "{sv}", "breath", g_variant_new_int32(self->breath));
	g_variant_builder_add(&builder, "{sv}", "breath-tally", g_variant_new_int32(self->breath_tally));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	LfMovement *self;
	g_autoptr(GVariant) motor = NULL;
	gint32 version;
	gint32 breath;
	gint32 tally;

	self = LF_MOVEMENT(user_data);
	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) ||
	    !g_variant_lookup(state, "version", "i", &version) || version != SECTION_VERSION ||
	    !g_variant_lookup(state, "breath", "i", &breath) ||
	    !g_variant_lookup(state, "breath-tally", "i", &tally) ||
	    breath < 0 || tally < 0 || tally >= LF_MOVEMENT_BREATH_TICKS) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "movement section: bad fields");
		return FALSE;
	}
	motor = g_variant_lookup_value(state, "motor", G_VARIANT_TYPE_VARDICT);
	if (motor == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "movement section: no motor state");
		return FALSE;
	}
	if (self->motor != NULL && !lf_player_motor_restore_state(self->motor, motor, error))
		return FALSE;
	self->breath_tally = tally;
	set_breath(self, breath);
	return TRUE;
}

gboolean
lf_movement_register_save_section(
	LfMovement *self,
	LfSaveGame *save
){
	g_return_val_if_fail(LF_IS_MOVEMENT(self), FALSE);
	g_return_val_if_fail(LF_IS_SAVE_GAME(save), FALSE);

	if (!lf_save_game_register_section(save, LF_MOVEMENT_SAVE_SECTION, LF_SAVE_VERSION_MOVEMENT,
	                                   section_save, section_load, self, NULL))
		return FALSE;
	g_set_weak_pointer(&self->save, save);
	return TRUE;
}

/* --- life cycle --- */

LfMovement *
lf_movement_new(LfSession *session)
{
	LfMovement *self;
	LfSaveGame *save;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = (LfMovement *)g_object_new(LF_TYPE_MOVEMENT, NULL);
	g_set_weak_pointer(&self->session, session);
	self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
	self->pre_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_PRE_UPDATE, LF_MOVEMENT_HOOK_OWNER,
	                                          on_pre_update, self, NULL, 0);
	self->post_hook = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, LF_MOVEMENT_HOOK_OWNER,
	                                           on_post_update, self, NULL, 0);

	if (lf_session_get_world(session) != NULL) {
		self->world = (LfWorld *)g_object_ref(lf_session_get_world(session));
		self->space_handler = g_signal_connect(self->world, "space-changed",
		                                       G_CALLBACK(on_space_changed), self);
		self->shift_handler = g_signal_connect(self->world, "origin-shifted",
		                                       G_CALLBACK(on_origin_shifted), self);
	}
	if (lf_session_get_player_motor(session) != NULL) {
		self->motor = (LfPlayerMotor *)g_object_ref(lf_session_get_player_motor(session));
		self->skill_handler = g_signal_connect(self->motor, "skill-used",
		                                       G_CALLBACK(on_skill_used), self);
		self->mode_handler = g_signal_connect(self->motor, "mode-changed",
		                                      G_CALLBACK(on_mode_changed), self);
		self->splash_handler = g_signal_connect(self->motor, "splash", G_CALLBACK(on_splash), self);
		self->step_handler = g_signal_connect(self->motor, "footstep", G_CALLBACK(on_footstep), self);
		self->parkour_handler = g_signal_connect(self->motor, "parkour-fatigue",
		                                         G_CALLBACK(on_parkour_fatigue), self);
	}

	save = lf_session_get_save_game(session);
	if (save != NULL && !lf_movement_register_save_section(self, save))
		g_warning("movement: the save section '%s' is taken", LF_MOVEMENT_SAVE_SECTION);

	lf_movement_refresh_water(self);
	lf_movement_sync(self);
	return self;
}

LfMovement *
lf_movement_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	/* the session owns the movement since the M7 contract */
	return lf_session_get_movement(session);
}

void
lf_movement_detach(LfMovement *self)
{
	g_return_if_fail(LF_IS_MOVEMENT(self));

	if (self->hooks != NULL) {
		if (self->pre_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->pre_hook);
		if (self->post_hook != 0)
			lf_hook_bus_disconnect(self->hooks, self->post_hook);
		self->pre_hook = 0;
		self->post_hook = 0;
		g_clear_object(&self->hooks);
	}
	if (self->world != NULL) {
		g_clear_signal_handler(&self->space_handler, self->world);
		g_clear_signal_handler(&self->shift_handler, self->world);
		g_clear_object(&self->world);
	}
	if (self->motor != NULL) {
		g_clear_signal_handler(&self->skill_handler, self->motor);
		g_clear_signal_handler(&self->mode_handler, self->motor);
		g_clear_signal_handler(&self->splash_handler, self->motor);
		g_clear_signal_handler(&self->step_handler, self->motor);
		g_clear_signal_handler(&self->parkour_handler, self->motor);
		if (lf_player_motor_get_water(self->motor) == self->water)
			lf_player_motor_set_water(self->motor, NULL);
		g_clear_object(&self->motor);
	}
	if (self->save != NULL) {
		lf_save_game_unregister_section(self->save, LF_MOVEMENT_SAVE_SECTION);
		g_clear_weak_pointer(&self->save);
	}
	g_clear_weak_pointer(&self->session);
}
