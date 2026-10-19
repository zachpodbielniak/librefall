/*
 * lf-wagon-model.c - our own wagons, carts and caravans, drawn procedurally
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "steeds/lf-wagon-model-private.h"

#include <math.h>
#include <string.h>

/* a local frame: wagon space (x right, y up, z forward) to engine space */
typedef struct {
	gfloat origin[3];
	gfloat right[3];
	gfloat forward[3];
} Frame;

static void
frame_point(
	const Frame  *f,
	gfloat        x,
	gfloat        y,
	gfloat        z,
	GrlVector3   *out
){
	out->x = f->origin[0] + f->right[0] * x + f->forward[0] * z;
	out->y = f->origin[1] + y;
	out->z = f->origin[2] + f->right[2] * x + f->forward[2] * z;
}

static GrlColor
shaded(
	const GrlColor *base,
	gfloat          k
){
	GrlColor c;

	c.r = (guint8)CLAMP((gfloat)base->r * k, 0.0f, 255.0f);
	c.g = (guint8)CLAMP((gfloat)base->g * k, 0.0f, 255.0f);
	c.b = (guint8)CLAMP((gfloat)base->b * k, 0.0f, 255.0f);
	c.a = base->a;
	return c;
}

/* a triangle with both windings: no face is culled */
static void
tri(
	const GrlVector3 *a,
	const GrlVector3 *b,
	const GrlVector3 *c,
	const GrlColor   *color
){
	grl_draw_triangle_3d(a, b, c, color);
	grl_draw_triangle_3d(a, c, b, color);
}

static void
quad(
	const GrlVector3 *a,
	const GrlVector3 *b,
	const GrlVector3 *c,
	const GrlVector3 *d,
	const GrlColor   *color
){
	tri(a, b, c, color);
	tri(a, c, d, color);
}

/* a box centred at (cx, cy, cz) with half extents (hx, hy, hz) in wagon space */
static void
box(
	const Frame    *f,
	gfloat          cx,
	gfloat          cy,
	gfloat          cz,
	gfloat          hx,
	gfloat          hy,
	gfloat          hz,
	const GrlColor *base
){
	GrlVector3 v[8];
	GrlColor top;
	GrlColor side;
	GrlColor front;
	GrlColor bottom;
	guint i;

	for (i = 0; i < 8; i++)
		frame_point(f, cx + ((i & 1) ? hx : -hx), cy + ((i & 2) ? hy : -hy),
		            cz + ((i & 4) ? hz : -hz), &v[i]);
	top = shaded(base, 1.0f);
	side = shaded(base, 0.78f);
	front = shaded(base, 0.88f);
	bottom = shaded(base, 0.5f);
	quad(&v[2], &v[3], &v[7], &v[6], &top);
	quad(&v[0], &v[1], &v[5], &v[4], &bottom);
	quad(&v[0], &v[2], &v[6], &v[4], &side);
	quad(&v[1], &v[3], &v[7], &v[5], &side);
	quad(&v[4], &v[5], &v[7], &v[6], &front);
	quad(&v[0], &v[1], &v[3], &v[2], &front);
}

