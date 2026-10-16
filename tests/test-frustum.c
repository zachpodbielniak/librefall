/*
 * test-frustum.c - view frustum culling of map pixel boxes (headless)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LfFrustum (src/world/lf-frustum-private.h) decides which overworld
 * map pixels draw.  The matrices are built by hand in raylib's element
 * order (m0 .. m15, column-major): a perspective projection and views
 * at the origin, moved, and turned, with boxes in front of the eye,
 * behind it, beside it, beyond the far plane and around it.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>
#include "world/lf-frustum-private.h"

#define NEAR_CLIP (0.1f)
#define FAR_CLIP  (1000.0f)

/* a GL perspective projection (gluPerspective), 90 degrees, square */
static void
perspective(gfloat *p)
{
	gfloat f;

	f = 1.0f / tanf((gfloat)G_PI / 4.0f);
	memset(p, 0, 16 * sizeof(gfloat));
	p[0] = f;
	p[5] = f;
	p[10] = (FAR_CLIP + NEAR_CLIP) / (NEAR_CLIP - FAR_CLIP);
	p[11] = -1.0f;
	p[14] = 2.0f * FAR_CLIP * NEAR_CLIP / (NEAR_CLIP - FAR_CLIP);
}

/* the identity view: the eye at the origin looking down -Z */
static void
identity(gfloat *v)
{
	memset(v, 0, 16 * sizeof(gfloat));
	v[0] = 1.0f;
	v[5] = 1.0f;
	v[10] = 1.0f;
	v[15] = 1.0f;
}

static gboolean
visible(
	const LfFrustum *f,
	gfloat           x0,
	gfloat           y0,
	gfloat           z0,
	gfloat           x1,
	gfloat           y1,
	gfloat           z1
){
	gfloat min[3];
	gfloat max[3];

	min[0] = x0;
	min[1] = y0;
	min[2] = z0;
	max[0] = x1;
	max[1] = y1;
	max[2] = z1;
	return lf_frustum_test_box(f, min, max);
}

/* the eye at the origin looking down -Z */
static void
test_frustum_origin(void)
{
	LfFrustum f;
	gfloat v[16];
	gfloat p[16];

	identity(v);
	perspective(p);
	lf_frustum_init(&f, v, p);

	g_assert_true(visible(&f, -1, -1, -12, 1, 1, -8));            /* ahead */
	g_assert_false(visible(&f, -1, -1, 8, 1, 1, 12));             /* behind */
	g_assert_false(visible(&f, -100, -1, -12, -90, 1, -8));       /* far left */
	g_assert_false(visible(&f, 90, -1, -12, 100, 1, -8));         /* far right */
	g_assert_false(visible(&f, -1, 90, -12, 1, 100, -8));         /* far above */
	g_assert_false(visible(&f, -1, -1, -2100, 1, 1, -2000));      /* past the far plane */
	g_assert_true(visible(&f, -1, -1, -1, 1, 1, 1));              /* around the eye */
	g_assert_true(visible(&f, -500, -5, -500, 500, 5, 500));      /* a huge box */
	g_assert_true(visible(&f, 9, -1, -12, 11, 1, -8));            /* 45 degrees: on the edge */
	g_assert_true(visible(&f, -1, -1, -1000.5f, 1, 1, -999));     /* straddles the far plane */
}

/* the eye moved to (10, 0, 0): boxes are judged relative to it */
static void
test_frustum_moved(void)
{
	LfFrustum f;
	gfloat v[16];
	gfloat p[16];

	identity(v);
	v[12] = -10.0f;
	perspective(p);
	lf_frustum_init(&f, v, p);

	g_assert_true(visible(&f, 9, -1, -12, 11, 1, -8));
	g_assert_false(visible(&f, -21, -1, -12, -19, 1, -8));       /* left of the moved eye */
	g_assert_false(visible(&f, 9, -1, 8, 11, 1, 12));
}

/* the eye turned to look down +X (right +Z, up +Y) */
static void
test_frustum_turned(void)
{
	LfFrustum f;
	gfloat v[16];
	gfloat p[16];

	/* view rows: right (0, 0, 1), up (0, 1, 0), back (-1, 0, 0) */
	memset(v, 0, sizeof(v));
	v[8] = 1.0f;
	v[5] = 1.0f;
	v[2] = -1.0f;
	v[15] = 1.0f;
	perspective(p);
	lf_frustum_init(&f, v, p);

	g_assert_true(visible(&f, 8, -1, -1, 12, 1, 1));              /* ahead now */
	g_assert_false(visible(&f, -1, -1, -12, 1, 1, -8));           /* the old ahead: left */
	g_assert_false(visible(&f, -12, -1, -1, -8, 1, 1));           /* behind */
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, NULL);

	g_test_add_func("/frustum/origin", test_frustum_origin);
	g_test_add_func("/frustum/moved", test_frustum_moved);
	g_test_add_func("/frustum/turned", test_frustum_turned);

	return g_test_run();
}
