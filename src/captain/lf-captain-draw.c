/*
 * lf-captain-draw.c - Captain's Sea in the 3D view: the harbourmasters'
 * posts, the escorted merchantman, the detailed ships and the islands
 * of the Eltheric Ocean
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org "Detailed ships", docs/sea/
 * ocean.org).  Every shape is our own, immediate triangles, boxes,
 * cylinders and lines like #LfSea's: the detailed ships lay their
 * rigging, shrouds and ratlines, gun ports with their guns, a bowsprit,
 * a crow's nest, pennants and lanterns (lit from dusk to dawn) over the
 * sea's hulls, by distance (lf_captain_get_detail_level()); an island is
 * a dome of sand and grass with a tent and a fire pit, or a ring of
 * broken columns round a chest.  No Bethesda art.
 */

#include "captain/lf-captain-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define UNITS        (LF_CAPTAIN_UNITS)
/* the islands are drawn this near the eye (metres) */
#define ISLAND_DRAW  (2500.0)
/* the posts and the merchantman this near */
#define NEAR_DRAW    (1600.0)

typedef struct {
	gfloat        light;    /* the scene's light on our colours, 0.2 .. 1 */
	gboolean      night;    /* the lanterns burn */
	/* U15.3: the ships' models, uploaded once per class */
	LfModelBatch *hulls[LF_CAPTAIN_SHIP_CLASSES];
	LfMesh       *hull_meshes[LF_CAPTAIN_SHIP_CLASSES];   /* weak: what each batch holds */
	gboolean      hull_failed[LF_CAPTAIN_SHIP_CLASSES];
} CaptainView;

static void
view_free(gpointer data)
{
	CaptainView *view;
	guint i;

	view = (CaptainView *)data;
	for (i = 0; i < LF_CAPTAIN_SHIP_CLASSES; i++)
		g_clear_object(&view->hulls[i]);
	g_free(view);
}

/* the class's model as a batch on the GPU, built on first need */
static LfModelBatch *
hull_batch(
	LfCaptain   *self,
	CaptainView *view,
	LfAssets    *assets,
	LfShipClass  klass
){
	g_autoptr(GError) error = NULL;
	LfMesh *mesh;

	mesh = lf_captain_get_ship_model(self, klass);
	if (mesh == NULL || assets == NULL)
		return NULL;
	if (view->hulls[klass] != NULL && view->hull_meshes[klass] == mesh)
		return view->hulls[klass];
	if (view->hull_failed[klass] && view->hull_meshes[klass] == mesh)
		return NULL;
	g_clear_object(&view->hulls[klass]);
	view->hull_meshes[klass] = mesh;
	view->hull_failed[klass] = TRUE;
	view->hulls[klass] = lf_model_batch_new(assets);
	if (!lf_model_batch_add_mesh(view->hulls[klass], mesh, NULL, 0, &error) ||
	    !lf_model_batch_upload(view->hulls[klass], &error)) {
		g_warning("captain: the %s model cannot be drawn: %s", lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)klass),
		          error != NULL ? error->message : "?");
		g_clear_object(&view->hulls[klass]);
		return NULL;
	}
	view->hull_failed[klass] = FALSE;
	return view->hulls[klass];
}

static CaptainView *
view_of(LfCaptain *self)
{
	if (self->view == NULL) {
		self->view = g_new0(CaptainView, 1);
		self->view_free = view_free;
	}
	return (CaptainView *)self->view;
}

