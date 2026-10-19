/*
 * lf-naval.c - naval combat and boarding, living crews, sea lanes and
 * ambushes on crossings
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.2 (docs/sea/naval.org).  Re-derived from the described
 * behaviour of the Daggerfall Unity sea mods (Come Sail Away's fights,
 * Warm Ashes' ship ambushes; their licences are permissions, not open
 * licences): nothing of their code, numbers or art.  AI ships sail with
 * U15.1's laws (lf_ship_step(), the wind, the seabed); broadsides of
 * ballistae throw shots on real arcs; grapples take the player to the
 * boarded ship's deck (a custom interior) to fight her hands; a won
 * ship is a prize for the fleet or her cargo for the purse.  The
 * player's own hands have names, wages and morale.  Merchants sail sea
 * lanes between the port towns, and a crossing (Daggerfall's ship
 * travel, or a lane sailed at the helm) may be ambushed.
 */

#include "sea/lf-sea-private.h"
#include "sea/lf-naval-private.h"
#include "captain/lf-captain-private.h"
#include "save/lf-save-migrations-private.h"
#include "formats/lf-map-coords.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define NAVAL_DATA_KEY  "lf-naval"
#define NAVAL_OWNER     "naval"
#define UNITS           (LF_SHIP_DF_UNITS_PER_METRE)
/* the base reload of a broadside, seconds */
#define RELOAD_BASE     (10.0)
/* a shot's life before it is forgotten, seconds */
#define SHOT_LIFE       (14.0)
/* the guns' spread: elevation and bearing, degrees each way */
#define SPREAD_ELEVATION (0.7)
#define SPREAD_BEARING   (1.2)
/* the elevation laid with no mark on that side */
#define DEFAULT_RANGE   (120.0)
/* a mark counts within this many degrees of the beam */
#define MARK_ARC        (40.0)
/* the AI: the range it holds for a broadside, the range it fires from */
#define BROADSIDE_RANGE (180.0)
#define FIRE_RANGE      (330.0)
#define FIRE_ARC        (22.0)
/* AI ships further than this from the player are let go, metres */
#define DESPAWN_RANGE   (3000.0)
/* a lane's merchants come into being this near the player */
#define LANE_SPAWN      (1500.0)
#define LANE_DESPAWN    (2500.0)
/* the merchants' speed along a lane, metres a second */
#define LANE_SPEED      (4.5)
/* the port towns looked at around a pixel, the longest lane (pixels) */
#define SURVEY_REACH    (40)
#define LANE_MAX_PIXELS (60)
/* a sunk ship stays in sight this long, seconds */
#define SINK_SECONDS    (30.0)
/* the standard wage, gold a day */
#define WAGE            (2)
/* the morale of a fresh hand */
#define FRESH_MORALE    (60.0)
/* the gaps unit: the most lost lane merchants remembered */
#define LOST_MAX        (256)

G_DEFINE_ENUM_TYPE(LfNavalFaction, lf_naval_faction,
	G_DEFINE_ENUM_VALUE(LF_NAVAL_FACTION_MERCHANT, "merchant"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_FACTION_PIRATE, "pirate"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_FACTION_PRIVATEER, "privateer"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_FACTION_NAVY, "navy"))

G_DEFINE_ENUM_TYPE(LfNavalSide, lf_naval_side,
	G_DEFINE_ENUM_VALUE(LF_NAVAL_SIDE_PORT, "port"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_SIDE_STARBOARD, "starboard"))

G_DEFINE_ENUM_TYPE(LfNavalShot, lf_naval_shot,
	G_DEFINE_ENUM_VALUE(LF_NAVAL_SHOT_BOLT, "bolt"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_SHOT_CHAIN, "chain"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_SHOT_SCATTER, "scatter"))

G_DEFINE_ENUM_TYPE(LfNavalState, lf_naval_state,
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_SAILING, "sailing"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_ENGAGING, "engaging"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_FLEEING, "fleeing"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_GRAPPLED, "grappled"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_STRUCK, "struck"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_STATE_SUNK, "sunk"))

G_DEFINE_ENUM_TYPE(LfNavalPrize, lf_naval_prize,
	G_DEFINE_ENUM_VALUE(LF_NAVAL_PRIZE_SHIP, "ship"),
	G_DEFINE_ENUM_VALUE(LF_NAVAL_PRIZE_CARGO, "cargo"))

/* ================================================================== */
/* Small numbers                                                      */
/* ================================================================== */

/* murmur3's finalizer: a well-mixed 32-bit hash */
static gboolean interrupt_crossing(LfNaval *self, gint from_x, gint from_y, gint to_x, gint to_y,
                                   gboolean near_port, gint minutes_left, GError **error);
static gint day_number(LfNaval *self);
static LfShip *escort_target(LfNaval *self, LfNavalShip *ns, LfShip *helm);

/* the gaps unit: a course the captain set (lf_naval_set_course()) */
typedef struct {
	gdouble  x;
	gdouble  z;
	gboolean hold;
} Course;


static guint32
mix32(guint32 h)
{
	h ^= h >> 16;
	h *= 0x85ebca6bu;
	h ^= h >> 13;
	h *= 0xc2b2ae35u;
	h ^= h >> 16;
	return h;
}

static gdouble
unit_of(guint32 h)
{
	return (gdouble)(h & 0xffffffu) / (gdouble)0x1000000u;
}

static guint32
hash_string(
	guint32      h,
	const gchar *text
){
	const gchar *p;

	for (p = text != NULL ? text : ""; *p != '\0'; p++)
		h = mix32(h ^ (guint32)(guchar)*p) + 0x9e3779b9u;
	return h;
}

/* degrees in (-180, 180] */
static gdouble
angle_delta(gdouble a)
{
	a = fmod(a, 360.0);
	if (a > 180.0)
		a -= 360.0;
	else if (a <= -180.0)
		a += 360.0;
	return a;
}

static gdouble
wrap360(gdouble a)
{
	a = fmod(a, 360.0);
	return a < 0.0 ? a + 360.0 : a;
}

/* the heading (camera convention) from one world point towards another */
static gdouble
bearing_to(
	gdouble from_x,
	gdouble from_z,
	gdouble to_x,
	gdouble to_z
){
	gdouble east;
	gdouble north;

	east = (to_x - from_x) / UNITS;
	north = (to_z - from_z) / UNITS;
	if (east == 0.0 && north == 0.0)
		return 0.0;
	/* forward of heading h is (sin h, -cos h) in (east, north) */
	return wrap360(atan2(east, -north) * 180.0 / G_PI);
}

static gdouble
metres_between(
	gdouble ax,
	gdouble az,
	gdouble bx,
	gdouble bz
){
	return hypot(ax - bx, az - bz) / UNITS;
}

/* ================================================================== */
/* The laws                                                           */
/* ================================================================== */

guint
lf_naval_get_guns(LfShipClass klass)
{
	switch (klass) {
	case LF_SHIP_CLASS_SLOOP:
		return 1;
	case LF_SHIP_CLASS_COG:
		return 2;
	case LF_SHIP_CLASS_CARAVEL:
		return 3;
	case LF_SHIP_CLASS_CARRACK:
		return 5;
	case LF_SHIP_CLASS_ROWBOAT:
	default:
		return 0;
	}
}

gdouble
lf_naval_get_reload_seconds(
	LfShipClass klass,
	guint       crew,
	gdouble     morale
){
	guint guns;
	gdouble needed;
	gdouble manning;
	gdouble seconds;

	guns = lf_naval_get_guns(klass);
	if (guns == 0)
		return G_MAXDOUBLE;
	/* two hands to every gun of both sides; the player alone serves one
	 * gun's worth of a sloop */
	needed = (gdouble)(guns * 4u);
	manning = CLAMP(((gdouble)crew + 1.0) / needed, 0.25, 1.0);
	seconds = RELOAD_BASE / manning;
	if (!isfinite(morale))
		morale = 50.0;
	morale = CLAMP(morale, 0.0, 100.0);
	if (morale < 50.0)
		seconds *= 1.0 + (50.0 - morale) / 100.0;
	return seconds;
}

gdouble
lf_naval_solve_elevation(
	gdouble range,
	gdouble height,
	gdouble speed
){
	gdouble lo;
	gdouble hi;
	gdouble best;
	guint i;

	if (!isfinite(range) || !isfinite(height) || !isfinite(speed) || speed <= 0.0 || range < 0.0)
		return -1.0;
	/* the flight over flat water from @height: bisect the low arc
	 * between level (or lower) and 45 degrees, where reach peaks */
	lo = -20.0;
	hi = 45.0;
	{
		gdouble rad;
		gdouble vx;
		gdouble vy;
		gdouble reach;

		rad = hi * G_PI / 180.0;
		vx = speed * cos(rad);
		vy = speed * sin(rad);
		reach = vx * (vy + sqrt(vy * vy + 2.0 * LF_NAVAL_GRAVITY * MAX(height, 0.0))) / LF_NAVAL_GRAVITY;
		if (reach < range)
			return -1.0;
	}
	best = hi;
	for (i = 0; i < 48; i++) {
		gdouble mid;
		gdouble rad;
		gdouble vx;
		gdouble vy;
		gdouble disc;
		gdouble reach;

		mid = (lo + hi) * 0.5;
		rad = mid * G_PI / 180.0;
		vx = speed * cos(rad);
		vy = speed * sin(rad);
		disc = vy * vy + 2.0 * LF_NAVAL_GRAVITY * MAX(height, 0.0);
		reach = vx * (vy + sqrt(MAX(disc, 0.0))) / LF_NAVAL_GRAVITY;
		if (reach < range)
			lo = mid;
		else
			hi = mid;
		best = hi;
	}
	return MAX(best, 0.0);
}

gboolean
lf_naval_apply_hit(
	LfShipTable *table,
	LfShip      *ship,
	LfNavalShot  shot,
	gdouble      roll,
	gdouble     *rigging,
	guint       *crew
){
	gdouble hull_loss;
	gdouble stout;
	guint lost;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), FALSE);
	g_return_val_if_fail(ship != NULL && rigging != NULL && crew != NULL, FALSE);

	if (ship->state == LF_SHIP_STATE_WRECKED)
		return FALSE;
	if (!isfinite(roll))
		roll = 0.5;
	roll = CLAMP(roll, 0.0, 0.999999);
	/* a stouter hull turns part of a bolt (U15.1's hull upgrade) */
	stout = 1.0 / (1.0 + 0.2 * (gdouble)ship->upgrades[LF_SHIP_UPGRADE_HULL]);
	lost = 0;
	switch (shot) {
	case LF_NAVAL_SHOT_CHAIN:
		hull_loss = 3.0;
		*rigging = MAX(*rigging - 0.12, 0.0);
		break;
	case LF_NAVAL_SHOT_SCATTER:
		hull_loss = 2.0;
		lost = roll >= 0.75 ? 3u : 2u;
		break;
	case LF_NAVAL_SHOT_BOLT:
	default:
		hull_loss = 16.0 * stout;
		lost = roll < 0.25 ? 1u : 0u;
		break;
	}
	*crew = *crew > lost ? *crew - lost : 0u;
	ship->crew = *crew;
	ship->hull = MAX(ship->hull - hull_loss, 0.0);
	ship->sail = MIN(ship->sail, *rigging);
	if (ship->hull <= 0.0) {
		ship->state = LF_SHIP_STATE_WRECKED;
		ship->speed = 0.0;
		ship->sail = 0.0;
		return TRUE;
	}
	return FALSE;
}

/* the gaps unit: is the world point (@x, @z) within @ship's hull, as seen
 * from above (her type's length by beam round her position and heading)? */
static gboolean
point_in_hull(
	const LfShipType *type,
	const LfShip     *ship,
	gdouble           x,
	gdouble           z
){
	gdouble east;
	gdouble north;
	gdouble rad;
	gdouble along;
	gdouble across;

	east = (x - ship->world_x) / UNITS;
	north = (z - ship->world_z) / UNITS;
	rad = ship->heading * G_PI / 180.0;
	along = east * sin(rad) - north * cos(rad);
	across = -east * cos(rad) - north * sin(rad);
	return fabs(along) <= type->length * 0.5 && fabs(across) <= type->beam * 0.5;
}

/* a point of @ship @along metres from her middle, forward positive */
static void
hull_point(
	const LfShip *ship,
	gdouble       along,
	gdouble      *x,
	gdouble      *z
){
	gdouble rad;

	rad = ship->heading * G_PI / 180.0;
	*x = ship->world_x + sin(rad) * along * UNITS;
	*z = ship->world_z - cos(rad) * along * UNITS;
}

/* which of @a's points (bow 0, middle 1, stern 2) lies in @b's hull, -1 */
static gint
point_inside(
	const LfShipType *ta,
	const LfShip     *a,
	const LfShipType *tb,
	const LfShip     *b
){
	static const gdouble along[3] = { 0.5, 0.0, -0.5 };
	gint i;

	for (i = 0; i < 3; i++) {
		gdouble x;
		gdouble z;

		hull_point(a, along[i] * ta->length, &x, &z);
		if (point_in_hull(tb, b, x, z))
			return i;
	}
	return -1;
}

/* the hull a ram takes from @ship (a stouter hull less, as a bolt) */
static gboolean
ram_loss(
	LfShipTable *table,
	LfShip      *ship,
	gdouble      loss,
	gdouble     *out_loss
){
	loss /= 1.0 + 0.2 * (gdouble)ship->upgrades[LF_SHIP_UPGRADE_HULL];
	loss = MIN(loss, ship->hull);
	*out_loss = loss;
	ship->hull = MAX(ship->hull - loss, 0.0);
	(void)table;
	if (ship->hull <= 0.0) {
		ship->state = LF_SHIP_STATE_WRECKED;
		ship->speed = 0.0;
		ship->sail = 0.0;
		return TRUE;
	}
	return FALSE;
}

gboolean
lf_naval_collide(
	LfShipTable    *table,
	LfShip         *a,
	LfShip         *b,
	LfNavalContact *out
){
	const LfShipType *ta;
	const LfShipType *tb;
	LfShip *ships[2];
	gint in_b;
	gint in_a;
	gdouble dx;
	gdouble dz;
	gdouble d;
	guint step;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), FALSE);
	g_return_val_if_fail(a != NULL && b != NULL && out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	out->rammer = -1;
	if (a == b || a->state == LF_SHIP_STATE_WRECKED || b->state == LF_SHIP_STATE_WRECKED)
		return FALSE;
	ta = lf_ship_table_get_ship_type(table, a->klass);
	tb = lf_ship_table_get_ship_type(table, b->klass);
	if (ta == NULL || tb == NULL)
		return FALSE;
	/* far apart: nothing to test */
	if (metres_between(a->world_x, a->world_z, b->world_x, b->world_z) >
	    (ta->length + tb->length) * 0.5 + 1.0)
		return FALSE;
	in_b = point_inside(ta, a, tb, b);
	in_a = point_inside(tb, b, ta, a);
	if (in_b < 0 && in_a < 0)
		return FALSE;
	out->touching = TRUE;
	ships[0] = a;
	ships[1] = b;

	/* --- a ram: a bow inside the other hull, driven in fast enough --- */
	{
		gint r;

		for (r = 0; r < 2 && out->rammer < 0; r++) {
			LfShip *rammer;
			LfShip *rammed;
			gdouble ra;
			gdouble rb;
			gdouble closing;

			if ((r == 0 ? in_b : in_a) != 0)
				continue;
			rammer = ships[r];
			rammed = ships[1 - r];
			ra = rammer->heading * G_PI / 180.0;
			rb = rammed->heading * G_PI / 180.0;
			/* the bow's speed into her, along the rammer's heading */
			closing = rammer->speed - rammed->speed * (sin(ra) * sin(rb) + cos(ra) * cos(rb));
			if (closing >= LF_NAVAL_RAM_SPEED) {
				const LfShipType *tr;
				const LfShipType *td;
				gdouble share;
				gdouble loss;

				tr = r == 0 ? ta : tb;
				td = r == 0 ? tb : ta;
				share = tr->mass / MAX(tr->mass + td->mass, 1e-6);
				loss = LF_NAVAL_RAM_DAMAGE * closing * closing * 2.0 * share;
				out->rammer = r;
				out->closing = closing;
				out->sank[1 - r] = ram_loss(table, rammed, loss, &out->loss[1 - r]);
				out->sank[r] = ram_loss(table, rammer, loss * 0.25, &out->loss[r]);
				rammer->speed *= 0.2;
				rammed->speed *= 0.6;
			}
		}
	}

	/* --- parted along the line between them (a metre at a time) --- */
	dx = (b->world_x - a->world_x) / UNITS;
	dz = (b->world_z - a->world_z) / UNITS;
	d = sqrt(dx * dx + dz * dz);
	if (d < 1e-3) {
		dx = 1.0;
		dz = 0.0;
		d = 1.0;
	}
	dx /= d;
	dz /= d;
	for (step = 0; step < 64 && (point_inside(ta, a, tb, b) >= 0 || point_inside(tb, b, ta, a) >= 0);
	     step++) {
		a->world_x -= dx * 0.5 * UNITS;
		a->world_z -= dz * 0.5 * UNITS;
		b->world_x += dx * 0.5 * UNITS;
		b->world_z += dz * 0.5 * UNITS;
	}
	if (out->rammer < 0) {
		/* a bump: both lose some way */
		a->speed *= 0.7;
		b->speed *= 0.7;
	}
	return TRUE;
}

guint
lf_naval_resolve_melee(
	guint    own_crew,
	gdouble  own_morale,
	guint    enemy_crew,
	gdouble  enemy_morale,
	guint   *out_own_lost,
	guint   *out_enemy_lost
){
	gdouble own;
	gdouble enemy;
	gdouble share;
	guint own_lost;
	guint enemy_lost;

	own_morale = isfinite(own_morale) ? CLAMP(own_morale, 0.0, 100.0) : 50.0;
	enemy_morale = isfinite(enemy_morale) ? CLAMP(enemy_morale, 0.0, 100.0) : 50.0;
	own = (gdouble)own_crew * (0.5 + own_morale / 100.0);
	enemy = (gdouble)enemy_crew * (0.5 + enemy_morale / 100.0);
	own_lost = 0;
	enemy_lost = 0;
	if (own + enemy > 0.0) {
		share = own / (own + enemy);
		enemy_lost = (guint)floor((gdouble)enemy_crew * MIN(share, 0.9) + 0.5);
		own_lost = (guint)floor((gdouble)own_crew * MIN((1.0 - share) * 0.5, 0.6) + 0.5);
	}
	enemy_lost = MIN(enemy_lost, enemy_crew);
	own_lost = MIN(own_lost, own_crew);
	if (out_own_lost != NULL)
		*out_own_lost = own_lost;
	if (out_enemy_lost != NULL)
		*out_enemy_lost = enemy_lost;
	return enemy_crew - enemy_lost;
}

gboolean
lf_naval_roll_ambush(
	guint32 seed,
	guint32 key,
	gdouble chance
){
	if (!isfinite(chance) || chance <= 0.0)
		return FALSE;
	if (chance >= 1.0)
		return TRUE;
	return unit_of(mix32(mix32(seed ^ 0x51ed270bu) ^ key)) < chance;
}

/* ================================================================== */
/* Sea lanes                                                          */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfSeaLane, lf_sea_lane, lf_sea_lane_ref, lf_sea_lane_unref)

/* the world middle of a map pixel */
static void
pixel_middle(
	gint     map_x,
	gint     map_y,
	gdouble *world_x,
	gdouble *world_z
){
	gint ox;
	gint oz;

	lf_map_coords_map_pixel_to_world_coord(map_x, map_y, &ox, &oz);
	*world_x = (gdouble)ox + 16384.0;
	*world_z = (gdouble)oz + 16384.0;
}

LfSeaLane *
lf_sea_lane_new(
	const gchar *from_name,
	gint         from_map_x,
	gint         from_map_y,
	const gchar *to_name,
	gint         to_map_x,
	gint         to_map_y
){
	LfSeaLane *self;
	gdouble km;

	self = g_new0(LfSeaLane, 1);
	self->ref_count = 1;
	/* the lower pixel first: the same pair is the same lane */
	if (to_map_y < from_map_y || (to_map_y == from_map_y && to_map_x < from_map_x)) {
		const gchar *name;
		gint t;

		name = from_name;
		from_name = to_name;
		to_name = name;
		t = from_map_x;
		from_map_x = to_map_x;
		to_map_x = t;
		t = from_map_y;
		from_map_y = to_map_y;
		to_map_y = t;
	}
	self->id = g_strdup_printf("%d,%d-%d,%d", from_map_x, from_map_y, to_map_x, to_map_y);
	self->from_name = g_strdup(from_name != NULL ? from_name : "");
	self->to_name = g_strdup(to_name != NULL ? to_name : "");
	self->from_map_x = from_map_x;
	self->from_map_y = from_map_y;
	self->to_map_x = to_map_x;
	self->to_map_y = to_map_y;
	pixel_middle(from_map_x, from_map_y, &self->from_x, &self->from_z);
	pixel_middle(to_map_x, to_map_y, &self->to_x, &self->to_z);
	km = lf_sea_lane_get_length(self) / 1000.0;
	self->merchants = (guint)CLAMP((gint)floor(km / 8.0), 1, 4);
	return self;
}

LfSeaLane *
lf_sea_lane_ref(LfSeaLane *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_sea_lane_unref(LfSeaLane *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->id);
	g_free(self->from_name);
	g_free(self->to_name);
	g_free(self);
}

gdouble
lf_sea_lane_get_length(const LfSeaLane *self)
{
	g_return_val_if_fail(self != NULL, 0.0);
	return metres_between(self->from_x, self->from_z, self->to_x, self->to_z);
}

