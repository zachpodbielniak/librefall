/*
 * lf-world-packs.h - switches for the player's world packs
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M23 (U23.1), plus DREAM.  The packs already load through the M9
 * world-data and .dfmod layers.  These switches only require that the
 * player's files are present.  See docs/world/packs.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_WORLD_PACKS_H
#define LF_WORLD_PACKS_H

#include <glib.h>
#include "config/lf-config.h"
#include "worlddata/lf-world-data.h"

G_BEGIN_DECLS

/**
 * lf_world_packs_check:
 * @config: the configuration (the =world-pack= switches; =beautiful-cities=
 *   turns =world-pack.windmills= on)
 * @loose_dir: (nullable): the loose world-data directory that was
 *   resolved for the session, named in the error even when it is missing
 * @world_data: (nullable): the registry already filled by mounted packs
 * @error: return location for a #GError
 *
 * A switch that is off is not looked for.  A switch that is on requires
 * the pack's files, by the pack's published name, in @loose_dir (and one
 * directory under it), in the =dfmod= mod directories, or already
 * registered on @world_data.  =world-pack.dream= is the exception: it is
 * on by default, and a missing pack does not fail the session (the
 * bundle loader mounts it when the files are there, and leaves it
 * unmounted when the switch is off).  =beautiful-cities= also requires
 * the packs it is built on and refuses Visitable Crypts and Town
 * Graveyard Dungeons.  Nothing here reads a second copy of the files:
 * the loaders that already ran apply them.
 *
 * Returns: %TRUE when every switch that is on is satisfied
 */
gboolean
lf_world_packs_check(
	LfConfig     *config,
	const gchar  *loose_dir,
	LfWorldData  *world_data,
	GError      **error
);

G_END_DECLS

#endif /* LF_WORLD_PACKS_H */