static GrlColor
shade(
	CaptainView *view,
	guint8       r,
	guint8       g,
	guint8       b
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

static void
line(
	gfloat          ax,
	gfloat          ay,
	gfloat          az,
	gfloat          bx,
	gfloat          by,
	gfloat          bz,
	const GrlColor *color
){
	GrlVector3 a;
	GrlVector3 b;

	a.x = ax;
	a.y = ay;
	a.z = az;
	b.x = bx;
	b.y = by;
	b.z = bz;
	grl_draw_line_3d(&a, &b, color);
}

static void
sphere(
	gfloat          x,
	gfloat          y,
	gfloat          z,
	gfloat          radius,
	const GrlColor *color
){
	GrlVector3 at;

	at.x = x;
	at.y = y;
	at.z = z;
	grl_draw_sphere(&at, radius, color);
}

guint
lf_captain_get_detail_level(gdouble metres)
{
	if (!(metres >= 0.0))
		return 0u;
	if (metres <= 120.0)
		return 3u;
	if (metres <= 400.0)
		return 2u;
	if (metres <= 1200.0)
		return 1u;
	return 0u;
}

/* ------------------------------------------------------------------ */
/* Ships                                                               */
/* ------------------------------------------------------------------ */

/* a mast's place and height in the ship's frame (as #LfSea draws them) */
static void
mast_of(
	const LfShipType *type,
	guint             m,
	gfloat           *z,
	gfloat           *height
){
	*z = (gfloat)lf_ship_type_get_mast_z(type, m);
	*height = (gfloat)lf_ship_type_get_mast_height(type, m);
}

/* a lantern: lit glass by night, dark by day */
static void
lantern(
	CaptainView *view,
	gfloat       x,
	gfloat       y,
	gfloat       z,
	gdouble      time
){
	GrlColor lit = { 255, 214, 120, 255 };
	GrlColor frame;
	GrlColor glass;

	frame = shade(view, 40, 34, 28);
	box(x, y + 0.32f, z, 0.32f, 0.08f, 0.32f, &frame);
	if (view->night) {
		sphere(x, y, z, 0.24f + 0.02f * (gfloat)sin(time * 7.0 + x), &lit);
	} else {
		glass = shade(view, 150, 140, 110);
		box(x, y, z, 0.26f, 0.5f, 0.26f, &glass);
	}
}

/*
 * draw_detail:
 * In the ship's frame (+Z forward, +X to port, Y up from the waterline):
 * the details of @level over a hull of the sea's proportions.
 */
static void
draw_detail(
	CaptainView      *view,
	const LfShipType *type,
	const LfShip     *ship,
	gfloat            freeboard,
	guint             level,
	gdouble           time
){
	GrlColor rope;
	GrlColor iron;
	GrlColor dark;
	GrlColor wood;
	GrlColor pennant;
	gfloat half;
	gfloat bow;
	gfloat stern;
	guint m;

	if (level == 0)
		return;
	rope = shade(view, 70, 58, 44);
	iron = shade(view, 46, 46, 50);
	dark = shade(view, 30, 22, 16);
	wood = shade(view, 92, 62, 36);
	pennant = shade(view, 170, 40, 40);
	half = (gfloat)type->beam * 0.5f;
	bow = (gfloat)type->length * 0.5f;
	stern = -(gfloat)type->length * 0.5f;

	/* --- level 1: the lanterns, the stern's and the masthead's --- */
	lantern(view, 0.0f, freeboard + (ship->klass >= LF_SHIP_CLASS_COG ? 2.4f : 1.0f), stern + 0.4f, time);
	if (type->masts > 0) {
		gfloat z;
		gfloat height;

		mast_of(type, 0, &z, &height);
		lantern(view, 0.0f, freeboard + height + 0.3f, z, time);
	}
	if (level < 2)
		return;

	/* --- level 2: the bowsprit, the stays, the gun ports, pennants --- */
	if (ship->klass >= LF_SHIP_CLASS_COG) {
		gfloat sprit;

		sprit = (gfloat)type->length * 0.18f;
		grl_rlgl_push_matrix();
		grl_rlgl_translatef(0.0f, freeboard + 0.6f, bow - 0.3f);
		grl_rlgl_rotatef(-70.0f, 1.0f, 0.0f, 0.0f);
		cylinder(0.0f, 0.0f, 0.0f, 0.08f, 0.14f, sprit, &wood);
		grl_rlgl_pop_matrix();
	}
	for (m = 0; m < type->masts; m++) {
		gfloat z;
		gfloat height;
		gfloat top;

		mast_of(type, m, &z, &height);
		top = freeboard + height * 0.97f;
		/* the forestay to the bow (the bowsprit's tip on the big ships), the backstay aft */
		if (m == 0 || m == 1)
			line(0.0f, top, z, 0.0f, freeboard + (ship->klass >= LF_SHIP_CLASS_COG ? 4.0f : 0.4f),
			     bow + (ship->klass >= LF_SHIP_CLASS_COG ? (gfloat)type->length * 0.12f : 0.0f), &rope);
		line(0.0f, top, z, 0.0f, freeboard + 0.6f, stern + 0.5f, &rope);
		/* a pennant at the masthead, streaming with the motion */
		tri(0.0f, top + 0.5f, z, 0.0f, top + 0.15f, z, 0.15f * (gfloat)sin(time * 3.0 + m),
		    top + 0.3f, z - 1.4f, &pennant);
	}
	/* the gaps unit: an ensign on a staff at the stern, an anchor at the bow's cathead */
	{
		GrlColor ensign;
		GrlColor cloth_white;

		ensign = shade(view, 150, 36, 36);
		cloth_white = shade(view, 226, 216, 188);
		cylinder(0.0f, freeboard + 0.1f, stern + 0.2f, 0.03f, 0.05f, ship->klass >= LF_SHIP_CLASS_COG ? 3.4f : 1.8f, &wood);
		{
			gfloat top;
			gfloat flap;

			top = freeboard + (ship->klass >= LF_SHIP_CLASS_COG ? 3.4f : 1.8f);
			flap = 0.2f * (gfloat)sin(time * 4.0);
			tri(0.0f, top, stern + 0.2f, 0.0f, top - 0.55f, stern + 0.2f, flap, top - 0.28f, stern - 1.1f, &ensign);
			tri(0.0f, top - 0.55f, stern + 0.2f, 0.0f, top - 1.1f, stern + 0.2f, flap, top - 0.82f, stern - 1.1f,
			    &cloth_white);
		}
		/* the anchor hung off the bow: shank, stock, arms and ring */
		box(half * 0.8f, freeboard * 0.5f, bow - 1.0f, 0.1f, 0.9f, 0.1f, &iron);
		box(half * 0.8f, freeboard * 0.5f + 0.35f, bow - 1.0f, 0.5f, 0.07f, 0.07f, &iron);
		box(half * 0.8f, freeboard * 0.5f - 0.4f, bow - 1.0f, 0.55f, 0.08f, 0.08f, &iron);
	}
	if (ship->klass >= LF_SHIP_CLASS_COG) {
		guint ports;
		guint p;

		/* gun ports along both sides, a gun's muzzle in each on the warships */
		ports = ship->klass == LF_SHIP_CLASS_CARRACK ? 6u : ship->klass == LF_SHIP_CLASS_CARAVEL ? 4u : 2u;
		for (p = 0; p < ports; p++) {
			gfloat pz;
			gfloat side;

			pz = stern * 0.55f + ((gfloat)p + 0.5f) * ((gfloat)type->length * 0.8f) / (gfloat)ports;
			for (side = -1.0f; side <= 1.0f; side += 2.0f) {
				box(side * (half * 0.93f + 0.05f), freeboard * 0.55f, pz, 0.06f, 0.45f, 0.55f, &dark);
				if (ship->klass >= LF_SHIP_CLASS_CARAVEL) {
					grl_rlgl_push_matrix();
					grl_rlgl_translatef(side * (half * 0.93f), freeboard * 0.55f, pz);
					grl_rlgl_rotatef(side * 90.0f, 0.0f, 0.0f, 1.0f);
					cylinder(0.0f, 0.0f, 0.0f, 0.09f, 0.11f, 0.6f, &iron);
					grl_rlgl_pop_matrix();
				}
			}
		}
	}
	if (level < 3)
		return;

	/* --- level 3: shrouds, ratlines, a crow's nest, the rails --- */
	for (m = 0; m < type->masts; m++) {
		gfloat z;
		gfloat height;
		gfloat top;
		gfloat side;
		gint s;

		mast_of(type, m, &z, &height);
		top = freeboard + height * 0.85f;
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			for (s = -1; s <= 1; s++)
				line(0.0f, top, z, side * half * 0.95f, freeboard + 0.3f, z + (gfloat)s * 0.6f, &rope);
			/* the ratlines: rungs between the shrouds, every 0.8 m */
			for (s = 1; s < 10; s++) {
				gfloat t;
				gfloat y;
				gfloat x;

				t = (gfloat)s / 10.0f;
				y = freeboard + 0.3f + (top - freeboard - 0.3f) * t;
				x = side * half * 0.95f * (1.0f - t);
				if (y - freeboard > height * 0.6f)
					break;
				line(x, y, z - 0.6f * (1.0f - t), x, y, z + 0.6f * (1.0f - t), &rope);
			}
		}
		/* the main mast's crow's nest on the caravel and the carrack */
		if (m == 0 && ship->klass >= LF_SHIP_CLASS_CARAVEL)
			cylinder(0.0f, freeboard + height * 0.82f, z, 0.9f, 0.7f, 0.7f, &wood);
	}
	/* stanchions along the rail */
	{
		gfloat z;

		for (z = stern + 1.0f; z < bow - 1.5f; z += 1.6f) {
			box(half * 0.95f, freeboard + 0.55f, z, 0.08f, 0.6f, 0.08f, &wood);
			box(-half * 0.95f, freeboard + 0.55f, z, 0.08f, 0.6f, 0.08f, &wood);
		}
	}
	/* the helm: a wheel on the big ships, a tiller on the small */
	if (ship->klass >= LF_SHIP_CLASS_COG) {
		grl_rlgl_push_matrix();
		grl_rlgl_translatef(0.0f, freeboard + 2.2f, -(gfloat)type->length * 0.32f + 0.8f);
		grl_rlgl_rotatef(90.0f, 1.0f, 0.0f, 0.0f);
		cylinder(0.0f, 0.0f, 0.0f, 0.55f, 0.55f, 0.08f, &wood);
		grl_rlgl_pop_matrix();
	} else {
		box(0.0f, freeboard + 0.4f, stern + 0.6f, 0.1f, 0.1f, 1.2f, &wood);
	}
}

