/*
 * lf-survival.h - hunger, thirst, sleep, wetness and the felt temperature (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Survival, re-derived from the documented behaviour of a Daggerfall
 * Unity mod (Climates & Calories; no code or text of it): a felt
 * temperature from the climate, the month, the hour, the weather, the
 * space, the altitude, the clothes worn, wetness, resistances and fires
 * near; hunger, thirst, sleep debt and wetness with stages, attribute
 * penalties and messages at the stages and hurts at the extremes; the
 * survival pack (rations, water and waterskins, a bedroll or a tent,
 * firewood and tinder, sleeping draughts); camping in the wilderness,
 * campfires and the world's braziers as fires; the regional tavern
 * menus; the warning before resting poisoned or diseased.  Off by
 * default (survival.enabled).  See docs/survival/survival.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_SURVIVAL_H
#define LF_SURVIVAL_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-weather.h"
#include "physics/lf-motor-types.h"

G_BEGIN_DECLS

/**
 * LF_SURVIVAL_SAVE_SECTION:
 *
 * The save section of the survival state (version 1).
 */
#define LF_SURVIVAL_SAVE_SECTION "survival"

/**
 * LF_SURVIVAL_MAX_FIRES:
 *
 * Most campfires burning at once; lighting another lets the oldest go out.
 */
#define LF_SURVIVAL_MAX_FIRES (8)

/**
 * LfSurvivalNeed:
 * @LF_SURVIVAL_NEED_HUNGER: minutes since the last meal answered (0 fed)
 * @LF_SURVIVAL_NEED_THIRST: thirst, 0 .. survival table's thirst-max
 * @LF_SURVIVAL_NEED_SLEEP: sleep debt in hours
 * @LF_SURVIVAL_NEED_WETNESS: wetness, 0 .. survival table's wet-max
 * @LF_SURVIVAL_NEED_TEMPERATURE: the felt temperature in degrees (0 is
 *   comfortable; the bands are at +-10, +-30 and +-50)
 *
 * The needs survival tracks.  The nicks ("hunger", "thirst", "sleep",
 * "wetness", "temperature") are the names scripts and the
 * survival-threshold hook use.
 */
typedef enum {
	LF_SURVIVAL_NEED_HUNGER,
	LF_SURVIVAL_NEED_THIRST,
	LF_SURVIVAL_NEED_SLEEP,
	LF_SURVIVAL_NEED_WETNESS,
	LF_SURVIVAL_NEED_TEMPERATURE
} LfSurvivalNeed;

GType
lf_survival_need_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SURVIVAL_NEED (lf_survival_need_get_type())

/**
 * LF_SURVIVAL_NEED_COUNT:
 *
 * Number of #LfSurvivalNeed values.
 */
#define LF_SURVIVAL_NEED_COUNT (5)

/**
 * LfSurvivalRestKind:
 * @LF_SURVIVAL_REST_NONE: not asleep (awake, or loitering)
 * @LF_SURVIVAL_REST_BED: a bed: a rented room, a house, a guild hall
 * @LF_SURVIVAL_REST_CAMP: a camp pitched with a bedroll or a tent
 * @LF_SURVIVAL_REST_FIRE: by a fire, without camp gear
 * @LF_SURVIVAL_REST_ROUGH: on the ground: pays little, never below the
 *   table's rough-floor
 *
 * How the player sleeps; what an hour of rest pays back of the sleep
 * debt.  Nicks: "none", "bed", "camp", "fire", "rough".
 */
typedef enum {
	LF_SURVIVAL_REST_NONE,
	LF_SURVIVAL_REST_BED,
	LF_SURVIVAL_REST_CAMP,
	LF_SURVIVAL_REST_FIRE,
	LF_SURVIVAL_REST_ROUGH
} LfSurvivalRestKind;

GType
lf_survival_rest_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SURVIVAL_REST_KIND (lf_survival_rest_kind_get_type())

