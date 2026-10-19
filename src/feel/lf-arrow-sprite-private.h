/*
 * lf-arrow-sprite-private.h - librefall's own drawing of a stuck arrow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * G9 (U11.5).  An arrow in a wall or in a living foe is a 32 by 16
 * sprite made here, pixel by pixel (a brown shaft, a steel head, pale
 * fletching): no game art, nothing to ship.
 */

#ifndef LF_ARROW_SPRITE_PRIVATE_H
#define LF_ARROW_SPRITE_PRIVATE_H

#include <glib.h>
#include <graylib.h>

G_BEGIN_DECLS

/** The sprite's width in pixels. */
#define LF_ARROW_SPRITE_WIDTH  (32)
/** The sprite's height in pixels. */
#define LF_ARROW_SPRITE_HEIGHT (16)

/*
 * lf_arrow_sprite_pixels:
 * @out_pixels: LF_ARROW_SPRITE_WIDTH * LF_ARROW_SPRITE_HEIGHT * 4 bytes
 *   of R8G8B8A8, top row first
 *
 * Draws the sprite: the shaft runs from the lower left (the fletching)
 * to the upper right (the head), so an arrow seen end-on or from the
 * side reads as an arrow either way.
 */
G_GNUC_INTERNAL void
lf_arrow_sprite_pixels(guint8 *out_pixels);

/*
 * lf_arrow_sprite_new_texture:
 *
 * Returns: (transfer full) (nullable): the sprite as a point filtered
 *   texture (needs the render context)
 */
G_GNUC_INTERNAL GrlTexture *
lf_arrow_sprite_new_texture(void);

G_END_DECLS

#endif /* LF_ARROW_SPRITE_PRIVATE_H */