/* the ship's frame: the sea's placement, bob and heel */
static gboolean
push_ship(
	LfCaptain    *self,
	const LfShip *ship,
	const LfWind *wind,
	gfloat        sea_y,
	gdouble       time,
	gfloat       *out_freeboard
){
	gfloat at[3];
	gfloat draft;
	gfloat bob;
	gfloat heel;
	LfShipTable *table;

	table = lf_sea_get_table(self->sea);
	if (!lf_sea_world_to_engine(self->sea, ship->world_x, ship->world_z, sea_y, at))
		return FALSE;
	draft = (gfloat)lf_ship_get_draft(table, ship);
	*out_freeboard = (gfloat)MAX(lf_ship_get_freeboard(table, ship), 0.1);
	bob = ship->state == LF_SHIP_STATE_WRECKED ? -draft - *out_freeboard * 0.5f :
	      (gfloat)lf_ship_get_bob(table, ship, wind, time);
	heel = ship->state == LF_SHIP_STATE_WRECKED ? 14.0f : (gfloat)lf_ship_get_heel(table, ship, wind);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1] + bob, at[2]);
	grl_rlgl_rotatef((gfloat)ship->heading, 0.0f, 1.0f, 0.0f);
	grl_rlgl_rotatef(heel, 0.0f, 0.0f, 1.0f);
	return TRUE;
}

