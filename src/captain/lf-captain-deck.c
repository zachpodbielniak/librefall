/*
 * lf-captain-deck.c - detailed ships: the ships' models of our own and
 * their walkable decks
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M15 unit U15.3 (docs/sea/captain.org "Detailed ships", "Walkable
 * decks").  Re-derived from the described behaviour of the detailed
 * ships and Come Sail Away mods (none of their code, numbers or meshes):
 *
 *  - every ship class has a model: the added model "ship-NICK" through
 *    U9.3's model registry (a mod's models/ship-sloop.glb, or a script's
 *    registration), else the built-in one made here from the ship
 *    table's numbers: planking, a painted wale, the deck, bulwarks with
 *    an entry port each side, the hatch, the mast steps, and on the
 *    bigger ships a quarterdeck with steps, a rail and the cabin's door;
 *  - the ships near the player get their model's triangles in the
 *    exterior's collision world as moving objects (LfSceneObject), moved
 *    with them each tick before the player moves, so the motor's moving
 *    platform carries whoever stands on a deck;
 *  - leaving the helm away from a free berth steps onto the deck; under
 *    way with hands aboard the mate holds her course and sails, and the
 *    player off her deck, the mate drops the anchor.
 */

#include "captain/lf-captain-private.h"
#include "formats/lf-mesh-private.h"

#include <math.h>
#include <string.h>

#define UNITS          (LF_CAPTAIN_UNITS)
/* a ship counts as still below this speed (m/s) */
#define STILL_SPEED    (0.5)
/* the cabin's door is in reach within this many metres */
#define DOOR_REACH     (2.0)
/* the player counts as aboard between these heights over her deck */
#define ABOARD_BELOW   (0.6)
#define ABOARD_ABOVE   (4.0)
/* the quarterdeck's height over the main deck, and its steps' rise */
#define QUARTER_HEIGHT (1.2f)
#define STEP_RISE      (0.3f)
#define STEP_RUN       (0.4f)
#define STEP_HALF      (0.8f)
/* the entry ports: an opening in each bulwark this wide (metres) */
#define PORT_HALF      (0.75f)

/* ================================================================== */
/* The hull's plan                                                    */
/* ================================================================== */

/* the hull's stations along her length (fractions, stern to stem), the
 * deck's and the keel's half widths there (fractions of the half beam);
 * the same lines as the sea's drawn hull (lf-sea-draw.c) */
static const gfloat station_z[5] = { -0.5f, -0.25f, 0.05f, 0.3f, 0.5f };
static const gfloat deck_w[5] = { 0.72f, 0.95f, 1.0f, 0.8f, 0.0f };
static const gfloat keel_w[5] = { 0.35f, 0.3f, 0.28f, 0.18f, 0.0f };

typedef struct {
	gfloat   length;
	gfloat   half;          /* half the beam */
	gfloat   depth;         /* keel to deck */
	gfloat   bulwark;       /* the bulwarks' (gunwale's) height */
	gboolean quarterdeck;   /* the cog and up */
	gfloat   quarter_aft;   /* its after and forward ends (z) */
	gfloat   quarter_fore;
	gfloat   quarter_half;  /* its half width */
	gfloat   door_x;        /* the cabin's door under it */
	gfloat   helm_z;        /* the helm (the sea's lf_sea_get_deck_position()) */
	gfloat   helm_y;
	gfloat   port_z;        /* the entry ports' middle */
	guint    masts;
} HullPlan;

static void
plan_hull(
	const LfShipType *type,
	LfShipClass       klass,
	HullPlan         *plan
){
	memset(plan, 0, sizeof(*plan));
	plan->length = (gfloat)type->length;
	plan->half = (gfloat)type->beam * 0.5f;
	plan->depth = (gfloat)type->depth;
	plan->bulwark = klass == LF_SHIP_CLASS_ROWBOAT ? 0.2f : klass == LF_SHIP_CLASS_SLOOP ? 0.7f : 0.9f;
	plan->quarterdeck = klass >= LF_SHIP_CLASS_COG;
	plan->quarter_aft = -0.48f * plan->length;
	plan->quarter_fore = -0.22f * plan->length;
	plan->quarter_half = 0.72f * plan->half;
	plan->door_x = 0.5f * (STEP_HALF + plan->quarter_half);
	plan->helm_z = -plan->length * (klass == LF_SHIP_CLASS_ROWBOAT ? 0.15f : 0.32f);
	plan->helm_y = plan->quarterdeck ? QUARTER_HEIGHT : 0.0f;
	plan->port_z = 0.15f * plan->length;
	plan->masts = type->masts;
}

/* the deck edge's half width at @z (piecewise along the stations) */
static gfloat
edge_half(
	const HullPlan *plan,
	gfloat          z
){
	guint i;

	for (i = 0; i < 4; i++) {
		gfloat z0;
		gfloat z1;

		z0 = station_z[i] * plan->length;
		z1 = station_z[i + 1] * plan->length;
		if (z <= z1 || i == 3) {
			gfloat t;

			t = CLAMP((z - z0) / (z1 - z0), 0.0f, 1.0f);
			return (deck_w[i] + (deck_w[i + 1] - deck_w[i]) * t) * plan->half;
		}
	}
	return 0.0f;
}

/* ================================================================== */
/* The built-in model                                                 */
/* ================================================================== */

typedef struct {
	LfMesh   *mesh;
	GrlImage *white;
} Builder;

/* the submesh of a plain colour (a white texel tinted) */
static guint
colour(
	Builder *b,
	guint8   r,
	guint8   g,
	guint8   bl
){
	g_autofree gchar *key = NULL;
	guint8 rgba[4];

	rgba[0] = r;
	rgba[1] = g;
	rgba[2] = bl;
	rgba[3] = 255;
	key = g_strdup_printf("librefall:ship:%02x%02x%02x", r, g, bl);
	return lf_mesh_submesh_for_image(b->mesh, key, b->white, rgba, FALSE);
}

/*
 * tri:
 * One triangle in engine metres (deck origin, +Z the bow), wound so its
 * face looks along @out (the side it is seen from, for the light), put
 * into the mesh in Daggerfall units (x 40, y -40, z -40).
 */
