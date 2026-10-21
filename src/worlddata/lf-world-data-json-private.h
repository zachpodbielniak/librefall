/*
 * lf-world-data-json-private.h - Daggerfall Unity world-data JSON codec
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected (JsonNode stays out of the GIR).
 *
 * Reads and writes the four shapes Daggerfall Unity's World Data Editor
 * writes with FullSerializer (DFBlock for RMB and RDB blocks, DFLocation
 * for locations, BuildingReplacementData for one building of an RMB
 * block): public fields only, enums by name, the RMB ground arrays
 * flattened y-outer x-inner.  YAML files are read through yaml-glib into
 * the same JsonNode tree, so every reader below serves both formats.
 * See docs/formats/world-data.org.
 */

#ifndef LF_WORLD_DATA_JSON_PRIVATE_H
#define LF_WORLD_DATA_JSON_PRIVATE_H

#include "librefall.h"

#include <json-glib/json-glib.h>

G_BEGIN_DECLS

/*
 * lf_wd_json_parse:
 * Parses @text (@length bytes, -1 for NUL-terminated) as @format into a
 * JSON tree.  @what names the source in error messages.  Malformed text
 * is LF_ERROR_INVALID_DATA.
 */
G_GNUC_INTERNAL JsonNode *
lf_wd_json_parse(
	const gchar        *text,
	gssize              length,
	LfWorldDataFormat   format,
	const gchar        *what,
	GError            **error
);

/*
 * lf_wd_json_repair:
 * The lenient pass lf_wd_json_parse() runs on JSON that json-glib
 * rejects: what Daggerfall Unity's FullSerializer (fsJsonParser) also
 * accepts.  Its object and array loops take the separating comma as
 * optional and allow one before the closing bracket, and its SkipSpace()
 * skips // and slash-star comments.  So the pass inserts a comma where a
 * member or element follows a complete one without it, drops a comma
 * directly before } or ], and blanks comments (newlines kept, so a later
 * parse error still names the right line).  Strings are copied verbatim;
 * nothing else is touched, so a text that is still not JSON stays
 * unparseable.  Bounded: one pass over the text, nesting at most
 * LF_WD_JSON_REPAIR_MAX_DEPTH (deeper text is returned unrepaired).
 * Returns the repaired text (NULL when nothing was changed) and the
 * number of commas inserted, commas dropped and comments blanked.
 */
#define LF_WD_JSON_REPAIR_MAX_DEPTH (256)

G_GNUC_INTERNAL gchar *
lf_wd_json_repair(
	const gchar *text,
	gsize        length,
	guint       *out_inserted,
	guint       *out_dropped,
	guint       *out_comments
);

/* @node as @format text (indented); NULL only on a YAML emitter error */
G_GNUC_INTERNAL gchar *
lf_wd_json_print(
	JsonNode           *node,
	LfWorldDataFormat   format,
	GError            **error
);

/* a block as DFBlock JSON; @index is written as the block's Index */
G_GNUC_INTERNAL JsonNode *
lf_wd_rmb_to_json(
	LfRmbBlock *block,
	gint        index
);

G_GNUC_INTERNAL JsonNode *
lf_wd_rdb_to_json(
	LfRdbBlock *block,
	gint        index
);

/* a location as DFLocation JSON */
G_GNUC_INTERNAL JsonNode *
lf_wd_location_to_json(LfLocation *location);

/* building @record of @block as BuildingReplacementData JSON, or NULL */
G_GNUC_INTERNAL JsonNode *
lf_wd_building_to_json(
	LfRmbBlock *block,
	guint       record
);

/*
 * lf_wd_block_type_of:
 * LF_BLOCK_TYPE_RMB or _RDB from a DFBlock tree's "Type" (by name or
 * number), else from @name's extension; LF_BLOCK_TYPE_UNKNOWN otherwise.
 */
G_GNUC_INTERNAL LfBlockType
lf_wd_block_type_of(
	JsonNode    *node,
	const gchar *name
);

/*
 * lf_wd_rmb_from_json / lf_wd_rdb_from_json:
 * A block named @name from a DFBlock tree.  Wrong types, out-of-range
 * values and arrays of the wrong size are LF_ERROR_INVALID_DATA naming
 * @what and the member's path.
 */
G_GNUC_INTERNAL LfRmbBlock *
lf_wd_rmb_from_json(
	JsonNode     *node,
	const gchar  *name,
	const gchar  *what,
	GError      **error
);

G_GNUC_INTERNAL LfRdbBlock *
lf_wd_rdb_from_json(
	JsonNode     *node,
	const gchar  *name,
	const gchar  *what,
	GError      **error
);

/*
 * lf_wd_location_from_json:
 * A location of region @region from a DFLocation tree; its location
 * index is the tree's LocationIndex until the registry places it.
 */
G_GNUC_INTERNAL LfLocation *
lf_wd_location_from_json(
	JsonNode     *node,
	guint         region,
	const gchar  *what,
	GError      **error
);

/* a building replacement from a BuildingReplacementData tree */
G_GNUC_INTERNAL LfWorldDataBuilding *
lf_wd_building_from_json(
	JsonNode     *node,
	const gchar  *what,
	GError      **error
);

/*
 * lf_wd_stations_from_json:
 * Gaps (G10): a `stations-NAME` file: {"Stations": [{"Station": id,
 * "Block": "NAME.RMB" (optional), "Record": n (optional, -1 any),
 * "Location": name (optional), "Position": [x, y, z]}]}.  Returns the
 * records (LfWorldDataStation) or NULL with LF_ERROR_INVALID_DATA.
 */
G_GNUC_INTERNAL GPtrArray *
lf_wd_stations_from_json(
	JsonNode     *node,
	const gchar  *what,
	GError      **error
);

G_END_DECLS

#endif /* LF_WORLD_DATA_JSON_PRIVATE_H */