/* a whole merchantman of our own: hull, deck, a mast and a square sail */
static void
draw_merchant(
	CaptainView      *view,
	const LfShipType *type,
	gfloat            freeboard,
	gdouble           time
){
	static const gfloat station_z[5] = { -0.5f, -0.25f, 0.05f, 0.3f, 0.5f };
	static const gfloat deck_w[5] = { 0.72f, 0.95f, 1.0f, 0.8f, 0.0f };
	GrlColor planks;
	GrlColor deck;
	GrlColor canvas;
	GrlColor wood;
	gfloat half;
	gfloat length;
	gfloat draft;
	gint i;

	planks = shade(view, 96, 70, 46);
	deck = shade(view, 160, 124, 80);
	canvas = shade(view, 214, 196, 160);
	wood = shade(view, 92, 62, 36);
	half = (gfloat)type->beam * 0.5f;
	length = (gfloat)type->length;
	draft = (gfloat)type->depth;
	for (i = 0; i < 4; i++) {
		gfloat z0;
		gfloat z1;
		gfloat side;

		z0 = station_z[i] * length;
		z1 = station_z[i + 1] * length;
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			tri(side * deck_w[i] * half, freeboard, z0, side * deck_w[i + 1] * half, freeboard, z1, 0.0f, -draft,
			    (z0 + z1) * 0.5f, &planks);
			tri(side * deck_w[i] * half, freeboard, z0, 0.0f, -draft, (z0 + z1) * 0.5f, side * 0.2f * half, -draft,
			    z0, &planks);
		}
		tri(-deck_w[i] * half, freeboard, z0, deck_w[i] * half, freeboard, z0, deck_w[i + 1] * half, freeboard, z1,
		    &deck);
		tri(-deck_w[i] * half, freeboard, z0, deck_w[i + 1] * half, freeboard, z1, -deck_w[i + 1] * half, freeboard,
		    z1, &deck);
	}
	cylinder(0.0f, freeboard, 0.0f, 0.15f, 0.22f, length * 0.75f, &wood);
	box(0.0f, freeboard + length * 0.7f, 0.0f, half * 1.7f, 0.16f, 0.16f, &wood);
	tri(-half * 0.85f, freeboard + length * 0.7f, 0.1f, half * 0.85f, freeboard + length * 0.7f, 0.1f,
	    half * 0.8f, freeboard + length * 0.3f, 0.6f + 0.1f * (gfloat)sin(time), &canvas);
	tri(-half * 0.85f, freeboard + length * 0.7f, 0.1f, half * 0.8f, freeboard + length * 0.3f,
	    0.6f + 0.1f * (gfloat)sin(time), -half * 0.8f, freeboard + length * 0.3f, 0.6f + 0.1f * (gfloat)sin(time),
	    &canvas);
}

