/*
 * lf-rest.c - resting and loitering
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The rules of Daggerfall Unity's DaggerfallRestWindow (M4, U4.3)
 * without the window: CanRest's refusals (enemies near, a dead player,
 * camping in a town: vagrancy through the crime system, M6 U6.6; rented
 * rooms are the economy's), the timed
 * rest, the rest until healed (IsPlayerFullyHealed), loitering with its
 * hour limit (LoiterLimitInHours, here `enhancements.loiter-limit-hours`,
 * capping the request), TickRest's hour: the clock raised one hour, an
 * enemy within range breaks the rest, TickVitals through
 * lf_progression_recover() unless loitering.  When the rest ends the
 * skill check of RestFinishedPopup_OnClose (PlayerEntity.RaiseSkills)
 * runs, then %LF_HOOK_REST_END and #LfRest::finished.
 *
 * One game hour passes every LF_REST_HOUR_SECONDS of simulated time, so
 * headless and fixed-step runs rest deterministically.
 *
 * M6 integration: inside a town's building the player rests only with a
 * rented room, an owned house or a guild hall that allows it
 * (DaggerfallRestWindow.CanRest).
 *
 * Portions ported from Daggerfall Unity (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity); see docs/licenses.org
 * and docs/entity/progression.org.
 */

#include "librefall.h"
#include "entity/lf-progression-private.h"
#include "crime/lf-crime-private.h"
#include "economy/lf-economy-private.h"

#include <math.h>

/* seconds of game time in one rested hour */
#define SECONDS_PER_HOUR (3600.0)

enum {
	SIGNAL_FINISHED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

struct _LfRest {
	GObject     parent_instance;

	LfConfig   *config;
	LfHookBus  *hooks;
	LfSession  *session;          /* weak pointer: the running rest's session */
	gboolean    resting;
	LfRestMode  mode;
	gint        hours_requested;
	gint        hours_passed;
	gboolean    capped;           /* a loiter cut to the loiter limit */
	gdouble     timer;            /* simulated seconds towards the next hour */
};

G_DEFINE_FINAL_TYPE(LfRest, lf_rest, G_TYPE_OBJECT)

static void
lf_rest_dispose(GObject *object)
{
	LfRest *self;

	self = LF_REST(object);
	g_clear_weak_pointer(&self->session);
	g_clear_object(&self->config);
	g_clear_object(&self->hooks);

	G_OBJECT_CLASS(lf_rest_parent_class)->dispose(object);
}

static void
lf_rest_class_init(LfRestClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_rest_dispose;

	/* documented in lf-rest.h */
	signals[SIGNAL_FINISHED] = g_signal_new("finished",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 2, LF_TYPE_REST_END_REASON, G_TYPE_INT);
}

static void
lf_rest_init(LfRest *self)
{
	self->session = NULL;
	self->resting = FALSE;
	self->mode = LF_REST_MODE_UNTIL_HEALED;
	self->hours_requested = 0;
	self->hours_passed = 0;
	self->capped = FALSE;
	self->timer = 0.0;
}

LfRest *
lf_rest_new(
	LfConfig  *config,
	LfHookBus *hooks
){
	LfRest *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_HOOK_BUS(hooks), NULL);

