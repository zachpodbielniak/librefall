/*
 * lf-big-content-serpent.c - the sea serpent in the offline game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/sea-serpent.org).  While the player
 * sails a ship in deep water a serpent may rise (a scheduler drawn
 * from the game's seed, like the Oblivion gates'), strike the ship's
 * hull and be struck with harpoons (#LfSerpentFight is the fight; the
 * realm runs the same one for every sailor in reach).  A strike never
 * sinks a ship by itself: it leaves her at one hull point.
 */

#include "librefall.h"
#include "bigcontent/lf-big-content-private.h"

#include <math.h>
#include <string.h>

/* the crew's harpoon damage per second and hand */
#define CREW_DAMAGE (3.0)

/* where a serpent rises: ahead and to starboard of the ship, in metres */
#define RISE_AHEAD (40.0)
#define RISE_ABEAM (28.0)

/* metres a second a serpent swims after a ship that left its reach (faster than any sail), and the
 * share of its reach it closes to */
#define SWIM_SPEED (9.0)
#define CLOSE_TO (0.6)

void
bc_serpent_reset(LfBigContent *self)
{
	g_clear_object(&self->serpent);
	g_ptr_array_set_size(self->serpent_windows, 0);
	self->harpoon_wait = 0.0;
	self->crew_charge = 0.0;
}

static LfSea *
sea_of(LfBigContent *self)
{
	return self->session != NULL ? lf_sea_get_for_session(self->session) : NULL;
}

/* the ship at the helm, NULL when the player sails none */
static LfShip *
helm_ship(LfBigContent *self)
{
	LfSea *sea;
	guint id;

	sea = sea_of(self);
	if (sea == NULL || !lf_sea_is_enabled(sea))
		return NULL;
	id = lf_sea_get_helm_ship(sea);
	return id != 0 ? lf_sea_find_ship(sea, id) : NULL;
}

/* metres from the serpent to the ship */
static gdouble
distance_to(
	LfSerpentFight *fight,
	const LfShip   *ship
){
	gdouble x;
	gdouble z;

	lf_serpent_fight_get_position(fight, &x, &z);
	return hypot(x - ship->world_x, z - ship->world_z) / LF_SHIP_DF_UNITS_PER_METRE;
}

static guint32
serpent_seed(
	LfBigContent       *self,
	const LfSerpentDef *def
){
	return (guint32)(bc_seed(self, g_str_hash(def->id), 0x5e7beULL) & 0xffffffffu);
}

LfSerpentFight *
lf_big_content_get_serpent(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);
	return self->serpent;
}

/* a serpent rising at the ship */
static gboolean
raise_serpent(
	LfBigContent        *self,
	const LfSerpentDef  *def,
	LfShip              *ship
){
	g_autofree gchar *line = NULL;
	LfGroupScale scale;
	gdouble x;
	gdouble z;

	lf_group_scale_compute(lf_big_content_get_party_size(self), 1, &scale);
	g_clear_object(&self->serpent);
	self->serpent = lf_serpent_fight_new(def, &scale, bc_now(self) + (guint64)def->lifetime_minutes * 60);
	lf_ship_get_point(ship, RISE_AHEAD, RISE_ABEAM, &x, &z);
	lf_serpent_fight_set_position(self->serpent, x, z);
	self->harpoon_wait = 0.0;
	self->crew_charge = 0.0;
	line = g_strdup_printf(LF_TR("%s rises from the deep water off your starboard bow!"), def->name);
	bc_announce(self, line);
	bc_emit_event(self, "serpent-risen", def->id, (gint)lf_serpent_fight_get_max_health(self->serpent));
	return TRUE;
}

gboolean
lf_big_content_summon_serpent(
	LfBigContent  *self,
	const gchar   *serpent_id,
	GError       **error
){
	const LfSerpentDef *def;
	LfShip *ship;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_big_content_is_enabled(self) || !bc_option_bool(self, "bigcontent-serpents")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "sea serpents are off (bigcontent.enabled, bigcontent.serpents)");
		return FALSE;
	}
	def = lf_content_catalogue_find_serpent(self->catalogue, serpent_id);
	if (def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no sea serpent \"%s\"", serpent_id != NULL ? serpent_id : "");
		return FALSE;
	}
	if (self->serpent != NULL && !lf_serpent_fight_is_over(self->serpent)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a sea serpent is up already");
		return FALSE;
	}
	ship = helm_ship(self);
	if (ship == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "no ship is at the helm: the serpent rises under a ship");
		return FALSE;
	}
	return raise_serpent(self, def, ship);
}

/* ------------------------------------------------------------------ */
/* Harpoons                                                           */