/**
 * LfSurvivalEnv:
 * @climate: the CLIMATE.PAK value of the player's pixel (223 .. 232;
 *   anything else counts as the woodlands)
 * @region: the region (MAPNAMES index), -1 unknown
 * @month: the month, 0 .. 11
 * @hour: the hour of the day with its fraction, 0 .. 24
 * @weather: the weather
 * @space: where the player is (exterior, a building, a dungeon)
 * @altitude: the feet's height in metres (exterior only)
 * @water: how deep the player stands in water
 * @warmth: the warmth of what the player wears (lf_survival_get_worn_warmth())
 * @fire: the warmth of fires within reach (lf_survival_get_heat_at())
 * @frost_resist: frost resistance in per cent (0 .. 100)
 * @fire_resist: fire resistance in per cent (0 .. 100)
 * @sheltered: under a tent: rain and snow do not wet
 *
 * Where the player is, as survival reads it.  With a session survival
 * fills one every game minute (lf_survival_sample_env()); tests and
 * scripts hand their own to lf_survival_advance().
 */
typedef struct {
	gint           climate;
	gint           region;
	guint          month;
	gdouble        hour;
	LfWeatherType  weather;
	LfSpace        space;
	gdouble        altitude;
	LfWaterDepth   water;
	gdouble        warmth;
	gdouble        fire;
	gint           frost_resist;
	gint           fire_resist;
	gboolean       sheltered;
} LfSurvivalEnv;

GType
lf_survival_env_get_type(void) G_GNUC_CONST;
#define LF_TYPE_SURVIVAL_ENV (lf_survival_env_get_type())

/**
 * lf_survival_env_init:
 * @env: (out caller-allocates): an environment
 *
 * A mild default: the woodlands, Midyear at noon, sunny, outside, dry
 * ground, nothing worn, no fire, no resistances.
 */
void
lf_survival_env_init(LfSurvivalEnv *env);

/**
 * lf_survival_env_copy:
 * @env: an environment
 *
 * Returns: (transfer full): a copy
 */
LfSurvivalEnv *
lf_survival_env_copy(const LfSurvivalEnv *env);

/**
 * lf_survival_env_free:
 * @env: (nullable): an environment from lf_survival_env_copy()
 */
void
lf_survival_env_free(LfSurvivalEnv *env);

#define LF_TYPE_SURVIVAL (lf_survival_get_type())
G_DECLARE_FINAL_TYPE(LfSurvival, lf_survival, LF, SURVIVAL, GObject)

/**
 * LfSurvival:
 *
 * The survival state of a session (lf_survival_get_for_session()), or a
 * free-standing one for tests and tools (lf_survival_new()).  Every
 * number comes from the built-in tables data/tables/survival.yaml and
 * data/tables/tavern-menus.yaml.
 *
 * Signals: #LfSurvival::changed (the state changed), #LfSurvival::threshold
 * (a need entered another stage; the session's hook bus also gets
 * %LF_HOOK_SURVIVAL_THRESHOLD).
 */

/**
 * LfSurvival::changed:
 * @survival: the #LfSurvival
 *
 * The needs, the pack or the fires changed.
 */

/**
 * LfSurvival::threshold:
 * @survival: the #LfSurvival
 * @need: the #LfSurvivalNeed
 * @stage: the new stage
 * @previous: the stage before
 *
 * A need crossed into another stage.
 */

/**
 * lf_survival_new:
 * @error: return location for a #GError
 *
 * A survival state on the built-in tables, without a session: enabled,
 * fed, watered, rested, dry and comfortable, with an empty pack.
 *
 * Returns: (transfer full) (nullable): the state, or %NULL with
 *   %LF_ERROR_INVALID_DATA when the built-in tables are broken
 */
LfSurvival *
lf_survival_new(GError **error);