	self = (LfRest *)g_object_new(LF_TYPE_REST, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->hooks = (LfHookBus *)g_object_ref(hooks);
	return self;
}

/* DaggerfallRestWindow.IsPlayerFullyHealed */
static gboolean
fully_healed(LfPlayer *player)
{
	LfEntity *entity;
	LfCareer *career;

	entity = LF_ENTITY(player);
	career = lf_entity_get_career(entity);
	return lf_entity_get_health(entity) >= lf_entity_get_max_health(entity) &&
	       lf_entity_get_fatigue(entity) >= lf_entity_get_max_fatigue(entity) &&
	       (lf_entity_get_magicka(entity) >= lf_entity_get_max_magicka(entity) ||
	        (career != NULL && career->no_regen_spell_points));
}

/* the end message the HUD shows (DFU's rest window message boxes) */
static const gchar *
end_message(
	LfRestMode      mode,
	LfRestEndReason reason
){
	switch (reason) {
	case LF_REST_END_REASON_HEALED:
		return "You feel fully rested.";
	case LF_REST_END_REASON_INTERRUPTED:
		return "Enemies are nearby; you cannot rest.";
	case LF_REST_END_REASON_CANCELLED:
		return mode == LF_REST_MODE_LOITER ? "You stop loitering." : "You stop resting.";
	case LF_REST_END_REASON_LOITER_LIMIT:
		return "You have loitered as long as you may.";
	case LF_REST_END_REASON_FINISHED:
	default:
		return mode == LF_REST_MODE_LOITER ? "You finish loitering." : "You wake up.";
	}
}

/*
 * finish:
 * The rest ends: the rest skill check (level ups become pending bonus
 * points and the "level-up" signal), the message, %LF_HOOK_REST_END,
 * then #LfRest::finished.
 */
static void
finish(
	LfRest          *self,
	LfRestEndReason  reason
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autoptr(LfSession) session = NULL;

	if (!self->resting)
		return;
	self->resting = FALSE;
	self->timer = 0.0;
	session = self->session != NULL ? (LfSession *)g_object_ref(self->session) : NULL;

	if (session != NULL) {
		LfProgression *progression;

		progression = lf_session_get_progression(session);
		if (progression != NULL && lf_session_get_player(session) != NULL &&
		    !lf_session_is_player_dead(session))
			lf_progression_rest_check_private(progression, session);
		if (!lf_session_is_player_dead(session))
			lf_session_post_message(session, end_message(self->mode, reason));
	}
	g_debug("rest: %s ended (%s) after %d hours",
	        lf_enum_to_nick(LF_TYPE_REST_MODE, (gint)self->mode),
	        lf_enum_to_nick(LF_TYPE_REST_END_REASON, (gint)reason), self->hours_passed);

	event = lf_hook_event_new(LF_HOOK_REST_END);
	lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_REST_MODE, (gint)self->mode));
	lf_hook_event_set_string(event, "reason",
	                         lf_enum_to_nick(LF_TYPE_REST_END_REASON, (gint)reason));
	lf_hook_event_set_int(event, "hours", self->hours_passed);
	lf_hook_bus_emit(self->hooks, event);

	g_signal_emit(self, signals[SIGNAL_FINISHED], 0, reason, self->hours_passed);
}

/*
 * lf_rest_start:
 * Validation first (nothing changes on a refusal), the decision hook
 * last, so a handler only votes on a rest that could start.
 */
/*
 * may_rest_inside:
 * Daggerfall Unity's CanRest for a building of a town: outside a
 * building (or outside a town) anything goes here; inside, a room the
 * economy rents to the player, the house the bank says the player owns
 * in this region, or a guild hall (not a tavern) of a guild that lets
 * the player rest.
 */