gboolean
lf_sea_lane_get_merchant(
	const LfSeaLane *self,
	guint32          seed,
	guint            index,
	gdouble          clock,
	gdouble         *out_x,
	gdouble         *out_z,
	gdouble         *out_heading
){
	gdouble length;
	gdouble period;
	gdouble phase;
	gdouble s;
	gdouble t;
	gboolean back;

	g_return_val_if_fail(self != NULL, FALSE);

	if (index >= self->merchants)
		return FALSE;
	length = MAX(lf_sea_lane_get_length(self), 1.0);
	/* there and back is one period; each merchant starts at its own
	 * hashed point of it */
	period = 2.0 * length / LANE_SPEED;
	phase = unit_of(mix32(hash_string(seed ^ 0x7a3ce1u, self->id) + index * 0x632be5abu));
	if (!isfinite(clock))
		clock = 0.0;
	s = fmod(clock / period + phase, 1.0);
	if (s < 0.0)
		s += 1.0;
	back = s >= 0.5;
	t = back ? 2.0 - 2.0 * s : 2.0 * s;
	if (out_x != NULL)
		*out_x = self->from_x + (self->to_x - self->from_x) * t;
	if (out_z != NULL)
		*out_z = self->from_z + (self->to_z - self->from_z) * t;
	if (out_heading != NULL)
		*out_heading = back ? bearing_to(self->to_x, self->to_z, self->from_x, self->from_z) :
		               bearing_to(self->from_x, self->from_z, self->to_x, self->to_z);
	return TRUE;
}

guint64
lf_sea_lane_get_voyage(
	const LfSeaLane *self,
	guint32          seed,
	guint            index,
	gdouble          clock
){
	gdouble length;
	gdouble period;
	gdouble phase;
	gdouble v;

	g_return_val_if_fail(self != NULL, 0);

	length = MAX(lf_sea_lane_get_length(self), 1.0);
	period = 2.0 * length / LANE_SPEED;
	phase = unit_of(mix32(hash_string(seed ^ 0x7a3ce1u, self->id) + index * 0x632be5abu));
	if (!isfinite(clock))
		clock = 0.0;
	v = floor(clock / period + phase);
	return v > 0.0 ? (guint64)v : 0u;
}

gdouble
lf_sea_lane_get_distance(
	const LfSeaLane *self,
	gdouble          world_x,
	gdouble          world_z
){
	gdouble ax;
	gdouble az;
	gdouble bx;
	gdouble bz;
	gdouble len2;
	gdouble t;

	g_return_val_if_fail(self != NULL, G_MAXDOUBLE);
	ax = self->to_x - self->from_x;
	az = self->to_z - self->from_z;
	bx = world_x - self->from_x;
	bz = world_z - self->from_z;
	len2 = ax * ax + az * az;
	t = len2 > 0.0 ? CLAMP((ax * bx + az * bz) / len2, 0.0, 1.0) : 0.0;
	return metres_between(self->from_x + ax * t, self->from_z + az * t, world_x, world_z);
}

/* the sea share of the pixels strictly between a lane's ends */
static gboolean
lane_over_sea(
	const LfSeaPort *a,
	const LfSeaPort *b,
	LfSeaPixelFunc   is_sea,
	gpointer         user_data
){
	gint steps;
	gint sea;
	gint looked;
	gint i;
	gint last_x;
	gint last_y;

	steps = MAX(ABS(b->map_x - a->map_x), ABS(b->map_y - a->map_y));
	sea = 0;
	looked = 0;
	last_x = a->map_x;
	last_y = a->map_y;
	for (i = 1; i < steps; i++) {
		gint x;
		gint y;

		x = a->map_x + (gint)floor((gdouble)(b->map_x - a->map_x) * (gdouble)i / (gdouble)steps + 0.5);
		y = a->map_y + (gint)floor((gdouble)(b->map_y - a->map_y) * (gdouble)i / (gdouble)steps + 0.5);
		if ((x == last_x && y == last_y) || (x == b->map_x && y == b->map_y))
			continue;
		last_x = x;
		last_y = y;
		looked++;
		if (is_sea(x, y, user_data))
			sea++;
	}
	/* neighbours across a strait: nothing between them to ask */
	return looked == 0 || sea * 2 >= looked;
}

GPtrArray *
lf_sea_lanes_build(
	const LfSeaPort *ports,
	guint            n_ports,
	gint             max_pixels,
	LfSeaPixelFunc   is_sea,
	gpointer         user_data
){
	g_autoptr(GHashTable) seen = NULL;
	GPtrArray *lanes;
	guint i;

	g_return_val_if_fail(ports != NULL || n_ports == 0, NULL);

	lanes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_lane_unref);
	seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (i = 0; i < n_ports; i++) {
		guint best[2];
		gdouble best_d[2];
		guint j;
		guint k;

		/* the two nearest ports within reach */
		best[0] = best[1] = G_MAXUINT;
		best_d[0] = best_d[1] = G_MAXDOUBLE;
		for (j = 0; j < n_ports; j++) {
			gdouble d;

			if (j == i || (ports[j].map_x == ports[i].map_x && ports[j].map_y == ports[i].map_y))
				continue;
			d = hypot((gdouble)(ports[j].map_x - ports[i].map_x), (gdouble)(ports[j].map_y - ports[i].map_y));
			if (d > (gdouble)max_pixels)
				continue;
			if (d < best_d[0]) {
				best[1] = best[0];
				best_d[1] = best_d[0];
				best[0] = j;
				best_d[0] = d;
			} else if (d < best_d[1]) {
				best[1] = j;
				best_d[1] = d;
			}
		}
		for (k = 0; k < 2; k++) {
			LfSeaLane *lane;

			if (best[k] == G_MAXUINT)
				continue;
			if (is_sea != NULL && !lane_over_sea(&ports[i], &ports[best[k]], is_sea, user_data))
				continue;
			lane = lf_sea_lane_new(ports[i].name, ports[i].map_x, ports[i].map_y, ports[best[k]].name,
			                       ports[best[k]].map_x, ports[best[k]].map_y);
			if (g_hash_table_contains(seen, lane->id)) {
				lf_sea_lane_unref(lane);
				continue;
			}
			g_hash_table_add(seen, g_strdup(lane->id));
			g_ptr_array_add(lanes, lane);
		}
	}
	return lanes;
}

/* ================================================================== */
/* Crews                                                              */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfCrewMember, lf_crew_member, lf_crew_member_ref, lf_crew_member_unref)

LfCrewMember *
lf_crew_member_new(
	const gchar *name,
	gdouble      morale
){
	LfCrewMember *self;

	self = g_new0(LfCrewMember, 1);
	self->ref_count = 1;
	self->name = g_strdup(name != NULL ? name : "");
	self->morale = isfinite(morale) ? CLAMP(morale, 0.0, 100.0) : FRESH_MORALE;
	self->wage = WAGE;
	return self;
}

LfCrewMember *
lf_crew_member_ref(LfCrewMember *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_crew_member_unref(LfCrewMember *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->name);
	g_free(self);
}

gchar *
lf_crew_member_make_name(
	guint32 seed,
	guint   index
){
	static const gchar * const heads[] = {
		"Bran", "Kett", "Ulm", "Mor", "Sev", "Tor", "Ilv", "Dag", "Rel", "Oth", "Fen", "Gar",
		"Hal", "Jor", "Lys", "Nem", "Pell", "Quin", "Ros", "Vel"
	};
	static const gchar * const tails[] = {
		"an", "ic", "or", "ena", "ith", "us", "ard", "ia", "en", "olf", "a", "ys"
	};
	static const gchar * const families[] = {
		"Saltwake", "Brinehand", "Tarrow", "Keelwright", "Gullmere", "Ropewell", "Driftmoor",
		"Seaholt", "Ankerby", "Wavecrest", "Foamridge", "Stormley"
	};
	guint32 h;

	h = mix32(seed ^ mix32(index * 0x9e3779b9u + 0x2545f491u));
	return g_strdup_printf("%s%s %s", heads[h % G_N_ELEMENTS(heads)],
	                       tails[(h >> 8) % G_N_ELEMENTS(tails)], families[(h >> 16) % G_N_ELEMENTS(families)]);
}

/* ================================================================== */
/* Naval ships                                                        */
/* ================================================================== */

G_DEFINE_BOXED_TYPE(LfNavalShip, lf_naval_ship, lf_naval_ship_ref, lf_naval_ship_unref)

static LfNavalShip *
naval_ship_new(LfShip *ship)
{
	LfNavalShip *self;

	self = g_new0(LfNavalShip, 1);
	self->ref_count = 1;
	self->ship = ship;
	self->morale = 50.0;
	self->rigging = 1.0;
	self->tack = 1;
	return self;
}

LfNavalShip *
lf_naval_ship_ref(LfNavalShip *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_naval_ship_unref(LfNavalShip *self)
{
	if (self == NULL || !g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_clear_pointer(&self->ship, lf_ship_unref);
	g_free(self->lane);
	g_free(self);
}

gboolean
lf_naval_ship_is_hostile(
	const LfNavalShip *self,
	gboolean           infamous
){
	g_return_val_if_fail(self != NULL, FALSE);

	if (self->state == LF_NAVAL_STATE_STRUCK || self->state == LF_NAVAL_STATE_SUNK)
		return FALSE;
	if (self->state == LF_NAVAL_STATE_ENGAGING || self->state == LF_NAVAL_STATE_GRAPPLED)
		return TRUE;
	switch (self->faction) {
	case LF_NAVAL_FACTION_PIRATE:
	case LF_NAVAL_FACTION_PRIVATEER:
		return self->state != LF_NAVAL_STATE_FLEEING;
	case LF_NAVAL_FACTION_NAVY:
		return infamous && self->state != LF_NAVAL_STATE_FLEEING;
	case LF_NAVAL_FACTION_MERCHANT:
	default:
		return FALSE;
	}
}

/* ================================================================== */
/* LfNaval                                                            */
/* ================================================================== */

/*
 * M15 (U15.4): LfNaval is an LfSeaObjectiveSource, so U15.3's Captain's
 * Sea hears its fights (lf_captain_add_objective_source(), wired by the
 * session): the first blow the player lands on a ship (a broadside's
 * hit or the grapples) is "ship-attacked", every naval ship that goes
 * down is "ship-sunk".  Pirates and privateers (both attack on sight)
 * are the pirates of the contracts and the letters; merchants and the
 * navy fly the flag of the region of the town nearest them.
 */
static const gchar *
naval_objective_get_name(LfSeaObjectiveSource *source)
{
	(void)source;
	return "naval combat";
}

static void
naval_objective_iface_init(LfSeaObjectiveSourceInterface *iface)
{
	iface->get_name = naval_objective_get_name;
}

G_DEFINE_FINAL_TYPE_WITH_CODE(LfNaval, lf_naval, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_SEA_OBJECTIVE_SOURCE, naval_objective_iface_init))

enum {
	SIGNAL_CHANGED,
	SIGNAL_PRIZE_OFFERED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
fleet_state_free(gpointer data)
{
	LfNavalFleetState *state;

	state = (LfNavalFleetState *)data;
	g_clear_pointer(&state->roster, g_ptr_array_unref);
	g_free(state);
}

static LfNavalFleetState *
fleet_state_new(void)
{
	LfNavalFleetState *state;

	state = g_new0(LfNavalFleetState, 1);
	state->roster = g_ptr_array_new_with_free_func((GDestroyNotify)lf_crew_member_unref);
	state->rigging = 1.0;
	return state;
}

/* a town of the maps, read once for the lanes' survey */
typedef struct {
	gchar *name;
	guint  region;
	guint  location;
	gint   map_x;
	gint   map_y;
} TownRef;

static void
town_ref_clear(gpointer data)
{
	g_free(((TownRef *)data)->name);
}

static void
lf_naval_dispose(GObject *object)
{
	LfNaval *self;

	self = LF_NAVAL(object);
	if (self->hooks != NULL) {
		lf_hook_bus_disconnect_owner(self->hooks, self->owner);
		g_clear_object(&self->hooks);
	}
	if (self->travel != NULL) {
		g_clear_signal_handler(&self->travel_id, self->travel);
		g_object_remove_weak_pointer(self->travel, (gpointer *)&self->travel);
		self->travel = NULL;
	}
	if (self->sea != NULL) {
		g_clear_signal_handler(&self->sea_changed_id, self->sea);
		if (self->sea->helm_input_data == (gpointer)self) {
			self->sea->helm_input = NULL;
			self->sea->helm_input_data = NULL;
		}
		g_clear_object(&self->sea);
	}
	g_clear_object(&self->config);
	if (self->session != NULL) {
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
		self->session = NULL;
	}
	G_OBJECT_CLASS(lf_naval_parent_class)->dispose(object);
}

static void
lf_naval_finalize(GObject *object)
{
	LfNaval *self;

	self = LF_NAVAL(object);
	g_clear_pointer(&self->ships, g_ptr_array_unref);
	g_clear_pointer(&self->shots, g_array_unref);
	g_clear_pointer(&self->fleet, g_hash_table_unref);
	g_clear_pointer(&self->fighters, g_array_unref);
	g_clear_pointer(&self->prizes, g_array_unref);
	g_clear_pointer(&self->lanes, g_ptr_array_unref);
	g_clear_pointer(&self->surveyed, g_hash_table_unref);
	g_clear_pointer(&self->ports, g_hash_table_unref);
	g_clear_pointer(&self->towns, g_array_unref);
	g_clear_pointer(&self->lost, g_hash_table_unref);
	g_clear_pointer(&self->courses, g_hash_table_unref);
	g_free(self->owner);
	G_OBJECT_CLASS(lf_naval_parent_class)->finalize(object);
}

static void
lf_naval_class_init(LfNavalClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->dispose = lf_naval_dispose;
	object_class->finalize = lf_naval_finalize;

	/**
	 * LfNaval::changed:
	 * @naval: the naval state
	 *
	 * A ship came, went, engaged, struck or sank; a boarding began or
	 * ended; a prize was taken.
	 */
	signals[SIGNAL_CHANGED] = g_signal_new("changed", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                       NULL, NULL, NULL, G_TYPE_NONE, 0);

	/**
	 * LfNaval::prize-offered:
	 * @naval: the naval state
	 * @id: the won ship's naval id
	 *
	 * A boarding was won: lf_naval_claim_prize() takes her or her cargo
	 * (the windowed game asks with a message box).
	 */
	signals[SIGNAL_PRIZE_OFFERED] = g_signal_new("prize-offered", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                             0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lf_naval_init(LfNaval *self)
{
	self->ships = g_ptr_array_new_with_free_func((GDestroyNotify)lf_naval_ship_unref);
	self->next_id = 1;
	self->shots = g_array_new(FALSE, TRUE, sizeof(LfNavalProjectile));
	self->fleet = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, fleet_state_free);
	self->fighters = g_array_new(FALSE, TRUE, sizeof(guint64));
	self->prizes = g_array_new(FALSE, TRUE, sizeof(guint));
	self->lanes = g_ptr_array_new_with_free_func((GDestroyNotify)lf_sea_lane_unref);
	self->surveyed = g_hash_table_new(g_direct_hash, g_direct_equal);
	self->ports = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	self->towns = g_array_new(FALSE, TRUE, sizeof(TownRef));
	g_array_set_clear_func(self->towns, town_ref_clear);
	self->rng = 0x2545f491u;
	self->last_day = -1;
	self->crossing_cut = -1;
	self->lost = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->courses = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
}

/* ================================================================== */
/* Helpers                                                            */
/* ================================================================== */

gboolean
lf_naval_config_bool(
	LfNaval     *self,
	const gchar *name
){
	gboolean value;

	if (self->config == NULL)
		return FALSE;
	value = FALSE;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static gdouble
config_double(
	LfNaval     *self,
	const gchar *name,
	gdouble      fallback
){
	gdouble value;

	if (self->config == NULL)
		return fallback;
	value = fallback;
	g_object_get(self->config, name, &value, NULL);
	return value;
}

static gboolean
sailing(LfNaval *self)
{
	return self->sea != NULL && lf_sea_is_enabled(self->sea);
}

gboolean
lf_naval_is_enabled(LfNaval *self)
{
	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);
	return sailing(self) && lf_naval_config_bool(self, "sea-combat");
}

static gboolean
lanes_enabled(LfNaval *self)
{
	return sailing(self) && lf_naval_config_bool(self, "sea-lanes");
}

static gboolean
crews_enabled(LfNaval *self)
{
	return sailing(self) && lf_naval_config_bool(self, "sea-living-crews");
}

static void
emit_changed(LfNaval *self)
{
	g_signal_emit(self, signals[SIGNAL_CHANGED], 0);
}

static void
say(
	LfNaval     *self,
	const gchar *text
){
	if (self->session != NULL && text != NULL)
		lf_session_post_message(self->session, text);
}

/* xorshift32: the guns' spread and the hits' luck, saved with the state */
static gdouble
next_unit(LfNaval *self)
{
	guint32 x;

	x = self->rng != 0 ? self->rng : 0x2545f491u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	self->rng = x;
	return unit_of(mix32(x));
}

static guint32
seed_of(LfNaval *self)
{
	return self->session != NULL ? lf_session_get_seed(self->session) : 0u;
}

static LfShipTable *
table_of(LfNaval *self)
{
	return self->sea != NULL ? lf_sea_get_table(self->sea) : NULL;
}

LfShip *
lf_naval_helm_ship(LfNaval *self)
{
	guint id;

	if (self->sea == NULL)
		return NULL;
	id = lf_sea_get_helm_ship(self->sea);
	return id != 0 ? lf_sea_find_ship(self->sea, id) : NULL;
}

/* the depth of water for lf_ship_step() */
static gdouble
water_depth(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	return lf_sea_get_depth(LF_SEA(user_data), world_x, world_z);
}

static const gchar *
nick_of(
	GType type,
	gint  value
){
	GEnumClass *klass;
	GEnumValue *found;

	klass = (GEnumClass *)g_type_class_ref(type);
	found = g_enum_get_value(klass, value);
	g_type_class_unref(klass);
	return found != NULL ? found->value_nick : "";
}

static const gchar *
faction_word(LfNavalFaction faction)
{
	switch (faction) {
	case LF_NAVAL_FACTION_PIRATE:
		return "pirate";
	case LF_NAVAL_FACTION_PRIVATEER:
		return "privateer";
	case LF_NAVAL_FACTION_NAVY:
		return "navy";
	case LF_NAVAL_FACTION_MERCHANT:
	default:
		return "merchant";
	}
}

/* ================================================================== */
/* The player's crews                                                 */
/* ================================================================== */

static LfNavalFleetState *
fleet_state(
	LfNaval *self,
	guint    fleet_id
){
	LfNavalFleetState *state;

	state = (LfNavalFleetState *)g_hash_table_lookup(self->fleet, GUINT_TO_POINTER(fleet_id));
	if (state == NULL) {
		state = fleet_state_new();
		g_hash_table_insert(self->fleet, GUINT_TO_POINTER(fleet_id), state);
	}
	return state;
}

/* every ship of the fleet has a roster as long as her crew */
static void
reconcile_crews(LfNaval *self)
{
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GList) keys = NULL;
	GList *l;
	guint i;

	if (self->sea == NULL)
		return;
	ships = lf_sea_get_ships(self->sea);
	for (i = 0; i < ships->len; i++) {
		LfNavalFleetState *state;
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(ships, i);
		state = fleet_state(self, ship->id);
		while (state->roster->len < ship->crew) {
			g_autofree gchar *name = NULL;

			name = lf_crew_member_make_name(seed_of(self), self->names++);
			g_ptr_array_add(state->roster, lf_crew_member_new(name, FRESH_MORALE));
		}
		if (state->roster->len > ship->crew)
			g_ptr_array_set_size(state->roster, ship->crew);
	}
	keys = g_hash_table_get_keys(self->fleet);
	for (l = keys; l != NULL; l = l->next) {
		if (lf_sea_find_ship(self->sea, GPOINTER_TO_UINT(l->data)) == NULL)
			g_hash_table_remove(self->fleet, l->data);
	}
}

static void
on_sea_changed(
	LfSea    *sea,
	gpointer  user_data
){
	(void)sea;
	reconcile_crews(LF_NAVAL(user_data));
}

GPtrArray *
lf_naval_get_crew(
	LfNaval *self,
	guint    fleet_id
){
	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	if (self->sea == NULL || lf_sea_find_ship(self->sea, fleet_id) == NULL)
		return NULL;
	reconcile_crews(self);
	return fleet_state(self, fleet_id)->roster;
}

gdouble
lf_naval_get_morale(
	LfNaval *self,
	guint    fleet_id
){
	GPtrArray *roster;
	gdouble sum;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), 50.0);

	roster = lf_naval_get_crew(self, fleet_id);
	if (roster == NULL || roster->len == 0)
		return 50.0;
	sum = 0.0;
	for (i = 0; i < roster->len; i++)
		sum += ((LfCrewMember *)g_ptr_array_index(roster, i))->morale;
	return sum / (gdouble)roster->len;
}

void
lf_naval_change_morale(
	LfNaval *self,
	guint    fleet_id,
	gdouble  amount
){
	GPtrArray *roster;
	guint i;

	g_return_if_fail(LF_IS_NAVAL(self));

	roster = lf_naval_get_crew(self, fleet_id);
	if (roster == NULL || !isfinite(amount))
		return;
	for (i = 0; i < roster->len; i++) {
		LfCrewMember *hand;

		hand = (LfCrewMember *)g_ptr_array_index(roster, i);
		hand->morale = CLAMP(hand->morale + amount, 0.0, 100.0);
	}
}

/* @lost hands of a fleet ship fall (the last signed first) */
static void
fleet_lose_hands(
	LfNaval *self,
	LfShip  *ship,
	guint    lost
){
	LfNavalFleetState *state;

	if (lost == 0)
		return;
	ship->crew = ship->crew > lost ? ship->crew - lost : 0u;
	state = fleet_state(self, ship->id);
	if (state->roster->len > ship->crew)
		g_ptr_array_set_size(state->roster, ship->crew);
	lf_naval_change_morale(self, ship->id, -3.0 * (gdouble)lost);
}