/**
 * lf_survival_new_from_tables:
 * @survival: the `data` node of a survival table
 * @menus: the `data` node of a tavern menus table
 * @error: return location for a #GError
 *
 * As lf_survival_new() with other tables (mods, tests).  The tables are
 * checked whole first: a bad record refuses them both, naming it.
 *
 * Returns: (transfer full) (nullable): the state, or %NULL with
 *   %LF_ERROR_INVALID_DATA
 */
LfSurvival *
lf_survival_new_from_tables(
	GVariant  *survival,
	GVariant  *menus,
	GError   **error
);

/**
 * lf_survival_attach:
 * @session: a session
 *
 * The session's survival (created once): the minute clock on the
 * session's pre-update, the penalties on every magic round, the save
 * section "survival" (version 1), the rest hooks, the new game's pack.
 *
 * Returns: (transfer none) (nullable): the session's survival
 */
LfSurvival *
lf_survival_attach(LfSession *session);

/**
 * lf_survival_get_for_session:
 * @session: a session
 *
 * Returns: (transfer none) (nullable): the session's survival, %NULL
 *   before lf_survival_attach()
 */
LfSurvival *
lf_survival_get_for_session(LfSession *session);

/**
 * lf_survival_is_enabled:
 * @self: an #LfSurvival
 *
 * Returns: survival.enabled for a session's survival, otherwise the
 *   value lf_survival_set_enabled() gave (%TRUE at first)
 */
gboolean
lf_survival_is_enabled(LfSurvival *self);

/**
 * lf_survival_set_enabled:
 * @self: an #LfSurvival
 * @enabled: whether survival runs
 *
 * Sets survival.enabled (or the free-standing switch).
 */
void
lf_survival_set_enabled(
	LfSurvival *self,
	gboolean    enabled
);

/**
 * lf_survival_set_player:
 * @self: an #LfSurvival
 * @player: (nullable): the entity the needs belong to
 *
 * Without a session: the entity whose attributes, fatigue and health
 * the penalties and hurts touch (none at first).
 */
void
lf_survival_set_player(
	LfSurvival *self,
	LfEntity   *player
);

/* --- the felt temperature --- */

/**
 * lf_survival_get_natural_temperature:
 * @self: an #LfSurvival
 * @env: where the player is
 *
 * The world's own reading: the climate's base, the month, the hour (by
 * the climate's swing), the weather outside; under a roof scaled toward
 * comfort, underground a dungeon's own chill; colder with altitude.
 *
 * Returns: degrees
 */
gdouble
lf_survival_get_natural_temperature(
	LfSurvival          *self,
	const LfSurvivalEnv *env
);

/**
 * lf_survival_compute_temperature:
 * @self: an #LfSurvival
 * @env: where the player is
 *
 * The felt temperature: the natural reading less the resistances (frost
 * toward warmth, fire toward cool), plus the clothes (half above the
 * table's breathe-above, less the wetness), the fires and a hot meal's
 * warmth, less the wetness's own chill.  Uses the current wetness and
 * meal warmth.
 *
 * Returns: degrees
 */
gdouble
lf_survival_compute_temperature(
	LfSurvival          *self,
	const LfSurvivalEnv *env
);

/**
 * lf_survival_get_worn_warmth:
 * @self: an #LfSurvival
 * @player: an entity
 *
 * The warmth of what @player has equipped: the table's warmth per
 * equipment slot.
 *
 * Returns: degrees of warmth
 */
gdouble
lf_survival_get_worn_warmth(
	LfSurvival *self,
	LfEntity   *player
);

/* --- the needs --- */

/**
 * lf_survival_advance:
 * @self: an #LfSurvival
 * @env: where the player is for these minutes
 * @minutes: game minutes passed
 * @rest: how the player sleeps through them (%LF_SURVIVAL_REST_NONE awake)
 *
 * Runs the needs minute by minute: hunger and thirst grow (slower
 * asleep, thirst faster in heat), sleep debt grows after the table's
 * awake-free-hours and is paid by rest, wetness rises in rain and water
 * and dries, exposure past the comfortable band costs fatigue, the
 * extremes hurt (survival.damage).  Stage changes post a message, emit
 * #LfSurvival::threshold and %LF_HOOK_SURVIVAL_THRESHOLD; with
 * survival.auto-consume the pack's food and water answer hunger and
 * thirst.  Does nothing while survival is off.
 */