static gboolean
may_rest_inside(LfSession *session)
{
	const LfBuildingInfo *info;
	LfEconomy *economy;
	LfGuildManager *guilds;
	LfBank *bank;
	gint region;
	gint key;

	key = lf_economy_current_building_key(session);
	if (key == LF_BUILDING_KEY_NONE || !lf_crime_is_player_in_town(session, FALSE, FALSE))
		return TRUE;
	economy = lf_session_get_economy(session);
	if (economy == NULL)
		return TRUE;
	if (lf_economy_has_room(economy, key))
		return TRUE;
	region = lf_economy_player_region(session);
	bank = lf_economy_get_bank(economy);
	if (bank != NULL && region >= 0 && lf_bank_owns_house(bank, region) &&
	    lf_bank_get_house_key(bank, region) == key)
		return TRUE;
	/* M13 (U13.5): a property the player owns (not let) or rents */
	if (lf_estate_get_for_session(session) != NULL &&
	    lf_estate_player_may_use(lf_estate_get_for_session(session), key))
		return TRUE;
	info = lf_economy_lookup_building(economy, key);
	guilds = lf_session_get_guilds(session);
	if (info != NULL && guilds != NULL && info->building_type != LF_BUILDING_TYPE_TAVERN) {
		LfGuild *guild;

		guild = lf_guild_manager_get_guild(guilds, info->faction_id);
		if (guild != NULL && lf_guild_can_rest(guild))
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_rest_start(
	LfRest      *self,
	LfSession   *session,
	LfRestMode   mode,
	gint         hours,
	GError     **error
){
	g_autoptr(LfHookEvent) event = NULL;
	LfPlayer *player;
	gint limit;
	gint requested;
	gboolean capped;

	g_return_val_if_fail(LF_IS_REST(self), FALSE);
	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	/* --- the request itself --- */
	if (mode != LF_REST_MODE_UNTIL_HEALED && mode != LF_REST_MODE_FOR_HOURS &&
	    mode != LF_REST_MODE_LOITER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "rest: unknown mode %d", (gint)mode);
		return FALSE;
	}
	/* M23 (U23.4): rest.sit-only refuses until the player is seated */
	if (!lf_seat_rest_key_allowed(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: sit down first");
		return FALSE;
	}
	requested = 0;
	capped = FALSE;
	if (mode != LF_REST_MODE_UNTIL_HEALED) {
		if (hours < 1 || hours > LF_REST_MAX_HOURS) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "rest: %d hours is outside 1 .. %d", hours, LF_REST_MAX_HOURS);
			return FALSE;
		}
		requested = hours;
		if (mode == LF_REST_MODE_LOITER) {
			limit = 3;
			g_object_get(self->config, "enhancements-loiter-limit-hours", &limit, NULL);
			if (limit >= 1 && requested > limit) {
				requested = limit;
				capped = TRUE;
			}
		}
	}

	/* --- the state of the game --- */
	if (self->resting) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: already resting");
		return FALSE;
	}
	player = lf_session_get_player(session);
	if (player == NULL || lf_session_is_player_dead(session) || lf_spirit_session_is_ghost(session) ||
	    lf_entity_is_dead(LF_ENTITY(player))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: the player cannot rest now");
		return FALSE;
	}
	if (lf_progression_enemy_near(session, LF_REST_ENEMY_RANGE)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "rest: you cannot rest with enemies nearby");
		return FALSE;
	}

	/* --- M7 (special lane request 7): a vampire who has not fed for a
	 * day may not rest (DFU VampirismEffect.CheckStartRest); the
	 * presentation shows TEXT.RSC 36 --- */
	if (lf_entity_get_effects(LF_ENTITY(player)) != NULL &&
	    lf_curses_check_rest(lf_entity_get_effects(LF_ENTITY(player))) != LF_CURSE_REFUSAL_NONE) {
		if (lf_session_get_curses(session) != NULL)
			g_signal_emit_by_name(lf_session_get_curses(session), "text-requested",
			                      (gint)LF_CURSES_TEXT_NOT_SATED);
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: you must feed before you can rest");
		return FALSE;
	}

	/* --- U6.6 (m6-crime): vagrancy, DFU CanRest with IllegalRestWarning:
	 * camping outside in a town's area is a crime; with the warning on,
	 * the first try only warns and the next one camps anyway --- */
	if (lf_session_get_crime(session) != NULL &&
	    !lf_crime_system_check_rest(lf_session_get_crime(session), session, mode, error))
		return FALSE;

	/* --- M13 (U13.7): with survival.rest-warning a poisoned or diseased
	 * player is warned once; the next try within the hour rests --- */
	if (!lf_survival_check_rest(session, mode, error))
		return FALSE;

	/* --- M6 integration: inside a town's building (DFU CanRest) the
	 * player rests only in a rented room, in the house the player owns,
	 * or in a guild hall whose members may rest (taverns excluded: their
	 * data marks them all as fighters' halls) --- */
	if (mode != LF_REST_MODE_LOITER && !may_rest_inside(session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: You have not rented a room here.");
		return FALSE;
	}

	/* --- the hook --- */
	event = lf_hook_event_new(LF_HOOK_REST_START);
	lf_hook_event_set_string(event, "mode", lf_enum_to_nick(LF_TYPE_REST_MODE, (gint)mode));
	lf_hook_event_set_int(event, "hours", requested);
	if (!lf_hook_bus_emit(self->hooks, event)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "rest: a handler refused the rest");
		return FALSE;
	}

	/* --- start --- */
	g_set_weak_pointer(&self->session, session);
	if (lf_session_get_progression(session) != NULL)
		lf_progression_set_session_private(lf_session_get_progression(session), session);
	self->resting = TRUE;
	self->mode = mode;
	self->hours_requested = requested;
	self->hours_passed = 0;
	self->capped = capped;
	self->timer = 0.0;
	g_debug("rest: %s started for %d hours",
	        lf_enum_to_nick(LF_TYPE_REST_MODE, (gint)mode), requested);
	return TRUE;
}