static void
tri(
	Builder      *b,
	guint         submesh,
	const gfloat *p0,
	const gfloat *p1,
	const gfloat *p2,
	const gfloat *out
){
	const gfloat *corner[3];
	LfMeshPoint face[3];
	gfloat e1[3];
	gfloat e2[3];
	gfloat n[3];
	gfloat length;
	guint k;

	for (k = 0; k < 3; k++) {
		e1[k] = p1[k] - p0[k];
		e2[k] = p2[k] - p0[k];
	}
	n[0] = e1[1] * e2[2] - e1[2] * e2[1];
	n[1] = e1[2] * e2[0] - e1[0] * e2[2];
	n[2] = e1[0] * e2[1] - e1[1] * e2[0];
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (length < 1e-9f)
		return;   /* degenerate: nothing to draw or stand on */
	corner[0] = p0;
	corner[1] = p1;
	corner[2] = p2;
	if (n[0] * out[0] + n[1] * out[1] + n[2] * out[2] < 0.0f) {
		corner[1] = p2;
		corner[2] = p1;
		n[0] = -n[0];
		n[1] = -n[1];
		n[2] = -n[2];
	}
	for (k = 0; k < 3; k++) {
		face[k].x = corner[k][0] * 40.0f;
		face[k].y = -corner[k][1] * 40.0f;
		face[k].z = -corner[k][2] * 40.0f;
		face[k].nx = n[0] / length;
		face[k].ny = -n[1] / length;
		face[k].nz = -n[2] / length;
		face[k].u = 0.0f;
		face[k].v = 0.0f;
	}
	lf_mesh_add_face(b->mesh, submesh, face, 3);
}

/* a quad a b c d (in order round it) seen from @out */
static void
quad(
	Builder      *b,
	guint         submesh,
	const gfloat *p0,
	const gfloat *p1,
	const gfloat *p2,
	const gfloat *p3,
	const gfloat *out
){
	tri(b, submesh, p0, p1, p2, out);
	tri(b, submesh, p0, p2, p3, out);
}

/* a box from @lo to @hi, every face outward */
static void
box(
	Builder      *b,
	guint         submesh,
	const gfloat *lo,
	const gfloat *hi
){
	static const gfloat px[3] = { 1.0f, 0.0f, 0.0f };
	static const gfloat nx[3] = { -1.0f, 0.0f, 0.0f };
	static const gfloat py[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat ny[3] = { 0.0f, -1.0f, 0.0f };
	static const gfloat pz[3] = { 0.0f, 0.0f, 1.0f };
	static const gfloat nz[3] = { 0.0f, 0.0f, -1.0f };
	gfloat c[8][3];
	guint i;

	for (i = 0; i < 8; i++) {
		c[i][0] = (i & 1u) != 0 ? hi[0] : lo[0];
		c[i][1] = (i & 2u) != 0 ? hi[1] : lo[1];
		c[i][2] = (i & 4u) != 0 ? hi[2] : lo[2];
	}
	quad(b, submesh, c[1], c[3], c[7], c[5], px);
	quad(b, submesh, c[0], c[2], c[6], c[4], nx);
	quad(b, submesh, c[2], c[3], c[7], c[6], py);
	quad(b, submesh, c[0], c[1], c[5], c[4], ny);
	quad(b, submesh, c[4], c[5], c[7], c[6], pz);
	quad(b, submesh, c[0], c[1], c[3], c[2], nz);
}

/* the point at fraction @t from the deck edge down to the keel edge of a station */
static void
side_point(
	const HullPlan *plan,
	guint           station,
	gfloat          side,
	gfloat          t,
	gfloat         *out
){
	gfloat dz;
	gfloat kz;

	dz = station_z[station] * plan->length;
	/* the stem rakes forward over a shorter keel */
	kz = station == 4 ? dz - plan->length * 0.08f : dz;
	out[0] = side * (deck_w[station] + (keel_w[station] - deck_w[station]) * t) * plan->half;
	out[1] = -plan->depth * t;
	out[2] = dz + (kz - dz) * t;
}

/* a bulwark panel (both faces) along the deck edge from @z0 to @z1 */
static void
bulwark(
	Builder        *b,
	const HullPlan *plan,
	guint           planks,
	guint           rail,
	gfloat          side,
	gfloat          z0,
	gfloat          z1
){
	gfloat out[3];
	gfloat in[3];
	gfloat a[3];
	gfloat c[3];
	gfloat d[3];
	gfloat e[3];
	gfloat f[3];
	gfloat g[3];

	if (z1 - z0 < 0.01f)
		return;
	out[0] = side;
	out[1] = 0.0f;
	out[2] = 0.0f;
	in[0] = -side;
	in[1] = 0.0f;
	in[2] = 0.0f;
	a[0] = side * edge_half(plan, z0);
	a[1] = 0.0f;
	a[2] = z0;
	c[0] = side * edge_half(plan, z1);
	c[1] = 0.0f;
	c[2] = z1;
	memcpy(d, c, sizeof(d));
	d[1] = plan->bulwark;
	memcpy(e, a, sizeof(e));
	e[1] = plan->bulwark;
	quad(b, planks, a, c, d, e, out);
	quad(b, planks, a, c, d, e, in);
	/* the rail along its top */
	memcpy(f, d, sizeof(f));
	memcpy(g, e, sizeof(g));
	f[0] -= side * 0.12f;
	g[0] -= side * 0.12f;
	{
		static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };

		quad(b, rail, e, d, f, g, up);
	}
}

/* the class's colour of the wale (the band of paint under the deck edge) */
static void
wale_colour(
	LfShipClass  klass,
	guint8      *rgb
){
	static const guint8 paint[LF_CAPTAIN_SHIP_CLASSES][3] = {
		{ 128, 88, 52 },    /* rowboat: bare wood */
		{ 44, 74, 112 },    /* sloop: blue */
		{ 128, 42, 32 },    /* cog: red */
		{ 218, 210, 190 },  /* caravel: white */
		{ 156, 116, 44 }    /* carrack: ochre */
	};

	memcpy(rgb, paint[CLAMP((gint)klass, 0, LF_CAPTAIN_SHIP_CLASSES - 1)], 3);
}

