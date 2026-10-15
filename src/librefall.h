/*
 * librefall.h - umbrella header for librefall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Include only this header from outside the library:
 *   #include <librefall.h>
 */

#ifndef LIBREFALL_H
#define LIBREFALL_H

#define LIBREFALL_INSIDE

#include "lf-version.h"
#include "lf-types.h"
#include "lf-error.h"
#include "lf-enums.h"

#include "util/lf-fs.h"
#include "hooks/lf-hook-event.h"
#include "hooks/lf-hook-bus.h"
#include "config/lf-config.h"
#include "config/lf-config-compiler.h"
#include "vfs/lf-install.h"
#include "vfs/lf-install-locator.h"
#include "vfs/lf-vfs.h"
#include "world/lf-coords.h"
#include "world/lf-transform.h"
#include "world/lf-climate.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-palette.h"
#include "formats/lf-indexed-image.h"
#include "formats/lf-texture-file.h"
#include "formats/lf-mesh.h"
#include "formats/lf-arch3d-file.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-map-coords.h"
#include "formats/lf-pak-file.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-woods-file.h"
#include "formats/lf-img-file.h"
#include "formats/lf-cif-rci-file.h"
#include "formats/lf-sky-file.h"
#include "formats/lf-snd-file.h"
#include "formats/lf-fnt-file.h"
#include "formats/lf-text-rsc.h"
#include "formats/lf-flats-file.h"

/* asset layer (depends on the format readers above) */
#include "assets/lf-assets.h"
#include "assets/lf-model-batch.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"
#include "world/lf-dungeon-builder.h"
#include "world/lf-interior-builder.h"
#include "world/lf-terrain-sampler.h"
#include "world/lf-terrain-tiles.h"
#include "world/lf-world-nature.h"
#include "world/lf-world-time.h"
#include "world/lf-streaming-plan.h"
#include "world/lf-overworld.h"
#include "game/lf-input.h"
#include "game/lf-camera-rig.h"
#include "game/lf-game.h"
#include "features/lf-feature.h"

/* mods (depend on the hooks, config, VFS and the libregnum scripting layer) */
#include "scripting/lf-script-api.h"
#include "mod/lf-mod-host.h"

#undef LIBREFALL_INSIDE

#endif /* LIBREFALL_H */
