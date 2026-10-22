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
#include "assets/lf-asset-store.h"

G_BEGIN_DECLS

/**
 * LF_ANIMAL_FRAMES_ASSET_PACK:
 *
 * The asset pack (data/tables/asset-packs.yaml) overlaid when
 * look.animal-frames is empty and it is installed.
 */
#define LF_ANIMAL_FRAMES_ASSET_PACK "reanimated-animals"

/**
 * lf_animal_frames_install:
 * @config: the configuration
 * @vfs: the virtual file system
 * @error: return location for a #GError
 *
 * An empty path keeps the game's sprites, unless the
 * %LF_ANIMAL_FRAMES_ASSET_PACK asset pack is installed.  A pack holding
 * a .dfmod bundle needs nothing here: the bundle loader mounts it with
 * every installed pack (lf_dfmod_library_configure()) and its
 * `Textures/201_<record>-<frame>` frames replace the animals'.  A loose
 * pack has the directory lf_animal_frames_find_in_pack() names overlaid
 * (neither found: a message, and the game's sprites).  A set path must
 * be a readable directory; it is pushed as an overlay owned by
 * "animal-frames" on top of the mounted bundles, so its frames win
 * (a path naming a `Textures` directory itself pushes its parent).  A
 * missing path, or a path that is not a directory, is an error and
 * names the path.  How many frames an animal runs through is
 * lf_assets_get_flat_frame_count()'s: the replacement set's count.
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
 * lf_animal_frames_find_in_pack:
 * @store: the installed asset packs
 *
 * The overlay root inside the installed %LF_ANIMAL_FRAMES_ASSET_PACK
 * pack: the parent of its first `Textures` directory (any case; the
 * Daggerfall Unity loose layout the overlay resolves), else the first
 * directory holding a frame file named for an animal
 * (lf_animal_frames_names_animal()).  Searched as by
 * lf_asset_store_find_dirs_named().
 *
 * Returns: (transfer full) (nullable): the directory, or %NULL when the
 *   pack is not installed or holds neither
 */
gchar *
lf_animal_frames_find_in_pack(LfAssetStore *store);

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