/* a tube of @sides faces between two points of wagon space */
static void
tube(
	const Frame    *f,
	const gfloat   *a,
	const gfloat   *b,
	gfloat          radius,
	guint           sides,
	const GrlColor *base
){
	GrlVector3 pa;
	GrlVector3 pb;
	gfloat axis[3];
	gfloat u[3];
	gfloat w[3];
	gfloat length;
	guint i;

	frame_point(f, a[0], a[1], a[2], &pa);
	frame_point(f, b[0], b[1], b[2], &pb);
	axis[0] = pb.x - pa.x;
	axis[1] = pb.y - pa.y;
	axis[2] = pb.z - pa.z;
	length = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (length < 1e-5f)
		return;
	axis[0] /= length;
	axis[1] /= length;
	axis[2] /= length;
	/* two directions across the tube */
	if (fabsf(axis[1]) < 0.9f) {
		u[0] = axis[2];
		u[1] = 0.0f;
		u[2] = -axis[0];
	} else {
		u[0] = 1.0f;
		u[1] = 0.0f;
		u[2] = 0.0f;
	}
	{
		gfloat ul;

		ul = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
		u[0] /= ul;
		u[1] /= ul;
		u[2] /= ul;
	}
	w[0] = axis[1] * u[2] - axis[2] * u[1];
	w[1] = axis[2] * u[0] - axis[0] * u[2];
	w[2] = axis[0] * u[1] - axis[1] * u[0];
	for (i = 0; i < sides; i++) {
		gfloat a0;
		gfloat a1;
		GrlVector3 q[4];
		GrlColor c;
		gfloat s0;
		gfloat c0;
		gfloat s1;
		gfloat c1;

		a0 = (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)sides;
		a1 = (gfloat)(i + 1) * 2.0f * (gfloat)G_PI / (gfloat)sides;
		s0 = sinf(a0) * radius;
		c0 = cosf(a0) * radius;
		s1 = sinf(a1) * radius;
		c1 = cosf(a1) * radius;
		q[0].x = pa.x + u[0] * c0 + w[0] * s0;
		q[0].y = pa.y + u[1] * c0 + w[1] * s0;
		q[0].z = pa.z + u[2] * c0 + w[2] * s0;
		q[1].x = pa.x + u[0] * c1 + w[0] * s1;
		q[1].y = pa.y + u[1] * c1 + w[1] * s1;
		q[1].z = pa.z + u[2] * c1 + w[2] * s1;
		q[2].x = pb.x + u[0] * c1 + w[0] * s1;
		q[2].y = pb.y + u[1] * c1 + w[1] * s1;
		q[2].z = pb.z + u[2] * c1 + w[2] * s1;
		q[3].x = pb.x + u[0] * c0 + w[0] * s0;
		q[3].y = pb.y + u[1] * c0 + w[1] * s0;
		q[3].z = pb.z + u[2] * c0 + w[2] * s0;
		/* the faces that look up are lighter */
		c = shaded(base, 0.7f + 0.3f * MAX(((q[0].y + q[1].y) * 0.5f - pa.y) / radius * 0.5f + 0.5f, 0.0f));
		quad(&q[0], &q[1], &q[2], &q[3], &c);
	}
}

/* a tube between two points already in engine space */
static void
tube_world(
	const gfloat   *a,
	const gfloat   *b,
	gfloat          radius,
	guint           sides,
	const GrlColor *base
){
	Frame world;
	gfloat la[3];
	gfloat lb[3];

	memset(&world, 0, sizeof(world));
	world.right[0] = 1.0f;
	world.forward[2] = 1.0f;
	memcpy(la, a, sizeof(la));
	memcpy(lb, b, sizeof(lb));
	tube(&world, la, lb, radius, sides, base);
}

void
lf_wagon_model_dimensions(
	LfWagonSize  size,
	gfloat      *length,
	gfloat      *width,
	gfloat      *wheel_radius,
	gfloat      *bed_height
){
	switch (size) {
	case LF_WAGON_SIZE_SMALL:
		*length = 2.0f;
		*width = 1.2f;
		*wheel_radius = 0.55f;
		*bed_height = 0.72f;
		break;
	case LF_WAGON_SIZE_MEDIUM:
		*length = 3.2f;
		*width = 1.7f;
		*wheel_radius = 0.5f;
		*bed_height = 0.8f;
		break;
	case LF_WAGON_SIZE_LARGE:
	default:
		*length = 4.2f;
		*width = 1.9f;
		*wheel_radius = 0.62f;
		*bed_height = 0.9f;
		break;
	}
}

/* the frame of a pose: forward is the heading (0 north = -Z, 90 east = +X) */
static void
pose_frame(
	const LfWagonPose *pose,
	Frame             *f
){
	gfloat rad;

	rad = pose->heading * (gfloat)(G_PI / 180.0);
	memcpy(f->origin, pose->feet, sizeof(f->origin));
	f->forward[0] = sinf(rad);
	f->forward[1] = 0.0f;
	f->forward[2] = -cosf(rad);
	f->right[0] = cosf(rad);
	f->right[1] = 0.0f;
	f->right[2] = sinf(rad);
}

/* the length of the tongue ahead of the bed */
#define TONGUE_LENGTH (2.2f)

void
lf_wagon_model_hitch_points(
	const LfWagonPose *pose,
	gfloat            *out_left,
	gfloat            *out_right
){
	Frame f;
	GrlVector3 p;
	gfloat length;
	gfloat width;
	gfloat radius;
	gfloat bed;

	lf_wagon_model_dimensions(pose->size, &length, &width, &radius, &bed);
	pose_frame(pose, &f);
	frame_point(&f, -0.5f, 0.7f, length * 0.5f + TONGUE_LENGTH, &p);
	out_left[0] = p.x;
	out_left[1] = p.y;
	out_left[2] = p.z;
	frame_point(&f, 0.5f, 0.7f, length * 0.5f + TONGUE_LENGTH, &p);
	out_right[0] = p.x;
	out_right[1] = p.y;
	out_right[2] = p.z;
}