LfMesh *
lf_captain_build_ship_model(
	LfShipTable *table,
	LfShipClass  klass
){
	static const guint8 white[4] = { 255, 255, 255, 255 };
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	static const gfloat aft[3] = { 0.0f, 0.0f, -1.0f };
	static const gfloat fore[3] = { 0.0f, 0.0f, 1.0f };
	g_autofree gchar *source = NULL;
	const LfShipType *type;
	HullPlan plan;
	Builder b;
	guint planks;
	guint dark;
	guint deck;
	guint wale;
	guint rail;
	guint8 paint[3];
	gfloat side;
	guint i;

	g_return_val_if_fail(LF_IS_SHIP_TABLE(table), NULL);
	g_return_val_if_fail(klass <= LF_SHIP_CLASS_CARRACK, NULL);

	type = lf_ship_table_get_ship_type(table, klass);
	plan_hull(type, klass, &plan);
	b.mesh = lf_mesh_new(0, 0.0f);
	b.white = grl_image_new_from_pixels(1, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, white);
	planks = colour(&b, 118, 78, 44);
	dark = colour(&b, 72, 46, 26);
	deck = colour(&b, 168, 130, 86);
	rail = colour(&b, 92, 62, 36);
	wale_colour(klass, paint);
	wale = colour(&b, paint[0], paint[1], paint[2]);

	/* --- the hull: the wale's band, then the planking in strakes --- */
	for (i = 0; i < 4; i++) {
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			gfloat out[3];
			gfloat a[3];
			gfloat c[3];
			gfloat d[3];
			gfloat e[3];
			gfloat f[3];
			gfloat g[3];

			out[0] = side;
			out[1] = -0.3f;
			out[2] = i == 3 ? 0.6f : 0.0f;
			side_point(&plan, i, side, 0.0f, a);
			side_point(&plan, i + 1, side, 0.0f, c);
			side_point(&plan, i + 1, side, 0.3f, d);
			side_point(&plan, i, side, 0.3f, e);
			side_point(&plan, i + 1, side, 1.0f, f);
			side_point(&plan, i, side, 1.0f, g);
			quad(&b, wale, a, c, d, e, out);
			quad(&b, i % 2 == 0 ? planks : dark, e, d, f, g, out);
		}
		/* the bottom between the keel edges */
		{
			gfloat a[3];
			gfloat c[3];
			gfloat d[3];
			gfloat e[3];

			side_point(&plan, i, -1.0f, 1.0f, a);
			side_point(&plan, i, 1.0f, 1.0f, c);
			side_point(&plan, i + 1, 1.0f, 1.0f, d);
			side_point(&plan, i + 1, -1.0f, 1.0f, e);
			quad(&b, dark, a, c, d, e, down);
			/* the deck */
			side_point(&plan, i, -1.0f, 0.0f, a);
			side_point(&plan, i, 1.0f, 0.0f, c);
			side_point(&plan, i + 1, 1.0f, 0.0f, d);
			side_point(&plan, i + 1, -1.0f, 0.0f, e);
			quad(&b, deck, a, c, d, e, up);
		}
	}
	/* the transom */
	{
		gfloat a[3];
		gfloat c[3];
		gfloat d[3];
		gfloat e[3];

		side_point(&plan, 0, -1.0f, 0.0f, a);
		side_point(&plan, 0, 1.0f, 0.0f, c);
		side_point(&plan, 0, 1.0f, 1.0f, d);
		side_point(&plan, 0, -1.0f, 1.0f, e);
		quad(&b, dark, a, c, d, e, aft);
	}

	/* --- the bulwarks (the rowboat's gunwale), an entry port each side --- */
	for (side = -1.0f; side <= 1.0f; side += 2.0f) {
		gfloat stern;
		gfloat stem;

		stern = station_z[0] * plan.length;
		stem = station_z[4] * plan.length;
		if (klass == LF_SHIP_CLASS_ROWBOAT) {
			bulwark(&b, &plan, planks, rail, side, stern, stem);
		} else {
			bulwark(&b, &plan, planks, rail, side, stern, plan.port_z - PORT_HALF);
			bulwark(&b, &plan, planks, rail, side, plan.port_z + PORT_HALF, stem);
		}
	}
	/* across the stern */
	{
		gfloat a[3];
		gfloat c[3];
		gfloat d[3];
		gfloat e[3];

		side_point(&plan, 0, -1.0f, 0.0f, a);
		side_point(&plan, 0, 1.0f, 0.0f, c);
		memcpy(d, c, sizeof(d));
		memcpy(e, a, sizeof(e));
		d[1] = plan.bulwark;
		e[1] = plan.bulwark;
		quad(&b, planks, a, c, d, e, aft);
		quad(&b, planks, a, c, d, e, fore);
	}

	/* --- the mast steps (the sea draws the masts over them) --- */
	for (i = 0; i < plan.masts && klass != LF_SHIP_CLASS_ROWBOAT; i++) {
		gfloat lo[3];
		gfloat hi[3];
		gfloat z;
		gfloat base;

		z = (gfloat)lf_ship_type_get_mast_z(type, i);
		base = plan.quarterdeck && z <= plan.quarter_fore && z >= plan.quarter_aft ? QUARTER_HEIGHT : 0.0f;
		lo[0] = -0.3f;
		lo[1] = base;
		lo[2] = z - 0.3f;
		hi[0] = 0.3f;
		hi[1] = base + 1.4f;
		hi[2] = z + 0.3f;
		box(&b, rail, lo, hi);
	}

	/* --- the cargo hatch amidships --- */
	if (klass >= LF_SHIP_CLASS_COG) {
		gfloat lo[3];
		gfloat hi[3];

		lo[0] = -0.8f;
		lo[1] = 0.0f;
		lo[2] = -0.12f * plan.length - 0.8f;
		hi[0] = 0.8f;
		hi[1] = 0.15f;
		hi[2] = -0.12f * plan.length + 0.8f;
		box(&b, dark, lo, hi);
	}

	/* --- the quarterdeck: its block, steps, rail and the cabin's door --- */
	if (plan.quarterdeck) {
		guint wall;
		guint door;
		gfloat lo[3];
		gfloat hi[3];
		guint k;

		wall = colour(&b, 150, 112, 72);
		door = colour(&b, 60, 38, 22);
		lo[0] = -plan.quarter_half;
		lo[1] = 0.0f;
		lo[2] = plan.quarter_aft;
		hi[0] = plan.quarter_half;
		hi[1] = QUARTER_HEIGHT;
		hi[2] = plan.quarter_fore;
		box(&b, wall, lo, hi);
		/* the steps up, on the middle line before its forward face */
		for (k = 0; k < 3; k++) {
			lo[0] = -STEP_HALF;
			lo[1] = 0.0f;
			lo[2] = plan.quarter_fore + STEP_RUN * (gfloat)(2 - k);
			hi[0] = STEP_HALF;
			hi[1] = STEP_RISE * (gfloat)(k + 1);
			hi[2] = plan.quarter_fore + STEP_RUN * (gfloat)(3 - k);
			box(&b, deck, lo, hi);
		}
		/* the rail round its top: the sides, the stern, the forward edge
		 * either side of the steps */
		for (side = -1.0f; side <= 1.0f; side += 2.0f) {
			lo[0] = side < 0.0f ? -plan.quarter_half : plan.quarter_half - 0.1f;
			lo[1] = QUARTER_HEIGHT;
			lo[2] = plan.quarter_aft;
			hi[0] = lo[0] + 0.1f;
			hi[1] = QUARTER_HEIGHT + 0.8f;
			hi[2] = plan.quarter_fore;
			box(&b, rail, lo, hi);
			lo[0] = side < 0.0f ? -plan.quarter_half : STEP_HALF;
			lo[2] = plan.quarter_fore - 0.1f;
			hi[0] = side < 0.0f ? -STEP_HALF : plan.quarter_half;
			hi[2] = plan.quarter_fore;
			box(&b, rail, lo, hi);
		}
		lo[0] = -plan.quarter_half;
		lo[1] = QUARTER_HEIGHT;
		lo[2] = plan.quarter_aft;
		hi[0] = plan.quarter_half;
		hi[1] = QUARTER_HEIGHT + 0.8f;
		hi[2] = plan.quarter_aft + 0.1f;
		box(&b, rail, lo, hi);
		/* the cabin's door in its forward face, beside the steps */
		{
			gfloat a[3];
			gfloat c[3];
			gfloat d[3];
			gfloat e[3];
			gfloat w;

			w = MIN(0.45f, (plan.quarter_half - STEP_HALF) * 0.5f - 0.05f);
			a[0] = plan.door_x - w;
			a[1] = 0.0f;
			a[2] = plan.quarter_fore + 0.02f;
			c[0] = plan.door_x + w;
			c[1] = 0.0f;
			c[2] = a[2];
			d[0] = c[0];
			d[1] = QUARTER_HEIGHT - 0.1f;
			d[2] = a[2];
			e[0] = a[0];
			e[1] = d[1];
			e[2] = a[2];
			quad(&b, door, a, c, d, e, fore);
		}
	}

	source = g_strdup_printf("librefall:%s%s", LF_CAPTAIN_SHIP_MODEL_PREFIX,
	                         lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)klass));
	lf_mesh_set_replacement(b.mesh, NULL, source, LF_MESH_COLLISION_MODEL);
	g_object_unref(b.white);
	return b.mesh;
}