void
lf_survival_advance(
	LfSurvival          *self,
	const LfSurvivalEnv *env,
	guint                minutes,
	LfSurvivalRestKind   rest
);

/**
 * lf_survival_get_value:
 * @self: an #LfSurvival
 * @need: a need
 *
 * Returns: the need's value (see #LfSurvivalNeed); the temperature is
 *   the last computed felt temperature
 */
gdouble
lf_survival_get_value(
	LfSurvival     *self,
	LfSurvivalNeed  need
);

/**
 * lf_survival_set_value:
 * @self: an #LfSurvival
 * @need: a need
 * @value: the value, clamped to its range
 *
 * Sets a need (scripts, tests, the console); stage changes are told as
 * by lf_survival_advance().
 */
void
lf_survival_set_value(
	LfSurvival     *self,
	LfSurvivalNeed  need,
	gdouble         value
);

/**
 * lf_survival_get_stage:
 * @self: an #LfSurvival
 * @need: a need
 *
 * The need's stage: hunger 0 sated, 1 peckish, 2 hungry, 3 starving;
 * thirst 0 quenched, 1 thirsty, 2 parched, 3 dehydrated; sleep 0 rested,
 * 1 tired, 2 drowsy, 3 exhausted; wetness 0 dry, 1 damp, 2 wet, 3
 * soaked, 4 drenched; temperature -3 freezing, -2 cold, -1 chilly, 0
 * comfortable, 1 warm, 2 hot, 3 scorching.
 *
 * Returns: the stage
 */
gint
lf_survival_get_stage(
	LfSurvival     *self,
	LfSurvivalNeed  need
);

/**
 * lf_survival_stage_nick:
 * @need: a need
 * @stage: a stage of it (lf_survival_get_stage())
 *
 * Returns: (nullable): the stage's name ("starving", "chilly", ...), %NULL
 *   for a stage the need does not have
 */
const gchar *
lf_survival_stage_nick(
	LfSurvivalNeed need,
	gint           stage
);

/**
 * lf_survival_get_awake_hours:
 * @self: an #LfSurvival
 *
 * Returns: hours since the player last slept
 */
gdouble
lf_survival_get_awake_hours(LfSurvival *self);

/**
 * lf_survival_get_attribute_penalty:
 * @self: an #LfSurvival
 * @attribute: an attribute
 *
 * The sum the current stages take from @attribute (0 while survival is
 * off); a session's survival merges them into the player's live
 * attributes every magic round.
 *
 * Returns: the modifier, 0 or negative
 */
gint
lf_survival_get_attribute_penalty(
	LfSurvival  *self,
	LfAttribute  attribute
);

/**
 * lf_survival_get_status:
 * @self: an #LfSurvival
 *
 * Returns: (transfer full): one line: every need's stage and value
 *   ("hunger peckish 300, thirst quenched 12, ...")
 */
gchar *
lf_survival_get_status(LfSurvival *self);

/* --- eating and drinking --- */

/**
 * lf_survival_eat_food:
 * @self: an #LfSurvival
 * @hunger: minutes of hunger the food answers
 * @thirst: thirst it answers (negative: salty food makes thirsty)
 * @warmth: degrees of warmth for the next three hours (a hot meal), 0 none
 *
 * Eats: hunger and thirst go down (never below nothing), a hot meal
 * warms.  The rules of every food (lf_survival_eat(), the taverns, the
 * professions' meals through lf_survival_eat_bag_food()).
 */
void
lf_survival_eat_food(
	LfSurvival *self,
	gdouble     hunger,
	gdouble     thirst,
	gdouble     warmth
);