/* one wheel centred at (x, radius, z) turned by @turn about its axle (X) */
static void
wheel(
	const Frame    *f,
	gfloat          x,
	gfloat          z,
	gfloat          radius,
	gfloat          turn,
	const GrlColor *wood,
	const GrlColor *iron
){
	enum { RIM = 12, SPOKES = 6 };
	gfloat hub_a[3] = { x - 0.07f, radius, z };
	gfloat hub_b[3] = { x + 0.07f, radius, z };
	guint i;

	tube(f, hub_a, hub_b, 0.08f, 6, iron);
	for (i = 0; i < RIM; i++) {
		gfloat a0;
		gfloat a1;
		gfloat p0[3];
		gfloat p1[3];

		a0 = turn + (gfloat)i * 2.0f * (gfloat)G_PI / (gfloat)RIM;
		a1 = turn + (gfloat)(i + 1) * 2.0f * (gfloat)G_PI / (gfloat)RIM;
		p0[0] = p1[0] = x;
		p0[1] = radius + sinf(a0) * radius;
		p0[2] = z + cosf(a0) * radius;
		p1[1] = radius + sinf(a1) * radius;
		p1[2] = z + cosf(a1) * radius;
		tube(f, p0, p1, 0.045f, 4, wood);
		if (i % (RIM / SPOKES) == 0) {
			gfloat hub[3] = { x, radius, z };

			tube(f, hub, p0, 0.022f, 4, wood);
		}
	}
}

/* a rope's tube segments between its points */
static void
draw_trace(
	LrgRope *rope,
	gfloat   height
){
	static const GrlColor tan = { 176, 148, 98, 255 };
	const gfloat *points;
	guint n;
	guint i;

	if (rope == NULL)
		return;
	(void)height;
	points = lrg_rope_get_points(rope, &n);
	for (i = 0; i + 1 < n; i++)
		tube_world(points + i * 3, points + (i + 1) * 3, 0.022f, 4, &tan);
}

void
lf_wagon_state_clear(LfWagonState *state)
{
	guint i;

	if (state == NULL)
		return;
	for (i = 0; i < 2; i++)
		g_clear_object(&state->trace[i]);
}