gint
lf_naval_pay_wages(LfNaval *self)
{
	g_autoptr(GPtrArray) ships = NULL;
	LfPlayer *player;
	gint paid;
	gint gold;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	if (self->sea == NULL)
		return 0;
	reconcile_crews(self);
	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	gold = player != NULL ? lf_entity_get_gold(LF_ENTITY(player)) : 0;
	paid = 0;
	ships = lf_sea_get_ships(self->sea);
	for (i = 0; i < ships->len; i++) {
		LfNavalFleetState *state;
		LfShip *ship;
		guint deserted;
		guint k;

		ship = (LfShip *)g_ptr_array_index(ships, i);
		state = fleet_state(self, ship->id);
		for (k = 0; k < state->roster->len; k++) {
			LfCrewMember *hand;

			hand = (LfCrewMember *)g_ptr_array_index(state->roster, k);
			hand->days++;
			if (gold - paid >= hand->wage) {
				paid += hand->wage;
				hand->unpaid = 0;
				/* paid: content, drifting towards a steady 70 */
				if (hand->morale < 70.0)
					hand->morale = MIN(hand->morale + 2.0, 70.0);
			} else {
				hand->unpaid++;
				hand->morale = MAX(hand->morale - 15.0, 0.0);
			}
		}
		/* in port, the unhappiest walk off */
		if (ship->state != LF_SHIP_STATE_BERTHED)
			continue;
		deserted = 0;
		for (k = state->roster->len; k > 0; k--) {
			LfCrewMember *hand;

			hand = (LfCrewMember *)g_ptr_array_index(state->roster, k - 1);
			if (hand->morale < 20.0) {
				g_ptr_array_remove_index(state->roster, k - 1);
				deserted++;
			}
		}
		if (deserted > 0) {
			g_autofree gchar *line = NULL;

			ship->crew = state->roster->len;
			line = g_strdup_printf("%u of the %s's hands desert her.", deserted, ship->name);
			say(self, line);
		}
	}
	if (player != NULL && paid > 0)
		lf_entity_set_gold(LF_ENTITY(player), gold - paid);
	return paid;
}

/* ================================================================== */
/* Ships                                                              */
/* ================================================================== */

GPtrArray *
lf_naval_get_ships(LfNaval *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	out = g_ptr_array_new_full(self->ships->len, (GDestroyNotify)lf_naval_ship_unref);
	for (i = 0; i < self->ships->len; i++)
		g_ptr_array_add(out, lf_naval_ship_ref((LfNavalShip *)g_ptr_array_index(self->ships, i)));
	return out;
}

LfNavalShip *
lf_naval_find_ship(
	LfNaval *self,
	guint    id
){
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->id == id)
			return ns;
	}
	return NULL;
}

gboolean
lf_naval_remove_ship(
	LfNaval *self,
	guint    id
){
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);

	for (i = 0; i < self->ships->len; i++) {
		if (((LfNavalShip *)g_ptr_array_index(self->ships, i))->id == id) {
			g_ptr_array_remove_index(self->ships, i);
			if (self->prize == id)
				self->prize = 0;
			emit_changed(self);
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
lf_naval_is_infamous(LfNaval *self)
{
	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);
	return self->infamous;
}

/* a naval ship's name: her faction's word and her type, hashed apart */
static gchar *
make_ship_name(
	LfNaval        *self,
	LfNavalFaction  faction,
	guint           id
){
	static const gchar * const firsts[] = {
		"Grey", "Salt", "Black", "Red", "Swift", "Iron", "Gilded", "Silent", "Crimson", "Northern",
		"Bold", "Lucky"
	};
	static const gchar * const seconds[] = {
		"Gull", "Kraken", "Widow", "Herald", "Petrel", "Maiden", "Lantern", "Serpent", "Tide",
		"Albatross", "Fortune", "Wake"
	};
	guint32 h;

	h = mix32(seed_of(self) ^ mix32(id * 0x45d9f3bu + (guint32)faction));
	return g_strdup_printf("%s %s", firsts[h % G_N_ELEMENTS(firsts)], seconds[(h >> 8) % G_N_ELEMENTS(seconds)]);
}

static void
emit_engaged(
	LfNaval     *self,
	LfNavalShip *ns,
	const gchar *reason
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *line = NULL;

	ns->state = LF_NAVAL_STATE_ENGAGING;
	line = g_strdup_printf("The %s %s %s bears down on you!", faction_word(ns->faction),
	                       nick_of(LF_TYPE_SHIP_CLASS, (gint)ns->ship->klass), ns->ship->name);
	say(self, line);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_NAVAL_ENGAGED);
		lf_hook_event_set_int(event, "ship-id", ns->id);
		lf_hook_event_set_string(event, "faction", nick_of(LF_TYPE_NAVAL_FACTION, (gint)ns->faction));
		lf_hook_event_set_string(event, "class", nick_of(LF_TYPE_SHIP_CLASS, (gint)ns->ship->klass));
		lf_hook_event_set_string(event, "name", ns->ship->name);
		lf_hook_event_set_string(event, "reason", reason);
		lf_hook_bus_emit(self->hooks, event);
	}
	emit_changed(self);
}

static gdouble
helm_distance(
	LfNaval     *self,
	LfNavalShip *ns
){
	LfShip *helm;

	helm = lf_naval_helm_ship(self);
	if (helm == NULL)
		return G_MAXDOUBLE;
	return metres_between(helm->world_x, helm->world_z, ns->ship->world_x, ns->ship->world_z);
}

static gint
cargo_value_for(
	LfNaval          *self,
	LfNavalFaction    faction,
	const LfShipType *type,
	guint             id
){
	gdouble value;

	value = (gdouble)type->price * 0.06;
	switch (faction) {
	case LF_NAVAL_FACTION_MERCHANT:
		value *= 2.0;
		break;
	case LF_NAVAL_FACTION_PIRATE:
		value *= 1.2;
		break;
	case LF_NAVAL_FACTION_NAVY:
		value *= 0.5;
		break;
	case LF_NAVAL_FACTION_PRIVATEER:
	default:
		break;
	}
	value *= 0.75 + 0.5 * unit_of(mix32(seed_of(self) ^ (id * 0x27d4eb2du)));
	return (gint)floor(value);
}

/* lf_naval_spawn_ship() with the reason a hostile ship engages for */
static guint
spawn_ship(
	LfNaval        *self,
	LfNavalFaction  faction,
	LfShipClass     klass,
	gdouble         world_x,
	gdouble         world_z,
	gdouble         heading,
	const gchar    *reason,
	GError        **error
){
	g_autofree gchar *name = NULL;
	const LfShipType *type;
	LfNavalShip *ns;
	LfShipTable *table;
	LfShip *ship;
	gdouble depth;
	guint id;

	table = table_of(self);
	if (!sailing(self) || table == NULL || (faction != LF_NAVAL_FACTION_MERCHANT && !lf_naval_is_enabled(self))) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Naval combat is off (sea.combat in the options).");
		return 0;
	}
	if ((guint)klass >= LF_SHIP_CLASS_COUNT || !isfinite(world_x) || !isfinite(world_z) || !isfinite(heading)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: no such ship or place");
		return 0;
	}
	if (lf_sea_plan(self->sea) == NULL || lf_sea_get_seabed(self->sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no sea here.");
		return 0;
	}
	type = lf_ship_table_get_ship_type(table, klass);
	id = self->next_id++;
	name = make_ship_name(self, faction, id);
	ship = lf_ship_new(table, klass, name);
	depth = lf_sea_get_depth(self->sea, world_x, world_z);
	if (depth < lf_ship_get_draft(table, ship) + 1.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The water there is too shallow for a %s.", type->name);
		lf_ship_unref(ship);
		return 0;
	}
	ship->id = id;
	ship->state = LF_SHIP_STATE_SAILING;
	ship->world_x = world_x;
	ship->world_z = world_z;
	ship->heading = wrap360(heading);
	ship->sail = type->rig != LF_SHIP_RIG_NONE ? 1.0 : 0.0;
	/* her hands: a navy ship is fully manned, others three in five and up */
	if (faction == LF_NAVAL_FACTION_NAVY)
		ship->crew = type->crew_max;
	else
		ship->crew = type->crew_min + (guint)floor((gdouble)(type->crew_max - type->crew_min) *
		                                           (0.6 + 0.4 * unit_of(mix32(id ^ seed_of(self)))));
	ns = naval_ship_new(ship);
	ns->id = id;
	ns->faction = faction;
	ns->state = LF_NAVAL_STATE_SAILING;
	ns->morale = faction == LF_NAVAL_FACTION_NAVY ? 65.0 : faction == LF_NAVAL_FACTION_MERCHANT ? 40.0 : 55.0;
	ns->cargo_value = cargo_value_for(self, faction, type, id);
	g_ptr_array_add(self->ships, ns);
	if (lf_naval_ship_is_hostile(ns, self->infamous) && lf_naval_is_enabled(self) &&
	    (g_strcmp0(reason, "ambush") == 0 || helm_distance(self, ns) <= LF_NAVAL_ENGAGE_RANGE))
		emit_engaged(self, ns, reason != NULL ? reason : "intercept");
	else
		emit_changed(self);
	return id;
}

guint
lf_naval_spawn_ship(
	LfNaval        *self,
	LfNavalFaction  faction,
	LfShipClass     klass,
	gdouble         world_x,
	gdouble         world_z,
	gdouble         heading,
	GError        **error
){
	g_return_val_if_fail(LF_IS_NAVAL(self), 0);
	return spawn_ship(self, faction, klass, world_x, world_z, heading, "intercept", error);
}

/* the vessel Captain's Sea knows a naval faction as */
static LfSeaVessel
vessel_of(gint faction)
{
	switch (faction) {
	case LF_NAVAL_FACTION_MERCHANT:
		return LF_SEA_VESSEL_MERCHANT;
	case LF_NAVAL_FACTION_NAVY:
		return LF_SEA_VESSEL_NAVY;
	case LF_NAVAL_FACTION_PIRATE:
	case LF_NAVAL_FACTION_PRIVATEER:
	default:
		return LF_SEA_VESSEL_PIRATE;
	}
}

static void read_towns(LfNaval *self, LfMapsFile *maps);

/* the region whose flag a ship flies: the region of the town nearest
 * her (within FLAG_REACH map pixels); -1 for pirates, off the map or
 * without the maps */
#define FLAG_REACH (24)

static gint
flag_region(
	LfNaval      *self,
	gint          faction,
	const LfShip *ship
){
	LfWorld *world;
	LfMapsFile *maps;
	gint map_x;
	gint map_y;
	gint best;
	gint region;
	guint i;

	if (vessel_of(faction) == LF_SEA_VESSEL_PIRATE || ship == NULL)
		return -1;
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return -1;
	read_towns(self, maps);
	map_x = (gint)floor(ship->world_x / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	map_y = LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(ship->world_z / (gdouble)LF_WORLD_MAP_TERRAIN_DIM);
	best = G_MAXINT;
	region = -1;
	for (i = 0; i < self->towns->len; i++) {
		const TownRef *town;
		gint d;

		town = &g_array_index(self->towns, TownRef, i);
		d = MAX(ABS(town->map_x - map_x), ABS(town->map_y - map_y));
		if (d > FLAG_REACH || d >= best)
			continue;
		best = d;
		region = (gint)town->region;
	}
	return region;
}

/* the player's first blow on @ns this engagement: "ship-attacked" */
static void
objective_attacked(
	LfNaval     *self,
	LfNavalShip *ns
){
	if (ns->attacked)
		return;
	ns->attacked = TRUE;
	lf_sea_objective_source_emit_ship_attacked(LF_SEA_OBJECTIVE_SOURCE(self), vessel_of((gint)ns->faction),
	                                           flag_region(self, (gint)ns->faction, ns->ship),
	                                           ns->ship->world_x, ns->ship->world_z, TRUE);
}

static void
emit_sunk(
	LfNaval     *self,
	guint        id,
	LfShip      *ship,
	gint         faction,
	gboolean     owned,
	gboolean     by_player
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *line = NULL;

	line = g_strdup_printf("The %s goes down!", ship->name);
	say(self, line);
	/* M15 (U15.4): Captain's Sea counts the naval ships sunk */
	if (!owned)
		lf_sea_objective_source_emit_ship_sunk(LF_SEA_OBJECTIVE_SOURCE(self), vessel_of(faction),
		                                       flag_region(self, faction, ship), ship->world_x,
		                                       ship->world_z, by_player);
	if (self->hooks == NULL)
		return;
	event = lf_hook_event_new(LF_HOOK_SHIP_SUNK);
	lf_hook_event_set_int(event, "ship-id", id);
	lf_hook_event_set_string(event, "faction", owned ? "player" : nick_of(LF_TYPE_NAVAL_FACTION, faction));
	lf_hook_event_set_string(event, "class", nick_of(LF_TYPE_SHIP_CLASS, (gint)ship->klass));
	lf_hook_event_set_string(event, "name", ship->name);
	lf_hook_event_set_boolean(event, "owned", owned);
	lf_hook_event_set_boolean(event, "by-player", by_player);
	lf_hook_bus_emit(self->hooks, event);
}

/* ================================================================== */
/* The guns                                                           */
/* ================================================================== */

/* where a shot is aimed from: a fleet ship at the helm, or a naval one */
typedef struct {
	LfShip      *ship;
	LfNavalShip *ns;       /* NULL for the player's */
	gdouble     *reload;   /* [2] */
	gdouble      morale;
	gdouble      rigging;
} Shooter;

static gboolean
shooter_of(
	LfNaval  *self,
	guint     id,
	Shooter  *out
){
	memset(out, 0, sizeof(*out));
	if (id == 0) {
		LfNavalFleetState *state;

		out->ship = lf_naval_helm_ship(self);
		if (out->ship == NULL)
			return FALSE;
		state = fleet_state(self, out->ship->id);
		out->reload = state->reload;
		out->morale = lf_naval_get_morale(self, out->ship->id);
		out->rigging = state->rigging;
		return TRUE;
	}
	out->ns = lf_naval_find_ship(self, id);
	if (out->ns == NULL)
		return FALSE;
	out->ship = out->ns->ship;
	out->reload = out->ns->reload;
	out->morale = out->ns->morale;
	out->rigging = out->ns->rigging;
	return TRUE;
}

gdouble
lf_naval_get_reload(
	LfNaval     *self,
	guint        ship,
	LfNavalSide  side
){
	Shooter shooter;

	g_return_val_if_fail(LF_IS_NAVAL(self), -1.0);

	if ((guint)side > LF_NAVAL_SIDE_STARBOARD || !shooter_of(self, ship, &shooter))
		return -1.0;
	return MAX(shooter.reload[side], 0.0);
}

gdouble
lf_naval_get_rigging(
	LfNaval *self,
	guint    fleet_id
){
	LfNavalFleetState *state;

	g_return_val_if_fail(LF_IS_NAVAL(self), 1.0);
	state = (LfNavalFleetState *)g_hash_table_lookup(self->fleet, GUINT_TO_POINTER(fleet_id));
	return state != NULL ? state->rigging : 1.0;
}

const LfNavalProjectile *
lf_naval_get_projectiles(
	LfNaval *self,
	guint   *out_count
){
	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	if (out_count != NULL)
		*out_count = self->shots->len;
	return (const LfNavalProjectile *)(gconstpointer)self->shots->data;
}

/* the nearest ship within the mark's arc of a broadside, metres off */
static gdouble
mark_range(
	LfNaval     *self,
	LfShip      *from,
	gdouble      side_heading
){
	LfShip *helm;
	gdouble best;
	guint i;

	best = -1.0;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;
		gdouble d;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->ship == from || ns->state == LF_NAVAL_STATE_SUNK)
			continue;
		if (fabs(angle_delta(bearing_to(from->world_x, from->world_z, ns->ship->world_x, ns->ship->world_z) -
		                     side_heading)) > MARK_ARC)
			continue;
		d = metres_between(from->world_x, from->world_z, ns->ship->world_x, ns->ship->world_z);
		if (best < 0.0 || d < best)
			best = d;
	}
	helm = lf_naval_helm_ship(self);
	if (helm != NULL && helm != from &&
	    fabs(angle_delta(bearing_to(from->world_x, from->world_z, helm->world_x, helm->world_z) - side_heading)) <=
	    MARK_ARC) {
		gdouble d;

		d = metres_between(from->world_x, from->world_z, helm->world_x, helm->world_z);
		if (best < 0.0 || d < best)
			best = d;
	}
	return best;
}

guint
lf_naval_fire(
	LfNaval      *self,
	guint         ship,
	LfNavalSide   side,
	LfNavalShot   shot,
	GError      **error
){
	const LfShipType *type;
	LfShipTable *table;
	Shooter shooter;
	gdouble side_heading;
	gdouble range;
	gdouble elevation;
	gdouble freeboard;
	gdouble rad;
	guint guns;
	guint g;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	table = table_of(self);
	if (!lf_naval_is_enabled(self) || table == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Naval combat is off (sea.combat in the options).");
		return 0;
	}
	if ((guint)side > LF_NAVAL_SIDE_STARBOARD || (guint)shot > LF_NAVAL_SHOT_SCATTER) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: no such broadside or shot");
		return 0;
	}
	if (!shooter_of(self, ship, &shooter)) {
		g_set_error(error, LF_ERROR, ship == 0 ? LF_ERROR_NOT_ALLOWED : LF_ERROR_NOT_FOUND,
		            ship == 0 ? "You are at no helm." : "naval: no ship %u", ship);
		return 0;
	}
	if (shooter.ship->state == LF_SHIP_STATE_WRECKED || lf_sea_plan(self->sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s cannot fire.", shooter.ship->name);
		return 0;
	}
	guns = lf_naval_get_guns(shooter.ship->klass);
	if (guns == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s carries no ballistae.", shooter.ship->name);
		return 0;
	}
	if (shooter.reload[side] > 0.0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s broadside is still loading (%.0f s).",
		            side == LF_NAVAL_SIDE_PORT ? "port" : "starboard", ceil(shooter.reload[side]));
		return 0;
	}
	type = lf_ship_table_get_ship_type(table, shooter.ship->klass);

	/* --- the lay: square to her side, elevated for the mark there --- */
	side_heading = wrap360(shooter.ship->heading + (side == LF_NAVAL_SIDE_PORT ? 90.0 : -90.0));
	freeboard = MAX(lf_ship_get_freeboard(table, shooter.ship), 0.2) + 0.8;
	range = mark_range(self, shooter.ship, side_heading);
	elevation = range >= 0.0 ? lf_naval_solve_elevation(range, freeboard, LF_NAVAL_SHOT_SPEED) : -1.0;
	if (elevation < 0.0)
		elevation = lf_naval_solve_elevation(range >= 0.0 ? 340.0 : DEFAULT_RANGE, freeboard,
		                                     LF_NAVAL_SHOT_SPEED);
	if (elevation < 0.0)
		elevation = 45.0;

	/* --- the guns along her side, each with its own spread --- */
	rad = shooter.ship->heading * G_PI / 180.0;
	for (g = 0; g < guns; g++) {
		LfNavalProjectile p;
		gdouble along;
		gdouble across;
		gdouble e;
		gdouble b;
		gdouble horizontal;

		along = guns == 1 ? 0.0 : ((gdouble)g - (gdouble)(guns - 1) * 0.5) * type->length * 0.55 / (gdouble)guns;
		across = (side == LF_NAVAL_SIDE_STARBOARD ? 1.0 : -1.0) * (type->beam * 0.5 + 0.3);
		memset(&p, 0, sizeof(p));
		lf_ship_get_point(shooter.ship, along, across, &p.x, &p.z);
		p.height = freeboard;
		e = (elevation + SPREAD_ELEVATION * (2.0 * next_unit(self) - 1.0)) * G_PI / 180.0;
		b = (side_heading + SPREAD_BEARING * (2.0 * next_unit(self) - 1.0)) * G_PI / 180.0;
		horizontal = LF_NAVAL_SHOT_SPEED * cos(e);
		/* her own way carries the shot */
		p.vx = sin(b) * horizontal + sin(rad) * shooter.ship->speed;
		p.vz = -cos(b) * horizontal - cos(rad) * shooter.ship->speed;
		p.vy = LF_NAVAL_SHOT_SPEED * sin(e);
		p.shot = shot;
		p.from = ship == 0 ? 0u : ship;
		g_array_append_val(self->shots, p);
	}
	shooter.reload[side] = lf_naval_get_reload_seconds(shooter.ship->klass, shooter.ship->crew, shooter.morale);
	if (ship == 0) {
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("The %s broadside fires!", side == LF_NAVAL_SIDE_PORT ? "port" : "starboard");
		say(self, line);
	}
	return guns;
}

/* is a world point at @height within a ship's hull (or her rig, for chain)? */
static gboolean
point_in_ship(
	LfShipTable  *table,
	const LfShip *ship,
	gdouble       x,
	gdouble       z,
	gdouble       height,
	LfNavalShot   shot
){
	const LfShipType *type;
	gdouble east;
	gdouble north;
	gdouble rad;
	gdouble along;
	gdouble across;
	gdouble top;

	type = lf_ship_table_get_ship_type(table, ship->klass);
	east = (x - ship->world_x) / UNITS;
	north = (z - ship->world_z) / UNITS;
	rad = ship->heading * G_PI / 180.0;
	along = east * sin(rad) - north * cos(rad);
	across = -east * cos(rad) - north * sin(rad);
	if (fabs(along) > type->length * 0.5 || fabs(across) > type->beam * 0.5 + 0.2)
		return FALSE;
	top = MAX(lf_ship_get_freeboard(table, ship), 0.2) + 1.2;
	if (shot == LF_NAVAL_SHOT_CHAIN && type->rig != LF_SHIP_RIG_NONE)
		top += type->length * 0.6;
	return height <= top && height >= -lf_ship_get_draft(table, ship);
}

/* a naval ship struck by the player's shot turns on the player */
static void
provoked(
	LfNaval     *self,
	LfNavalShip *ns
){
	if (ns->faction == LF_NAVAL_FACTION_MERCHANT || ns->faction == LF_NAVAL_FACTION_NAVY) {
		if (!self->infamous)
			say(self, "You will be hunted for this.");
		self->infamous = TRUE;
	}
	if (ns->state == LF_NAVAL_STATE_SAILING || ns->state == LF_NAVAL_STATE_FLEEING) {
		if (ns->faction == LF_NAVAL_FACTION_MERCHANT)
			ns->state = LF_NAVAL_STATE_FLEEING;
		else
			emit_engaged(self, ns, "fired");
	}
}