/**
 * lf_survival_eat:
 * @self: an #LfSurvival
 * @provision: a food or water provision in the pack ("rations", "water")
 * @error: return location for a #GError
 *
 * Eats or drinks one portion from the pack.  Refuses food while hunger
 * is under half the food's worth ("You are not hungry.") and water at
 * no thirst.
 *
 * Returns: %TRUE when eaten; %FALSE with %LF_ERROR_NOT_FOUND (no such
 *   provision, none in the pack) or %LF_ERROR_NOT_ALLOWED (not food,
 *   not hungry or thirsty, survival off)
 */
gboolean
lf_survival_eat(
	LfSurvival   *self,
	const gchar  *provision,
	GError      **error
);

/**
 * lf_survival_get_bag_food:
 * @self: an #LfSurvival
 * @material: a professions material id ("grilled-fish")
 * @hunger: (out) (optional): minutes of hunger it answers
 * @thirst: (out) (optional): thirst it answers
 *
 * The nutrition of the professions' bag foods (U13.1's materials) from
 * the survival table's bag-foods.
 *
 * Returns: %TRUE for a known food
 */
gboolean
lf_survival_get_bag_food(
	LfSurvival  *self,
	const gchar *material,
	gdouble     *hunger,
	gdouble     *thirst
);

/**
 * lf_survival_eat_bag_food:
 * @self: an #LfSurvival
 * @material: a professions material id
 *
 * What eating one of the professions' bag foods does to the needs
 * (lf_professions_eat() calls it once the units are joined); the bag
 * itself is the caller's.
 *
 * Returns: %TRUE when @material is a known food (and survival is on)
 */
gboolean
lf_survival_eat_bag_food(
	LfSurvival  *self,
	const gchar *material
);

/**
 * lf_survival_drink:
 * @self: an #LfSurvival
 * @error: return location for a #GError
 *
 * Drinks: from a water source within reach (with a session:
 * lf_survival_find_water(); it also fills the waterskins), else a
 * draught from the waterskins.
 *
 * Returns: %TRUE when drunk; %FALSE with %LF_ERROR_NOT_FOUND (no water)
 *   or %LF_ERROR_NOT_ALLOWED (not thirsty, survival off)
 */
gboolean
lf_survival_drink(
	LfSurvival  *self,
	GError     **error
);

/**
 * lf_survival_find_water:
 * @self: an #LfSurvival
 *
 * Whether the player can drink here: standing in water (wading or
 * swimming, rivers and lakes and dungeon water) or within the table's
 * water-radius of a fountain or well flat of the active space.
 *
 * Returns: %TRUE at a water source (always %FALSE without a session)
 */
gboolean
lf_survival_find_water(LfSurvival *self);

/**
 * lf_survival_fill_skins:
 * @self: an #LfSurvival
 *
 * Fills every waterskin in the pack (each holds the skin's capacity of
 * draughts).
 *
 * Returns: the draughts added
 */
gint
lf_survival_fill_skins(LfSurvival *self);

/**
 * lf_survival_use:
 * @self: an #LfSurvival
 * @error: return location for a #GError
 *
 * The survival key: at a water source drinks and fills the skins;
 * otherwise answers the worse of hunger and thirst from the pack.
 *
 * Returns: %TRUE when something was eaten or drunk
 */
gboolean
lf_survival_use(
	LfSurvival  *self,
	GError     **error
);

/* --- the pack --- */

/**
 * lf_survival_get_count:
 * @self: an #LfSurvival
 * @provision: a provision id
 *
 * Returns: how many the pack holds
 */
gint
lf_survival_get_count(
	LfSurvival  *self,
	const gchar *provision
);

/**
 * lf_survival_add:
 * @self: an #LfSurvival
 * @provision: a provision id of the survival table
 * @count: how many (negative takes)
 * @error: return location for a #GError
 *
 * Adds to (or takes from) the pack.  Water never exceeds what the
 * waterskins hold.
 *
 * Returns: the new count, or -1 with %LF_ERROR_NOT_FOUND (unknown
 *   provision) or %LF_ERROR_NOT_ALLOWED (taking more than there is)
 */