/* ------------------------------------------------------------------ */
/* Harbourmasters                                                      */
/* ------------------------------------------------------------------ */

/* the harbourmaster's hut: walls, a roof, the post with a yellow board */
static void
draw_post(
	CaptainView  *view,
	const gfloat *at,
	gfloat        yaw
){
	GrlColor walls;
	GrlColor roof;
	GrlColor board;
	GrlColor post;

	walls = shade(view, 186, 168, 136);
	roof = shade(view, 120, 70, 40);
	board = shade(view, 210, 170, 40);
	post = shade(view, 110, 78, 46);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1], at[2]);
	grl_rlgl_rotatef(yaw, 0.0f, 1.0f, 0.0f);
	box(0.0f, 1.5f, -4.5f, 5.0f, 3.0f, 4.0f, &walls);
	tri(-2.8f, 3.0f, -6.7f, 2.8f, 3.0f, -6.7f, 0.0f, 4.6f, -4.5f, &roof);
	tri(-2.8f, 3.0f, -2.3f, 0.0f, 4.6f, -4.5f, 2.8f, 3.0f, -2.3f, &roof);
	tri(-2.8f, 3.0f, -6.7f, 0.0f, 4.6f, -4.5f, -2.8f, 3.0f, -2.3f, &roof);
	tri(2.8f, 3.0f, -6.7f, 2.8f, 3.0f, -2.3f, 0.0f, 4.6f, -4.5f, &roof);
	box(0.0f, 0.9f, 0.0f, 0.15f, 1.8f, 0.15f, &post);
	box(0.0f, 1.7f, 0.0f, 1.1f, 0.6f, 0.08f, &board);
	grl_rlgl_pop_matrix();
}

/* ------------------------------------------------------------------ */
/* Islands                                                             */
/* ------------------------------------------------------------------ */