/* ================================================================== */
/* The models through the registry                                    */
/* ================================================================== */

LfMesh *
lf_captain_get_ship_model(
	LfCaptain   *self,
	LfShipClass  klass
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *name = NULL;
	LfAssets *assets;
	LfMesh *mesh;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);
	g_return_val_if_fail(klass <= LF_SHIP_CLASS_CARRACK, NULL);

	if (self->ship_models[klass] != NULL)
		return self->ship_models[klass];
	if (self->sea == NULL || lf_sea_get_table(self->sea) == NULL)
		return NULL;

	/* --- a model of the class's name in the registry (a mod's file) --- */
	name = g_strconcat(LF_CAPTAIN_SHIP_MODEL_PREFIX, lf_enum_to_nick(LF_TYPE_SHIP_CLASS, (gint)klass), NULL);
	assets = self->session != NULL ? lf_session_get_assets(self->session) : NULL;
	mesh = assets != NULL ? lf_assets_get_named_model(assets, name, &error) : NULL;
	if (mesh != NULL) {
		self->ship_models[klass] = lf_mesh_ref(mesh);
		self->builtin_model[klass] = FALSE;
		return mesh;
	}
	if (error != NULL && !g_error_matches(error, LF_ERROR, LF_ERROR_NOT_FOUND))
		g_warning("captain: the %s model: %s; the built-in one is used", name, error->message);

	/* --- else ours --- */
	self->ship_models[klass] = lf_captain_build_ship_model(lf_sea_get_table(self->sea), klass);
	self->builtin_model[klass] = self->ship_models[klass] != NULL;
	return self->ship_models[klass];
}

void
lf_captain_forget_ship_models(LfCaptain *self)
{
	guint i;

	for (i = 0; i < LF_CAPTAIN_SHIP_CLASSES; i++) {
		g_clear_pointer(&self->ship_models[i], lf_mesh_unref);
		g_clear_object(&self->deck_geometry[i]);
	}
}

/* an axis-aligned box's twelve triangles, in the deck's frame */
static void
append_box(
	LfCollisionGeometry *geometry,
	const gfloat        *lo,
	const gfloat        *hi
){
	static const guint faces[6][4] = {
		{ 1, 3, 7, 5 }, { 0, 4, 6, 2 }, { 2, 6, 7, 3 }, { 0, 1, 5, 4 }, { 4, 5, 7, 6 }, { 0, 2, 3, 1 }
	};
	gfloat c[8][3];
	guint i;

	for (i = 0; i < 8; i++) {
		c[i][0] = (i & 1u) != 0 ? hi[0] : lo[0];
		c[i][1] = (i & 2u) != 0 ? hi[1] : lo[1];
		c[i][2] = (i & 4u) != 0 ? hi[2] : lo[2];
	}
	for (i = 0; i < 6; i++) {
		lf_collision_geometry_append_triangle(geometry, c[faces[i][0]], c[faces[i][1]], c[faces[i][2]],
		                                      LF_COLLISION_TAG_STATIC);
		lf_collision_geometry_append_triangle(geometry, c[faces[i][0]], c[faces[i][2]], c[faces[i][3]],
		                                      LF_COLLISION_TAG_STATIC);
	}
}