/* a shot came down on @x, @z: who does it strike? */
static gboolean
strike(
	LfNaval                 *self,
	const LfNavalProjectile *p
){
	LfShipTable *table;
	guint i;

	table = table_of(self);
	/* --- the naval ships --- */
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;
		guint crew;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->id == p->from || ns->state == LF_NAVAL_STATE_SUNK ||
		    !point_in_ship(table, ns->ship, p->x, p->z, p->height, p->shot))
			continue;
		crew = ns->ship->crew;
		/* M15 (U15.4): the player's first hit on her is an attack */
		if (p->from == 0)
			objective_attacked(self, ns);
		if (lf_naval_apply_hit(table, ns->ship, p->shot, next_unit(self), &ns->rigging, &crew)) {
			ns->state = LF_NAVAL_STATE_SUNK;
			ns->tack_time = 0.0;
			emit_sunk(self, ns->id, ns->ship, (gint)ns->faction, FALSE, p->from == 0);
			if (self->prize == ns->id)
				self->prize = 0;
			emit_changed(self);
		} else {
			ns->morale = MAX(ns->morale - 1.5, 0.0);
		}
		if (p->from == 0)
			provoked(self, ns);
		return TRUE;
	}
	/* --- the player's ships, from a naval ship's guns --- */
	if (p->from != 0 && self->sea != NULL) {
		g_autoptr(GPtrArray) ships = NULL;

		ships = lf_sea_get_ships(self->sea);
		for (i = 0; i < ships->len; i++) {
			LfNavalFleetState *state;
			LfShip *ship;
			guint crew;
			guint before;
			gboolean sunk;

			ship = (LfShip *)g_ptr_array_index(ships, i);
			if (ship->state == LF_SHIP_STATE_WRECKED || ship->state == LF_SHIP_STATE_BERTHED ||
			    !point_in_ship(table, ship, p->x, p->z, p->height, p->shot))
				continue;
			state = fleet_state(self, ship->id);
			before = ship->crew;
			crew = ship->crew;
			sunk = lf_naval_apply_hit(table, ship, p->shot, next_unit(self), &state->rigging, &crew);
			ship->crew = before;
			fleet_lose_hands(self, ship, before - crew);
			if (sunk) {
				emit_sunk(self, ship->id, ship, -1, TRUE, FALSE);
				if (lf_sea_get_helm_ship(self->sea) == ship->id)
					(void)lf_sea_leave_helm(self->sea, NULL);
			}
			return TRUE;
		}
	}
	return FALSE;
}

static void
step_shots(
	LfNaval *self,
	gdouble  delta
){
	gdouble left;

	left = delta;
	while (left > 0.0 && self->shots->len > 0) {
		gdouble dt;
		guint i;

		dt = MIN(left, 1.0 / 60.0);
		left -= dt;
		for (i = self->shots->len; i > 0; i--) {
			LfNavalProjectile *p;

			p = &g_array_index(self->shots, LfNavalProjectile, i - 1);
			p->vy -= LF_NAVAL_GRAVITY * dt;
			p->x += p->vx * dt * UNITS;
			p->z += p->vz * dt * UNITS;
			p->height += p->vy * dt;
			if (strike(self, p) || p->height < -1.0)
				g_array_remove_index_fast(self->shots, i - 1);
		}
	}
}

/* ================================================================== */
/* The AI at sea                                                      */
/* ================================================================== */

/*
 * steer_for:
 * The heading she can sail nearest @goal: a sailing ship without oars
 * cannot point into the wind, so she holds a tack at the edge of her
 * no-go zone and goes about every 45 s (or when the other tack serves
 * better).
 */
static gdouble
steer_for(
	LfShipTable      *table,
	LfNavalShip      *ns,
	const LfWind     *wind,
	gdouble           goal,
	gdouble           delta,
	gboolean         *out_row
){
	const LfShipType *type;
	gdouble from;
	gdouble edge;
	gdouble a;
	gdouble b;

	type = lf_ship_table_get_ship_type(table, ns->ship->klass);
	*out_row = FALSE;
	if (type->rig == LF_SHIP_RIG_NONE || wind->speed < 0.5 ||
	    lf_ship_sail_efficiency(type->rig, lf_wind_angle_off(wind, goal)) >= 0.35) {
		ns->tack_time = 0.0;
		return goal;
	}
	if (type->oars > 0.0) {
		*out_row = TRUE;
		return goal;
	}
	/* the no-go zone's edge, a little off it */
	edge = type->rig == LF_SHIP_RIG_SQUARE ? 72.0 : 48.0;
	from = wind->towards + 180.0;
	a = wrap360(from + edge);
	b = wrap360(from - edge);
	ns->tack_time += delta;
	if (ns->tack_time > 45.0) {
		ns->tack = -ns->tack;
		ns->tack_time = 0.0;
	} else if (fabs(angle_delta((ns->tack > 0 ? a : b) - goal)) > fabs(angle_delta((ns->tack > 0 ? b : a) - goal)) +
	           40.0) {
		ns->tack = -ns->tack;
		ns->tack_time = 0.0;
	}
	return ns->tack > 0 ? a : b;
}

/* the struck ship's hands: is she beaten? */
static gboolean
beaten(
	LfShipTable *table,
	LfNavalShip *ns
){
	const LfShipType *type;

	type = lf_ship_table_get_ship_type(table, ns->ship->klass);
	return ns->ship->hull < lf_ship_get_max_hull(table, ns->ship) * 0.25 ||
	       ns->ship->crew < MAX(1u, type->crew_min / 2u) || ns->morale < 15.0;
}

static void
step_ai(
	LfNaval     *self,
	LfNavalShip *ns,
	gdouble      delta
){
	const LfShipType *type;
	LfShipControls controls;
	LfShipStepFlags flags;
	LfShipTable *table;
	LfShip *target;
	LfWind wind;
	gdouble goal;
	gdouble distance;
	gdouble bearing;
	gdouble want_sail;
	gdouble turn;
	gboolean hostile;
	gboolean at_escort;
	gboolean row;
	Course *course;
	guint s;

	table = table_of(self);
	type = lf_ship_table_get_ship_type(table, ns->ship->klass);
	for (s = 0; s < 2; s++)
		ns->reload[s] = MAX(ns->reload[s] - delta, 0.0);
	ns->grapple_wait = MAX(ns->grapple_wait - delta, 0.0);
	if (ns->state == LF_NAVAL_STATE_SUNK) {
		ns->tack_time += delta;
		return;
	}
	if (ns->state == LF_NAVAL_STATE_GRAPPLED)
		return;
	lf_sea_get_wind(self->sea, &wind);
	target = lf_naval_helm_ship(self);
	hostile = lf_naval_is_enabled(self) && lf_naval_ship_is_hostile(ns, self->infamous);
	/* the gaps unit: pirates and privateers go for an escorted merchant
	 * nearer than the player's ship (the escort is the player's charge) */
	at_escort = FALSE;
	if (hostile && (ns->faction == LF_NAVAL_FACTION_PIRATE || ns->faction == LF_NAVAL_FACTION_PRIVATEER)) {
		LfShip *escorted;

		escorted = escort_target(self, ns, target);
		if (escorted != NULL) {
			target = escorted;
			at_escort = TRUE;
		}
	}
	hostile = hostile && target != NULL;
	distance = target != NULL ? metres_between(ns->ship->world_x, ns->ship->world_z, target->world_x,
	                                           target->world_z) : G_MAXDOUBLE;
	bearing = target != NULL ? bearing_to(ns->ship->world_x, ns->ship->world_z, target->world_x, target->world_z) :
	          ns->ship->heading;

	/* --- what she means to do --- */
	if (hostile && ns->state == LF_NAVAL_STATE_SAILING && distance <= LF_NAVAL_ENGAGE_RANGE)
		emit_engaged(self, ns, "intercept");
	if (ns->state == LF_NAVAL_STATE_ENGAGING && beaten(table, ns)) {
		g_autofree gchar *line = NULL;

		if (ns->faction == LF_NAVAL_FACTION_NAVY || distance > 400.0) {
			ns->state = LF_NAVAL_STATE_FLEEING;
			line = g_strdup_printf("The %s breaks off and runs.", ns->ship->name);
		} else {
			ns->state = LF_NAVAL_STATE_STRUCK;
			line = g_strdup_printf("The %s strikes her colours!", ns->ship->name);
		}
		say(self, line);
		emit_changed(self);
	}
	if (ns->state == LF_NAVAL_STATE_ENGAGING && target == NULL)
		ns->state = LF_NAVAL_STATE_SAILING;
	if (ns->state == LF_NAVAL_STATE_FLEEING && distance > 1200.0)
		ns->state = LF_NAVAL_STATE_SAILING;

	memset(&controls, 0, sizeof(controls));
	want_sail = MIN(1.0, ns->rigging);
	goal = ns->ship->heading;
	switch (ns->state) {
	case LF_NAVAL_STATE_ENGAGING:
		if (distance > BROADSIDE_RANGE) {
			gdouble lead;
			gdouble tx;
			gdouble tz;
			gdouble rad;

			/* intercept: where she will be when we get there */
			lead = MIN(distance / MAX(fabs(ns->ship->speed), 2.0), 60.0);
			rad = target->heading * G_PI / 180.0;
			tx = target->world_x + sin(rad) * target->speed * lead * UNITS;
			tz = target->world_z - cos(rad) * target->speed * lead * UNITS;
			goal = bearing_to(ns->ship->world_x, ns->ship->world_z, tx, tz);
		} else {
			gdouble port;
			gdouble starboard;

			/* a broadside to bear: square across her bearing, the
			 * nearer way round */
			port = wrap360(bearing - 90.0);
			starboard = wrap360(bearing + 90.0);
			goal = fabs(angle_delta(port - ns->ship->heading)) < fabs(angle_delta(starboard - ns->ship->heading)) ?
			       port : starboard;
			want_sail = MIN(0.6, ns->rigging);
		}
		break;
	case LF_NAVAL_STATE_FLEEING:
		if (target != NULL)
			goal = wrap360(bearing + 180.0);
		break;
	case LF_NAVAL_STATE_STRUCK:
		controls.anchored = TRUE;
		want_sail = 0.0;
		break;
	case LF_NAVAL_STATE_SAILING:
		/* the gaps unit: a course set by the captain (an escort) first */
		course = (Course *)g_hash_table_lookup(self->courses, GUINT_TO_POINTER(ns->id));
		if (course != NULL) {
			if (course->hold) {
				controls.anchored = TRUE;
				want_sail = 0.0;
			} else {
				goal = bearing_to(ns->ship->world_x, ns->ship->world_z, course->x, course->z);
			}
		} else if (ns->lane != NULL) {
			guint i;

			for (i = 0; i < self->lanes->len; i++) {
				LfSeaLane *lane;
				gdouble to_end;
				gdouble to_start;

				lane = (LfSeaLane *)g_ptr_array_index(self->lanes, i);
				if (g_strcmp0(lane->id, ns->lane) != 0)
					continue;
				/* on to the end she is heading for */
				to_end = bearing_to(ns->ship->world_x, ns->ship->world_z, lane->to_x, lane->to_z);
				to_start = bearing_to(ns->ship->world_x, ns->ship->world_z, lane->from_x, lane->from_z);
				goal = fabs(angle_delta(to_end - ns->ship->heading)) <= fabs(angle_delta(to_start - ns->ship->heading)) ?
				       to_end : to_start;
				break;
			}
		}
		break;
	case LF_NAVAL_STATE_GRAPPLED:
	case LF_NAVAL_STATE_SUNK:
	default:
		break;
	}

	/* --- the helm, the canvas and the oars --- */
	if (!controls.anchored) {
		goal = steer_for(table, ns, &wind, goal, delta, &row);
		turn = angle_delta(goal - ns->ship->heading);
		/* to starboard lowers the yaw: a goal to port wants the helm to port */
		controls.helm = CLAMP(-turn / 20.0, -1.0, 1.0);
		if (row)
			controls.oars = 1.0;
	}
	if (type->rig != LF_SHIP_RIG_NONE)
		controls.sail = ns->ship->sail < want_sail - 0.02 ? 1.0 : ns->ship->sail > want_sail + 0.02 ? -1.0 : 0.0;
	else if (!controls.anchored)
		controls.oars = 1.0;
	flags = lf_ship_step(table, ns->ship, &wind, &controls, delta, water_depth, self->sea);
	ns->ship->sail = MIN(ns->ship->sail, ns->rigging);
	if ((flags & LF_SHIP_STEP_AGROUND) != 0) {
		/* she touched ground: she wears round and goes about */
		ns->ship->heading = wrap360(ns->ship->heading + 150.0);
		ns->tack = -ns->tack;
		ns->tack_time = 0.0;
	}
	if ((flags & LF_SHIP_STEP_WRECKED) != 0) {
		ns->state = LF_NAVAL_STATE_SUNK;
		ns->tack_time = 0.0;
		emit_sunk(self, ns->id, ns->ship, (gint)ns->faction, FALSE, FALSE);
		emit_changed(self);
		return;
	}

	/* --- her guns, and her grapples --- */
	if (ns->state == LF_NAVAL_STATE_ENGAGING && target != NULL && distance <= FIRE_RANGE) {
		gdouble rel;
		LfNavalShot shot;
		gint side;

		rel = angle_delta(bearing - ns->ship->heading);
		side = fabs(rel - 90.0) <= FIRE_ARC ? (gint)LF_NAVAL_SIDE_PORT :
		       fabs(rel + 90.0) <= FIRE_ARC ? (gint)LF_NAVAL_SIDE_STARBOARD : -1;
		/* privateers take her rigging first, pirates who mean to board
		 * clear her deck, the navy holes her */
		shot = LF_NAVAL_SHOT_BOLT;
		if (ns->faction == LF_NAVAL_FACTION_PRIVATEER && lf_naval_get_rigging(self, target->id) > 0.5)
			shot = LF_NAVAL_SHOT_CHAIN;
		else if (ns->faction == LF_NAVAL_FACTION_PIRATE && ns->ship->crew > target->crew)
			shot = LF_NAVAL_SHOT_SCATTER;
		if (side >= 0 && ns->reload[side] <= 0.0 && lf_naval_get_guns(ns->ship->klass) > 0)
			(void)lf_naval_fire(self, ns->id, (LfNavalSide)side, shot, NULL);
		if ((ns->faction == LF_NAVAL_FACTION_PIRATE || ns->faction == LF_NAVAL_FACTION_PRIVATEER) &&
		    !at_escort && self->boarding == 0 && self->prize == 0 && ns->grapple_wait <= 0.0 &&
		    (gdouble)ns->ship->crew > (gdouble)target->crew * 1.3 &&
		    lf_naval_can_grapple(self, ns->id)) {
			g_autofree gchar *line = NULL;

			line = g_strdup_printf("The %s throws her grapples!", ns->ship->name);
			say(self, line);
			(void)lf_naval_grapple(self, ns->id, NULL);
		}
	}
}

/*
 * step_collisions:
 * The gaps unit: hulls no longer pass through each other.  Every naval
 * ship against the player's ships under way or at anchor and against the
 * other naval ships (lf_naval_collide()): touching hulls part, a bow
 * driven in is a ram.  The player's ram on a naval ship is an attack (the
 * captain's objectives, the merchant's or the navy's grudge) and may sink
 * her (by the player); a naval ship's ram on the player's ship may sink
 * hers.  Naval ships ramming each other only hurt each other.
 */
static void
step_collisions(LfNaval *self)
{
	g_autoptr(GPtrArray) fleet = NULL;
	LfShipTable *table;
	guint i;
	guint j;

	table = table_of(self);
	fleet = self->sea != NULL ? lf_sea_get_ships(self->sea) : NULL;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->state == LF_NAVAL_STATE_SUNK)
			continue;
		/* --- the player's ships --- */
		for (j = 0; fleet != NULL && j < fleet->len; j++) {
			LfNavalContact contact;
			LfShip *own;

			own = (LfShip *)g_ptr_array_index(fleet, j);
			if (own->state != LF_SHIP_STATE_SAILING && own->state != LF_SHIP_STATE_ANCHORED)
				continue;
			if (!lf_naval_collide(table, own, ns->ship, &contact) || contact.rammer < 0)
				continue;
			if (contact.rammer == 0) {
				g_autofree gchar *line = NULL;

				line = g_strdup_printf("You ram the %s!", ns->ship->name);
				say(self, line);
				objective_attacked(self, ns);
				ns->morale = MAX(ns->morale - 3.0, 0.0);
				provoked(self, ns);
			} else {
				g_autofree gchar *line = NULL;

				line = g_strdup_printf("The %s rams you!", ns->ship->name);
				say(self, line);
				if (crews_enabled(self))
					lf_naval_change_morale(self, own->id, -3.0);
			}
			if (contact.sank[1]) {
				ns->state = LF_NAVAL_STATE_SUNK;
				ns->tack_time = 0.0;
				emit_sunk(self, ns->id, ns->ship, (gint)ns->faction, FALSE, contact.rammer == 0);
				if (self->prize == ns->id)
					self->prize = 0;
			}
			if (contact.sank[0]) {
				emit_sunk(self, own->id, own, -1, TRUE, FALSE);
				if (lf_sea_get_helm_ship(self->sea) == own->id)
					(void)lf_sea_leave_helm(self->sea, NULL);
			}
			emit_changed(self);
		}
		/* --- the other naval ships --- */
		for (j = i + 1; j < self->ships->len; j++) {
			LfNavalShip *other;
			LfNavalContact contact;
			guint k;

			other = (LfNavalShip *)g_ptr_array_index(self->ships, j);
			if (other->state == LF_NAVAL_STATE_SUNK ||
			    !lf_naval_collide(table, ns->ship, other->ship, &contact))
				continue;
			for (k = 0; k < 2; k++) {
				LfNavalShip *hit;

				hit = k == 0 ? ns : other;
				if (!contact.sank[k])
					continue;
				hit->state = LF_NAVAL_STATE_SUNK;
				hit->tack_time = 0.0;
				emit_sunk(self, hit->id, hit->ship, (gint)hit->faction, FALSE, FALSE);
			}
			if (contact.sank[0] || contact.sank[1])
				emit_changed(self);
			if (ns->state == LF_NAVAL_STATE_SUNK)
				break;
		}
	}
}

/* ================================================================== */
/* Courses (the gaps unit)                                            */
/* ================================================================== */

gboolean
lf_naval_set_course(
	LfNaval  *self,
	guint     id,
	gdouble   world_x,
	gdouble   world_z,
	gboolean  hold
){
	Course *course;

	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);

	if (lf_naval_find_ship(self, id) == NULL || !isfinite(world_x) || !isfinite(world_z))
		return FALSE;
	course = g_new0(Course, 1);
	course->x = world_x;
	course->z = world_z;
	course->hold = hold;
	g_hash_table_replace(self->courses, GUINT_TO_POINTER(id), course);
	return TRUE;
}

void
lf_naval_clear_course(
	LfNaval *self,
	guint    id
){
	g_return_if_fail(LF_IS_NAVAL(self));

	g_hash_table_remove(self->courses, GUINT_TO_POINTER(id));
}

/* an escorted merchant (her lane tag) nearer to @ns than @helm, or NULL */
static LfShip *
escort_target(
	LfNaval     *self,
	LfNavalShip *ns,
	LfShip      *helm
){
	LfShip *best;
	gdouble best_d;
	guint i;

	best = NULL;
	best_d = helm != NULL ? metres_between(ns->ship->world_x, ns->ship->world_z, helm->world_x, helm->world_z)
	                      : G_MAXDOUBLE;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *other;
		gdouble d;

		other = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (other == ns || other->state == LF_NAVAL_STATE_SUNK || other->lane == NULL ||
		    !g_str_has_prefix(other->lane, LF_NAVAL_ESCORT_PREFIX))
			continue;
		d = metres_between(ns->ship->world_x, ns->ship->world_z, other->ship->world_x, other->ship->world_z);
		if (d < best_d) {
			best_d = d;
			best = other->ship;
		}
	}
	return best;
}

/* ================================================================== */
/* Lanes                                                              */
/* ================================================================== */

GPtrArray *
lf_naval_get_lanes(LfNaval *self)
{
	GPtrArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	out = g_ptr_array_new_full(self->lanes->len, (GDestroyNotify)lf_sea_lane_unref);
	for (i = 0; i < self->lanes->len; i++)
		g_ptr_array_add(out, lf_sea_lane_ref((LfSeaLane *)g_ptr_array_index(self->lanes, i)));
	return out;
}

void
lf_naval_add_lane(
	LfNaval   *self,
	LfSeaLane *lane
){
	guint i;

	g_return_if_fail(LF_IS_NAVAL(self));
	g_return_if_fail(lane != NULL);

	for (i = 0; i < self->lanes->len; i++) {
		if (g_strcmp0(((LfSeaLane *)g_ptr_array_index(self->lanes, i))->id, lane->id) == 0) {
			g_ptr_array_remove_index(self->lanes, i);
			break;
		}
	}
	g_ptr_array_add(self->lanes, lf_sea_lane_ref(lane));
	emit_changed(self);
}

GArray *
lf_naval_get_lane_segments(LfNaval *self)
{
	GArray *out;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	out = g_array_new(FALSE, FALSE, sizeof(gdouble));
	for (i = 0; i < self->lanes->len; i++) {
		LfSeaLane *lane;
		gdouble v[4];

		lane = (LfSeaLane *)g_ptr_array_index(self->lanes, i);
		v[0] = (gdouble)lane->from_map_x + 0.5;
		v[1] = (gdouble)lane->from_map_y + 0.5;
		v[2] = (gdouble)lane->to_map_x + 0.5;
		v[3] = (gdouble)lane->to_map_y + 0.5;
		g_array_append_vals(out, v, 4);
	}
	return out;
}

static gboolean
pixel_is_sea(
	gint     map_x,
	gint     map_y,
	gpointer user_data
){
	LfSeabed *seabed;

	seabed = (LfSeabed *)user_data;
	return seabed != NULL && lf_seabed_is_sea_pixel(seabed, map_x, map_y);
}

