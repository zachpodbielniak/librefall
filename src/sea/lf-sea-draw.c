/*
 * lf-sea-draw.c - the sea in the 3D view: procedural low-poly ships,
 * quays, berths, the harbours' posts and the lighthouses
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.1 (docs/sea/ships.org, "Presentation").  Every shape is
 * our own, built here from triangles, boxes and cylinders: a hull of
 * five stations narrowing to the bow and the keel, masts, square or
 * fore-and-aft canvas the sail set fills, oars for the boats that row;
 * a plank quay on pilings, two huts at its foot, a striped lighthouse
 * whose lamp and a tall beam of light burn at night.  No Bethesda art.
 * The colours are shaded by the scene's ambient and sun light, the lamp
 * is not.  The sea's surface itself is the player's water (the water
 * renderer; M14's shader hooks in there).
 */

#include "sea/lf-sea-private.h"
#include "sea/lf-naval-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* draw harbours and ships this near the eye (metres) */
#define DRAW_REACH (1600.0)
/* the lighthouse */
#define TOWER_HEIGHT (16.0f)
#define TOWER_RADIUS (2.4f)

typedef struct {
	gfloat   light;      /* the scene's light on our colours, 0.2 .. 1 */
	gboolean tinted;     /* U15.2: another canvas than the fleet's */
	guint8   canvas[3];
} SeaView;

static void
view_free(gpointer data)
{
	g_free(data);
}

static SeaView *
view_of(LfSea *self)
{
	if (self->view == NULL) {
		self->view = g_new0(SeaView, 1);
		self->view_free = view_free;
	}
	return (SeaView *)self->view;
}

static GrlColor
shade(
	SeaView *view,
	guint8   r,
	guint8   g,
	guint8   b
){
	GrlColor color;

	color.r = (guint8)CLAMP((gfloat)r * view->light, 0.0f, 255.0f);
	color.g = (guint8)CLAMP((gfloat)g * view->light, 0.0f, 255.0f);
	color.b = (guint8)CLAMP((gfloat)b * view->light, 0.0f, 255.0f);
	color.a = 255;
	return color;
}

static void
tri(
	gfloat          ax,
	gfloat          ay,
	gfloat          az,
	gfloat          bx,
	gfloat          by,
	gfloat          bz,
	gfloat          cx,
	gfloat          cy,
	gfloat          cz,
	const GrlColor *color
){
	GrlVector3 a;
	GrlVector3 b;
	GrlVector3 c;

	a.x = ax;
	a.y = ay;
	a.z = az;
	b.x = bx;
	b.y = by;
	b.z = bz;
	c.x = cx;
	c.y = cy;
	c.z = cz;
	grl_draw_triangle_3d(&a, &b, &c, color);
}

static void
box(
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          w,
	gfloat          h,
	gfloat          l,
	const GrlColor *color
){
	GrlVector3 at;

	at.x = x;
	at.y = y;
	at.z = z;
	grl_draw_cube(&at, w, h, l, color);
}

static void
cylinder(
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          top,
	gfloat          bottom,
	gfloat          height,
	const GrlColor *color
){
	GrlVector3 at;

	at.x = x;
	at.y = y;
	at.z = z;
	grl_draw_cylinder(&at, top, bottom, height, 8, color);
}

/* ------------------------------------------------------------------ */
/* Ships                                                               */
/* ------------------------------------------------------------------ */

/*
 * draw_hull:
 * In the ship's frame (+Z forward, +X to port, Y up from the
 * waterline): five stations from the transom to the stem, each a deck
 * edge at @freeboard and a keel edge at -@draft, the sides between
 * them, the transom and the deck.
 */