/*
 * append_masts:
 * The gaps unit (U15.3's masts did not collide, only their steps): a
 * square post round each mast of @type where the sea draws it
 * (lf-sea-draw.c: the main mast amidships, a foremast ahead, a mizzen
 * abaft; its base's radius; up to its height above the deck), so a
 * walker on the deck goes round a mast, not through it.
 */
static void
append_masts(
	LfCollisionGeometry *geometry,
	const LfShipType    *type,
	LfShipClass          klass
){
	guint m;

	if (type == NULL || klass == LF_SHIP_CLASS_ROWBOAT)
		return;
	for (m = 0; m < type->masts; m++) {
		gfloat lo[3];
		gfloat hi[3];
		gfloat z;
		gfloat r;

		z = (gfloat)lf_ship_type_get_mast_z(type, m);
		r = 0.18f + (gfloat)type->beam * 0.02f;
		lo[0] = -r;
		lo[1] = 0.0f;
		lo[2] = z - r;
		hi[0] = r;
		hi[1] = (gfloat)lf_ship_type_get_mast_height(type, m);
		hi[2] = z + r;
		append_box(geometry, lo, hi);
	}
}

/* the collision triangles of a class (its model's), %NULL for none */
static LfCollisionGeometry *
deck_geometry(
	LfCaptain   *self,
	LfShipClass  klass
){
	LfMesh *mesh;

	if (self->deck_geometry[klass] != NULL)
		return lf_collision_geometry_get_triangle_count(self->deck_geometry[klass]) > 0 ?
		       self->deck_geometry[klass] : NULL;
	mesh = lf_captain_get_ship_model(self, klass);
	if (mesh == NULL)
		return NULL;
	self->deck_geometry[klass] = lf_collision_geometry_new();
	/* the sidecar's collision decides (a mod's "none" has no deck) */
	lf_collision_geometry_append_mesh(self->deck_geometry[klass], mesh, NULL, LF_COLLISION_TAG_STATIC);
	/* the gaps unit: our model's masts are the sea's (drawn over their
	 * steps); their collision is a post round each, its whole height */
	if (self->builtin_model[klass] &&
	    lf_collision_geometry_get_triangle_count(self->deck_geometry[klass]) > 0)
		append_masts(self->deck_geometry[klass], lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), klass),
		             klass);
	return lf_collision_geometry_get_triangle_count(self->deck_geometry[klass]) > 0 ?
	       self->deck_geometry[klass] : NULL;
}

LfCollisionGeometry *
lf_captain_get_deck_geometry(
	LfCaptain   *self,
	LfShipClass  klass
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), NULL);
	g_return_val_if_fail((guint)klass < LF_CAPTAIN_SHIP_CLASSES, NULL);

	return deck_geometry(self, klass);
}

/* ================================================================== */
/* The decks                                                          */
/* ================================================================== */

void
lf_captain_deck_free(gpointer data)
{
	LfCaptainDeck *deck;

	deck = (LfCaptainDeck *)data;
	g_clear_object(&deck->object);
	g_free(deck);
}

/* the ship behind a deck key: a fleet ship, or (flagged) an AI ship */
static LfShip *
ship_of_key(
	LfCaptain *self,
	guint      key
){
	if ((key & LF_CAPTAIN_NAVAL_DECK_FLAG) != 0) {
		LfNaval *naval;
		LfNavalShip *ns;

		naval = self->session != NULL ? lf_naval_get_for_session(self->session) : NULL;
		ns = naval != NULL ? lf_naval_find_ship(naval, key & ~LF_CAPTAIN_NAVAL_DECK_FLAG) : NULL;
		return ns != NULL ? ns->ship : NULL;
	}
	return self->sea != NULL ? lf_sea_find_ship(self->sea, key) : NULL;
}

/* the deck transform of @ship (the sea's bob and heel included) */
static gboolean
deck_transform_of(
	LfCaptain   *self,
	LfShip      *ship,
	LfTransform *out
){
	LfTransform turn;
	LfTransform roll;
	LfShipTable *table;
	LfWind wind;
	gfloat at[3];
	gfloat sea_y;
	gdouble bob;
	gdouble heel;

	table = self->sea != NULL ? lf_sea_get_table(self->sea) : NULL;
	if (ship == NULL || table == NULL || !lf_sea_get_sea_level(self->sea, &sea_y))
		return FALSE;
	/* the gaps unit: the deck rides the swell and leans as the drawn ship
	 * does (push_ship(): her bob at the session's time and her heel); the
	 * motor's moving platform carries a walker with it */
	lf_sea_get_wind(self->sea, &wind);
	bob = 0.0;
	heel = 0.0;
	if (ship->state != LF_SHIP_STATE_WRECKED && ship->state != LF_SHIP_STATE_BERTHED) {
		bob = lf_ship_get_bob(table, ship, &wind,
		                      self->session != NULL ? lf_session_get_time(self->session) : 0.0);
		heel = lf_ship_get_heel(table, ship, &wind);
		if (!isfinite(bob))
			bob = 0.0;
		if (!isfinite(heel))
			heel = 0.0;
	}
	if (!lf_sea_world_to_engine(self->sea, ship->world_x, ship->world_z,
	                            sea_y + (gfloat)(lf_ship_get_freeboard(table, ship) + bob), at))
		return FALSE;
	/* the sea's frame: the yaw turns local +Z (her bow) to (sin, 0, cos),
	 * after her roll about her keel (local Z) */
	lf_transform_rotation(1, (gfloat)ship->heading, &turn);
	lf_transform_rotation(2, (gfloat)heel, &roll);
	lf_transform_multiply(&turn, &roll, &turn);
	lf_transform_identity(out);
	out->m[12] = at[0];
	out->m[13] = at[1];
	out->m[14] = at[2];
	lf_transform_multiply(out, &turn, out);
	return TRUE;
}

gboolean
lf_captain_get_deck_transform(
	LfCaptain   *self,
	guint        id,
	LfTransform *out
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	return deck_transform_of(self, ship_of_key(self, id), out);
}