/* the maps' towns, once: their pixels, names and indices */
static void
read_towns(
	LfNaval    *self,
	LfMapsFile *maps
){
	guint count;
	guint r;

	if (self->towns_read)
		return;
	self->towns_read = TRUE;
	count = lf_maps_file_get_region_count(maps);
	for (r = 0; r < count; r++) {
		g_autoptr(LfRegion) region = NULL;
		const LfLocationSummary *locations;
		guint n;
		guint i;

		region = lf_maps_file_get_region(maps, r, NULL);
		if (region == NULL)
			continue;
		locations = lf_region_get_locations(region, &n);
		for (i = 0; i < n; i++) {
			TownRef town;

			if (locations[i].location_type != LF_LOCATION_TYPE_TOWN_CITY &&
			    locations[i].location_type != LF_LOCATION_TYPE_TOWN_HAMLET &&
			    locations[i].location_type != LF_LOCATION_TYPE_TOWN_VILLAGE)
				continue;
			town.name = g_strdup(locations[i].name);
			town.region = r;
			town.location = i;
			town.map_x = locations[i].map_pixel_x;
			town.map_y = locations[i].map_pixel_y;
			g_array_append_val(self->towns, town);
		}
	}
}

guint
lf_naval_survey_lanes(
	LfNaval *self,
	gint     map_x,
	gint     map_y
){
	g_autoptr(GArray) ports = NULL;
	g_autoptr(GPtrArray) built = NULL;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	LfWorld *world;
	LfMapsFile *maps;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	maps = world != NULL ? lf_world_get_maps(world) : NULL;
	if (maps == NULL)
		return self->lanes->len;
	read_towns(self, maps);

	/* --- the port towns within reach, each looked up once --- */
	for (i = 0; i < self->towns->len; i++) {
		g_autoptr(LfLocation) location = NULL;
		g_autofree gchar *id = NULL;
		TownRef *town;

		town = &g_array_index(self->towns, TownRef, i);
		if (ABS(town->map_x - map_x) > SURVEY_REACH || ABS(town->map_y - map_y) > SURVEY_REACH)
			continue;
		id = g_strdup_printf("%d,%d", town->map_x, town->map_y);
		if (g_hash_table_contains(self->ports, id))
			continue;
		location = lf_maps_file_get_location(maps, town->region, town->location, NULL);
		g_hash_table_insert(self->ports, g_steal_pointer(&id),
		                    g_strdup(location != NULL && lf_location_is_port_town(location) ? town->name : ""));
	}

	/* --- the lanes between every port known so far --- */
	ports = g_array_new(FALSE, FALSE, sizeof(LfSeaPort));
	g_hash_table_iter_init(&iter, self->ports);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		LfSeaPort port;

		if (((const gchar *)value)[0] == '\0' || sscanf((const gchar *)key, "%d,%d", &port.map_x, &port.map_y) != 2)
			continue;
		port.name = (const gchar *)value;
		g_array_append_val(ports, port);
	}
	/* a stable order: the hash table's is not */
	for (i = 1; i < ports->len; i++) {
		guint j;

		for (j = i; j > 0; j--) {
			LfSeaPort *a;
			LfSeaPort *b;
			LfSeaPort t;

			a = &g_array_index(ports, LfSeaPort, j - 1);
			b = &g_array_index(ports, LfSeaPort, j);
			if (a->map_y < b->map_y || (a->map_y == b->map_y && a->map_x <= b->map_x))
				break;
			t = *a;
			*a = *b;
			*b = t;
		}
	}
	built = lf_sea_lanes_build((const LfSeaPort *)(gconstpointer)ports->data, ports->len, LANE_MAX_PIXELS,
	                           pixel_is_sea, lf_sea_get_seabed(self->sea));
	for (i = 0; i < built->len; i++) {
		LfSeaLane *lane;
		gboolean known;
		guint k;

		lane = (LfSeaLane *)g_ptr_array_index(built, i);
		known = FALSE;
		for (k = 0; k < self->lanes->len && !known; k++)
			known = g_strcmp0(((LfSeaLane *)g_ptr_array_index(self->lanes, k))->id, lane->id) == 0;
		if (!known)
			g_ptr_array_add(self->lanes, lf_sea_lane_ref(lane));
	}
	return self->lanes->len;
}

/* the lanes' clock: the game's seconds over its time scale */
static gdouble
lane_clock(LfNaval *self)
{
	LfWorldTime *clock;
	gdouble scale;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	if (clock == NULL)
		return self->clock;
	scale = lf_world_time_get_time_scale(clock);
	return (gdouble)lf_world_time_to_seconds(clock) / MAX(scale, 1.0);
}

/* the gaps unit: whether the lane's merchant @merchant was sunk or taken
 * on her current voyage */
static gboolean
lane_merchant_lost(
	LfNaval         *self,
	const LfSeaLane *lane,
	guint            merchant,
	gdouble          clock
){
	g_autofree gchar *key = NULL;

	if (g_hash_table_size(self->lost) == 0)
		return FALSE;
	key = g_strdup_printf("%s:%u:%" G_GUINT64_FORMAT, lane->id, merchant,
	                      lf_sea_lane_get_voyage(lane, seed_of(self), merchant, clock));
	return g_hash_table_contains(self->lost, key);
}

static gboolean
lane_ship_present(
	LfNaval     *self,
	const gchar *lane,
	guint        merchant
){
	guint i;

	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->lane != NULL && ns->merchant == merchant && g_strcmp0(ns->lane, lane) == 0)
			return TRUE;
	}
	return FALSE;
}

/* sorts strings for a stable save */
static gint
compare_strings(
	gconstpointer a,
	gconstpointer b
){
	return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

/* the gaps unit: a lane merchant's lost-key for her current voyage */
static gchar *
lost_key(
	LfNaval     *self,
	const gchar *lane_id,
	guint        merchant
){
	guint i;

	for (i = 0; i < self->lanes->len; i++) {
		LfSeaLane *lane;

		lane = (LfSeaLane *)g_ptr_array_index(self->lanes, i);
		if (g_strcmp0(lane->id, lane_id) == 0)
			return g_strdup_printf("%s:%u:%" G_GUINT64_FORMAT, lane_id, merchant,
			                       lf_sea_lane_get_voyage(lane, seed_of(self), merchant, lane_clock(self)));
	}
	return NULL;
}

/* a lane merchant sunk or taken stays gone for the rest of her voyage */
static void
remember_lost(
	LfNaval     *self,
	LfNavalShip *ns
){
	gchar *key;

	if (ns->lane == NULL || g_str_has_prefix(ns->lane, LF_NAVAL_ESCORT_PREFIX))
		return;
	key = lost_key(self, ns->lane, ns->merchant);
	if (key == NULL)
		return;
	if (g_hash_table_size(self->lost) >= LOST_MAX)
		g_hash_table_remove_all(self->lost);
	g_hash_table_add(self->lost, key);
}

/* the lanes' merchants near the player come and go */
static void
step_traffic(
	LfNaval  *self,
	gdouble   px,
	gdouble   pz,
	gboolean  spawn
){
	gdouble clock;
	guint i;

	clock = lane_clock(self);
	for (i = 0; spawn && i < self->lanes->len; i++) {
		LfSeaLane *lane;
		guint k;

		lane = (LfSeaLane *)g_ptr_array_index(self->lanes, i);
		if (lf_sea_lane_get_distance(lane, px, pz) > LANE_SPAWN)
			continue;
		for (k = 0; k < lane->merchants; k++) {
			static const LfShipClass classes[] = {
				LF_SHIP_CLASS_COG, LF_SHIP_CLASS_COG, LF_SHIP_CLASS_CARAVEL, LF_SHIP_CLASS_SLOOP,
				LF_SHIP_CLASS_COG, LF_SHIP_CLASS_CARRACK, LF_SHIP_CLASS_CARAVEL, LF_SHIP_CLASS_SLOOP
			};
			g_autoptr(GError) error = NULL;
			LfNavalShip *ns;
			gdouble x;
			gdouble z;
			gdouble heading;
			guint id;

			if (lane_ship_present(self, lane->id, k) ||
			    lane_merchant_lost(self, lane, k, clock) ||
			    !lf_sea_lane_get_merchant(lane, seed_of(self), k, clock, &x, &z, &heading) ||
			    metres_between(x, z, px, pz) > LANE_SPAWN)
				continue;
			id = lf_naval_spawn_ship(self, LF_NAVAL_FACTION_MERCHANT,
			                         classes[mix32(hash_string(seed_of(self), lane->id) + k) % G_N_ELEMENTS(classes)],
			                         x, z, heading, &error);
			if (id == 0)
				continue;   /* behind a headland: land or shallows there now */
			ns = lf_naval_find_ship(self, id);
			ns->lane = g_strdup(lane->id);
			ns->merchant = k;
		}
	}

	/* --- out of sight, out of the sea --- */
	for (i = self->ships->len; i > 0; i--) {
		LfNavalShip *ns;
		gdouble d;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i - 1);
		if (ns->id == self->boarding || ns->id == self->prize)
			continue;
		d = metres_between(ns->ship->world_x, ns->ship->world_z, px, pz);
		if ((ns->state == LF_NAVAL_STATE_SUNK && ns->tack_time > SINK_SECONDS) ||
		    (ns->lane != NULL && ns->state == LF_NAVAL_STATE_SAILING && d > LANE_DESPAWN) || d > DESPAWN_RANGE) {
			/* the gaps unit: a sunk lane merchant stays gone for her voyage */
			if (ns->state == LF_NAVAL_STATE_SUNK)
				remember_lost(self, ns);
			g_hash_table_remove(self->courses, GUINT_TO_POINTER(ns->id));
			g_ptr_array_remove_index(self->ships, i - 1);
			emit_changed(self);
		}
	}
}

/* ================================================================== */
/* Boarding                                                           */
/* ================================================================== */

/* the gap between two ships' sides (metres), and their closing speed */
static gdouble
side_gap(
	LfShipTable  *table,
	const LfShip *a,
	const LfShip *b,
	gdouble      *out_closing
){
	const LfShipType *ta;
	const LfShipType *tb;
	gdouble ra;
	gdouble rb;
	gdouble avx;
	gdouble avz;
	gdouble bvx;
	gdouble bvz;

	ta = lf_ship_table_get_ship_type(table, a->klass);
	tb = lf_ship_table_get_ship_type(table, b->klass);
	ra = a->heading * G_PI / 180.0;
	rb = b->heading * G_PI / 180.0;
	avx = sin(ra) * a->speed;
	avz = -cos(ra) * a->speed;
	bvx = sin(rb) * b->speed;
	bvz = -cos(rb) * b->speed;
	if (out_closing != NULL)
		*out_closing = hypot(avx - bvx, avz - bvz);
	/* their middles less half their beams: alongside, side to side */
	return metres_between(a->world_x, a->world_z, b->world_x, b->world_z) - ta->beam * 0.5 - tb->beam * 0.5;
}

gboolean
lf_naval_can_grapple(
	LfNaval *self,
	guint    id
){
	LfNavalShip *ns;
	LfShip *helm;
	gdouble closing;

	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);

	ns = lf_naval_find_ship(self, id);
	helm = lf_naval_helm_ship(self);
	if (ns == NULL || helm == NULL || !lf_naval_is_enabled(self) || ns->state == LF_NAVAL_STATE_SUNK ||
	    ns->state == LF_NAVAL_STATE_GRAPPLED || self->boarding != 0 || helm->state == LF_SHIP_STATE_WRECKED)
		return FALSE;
	return side_gap(table_of(self), helm, ns->ship, &closing) <= LF_NAVAL_GRAPPLE_REACH && closing < 3.0;
}

/* the ship won: a prize waiting for a claim */
static void
won(
	LfNaval     *self,
	LfNavalShip *ns
){
	g_autofree gchar *line = NULL;

	ns->state = LF_NAVAL_STATE_STRUCK;
	ns->ship->speed = 0.0;
	ns->ship->sail = 0.0;
	self->prize = ns->id;
	if (self->boarding_fleet != 0)
		lf_naval_change_morale(self, self->boarding_fleet, 10.0);
	line = g_strdup_printf("The %s is yours!", ns->ship->name);
	say(self, line);
	emit_changed(self);
	g_signal_emit(self, signals[SIGNAL_PRIZE_OFFERED], 0, ns->id);
}

/* ================================================================== */
/* Boardings on the decks (the gaps unit, G6)                          */
/* ================================================================== */

/*
 * With sea.deck-boarding (and sea.detailed-ships, whose decks they are)
 * a grapple draws the two ships together side to side with their entry
 * ports abreast, puts the player on her own deck with her hands beside
 * her as allies (entities of the player's team) and the other ship's
 * sailors, marines and captain on the other deck as hostile entities.
 * Nothing is rolled: the hands who fall are the crew's losses, the
 * boarded ship's last fighter falling is the prize.  Hands beyond what
 * a deck holds stay numbers (the other side's strike when its fighters
 * fall).  Leaving both decks for a few seconds cuts the grapples.
 */

/* the most foes and allies a deck holds as entities */
#define DECK_MAX_FOES   (8)
#define DECK_MAX_ALLIES (5)
/* seconds off both decks before the grapples part */
#define DECK_QUIET      (4.0)

static gboolean
deck_boarding_enabled(LfNaval *self)
{
	return sailing(self) && lf_naval_config_bool(self, "sea-deck-boarding") &&
	       lf_naval_config_bool(self, "sea-detailed-ships");
}

/* removes every entity the deck fight put on a deck (dead ones too) */
static void
despawn_deck_crews(LfNaval *self)
{
	LfEntityManager *entities;
	guint i;

	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	for (i = 0; entities != NULL && i < self->fighters->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->fighters, guint64, i));
		if (entity != NULL)
			(void)lf_entity_manager_remove(entities, entity);
	}
	g_array_set_size(self->fighters, 0);
	self->deck_allies = 0;
}

/* a crew member of a deck: mobile ids (the class enemies) by role */
static gint
deck_kind(
	LfNavalFaction faction,
	guint          index,
	guint          marines
){
	/* captain, marine, sailor, sailor */
	static const gint pirates[4] = { 143, 136, 138, 136 };      /* barbarian, rogue, thief */
	static const gint privateers[4] = { 129, 144, 136, 138 };   /* spellsword, warrior */
	static const gint navy[4] = { 145, 144, 141, 144 };         /* knight, warrior, archer */
	static const gint merchants[4] = { 144, 138, 136, 138 };
	const gint *kinds;

	switch (faction) {
	case LF_NAVAL_FACTION_PIRATE:
		kinds = pirates;
		break;
	case LF_NAVAL_FACTION_PRIVATEER:
		kinds = privateers;
		break;
	case LF_NAVAL_FACTION_NAVY:
		kinds = navy;
		break;
	case LF_NAVAL_FACTION_MERCHANT:
	default:
		kinds = merchants;
		break;
	}
	if (index == 0)
		return kinds[0];
	if (index <= marines)
		return kinds[1];
	return kinds[2 + (index & 1u)];
}

/* the engine point of a crew place of a deck: @slot'th place, the near
 * side first; @toward the way (+1 forward, -1 aft) from @from_z */
static gboolean
deck_place(
	LfCaptain    *captain,
	guint         key,
	gfloat        half,
	gfloat        z_min,
	gfloat        z_max,
	gfloat        from_z,
	gfloat        toward,
	guint         slot,
	gfloat       *out
){
	gfloat local[3];
	gfloat x;

	/* two files either side of the mast line, further apart row by row */
	x = ((slot & 1u) == 0 ? 1.0f : -1.0f) * half * (0.35f + 0.3f * (gfloat)((slot / 2u) % 2u));
	local[0] = x;
	local[1] = 0.12f;
	local[2] = CLAMP(from_z + toward * (1.0f + 1.1f * (gfloat)(slot / 4u)), z_min, z_max);
	return lf_captain_deck_to_engine(captain, key, local, out);
}

static gboolean
begin_deck_boarding(
	LfNaval     *self,
	LfNavalShip *ns,
	LfShip      *helm
){
	const LfShipType *th;
	const LfShipType *te;
	LfShipTable *tbl;
	LfEntityManager *entities;
	LfCaptain *captain;
	LfWorld *world;
	LfNavalFleetState *state;
	g_autoptr(GError) error = NULL;
	gfloat zmin_p;
	gfloat zmax_p;
	gfloat half_p;
	gfloat port_p;
	gfloat zmin_e;
	gfloat zmax_e;
	gfloat half_e;
	gfloat port_e;
	gfloat origin[3];
	gfloat across[3];
	gfloat local[3];
	gfloat side_x;
	gfloat feet[3];
	gdouble rad;
	gdouble fx;
	gdouble fz;
	gdouble rx;
	gdouble rz;
	gdouble side;
	gdouble gap;
	gdouble off;
	gdouble tx;
	gdouble tz;
	guint key_e;
	guint marines;
	guint lost_marker;
	guint i;

	tbl = table_of(self);
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	captain = self->session != NULL ? lf_captain_get_for_session(self->session) : NULL;
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (tbl == NULL || world == NULL || captain == NULL || entities == NULL ||
	    lf_world_get_space(world) != LF_SPACE_EXTERIOR || lf_sea_plan(self->sea) == NULL)
		return FALSE;
	key_e = ns->id | LF_CAPTAIN_NAVAL_DECK_FLAG;
	th = lf_ship_table_get_ship_type(tbl, helm->klass);
	te = lf_ship_table_get_ship_type(tbl, ns->ship->klass);
	if (!lf_captain_get_deck_span(captain, helm->klass, &zmin_p, &zmax_p, &half_p, &port_p) ||
	    !lf_captain_get_deck_span(captain, ns->ship->klass, &zmin_e, &zmax_e, &half_e, &port_e))
		return FALSE;

	/* --- both ships must have decks in the world now --- */
	lf_captain_update_decks(captain);
	if (!lf_captain_has_deck(captain, helm->id) || !lf_captain_has_deck(captain, key_e))
		return FALSE;

	/* --- the other ship lashed alongside: parallel, ports abreast --- */
	rad = helm->heading * G_PI / 180.0;
	fx = sin(rad);
	fz = -cos(rad);
	rx = cos(rad);
	rz = sin(rad);
	side = ((ns->ship->world_x - helm->world_x) * rx + (ns->ship->world_z - helm->world_z) * rz) >= 0.0 ? 1.0 : -1.0;
	gap = ((gdouble)th->beam + (gdouble)te->beam) * 0.5 + 0.1;
	off = (gdouble)port_p - (gdouble)port_e;
	tx = helm->world_x + (fx * off + rx * side * gap) * UNITS;
	tz = helm->world_z + (fz * off + rz * side * gap) * UNITS;
	if (lf_sea_get_depth(self->sea, tx, tz) < lf_ship_get_draft(tbl, ns->ship) + 0.5)
		return FALSE;
	ns->ship->world_x = tx;
	ns->ship->world_z = tz;
	ns->ship->heading = helm->heading;
	ns->ship->speed = 0.0;
	ns->state = LF_NAVAL_STATE_GRAPPLED;
	helm->speed = 0.0;

	/* --- the player off the helm onto her own deck --- */
	if (!lf_captain_step_on_deck(captain, &error)) {
		g_debug("naval: no deck to board from: %s", error->message);
		ns->state = LF_NAVAL_STATE_ENGAGING;
		return FALSE;
	}
	self->deck_helm_state = (gint)helm->state;
	helm->state = LF_SHIP_STATE_ANCHORED;
	lf_captain_update_decks(captain);

	/* the side the other deck lies on, in her own frame */
	origin[0] = 0.0f;
	origin[1] = 0.0f;
	origin[2] = 0.0f;
	side_x = 1.0f;
	if (lf_captain_deck_to_engine(captain, key_e, origin, across) &&
	    lf_captain_deck_from_engine(captain, helm->id, across, local))
		side_x = local[0] >= 0.0f ? 1.0f : -1.0f;
	local[0] = side_x * MAX(half_p * 0.5f, 0.4f);
	local[1] = 0.12f;
	local[2] = port_p - 0.5f;
	if (lf_captain_deck_to_engine(captain, helm->id, local, feet))
		lf_session_teleport_player(self->session, feet);

	/* --- the crews: the other deck's foes, the player's own hands --- */
	self->boarding_fleet = helm->id;
	self->fighters_wanted = MIN(ns->ship->crew, (guint)DECK_MAX_FOES);
	self->fighters_after = ns->ship->crew - self->fighters_wanted;
	g_array_set_size(self->fighters, 0);
	self->spawned = FALSE;
	self->won = FALSE;
	self->deck_allies = 0;
	self->boarding = ns->id;
	self->deck_mode = TRUE;
	self->deck_off_since = -1.0;
	if (self->fighters_wanted == 0) {
		/* nobody left aboard her: she strikes at once */
		helm->state = (LfShipState)self->deck_helm_state;
		self->boarding = 0;
		self->deck_mode = FALSE;
		self->reboard = helm->id;
		self->reboard_anchor = self->deck_helm_state == (gint)LF_SHIP_STATE_ANCHORED;
		won(self, ns);
		return TRUE;
	}
	marines = (self->fighters_wanted - 1u) / 3u;
	lost_marker = 0;
	for (i = 0; i < self->fighters_wanted; i++) {
		LfEnemy *enemy;
		gfloat at[3];
		guint64 load_id;

		/* the captain aft, the rest in files by her port, marines first */
		if (!deck_place(captain, key_e, half_e, zmin_e, zmax_e, i == 0 ? port_e - 2.5f : port_e + 0.5f,
		                i == 0 ? -1.0f : 1.0f, i, at))
			continue;
		enemy = lf_entity_manager_spawn_enemy(entities, deck_kind(ns->faction, i, marines), at, NULL);
		if (enemy == NULL) {
			lost_marker++;
			continue;
		}
		lf_enemy_set_hostile(enemy, TRUE);
		load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
		g_array_append_val(self->fighters, load_id);
	}
	if (lost_marker > 0)
		g_debug("naval: %u foes could not be put on the deck", lost_marker);
	state = fleet_state(self, helm->id);
	self->deck_allies = MIN(helm->crew, (guint)DECK_MAX_ALLIES);
	for (i = 0; i < self->deck_allies; i++) {
		static const gint ally_kinds[3] = { 145, 144, 141 };   /* the mate, then sailors */
		LfEnemy *enemy;
		gfloat at[3];
		guint64 load_id;

		if (!deck_place(captain, helm->id, half_p, zmin_p, zmax_p, port_p - 1.8f, -1.0f, i, at)) {
			self->deck_allies = i;
			break;
		}
		enemy = lf_entity_manager_spawn_enemy(entities, ally_kinds[i == 0 ? 0 : 1 + (i & 1u)], at, NULL);
		if (enemy == NULL) {
			self->deck_allies = i;
			break;
		}
		/* the player's team: fights the hostile, is fought by them */
		lf_entity_set_team(LF_ENTITY(enemy), LF_MOBILE_TEAM_PLAYER_ALLY);
		lf_enemy_set_hostile(enemy, FALSE);
		if (i < state->roster->len)
			lf_entity_set_name(LF_ENTITY(enemy), ((LfCrewMember *)g_ptr_array_index(state->roster, i))->name);
		load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
		g_array_append_val(self->fighters, load_id);
	}
	self->spawned = TRUE;
	{
		g_autofree gchar *line = NULL;

		line = g_strdup_printf("Grapples fly and the ships close!  You lead %u hands across to the %s's deck "
		                       "(%u of hers stand against you).", self->deck_allies, ns->ship->name,
		                       self->fighters_wanted);
		say(self, line);
	}
	emit_changed(self);
	return TRUE;
}