static void
draw_island(
	LfCaptain         *self,
	CaptainView       *view,
	const LfSeaIsland *island,
	gfloat             sea_y,
	gdouble            time
){
	static const gint rings = 6;
	static const gint spokes = 20;
	GrlColor sand;
	GrlColor grass;
	GrlColor stone;
	GrlColor canvas;
	GrlColor wood;
	gfloat at[3];
	gint r;
	gint s;

	if (!lf_sea_world_to_engine(self->sea, island->world_x, island->world_z, sea_y, at))
		return;
	sand = shade(view, 206, 186, 140);
	grass = shade(view, 92, 130, 62);
	stone = shade(view, 150, 146, 136);
	canvas = shade(view, 196, 182, 150);
	wood = shade(view, 104, 74, 44);
	grl_rlgl_push_matrix();
	grl_rlgl_translatef(at[0], at[1], at[2]);

	/* --- the dome, from below the waterline up: sand, then grass --- */
	for (r = 0; r < rings; r++) {
		gdouble d0;
		gdouble d1;
		gfloat h0;
		gfloat h1;

		d0 = island->radius * 1.15 * (1.0 - (gdouble)r / rings);
		d1 = island->radius * 1.15 * (1.0 - (gdouble)(r + 1) / rings);
		h0 = (gfloat)lf_sea_island_get_height_at(island, d0);
		h1 = (gfloat)lf_sea_island_get_height_at(island, d1);
		for (s = 0; s < spokes; s++) {
			gdouble a0;
			gdouble a1;
			const GrlColor *color;

			a0 = 2.0 * G_PI * (gdouble)s / spokes;
			a1 = 2.0 * G_PI * (gdouble)(s + 1) / spokes;
			color = h1 < (gfloat)island->height * 0.35f ? &sand : &grass;
			tri((gfloat)(cos(a0) * d0), h0, (gfloat)(sin(a0) * d0), (gfloat)(cos(a1) * d1), h1, (gfloat)(sin(a1) * d1),
			    (gfloat)(cos(a1) * d0), h0, (gfloat)(sin(a1) * d0), color);
			tri((gfloat)(cos(a0) * d0), h0, (gfloat)(sin(a0) * d0), (gfloat)(cos(a0) * d1), h1, (gfloat)(sin(a0) * d1),
			    (gfloat)(cos(a1) * d1), h1, (gfloat)(sin(a1) * d1), color);
		}
	}

	/* --- what stands on it, on its top --- */
	grl_rlgl_translatef(0.0f, (gfloat)island->height, 0.0f);
	if (island->kind == LF_SEA_ISLAND_CAMP) {
		GrlColor fire = { 255, 140, 40, 255 };

		/* a ridge tent, a fire pit, a driftwood rack */
		tri(-2.0f, 0.0f, -1.5f, 2.0f, 0.0f, -1.5f, 0.0f, 2.2f, -1.5f, &canvas);
		tri(-2.0f, 0.0f, 1.5f, 0.0f, 2.2f, 1.5f, 2.0f, 0.0f, 1.5f, &canvas);
		tri(-2.0f, 0.0f, -1.5f, 0.0f, 2.2f, -1.5f, 0.0f, 2.2f, 1.5f, &canvas);
		tri(-2.0f, 0.0f, -1.5f, 0.0f, 2.2f, 1.5f, -2.0f, 0.0f, 1.5f, &canvas);
		tri(2.0f, 0.0f, -1.5f, 2.0f, 0.0f, 1.5f, 0.0f, 2.2f, 1.5f, &canvas);
		tri(2.0f, 0.0f, -1.5f, 0.0f, 2.2f, 1.5f, 0.0f, 2.2f, -1.5f, &canvas);
		cylinder(4.0f, -0.1f, 1.0f, 0.8f, 0.9f, 0.3f, &stone);
		if (view->night)
			sphere(4.0f, 0.5f, 1.0f, 0.45f + 0.08f * (gfloat)sin(time * 9.0), &fire);
		box(-4.0f, 0.8f, 2.5f, 3.0f, 0.12f, 0.12f, &wood);
		box(-5.4f, 0.4f, 2.5f, 0.12f, 0.8f, 0.12f, &wood);
		box(-2.6f, 0.4f, 2.5f, 0.12f, 0.8f, 0.12f, &wood);
	} else {
		gint c;

		/* a ring of broken columns, a fallen lintel, the old chest */
		for (c = 0; c < 6; c++) {
			gdouble a;
			gfloat height;

			a = 2.0 * G_PI * (gdouble)c / 6.0;
			height = 1.5f + (gfloat)((island->seed >> (c * 3)) % 4u);
			cylinder((gfloat)cos(a) * 5.0f, 0.0f, (gfloat)sin(a) * 5.0f, 0.45f, 0.55f, height, &stone);
		}
		box(1.0f, 0.3f, 4.0f, 4.5f, 0.6f, 0.8f, &stone);
		box(0.0f, 0.35f, 0.0f, 1.0f, 0.7f, 0.6f, &wood);
	}
	grl_rlgl_pop_matrix();
}