/* a point of her deck's frame in the engine */
static gboolean
deck_point(
	LfCaptain    *self,
	guint         id,
	const gfloat *local,
	gfloat       *out
){
	LfTransform transform;

	if (!lf_captain_get_deck_transform(self, id, &transform))
		return FALSE;
	lf_transform_apply(&transform, local, out);
	return TRUE;
}

/* the engine point @feet in her deck's frame */
static gboolean
to_deck_frame(
	LfCaptain    *self,
	guint         id,
	const gfloat *feet,
	gfloat       *local
){
	LfTransform transform;
	gfloat d[3];
	guint i;

	if (!lf_captain_get_deck_transform(self, id, &transform))
		return FALSE;
	/* the inverse of a turn (her yaw and roll, orthonormal) and a shift:
	 * shift back, then the transposed turn */
	d[0] = feet[0] - transform.m[12];
	d[1] = feet[1] - transform.m[13];
	d[2] = feet[2] - transform.m[14];
	for (i = 0; i < 3; i++)
		local[i] = transform.m[i * 4] * d[0] + transform.m[i * 4 + 1] * d[1] + transform.m[i * 4 + 2] * d[2];
	return TRUE;
}

/* the decks' bounds in her frame (the model's, in engine axes) */
static void
deck_bounds(
	LfMesh *mesh,
	gfloat *lo,
	gfloat *hi
){
	gfloat df_min[3];
	gfloat df_max[3];

	lf_mesh_get_bounds(mesh, df_min, df_max);
	lo[0] = df_min[0] / 40.0f;
	hi[0] = df_max[0] / 40.0f;
	lo[1] = -df_max[1] / 40.0f;
	hi[1] = -df_min[1] / 40.0f;
	lo[2] = -df_max[2] / 40.0f;
	hi[2] = -df_min[2] / 40.0f;
}

/* removes one ship's deck from the collision world */
static void
remove_deck(
	LfCaptain *self,
	guint      id
){
	LfCaptainDeck *deck;

	deck = (LfCaptainDeck *)g_hash_table_lookup(self->decks, GUINT_TO_POINTER(id));
	if (deck == NULL)
		return;
	if (self->deck_world != NULL)
		(void)lf_collision_world_remove_object(self->deck_world, deck->object);
	g_hash_table_remove(self->decks, GUINT_TO_POINTER(id));
}

void
lf_captain_drop_decks(LfCaptain *self)
{
	GHashTableIter iter;
	gpointer value;

	if (self->decks == NULL)
		return;
	if (self->deck_world != NULL) {
		g_hash_table_iter_init(&iter, self->decks);
		while (g_hash_table_iter_next(&iter, NULL, &value))
			(void)lf_collision_world_remove_object(self->deck_world, ((LfCaptainDeck *)value)->object);
	}
	g_hash_table_remove_all(self->decks);
	g_clear_object(&self->deck_world);
}

/*
 * puts @ship's deck into the collision world, or moves it with her;
 * @key is her id (a fleet ship) or her naval id with the naval flag (an
 * AI ship: the gaps unit's decks for boardings)
 */
static void
keep_deck(
	LfCaptain *self,
	LfShip    *ship,
	guint      key
){
	g_autoptr(GError) error = NULL;
	LfCollisionGeometry *geometry;
	LfCaptainDeck *deck;
	LfTransform transform;

	if (!deck_transform_of(self, ship, &transform))
		return;
	deck = (LfCaptainDeck *)g_hash_table_lookup(self->decks, GUINT_TO_POINTER(key));
	if (deck != NULL && deck->klass == ship->klass) {
		lf_scene_object_set_transform(deck->object, &transform);
		lf_collision_world_update_object(self->deck_world, deck->object);
		return;
	}
	if (deck != NULL)
		remove_deck(self, key);
	geometry = deck_geometry(self, ship->klass);
	if (geometry == NULL)
		return;
	deck = g_new0(LfCaptainDeck, 1);
	deck->klass = ship->klass;
	deck->object = lf_scene_object_new(LF_SCENE_OBJECT_KIND_ACTION, 0, LF_CAPTAIN_DECK_LOAD_ID + key, &transform);
	lf_scene_object_set_collision(deck->object, geometry);
	{
		gfloat lo[3];
		gfloat hi[3];

		deck_bounds(lf_captain_get_ship_model(self, ship->klass), lo, hi);
		lf_scene_object_set_local_bounds(deck->object, lo, hi);
	}
	if (!lf_collision_world_add_object(self->deck_world, deck->object, &error)) {
		g_debug("captain: the %s's deck: %s", ship->name, error->message);
		lf_captain_deck_free(deck);
		return;
	}
	g_hash_table_replace(self->decks, GUINT_TO_POINTER(key), deck);
}

/* LfShipDepthFunc of the unattended ship: the sea's depth (open water first) */
static gdouble
depth_of(
	gdouble  world_x,
	gdouble  world_z,
	gpointer user_data
){
	return lf_sea_get_depth(LF_SEA(user_data), world_x, world_z);
}

/* the mate at her helm: she holds her course and her sails */
static void
sail_unattended(
	LfCaptain *self,
	LfShip    *ship
){
	g_autofree gchar *line = NULL;
	LfShipControls controls;
	LfShipStepFlags flags;
	LfWind wind;

	if (ship->state != LF_SHIP_STATE_SAILING)
		return;
	memset(&controls, 0, sizeof(controls));
	lf_sea_get_wind(self->sea, &wind);
	flags = lf_ship_step(lf_sea_get_table(self->sea), ship, &wind, &controls, self->last_delta, depth_of, self->sea);
	if ((flags & LF_SHIP_STEP_WRECKED) != 0) {
		line = g_strdup_printf("The %s breaks up!", ship->name);
		lf_captain_say(self, line);
		return;
	}
	if ((flags & LF_SHIP_STEP_AGROUND) != 0 && fabs(ship->speed) < 0.05) {
		/* the mate gives up on the shoal: the anchor goes down */
		ship->state = LF_SHIP_STATE_ANCHORED;
		ship->speed = 0.0;
		ship->sail = 0.0;
		line = g_strdup_printf("The %s runs aground; the mate drops her anchor.", ship->name);
		lf_captain_say(self, line);
	}
}