/* the grapples part: the player left both decks (or the sea) with the
 * fight undecided */
static void
cut_deck_boarding(LfNaval *self)
{
	LfNavalShip *ns;
	LfShip *helm;

	ns = lf_naval_find_ship(self, self->boarding);
	helm = lf_sea_find_ship(self->sea, self->boarding_fleet);
	if (ns != NULL) {
		ns->state = LF_NAVAL_STATE_ENGAGING;
		ns->grapple_wait = 30.0;
	}
	if (helm != NULL)
		helm->state = (LfShipState)self->deck_helm_state;
	lf_naval_change_morale(self, self->boarding_fleet, -10.0);
	despawn_deck_crews(self);
	self->boarding = 0;
	self->deck_mode = FALSE;
	self->spawned = FALSE;
	self->reboard = self->boarding_fleet;
	self->reboard_anchor = self->deck_helm_state == (gint)LF_SHIP_STATE_ANCHORED;
	say(self, "You cut the grapples and fall back to your own deck.");
	emit_changed(self);
}

/* the deck fight on the decks, every post-update */
static void
step_deck_decks(LfNaval *self)
{
	g_autofree gchar *line = NULL;
	LfEntityManager *entities;
	LfCaptain *captain;
	LfNavalShip *ns;
	LfShip *helm;
	guint alive;
	guint i;

	ns = lf_naval_find_ship(self, self->boarding);
	helm = lf_sea_find_ship(self->sea, self->boarding_fleet);
	captain = lf_captain_get_for_session(self->session);
	entities = lf_session_get_entities(self->session);
	if (ns == NULL || helm == NULL || captain == NULL || entities == NULL || lf_sea_plan(self->sea) == NULL ||
	    ns->state == LF_NAVAL_STATE_SUNK) {
		cut_deck_boarding(self);
		return;
	}

	/* --- off both decks too long: the grapples part --- */
	if (lf_captain_get_deck_ship(captain) == helm->id || lf_captain_get_naval_deck(captain) == ns->id) {
		self->deck_off_since = -1.0;
	} else if (self->deck_off_since < 0.0) {
		self->deck_off_since = self->clock;
	} else if (self->clock - self->deck_off_since >= DECK_QUIET) {
		cut_deck_boarding(self);
		return;
	}
	if (lf_naval_get_fighters_left(self) > 0)
		return;

	/* --- her last fighter fell: the rest strike; the fallen hands are lost --- */
	alive = 0;
	for (i = 0; i < self->fighters->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->fighters, guint64, i));
		if (entity != NULL && !lf_entity_is_dead(entity) &&
		    lf_entity_get_team(entity) == LF_MOBILE_TEAM_PLAYER_ALLY) {
			alive++;
			/* a surviving hand goes back to being a number */
			(void)lf_entity_manager_remove(entities, entity);
		}
	}
	fleet_lose_hands(self, helm, self->deck_allies > alive ? self->deck_allies - alive : 0u);
	line = g_strdup_printf("The deck is yours; %u of your hands fell.",
	                       self->deck_allies > alive ? self->deck_allies - alive : 0u);
	g_array_set_size(self->fighters, 0);
	helm->state = (LfShipState)self->deck_helm_state;
	self->boarding = 0;
	self->deck_mode = FALSE;
	self->spawned = FALSE;
	self->deck_allies = 0;
	ns->ship->crew = self->fighters_after;
	self->reboard = helm->id;
	self->reboard_anchor = self->deck_helm_state == (gint)LF_SHIP_STATE_ANCHORED;
	say(self, line);
	won(self, ns);
}

gboolean
lf_naval_grapple(
	LfNaval  *self,
	guint     id,
	GError  **error
){
	g_autofree gchar *key = NULL;
	g_autofree gchar *line = NULL;
	LfNavalShip *ns;
	LfShip *helm;
	guint own_lost;
	guint enemy_lost;
	guint left;

	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);

	if (!lf_naval_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Naval combat is off (sea.combat in the options).");
		return FALSE;
	}
	helm = lf_naval_helm_ship(self);
	if (helm == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are at no helm.");
		return FALSE;
	}
	if (self->boarding != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are boarding a ship already.");
		return FALSE;
	}
	if (id == 0) {
		gdouble best;
		guint i;

		/* the nearest ship alongside */
		best = G_MAXDOUBLE;
		for (i = 0; i < self->ships->len; i++) {
			LfNavalShip *other;
			gdouble d;

			other = (LfNavalShip *)g_ptr_array_index(self->ships, i);
			if (!lf_naval_can_grapple(self, other->id))
				continue;
			d = helm_distance(self, other);
			if (d < best) {
				best = d;
				id = other->id;
			}
		}
	}
	ns = id != 0 ? lf_naval_find_ship(self, id) : NULL;
	if (ns == NULL || !lf_naval_can_grapple(self, id)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No ship lies alongside to grapple.");
		return FALSE;
	}

	/* --- a struck ship is taken without a fight --- */
	self->boarding_fleet = helm->id;
	if (ns->state == LF_NAVAL_STATE_STRUCK) {
		won(self, ns);
		return TRUE;
	}
	if (ns->faction == LF_NAVAL_FACTION_MERCHANT || ns->faction == LF_NAVAL_FACTION_NAVY)
		self->infamous = TRUE;
	/* M15 (U15.4): grappling her is an attack */
	objective_attacked(self, ns);

	/* --- the gaps unit: a boarding fought on the decks (sea.deck-boarding) --- */
	if (deck_boarding_enabled(self) && begin_deck_boarding(self, ns, helm))
		return TRUE;

	/* --- the crews fight; the player crosses to her deck --- */
	left = lf_naval_resolve_melee(helm->crew, lf_naval_get_morale(self, helm->id), ns->ship->crew, ns->morale,
	                              &own_lost, &enemy_lost);
	fleet_lose_hands(self, helm, own_lost);
	ns->ship->crew = left;
	ns->state = LF_NAVAL_STATE_GRAPPLED;
	ns->ship->speed = 0.0;
	helm->speed = 0.0;
	self->fighters_wanted = MIN(left, (guint)LF_NAVAL_MAX_FIGHTERS);
	self->fighters_after = left - self->fighters_wanted;
	g_array_set_size(self->fighters, 0);
	self->spawned = FALSE;
	self->won = FALSE;
	if (self->fighters_wanted == 0) {
		won(self, ns);
		return TRUE;
	}
	self->boarding = ns->id;
	line = g_strdup_printf("Grapples fly!  You cross to the %s's deck (%u hands lost, %u of hers).", ns->ship->name,
	                       own_lost, enemy_lost);
	say(self, line);
	key = g_strdup_printf("%s:%u", LF_NAVAL_INTERIOR_PREFIX, ns->id);
	if (!lf_world_enter_custom_interior(lf_session_get_world(self->session), key, error)) {
		/* no deck to fight on: the grapples part */
		self->boarding = 0;
		ns->state = LF_NAVAL_STATE_ENGAGING;
		return FALSE;
	}
	self->reboard = self->boarding_fleet;
	emit_changed(self);
	return TRUE;
}

guint
lf_naval_get_boarding(LfNaval *self)
{
	g_return_val_if_fail(LF_IS_NAVAL(self), 0);
	return self->boarding;
}

guint
lf_naval_get_prize(LfNaval *self)
{
	g_return_val_if_fail(LF_IS_NAVAL(self), 0);
	return self->prize;
}

guint
lf_naval_get_fighters_left(LfNaval *self)
{
	LfEntityManager *entities;
	guint left;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	if (self->boarding == 0)
		return 0;
	if (!self->spawned)
		return self->fighters_wanted;
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	left = 0;
	for (i = 0; entities != NULL && i < self->fighters->len; i++) {
		LfEntity *entity;

		entity = lf_entity_manager_find(entities, g_array_index(self->fighters, guint64, i));
		/* a hand talked down (Etiquette, Streetwise) has struck too */
		if (entity != NULL && !lf_entity_is_dead(entity) &&
		    (!LF_IS_ENEMY(entity) || lf_enemy_is_hostile(LF_ENEMY(entity))))
			left++;
	}
	return left;
}

static gboolean
in_boarding_interior(LfNaval *self)
{
	g_autofree gchar *key = NULL;
	const gchar *custom;
	LfWorld *world;

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	custom = world != NULL ? lf_world_get_custom_interior(world) : NULL;
	if (custom == NULL || self->boarding == 0)
		return FALSE;
	key = g_strdup_printf("%s:%u", LF_NAVAL_INTERIOR_PREFIX, self->boarding);
	return g_strcmp0(custom, key) == 0;
}

/* the boarded ship's best hands on her deck, about the player */
static void
spawn_fighters(LfNaval *self)
{
	static const gint pirates[] = { 136, 143, 138 };      /* rogue, barbarian, thief */
	static const gint privateers[] = { 129, 144, 136 };   /* spellsword, warrior, rogue */
	static const gint navy[] = { 145, 144, 141 };         /* knight, warrior, archer */
	static const gint merchants[] = { 144, 138, 136 };
	LfEntityManager *entities;
	LfNavalShip *ns;
	const gint *kinds;
	gfloat feet[3];
	gfloat yaw;
	gfloat pitch;
	guint i;

	self->spawned = TRUE;
	ns = lf_naval_find_ship(self, self->boarding);
	entities = lf_session_get_entities(self->session);
	if (ns == NULL || entities == NULL)
		return;
	switch (ns->faction) {
	case LF_NAVAL_FACTION_PIRATE:
		kinds = pirates;
		break;
	case LF_NAVAL_FACTION_PRIVATEER:
		kinds = privateers;
		break;
	case LF_NAVAL_FACTION_NAVY:
		kinds = navy;
		break;
	case LF_NAVAL_FACTION_MERCHANT:
	default:
		kinds = merchants;
		break;
	}
	lf_session_get_player_position(self->session, feet);
	lf_session_get_player_look(self->session, &yaw, &pitch);
	for (i = 0; i < self->fighters_wanted; i++) {
		g_autoptr(GError) error = NULL;
		LfEnemy *enemy;
		gfloat at[3];
		gfloat rad;
		gfloat ahead;
		gfloat aside;
		guint k;

		/* in a loose line across the deck ahead of the player */
		rad = yaw * (gfloat)G_PI / 180.0f;
		ahead = 2.5f + 0.9f * (gfloat)(i / 3u);
		aside = ((gfloat)(i % 3u) - 1.0f) * 1.1f;
		at[0] = feet[0] + sinf(rad) * ahead - cosf(rad) * aside;
		at[1] = feet[1];
		at[2] = feet[2] + cosf(rad) * ahead + sinf(rad) * aside;
		enemy = NULL;
		for (k = 0; k < 3 && enemy == NULL; k++) {
			g_clear_error(&error);
			enemy = lf_entity_manager_spawn_enemy(entities, kinds[(i + k) % 3u], at, &error);
		}
		if (enemy == NULL) {
			g_debug("naval: no foe for the deck: %s", error != NULL ? error->message : "?");
			continue;
		}
		lf_enemy_set_hostile(enemy, TRUE);
		{
			guint64 load_id;

			load_id = lf_entity_get_load_id(LF_ENTITY(enemy));
			g_array_append_val(self->fighters, load_id);
		}
	}
}

/* the deck fight, every post-update inside her */
static void
step_deck(LfNaval *self)
{
	LfNavalShip *ns;
	g_autoptr(GError) error = NULL;

	if (self->boarding != 0 && self->deck_mode) {
		step_deck_decks(self);
		return;
	}
	if (self->boarding == 0 || !in_boarding_interior(self))
		return;
	if (!self->spawned) {
		spawn_fighters(self);
		return;
	}
	if (lf_naval_get_fighters_left(self) > 0)
		return;

	/* --- her last fighter fell: the rest strike --- */
	ns = lf_naval_find_ship(self, self->boarding);
	self->boarding = 0;
	g_array_set_size(self->fighters, 0);
	self->spawned = FALSE;
	if (ns != NULL) {
		ns->ship->crew = self->fighters_after;
		won(self, ns);
	}
	/* back to her rail, to your own helm */
	if (!lf_world_exit_interior(lf_session_get_world(self->session), &error))
		g_message("naval: cannot leave the deck: %s", error->message);
}

guint
lf_naval_claim_prize(
	LfNaval       *self,
	LfNavalPrize   prize,
	GError       **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *line = NULL;
	LfNavalShip *ns;
	LfPlayer *player;
	guint fleet_id;
	gint gold;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	ns = self->prize != 0 ? lf_naval_find_ship(self, self->prize) : NULL;
	if (ns == NULL) {
		self->prize = 0;
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no prize to take.");
		return 0;
	}
	if ((guint)prize > LF_NAVAL_PRIZE_CARGO) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: no such prize");
		return 0;
	}
	gold = prize == LF_NAVAL_PRIZE_CARGO ? ns->cargo_value : 0;
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_SHIP_CAPTURED);
		lf_hook_event_set_int(event, "ship-id", ns->id);
		lf_hook_event_set_string(event, "faction", nick_of(LF_TYPE_NAVAL_FACTION, (gint)ns->faction));
		lf_hook_event_set_string(event, "class", nick_of(LF_TYPE_SHIP_CLASS, (gint)ns->ship->klass));
		lf_hook_event_set_string(event, "name", ns->ship->name);
		lf_hook_event_set_string(event, "prize", nick_of(LF_TYPE_NAVAL_PRIZE, (gint)prize));
		lf_hook_event_set_int(event, "gold", gold);
		lf_hook_bus_emit(self->hooks, event);
		gold = (gint)CLAMP(lf_hook_event_get_int(event, "gold", gold), 0, G_MAXINT / 2);
	}

	fleet_id = 0;
	if (prize == LF_NAVAL_PRIZE_SHIP) {
		g_autoptr(LfShip) copy = NULL;
		LfShip *from;
		LfNavalFleetState *from_state;
		LfNavalFleetState *to_state;
		LfShip *taken;
		guint moved;

		/* --- into the fleet, at anchor where she lies --- */
		copy = lf_ship_copy(ns->ship);
		copy->state = LF_SHIP_STATE_ANCHORED;
		copy->speed = 0.0;
		copy->sail = 0.0;
		copy->rudder = 0.0;
		copy->crew = 0;
		g_clear_pointer(&copy->harbour, g_free);
		fleet_id = lf_sea_own_ship(self->sea, copy, error);
		if (fleet_id == 0)
			return 0;
		taken = lf_sea_find_ship(self->sea, fleet_id);
		/* her prize crew: half the hands of the ship she was taken from */
		from = self->boarding_fleet != 0 ? lf_sea_find_ship(self->sea, self->boarding_fleet) : NULL;
		moved = 0;
		if (from != NULL && taken != NULL) {
			reconcile_crews(self);
			from_state = fleet_state(self, from->id);
			to_state = fleet_state(self, taken->id);
			g_ptr_array_set_size(to_state->roster, 0);
			moved = from->crew / 2u;
			while (to_state->roster->len < moved && from_state->roster->len > 0) {
				LfCrewMember *hand;

				hand = lf_crew_member_ref((LfCrewMember *)g_ptr_array_index(from_state->roster,
				                                                            from_state->roster->len - 1));
				g_ptr_array_remove_index(from_state->roster, from_state->roster->len - 1);
				g_ptr_array_add(to_state->roster, hand);
			}
			moved = to_state->roster->len;
			from->crew = from_state->roster->len;
			taken->crew = moved;
			to_state->rigging = ns->rigging;
		}
		g_array_append_val(self->prizes, fleet_id);
		line = g_strdup_printf("The %s joins your fleet with a prize crew of %u.", ns->ship->name, moved);
	} else {
		/* --- her hold: gold, and the crew's share --- */
		player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
		if (player != NULL)
			lf_entity_set_gold(LF_ENTITY(player), lf_entity_get_gold(LF_ENTITY(player)) + gold);
		if (self->boarding_fleet != 0)
			lf_naval_change_morale(self, self->boarding_fleet, 5.0);
		line = g_strdup_printf("You take the %s's cargo: %d gold.", ns->ship->name, gold);
	}
	say(self, line);
	self->prize = 0;
	if (prize == LF_NAVAL_PRIZE_SHIP) {
		/* the gaps unit: a lane merchant taken does not sail her lane again
		 * this voyage */
		remember_lost(self, ns);
		(void)lf_naval_remove_ship(self, ns->id);
	} else {
		/* plundered, she limps away */
		ns->cargo_value = 0;
		ns->state = LF_NAVAL_STATE_FLEEING;
		emit_changed(self);
	}
	return fleet_id;
}

GArray *
lf_naval_get_prizes(LfNaval *self)
{
	GArray *out;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	out = g_array_sized_new(FALSE, FALSE, sizeof(guint), self->prizes->len);
	g_array_append_vals(out, self->prizes->data, self->prizes->len);
	return out;
}

/* the deck's builder: the ship's hold of the caravan (U10.3) without people */
static LfRmbBlock *
build_deck(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	LfBlocksFile *blocks;

	(void)key;
	(void)user_data;
	blocks = lf_world_get_blocks(world);
	if (blocks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no blocks archive for a ship's deck");
		return NULL;
	}
	*out_record = 0;
	if (out_name != NULL)
		*out_name = g_strdup("Ship's deck");
	return lf_steeds_build_caravan_block(blocks, error);
}

/* ================================================================== */
/* Ambushes and crossings                                             */
/* ================================================================== */

/* the player's place at sea: her helm ship's middle, else the player */
static gboolean
player_at_sea(
	LfNaval *self,
	gdouble *x,
	gdouble *z
){
	LfShip *helm;

	helm = lf_naval_helm_ship(self);
	if (helm != NULL) {
		*x = helm->world_x;
		*z = helm->world_z;
		return TRUE;
	}
	return self->sea != NULL && lf_sea_get_player_world(self->sea, x, z);
}

guint
lf_naval_ambush(
	LfNaval  *self,
	GError  **error
){
	LfShip *helm;
	gdouble px;
	gdouble pz;
	guint32 h;
	guint count;
	guint placed;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	if (!lf_naval_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Naval combat is off (sea.combat in the options).");
		return 0;
	}
	if (lf_sea_plan(self->sea) == NULL || !player_at_sea(self, &px, &pz)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is no sea here.");
		return 0;
	}
	helm = lf_naval_helm_ship(self);
	h = mix32(seed_of(self) ^ mix32((guint32)(lane_clock(self) / 3600.0) + 0x61c88647u) ^ self->next_id);
	count = 1u + (h & 1u);
	placed = 0;
	for (i = 0; i < count; i++) {
		LfNavalFaction faction;
		LfShipClass klass;
		guint32 hi;
		guint tries;

		hi = mix32(h + i * 0x9e3779b9u);
		faction = (hi & 3u) == 0 ? LF_NAVAL_FACTION_PRIVATEER : LF_NAVAL_FACTION_PIRATE;
		/* a match for her: her own size or one smaller or larger */
		klass = helm != NULL ? helm->klass : LF_SHIP_CLASS_SLOOP;
		if (((hi >> 4) % 3u) == 0 && klass > LF_SHIP_CLASS_SLOOP)
			klass--;
		else if (((hi >> 4) % 3u) == 1 && klass < LF_SHIP_CLASS_CARRACK)
			klass++;
		if (klass == LF_SHIP_CLASS_ROWBOAT)
			klass = LF_SHIP_CLASS_SLOOP;
		for (tries = 0; tries < 12; tries++) {
			gdouble bearing;
			gdouble range;
			gdouble rad;
			gdouble x;
			gdouble z;
			guint id;

			bearing = unit_of(mix32(hi + tries * 0x632be5abu)) * 360.0;
			range = 350.0 + 150.0 * unit_of(mix32(hi ^ (tries + 7u)));
			rad = bearing * G_PI / 180.0;
			x = px + sin(rad) * range * UNITS;
			z = pz - cos(rad) * range * UNITS;
			id = spawn_ship(self, faction, klass, x, z, bearing_to(x, z, px, pz), "ambush", NULL);
			if (id != 0) {
				placed++;
				break;
			}
		}
	}
	if (placed == 0)
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "No deep water around for an ambush.");
	return placed;
}

guint
lf_naval_get_passage(
	LfNaval *self,
	gint    *out_map_x,
	gint    *out_map_y
){
	g_return_val_if_fail(LF_IS_NAVAL(self), 0);

	if (out_map_x != NULL)
		*out_map_x = self->passage != 0 ? self->passage_to[0] : -1;
	if (out_map_y != NULL)
		*out_map_y = self->passage != 0 ? self->passage_to[1] : -1;
	return self->passage;
}