gint
lf_survival_add(
	LfSurvival   *self,
	const gchar  *provision,
	gint          count,
	GError      **error
);

/**
 * lf_survival_get_provisions:
 * @self: an #LfSurvival
 *
 * Returns: (transfer full) (array zero-terminated=1): every provision id
 *   of the table, in its order
 */
gchar **
lf_survival_get_provisions(LfSurvival *self);

/**
 * lf_survival_get_provision_name:
 * @self: an #LfSurvival
 * @provision: a provision id
 *
 * Returns: (nullable): its name
 */
const gchar *
lf_survival_get_provision_name(
	LfSurvival  *self,
	const gchar *provision
);

/**
 * lf_survival_get_pack_weight:
 * @self: an #LfSurvival
 *
 * Returns: the pack's weight in kilograms
 */
gdouble
lf_survival_get_pack_weight(LfSurvival *self);

/**
 * lf_survival_give_starting_pack:
 * @self: an #LfSurvival
 *
 * Fills the pack with the table's starting-pack (a new character's,
 * when survival is on).
 */
void
lf_survival_give_starting_pack(LfSurvival *self);

/* --- fires --- */

/**
 * lf_survival_add_fire:
 * @self: an #LfSurvival
 * @position: (array fixed-size=3): the fire's feet, engine coordinates
 * @hours: hours it burns
 *
 * Lights a campfire in the active space (the oldest goes out past
 * %LF_SURVIVAL_MAX_FIRES).
 *
 * Returns: the fire's index
 */
guint
lf_survival_add_fire(
	LfSurvival   *self,
	const gfloat *position,
	gdouble       hours
);

/**
 * lf_survival_place_campfire:
 * @self: an #LfSurvival
 * @error: return location for a #GError
 *
 * The campfire key: takes a firewood bundle and uses the tinderbox
 * (kept), and lights a fire a pace ahead of the player for the table's
 * fire-hours.  Not in a building, not in water.
 *
 * Returns: %TRUE when lit; %FALSE with %LF_ERROR_NOT_ALLOWED (survival
 *   off, a building, water, no session) or %LF_ERROR_NOT_FOUND (no
 *   firewood, no tinder)
 */
gboolean
lf_survival_place_campfire(
	LfSurvival  *self,
	GError     **error
);

/**
 * lf_survival_get_fire_count:
 * @self: an #LfSurvival
 *
 * Returns: campfires of the active space that still burn
 */
guint
lf_survival_get_fire_count(LfSurvival *self);

/**
 * lf_survival_get_fire:
 * @self: an #LfSurvival
 * @index: a fire, 0 .. lf_survival_get_fire_count() - 1
 * @position: (out caller-allocates) (array fixed-size=3) (optional): its feet
 * @hours_left: (out) (optional): hours it still burns
 *
 * Returns: %TRUE when @index exists
 */
gboolean
lf_survival_get_fire(
	LfSurvival *self,
	guint       index,
	gfloat     *position,
	gdouble    *hours_left
);

/**
 * lf_survival_clear_fires:
 * @self: an #LfSurvival
 *
 * Puts out every campfire.
 */
void
lf_survival_clear_fires(LfSurvival *self);

/**
 * lf_survival_get_heat_at:
 * @self: an #LfSurvival
 * @position: (array fixed-size=3): a point, engine coordinates
 *
 * The warmth of fires within the table's fire-radius of @position: a
 * burning campfire, or a brazier, fire bowl or campfire flat of the
 * active space (the table's fire-flats).
 *
 * Returns: the table's fire-warmth near a fire, 0 elsewhere
 */
gdouble
lf_survival_get_heat_at(
	LfSurvival   *self,
	const gfloat *position
);

/* --- rest and camping --- */

