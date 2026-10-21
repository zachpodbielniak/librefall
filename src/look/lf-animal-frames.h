/*
 * lf-animal-frames.h - overlay the player's frames for the passive animals
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.3). look.animal-frames. Empty keeps the game's sprites. A
 * set path is the player's own files. Nothing is committed. See
 * docs/look/animal-frames.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_ANIMAL_FRAMES_H
#define LF_ANIMAL_FRAMES_H

#include <glib.h>

#include "lf-types.h"

G_BEGIN_DECLS

/**
 * lf_animal_frames_install:
 * @config: the configuration
 * @vfs: the virtual file system
 * @error: return location for a #GError
 *
 * An empty path does nothing. A set path must be a readable directory;
 * it is pushed as an overlay owned by "animal-frames", the same layer a
 * mounted bundle uses. A missing path, or a path that is not a
 * directory, is an error and names the path.
 *
 * Returns: %TRUE, or %FALSE with @error
 */
gboolean
lf_animal_frames_install(
	LfConfig *config,
	LfVfs    *vfs,
	GError  **error
);

/**
 * lf_animal_frames_names_animal:
 * @filename: a file name, any case
 * @animal: one of horse, dog, pig, cow, cat, camel, seagull
 *
 * A frame file is the animal's name, or that name, a dot and any
 * suffix. Camel and seagull are the animals whose classic records do
 * not animate; a pack may still carry frames for them.
 *
 * Returns: %TRUE when @filename belongs to @animal
 */
gboolean
lf_animal_frames_names_animal(
	const gchar *filename,
	const gchar *animal
);

G_END_DECLS

#endif /* LF_ANIMAL_FRAMES_H */