/* the deepest of a pixel's points, when deep enough for @need metres */
static gboolean
deep_point(
	LfNaval *self,
	gint     map_x,
	gint     map_y,
	gdouble  need,
	gdouble *out_x,
	gdouble *out_z
){
	gdouble best;
	gint ox;
	gint oz;
	gint u;
	gint v;

	lf_map_coords_map_pixel_to_world_coord(map_x, map_y, &ox, &oz);
	best = need;
	*out_x = 0.0;
	*out_z = 0.0;
	for (v = 1; v < 8; v++) {
		for (u = 1; u < 8; u++) {
			gdouble x;
			gdouble z;
			gdouble d;

			x = (gdouble)ox + (gdouble)u * 4096.0;
			z = (gdouble)oz + (gdouble)v * 4096.0;
			d = lf_sea_get_depth(self->sea, x, z);
			if (d >= best) {
				best = d;
				*out_x = x;
				*out_z = z;
			}
		}
	}
	return best > need || (*out_x != 0.0 || *out_z != 0.0);
}

gboolean
lf_naval_interrupt_crossing(
	LfNaval  *self,
	gint      from_x,
	gint      from_y,
	gint      to_x,
	gint      to_y,
	GError  **error
){
	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);
	return interrupt_crossing(self, from_x, from_y, to_x, to_y, TRUE, 0, error);
}

gboolean
lf_naval_interrupt_crossing_at(
	LfNaval  *self,
	gint      at_x,
	gint      at_y,
	gint      to_x,
	gint      to_y,
	gint      minutes_left,
	GError  **error
){
	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);
	return interrupt_crossing(self, at_x, at_y, to_x, to_y, FALSE, MAX(minutes_left, 0), error);
}

/*
 * interrupt_crossing:
 * Puts the player at the helm of a passage cog in deep water on the line
 * from (@from_x, @from_y) to (@to_x, @to_y): the first deep water walking
 * back from the end with @near_port (U15.2's crossing ambushed after the
 * trip), else walking on from the start (the gaps unit: the ambush
 * where the journey was cut), and the attackers close in.  The voyage's
 * @minutes_left pass when the passage goes on to port.
 */
static gboolean
interrupt_crossing(
	LfNaval  *self,
	gint      from_x,
	gint      from_y,
	gint      to_x,
	gint      to_y,
	gboolean  near_port,
	gint      minutes_left,
	GError  **error
){
	g_autoptr(LfShip) cog = NULL;
	LfArrivalPoint arrival;
	LfSeabed *seabed;
	LfWorld *world;
	gdouble x;
	gdouble z;
	gfloat feet[3];
	gdouble heading;
	gint steps;
	gint i;
	gint at_x;
	gint at_y;
	gboolean found;
	guint id;

	if (!lf_naval_is_enabled(self)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Naval combat is off (sea.combat in the options).");
		return FALSE;
	}
	world = lf_session_get_world(self->session);
	seabed = lf_sea_get_seabed(self->sea);
	if (world == NULL || seabed == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "There is no sea to cross.");
		return FALSE;
	}

	/* --- the ambush falls as the ship nears port: the first deep
	 * water walking back from the crossing's end --- */
	steps = MAX(ABS(to_x - from_x), ABS(to_y - from_y));
	found = FALSE;
	at_x = to_x;
	at_y = to_y;
	x = 0.0;
	z = 0.0;
	for (i = 0; i <= steps && !found; i++) {
		gdouble t;

		t = steps > 0 ? (gdouble)i / (gdouble)steps : 0.0;
		if (near_port)
			t = 1.0 - t;
		at_x = from_x + (gint)floor((gdouble)(to_x - from_x) * t + 0.5);
		at_y = from_y + (gint)floor((gdouble)(to_y - from_y) * t + 0.5);
		if (!lf_seabed_is_sea_pixel(seabed, at_x, at_y))
			continue;
		found = deep_point(self, at_x, at_y, 4.0, &x, &z);
	}
	if (!found) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "The crossing has no open water.");
		return FALSE;
	}

	/* --- out at sea, at the passage ship's helm --- */
	if (!lf_world_teleport_map_pixel(world, at_x, at_y, LF_ARRIVAL_ORIGIN, error))
		return FALSE;
	if (lf_world_get_arrival(world, &arrival)) {
		lf_session_teleport_player(self->session, arrival.position);
		lf_world_update(world, arrival.position, 0.0, NULL);
	}
	cog = lf_ship_new(table_of(self), LF_SHIP_CLASS_COG, "Passage Cog");
	cog->crew = lf_ship_table_get_ship_type(table_of(self), LF_SHIP_CLASS_COG)->crew_min + 2u;
	id = lf_sea_own_ship(self->sea, cog, error);
	if (id == 0)
		return FALSE;
	{
		gdouble dx;
		gdouble dz;

		pixel_middle(to_x, to_y, &dx, &dz);
		heading = bearing_to(x, z, dx, dz);
	}
	if (!lf_sea_place_ship(self->sea, id, x, z, heading, error) ||
	    !lf_sea_get_deck_position(self->sea, id, feet)) {
		(void)lf_sea_remove_ship(self->sea, id, NULL);
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_FAILED, "The passage ship cannot be placed.");
		return FALSE;
	}
	lf_session_teleport_player(self->session, feet);
	lf_world_update(world, feet, 0.0, NULL);
	if (!lf_sea_board(self->sea, id, error)) {
		(void)lf_sea_remove_ship(self->sea, id, NULL);
		return FALSE;
	}
	self->passage = id;
	self->passage_to[0] = to_x;
	self->passage_to[1] = to_y;
	self->passage_minutes = minutes_left;
	self->passage_quiet = 0.0;
	say(self, "Sails on the horizon!  Your passage is attacked.");
	(void)lf_naval_ambush(self, NULL);
	emit_changed(self);
	return TRUE;
}

/* the passage goes on once the attackers are gone */
static void
step_passage(
	LfNaval *self,
	gdouble  delta
){
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorld *world;
	LfShip *ship;
	gboolean threat;
	guint i;

	if (self->passage == 0)
		return;
	ship = lf_sea_find_ship(self->sea, self->passage);
	if (ship == NULL || ship->state == LF_SHIP_STATE_WRECKED) {
		say(self, "The passage ship is lost.");
		self->passage = 0;
		return;
	}
	threat = FALSE;
	for (i = 0; i < self->ships->len && !threat; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		threat = lf_naval_ship_is_hostile(ns, self->infamous) &&
		         metres_between(ns->ship->world_x, ns->ship->world_z, ship->world_x, ship->world_z) < 1500.0;
	}
	if (threat || self->boarding != 0 || self->prize != 0) {
		self->passage_quiet = 0.0;
		return;
	}
	self->passage_quiet += delta;
	if (self->passage_quiet < 8.0)
		return;

	/* --- quiet water: on to port --- */
	self->sea->helm = 0;
	(void)lf_sea_remove_ship(self->sea, self->passage, NULL);
	self->passage = 0;
	world = lf_session_get_world(self->session);
	if (!lf_world_teleport_map_pixel(world, self->passage_to[0], self->passage_to[1], LF_ARRIVAL_ORIGIN, &error)) {
		g_message("naval: the passage cannot go on: %s", error->message);
		return;
	}
	if (lf_world_get_arrival(world, &arrival))
		lf_session_teleport_player(self->session, arrival.position);
	/* the gaps unit: the rest of the voyage passes on the way */
	if (self->passage_minutes > 0) {
		LfWorldTime *clock;

		clock = lf_session_get_world_time(self->session);
		if (clock != NULL)
			lf_world_time_raise_time(clock, (gdouble)self->passage_minutes * 60.0);
		self->passage_minutes = 0;
	}
	say(self, "The passage goes on; you come safe to port.");
	emit_changed(self);
}

/* ================================================================== */
/* The tick                                                           */
/* ================================================================== */

/* the game's day number (for wages), -1 without a clock */
static gint
day_number(LfNaval *self)
{
	LfWorldTime *clock;

	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	return clock != NULL ? (gint)(lf_world_time_to_seconds(clock) / (guint64)LF_WORLD_TIME_SECONDS_PER_DAY) : -1;
}

void
lf_naval_step(
	LfNaval *self,
	gdouble  delta
){
	LfShip *helm;
	gdouble px;
	gdouble pz;
	gboolean outside;
	gint day;
	guint i;

	g_return_if_fail(LF_IS_NAVAL(self));

	if (!isfinite(delta) || delta <= 0.0 || !sailing(self))
		return;
	delta = MIN(delta, 0.25);
	self->clock += delta;
	outside = lf_sea_plan(self->sea) != NULL;

	/* --- back from a deck: your own helm again --- */
	if (outside && self->reboard != 0) {
		g_autoptr(GError) error = NULL;
		guint fleet_id;

		fleet_id = self->reboard;
		self->reboard = 0;
		if (lf_sea_get_helm_ship(self->sea) == 0 && lf_sea_find_ship(self->sea, fleet_id) != NULL) {
			gfloat feet[3];

			/* over her rail onto your own deck, then her helm */
			if (lf_sea_get_deck_position(self->sea, fleet_id, feet))
				lf_session_teleport_player(self->session, feet);
			if (!lf_sea_board(self->sea, fleet_id, &error))
				g_debug("naval: no helm after the deck: %s", error->message);
			else if (self->reboard_anchor)
				(void)lf_sea_set_anchor(self->sea, TRUE);
		}
		self->reboard_anchor = FALSE;
		if (self->boarding != 0) {
			LfNavalShip *ns;

			/* left her deck with her hands still standing: the grapples part */
			ns = lf_naval_find_ship(self, self->boarding);
			if (ns != NULL) {
				ns->state = LF_NAVAL_STATE_ENGAGING;
				ns->grapple_wait = 30.0;
			}
			lf_naval_change_morale(self, fleet_id, -10.0);
			say(self, "You cut the grapples and fall back to your own deck.");
			self->boarding = 0;
			self->spawned = FALSE;
			/* the gaps unit: a deck fight loaded from a save has its crews standing on decks */
			despawn_deck_crews(self);
			emit_changed(self);
		}
	}

	/* --- wages at the turn of the day --- */
	day = day_number(self);
	if (day >= 0) {
		if (self->last_day >= 0 && day > self->last_day && crews_enabled(self)) {
			gint days;

			for (days = MIN(day - self->last_day, 30); days > 0; days--)
				(void)lf_naval_pay_wages(self);
		}
		self->last_day = day;
	}

	if (!outside)
		return;
	helm = lf_naval_helm_ship(self);

	/* --- the player's broadsides load --- */
	{
		GHashTableIter iter;
		gpointer value;

		g_hash_table_iter_init(&iter, self->fleet);
		while (g_hash_table_iter_next(&iter, NULL, &value)) {
			LfNavalFleetState *state;

			state = (LfNavalFleetState *)value;
			state->reload[0] = MAX(state->reload[0] - delta, 0.0);
			state->reload[1] = MAX(state->reload[1] - delta, 0.0);
		}
		if (helm != NULL)
			helm->sail = MIN(helm->sail, lf_naval_get_rigging(self, helm->id));
	}

	/* --- the lanes: surveyed around the player, their merchants --- */
	if (!player_at_sea(self, &px, &pz))
		return;
	if (lanes_enabled(self)) {
		self->survey_timer -= delta;
		if (self->survey_timer <= 0.0) {
			gint map_x;
			gint map_y;

			self->survey_timer = 10.0;
			if (lf_travel_get_player_pixel(self->session, &map_x, &map_y)) {
				gpointer cell;

				cell = GINT_TO_POINTER(((map_y / 16) << 8) ^ (map_x / 16) ^ 0x40000);
				if (!g_hash_table_contains(self->surveyed, cell)) {
					g_hash_table_add(self->surveyed, cell);
					(void)lf_naval_survey_lanes(self, map_x, map_y);
				}
			}
		}
	}
	self->traffic_timer -= delta;
	if (self->traffic_timer <= 0.0) {
		self->traffic_timer = 2.0;
		step_traffic(self, px, pz, lanes_enabled(self));
	}

	/* --- the ships and their shots --- */
	for (i = 0; i < self->ships->len; i++)
		step_ai(self, (LfNavalShip *)g_ptr_array_index(self->ships, i), delta);
	/* the gaps unit: hulls touch, bows ram (with naval combat on) */
	if (lf_naval_is_enabled(self))
		step_collisions(self);
	step_shots(self, delta);
	if (lf_naval_is_enabled(self))
		step_passage(self, delta);

	/* --- a lane sailed at the helm may be watched --- */
	if (helm != NULL && lf_naval_is_enabled(self) && lf_naval_config_bool(self, "sea-ambushes") &&
	    self->boarding == 0 && self->passage == 0) {
		self->lane_ambush_timer += delta;
		if (self->lane_ambush_timer >= 60.0) {
			self->lane_ambush_timer = 0.0;
			self->lane_minutes++;
			for (i = 0; i < self->lanes->len; i++) {
				LfSeaLane *lane;

				lane = (LfSeaLane *)g_ptr_array_index(self->lanes, i);
				if (lf_sea_lane_get_distance(lane, px, pz) > LANE_SPAWN)
					continue;
				/* a crossing's chance spread over its twenty minutes */
				if (lf_naval_roll_ambush(seed_of(self), hash_string(self->lane_minutes, lane->id),
				                         config_double(self, "sea-ambush-chance", 0.15) / 20.0))
					(void)lf_naval_ambush(self, NULL);
				break;
			}
		}
	}
}

/* the crossing's key: the same crossing on the same day rolls the same */
static guint32
crossing_key(LfNaval *self)
{
	return mix32((guint32)self->crossing[0] * 73856093u ^ (guint32)self->crossing[1] * 19349663u ^
	             (guint32)self->crossing[2] * 83492791u ^ (guint32)self->crossing[3] * 2654435761u) ^
	       (guint32)MAX(day_number(self), 0);
}

/* a cut voyage with no water to fight on goes on to port: the rest of
 * its minutes pass and the player arrives (the gaps unit) */
static void
finish_voyage(
	LfNaval *self,
	gint     to_x,
	gint     to_y,
	gint     minutes_left
){
	g_autoptr(GError) error = NULL;
	LfArrivalPoint arrival;
	LfWorldTime *clock;
	LfWorld *world;

	clock = lf_session_get_world_time(self->session);
	if (clock != NULL && minutes_left > 0)
		lf_world_time_raise_time(clock, (gdouble)minutes_left * 60.0);
	world = lf_session_get_world(self->session);
	if (world == NULL || !lf_world_teleport_map_pixel(world, to_x, to_y, LF_ARRIVAL_ORIGIN, &error)) {
		g_message("naval: the passage cannot go on: %s", error != NULL ? error->message : "no world");
		return;
	}
	if (lf_world_get_arrival(world, &arrival))
		lf_session_teleport_player(self->session, arrival.position);
}

/* ================================================================== */
/* The hooks                                                          */
/* ================================================================== */

static gboolean
on_pre_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_naval_step(LF_NAVAL(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	step_deck(LF_NAVAL(user_data));
	return FALSE;
}

/* Activate at the helm with a ship alongside: the grapples */
static gboolean
on_activate(
	LfHookEvent *event,
	gpointer     user_data
){
	g_autoptr(GError) error = NULL;
	LfNaval *self;
	guint i;

	(void)event;
	self = LF_NAVAL(user_data);
	if (!lf_naval_is_enabled(self) || lf_naval_helm_ship(self) == NULL)
		return FALSE;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (ns->faction == LF_NAVAL_FACTION_MERCHANT && ns->state != LF_NAVAL_STATE_STRUCK && !self->infamous)
			continue;   /* a peaceful trader alongside: leave the helm as usual */
		if (lf_naval_can_grapple(self, ns->id)) {
			if (!lf_naval_grapple(self, ns->id, &error))
				say(self, error->message);
			return TRUE;
		}
	}
	return FALSE;
}

/* Crouch at the helm: the broadside on the side the player looks */
static void
on_helm_input(
	LfSea              *sea,
	const LfMotorInput *input,
	gdouble             delta,
	gpointer            user_data
){
	g_autoptr(GError) error = NULL;
	LfNaval *self;
	LfShip *helm;
	gfloat yaw;
	gfloat pitch;

	(void)sea;
	(void)delta;
	self = LF_NAVAL(user_data);
	if (input->crouch && !self->crouch_held && lf_naval_is_enabled(self) && (helm = lf_naval_helm_ship(self)) != NULL &&
	    lf_naval_get_guns(helm->klass) > 0) {
		LfNavalSide side;

		lf_session_get_player_look(self->session, &yaw, &pitch);
		side = angle_delta((gdouble)yaw - helm->heading) >= 0.0 ? LF_NAVAL_SIDE_PORT : LF_NAVAL_SIDE_STARBOARD;
		if (lf_naval_fire(self, 0, side, LF_NAVAL_SHOT_BOLT, &error) == 0)
			say(self, error->message);
	}
	self->crouch_held = input->crouch;
}

void
lf_naval_reset(LfNaval *self)
{
	g_return_if_fail(LF_IS_NAVAL(self));

	g_ptr_array_set_size(self->ships, 0);
	g_array_set_size(self->shots, 0);
	g_hash_table_remove_all(self->fleet);
	g_array_set_size(self->fighters, 0);
	g_array_set_size(self->prizes, 0);
	self->next_id = 1;
	self->names = 0;
	self->rng = 0x2545f491u ^ seed_of(self);
	self->infamous = FALSE;
	self->boarding = 0;
	self->boarding_fleet = 0;
	self->deck_mode = FALSE;
	self->deck_allies = 0;
	self->spawned = FALSE;
	self->prize = 0;
	self->reboard = 0;
	self->passage = 0;
	self->passage_minutes = 0;
	self->crossing_ship = FALSE;
	self->crossing_cut = -1;
	g_hash_table_remove_all(self->lost);
	g_hash_table_remove_all(self->courses);
	self->last_day = -1;
	emit_changed(self);
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_naval_reset(LF_NAVAL(user_data));
	return FALSE;
}

static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfNaval *self;

	(void)event;
	self = LF_NAVAL(user_data);
	if (!self->restored)
		lf_naval_reset(self);
	self->restored = FALSE;
	reconcile_crews(self);
	return FALSE;
}

/* the travel asked for: a ship passage may be ambushed */
static gboolean
on_travel_request(
	LfHookEvent *event,
	gpointer     user_data
){
	LfNaval *self;

	self = LF_NAVAL(user_data);
	self->crossing_ship = g_strcmp0(lf_hook_event_get_string(event, "transport"), "ship") == 0;
	self->crossing[0] = (gint)lf_hook_event_get_int(event, "from-x", -1);
	self->crossing[1] = (gint)lf_hook_event_get_int(event, "from-y", -1);
	self->crossing[2] = (gint)lf_hook_event_get_int(event, "map-x", -1);
	self->crossing[3] = (gint)lf_hook_event_get_int(event, "map-y", -1);
	self->crossing_minutes = (gint)lf_hook_event_get_int(event, "minutes", 0);
	self->crossing_cut = -1;
	/* the gaps unit: the ambush is rolled before the voyage and cuts it
	 * on the way (U15.2 rolled it after the whole crossing had passed) */
	if (self->crossing_ship && lf_naval_is_enabled(self) && lf_naval_config_bool(self, "sea-ambushes") &&
	    self->crossing_minutes > 1 && lf_naval_roll_ambush(seed_of(self), crossing_key(self),
	                                                       config_double(self, "sea-ambush-chance", 0.15))) {
		gdouble t;

		/* somewhere in the middle of the voyage, the same for the same crossing */
		t = 0.35 + 0.3 * unit_of(mix32(crossing_key(self) ^ 0x51ed27u));
		self->crossing_cut = CLAMP((gint)floor((gdouble)self->crossing_minutes * t), 1,
		                           self->crossing_minutes - 1);
		lf_hook_event_set_int(event, "interrupt-minutes", self->crossing_cut);
	}
	return FALSE;
}

static void
on_travelled(
	GObject  *travel,
	gpointer  result_ptr,
	gpointer  user_data
){
	const LfTravelResult *result;
	g_autoptr(GError) error = NULL;
	LfNaval *self;
	gint cut;

	(void)travel;
	self = LF_NAVAL(user_data);
	result = (const LfTravelResult *)result_ptr;
	cut = self->crossing_cut;
	self->crossing_cut = -1;
	if (!self->crossing_ship || result == NULL || cut < 0 || !result->interrupted ||
	    !lf_naval_is_enabled(self)) {
		self->crossing_ship = FALSE;
		return;
	}
	self->crossing_ship = FALSE;
	/* the voyage stopped where the ambush fell: the cog there, the rest
	 * of the voyage's minutes still to pass */
	if (!lf_naval_interrupt_crossing_at(self, result->to_x, result->to_y, self->crossing[2],
	                                    self->crossing[3], self->crossing_minutes - result->minutes,
	                                    &error)) {
		g_debug("naval: no ambush on the crossing: %s", error->message);
		/* no water to fight on after all: the voyage goes on to port */
		finish_voyage(self, self->crossing[2], self->crossing[3],
		              self->crossing_minutes - result->minutes);
	}
}

/* ================================================================== */
/* Saves                                                              */
/* ================================================================== */