static void
draw_hull(
	SeaView *view,
	gfloat   length,
	gfloat   beam,
	gfloat   freeboard,
	gfloat   draft,
	gboolean wrecked
){
	static const gfloat station_z[5] = { -0.5f, -0.25f, 0.05f, 0.3f, 0.5f };
	static const gfloat deck_w[5] = { 0.72f, 0.95f, 1.0f, 0.8f, 0.0f };
	static const gfloat keel_w[5] = { 0.35f, 0.3f, 0.28f, 0.18f, 0.0f };
	GrlColor planks;
	GrlColor dark;
	GrlColor deck;
	gfloat half;
	gint i;

	planks = wrecked ? shade(view, 70, 60, 52) : shade(view, 118, 78, 44);
	dark = shade(view, 72, 46, 26);
	deck = shade(view, 168, 130, 86);
	half = beam * 0.5f;
	for (i = 0; i < 4; i++) {
		gfloat z0;
		gfloat z1;
		gfloat d0;
		gfloat d1;
		gfloat k0;
		gfloat k1;
		gfloat kz1;
		gfloat side;

		z0 = station_z[i] * length;
		z1 = station_z[i + 1] * length;
		/* the stem rakes forward over a shorter keel */
		kz1 = i == 3 ? z1 - length * 0.08f : z1;
		d0 = deck_w[i] * half;
		d1 = deck_w[i + 1] * half;
		k0 = keel_w[i] * half;
		k1 = keel_w[i + 1] * half;
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			/* the side: deck edge to keel edge, two triangles */
			tri(side * d0, freeboard, z0, side * d1, freeboard, z1, side * k1, -draft, kz1,
			    i % 2 == 0 ? &planks : &dark);
			tri(side * d0, freeboard, z0, side * k1, -draft, kz1, side * k0, -draft, z0,
			    i % 2 == 0 ? &planks : &dark);
		}
		/* the bottom between the keel edges */
		tri(-k0, -draft, z0, k0, -draft, z0, k1, -draft, kz1, &dark);
		tri(-k0, -draft, z0, k1, -draft, kz1, -k1, -draft, kz1, &dark);
		/* the deck */
		tri(-d0, freeboard, z0, d0, freeboard, z0, d1, freeboard, z1, &deck);
		tri(-d0, freeboard, z0, d1, freeboard, z1, -d1, freeboard, z1, &deck);
	}
	/* the transom */
	tri(-deck_w[0] * half, freeboard, station_z[0] * length, deck_w[0] * half, freeboard, station_z[0] * length,
	    keel_w[0] * half, -draft, station_z[0] * length, &dark);
	tri(-deck_w[0] * half, freeboard, station_z[0] * length, keel_w[0] * half, -draft, station_z[0] * length,
	    -keel_w[0] * half, -draft, station_z[0] * length, &dark);
	/* the gunwale: a rail along both sides */
	box(half * 0.97f, freeboard + 0.25f, -length * 0.1f, 0.15f, 0.5f, length * 0.75f, &dark);
	box(-half * 0.97f, freeboard + 0.25f, -length * 0.1f, 0.15f, 0.5f, length * 0.75f, &dark);
}

/* the masts and their canvas, filled by the sail set */
static void
draw_rig(
	SeaView          *view,
	const LfShipType *type,
	const LfShip     *ship,
	gfloat            freeboard
){
	GrlColor wood;
	GrlColor canvas;
	guint m;

	wood = shade(view, 92, 62, 36);
	canvas = view->tinted ? shade(view, view->canvas[0], view->canvas[1], view->canvas[2]) :
	         shade(view, 226, 216, 188);
	for (m = 0; m < type->masts; m++) {
		gfloat z;
		gfloat height;
		gfloat yard;
		gfloat drop;

		/* the main mast amidships, a foremast ahead, a mizzen abaft */
		z = m == 0 ? 0.02f * (gfloat)type->length : m == 1 ? 0.28f * (gfloat)type->length :
		    -0.3f * (gfloat)type->length;
		height = (gfloat)type->length * (m == 0 ? 0.8f : 0.6f) * (type->length > 15.0 ? 0.9f : 1.0f);
		cylinder(0.0f, freeboard, z, 0.12f + (gfloat)type->beam * 0.012f, 0.18f + (gfloat)type->beam * 0.02f,
		         height, &wood);
		yard = (gfloat)type->beam * (type->rig == LF_SHIP_RIG_SQUARE ? 0.85f : 0.7f);
		drop = height * 0.6f * (gfloat)MAX(ship->sail, 0.06);
		if (type->rig == LF_SHIP_RIG_SQUARE) {
			gfloat top;
			gfloat belly;

			top = freeboard + height * 0.92f;
			box(0.0f, top + 0.1f, z, yard * 2.0f, 0.18f, 0.18f, &wood);
			/* the sail hangs from the yard, bellied ahead with the wind */
			belly = (gfloat)ship->sail * 0.8f;
			tri(-yard, top, z + 0.1f, yard, top, z + 0.1f, yard * 0.92f, top - drop, z + 0.1f + belly, &canvas);
			tri(-yard, top, z + 0.1f, yard * 0.92f, top - drop, z + 0.1f + belly, -yard * 0.92f, top - drop,
			    z + 0.1f + belly, &canvas);
		} else {
			gfloat foot;
			gfloat boom;

			/* a fore-and-aft sail: from the masthead down to a boom aft */
			foot = freeboard + 1.4f;
			boom = (gfloat)type->length * (m == 0 ? 0.32f : 0.22f) * (gfloat)MAX(ship->sail, 0.15);
			box(0.0f, foot, z - boom * 0.5f, 0.14f, 0.14f, boom, &wood);
			if (ship->sail > 0.0) {
				gfloat swing;

				swing = (gfloat)ship->sail * 0.6f;
				tri(0.0f, freeboard + height * 0.95f, z, 0.0f, foot + 0.1f, z, swing, foot + 0.1f, z - boom, &canvas);
			}
		}
	}
}

