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
	gfloat      light;      /* the scene's light on our colours, 0.2 .. 1 */
	gboolean    tinted;     /* U15.2: another canvas than the fleet's */
	guint8      canvas[3];
	/* the gaps unit: the seabed's props per tile and the charted wrecks
	 * per map pixel, made once (both are deterministic) */
	GHashTable *tiles;      /* packed tile -> GPtrArray of LfSeabedProp */
	GHashTable *wrecks;     /* packed pixel -> LfSeaFeature, or NULL for none */
	LfSeabed   *cached_for; /* weak: the seabed the tables are for */
} SeaView;

static void
view_free(gpointer data)
{
	SeaView *view;

	view = (SeaView *)data;
	g_clear_pointer(&view->tiles, g_hash_table_unref);
	g_clear_pointer(&view->wrecks, g_hash_table_unref);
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

/*
 * draw_rig:
 * The masts and their canvas, filled by the sail set: a yard and a
 * belly-filled course with reefing bands and seams, a smaller topsail
 * above it on the tall masts, the canvas furled on its yard when the
 * sail is nearly in, and on the cog and up a jib set from the
 * bowsprit; the fore-and-aft sails get a gaff and a seam.
 */
static void
draw_rig(
	SeaView          *view,
	const LfShipType *type,
	const LfShip     *ship,
	gfloat            freeboard
){
	GrlColor wood;
	GrlColor canvas;
	GrlColor band;
	GrlColor rope;
	guint m;

	wood = shade(view, 92, 62, 36);
	canvas = view->tinted ? shade(view, view->canvas[0], view->canvas[1], view->canvas[2]) :
	         shade(view, 226, 216, 188);
	band = view->tinted ? shade(view, (guint8)(view->canvas[0] * 3 / 4), (guint8)(view->canvas[1] * 3 / 4), (guint8)(view->canvas[2] * 3 / 4)) :
	       shade(view, 190, 178, 148);
	rope = shade(view, 70, 58, 44);
	for (m = 0; m < type->masts; m++) {
		gfloat z;
		gfloat height;
		gfloat yard;
		gfloat drop;

		/* the main mast amidships, a foremast ahead, a mizzen abaft */
		z = (gfloat)lf_ship_type_get_mast_z(type, m);
		height = (gfloat)lf_ship_type_get_mast_height(type, m);
		cylinder(0.0f, freeboard, z, 0.12f + (gfloat)type->beam * 0.012f, 0.18f + (gfloat)type->beam * 0.02f,
		         height, &wood);
		/* the cross-trees at the head of the mast */
		box(0.0f, freeboard + height * 0.88f, z, (gfloat)type->beam * 0.3f, 0.12f, 0.2f, &wood);
		yard = (gfloat)type->beam * (type->rig == LF_SHIP_RIG_SQUARE ? 0.85f : 0.7f);
		drop = height * 0.6f * (gfloat)MAX(ship->sail, 0.06);
		if (type->rig == LF_SHIP_RIG_SQUARE) {
			gfloat top;
			gfloat belly;
			gfloat k;

			top = freeboard + height * 0.92f;
			box(0.0f, top + 0.1f, z, yard * 2.0f, 0.18f, 0.18f, &wood);
			if (ship->sail < 0.12) {
				/* furled: a bundle of canvas lashed along the yard */
				box(0.0f, top - 0.2f, z, yard * 1.9f, 0.4f, 0.4f, &canvas);
				continue;
			}
			/* the sail hangs from the yard, bellied ahead with the wind */
			belly = (gfloat)ship->sail * 0.8f;
			tri(-yard, top, z + 0.1f, yard, top, z + 0.1f, yard * 0.92f, top - drop, z + 0.1f + belly, &canvas);
			tri(-yard, top, z + 0.1f, yard * 0.92f, top - drop, z + 0.1f + belly, -yard * 0.92f, top - drop,
			    z + 0.1f + belly, &canvas);
			/* reefing bands across it and seams down it */
			for (k = 0.3f; k < 0.9f; k += 0.3f)
				box(0.0f, top - drop * k, z + 0.13f + belly * k, yard * (2.0f - 0.16f * k), 0.07f, 0.04f, &band);
			for (k = -0.5f; k <= 0.51f; k += 0.5f)
				box(yard * k, top - drop * 0.5f, z + 0.14f + belly * 0.5f, 0.04f, drop * 0.98f, 0.04f, &band);
			/* a topsail above on the tall masts, smaller and flatter */
			if (height > 12.0f) {
				gfloat tt;
				gfloat td;

				tt = top + height * 0.05f;
				td = drop * 0.3f;
				box(0.0f, tt + 0.1f, z, yard * 1.4f, 0.12f, 0.12f, &wood);
				tri(-yard * 0.7f, tt, z + 0.1f, yard * 0.7f, tt, z + 0.1f, yard * 0.64f, tt - td, z + 0.1f + belly * 0.5f,
				    &canvas);
				tri(-yard * 0.7f, tt, z + 0.1f, yard * 0.64f, tt - td, z + 0.1f + belly * 0.5f, -yard * 0.64f, tt - td,
				    z + 0.1f + belly * 0.5f, &canvas);
			}
			/* the sheets from the clews down to the rail */
			box(yard * 0.9f, top - drop * 0.5f, z + belly * 0.5f, 0.03f, drop, 0.03f, &rope);
			box(-yard * 0.9f, top - drop * 0.5f, z + belly * 0.5f, 0.03f, drop, 0.03f, &rope);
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
				/* a gaff along the head and a reefing band */
				box(swing * 0.25f, freeboard + height * 0.95f - 0.3f, z - boom * 0.2f, 0.1f, 0.1f, boom * 0.5f, &wood);
				box(swing * 0.5f, foot + (height * 0.95f - 1.4f) * 0.4f, z - boom * 0.5f, 0.04f, 0.05f, boom * 0.5f,
				    &band);
			}
		}
	}
	/* a jib from the bowsprit to the foremast on the ships that have one */
	if (ship->klass >= LF_SHIP_CLASS_COG && type->masts > 0 && ship->sail >= 0.12) {
		gfloat z;
		gfloat height;
		gfloat bow;

		z = (gfloat)lf_ship_type_get_mast_z(type, type->masts > 1 ? 1u : 0u);
		height = (gfloat)lf_ship_type_get_mast_height(type, type->masts > 1 ? 1u : 0u);
		bow = (gfloat)type->length * 0.62f;
		tri(0.0f, freeboard + height * 0.8f, z + 0.3f, 0.0f, freeboard + 3.6f, bow, (gfloat)ship->sail * 0.4f,
		    freeboard + 1.6f, z + 0.5f, &canvas);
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

/*
 * draw_hut:
 * A hut: a stone footing, plank walls banded with beams, a pitched
 * roof with a ridge beam and eaves, a door with a lantern, shuttered
 * windows, a chimney, and a post with a board in front; @kind adds what
 * the trade keeps outside (0 the shipyard: a ship's ribs on a cradle
 * and a stack of planks; 1 the crew hall: a flagpole, a bench and a
 * barrel).
 */
static void
draw_hut(
	SeaView      *view,
	const gfloat *at,
	gfloat        yaw,
	guint8        r,
	guint8        g,
	guint8        b,
	gint          kind
){
	GrlColor walls;
	GrlColor beams;
	GrlColor roof;
	GrlColor eave;
	GrlColor board;
	GrlColor stone;
	GrlColor glass;
	GrlColor shutter;
	GrlColor door;
	GrlColor lamp = { 255, 214, 120, 255 };
	gfloat x;

	walls = shade(view, 172, 150, 120);
	beams = shade(view, 104, 74, 46);
	roof = shade(view, r, g, b);
	eave = shade(view, (guint8)(r * 3 / 4), (guint8)(g * 3 / 4), (guint8)(b * 3 / 4));
	board = shade(view, 120, 84, 50);
	stone = shade(view, 128, 124, 116);
	glass = shade(view, 96, 124, 140);
	shutter = shade(view, 70, 90, 60);
	door = shade(view, 84, 56, 34);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1], at[2]);
	grl_rlgl_rotatef(yaw, 0.0f, 1.0f, 0.0f);
	/* the hut stands behind its post (away from the sea) */
	box(0.0f, 0.25f, -5.0f, 6.4f, 0.5f, 5.4f, &stone);
	box(0.0f, 1.9f, -5.0f, 6.0f, 3.2f, 5.0f, &walls);
	/* corner posts and a rail beam round the top of the walls */
	box(-2.95f, 1.9f, -2.55f, 0.2f, 3.2f, 0.2f, &beams);
	box(2.95f, 1.9f, -2.55f, 0.2f, 3.2f, 0.2f, &beams);
	box(-2.95f, 1.9f, -7.45f, 0.2f, 3.2f, 0.2f, &beams);
	box(2.95f, 1.9f, -7.45f, 0.2f, 3.2f, 0.2f, &beams);
	box(0.0f, 3.4f, -2.45f, 6.1f, 0.18f, 0.12f, &beams);
	box(0.0f, 1.1f, -2.47f, 6.0f, 0.1f, 0.1f, &beams);
	/* the roof: a pitched pair of slopes with a ridge beam and deep eaves */
	tri(-3.5f, 3.5f, -7.9f, 3.5f, 3.5f, -7.9f, 0.0f, 5.2f, -7.9f, &eave);
	tri(-3.5f, 3.5f, -2.1f, 0.0f, 5.2f, -2.1f, 3.5f, 3.5f, -2.1f, &eave);
	tri(-3.5f, 3.5f, -7.9f, 0.0f, 5.2f, -7.9f, 0.0f, 5.2f, -2.1f, &roof);
	tri(-3.5f, 3.5f, -7.9f, 0.0f, 5.2f, -2.1f, -3.5f, 3.5f, -2.1f, &roof);
	tri(3.5f, 3.5f, -7.9f, 3.5f, 3.5f, -2.1f, 0.0f, 5.2f, -2.1f, &roof);
	tri(3.5f, 3.5f, -7.9f, 0.0f, 5.2f, -2.1f, 0.0f, 5.2f, -7.9f, &roof);
	box(0.0f, 5.22f, -5.0f, 0.2f, 0.16f, 6.0f, &beams);
	/* the door under the eave with a lantern bracket, and two shuttered windows */
	box(0.0f, 1.2f, -2.45f, 1.2f, 2.1f, 0.12f, &door);
	box(0.0f, 2.35f, -2.43f, 1.5f, 0.12f, 0.16f, &beams);
	box(0.9f, 2.0f, -2.35f, 0.08f, 0.5f, 0.08f, &beams);
	cylinder(0.9f, 1.45f, -2.3f, 0.12f, 0.1f, 0.3f, &lamp);
	for (x = -2.0f; x <= 2.01f; x += 4.0f) {
		box(x, 2.0f, -2.46f, 0.9f, 0.9f, 0.1f, &glass);
		box(x - 0.55f, 2.0f, -2.4f, 0.25f, 0.95f, 0.08f, &shutter);
		box(x + 0.55f, 2.0f, -2.4f, 0.25f, 0.95f, 0.08f, &shutter);
	}
	/* the chimney at the back */
	box(2.0f, 4.6f, -6.8f, 0.9f, 2.4f, 0.9f, &stone);
	box(2.0f, 5.9f, -6.8f, 1.1f, 0.2f, 1.1f, &beams);
	/* the post the player activates, and its board in the roof's colour */
	box(0.0f, 0.9f, 0.0f, 0.15f, 1.8f, 0.15f, &board);
	box(0.0f, 1.7f, 0.0f, 1.1f, 0.5f, 0.08f, &roof);
	box(0.0f, 1.98f, 0.0f, 1.2f, 0.06f, 0.12f, &beams);
	if (kind == 0) {
		GrlColor timber;
		gfloat t;

		/* a ship's ribs on a cradle beside the hut, and planks stacked */
		timber = shade(view, 130, 92, 54);
		box(-5.0f, 0.2f, -5.0f, 2.6f, 0.3f, 7.0f, &beams);
		for (t = -2.8f; t <= 2.81f; t += 1.2f) {
			box(-6.1f, 1.0f, -5.0f + t, 0.14f, 1.8f, 0.14f, &timber);
			box(-3.9f, 1.0f, -5.0f + t, 0.14f, 1.8f, 0.14f, &timber);
			box(-5.0f, 1.85f, -5.0f + t, 2.3f, 0.12f, 0.12f, &timber);
		}
		for (t = 0.0f; t < 4; t += 1.0f)
			box(4.8f, 0.2f + t * 0.22f, -3.0f, 3.2f, 0.18f, 0.7f, &timber);
	} else {
		GrlColor pole;
		GrlColor cloth;

		/* a flagpole with the hall's blue, a bench and a barrel */
		pole = shade(view, 110, 80, 50);
		cloth = shade(view, r, g, b);
		cylinder(4.6f, 0.0f, -2.0f, 0.05f, 0.09f, 6.0f, &pole);
		tri(4.6f, 5.9f, -2.0f, 4.6f, 4.9f, -2.0f, 4.6f, 5.4f, -3.4f, &cloth);
		box(-3.0f, 0.35f, -1.2f, 2.2f, 0.12f, 0.5f, &beams);
		box(-3.8f, 0.17f, -1.2f, 0.1f, 0.35f, 0.4f, &beams);
		box(-2.2f, 0.17f, -1.2f, 0.1f, 0.35f, 0.4f, &beams);
		cylinder(3.7f, 0.0f, -1.4f, 0.4f, 0.45f, 0.9f, &board);
	}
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
	GrlColor stone;
	GrlColor dark;
	GrlColor iron;
	GrlColor roof;
	gfloat y;
	gint band;
	gint k;

	white = shade(view, 222, 218, 206);
	red = shade(view, 160, 48, 40);
	stone = shade(view, 120, 118, 110);
	dark = shade(view, 52, 48, 46);
	iron = shade(view, 44, 44, 50);
	roof = shade(view, 92, 70, 60);
	(void)self;
	y = at[1];
	/* the stone plinth, a door at its foot and the tower in four striped bands */
	cylinder(at[0], y, at[2], TOWER_RADIUS * 1.25f, TOWER_RADIUS * 1.5f, 1.4f, &stone);
	box(at[0], y + 0.9f, at[2] + TOWER_RADIUS * 1.1f, 1.1f, 1.8f, 0.3f, &dark);
	for (band = 0; band < 4; band++) {
		gfloat t0;
		gfloat t1;

		t0 = (gfloat)band / 4.0f;
		t1 = (gfloat)(band + 1) / 4.0f;
		cylinder(at[0], y + 1.4f + (TOWER_HEIGHT - 1.4f) * t0, at[2], TOWER_RADIUS * (1.0f - 0.3f * t1),
		         TOWER_RADIUS * (1.0f - 0.3f * t0), (TOWER_HEIGHT - 1.4f) * 0.25f, band % 2 == 0 ? &white : &red);
	}
	/* small windows spiralling up the tower */
	for (k = 0; k < 6; k++) {
		gfloat ang;
		gfloat h;
		gfloat rad;

		ang = (gfloat)k * 1.9f;
		h = 3.2f + (gfloat)k * 2.0f;
		rad = TOWER_RADIUS * (1.0f - 0.3f * h / TOWER_HEIGHT);
		box(at[0] + cosf(ang) * rad, y + h, at[2] + sinf(ang) * rad, 0.35f, 0.7f, 0.35f, &dark);
	}
	/* the gallery: a deck, a ring of rail posts and a rail */
	cylinder(at[0], y + TOWER_HEIGHT, at[2], TOWER_RADIUS * 1.3f, TOWER_RADIUS * 1.0f, 0.4f, &red);
	for (k = 0; k < 12; k++) {
		gfloat ang;

		ang = (gfloat)k * (gfloat)G_PI / 6.0f;
		box(at[0] + cosf(ang) * TOWER_RADIUS * 1.25f, y + TOWER_HEIGHT + 0.9f, at[2] + sinf(ang) * TOWER_RADIUS * 1.25f,
		    0.1f, 1.0f, 0.1f, &iron);
		box(at[0] + cosf(ang + (gfloat)G_PI / 12.0f) * TOWER_RADIUS * 1.25f, y + TOWER_HEIGHT + 1.4f,
		    at[2] + sinf(ang + (gfloat)G_PI / 12.0f) * TOWER_RADIUS * 1.25f, 0.55f, 0.07f, 0.55f, &iron);
	}
	/* the lamp room */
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
	/* the mullions of the lamp room, the cap and a weather vane */
	for (k = 0; k < 4; k++) {
		gfloat ang;

		ang = (gfloat)k * (gfloat)G_PI / 2.0f + (gfloat)G_PI / 4.0f;
		box(at[0] + cosf(ang) * TOWER_RADIUS * 0.62f, y + TOWER_HEIGHT + 1.3f, at[2] + sinf(ang) * TOWER_RADIUS * 0.62f,
		    0.12f, 2.0f, 0.12f, &iron);
	}
	cylinder(at[0], y + TOWER_HEIGHT + 2.3f, at[2], 0.2f, TOWER_RADIUS * 0.7f, 1.2f, &red);
	cylinder(at[0], y + TOWER_HEIGHT + 3.5f, at[2], 0.03f, 0.05f, 1.4f, &iron);
	{
		gfloat swing;

		swing = (gfloat)time * 0.4f;
		box(at[0] + cosf(swing) * 0.4f, y + TOWER_HEIGHT + 4.7f, at[2] + sinf(swing) * 0.4f, 0.9f, 0.18f, 0.06f, &iron);
	}
	/* the keeper's cottage at the tower's foot */
	box(at[0] + 6.0f, y + 1.5f, at[2], 4.0f, 3.0f, 5.0f, &white);
	tri(at[0] + 3.8f, y + 3.0f, at[2] - 2.9f, at[0] + 8.2f, y + 3.0f, at[2] - 2.9f, at[0] + 6.0f, y + 4.6f, at[2] - 2.9f,
	    &roof);
	tri(at[0] + 3.8f, y + 3.0f, at[2] + 2.9f, at[0] + 6.0f, y + 4.6f, at[2] + 2.9f, at[0] + 8.2f, y + 3.0f, at[2] + 2.9f,
	    &roof);
	tri(at[0] + 3.8f, y + 3.0f, at[2] - 2.9f, at[0] + 6.0f, y + 4.6f, at[2] - 2.9f, at[0] + 6.0f, y + 4.6f, at[2] + 2.9f,
	    &roof);
	tri(at[0] + 3.8f, y + 3.0f, at[2] - 2.9f, at[0] + 6.0f, y + 4.6f, at[2] + 2.9f, at[0] + 3.8f, y + 3.0f, at[2] + 2.9f,
	    &roof);
	tri(at[0] + 8.2f, y + 3.0f, at[2] - 2.9f, at[0] + 8.2f, y + 3.0f, at[2] + 2.9f, at[0] + 6.0f, y + 4.6f, at[2] + 2.9f,
	    &roof);
	tri(at[0] + 8.2f, y + 3.0f, at[2] - 2.9f, at[0] + 6.0f, y + 4.6f, at[2] + 2.9f, at[0] + 6.0f, y + 4.6f, at[2] - 2.9f,
	    &roof);
	box(at[0] + 3.95f, y + 1.1f, at[2], 0.12f, 2.0f, 1.0f, &dark);
	box(at[0] + 3.95f, y + 2.0f, at[2] + 1.6f, 0.12f, 0.8f, 0.8f, &dark);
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
		draw_hut(view, at, yaw, 60, 120, 60, 0);
	}
	if (lf_sea_world_to_engine(self, harbour->crew_hall[0], harbour->crew_hall[1], 0.0f, at)) {
		at[1] = lf_sea_ground_engine_y(self, harbour->crew_hall[0], harbour->crew_hall[1]);
		draw_hut(view, at, yaw, 50, 70, 140, 1);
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
/* The seabed (the gaps unit, G6)                                      */
/* ------------------------------------------------------------------ */

/* the props and wrecks are drawn this near the eye (metres) */
#define SEABED_REACH (130.0)

/* underwater a colour is darker and bluer with the depth of the water */
static GrlColor
murk(
	SeaView *view,
	guint8   r,
	guint8   g,
	guint8   b,
	gdouble  depth
){
	gdouble f;

	f = CLAMP(1.0 - depth / 45.0, 0.3, 1.0);
	return shade(view, (guint8)CLAMP((gdouble)r * f * 0.8, 0.0, 255.0), (guint8)CLAMP((gdouble)g * f * 0.95, 0.0, 255.0),
	             (guint8)CLAMP((gdouble)b * f * 1.1 + 6.0, 0.0, 255.0));
}

/* a small stable hash for a shape's jitter */
static guint32
jitter(guint32 seed)
{
	seed ^= seed >> 16;
	seed *= 0x7feb352du;
	seed ^= seed >> 15;
	seed *= 0x846ca68bu;
	seed ^= seed >> 16;
	return seed;
}

/* 0 .. 1 from a seed and a salt */
static gfloat
unit_of(
	guint32 seed,
	guint32 salt
){
	return (gfloat)(jitter(seed * 0x9e3779b1u + salt) & 0xffffu) / 65535.0f;
}

/*
 * draw_boulder:
 * An irregular low-poly rock on the floor at (@x, @y, @z): a ring of
 * six at the foot, a narrower ring of six at 45 per cent of its height
 * and a peak, every vertex pushed about by the seed.
 */
static void
draw_boulder(
	const GrlColor *a,
	const GrlColor *b,
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          r,
	guint32         seed
){
	gfloat base[6][3];
	gfloat mid[6][3];
	gfloat top[3];
	gint k;

	for (k = 0; k < 6; k++) {
		gfloat ang;
		gfloat rr;

		ang = ((gfloat)k + 0.4f * (unit_of(seed, (guint32)k) - 0.5f)) * (gfloat)G_PI / 3.0f;
		rr = r * (0.8f + 0.4f * unit_of(seed, 16u + (guint32)k));
		base[k][0] = x + cosf(ang) * rr;
		base[k][1] = y - 0.15f * r;
		base[k][2] = z + sinf(ang) * rr;
		rr *= 0.72f + 0.15f * unit_of(seed, 32u + (guint32)k);
		mid[k][0] = x + cosf(ang + 0.2f) * rr;
		mid[k][1] = y + r * (0.4f + 0.2f * unit_of(seed, 48u + (guint32)k));
		mid[k][2] = z + sinf(ang + 0.2f) * rr;
	}
	top[0] = x + r * 0.2f * (unit_of(seed, 70u) - 0.5f);
	top[1] = y + r * (0.8f + 0.3f * unit_of(seed, 71u));
	top[2] = z + r * 0.2f * (unit_of(seed, 72u) - 0.5f);
	for (k = 0; k < 6; k++) {
		gint n;

		n = (k + 1) % 6;
		tri(base[k][0], base[k][1], base[k][2], base[n][0], base[n][1], base[n][2], mid[k][0], mid[k][1], mid[k][2],
		    (k & 1) != 0 ? a : b);
		tri(base[n][0], base[n][1], base[n][2], mid[n][0], mid[n][1], mid[n][2], mid[k][0], mid[k][1], mid[k][2],
		    (k & 1) != 0 ? b : a);
		tri(mid[k][0], mid[k][1], mid[k][2], mid[n][0], mid[n][1], mid[n][2], top[0], top[1], top[2],
		    (k & 1) != 0 ? b : a);
	}
}

/* a cluster of one to three boulders, mossy in the shallows */
static void
draw_rocks(
	SeaView            *view,
	const LfSeabedProp *prop,
	const gfloat       *floor_at
){
	GrlColor grey;
	GrlColor dark;
	guint count;
	guint i;

	if (prop->depth < 6.0) {
		grey = murk(view, 112, 120, 96, prop->depth);
		dark = murk(view, 84, 96, 70, prop->depth);
	} else {
		grey = murk(view, 116, 116, 120, prop->depth);
		dark = murk(view, 80, 82, 90, prop->depth);
	}
	count = 1u + prop->variant % 3u;
	for (i = 0; i < count; i++) {
		gfloat ang;
		gfloat off;
		gfloat r;

		ang = (gfloat)(prop->yaw * G_PI / 180.0) + (gfloat)i * 2.1f;
		off = i == 0 ? 0.0f : (gfloat)prop->size * 0.9f;
		r = (gfloat)prop->size * (i == 0 ? 1.0f : 0.55f + 0.25f * unit_of(prop->variant, i));
		draw_boulder(&grey, &dark, floor_at[0] + cosf(ang) * off, floor_at[1], floor_at[2] + sinf(ang) * off, r,
		             prop->variant * 3u + i);
	}
}

/* a bed of kelp: blades of four joined strips swaying with the swell */
static void
draw_kelp(
	SeaView            *view,
	const LfSeabedProp *prop,
	const gfloat       *floor_at,
	gdouble             time
){
	GrlColor low;
	GrlColor high;
	guint blades;
	guint i;

	low = murk(view, 70, 92, 38, prop->depth);
	high = murk(view, 110, 140, 52, prop->depth);
	blades = 5u + prop->variant % 5u;
	for (i = 0; i < blades; i++) {
		gfloat ang;
		gfloat off;
		gfloat bx;
		gfloat bz;
		gfloat height;
		gfloat phase;
		gfloat px;
		gfloat pz;
		gint seg;

		ang = (gfloat)i * 2.4f;
		off = 0.15f + 0.75f * unit_of(prop->variant, 100u + i);
		bx = floor_at[0] + cosf(ang) * off;
		bz = floor_at[2] + sinf(ang) * off;
		height = (gfloat)prop->size * (0.65f + 0.35f * unit_of(prop->variant, 130u + i));
		phase = unit_of(prop->variant, 160u + i) * 6.28f;
		px = bx;
		pz = bz;
		for (seg = 0; seg < 4; seg++) {
			gfloat t0;
			gfloat t1;
			gfloat sway0;
			gfloat sway1;
			gfloat nx;
			gfloat nz;
			gfloat w0;
			gfloat w1;

			t0 = (gfloat)seg / 4.0f;
			t1 = (gfloat)(seg + 1) / 4.0f;
			sway0 = sinf((gfloat)time * 0.9f + phase + t0 * 2.0f) * 0.35f * t0 * t0;
			sway1 = sinf((gfloat)time * 0.9f + phase + t1 * 2.0f) * 0.35f * t1 * t1;
			nx = bx + sway1 * 1.0f;
			nz = bz + sway1 * 0.5f;
			(void)sway0;
			w0 = 0.16f * (1.0f - t0 * 0.7f);
			w1 = 0.16f * (1.0f - t1 * 0.7f);
			tri(px - w0, floor_at[1] + height * t0, pz, px + w0, floor_at[1] + height * t0, pz,
			    nx + w1, floor_at[1] + height * t1, nz, seg < 2 ? &low : &high);
			tri(px - w0, floor_at[1] + height * t0, pz, nx + w1, floor_at[1] + height * t1, nz,
			    nx - w1, floor_at[1] + height * t1, nz, seg < 2 ? &low : &high);
			px = nx;
			pz = nz;
		}
	}
}

/*
 * draw_wreck:
 * A sunken ship lying on her side, half in the sand: the keel, the ribs
 * of one side standing (some broken off), planking left on the other, a
 * broken mast and a few casks.  Her length and her list come from the
 * charted feature's id, so she is the same wreck every time.
 */
static void
draw_wreck(
	SeaView      *view,
	const gchar  *id,
	gdouble       depth,
	const gfloat *floor_at
){
	GrlColor wood;
	GrlColor pale;
	GrlColor weed;
	guint32 seed;
	gfloat length;
	gfloat beam;
	gfloat t;

	seed = g_str_hash(id);
	length = 14.0f + 16.0f * unit_of(seed, 1u);
	beam = length * 0.26f;
	wood = murk(view, 76, 60, 44, depth);
	pale = murk(view, 108, 92, 70, depth);
	weed = murk(view, 66, 90, 48, depth);

	grl_rlgl_push_matrix();
	grl_rlgl_translatef(floor_at[0], floor_at[1], floor_at[2]);
	grl_rlgl_rotatef(unit_of(seed, 2u) * 360.0f, 0.0f, 1.0f, 0.0f);
	/* she lists to one side, bow down a little */
	grl_rlgl_rotatef(22.0f + 10.0f * unit_of(seed, 3u), 0.0f, 0.0f, 1.0f);
	grl_rlgl_rotatef(5.0f * (unit_of(seed, 4u) - 0.5f), 1.0f, 0.0f, 0.0f);
	/* the keel and the keelson over it */
	box(0.0f, 0.2f, 0.0f, 0.4f, 0.4f, length, &wood);
	box(0.0f, 0.5f, 0.0f, 0.3f, 0.25f, length * 0.9f, &pale);
	/* the ribs: a curve of three timbers each side, up to the wale */
	for (t = -0.42f; t <= 0.421f; t += 0.1f) {
		gfloat rib_z;
		gfloat broken;
		gfloat side;
		gint idx;

		idx = (gint)((t + 0.5f) * 10.0f);
		rib_z = t * length;
		/* the taper: narrower at bow and stern */
		broken = unit_of(seed, 20u + (guint32)idx);
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			gfloat w;
			gfloat h;

			w = beam * 0.5f * (1.0f - 1.6f * fabsf(t) * fabsf(t));
			/* the high side's ribs break off; the low side's stay low */
			h = side > 0.0f ? beam * 0.55f * (0.35f + 0.65f * broken) : beam * 0.25f;
			box(side * w * 0.45f, h * 0.2f, rib_z, 0.14f, 0.14f, 0.14f, &wood);
			grl_rlgl_push_matrix();
			grl_rlgl_translatef(side * w * 0.55f, h * 0.45f, rib_z);
			grl_rlgl_rotatef(side * -25.0f, 0.0f, 0.0f, 1.0f);
			box(0.0f, 0.0f, 0.0f, 0.16f, h, 0.16f, &wood);
			grl_rlgl_pop_matrix();
		}
	}
	/* planking left on the low side, in strakes with gaps */
	for (t = -0.35f; t <= 0.351f; t += 0.14f) {
		box(-beam * 0.32f, 0.35f, t * length, 0.12f, 0.55f, length * 0.11f, &pale);
		box(-beam * 0.36f, 0.85f, t * length + length * 0.04f, 0.12f, 0.35f, length * 0.08f, &wood);
	}
	/* the foremast, broken and lying across the sand */
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(beam * 0.9f, 0.2f, length * 0.12f);
	grl_rlgl_rotatef(78.0f, 0.0f, 0.0f, 1.0f);
	grl_rlgl_rotatef(20.0f * (unit_of(seed, 5u) - 0.5f), 0.0f, 1.0f, 0.0f);
	cylinder(0.0f, 0.0f, 0.0f, 0.1f, 0.2f, length * 0.45f, &wood);
	grl_rlgl_pop_matrix();
	/* casks spilled from the hold */
	box(beam * 0.55f, 0.28f, -length * 0.22f, 0.5f, 0.5f, 0.5f, &pale);
	cylinder(-beam * 0.9f, 0.0f, length * 0.2f, 0.28f, 0.3f, 0.6f, &pale);
	cylinder(beam * 0.7f, 0.0f, -length * 0.3f, 0.28f, 0.3f, 0.6f, &wood);
	/* weed grown over the keel */
	box(0.0f, 0.62f, -length * 0.3f, 0.5f, 0.3f, 1.2f, &weed);
	box(0.2f, 0.6f, length * 0.25f, 0.4f, 0.25f, 1.0f, &weed);
	grl_rlgl_pop_matrix();
}