GVariant *
lf_naval_save_state(LfNaval *self)
{
	GVariantBuilder ships;
	GVariantBuilder fleet;
	GVariantBuilder prizes;
	GVariantBuilder fighters;
	GVariantDict dict;
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	g_variant_builder_init(&ships, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;
		GVariantDict one;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		g_variant_dict_init(&one, NULL);
		g_variant_dict_insert(&one, "id", "u", ns->id);
		g_variant_dict_insert_value(&one, "ship", lf_ship_save_state(ns->ship));
		g_variant_dict_insert(&one, "faction", "s", nick_of(LF_TYPE_NAVAL_FACTION, (gint)ns->faction));
		g_variant_dict_insert(&one, "state", "s", nick_of(LF_TYPE_NAVAL_STATE, (gint)ns->state));
		g_variant_dict_insert(&one, "morale", "d", ns->morale);
		g_variant_dict_insert(&one, "rigging", "d", ns->rigging);
		g_variant_dict_insert(&one, "reload", "(dd)", ns->reload[0], ns->reload[1]);
		g_variant_dict_insert(&one, "cargo-value", "i", ns->cargo_value);
		g_variant_dict_insert(&one, "lane", "s", ns->lane != NULL ? ns->lane : "");
		g_variant_dict_insert(&one, "merchant", "u", ns->merchant);
		g_variant_dict_insert(&one, "tack", "i", ns->tack);
		g_variant_dict_insert(&one, "tack-time", "d", ns->tack_time);
		g_variant_builder_add_value(&ships, g_variant_dict_end(&one));
	}

	g_variant_builder_init(&fleet, G_VARIANT_TYPE("aa{sv}"));
	g_hash_table_iter_init(&iter, self->fleet);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		LfNavalFleetState *state;
		GVariantBuilder crew;
		GVariantDict one;

		state = (LfNavalFleetState *)value;
		g_variant_builder_init(&crew, G_VARIANT_TYPE("aa{sv}"));
		for (i = 0; i < state->roster->len; i++) {
			LfCrewMember *hand;
			GVariantDict h;

			hand = (LfCrewMember *)g_ptr_array_index(state->roster, i);
			g_variant_dict_init(&h, NULL);
			g_variant_dict_insert(&h, "name", "s", hand->name);
			g_variant_dict_insert(&h, "morale", "d", hand->morale);
			g_variant_dict_insert(&h, "wage", "i", hand->wage);
			g_variant_dict_insert(&h, "days", "u", hand->days);
			g_variant_dict_insert(&h, "unpaid", "u", hand->unpaid);
			g_variant_builder_add_value(&crew, g_variant_dict_end(&h));
		}
		g_variant_dict_init(&one, NULL);
		g_variant_dict_insert(&one, "id", "u", GPOINTER_TO_UINT(key));
		g_variant_dict_insert(&one, "rigging", "d", state->rigging);
		g_variant_dict_insert(&one, "reload", "(dd)", state->reload[0], state->reload[1]);
		g_variant_dict_insert_value(&one, "crew", g_variant_builder_end(&crew));
		g_variant_builder_add_value(&fleet, g_variant_dict_end(&one));
	}

	g_variant_builder_init(&prizes, G_VARIANT_TYPE("au"));
	for (i = 0; i < self->prizes->len; i++)
		g_variant_builder_add(&prizes, "u", g_array_index(self->prizes, guint, i));
	g_variant_builder_init(&fighters, G_VARIANT_TYPE("at"));
	for (i = 0; i < self->fighters->len; i++)
		g_variant_builder_add(&fighters, "t", g_array_index(self->fighters, guint64, i));

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "ships", g_variant_builder_end(&ships));
	g_variant_dict_insert_value(&dict, "fleet", g_variant_builder_end(&fleet));
	g_variant_dict_insert_value(&dict, "prizes", g_variant_builder_end(&prizes));
	g_variant_dict_insert_value(&dict, "fighters", g_variant_builder_end(&fighters));
	g_variant_dict_insert(&dict, "next-id", "u", self->next_id);
	g_variant_dict_insert(&dict, "names", "u", self->names);
	g_variant_dict_insert(&dict, "rng", "u", self->rng);
	g_variant_dict_insert(&dict, "infamous", "b", self->infamous);
	g_variant_dict_insert(&dict, "boarding", "u", self->boarding);
	g_variant_dict_insert(&dict, "boarding-fleet", "u", self->boarding_fleet);
	g_variant_dict_insert(&dict, "fighters-wanted", "u", self->fighters_wanted);
	g_variant_dict_insert(&dict, "fighters-after", "u", self->fighters_after);
	g_variant_dict_insert(&dict, "spawned", "b", self->spawned);
	g_variant_dict_insert(&dict, "prize", "u", self->prize);
	g_variant_dict_insert(&dict, "passage", "u", self->passage);
	g_variant_dict_insert(&dict, "passage-to", "(ii)", self->passage_to[0], self->passage_to[1]);
	g_variant_dict_insert(&dict, "last-day", "i", self->last_day);
	/* version 2 (the gaps unit): the voyage's minutes left, the lanes'
	 * lost merchants (their voyages) */
	g_variant_dict_insert(&dict, "passage-minutes", "i", self->passage_minutes);
	{
		g_autofree gpointer *keys = NULL;
		GVariantBuilder lost;
		guint n;
		guint k;

		keys = g_hash_table_get_keys_as_array(self->lost, &n);
		qsort(keys, n, sizeof(gpointer), compare_strings);
		g_variant_builder_init(&lost, G_VARIANT_TYPE("as"));
		for (k = 0; k < n; k++)
			g_variant_builder_add(&lost, "s", (const gchar *)keys[k]);
		g_variant_dict_insert_value(&dict, "lost", g_variant_builder_end(&lost));
	}
	return g_variant_dict_end(&dict);
}

static gboolean
nick_value(
	GVariant    *dict,
	const gchar *key,
	GType        type,
	gint        *out,
	GError     **error
){
	const gchar *text;

	if (!g_variant_lookup(dict, key, "&s", &text) || !lf_enum_from_nick(type, text, out)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: a ship's %s is missing or unknown", key);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_naval_restore_state(
	LfNaval   *self,
	GVariant  *state,
	GError   **error
){
	g_autoptr(GPtrArray) ships = NULL;
	g_autoptr(GHashTable) fleet = NULL;
	g_autoptr(GArray) prizes = NULL;
	g_autoptr(GArray) fighters = NULL;
	g_autoptr(GVariant) list = NULL;
	g_autoptr(GHashTable) ids = NULL;
	LfShipTable *table;
	GVariantIter iter;
	GVariant *child;
	guint next_id;
	guint u;

	g_return_val_if_fail(LF_IS_NAVAL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	table = table_of(self);
	if (table == NULL || !g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: the section is not a dictionary");
		return FALSE;
	}

	/* --- the ships near the player --- */
	ships = g_ptr_array_new_with_free_func((GDestroyNotify)lf_naval_ship_unref);
	ids = g_hash_table_new(g_direct_hash, g_direct_equal);
	next_id = 1;
	list = g_variant_lookup_value(state, "ships", G_VARIANT_TYPE("aa{sv}"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = child;
			g_autoptr(GVariant) record = NULL;
			LfNavalShip *ns;
			LfShip *ship;
			const gchar *lane;
			gint faction;
			gint nstate;
			guint id;

			record = g_variant_lookup_value(owned, "ship", G_VARIANT_TYPE_VARDICT);
			if (!g_variant_lookup(owned, "id", "u", &id) || id == 0 || record == NULL ||
			    g_hash_table_contains(ids, GUINT_TO_POINTER(id))) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: a ship has no unique id or record");
				return FALSE;
			}
			if (!nick_value(owned, "faction", LF_TYPE_NAVAL_FACTION, &faction, error) ||
			    !nick_value(owned, "state", LF_TYPE_NAVAL_STATE, &nstate, error))
				return FALSE;
			ship = lf_ship_new_from_state(table, record, error);
			if (ship == NULL)
				return FALSE;
			ns = naval_ship_new(ship);
			ns->id = id;
			ship->id = id;
			ns->faction = (LfNavalFaction)faction;
			ns->state = (LfNavalState)nstate;
			(void)g_variant_lookup(owned, "morale", "d", &ns->morale);
			(void)g_variant_lookup(owned, "rigging", "d", &ns->rigging);
			(void)g_variant_lookup(owned, "reload", "(dd)", &ns->reload[0], &ns->reload[1]);
			(void)g_variant_lookup(owned, "cargo-value", "i", &ns->cargo_value);
			(void)g_variant_lookup(owned, "merchant", "u", &ns->merchant);
			(void)g_variant_lookup(owned, "tack", "i", &ns->tack);
			(void)g_variant_lookup(owned, "tack-time", "d", &ns->tack_time);
			if (g_variant_lookup(owned, "lane", "&s", &lane) && lane[0] != '\0')
				ns->lane = g_strdup(lane);
			if (!isfinite(ns->morale) || !isfinite(ns->rigging) || !isfinite(ns->reload[0]) ||
			    !isfinite(ns->reload[1]) || !isfinite(ns->tack_time)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: ship %u has a broken number", id);
				lf_naval_ship_unref(ns);
				return FALSE;
			}
			ns->morale = CLAMP(ns->morale, 0.0, 100.0);
			ns->rigging = CLAMP(ns->rigging, 0.0, 1.0);
			ns->tack = ns->tack < 0 ? -1 : 1;
			ns->cargo_value = MAX(ns->cargo_value, 0);
			g_hash_table_add(ids, GUINT_TO_POINTER(id));
			next_id = MAX(next_id, id + 1u);
			g_ptr_array_add(ships, ns);
		}
	}

	/* --- the crews of the player's ships --- */
	fleet = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, fleet_state_free);
	g_clear_pointer(&list, g_variant_unref);
	list = g_variant_lookup_value(state, "fleet", G_VARIANT_TYPE("aa{sv}"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while ((child = g_variant_iter_next_value(&iter)) != NULL) {
			g_autoptr(GVariant) owned = child;
			g_autoptr(GVariant) crew = NULL;
			LfNavalFleetState *fs;
			GVariantIter hands;
			GVariant *hand;
			guint id;

			if (!g_variant_lookup(owned, "id", "u", &id) || id == 0) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: a crew has no ship");
				return FALSE;
			}
			fs = fleet_state_new();
			g_hash_table_insert(fleet, GUINT_TO_POINTER(id), fs);
			(void)g_variant_lookup(owned, "rigging", "d", &fs->rigging);
			(void)g_variant_lookup(owned, "reload", "(dd)", &fs->reload[0], &fs->reload[1]);
			if (!isfinite(fs->rigging) || !isfinite(fs->reload[0]) || !isfinite(fs->reload[1])) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "naval: ship %u's crew has a broken number", id);
				return FALSE;
			}
			fs->rigging = CLAMP(fs->rigging, 0.0, 1.0);
			crew = g_variant_lookup_value(owned, "crew", G_VARIANT_TYPE("aa{sv}"));
			if (crew == NULL)
				continue;
			g_variant_iter_init(&hands, crew);
			while ((hand = g_variant_iter_next_value(&hands)) != NULL) {
				g_autoptr(GVariant) held = hand;
				LfCrewMember *member;
				const gchar *name;
				gdouble morale;

				if (!g_variant_lookup(held, "name", "&s", &name))
					name = "";
				if (!g_variant_lookup(held, "morale", "d", &morale) || !isfinite(morale))
					morale = FRESH_MORALE;
				member = lf_crew_member_new(name, morale);
				(void)g_variant_lookup(held, "wage", "i", &member->wage);
				(void)g_variant_lookup(held, "days", "u", &member->days);
				(void)g_variant_lookup(held, "unpaid", "u", &member->unpaid);
				member->wage = MAX(member->wage, 0);
				g_ptr_array_add(fs->roster, member);
			}
		}
	}

	prizes = g_array_new(FALSE, FALSE, sizeof(guint));
	g_clear_pointer(&list, g_variant_unref);
	list = g_variant_lookup_value(state, "prizes", G_VARIANT_TYPE("au"));
	if (list != NULL) {
		g_variant_iter_init(&iter, list);
		while (g_variant_iter_next(&iter, "u", &u))
			g_array_append_val(prizes, u);
	}
	fighters = g_array_new(FALSE, FALSE, sizeof(guint64));
	g_clear_pointer(&list, g_variant_unref);
	list = g_variant_lookup_value(state, "fighters", G_VARIANT_TYPE("at"));
	if (list != NULL) {
		guint64 t;

		g_variant_iter_init(&iter, list);
		while (g_variant_iter_next(&iter, "t", &t))
			g_array_append_val(fighters, t);
	}

	/* --- commit --- */
	g_ptr_array_unref(self->ships);
	self->ships = g_steal_pointer(&ships);
	g_hash_table_unref(self->fleet);
	self->fleet = g_steal_pointer(&fleet);
	g_array_unref(self->prizes);
	self->prizes = g_steal_pointer(&prizes);
	g_array_unref(self->fighters);
	self->fighters = g_steal_pointer(&fighters);
	g_array_set_size(self->shots, 0);
	self->next_id = next_id;
	if (g_variant_lookup(state, "next-id", "u", &u))
		self->next_id = MAX(self->next_id, u);
	if (!g_variant_lookup(state, "names", "u", &self->names))
		self->names = 0;
	if (!g_variant_lookup(state, "rng", "u", &self->rng) || self->rng == 0)
		self->rng = 0x2545f491u;
	if (!g_variant_lookup(state, "infamous", "b", &self->infamous))
		self->infamous = FALSE;
	if (!g_variant_lookup(state, "boarding", "u", &self->boarding) || lf_naval_find_ship(self, self->boarding) == NULL)
		self->boarding = 0;
	if (!g_variant_lookup(state, "boarding-fleet", "u", &self->boarding_fleet))
		self->boarding_fleet = 0;
	/* the gaps unit: a fight on the decks is cut by a load (see lf_naval_step()) */
	self->deck_mode = FALSE;
	self->deck_allies = 0;
	if (!g_variant_lookup(state, "fighters-wanted", "u", &self->fighters_wanted))
		self->fighters_wanted = 0;
	if (!g_variant_lookup(state, "fighters-after", "u", &self->fighters_after))
		self->fighters_after = 0;
	if (!g_variant_lookup(state, "spawned", "b", &self->spawned))
		self->spawned = FALSE;
	self->fighters_wanted = MIN(self->fighters_wanted, (guint)LF_NAVAL_MAX_FIGHTERS);
	if (!g_variant_lookup(state, "prize", "u", &self->prize) || lf_naval_find_ship(self, self->prize) == NULL)
		self->prize = 0;
	if (!g_variant_lookup(state, "passage", "u", &self->passage))
		self->passage = 0;
	if (!g_variant_lookup(state, "passage-to", "(ii)", &self->passage_to[0], &self->passage_to[1]))
		self->passage = 0;
	if (!g_variant_lookup(state, "last-day", "i", &self->last_day))
		self->last_day = -1;
	/* version 2 (the gaps unit; the 1 -> 2 step adds both) */
	if (!g_variant_lookup(state, "passage-minutes", "i", &self->passage_minutes) || self->passage == 0)
		self->passage_minutes = 0;
	self->passage_minutes = MAX(self->passage_minutes, 0);
	g_hash_table_remove_all(self->lost);
	g_hash_table_remove_all(self->courses);
	{
		g_autoptr(GVariant) lost = NULL;
		GVariantIter it;
		const gchar *key;

		lost = g_variant_lookup_value(state, "lost", G_VARIANT_TYPE("as"));
		if (lost != NULL) {
			g_variant_iter_init(&it, lost);
			while (g_variant_iter_next(&it, "&s", &key))
				if (g_hash_table_size(self->lost) < LOST_MAX)
					g_hash_table_add(self->lost, g_strdup(key));
		}
	}
	/* a save on her deck goes back to the deck; outside, back at the helm */
	self->reboard = self->boarding != 0 ? self->boarding_fleet : 0;
	self->crouch_held = TRUE;
	reconcile_crews(self);
	emit_changed(self);
	return TRUE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_naval_save_state(LF_NAVAL(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfNaval *self;

	(void)error;
	self = LF_NAVAL(user_data);
	/* a broken section costs the fights and crews' names, never the character */
	if (!lf_naval_restore_state(self, state, &local))
		g_message("naval: save section skipped: %s", local->message);
	else
		self->restored = TRUE;
	return TRUE;
}

/* ================================================================== */
/* The HUD line                                                       */
/* ================================================================== */

gchar *
lf_naval_describe(LfNaval *self)
{
	GString *line;
	LfShip *helm;
	LfNavalShip *nearest;
	gdouble best;
	guint i;

	g_return_val_if_fail(LF_IS_NAVAL(self), NULL);

	if (!lf_naval_is_enabled(self))
		return NULL;
	if (self->boarding != 0) {
		LfNavalShip *ns;

		ns = lf_naval_find_ship(self, self->boarding);
		return g_strdup_printf("Boarding the %s: %u foes on her deck", ns != NULL ? ns->ship->name : "ship",
		                       lf_naval_get_fighters_left(self));
	}
	helm = lf_naval_helm_ship(self);
	if (helm == NULL)
		return NULL;
	line = g_string_new(NULL);
	if (lf_naval_get_guns(helm->klass) > 0) {
		gdouble port;
		gdouble starboard;

		port = lf_naval_get_reload(self, 0, LF_NAVAL_SIDE_PORT);
		starboard = lf_naval_get_reload(self, 0, LF_NAVAL_SIDE_STARBOARD);
		if (port > 0.0)
			g_string_append_printf(line, "Port %.0f s", ceil(port));
		else
			g_string_append(line, "Port ready");
		if (starboard > 0.0)
			g_string_append_printf(line, "  Starboard %.0f s", ceil(starboard));
		else
			g_string_append(line, "  Starboard ready");
	} else {
		g_string_append(line, "No ballistae");
	}
	g_string_append_printf(line, "  |  %u hands, morale %.0f", helm->crew, lf_naval_get_morale(self, helm->id));
	if (self->prize != 0) {
		LfNavalShip *ns;

		ns = lf_naval_find_ship(self, self->prize);
		if (ns != NULL)
			g_string_append_printf(line, "  |  The %s is yours: her hull or her hold", ns->ship->name);
	}
	nearest = NULL;
	best = G_MAXDOUBLE;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;
		gdouble d;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		if (!lf_naval_ship_is_hostile(ns, self->infamous))
			continue;
		d = helm_distance(self, ns);
		if (d < best) {
			best = d;
			nearest = ns;
		}
	}
	if (nearest != NULL && best < 2000.0) {
		gdouble rel;

		rel = angle_delta(bearing_to(helm->world_x, helm->world_z, nearest->ship->world_x, nearest->ship->world_z) -
		                  helm->heading);
		g_string_append_printf(line, "  |  %s %s %.0f m to %s", faction_word(nearest->faction),
		                       nick_of(LF_TYPE_SHIP_CLASS, (gint)nearest->ship->klass), best,
		                       fabs(rel) < 30.0 ? "ahead" : fabs(rel) > 150.0 ? "astern" :
		                       rel > 0.0 ? "port" : "starboard");
	}
	return g_string_free(line, FALSE);
}

/* ================================================================== */
/* Drawing                                                            */
/* ================================================================== */

void
lf_naval_draw(
	LfNaval      *self,
	const gfloat *eye,
	gdouble       time
){
	static const guint8 canvases[][3] = {
		{ 226, 216, 188 },   /* merchant: plain canvas */
		{  36,  32,  32 },   /* pirate: black */
		{ 168,  44,  36 },   /* privateer: red */
		{  52,  78, 150 }    /* navy: blue */
	};
	guint i;

	g_return_if_fail(LF_IS_NAVAL(self));
	g_return_if_fail(eye != NULL);

	if (!sailing(self) || lf_sea_plan(self->sea) == NULL)
		return;
	for (i = 0; i < self->ships->len; i++) {
		LfNavalShip *ns;

		ns = (LfNavalShip *)g_ptr_array_index(self->ships, i);
		lf_sea_draw_other_ship(self->sea, ns->ship, canvases[MIN((guint)ns->faction, 3u)], time);
	}
	for (i = 0; i < self->shots->len; i++) {
		const LfNavalProjectile *p;
		gfloat sea_y;
		gfloat at[3];

		p = &g_array_index(self->shots, LfNavalProjectile, i);
		if (!lf_sea_get_sea_level(self->sea, &sea_y) ||
		    !lf_sea_world_to_engine(self->sea, p->x, p->z, sea_y + (gfloat)p->height, at))
			continue;
		lf_sea_draw_shot(self->sea, at, p->height < 0.3);
	}
}

/* ================================================================== */
/* Attached to a session                                              */
/* ================================================================== */

static void
connect_hook(
	LfNaval     *self,
	LfHookPoint  point,
	LfHookFunc   func,
	gint         priority
){
	lf_hook_bus_connect_full(self->hooks, point, self->owner, func, self, NULL, priority);
}

LfNaval *
lf_naval_attach(LfSession *session)
{
	LfNaval *self;
	LfSaveGame *save;
	LfSea *sea;
	LfWorld *world;
	LfTravel *travel;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_naval_get_for_session(session);
	if (self != NULL)
		return self;
	sea = lf_sea_get_for_session(session);
	if (sea == NULL)
		return NULL;
	self = (LfNaval *)g_object_new(LF_TYPE_NAVAL, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), NAVAL_DATA_KEY, self, g_object_unref);
	self->owner = g_strdup_printf("%s:%p", NAVAL_OWNER, (gpointer)self);
	self->sea = (LfSea *)g_object_ref(sea);
	self->sea_changed_id = g_signal_connect(sea, "changed", G_CALLBACK(on_sea_changed), self);
	sea->helm_input = on_helm_input;
	sea->helm_input_data = self;
	self->rng ^= lf_session_get_seed(session);
	if (lf_session_get_config(session) != NULL)
		self->config = (LfConfig *)g_object_ref(lf_session_get_config(session));
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		connect_hook(self, LF_HOOK_NEW_GAME, on_new_game, -39);
		connect_hook(self, LF_HOOK_LOAD, on_load, -39);
		connect_hook(self, LF_HOOK_PRE_UPDATE, on_pre_update, 1);
		connect_hook(self, LF_HOOK_POST_UPDATE, on_post_update, 0);
		/* before the sea's (-5): at the helm with a ship alongside, grapple */
		connect_hook(self, LF_HOOK_ACTIVATE, on_activate, -6);
		connect_hook(self, LF_HOOK_TRAVEL_REQUEST, on_travel_request, 200);
	}
	travel = lf_session_get_travel(session);
	if (travel != NULL) {
		self->travel = G_OBJECT(travel);
		g_object_add_weak_pointer(self->travel, (gpointer *)&self->travel);
		self->travel_id = g_signal_connect(travel, "travelled", G_CALLBACK(on_travelled), self);
	}
	world = lf_session_get_world(session);
	if (world != NULL)
		lf_world_set_custom_interior_func(world, LF_NAVAL_INTERIOR_PREFIX, build_deck, NULL, NULL);
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_NAVAL_SAVE_SECTION, LF_SAVE_VERSION_NAVAL, section_save,
		                              section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfNaval *
lf_naval_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfNaval *)g_object_get_data(G_OBJECT(session), NAVAL_DATA_KEY);
}