/**
 * lf_survival_camp:
 * @self: an #LfSurvival
 * @hours: hours to sleep (1 .. 99)
 * @error: return location for a #GError
 *
 * The camp key: in the wilderness (outside, not in a town, not in
 * water) with a tent or a bedroll in the pack, pitches camp and rests
 * through #LfRest for @hours.  The camp pays sleep as the gear's share
 * of a bed, a tent keeps the rain off, and the camp turns away the
 * gear's ward of the encounter rolls (more beside a fire).
 *
 * Returns: %TRUE when the rest started; %FALSE with
 *   %LF_ERROR_NOT_ALLOWED (survival off, not in the wilderness, the
 *   rest refused) or %LF_ERROR_NOT_FOUND (no camp gear)
 */
gboolean
lf_survival_camp(
	LfSurvival  *self,
	gint         hours,
	GError     **error
);

/**
 * lf_survival_get_rest_kind:
 * @self: an #LfSurvival
 *
 * Returns: how the player sleeps in the running rest
 *   (%LF_SURVIVAL_REST_NONE awake)
 */
LfSurvivalRestKind
lf_survival_get_rest_kind(LfSurvival *self);

/**
 * lf_survival_get_rest_pay:
 * @self: an #LfSurvival
 * @kind: a rest kind
 *
 * Returns: hours of sleep debt an hour of @kind pays (the running
 *   camp's gear for %LF_SURVIVAL_REST_CAMP)
 */
gdouble
lf_survival_get_rest_pay(
	LfSurvival         *self,
	LfSurvivalRestKind  kind
);

/**
 * lf_survival_get_rest_ward:
 * @self: an #LfSurvival
 *
 * The share of encounter rolls the running camp turns away: the camp
 * gear's ward, more beside a fire (at most 90).  #LfEncounters asks it
 * while the player rests.
 *
 * Returns: per cent, 0 when not camping or survival is off
 */
guint
lf_survival_get_rest_ward(LfSurvival *self);

/**
 * lf_survival_check_rest:
 * @session: the session
 * @mode: the rest's mode
 * @error: return location for a #GError
 *
 * Called by lf_rest_start(): with survival.rest-warning, a player who is
 * poisoned or diseased is warned once (the rest refused with the
 * warning); a second try within the game hour rests anyway.
 *
 * Returns: %TRUE when the rest may start
 */
gboolean
lf_survival_check_rest(
	LfSession   *session,
	LfRestMode   mode,
	GError     **error
);

/* --- the taverns --- */

/**
 * lf_survival_get_region_profile:
 * @self: an #LfSurvival
 * @region: a MAPNAMES region (0 .. 61)
 * @out_climate: (out) (optional): the climate most of its land has
 *   (CLIMATE.PAK, 223 .. 232)
 * @out_map_row: (out) (optional): the map row (0 .. 499) of its centre
 *
 * Gaps (G10): a region's geography, counted once from CLIMATE.PAK and
 * POLITIC.PAK; the tavern menus' region-climates and map-rows group
 * the regions by it.
 *
 * Returns: %FALSE without the world maps or for a region with no land
 */
gboolean
lf_survival_get_region_profile(
	LfSurvival *self,
	gint        region,
	gint       *out_climate,
	gint       *out_map_row
);

/**
 * lf_survival_set_region_profile:
 * @self: an #LfSurvival
 * @region: a MAPNAMES region (0 .. 61)
 * @climate: its dominant climate (223 .. 232), -1 unknown
 * @map_row: the map row of its centre
 *
 * Gaps (G10): sets a region's geography instead of counting it from the
 * world maps (tests, and a world without them); the first call stops the
 * counting, regions not set stay unknown.
 */
void
lf_survival_set_region_profile(
	LfSurvival *self,
	gint        region,
	gint        climate,
	gint        map_row
);