/* the ship whose deck the player's feet are on, 0 for none */
static guint
ship_underfoot(LfCaptain *self)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gfloat feet[3];

	if (self->session == NULL)
		return 0;
	lf_session_get_player_position(self->session, feet);
	g_hash_table_iter_init(&iter, self->decks);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const LfShipType *type;
		LfShip *ship;
		gfloat local[3];

		/* an AI ship's deck is not the player's own (the mate's) */
		if ((GPOINTER_TO_UINT(key) & LF_CAPTAIN_NAVAL_DECK_FLAG) != 0)
			continue;
		ship = lf_sea_find_ship(self->sea, GPOINTER_TO_UINT(key));
		if (ship == NULL || !to_deck_frame(self, ship->id, feet, local))
			continue;
		type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), ship->klass);
		if (fabsf(local[2]) <= (gfloat)type->length * 0.5f + 0.3f &&
		    fabsf(local[0]) <= (gfloat)type->beam * 0.5f + 0.3f &&
		    local[1] >= -ABOARD_BELOW && local[1] <= ABOARD_ABOVE)
			return ship->id;
	}
	return 0;
}

void
lf_captain_update_decks(LfCaptain *self)
{
	LfCollisionWorld *collision;
	LfWorld *world;
	g_autoptr(GList) ids = NULL;
	GList *l;
	gdouble px;
	gdouble pz;
	guint aboard;
	guint i;

	g_return_if_fail(LF_IS_CAPTAIN(self));

	/* --- only outside, with the detailed ships, at sea --- */
	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL || self->sea == NULL || !lf_captain_is_enabled(self, "sea-detailed-ships") ||
	    lf_sea_plan(self->sea) == NULL || lf_world_get_space(world) != LF_SPACE_EXTERIOR ||
	    !lf_sea_get_player_world(self->sea, &px, &pz)) {
		lf_captain_drop_decks(self);
		self->deck_ship = 0;
		return;
	}
	collision = lf_world_get_collision(world);
	if (collision != self->deck_world) {
		lf_captain_drop_decks(self);
		self->deck_world = collision != NULL ? (LfCollisionWorld *)g_object_ref(collision) : NULL;
	}
	if (self->deck_world == NULL)
		return;

	/* --- the ship walked on sails on under the mate --- */
	if (lf_sea_get_helm_ship(self->sea) != 0)
		self->deck_ship = 0;
	if (self->deck_ship != 0) {
		LfShip *ship;

		ship = lf_sea_find_ship(self->sea, self->deck_ship);
		if (ship != NULL)
			sail_unattended(self, ship);
	}

	/* --- the decks near the player, moved with their ships --- */
	for (i = 0; i < self->sea->ships->len; i++) {
		LfShip *ship;

		ship = (LfShip *)g_ptr_array_index(self->sea->ships, i);
		if (ship->state == LF_SHIP_STATE_WRECKED ||
		    hypot(ship->world_x - px, ship->world_z - pz) / UNITS > LF_CAPTAIN_DECK_REACH) {
			remove_deck(self, ship->id);
			continue;
		}
		keep_deck(self, ship, ship->id);
	}
	/* the gaps unit: the AI ships near the player have decks too (the
	 * ones a boarding fights on), keyed by their naval ids with the flag */
	{
		LfNaval *naval;

		naval = lf_naval_get_for_session(self->session);
		for (i = 0; naval != NULL && i < naval->ships->len; i++) {
			LfNavalShip *ns;

			ns = (LfNavalShip *)g_ptr_array_index(naval->ships, i);
			if (ns->state == LF_NAVAL_STATE_SUNK || ns->ship->state == LF_SHIP_STATE_WRECKED ||
			    hypot(ns->ship->world_x - px, ns->ship->world_z - pz) / UNITS > LF_CAPTAIN_DECK_REACH) {
				remove_deck(self, ns->id | LF_CAPTAIN_NAVAL_DECK_FLAG);
				continue;
			}
			keep_deck(self, ns->ship, ns->id | LF_CAPTAIN_NAVAL_DECK_FLAG);
		}
	}
	/* the decks of ships sold, lost or sunk */
	ids = g_hash_table_get_keys(self->decks);
	for (l = ids; l != NULL; l = l->next) {
		if (ship_of_key(self, GPOINTER_TO_UINT(l->data)) == NULL)
			remove_deck(self, GPOINTER_TO_UINT(l->data));
	}

	/* --- off her deck: the mate drops the anchor --- */
	aboard = lf_sea_get_helm_ship(self->sea) != 0 ? 0u : ship_underfoot(self);
	if (self->deck_ship != 0 && aboard != self->deck_ship) {
		LfShip *ship;

		ship = lf_sea_find_ship(self->sea, self->deck_ship);
		if (ship != NULL && ship->state == LF_SHIP_STATE_SAILING) {
			g_autofree gchar *line = NULL;

			ship->state = LF_SHIP_STATE_ANCHORED;
			ship->speed = 0.0;
			ship->sail = 0.0;
			line = g_strdup_printf("The mate drops the %s's anchor.", ship->name);
			lf_captain_say(self, line);
		}
	}
	if (aboard != self->deck_ship) {
		self->deck_ship = aboard;
		lf_captain_emit_changed(self);
	}
}

guint
lf_captain_get_deck_count(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);
	return g_hash_table_size(self->decks);
}

guint
lf_captain_get_deck_ship(LfCaptain *self)
{
	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);
	return self->deck_ship;
}

