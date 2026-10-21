/*
 * lf-world-data-private.h - LfWorldDataBuilding internals
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Shared by the registry
 * (lf-world-data.c) and the JSON codec (lf-world-data-json.c).
 */

#ifndef LF_WORLD_DATA_PRIVATE_H
#define LF_WORLD_DATA_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the size of a building's automap patch (64 x 64) */
#define LF_WORLD_DATA_AUTOMAP_BYTES (LF_RMB_AUTOMAP_SIZE * LF_RMB_AUTOMAP_SIZE)

/* an automap patch byte that leaves the block's byte alone */
#define LF_WORLD_DATA_AUTOMAP_KEEP (30)

struct _LfWorldDataBuilding {
	gint        ref_count;
	LfRmbBlock *block;     /* one subrecord; building_data[0] holds the values */
	guint8     *automap;   /* LF_WORLD_DATA_AUTOMAP_BYTES or NULL */
};

/*
 * lf_world_data_building_new_private:
 * A building over @block (referenced; one subrecord, building data entry
 * 0 set) and a copy of @automap (NULL or LF_WORLD_DATA_AUTOMAP_BYTES).
 */
G_GNUC_INTERNAL LfWorldDataBuilding *
lf_world_data_building_new_private(
	LfRmbBlock   *block,
	const guint8 *automap
);

/*
 * lf_world_data_add_failure:
 * Keeps a file that failed to load in lf_world_data_get_failures(), as
 * "@owner: message" (the loose directories and the .dfmod bundles both
 * report through it).
 */
G_GNUC_INTERNAL void
lf_world_data_add_failure(
	LfWorldData  *self,
	const gchar  *owner,
	const GError *failure
);

G_END_DECLS

#endif /* LF_WORLD_DATA_PRIVATE_H */