/* oars out on both sides, swept by the stroke */
static void
draw_oars(
	SeaView          *view,
	const LfShipType *type,
	const LfShip     *ship,
	gfloat            freeboard,
	gdouble           time
){
	GrlColor wood;
	gfloat sweep;
	gint pairs;
	gint i;

	if (type->oars <= 0.0)
		return;
	wood = shade(view, 150, 112, 70);
	sweep = fabs(ship->speed) > 0.05 ? (gfloat)sin(time * 3.0) * 0.6f : 0.0f;
	pairs = ship->klass == LF_SHIP_CLASS_ROWBOAT ? 1 : 4;
	for (i = 0; i < pairs; i++) {
		gfloat z;
		gfloat side;

		z = pairs == 1 ? 0.0f : ((gfloat)i - 1.5f) * (gfloat)type->length * 0.15f;
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			gfloat out;

			out = (gfloat)type->beam * 0.5f + 1.0f;
			box(side * out, freeboard * 0.5f, z + sweep, 2.0f, 0.08f, 0.08f, &wood);
			box(side * (out + 0.9f), freeboard * 0.2f - 0.05f, z + sweep, 0.5f, 0.05f, 0.25f, &wood);
		}
	}
}

static void
draw_ship(
	LfSea        *self,
	SeaView      *view,
	const LfShip *ship,
	const LfWind *wind,
	gfloat        sea_y,
	gdouble       time
){
	const LfShipType *type;
	gfloat at[3];
	gfloat freeboard;
	gfloat draft;
	gfloat heel;
	gfloat bob;

	type = lf_ship_table_get_ship_type(self->table, ship->klass);
	if (!lf_sea_world_to_engine(self, ship->world_x, ship->world_z, sea_y, at))
		return;
	draft = (gfloat)lf_ship_get_draft(self->table, ship);
	freeboard = (gfloat)MAX(lf_ship_get_freeboard(self->table, ship), 0.1);
	bob = ship->state == LF_SHIP_STATE_WRECKED ? -draft - freeboard * 0.5f :
	      (gfloat)lf_ship_get_bob(self->table, ship, wind, time);
	heel = ship->state == LF_SHIP_STATE_WRECKED ? 14.0f : (gfloat)lf_ship_get_heel(self->table, ship, wind);

	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1] + bob, at[2]);
	grl_rlgl_rotatef((gfloat)ship->heading, 0.0f, 1.0f, 0.0f);
	/* heel to starboard is a roll towards local -X */
	grl_rlgl_rotatef(heel, 0.0f, 0.0f, 1.0f);
	/* U15.3: with the detailed ships their models draw the hulls */
	if (!self->hide_hulls || ship->state == LF_SHIP_STATE_WRECKED)
		draw_hull(view, (gfloat)type->length, (gfloat)type->beam, freeboard, draft,
		          ship->state == LF_SHIP_STATE_WRECKED);
	if (ship->state != LF_SHIP_STATE_WRECKED) {
		draw_rig(view, type, ship, freeboard);
		draw_oars(view, type, ship, freeboard, time);
		/* a raised quarterdeck on the bigger ships */
		if (ship->klass >= LF_SHIP_CLASS_COG && !self->hide_hulls) {
			GrlColor deck;

			deck = shade(view, 150, 112, 72);
			box(0.0f, freeboard + 0.6f, -(gfloat)type->length * 0.36f, (gfloat)type->beam * 0.8f, 1.2f,
			    (gfloat)type->length * 0.24f, &deck);
		}
	}
	grl_rlgl_pop_matrix();
}