/* the damage of the player's harpoon: a level's worth, the damage effects on top */
static guint
harpoon_damage(LfBigContent *self)
{
	gdouble damage;

	damage = 30.0 + 3.0 * (gdouble)bc_player_level(self);
	damage *= 1.0 + (gdouble)lf_content_ledger_get_effect(self->ledger, LF_CONTENT_EFFECT_ATTACK_DAMAGE) / 100.0;
	return (guint)MAX(1.0, round(damage));
}

static void serpent_slain(LfBigContent *self);

/* damage to the serpent by @who, @distance metres away; false when it died */
static guint
hurt_serpent(
	LfBigContent *self,
	const gchar  *who,
	guint         amount,
	gdouble       distance
){
	guint dealt;

	dealt = lf_serpent_fight_damage(self->serpent, who, amount, distance);
	if (dealt > 0 && lf_serpent_fight_get_phase(self->serpent) == LF_SERPENT_PHASE_SLAIN)
		serpent_slain(self);
	return dealt;
}

guint
lf_big_content_harpoon(
	LfBigContent  *self,
	GError       **error
){
	LfShip *ship;
	guint dealt;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), 0);
	g_return_val_if_fail(error == NULL || *error == NULL, 0);

	ship = helm_ship(self);
	if (self->serpent == NULL || lf_serpent_fight_is_over(self->serpent) || ship == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "there is nothing to harpoon");
		return 0;
	}
	if (self->harpoon_wait > 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the harpoon is not ready");
		return 0;
	}
	if (distance_to(self->serpent, ship) > lf_serpent_fight_get_reach(self->serpent) ||
	    lf_serpent_fight_get_phase(self->serpent) == LF_SERPENT_PHASE_RISING) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the serpent is out of reach");
		return 0;
	}
	self->harpoon_wait = LF_BIG_CONTENT_HARPOON_SECONDS;
	dealt = hurt_serpent(self, "player", harpoon_damage(self), distance_to(self->serpent, ship));
	return dealt;
}

/* ------------------------------------------------------------------ */
/* The end of a serpent                                               */

static void
serpent_slain(LfBigContent *self)
{
	g_autoptr(GPtrArray) tags = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *key = NULL;
	const LfSerpentDef *def;

	def = lf_content_catalogue_find_serpent(self->catalogue, lf_serpent_fight_get_id(self->serpent));
	line = g_strdup_printf(LF_TR("%s is slain!"), lf_serpent_fight_get_name(self->serpent));
	bc_announce(self, line);
	if (def != NULL) {
		key = g_strdup_printf("serpent:%s", def->id);
		lf_big_content_give_reward(self, &def->reward, bc_player_level(self), lf_big_content_get_party_size(self), key,
		                           bc_seed(self, g_str_hash(def->id), (guint64)bc_now(self)), NULL);
	}
	bc_emit_event(self, "serpent-slain", def != NULL ? def->id : "", (gint)lf_serpent_fight_get_strikes(self->serpent));
}

/* ------------------------------------------------------------------ */
/* The tick                                                           */