gboolean
lf_captain_step_on_deck(
	LfCaptain  *self,
	GError    **error
){
	g_autofree gchar *line = NULL;
	const LfShipType *type;
	HullPlan plan;
	LfShip *ship;
	gfloat local[3];
	gfloat feet[3];
	guint id;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (self->sea == NULL || !lf_captain_is_enabled(self, "sea-detailed-ships")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "The decks are not walkable (sea.detailed-ships in the options).");
		return FALSE;
	}
	id = lf_sea_get_helm_ship(self->sea);
	ship = id != 0 ? lf_sea_find_ship(self->sea, id) : NULL;
	if (ship == NULL || lf_sea_plan(self->sea) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not at a helm.");
		return FALSE;
	}
	if (ship->state == LF_SHIP_STATE_WRECKED) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s is a wreck.", ship->name);
		return FALSE;
	}
	lf_captain_update_decks(self);
	if (g_hash_table_lookup(self->decks, GUINT_TO_POINTER(id)) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s has no deck to walk on.", ship->name);
		return FALSE;
	}

	/* --- beside the helm: a step to starboard of it --- */
	type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), ship->klass);
	plan_hull(type, ship->klass, &plan);
	local[0] = ship->klass == LF_SHIP_CLASS_ROWBOAT ? 0.0f : -MIN(0.9f, plan.half * 0.4f);
	local[1] = plan.helm_y + 0.05f;
	local[2] = plan.helm_z;
	if (!deck_point(self, id, local, feet)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The %s has no deck to walk on.", ship->name);
		return FALSE;
	}

	/* --- the helm let go: the mate holds her (or she drifts) --- */
	lf_sea_release_helm(self->sea);
	if (ship->crew == 0)
		ship->sail = 0.0;
	lf_session_teleport_player(self->session, feet);
	self->deck_ship = id;
	if (ship->state == LF_SHIP_STATE_SAILING && fabs(ship->speed) > STILL_SPEED)
		line = g_strdup_printf(ship->crew > 0 ? "You give the %s's helm to the mate and step away." :
		                       "You let go of the %s's helm; with no hands aboard she drifts.", ship->name);
	else
		line = g_strdup_printf("You step away from the %s's helm.", ship->name);
	lf_captain_say(self, line);
	lf_captain_emit_changed(self);
	return TRUE;
}

guint
lf_captain_near_cabin_door(LfCaptain *self)
{
	const LfShipType *type;
	HullPlan plan;
	LfShip *ship;
	gfloat feet[3];
	gfloat local[3];

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);

	if (self->deck_ship == 0 || self->session == NULL || !lf_captain_is_enabled(self, "sea-cabins") ||
	    !lf_captain_has_cabin(self, self->deck_ship))
		return 0u;
	ship = lf_sea_find_ship(self->sea, self->deck_ship);
	lf_session_get_player_position(self->session, feet);
	if (ship == NULL || !to_deck_frame(self, ship->id, feet, local))
		return 0u;
	type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), ship->klass);
	plan_hull(type, ship->klass, &plan);
	if (hypotf(local[0] - plan.door_x, local[2] - (plan.quarter_fore + 0.6f)) > DOOR_REACH ||
	    local[1] < -ABOARD_BELOW || local[1] > 1.0f)
		return 0u;
	return ship->id;
}

/* ================================================================== */
/* The gaps unit: AI ships' decks and the boarding's places            */
/* ================================================================== */

gboolean
lf_captain_deck_to_engine(
	LfCaptain    *self,
	guint         key,
	const gfloat *local,
	gfloat       *out
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(local != NULL && out != NULL, FALSE);

	return deck_point(self, key, local, out);
}

gboolean
lf_captain_deck_from_engine(
	LfCaptain    *self,
	guint         key,
	const gfloat *engine,
	gfloat       *local
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	g_return_val_if_fail(engine != NULL && local != NULL, FALSE);

	return to_deck_frame(self, key, engine, local);
}

gboolean
lf_captain_has_deck(
	LfCaptain *self,
	guint      key
){
	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);
	return self->decks != NULL && g_hash_table_lookup(self->decks, GUINT_TO_POINTER(key)) != NULL;
}

gboolean
lf_captain_get_deck_span(
	LfCaptain   *self,
	LfShipClass  klass,
	gfloat      *out_z_min,
	gfloat      *out_z_max,
	gfloat      *out_half,
	gfloat      *out_port_z
){
	const LfShipType *type;
	HullPlan plan;
	gfloat z_min;
	gfloat z_max;

	g_return_val_if_fail(LF_IS_CAPTAIN(self), FALSE);

	if (self->sea == NULL || lf_sea_get_table(self->sea) == NULL || (guint)klass >= LF_CAPTAIN_SHIP_CLASSES)
		return FALSE;
	type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), klass);
	if (type == NULL)
		return FALSE;
	plan_hull(type, klass, &plan);
	/* the main deck: abaft the bow's taper, forward of the quarterdeck
	 * and its steps, clear of the bulwarks */
	z_min = plan.quarterdeck ? plan.quarter_fore + 1.4f : -0.3f * plan.length;
	z_max = 0.3f * plan.length;
	if (out_z_min != NULL)
		*out_z_min = z_min;
	if (out_z_max != NULL)
		*out_z_max = z_max;
	if (out_half != NULL)
		*out_half = edge_half(&plan, plan.port_z) - 0.25f;
	if (out_port_z != NULL)
		*out_port_z = plan.port_z;
	return TRUE;
}

guint
lf_captain_get_naval_deck(LfCaptain *self)
{
	GHashTableIter iter;
	gpointer key;
	gpointer value;
	gfloat feet[3];

	g_return_val_if_fail(LF_IS_CAPTAIN(self), 0u);

	if (self->session == NULL || self->decks == NULL)
		return 0u;
	lf_session_get_player_position(self->session, feet);
	g_hash_table_iter_init(&iter, self->decks);
	while (g_hash_table_iter_next(&iter, &key, &value)) {
		const LfShipType *type;
		LfShip *ship;
		gfloat local[3];

		if ((GPOINTER_TO_UINT(key) & LF_CAPTAIN_NAVAL_DECK_FLAG) == 0)
			continue;
		ship = ship_of_key(self, GPOINTER_TO_UINT(key));
		if (ship == NULL || !to_deck_frame(self, GPOINTER_TO_UINT(key), feet, local))
			continue;
		type = lf_ship_table_get_ship_type(lf_sea_get_table(self->sea), ship->klass);
		if (fabsf(local[2]) <= (gfloat)type->length * 0.5f + 0.3f &&
		    fabsf(local[0]) <= (gfloat)type->beam * 0.5f + 0.3f &&
		    local[1] >= -ABOARD_BELOW && local[1] <= ABOARD_ABOVE)
			return GPOINTER_TO_UINT(key) & ~LF_CAPTAIN_NAVAL_DECK_FLAG;
	}
	return 0u;
}