/* ------------------------------------------------------------------ */
/* Harbours                                                            */
/* ------------------------------------------------------------------ */

/* a hut: walls, a pitched roof, a post with a board in front */
static void
draw_hut(
	SeaView      *view,
	const gfloat *at,
	gfloat        yaw,
	guint8        r,
	guint8        g,
	guint8        b
){
	GrlColor walls;
	GrlColor roof;
	GrlColor board;

	walls = shade(view, 172, 150, 120);
	roof = shade(view, r, g, b);
	board = shade(view, 120, 84, 50);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1], at[2]);
	grl_rlgl_rotatef(yaw, 0.0f, 1.0f, 0.0f);
	/* the hut stands behind its post (away from the sea) */
	box(0.0f, 1.6f, -5.0f, 6.0f, 3.2f, 5.0f, &walls);
	tri(-3.3f, 3.2f, -7.7f, 3.3f, 3.2f, -7.7f, 0.0f, 5.0f, -7.7f, &roof);
	tri(-3.3f, 3.2f, -2.3f, 0.0f, 5.0f, -2.3f, 3.3f, 3.2f, -2.3f, &roof);
	tri(-3.3f, 3.2f, -7.7f, 0.0f, 5.0f, -7.7f, 0.0f, 5.0f, -2.3f, &roof);
	tri(-3.3f, 3.2f, -7.7f, 0.0f, 5.0f, -2.3f, -3.3f, 3.2f, -2.3f, &roof);
	tri(3.3f, 3.2f, -7.7f, 3.3f, 3.2f, -2.3f, 0.0f, 5.0f, -2.3f, &roof);
	tri(3.3f, 3.2f, -7.7f, 0.0f, 5.0f, -2.3f, 0.0f, 5.0f, -7.7f, &roof);
	/* the post the player activates, and its board in the roof's colour */
	box(0.0f, 0.9f, 0.0f, 0.15f, 1.8f, 0.15f, &board);
	box(0.0f, 1.7f, 0.0f, 1.1f, 0.5f, 0.08f, &roof);
	grl_rlgl_pop_matrix();
}

static void
draw_lighthouse(
	LfSea        *self,
	SeaView      *view,
	const gfloat *at,
	const gfloat *eye,
	gboolean      lit,
	gdouble       time
){
	GrlColor white;
	GrlColor red;
	GrlColor glass;
	gfloat y;
	gint band;

	white = shade(view, 222, 218, 206);
	red = shade(view, 160, 48, 40);
	(void)self;
	y = at[1];
	for (band = 0; band < 4; band++) {
		gfloat t0;
		gfloat t1;

		t0 = (gfloat)band / 4.0f;
		t1 = (gfloat)(band + 1) / 4.0f;
		cylinder(at[0], y + TOWER_HEIGHT * t0, at[2], TOWER_RADIUS * (1.0f - 0.3f * t1),
		         TOWER_RADIUS * (1.0f - 0.3f * t0), TOWER_HEIGHT * 0.25f, band % 2 == 0 ? &white : &red);
	}
	/* the gallery and the lamp room */
	cylinder(at[0], y + TOWER_HEIGHT, at[2], TOWER_RADIUS * 0.95f, TOWER_RADIUS * 0.95f, 0.3f, &red);
	if (lit) {
		GrlColor lamp = { 255, 236, 150, 255 };
		LrgBeaconStyle style;
		LrgBeaconShape shape;
		GrlVector3 centre;
		gfloat foot[3];

		centre.x = at[0];
		centre.y = y + TOWER_HEIGHT + 1.3f;
		centre.z = at[2];
		grl_draw_sphere(&centre, 1.3f + 0.1f * (gfloat)sin(time * 2.0), &lamp);
		/* the beam: a tall column of light seen far out at sea */
		lrg_beacon_style_init(&style);
		style.min_radius = 0.6f;
		style.radius_per_unit = 0.004f;
		style.max_radius = 6.0f;
		style.height = 140.0f;
		style.fade_near = 0.0f;
		style.fade_far = 0.4f;
		style.alpha = 0.35f;
		style.marker_size = 0.0f;
		style.bob_amplitude = 0.0f;
		style.bob_period = 0.0f;
		foot[0] = at[0];
		foot[1] = y + TOWER_HEIGHT + 1.3f;
		foot[2] = at[2];
		if (lrg_beacon_compute(&style, eye, foot, time, &shape))
			lrg_beacon_draw(&shape, 255, 230, 140);
	} else {
		glass = shade(view, 120, 150, 160);
		cylinder(at[0], y + TOWER_HEIGHT + 0.3f, at[2], TOWER_RADIUS * 0.6f, TOWER_RADIUS * 0.6f, 2.0f, &glass);
	}
	cylinder(at[0], y + TOWER_HEIGHT + 2.3f, at[2], 0.2f, TOWER_RADIUS * 0.7f, 1.2f, &red);
}