void
bc_serpent_update(
	LfBigContent *self,
	gdouble       delta
){
	LfShip *ship;
	guint64 now;

	if (!bc_option_bool(self, "bigcontent-serpents"))
		return;
	ship = helm_ship(self);
	now = bc_now(self);
	if (self->harpoon_wait > 0.0)
		self->harpoon_wait = MAX(0.0, self->harpoon_wait - delta);

	/* --- a serpent up: time out, the crew, the strikes --- */
	if (self->serpent != NULL) {
		if (lf_serpent_fight_is_over(self->serpent)) {
			/* a slain or gone serpent is forgotten once the ship sails on */
			if (ship == NULL || distance_to(self->serpent, ship) > 4.0 * lf_serpent_fight_get_reach(self->serpent))
				g_clear_object(&self->serpent);
			return;
		}
		if (lf_serpent_fight_expire(self->serpent, now)) {
			g_autofree gchar *line = NULL;

			line = g_strdup_printf(LF_TR("%s dives and is gone."), lf_serpent_fight_get_name(self->serpent));
			bc_announce(self, line);
			bc_emit_event(self, "serpent-gone", lf_serpent_fight_get_id(self->serpent), 0);
			return;
		}
		if (ship != NULL && delta > 0.0) {
			g_autoptr(GPtrArray) strikes = NULL;
			LfSerpentTarget target;
			gdouble distance;
			guint i;

			distance = distance_to(self->serpent, ship);

			/* it hunts: a ship that sailed out of its reach is followed
			 * until it is in reach again (not while it breaks the surface) */
			if (distance > CLOSE_TO * lf_serpent_fight_get_reach(self->serpent) &&
			    lf_serpent_fight_get_phase(self->serpent) != LF_SERPENT_PHASE_RISING) {
				gdouble sx;
				gdouble sz;
				gdouble step;

				lf_serpent_fight_get_position(self->serpent, &sx, &sz);
				step = MIN(SWIM_SPEED * delta, distance - CLOSE_TO * lf_serpent_fight_get_reach(self->serpent)) /
				       distance;
				lf_serpent_fight_set_position(self->serpent, sx + (ship->world_x - sx) * step,
				                              sz + (ship->world_z - sz) * step);
				distance = distance_to(self->serpent, ship);
			}

			/* the crew's harpoons: damage by the hand while the serpent is in reach */
			if (ship->crew > 0 && distance <= lf_serpent_fight_get_reach(self->serpent)) {
				guint whole;

				self->crew_charge += CREW_DAMAGE * (gdouble)ship->crew * delta;
				whole = (guint)self->crew_charge;
				if (whole > 0) {
					self->crew_charge -= (gdouble)whole;
					hurt_serpent(self, "crew", whole, distance);
					if (lf_serpent_fight_is_over(self->serpent))
						return;
				}
			}

			target.who = ship->name != NULL ? ship->name : "ship";
			target.distance = distance;
			strikes = lf_serpent_fight_update(self->serpent, delta, &target, 1);
			for (i = 0; i < strikes->len; i++) {
				g_autofree gchar *line = NULL;
				const LfSerpentStrike *strike;

				strike = (const LfSerpentStrike *)g_ptr_array_index(strikes, i);
				/* a strike never sinks a ship alone: one hull point is left */
				ship->hull = MAX(1.0, ship->hull - (gdouble)strike->hull);
				line = g_strdup_printf(LF_TR("The serpent strikes the %s: %d hull left."), strike->who, (gint)ship->hull);
				bc_post(self, line);
			}
		}
		return;
	}

	/* --- no serpent: the scheduler, only while a ship sails deep water --- */
	if (ship != NULL && sea_of(self) != NULL && lf_sea_get_player_region(sea_of(self)) >= LF_SEA_REGION_DEEP) {
		guint i;

		for (i = 0; i < lf_content_catalogue_get_serpent_count(self->catalogue); i++) {
			const LfSerpentDef *def;
			BcWindow *cursor;
			guint64 window_seconds;
			guint64 current;

			def = lf_content_catalogue_get_serpent(self->catalogue, i);
			cursor = bc_window_get(self->serpent_windows, def->id);
			/* windows that passed ashore are lost: only this one counts */
			window_seconds = (guint64)def->interval_hours * BC_HOUR;
			current = now / window_seconds;
			if (cursor->next_window < current)
				cursor->next_window = current;
			if (bc_window_draw(cursor, serpent_seed(self, def), def->interval_hours, def->chance, now)) {
				raise_serpent(self, def, ship);
				return;
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

GVariant *
bc_serpent_save(LfBigContent *self)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "windows", bc_windows_save(self->serpent_windows));
	g_variant_dict_insert(&dict, "up", "b", self->serpent != NULL);
	if (self->serpent != NULL) {
		/* a full reference: the dictionary takes its own */
		g_autoptr(GVariant) fight = lf_serpent_fight_save_state(self->serpent);

		g_variant_dict_insert_value(&dict, "fight", fight);
	}
	return g_variant_dict_end(&dict);
}

gboolean
bc_serpent_restore(
	LfBigContent     *self,
	GVariant         *value,
	GPtrArray       **out_windows,
	LfSerpentFight  **out_fight,
	GError          **error
){
	g_autoptr(GVariant) windows = NULL;
	g_autoptr(GVariant) fight = NULL;
	g_autoptr(GPtrArray) staged = NULL;
	GVariantDict dict;
	gboolean up;

	*out_windows = NULL;
	*out_fight = NULL;
	g_variant_dict_init(&dict, value);
	windows = g_variant_dict_lookup_value(&dict, "windows", G_VARIANT_TYPE("a{st}"));
	staged = g_ptr_array_new_with_free_func(bc_window_free);
	if (windows == NULL || !bc_windows_restore(staged, windows) || !g_variant_dict_lookup(&dict, "up", "b", &up)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the sea serpent part is not valid");
		return FALSE;
	}
	if (up) {
		fight = g_variant_dict_lookup_value(&dict, "fight", G_VARIANT_TYPE_VARDICT);
		if (fight == NULL) {
			g_variant_dict_clear(&dict);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the serpent's fight is missing");
			return FALSE;
		}
		*out_fight = lf_serpent_fight_new_from_state(self->catalogue, fight, error);
		if (*out_fight == NULL) {
			g_variant_dict_clear(&dict);
			return FALSE;
		}
	}
	g_variant_dict_clear(&dict);
	*out_windows = g_steal_pointer(&staged);
	return TRUE;
}

gboolean
lf_big_content_apply_serpent_strike(
	LfBigContent *self,
	guint         hull
){
	LfShip *ship;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	ship = helm_ship(self);
	if (ship == NULL)
		return FALSE;
	/* a strike never sinks a ship alone: one hull point is left */
	ship->hull = MAX(1.0, ship->hull - (gdouble)hull);
	return TRUE;
}