/*
 * pass_hour:
 * TickRest's full hour.  Returns TRUE when the rest ended.
 */
static gboolean
pass_hour(
	LfRest    *self,
	LfSession *session
){
	LfWorldTime *clock;
	LfProgression *progression;
	LfPlayer *player;

	clock = lf_session_get_world_time(session);
	if (clock != NULL)
		lf_world_time_raise_time(clock, SECONDS_PER_HOUR);
	self->hours_passed++;

	if (lf_progression_enemy_near(session, LF_REST_ENEMY_RANGE)) {
		finish(self, LF_REST_END_REASON_INTERRUPTED);
		return TRUE;
	}

	player = lf_session_get_player(session);
	progression = lf_session_get_progression(session);
	if (self->mode != LF_REST_MODE_LOITER && progression != NULL) {
		lf_progression_set_session_private(progression, session);
		lf_progression_recover(progression, 60, TRUE);
	}

	switch (self->mode) {
	case LF_REST_MODE_FOR_HOURS:
		if (self->hours_passed >= self->hours_requested) {
			finish(self, LF_REST_END_REASON_FINISHED);
			return TRUE;
		}
		break;
	case LF_REST_MODE_UNTIL_HEALED:
		if (player != NULL && fully_healed(player)) {
			finish(self, LF_REST_END_REASON_HEALED);
			return TRUE;
		}
		/* never more than the rest window's hours: a player who cannot
		 * heal to full (a drained maximum, a curse) rested on an hour a
		 * tick, and a brain run lost 765 days in a five-minute walk */
		if (self->hours_passed >= LF_REST_MAX_HOURS) {
			finish(self, LF_REST_END_REASON_FINISHED);
			return TRUE;
		}
		break;
	case LF_REST_MODE_LOITER:
	default:
		if (self->hours_passed >= self->hours_requested) {
			finish(self, self->capped ? LF_REST_END_REASON_LOITER_LIMIT
			                          : LF_REST_END_REASON_FINISHED);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

void
lf_rest_step(
	LfRest    *self,
	LfSession *session,
	gdouble    dt
){
	LfPlayer *player;

	g_return_if_fail(LF_IS_REST(self));
	g_return_if_fail(LF_IS_SESSION(session));

	if (!self->resting)
		return;
	if (self->session != session)
		g_set_weak_pointer(&self->session, session);

	/* DaggerfallRestWindow.Update: death and a healed player end at once */
	player = lf_session_get_player(session);
	if (player == NULL || lf_session_is_player_dead(session) ||
	    lf_entity_is_dead(LF_ENTITY(player))) {
		finish(self, LF_REST_END_REASON_INTERRUPTED);
		return;
	}
	if (self->mode == LF_REST_MODE_UNTIL_HEALED && fully_healed(player)) {
		finish(self, LF_REST_END_REASON_HEALED);
		return;
	}

	if (!isfinite(dt) || dt < 0.0)
		dt = 0.0;
	self->timer += dt;
	while (self->resting && self->timer + 1e-9 >= LF_REST_HOUR_SECONDS) {
		self->timer -= LF_REST_HOUR_SECONDS;
		if (pass_hour(self, session))
			break;
	}
}

void
lf_rest_cancel(LfRest *self)
{
	g_return_if_fail(LF_IS_REST(self));

	finish(self, LF_REST_END_REASON_CANCELLED);
}

gdouble
lf_rest_get_hour_progress(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), 0.0);

	if (!self->resting)
		return 0.0;
	return CLAMP(self->timer / LF_REST_HOUR_SECONDS, 0.0, 1.0);
}

gboolean
lf_rest_is_resting(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), FALSE);

	return self->resting;
}

LfRestMode
lf_rest_get_mode(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), LF_REST_MODE_UNTIL_HEALED);

	return self->mode;
}

gint
lf_rest_get_hours_passed(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), 0);

	return self->hours_passed;
}

gint
lf_rest_get_hours_requested(LfRest *self)
{
	g_return_val_if_fail(LF_IS_REST(self), 0);

	return self->hours_requested;
}