static void
draw_harbour(
	LfSea           *self,
	SeaView         *view,
	const LfHarbour *harbour,
	const gfloat    *eye,
	gfloat           sea_y,
	gboolean         lit,
	gdouble          time
){
	GrlColor planks;
	GrlColor piles;
	gfloat foot[3];
	gfloat head[3];
	gfloat at[3];
	gfloat dx;
	gfloat dz;
	gfloat length;
	gfloat deck_y;
	gfloat yaw;
	gfloat t;
	guint i;

	planks = shade(view, 140, 104, 66);
	piles = shade(view, 70, 50, 34);
	if (!lf_sea_world_to_engine(self, harbour->quay[0], harbour->quay[1], 0.0f, foot) ||
	    !lf_sea_world_to_engine(self, harbour->quay[2], harbour->quay[3], 0.0f, head))
		return;
	deck_y = MAX(sea_y + 1.4f, lf_sea_ground_engine_y(self, harbour->quay[0], harbour->quay[1]) + 0.3f);
	dx = head[0] - foot[0];
	dz = head[2] - foot[2];
	length = sqrtf(dx * dx + dz * dz);
	yaw = (gfloat)harbour->heading;

	/* --- the quay: a plank deck on pilings, from the shore out --- */
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(foot[0], deck_y, foot[2]);
	grl_rlgl_rotatef(yaw, 0.0f, 1.0f, 0.0f);
	box(0.0f, 0.0f, length * 0.5f, 4.0f, 0.3f, length, &planks);
	for (t = 4.0f; t < length; t += 8.0f) {
		cylinder(1.8f, -(deck_y - sea_y) - 4.0f, t, 0.2f, 0.25f, (deck_y - sea_y) + 4.0f, &piles);
		cylinder(-1.8f, -(deck_y - sea_y) - 4.0f, t, 0.2f, 0.25f, (deck_y - sea_y) + 4.0f, &piles);
	}
	/* the head: a wider platform the berths lie along */
	box(0.0f, 0.0f, length - 6.0f, 12.0f, 0.3f, 12.0f, &planks);
	grl_rlgl_pop_matrix();

	/* --- the berths: a bollard and a buoy each --- */
	for (i = 0; i < harbour->n_berths; i++) {
		GrlColor buoy;
		gdouble x;
		gdouble z;

		buoy = shade(view, 200, 160, 40);
		(void)lf_harbour_get_place(harbour, LF_HARBOUR_PLACE_BERTH, i, &x, &z, NULL);
		if (lf_sea_world_to_engine(self, x, z, sea_y, at))
			cylinder(at[0], sea_y - 0.3f, at[2], 0.35f, 0.45f, 0.9f, &buoy);
	}

	/* --- the shipyard (green board) and the crew hall (blue board) --- */
	if (lf_sea_world_to_engine(self, harbour->shipyard[0], harbour->shipyard[1], 0.0f, at)) {
		at[1] = lf_sea_ground_engine_y(self, harbour->shipyard[0], harbour->shipyard[1]);
		draw_hut(view, at, yaw, 60, 120, 60);
	}
	if (lf_sea_world_to_engine(self, harbour->crew_hall[0], harbour->crew_hall[1], 0.0f, at)) {
		at[1] = lf_sea_ground_engine_y(self, harbour->crew_hall[0], harbour->crew_hall[1]);
		draw_hut(view, at, yaw, 50, 70, 140);
	}
	/* the quay's post at its foot */
	box(foot[0], deck_y + 0.9f, foot[2], 0.2f, 1.8f, 0.2f, &piles);

	/* --- the lighthouse --- */
	if (lf_sea_config_bool(self, "sea-lighthouses") &&
	    lf_sea_world_to_engine(self, harbour->lighthouse[0], harbour->lighthouse[1], 0.0f, at)) {
		at[1] = lf_sea_ground_engine_y(self, harbour->lighthouse[0], harbour->lighthouse[1]);
		draw_lighthouse(self, view, at, eye, lit, time);
	}
}