/**
 * lf_survival_get_menu_id:
 * @self: an #LfSurvival
 * @region: a region (MAPNAMES index), -1 unknown
 * @climate: a CLIMATE.PAK value
 *
 * The tavern menu of a place: the menu listing @region, else (gaps) the
 * first menu whose region-climates hold the region's dominant climate and
 * whose map-rows hold its centre (lf_survival_get_region_profile()), else
 * the menu listing @climate, else "default".
 *
 * Returns: the menu's id
 */
const gchar *
lf_survival_get_menu_id(
	LfSurvival *self,
	gint        region,
	gint        climate
);

/**
 * lf_survival_get_local_menu_id:
 * @self: an #LfSurvival
 *
 * Returns: the menu of the player's region and climate ("default"
 *   without a session)
 */
const gchar *
lf_survival_get_local_menu_id(LfSurvival *self);

/**
 * lf_survival_get_menu_rows:
 * @self: an #LfSurvival
 * @menu: a menu id
 *
 * Returns: (transfer full) (array zero-terminated=1) (nullable): one line
 *   per row, "Name (price)", %NULL for an unknown menu
 */
gchar **
lf_survival_get_menu_rows(
	LfSurvival  *self,
	const gchar *menu
);

/**
 * lf_survival_get_menu_row:
 * @self: an #LfSurvival
 * @menu: a menu id
 * @row: a row
 * @item: (out) (optional) (transfer none): the dish or provision id
 * @price: (out) (optional): its price in gold
 *
 * Returns: %TRUE when the row exists
 */
gboolean
lf_survival_get_menu_row(
	LfSurvival   *self,
	const gchar  *menu,
	guint         row,
	const gchar **item,
	gint         *price
);

/**
 * lf_survival_buy:
 * @self: an #LfSurvival
 * @menu: a menu id
 * @row: a row of it
 * @buyer: (nullable): who pays (the session's player when %NULL)
 * @error: return location for a #GError
 *
 * Buys a row: a dish is eaten or drunk at the table (refused when it
 * would answer nothing: "You are not hungry."); a provision goes into
 * the pack.  The price comes from @buyer's gold.
 *
 * Returns: %TRUE when bought; %FALSE with %LF_ERROR_NOT_FOUND (menu,
 *   row) or %LF_ERROR_NOT_ALLOWED (gold, not hungry, survival off)
 */
gboolean
lf_survival_buy(
	LfSurvival   *self,
	const gchar  *menu,
	guint         row,
	LfEntity     *buyer,
	GError      **error
);

/* --- the session's view --- */

/**
 * lf_survival_sample_env:
 * @self: an #LfSurvival
 * @env: (out caller-allocates): where the player is now
 *
 * Fills @env from the session: the pixel's climate and region, the
 * clock, the weather, the space, the feet's height, the water, what is
 * worn, the fires near, the resistances, the tent of a running camp.
 *
 * Returns: %FALSE without a session world (@env then holds the default)
 */
gboolean
lf_survival_sample_env(
	LfSurvival    *self,
	LfSurvivalEnv *env
);

/**
 * lf_survival_save_state:
 * @self: an #LfSurvival
 *
 * Returns: (transfer floating): the state as an a{sv}: the needs, the
 *   awake hours, the meal's warmth, the pack, the fires, the clock mark
 */
GVariant *
lf_survival_save_state(LfSurvival *self);

/**
 * lf_survival_restore_state:
 * @self: an #LfSurvival
 * @state: a state from lf_survival_save_state()
 * @error: return location for a #GError
 *
 * Validates the whole state, then applies it (a bad state leaves the
 * survival as it was).
 *
 * Returns: %TRUE when restored; %FALSE with %LF_ERROR_INVALID_DATA
 */
gboolean
lf_survival_restore_state(
	LfSurvival  *self,
	GVariant    *state,
	GError     **error
);

/**
 * lf_survival_reset:
 * @self: an #LfSurvival
 *
 * Fed, watered, rested, dry; an empty pack and no fires.
 */
void
lf_survival_reset(LfSurvival *self);

G_END_DECLS

#endif /* LF_SURVIVAL_H */