/* the wreck table's value free: a miss is stored as NULL */
static void
wreck_unref(gpointer data)
{
	if (data != NULL)
		lf_sea_feature_unref((LfSeaFeature *)data);
}

/* the tile's props, laid out once */
static GPtrArray *
tile_props(
	LfSea    *self,
	SeaView  *view,
	LfSeabed *seabed,
	gint      tile_x,
	gint      tile_z
){
	gpointer key;
	GPtrArray *props;

	if (view->tiles == NULL || view->cached_for != seabed) {
		g_clear_pointer(&view->tiles, g_hash_table_unref);
		g_clear_pointer(&view->wrecks, g_hash_table_unref);
		view->tiles = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, (GDestroyNotify)g_ptr_array_unref);
		view->wrecks = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, wreck_unref);
		view->cached_for = seabed;
	}
	if (g_hash_table_size(view->tiles) > 512)
		g_hash_table_remove_all(view->tiles);
	{
		gint64 packed;
		gint64 *copy;

		packed = ((gint64)tile_x << 32) ^ (gint64)(guint32)tile_z;
		key = &packed;
		props = (GPtrArray *)g_hash_table_lookup(view->tiles, key);
		if (props == NULL) {
			props = lf_seabed_get_props(seabed, tile_x, tile_z);
			copy = g_new(gint64, 1);
			*copy = packed;
			g_hash_table_insert(view->tiles, copy, props);
		}
	}
	(void)self;
	return props;
}

