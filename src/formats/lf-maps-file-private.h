/*
 * lf-maps-file-private.h - the decoded region and location layout
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  lf-maps-file.c decodes MAPS.BSA
 * into these structs; the world-data replacement layer (src/worlddata/,
 * M9 U9.5) builds locations from Daggerfall Unity's world-data JSON and
 * appends a mod's new locations to a region.  Everything else reads
 * them through the getters of lf-maps-file.h.
 *
 * Ownership inside a location: summary.name points at name,
 * exterior_header.location_name at exterior_name,
 * dungeon_header.location_name at dungeon_name and every
 * dungeon_blocks[i].block_name at dungeon_block_names[i].
 */

#ifndef LF_MAPS_FILE_PRIVATE_H
#define LF_MAPS_FILE_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

struct _LfRegion {
	gint               ref_count;
	guint              index;
	guint              n_locations;
	LfLocationSummary *locations;
	gchar            **names;   /* owned; locations[i].name points here */
};

struct _LfLocation {
	gint                    ref_count;
	guint                   region_index;
	guint                   location_index;
	gchar                  *name;

	LfLocationSummary       summary;           /* .name -> name */

	/* MAPPITEM */
	LfLocationRecordHeader  exterior_header;   /* .location_name -> exterior_name */
	gchar                  *exterior_name;
	LfLocationDoor         *doors;
	guint                   n_doors;
	LfLocationBuilding     *buildings;
	guint                   n_buildings;
	gchar                  *another_name;
	gint32                  exterior_map_id;
	guint32                 exterior_location_id;
	guint8                  width;
	guint8                  height;
	guint8                  letter1;
	guint8                  port_town;
	guint8                  block_index[LF_LOCATION_MAX_BLOCKS];
	guint8                  block_number[LF_LOCATION_MAX_BLOCKS];
	guint8                  block_character[LF_LOCATION_MAX_BLOCKS];
	gchar                 **block_names;       /* width * height, NULL-terminated */

	/* MAPDITEM */
	gboolean                has_dungeon;
	LfLocationRecordHeader  dungeon_header;    /* .location_name -> dungeon_name */
	gchar                  *dungeon_name;
	LfDungeonBlock         *dungeon_blocks;
	guint                   n_dungeon_blocks;
	gchar                 **dungeon_block_names;
	gboolean                layout_replaced;   /* by the maps file's layout func */

	/* CLIMATE.PAK / POLITIC.PAK, -1 when not loaded */
	gint                    climate;
	gint                    politic;
};

/*
 * lf_region_new_private:
 * A region @index with @n_locations zeroed summaries and NULL names
 * (reference count 1).
 */
G_GNUC_INTERNAL LfRegion *
lf_region_new_private(
	guint index,
	guint n_locations
);

/* an empty location (reference count 1, climate and politic -1) */
G_GNUC_INTERNAL LfLocation *
lf_location_new_private(void);

/* a deep copy of @src (reference count 1), every inner pointer re-aimed */
G_GNUC_INTERNAL LfLocation *
lf_location_copy(LfLocation *src);

/* re-aims the inner pointers listed above at the location's own strings */
G_GNUC_INTERNAL void
lf_location_fix_pointers(LfLocation *self);

G_END_DECLS

#endif /* LF_MAPS_FILE_PRIVATE_H */
