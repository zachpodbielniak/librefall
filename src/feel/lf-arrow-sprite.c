/*
 * lf-arrow-sprite.c - librefall's own drawing of a stuck arrow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9.  See lf-arrow-sprite-private.h.
 */

#include "librefall.h"
#include "feel/lf-arrow-sprite-private.h"

#include <string.h>

/* one pixel */
static void
put(
	guint8 *pixels,
	gint    x,
	gint    y,
	guint8  r,
	guint8  g,
	guint8  b
){
	guint8 *p;

	if (x < 0 || y < 0 || x >= LF_ARROW_SPRITE_WIDTH || y >= LF_ARROW_SPRITE_HEIGHT)
		return;
	p = pixels + ((gsize)y * LF_ARROW_SPRITE_WIDTH + (gsize)x) * 4;
	p[0] = r;
	p[1] = g;
	p[2] = b;
	p[3] = 255;
}

void
lf_arrow_sprite_pixels(guint8 *out_pixels)
{
	gint i;

	g_return_if_fail(out_pixels != NULL);

	memset(out_pixels, 0, (gsize)LF_ARROW_SPRITE_WIDTH * LF_ARROW_SPRITE_HEIGHT * 4);

	/* --- the shaft: a line of 2 pixels' thickness, from (3, 12) up to
	 * (27, 4), brown with a lighter edge --- */
	for (i = 0; i <= 24; i++) {
		gint x;
		gint y;

		x = 3 + i;
		y = 12 - (i * 8) / 24;
		put(out_pixels, x, y, 120, 82, 44);
		put(out_pixels, x, y + 1, 90, 60, 30);
	}

	/* --- the head: a steel wedge at the top right --- */
	for (i = 0; i < 5; i++) {
		gint x;
		gint y;
		gint k;

		x = 26 + i;
		y = 4 - (i * 8) / 24;
		for (k = -(4 - i) / 2; k <= (4 - i) / 2; k++)
			put(out_pixels, x, y + k, 190 - 10 * i, 192 - 10 * i, 200 - 10 * i);
	}

	/* --- the fletching: three pale vanes at the lower left, swept back --- */
	for (i = 0; i < 4; i++) {
		put(out_pixels, 2 + i, 12 - i / 2 - 2 - i / 2, 226, 220, 204);
		put(out_pixels, 2 + i, 13 + (i + 1) / 2 + 1, 226, 220, 204);
		put(out_pixels, 1 + i, 13 - (i * 8) / 24, 210, 204, 188);
	}
}

GrlTexture *
lf_arrow_sprite_new_texture(void)
{
	guint8 pixels[LF_ARROW_SPRITE_WIDTH * LF_ARROW_SPRITE_HEIGHT * 4];
	g_autoptr(GrlImage) image = NULL;
	GrlTexture *texture;

	lf_arrow_sprite_pixels(pixels);
	image = grl_image_new_from_pixels(LF_ARROW_SPRITE_WIDTH, LF_ARROW_SPRITE_HEIGHT,
	                                  GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, pixels);
	if (image == NULL)
		return NULL;
	texture = grl_texture_new_from_image(image);
	if (texture != NULL)
		grl_texture_set_filter(texture, GRL_TEXTURE_FILTER_POINT);
	return texture;
}