/* the charted wreck of a map pixel, or NULL (looked up once) */
static LfSeaFeature *
pixel_wreck(
	SeaView  *view,
	LfSeabed *seabed,
	gint      map_x,
	gint      map_y
){
	gint64 packed;
	gpointer found;

	packed = ((gint64)map_x << 32) ^ (gint64)(guint32)map_y;
	if (g_hash_table_lookup_extended(view->wrecks, &packed, NULL, &found))
		return (LfSeaFeature *)found;
	{
		LfSeaFeature *feature;
		gint64 *copy;

		feature = lf_sea_chart_feature_at_pixel(seabed, map_x, map_y);
		if (feature != NULL && feature->kind != LF_SEA_FEATURE_WRECK) {
			lf_sea_feature_unref(feature);
			feature = NULL;
		}
		copy = g_new(gint64, 1);
		*copy = packed;
		/* a miss is kept as NULL (the table's free function takes it) */
		g_hash_table_insert(view->wrecks, copy, feature);
		return feature;
	}
}

/* the floor's rocks, kelp and wrecks round the player (sea.seabed-life) */
static void
draw_seabed(
	LfSea    *self,
	SeaView  *view,
	gdouble   px,
	gdouble   pz,
	gfloat    sea_y,
	gdouble   time
){
	LfSeabed *seabed;
	gint tx;
	gint tz;
	gint x;
	gint z;
	gint mx;
	gint my;

	seabed = lf_sea_get_seabed(self);
	if (seabed == NULL)
		return;
	tx = (gint)floor(px / LF_SEABED_TILE);
	tz = (gint)floor(pz / LF_SEABED_TILE);
	for (z = tz - 2; z <= tz + 2; z++) {
		for (x = tx - 2; x <= tx + 2; x++) {
			GPtrArray *props;
			guint i;

			props = tile_props(self, view, seabed, x, z);
			for (i = 0; i < props->len; i++) {
				const LfSeabedProp *prop;
				gfloat at[3];

				prop = (const LfSeabedProp *)g_ptr_array_index(props, i);
				if (hypot(prop->world_x - px, prop->world_z - pz) / LF_SHIP_DF_UNITS_PER_METRE > SEABED_REACH)
					continue;
				if (!lf_sea_world_to_engine(self, prop->world_x, prop->world_z, sea_y - (gfloat)prop->depth, at))
					continue;
				if (prop->kind == LF_SEABED_PROP_ROCK)
					draw_rocks(view, prop, at);
				else
					draw_kelp(view, prop, at, time);
			}
		}
	}
	/* --- the charted wrecks of the pixels about (each a wreck on the floor) --- */
	mx = (gint)floor(px / LF_WORLD_MAP_TERRAIN_DIM);
	my = LF_MAP_PIXEL_HEIGHT - 1 - (gint)floor(pz / LF_WORLD_MAP_TERRAIN_DIM);
	for (z = my - 1; z <= my + 1; z++) {
		for (x = mx - 1; x <= mx + 1; x++) {
			LfSeaFeature *wreck;
			gfloat at[3];

			wreck = pixel_wreck(view, seabed, x, z);
			if (wreck == NULL || hypot(wreck->world_x - px, wreck->world_z - pz) / LF_SHIP_DF_UNITS_PER_METRE > SEABED_REACH)
				continue;
			if (lf_sea_world_to_engine(self, wreck->world_x, wreck->world_z, sea_y - (gfloat)wreck->depth, at))
				draw_wreck(view, wreck->id, wreck->depth, at);
		}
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
	/* --- the gaps unit: rocks, kelp and wrecks on the deep seabed --- */
	if (lf_sea_config_bool(self, "sea-seabed-life") && lf_sea_config_bool(self, "sea-deep-water") &&
	    lf_sea_plan(self) != NULL)
		draw_seabed(self, view, px, pz, sea_y, time);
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