void
lf_wagon_model_draw(
	const LfWagonPose *pose,
	LfWagonState      *state,
	const gfloat      *puller,
	gfloat             puller_height,
	gdouble            delta
){
	GrlColor wood = { 126, 86, 48, 255 };
	GrlColor plank = { 150, 108, 64, 255 };
	GrlColor iron = { 54, 52, 50, 255 };
	GrlColor canvas = { 218, 208, 174, 255 };
	GrlColor goods = { 104, 74, 44, 255 };
	Frame f;
	gfloat length;
	gfloat width;
	gfloat radius;
	gfloat bed;
	gfloat half_l;
	gfloat half_w;
	gfloat tongue_a[3];
	gfloat tongue_b[3];
	gfloat bar_a[3];
	gfloat bar_b[3];
	gboolean two_wheels;
	guint i;

	g_return_if_fail(pose != NULL);
	g_return_if_fail(state != NULL);

	if (pose->ruined) {
		wood = shaded(&wood, 0.7f);
		plank = shaded(&plank, 0.7f);
		canvas = shaded(&canvas, 0.6f);
	}
	lf_wagon_model_dimensions(pose->size, &length, &width, &radius, &bed);
	pose_frame(pose, &f);
	half_l = length * 0.5f;
	half_w = width * 0.5f;
	two_wheels = pose->size == LF_WAGON_SIZE_SMALL;

	/* the wheels turn with the distance travelled */
	if (state->have_last) {
		gfloat dx;
		gfloat dz;
		gfloat along;

		dx = pose->feet[0] - state->last[0];
		dz = pose->feet[2] - state->last[2];
		along = dx * f.forward[0] + dz * f.forward[2];
		if (fabsf(along) < 5.0f)
			state->wheel_turn += along / radius;
	}
	memcpy(state->last, pose->feet, sizeof(state->last));
	state->have_last = TRUE;

	/* the bed, its side and end boards */
	box(&f, 0.0f, bed, 0.0f, half_w, 0.06f, half_l, &plank);
	box(&f, -(half_w - 0.03f), bed + 0.3f, 0.0f, 0.03f, 0.25f, half_l, &wood);
	box(&f, half_w - 0.03f, bed + 0.3f, 0.0f, 0.03f, 0.25f, half_l, &wood);
	box(&f, 0.0f, bed + 0.3f, -(half_l - 0.03f), half_w, 0.25f, 0.03f, &wood);
	if (pose->size != LF_WAGON_SIZE_LARGE)
		box(&f, 0.0f, bed + 0.3f, half_l - 0.03f, half_w, 0.25f, 0.03f, &wood);

	/* axles and wheels: two on a cart, four on a wagon */
	for (i = 0; i < (two_wheels ? 1u : 2u); i++) {
		gfloat z;
		gfloat a[3];
		gfloat b[3];

		z = two_wheels ? -0.1f : (i == 0 ? -half_l * 0.62f : half_l * 0.55f);
		a[0] = -(half_w + 0.12f);
		b[0] = half_w + 0.12f;
		a[1] = b[1] = radius;
		a[2] = b[2] = z;
		tube(&f, a, b, 0.05f, 6, &iron);
		wheel(&f, -(half_w + 0.1f), z, radius, state->wheel_turn, &wood, &iron);
		wheel(&f, half_w + 0.1f, z, radius, state->wheel_turn, &wood, &iron);
		/* the bed rests on the axle */
		box(&f, 0.0f, (radius + bed) * 0.5f, z, half_w * 0.8f, (bed - radius) * 0.5f, 0.06f, &wood);
	}

	/* the tongue: it rises to the horse's collar, or rests on the ground */
	tongue_a[0] = 0.0f;
	tongue_a[1] = bed - 0.12f;
	tongue_a[2] = half_l;
	tongue_b[0] = 0.0f;
	tongue_b[1] = puller != NULL ? 0.7f : 0.12f;
	tongue_b[2] = half_l + TONGUE_LENGTH;
	tube(&f, tongue_a, tongue_b, 0.05f, 5, &wood);
	bar_a[0] = -0.5f;
	bar_b[0] = 0.5f;
	bar_a[1] = bar_b[1] = tongue_b[1];
	bar_a[2] = bar_b[2] = tongue_b[2];
	tube(&f, bar_a, bar_b, 0.035f, 5, &iron);
	if (puller == NULL) {
		/* a prop under the tongue's end: two short legs */
		gfloat leg_a[3] = { -0.18f, 0.0f, tongue_b[2] - 0.2f };
		gfloat leg_b[3] = { 0.0f, 0.12f, tongue_b[2] };
		gfloat leg_c[3] = { 0.18f, 0.0f, tongue_b[2] - 0.2f };

		tube(&f, leg_a, leg_b, 0.03f, 4, &wood);
		tube(&f, leg_c, leg_b, 0.03f, 4, &wood);
	}

	/* the driver's bench (not the caravan: its front is closed by the canvas) */
	if (pose->size != LF_WAGON_SIZE_LARGE) {
		box(&f, 0.0f, bed + 0.45f, half_l - 0.55f, half_w - 0.12f, 0.04f, 0.2f, &plank);
		box(&f, 0.0f, bed + 0.7f, half_l - 0.72f, half_w - 0.12f, 0.2f, 0.03f, &wood);
	}
	/* goods on a wagon's bed */
	if (pose->size == LF_WAGON_SIZE_MEDIUM) {
		box(&f, -0.35f, bed + 0.32f, -0.7f, 0.3f, 0.22f, 0.3f, &goods);
		box(&f, 0.4f, bed + 0.28f, -0.5f, 0.28f, 0.2f, 0.28f, &goods);
		box(&f, 0.0f, bed + 0.64f, -0.62f, 0.26f, 0.18f, 0.26f, &goods);
	}

	/* the caravan: hoops and an arched canvas roof */
	if (pose->size == LF_WAGON_SIZE_LARGE) {
		enum { HOOPS = 5, ARC = 10 };
		gfloat hoop_z[HOOPS];
		gfloat arc_r;
		gfloat base;
		guint h;
		guint s;

		arc_r = half_w - 0.05f;
		base = bed + 0.45f;
		for (h = 0; h < HOOPS; h++)
			hoop_z[h] = -half_l + 0.1f + (length - 0.2f) * (gfloat)h / (gfloat)(HOOPS - 1);
		for (h = 0; h < HOOPS; h++) {
			for (s = 0; s < ARC; s++) {
				gfloat a0[3];
				gfloat a1[3];
				gfloat t0;
				gfloat t1;

				t0 = (gfloat)s / (gfloat)ARC * (gfloat)G_PI;
				t1 = (gfloat)(s + 1) / (gfloat)ARC * (gfloat)G_PI;
				a0[0] = cosf(t0) * arc_r;
				a0[1] = base + sinf(t0) * (arc_r * 1.15f);
				a0[2] = hoop_z[h];
				a1[0] = cosf(t1) * arc_r;
				a1[1] = base + sinf(t1) * (arc_r * 1.15f);
				a1[2] = hoop_z[h];
				tube(&f, a0, a1, 0.03f, 4, &wood);
				if (h + 1 < HOOPS) {
					GrlVector3 p00;
					GrlVector3 p01;
					GrlVector3 p10;
					GrlVector3 p11;
					GrlColor c;

					frame_point(&f, a0[0], a0[1], hoop_z[h], &p00);
					frame_point(&f, a1[0], a1[1], hoop_z[h], &p01);
					frame_point(&f, a1[0], a1[1], hoop_z[h + 1], &p11);
					frame_point(&f, a0[0], a0[1], hoop_z[h + 1], &p10);
					c = shaded(&canvas, 0.72f + 0.28f * sinf((t0 + t1) * 0.5f));
					quad(&p00, &p01, &p11, &p10, &c);
				}
			}
		}
	}

	/* the rope harness: two traces from the singletree to the horse's collar */
	if (puller != NULL) {
		gfloat left[3];
		gfloat right[3];
		gfloat collar_left[3];
		gfloat collar_right[3];
		gfloat chord;
		guint k;

		lf_wagon_model_hitch_points(pose, left, right);
		/* the collar: the horse's shoulders, a little either side of its middle */
		for (k = 0; k < 3; k++) {
			collar_left[k] = puller[k] - f.right[k] * 0.4f;
			collar_right[k] = puller[k] + f.right[k] * 0.4f;
		}
		collar_left[1] = puller[1] + puller_height * 0.5f;
		collar_right[1] = puller[1] + puller_height * 0.5f;
		for (k = 0; k < 2; k++) {
			const gfloat *from;
			const gfloat *to;

			from = k == 0 ? left : right;
			to = k == 0 ? collar_left : collar_right;
			chord = sqrtf((to[0] - from[0]) * (to[0] - from[0]) + (to[1] - from[1]) * (to[1] - from[1]) +
			              (to[2] - from[2]) * (to[2] - from[2]));
			if (chord > 12.0f)
				continue;   /* too far: not hitched */
			/* a rope a little longer than the way across; a new horse, a jump
			 * of the horse or the wagon (a teleport, a follow catching up) or a
			 * length that no longer fits starts a fresh rope */
			if (state->trace[k] != NULL) {
				gfloat want;
				gfloat jump;

				want = chord * 1.03f + 0.15f;
				jump = fabsf(from[0] - state->anchor[k][0]) + fabsf(from[2] - state->anchor[k][2]) +
				       fabsf(to[0] - state->anchor[k][3]) + fabsf(to[2] - state->anchor[k][5]);
				if (jump > 2.0f || fabsf(lrg_rope_get_length(state->trace[k]) - want) > want * 0.35f)
					g_clear_object(&state->trace[k]);
			}
			if (state->trace[k] == NULL) {
				state->trace[k] = lrg_rope_new(10, chord * 1.03f + 0.15f);
				lrg_rope_set_iterations(state->trace[k], 24);
				lrg_rope_set_damping(state->trace[k], 0.02f);
			}
			memcpy(state->anchor[k], from, 3 * sizeof(gfloat));
			memcpy(state->anchor[k] + 3, to, 3 * sizeof(gfloat));
			lrg_rope_set_floor(state->trace[k], TRUE, pose->feet[1] + 0.05f);
			lrg_rope_set_anchors(state->trace[k], from, to);
			lrg_rope_step(state->trace[k], (gfloat)MIN(delta, 0.1));
			draw_trace(state->trace[k], 0.0f);
		}
	} else {
		/* unhitched: the ropes are coiled away */
		lf_wagon_state_clear(state);
	}
}