/* ------------------------------------------------------------------ */
/* The frame                                                           */
/* ------------------------------------------------------------------ */

void
lf_captain_draw(
	LfCaptain    *self,
	LfAssets     *assets,
	const gfloat *eye,
	gdouble       time
){
	CaptainView *view;
	LfLighting *lighting;
	LfWorldTime *clock;
	LfWind wind;
	gdouble px;
	gdouble pz;
	gfloat sea_y;
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));
	g_return_if_fail(assets == NULL || LF_IS_ASSETS(assets));
	g_return_if_fail(eye != NULL);

	if (self->sea == NULL || !lf_sea_is_enabled(self->sea) || !lf_sea_get_sea_level(self->sea, &sea_y) ||
	    !lf_sea_get_player_world(self->sea, &px, &pz))
		return;
	view = view_of(self);

	/* --- the scene's light, and the lanterns' hour --- */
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
	clock = self->session != NULL ? lf_session_get_world_time(self->session) : NULL;
	view->night = clock != NULL && lf_world_time_is_city_lights_on(clock);
	lf_sea_get_wind(self->sea, &wind);

	grl_rlgl_disable_backface_culling();

	/* --- the harbourmasters' posts --- */
	if (lf_captain_is_enabled(self, "sea-captain") && lf_sea_config_bool(self->sea, "sea-harbours")) {
		g_autoptr(GPtrArray) near = NULL;

		near = lf_sea_get_harbours_near(self->sea, px, pz);
		for (i = 0; i < near->len; i++) {
			LfHarbour *harbour;
			gdouble x;
			gdouble z;
			gfloat at[3];

			harbour = (LfHarbour *)g_ptr_array_index(near, i);
			lf_captain_get_post(self, harbour, &x, &z);
			if (hypot(x - px, z - pz) / UNITS > NEAR_DRAW || !lf_sea_world_to_engine(self->sea, x, z, 0.0f, at))
				continue;
			at[1] = lf_sea_ground_engine_y(self->sea, x, z);
			draw_post(view, at, (gfloat)harbour->heading);
		}
	}

	/* --- the escorted merchantmen --- */
	for (i = 0; i < self->contracts->len; i++) {
		g_autoptr(LfShip) merchant = NULL;
		LfSeaContract *contract;
		gfloat freeboard;

		contract = (LfSeaContract *)g_ptr_array_index(self->contracts, i);
		if (contract->state != LF_SEA_CONTRACT_ACTIVE || contract->kind != LF_SEA_CONTRACT_ESCORT ||
		    lf_captain_escort_at_sea(self, contract) ||
		    hypot(contract->escort_x - px, contract->escort_z - pz) / UNITS > NEAR_DRAW)
			continue;
		merchant = lf_ship_new(lf_sea_get_table(self->sea), LF_SHIP_CLASS_COG, "Merchantman");
		merchant->world_x = contract->escort_x;
		merchant->world_z = contract->escort_z;
		merchant->state = LF_SHIP_STATE_SAILING;
		merchant->sail = 1.0;
		/* the ships' heading: 0 sails south (world Z falls), 90 east */
		merchant->heading = atan2(contract->destination_x - contract->escort_x,
		                          -(contract->destination_z - contract->escort_z)) * 180.0 / G_PI;
		if (!push_ship(self, merchant, &wind, sea_y, time, &freeboard))
			continue;
		draw_merchant(view, lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), LF_SHIP_CLASS_COG), freeboard,
		              time);
		draw_detail(view, lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), LF_SHIP_CLASS_COG), merchant,
		            freeboard,
		            lf_captain_get_detail_level(hypot(contract->escort_x - px, contract->escort_z - pz) / UNITS),
		            time);
		grl_rlgl_pop_matrix();
	}

	/* --- the detailed ships: the fleet's hulls are their models (lit) --- */
	self->sea->hide_hulls = FALSE;
	if (lf_captain_is_enabled(self, "sea-detailed-ships")) {
		gboolean drawn;

		drawn = TRUE;
		if (lighting != NULL)
			lf_lighting_begin_draw(lighting, eye);
		grl_rlgl_disable_backface_culling();
		for (i = 0; i < self->sea->ships->len; i++) {
			LfModelBatch *batch;
			LfShip *ship;
			gfloat freeboard;

			ship = (LfShip *)g_ptr_array_index(self->sea->ships, i);
			if (ship->state == LF_SHIP_STATE_WRECKED || hypot(ship->world_x - px, ship->world_z - pz) / UNITS > NEAR_DRAW)
				continue;
			batch = hull_batch(self, view, assets, ship->klass);
			if (batch == NULL) {
				drawn = FALSE;
				continue;
			}
			if (!push_ship(self, ship, &wind, sea_y, time, &freeboard))
				continue;
			/* the model's origin is her deck */
			grl_rlgl_translatef(0.0f, freeboard, 0.0f);
			lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
			grl_rlgl_pop_matrix();
		}
		/* M15 (U15.4): naval combat's ships (merchants, pirates,
		 * privateers, the navy) are models too: the sea hides every
		 * hull once the models stand in, and still draws their rigging
		 * in their faction's canvas and the wrecks' hulls */
		if (self->session != NULL && lf_naval_get_for_session(self->session) != NULL) {
			g_autoptr(GPtrArray) others = NULL;

			others = lf_naval_get_ships(lf_naval_get_for_session(self->session));
			for (i = 0; i < others->len; i++) {
				LfModelBatch *batch;
				LfShip *ship;
				gfloat freeboard;

				ship = ((LfNavalShip *)g_ptr_array_index(others, i))->ship;
				if (ship->state == LF_SHIP_STATE_WRECKED ||
				    hypot(ship->world_x - px, ship->world_z - pz) / UNITS > NEAR_DRAW)
					continue;
				batch = hull_batch(self, view, assets, ship->klass);
				if (batch == NULL) {
					drawn = FALSE;
					continue;
				}
				if (!push_ship(self, ship, &wind, sea_y, time, &freeboard))
					continue;
				grl_rlgl_translatef(0.0f, freeboard, 0.0f);
				lf_model_batch_draw(batch, LRG_STATIC_BATCH_ALL_LAYERS);
				grl_rlgl_pop_matrix();
			}
		}
		if (lighting != NULL)
			lf_lighting_end_draw(lighting);
		grl_rlgl_disable_backface_culling();
		/* the sea leaves the hulls to the models from the next frame on */
		self->sea->hide_hulls = drawn;
	}

	/* --- the detailed ships: the fleet's rigging and lanterns --- */
	if (lf_captain_is_enabled(self, "sea-detailed-ships")) {
		for (i = 0; i < self->sea->ships->len; i++) {
			const LfShipType *type;
			LfShip *ship;
			gfloat freeboard;
			guint level;
			gfloat at[3];
			gdouble d;

			ship = (LfShip *)g_ptr_array_index(self->sea->ships, i);
			if (ship->state == LF_SHIP_STATE_WRECKED ||
			    !lf_sea_world_to_engine(self->sea, ship->world_x, ship->world_z, sea_y, at))
				continue;
			d = sqrt((at[0] - eye[0]) * (at[0] - eye[0]) + (at[2] - eye[2]) * (at[2] - eye[2]));
			level = lf_captain_get_detail_level(d);
			if (level == 0 || !push_ship(self, ship, &wind, sea_y, time, &freeboard))
				continue;
			type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), ship->klass);
			draw_detail(view, type, ship, freeboard, level, time);
			grl_rlgl_pop_matrix();
		}
	}

	/* --- the Eltheric Ocean's islands --- */
	if (lf_captain_is_enabled(self, "sea-open-ocean")) {
		g_autoptr(GPtrArray) islands = NULL;

		islands = lf_eltheric_get_islands_near(px, pz, ISLAND_DRAW);
		for (i = 0; i < islands->len; i++)
			draw_island(self, view, (LfSeaIsland *)g_ptr_array_index(islands, i), sea_y, time);
	}
	grl_rlgl_enable_backface_culling();
}

void
lf_captain_release_gpu(LfCaptain *self)
{
	g_return_if_fail(LF_IS_CAPTAIN(self));

	/* the ships' model batches go with the view; the rest is immediate */
	if (self->view != NULL && self->view_free != NULL)
		self->view_free(self->view);
	self->view = NULL;
	if (self->sea != NULL)
		self->sea->hide_hulls = FALSE;
}