/* ------------------------------------------------------------------ */
/* The frame                                                           */
/* ------------------------------------------------------------------ */

void
lf_sea_draw(
	LfSea        *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       time
){
	g_autoptr(GPtrArray) harbours = NULL;
	SeaView *view;
	LfLighting *lighting;
	LfWind wind;
	gdouble px;
	gdouble pz;
	gfloat sea_y;
	gboolean lit;
	guint i;

	g_return_if_fail(LF_IS_SEA(self));
	g_return_if_fail(assets == NULL || LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	if (!lf_sea_is_enabled(self) || !lf_sea_get_sea_level(self, &sea_y) || !lf_sea_get_player_world(self, &px, &pz))
		return;
	view = view_of(self);

	/* --- the scene's light on our colours --- */
	view->light = 1.0f;
	lighting = self->session != NULL ? lf_session_get_lighting(self->session) : NULL;
	if (lighting != NULL && lf_lighting_get_enabled(lighting)) {
		gfloat ambient[3];
		gfloat sun_dir[3];
		gfloat sun[3];
		gfloat level;

		lf_lighting_get_ambient(lighting, ambient);
		level = MAX(ambient[0], MAX(ambient[1], ambient[2]));
		if (lf_lighting_get_sun(lighting, sun_dir, sun))
			level += 0.7f * MAX(sun[0], MAX(sun[1], sun[2]));
		view->light = CLAMP(level, 0.2f, 1.0f);
	}
	lf_sea_get_wind(self, &wind);
	lit = lf_sea_lighthouses_lit(self);

	grl_rlgl_disable_backface_culling();
	/* --- the harbours around the player --- */
	if (lf_sea_config_bool(self, "sea-harbours")) {
		harbours = lf_sea_get_harbours_near(self, px, pz);
		for (i = 0; i < harbours->len; i++) {
			LfHarbour *harbour;

			harbour = (LfHarbour *)g_ptr_array_index(harbours, i);
			if (hypot(harbour->quay[0] - px, harbour->quay[1] - pz) / LF_SHIP_DF_UNITS_PER_METRE > DRAW_REACH)
				continue;
			draw_harbour(self, view, harbour, eye, sea_y, lit, time);
		}
	}
	/* --- the fleet --- */
	for (i = 0; i < self->ships->len; i++) {
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(self->ships, i);
		if (hypot(ship->world_x - px, ship->world_z - pz) / LF_SHIP_DF_UNITS_PER_METRE > DRAW_REACH)
			continue;
		draw_ship(self, view, ship, &wind, sea_y, time);
	}
	grl_rlgl_enable_backface_culling();
}

/* M15 (U15.2): a naval ship (no fleet's) in her faction's canvas */
void
lf_sea_draw_other_ship(
	LfSea        *self,
	const LfShip *ship,
	const guint8 *canvas,
	gdouble       time
){
	SeaView *view;
	LfWind wind;
	gfloat sea_y;

	g_return_if_fail(LF_IS_SEA(self));
	g_return_if_fail(ship != NULL);

	if (!lf_sea_get_sea_level(self, &sea_y))
		return;
	view = view_of(self);
	lf_sea_get_wind(self, &wind);
	view->tinted = canvas != NULL;
	if (canvas != NULL)
		memcpy(view->canvas, canvas, 3);
	grl_rlgl_disable_backface_culling();
	draw_ship(self, view, ship, &wind, sea_y, time);
	grl_rlgl_enable_backface_culling();
	view->tinted = FALSE;
}

/* M15 (U15.2): a shot in flight, or the splash where one fell */
void
lf_sea_draw_shot(
	LfSea        *self,
	const gfloat *at,
	gboolean      splash
){
	GrlColor iron;
	GrlColor foam;
	SeaView *view;

	g_return_if_fail(LF_IS_SEA(self));
	g_return_if_fail(at != NULL);

	view = view_of(self);
	if (splash) {
		foam = shade(view, 236, 240, 244);
		box(at[0], at[1] + 0.8f, at[2], 0.7f, 1.6f, 0.7f, &foam);
		return;
	}
	iron = shade(view, 40, 36, 34);
	box(at[0], at[1], at[2], 0.45f, 0.45f, 0.45f, &iron);
}

void
lf_sea_release_gpu(LfSea *self)
{
	g_return_if_fail(LF_IS_SEA(self));

	/* nothing is uploaded: the shapes are immediate; the view goes */
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
}
