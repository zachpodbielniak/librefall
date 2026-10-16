/*
 * lf-travel-map.h - the travel map's geometry, location dots and search
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane travel (U8.1).  The rules of Daggerfall Unity's
 * DaggerfallTravelMapWindow without its drawing (MIT License, Copyright
 * (C) 2009-2023 Daggerfall Workshop).  See docs/travel/travel-map.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TRAVEL_MAP_H
#define LF_TRAVEL_MAP_H

#include <glib-object.h>

#include "lf-types.h"
#include "formats/lf-maps-file.h"
#include "rules/lf-tables.h"
#include "vfs/lf-vfs.h"
#include "travel/lf-travel.h"

G_BEGIN_DECLS

/**
 * LF_TRAVEL_MAP_OVERVIEW_IMG:
 *
 * The overview of the Iliac Bay (the travel map's background).
 */
#define LF_TRAVEL_MAP_OVERVIEW_IMG "TRAV0I00.IMG"

/**
 * LF_TRAVEL_MAP_PICKER_IMG:
 *
 * The overview's region picker: each pixel holds region + 128.
 */
#define LF_TRAVEL_MAP_PICKER_IMG "TRAV0I01.IMG"

/**
 * LF_TRAVEL_MAP_PALETTE:
 *
 * The palette of the region maps and of the location dots.
 */
#define LF_TRAVEL_MAP_PALETTE "FMAP_PAL.COL"

/**
 * LF_TRAVEL_MAP_REGION_X:
 *
 * Left of the region map panel on the 320 x 200 screen.
 */
#define LF_TRAVEL_MAP_REGION_X (0)

/**
 * LF_TRAVEL_MAP_REGION_Y:
 *
 * Top of the region map panel (DFU regionPanelOffset).
 */
#define LF_TRAVEL_MAP_REGION_Y (12)

/**
 * LF_TRAVEL_MAP_REGION_W:
 *
 * Width of the region map panel.
 */
#define LF_TRAVEL_MAP_REGION_W (320)

/**
 * LF_TRAVEL_MAP_REGION_H:
 *
 * Height of the region map panel.
 */
#define LF_TRAVEL_MAP_REGION_H (160)

/**
 * LF_TRAVEL_MAP_DOT_KINDS:
 *
 * Location kinds with a dot colour (GetPixelColorIndex's 14 entries).
 */
#define LF_TRAVEL_MAP_DOT_KINDS (14)

/**
 * LfTravelMapFilter:
 * @LF_TRAVEL_MAP_FILTER_NONE: show everything
 * @LF_TRAVEL_MAP_FILTER_DUNGEONS: hide dungeons, graveyards and covens
 * @LF_TRAVEL_MAP_FILTER_HOMES: hide farms and homes
 * @LF_TRAVEL_MAP_FILTER_TEMPLES: hide temples and cults
 * @LF_TRAVEL_MAP_FILTER_TOWNS: hide taverns and towns
 *
 * The travel map's four filter buttons (each hides a group of dots).
 */
typedef enum {
	LF_TRAVEL_MAP_FILTER_NONE = 0,
	LF_TRAVEL_MAP_FILTER_DUNGEONS = 1 << 0,
	LF_TRAVEL_MAP_FILTER_HOMES = 1 << 1,
	LF_TRAVEL_MAP_FILTER_TEMPLES = 1 << 2,
	LF_TRAVEL_MAP_FILTER_TOWNS = 1 << 3
} LfTravelMapFilter;

GType
lf_travel_map_filter_get_type(void) G_GNUC_CONST;
#define LF_TYPE_TRAVEL_MAP_FILTER (lf_travel_map_filter_get_type())

/**
 * LfTravelMapDot:
 * @panel_x: X in the region panel (0 .. 319)
 * @panel_y: Y in the region panel (0 .. 159)
 * @map_x: the location's map pixel X
 * @map_y: the location's map pixel Y
 * @location_index: the location's index in its region
 * @location_type: its #LfLocationType
 * @kind: its dot kind (0 .. %LF_TRAVEL_MAP_DOT_KINDS - 1)
 *
 * One location dot of a region map.  Plain value type.
 */
typedef struct {
	gint           panel_x;
	gint           panel_y;
	gint           map_x;
	gint           map_y;
	guint          location_index;
	LfLocationType location_type;
	gint           kind;
} LfTravelMapDot;

#define LF_TYPE_TRAVEL_MAP (lf_travel_map_get_type())

G_DECLARE_FINAL_TYPE(LfTravelMap, lf_travel_map, LF, TRAVEL_MAP, GObject)

/**
 * LfTravelMap:
 *
 * The travel map's rules: which region image(s) show a region
 * (GetRegionMapNames), where they lie on the world map
 * (data/tables/travel-map.yaml), the region under a point of the
 * overview (the TRAV0I01.IMG picker), the location dots of a region
 * map with the filters and the discovered locations of #LfTravel, the
 * location under a point, panel and map pixel conversions and the
 * location search.  GPU-free: the travel map window draws it.
 */

/**
 * lf_travel_map_new:
 * @maps: MAPS.BSA (with POLITIC.PAK attached for the region borders)
 * @tables: (nullable): tables holding "travel-map", %NULL for the
 *   built-in ones
 *
 * Returns: (transfer full): the travel map
 */
LfTravelMap *
lf_travel_map_new(
	LfMapsFile *maps,
	LfTables   *tables
);

/**
 * lf_travel_map_load_art:
 * @self: an #LfTravelMap
 * @vfs: the VFS with ARENA2
 * @error: return location for a #GError
 *
 * Reads the region picker (%LF_TRAVEL_MAP_PICKER_IMG) and the dot
 * palette (%LF_TRAVEL_MAP_PALETTE).  Without the picker no region can
 * be picked from the overview (lf_travel_map_region_at() returns -1);
 * without the palette the dots use Daggerfall Unity's documented
 * colours.
 *
 * Returns: %TRUE when both were read
 */
gboolean
lf_travel_map_load_art(
	LfTravelMap  *self,
	LfVfs        *vfs,
	GError      **error
);

/**
 * lf_travel_map_set_picker:
 * @self: an #LfTravelMap
 * @width: picker width
 * @height: picker height
 * @pixels: (array length=n_pixels): row-major picker indices
 * @n_pixels: @width x @height
 *
 * Sets the region picker directly (tests, mods).
 */
void
lf_travel_map_set_picker(
	LfTravelMap  *self,
	guint         width,
	guint         height,
	const guint8 *pixels,
	gsize         n_pixels
);

/**
 * lf_travel_map_get_maps:
 * @self: an #LfTravelMap
 *
 * Returns: (transfer none): MAPS.BSA
 */
LfMapsFile *
lf_travel_map_get_maps(LfTravelMap *self);

/**
 * lf_travel_map_region_at:
 * @self: an #LfTravelMap
 * @x: X on the 320 x 200 overview
 * @y: Y on the overview
 *
 * UpdateMouseOverRegion: the picker's index - 128.
 *
 * Returns: the region, or -1 for the sea, the frame or no picker
 */
gint
lf_travel_map_region_at(
	LfTravelMap *self,
	gint         x,
	gint         y
);

/**
 * lf_travel_map_get_region_map_names:
 * @region: a region index
 *
 * GetRegionMapNames: FMAPAI00/FMAPBI00 for region 0, FMAPAI01 ..
 * FMAPDI01 for 1, FMAPAI16 .. FMAPDI16 for 16, else FMAP0Inn.IMG.
 *
 * Returns: (transfer full) (array zero-terminated=1): the names
 */
gchar **
lf_travel_map_get_region_map_names(guint region);

/**
 * lf_travel_map_get_map_count:
 * @self: an #LfTravelMap
 * @region: a region index
 *
 * Returns: how many map images of @region the table places (0: the
 *   region cannot be opened)
 */
guint
lf_travel_map_get_map_count(
	LfTravelMap *self,
	guint        region
);

/**
 * lf_travel_map_get_map_origin:
 * @self: an #LfTravelMap
 * @region: a region index
 * @map_index: which of its images
 * @out_x: (out) (optional): map pixel X of the image's top-left
 * @out_y: (out) (optional): map pixel Y
 * @out_scale: (out) (optional): panel pixels per map pixel
 *
 * Returns: %FALSE when the table has no such image
 */
gboolean
lf_travel_map_get_map_origin(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint        *out_x,
	gint        *out_y,
	gint        *out_scale
);

/**
 * lf_travel_map_next_map:
 * @self: an #LfTravelMap
 * @region: a region index
 * @map_index: the current image
 * @vertical: the vertical arrow (%FALSE: the horizontal one)
 *
 * ArrowButtonClickHandler: left/right toggles odd and even images,
 * up/down moves two images.
 *
 * Returns: the image the arrow leads to (@map_index without one)
 */
guint
lf_travel_map_next_map(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gboolean     vertical
);

/**
 * lf_travel_map_pixel_to_panel:
 * @self: an #LfTravelMap
 * @region: a region index
 * @map_index: which of its images
 * @map_x: map pixel X
 * @map_y: map pixel Y
 * @out_x: (out): panel X
 * @out_y: (out): panel Y
 *
 * Returns: %TRUE when the pixel lies inside the panel
 */
gboolean
lf_travel_map_pixel_to_panel(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint         map_x,
	gint         map_y,
	gint        *out_x,
	gint        *out_y
);

/**
 * lf_travel_map_panel_to_pixel:
 * @self: an #LfTravelMap
 * @region: a region index
 * @map_index: which of its images
 * @panel_x: panel X
 * @panel_y: panel Y
 * @out_x: (out): map pixel X
 * @out_y: (out): map pixel Y
 *
 * GetCoordinates without the zoom.
 *
 * Returns: %FALSE for an unknown image
 */
gboolean
lf_travel_map_panel_to_pixel(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint         panel_x,
	gint         panel_y,
	gint        *out_x,
	gint        *out_y
);

/**
 * lf_travel_map_get_dot_kind:
 * @location_type: a location type
 * @filters: the active filters
 *
 * GetPixelColorIndex: dungeons 0-4 (labyrinth, keep, ruin, graveyard,
 * coven), homes 5-7 (farm, wealthy, poor), temples 8-9 (temple, cult),
 * towns 10-13 (tavern, city, hamlet, village); the player's ships have
 * no dot.
 *
 * Returns: the kind, or -1 for no dot (filtered out or unknown)
 */
gint
lf_travel_map_get_dot_kind(
	LfLocationType    location_type,
	LfTravelMapFilter filters
);

/**
 * lf_travel_map_get_dot_color:
 * @self: an #LfTravelMap
 * @kind: a dot kind
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the colour
 *
 * The FMAP_PAL.COL colour of the kind (or the fallback).
 */
void
lf_travel_map_get_dot_color(
	LfTravelMap *self,
	gint         kind,
	guint8      *out_rgb
);

/**
 * lf_travel_map_get_identify_color:
 * @self: an #LfTravelMap
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the colour of
 *   the flashing region and crosshair
 */
void
lf_travel_map_get_identify_color(
	LfTravelMap *self,
	guint8      *out_rgb
);

/**
 * lf_travel_map_list_dots:
 * @self: an #LfTravelMap
 * @travel: (nullable): discovered locations; %NULL shows every one
 * @region: a region index
 * @map_index: which of its images
 * @filters: the active filters
 *
 * UpdateMapLocationDotsTexture: the region's discovered locations that
 * pass the filters, whose pixel belongs to the region (POLITIC.PAK,
 * when attached) and lies inside the panel.
 *
 * Returns: (transfer full) (element-type LfTravelMapDot): the dots
 */
GArray *
lf_travel_map_list_dots(
	LfTravelMap       *self,
	LfTravel          *travel,
	guint              region,
	guint              map_index,
	LfTravelMapFilter  filters
);

/**
 * lf_travel_map_location_at:
 * @self: an #LfTravelMap
 * @travel: (nullable): discovered locations
 * @region: a region index
 * @map_index: which of its images
 * @panel_x: panel X
 * @panel_y: panel Y
 * @filters: the active filters
 * @out_dot: (out caller-allocates) (optional): the location's dot
 *
 * UpdateMouseOverLocation, forgiving: the dot nearest to the point
 * within two panel pixels.
 *
 * Returns: %TRUE when a location is there
 */
gboolean
lf_travel_map_location_at(
	LfTravelMap       *self,
	LfTravel          *travel,
	guint              region,
	guint              map_index,
	gint               panel_x,
	gint               panel_y,
	LfTravelMapFilter  filters,
	LfTravelMapDot    *out_dot
);

/**
 * lf_travel_map_find:
 * @self: an #LfTravelMap
 * @travel: (nullable): discovered locations (others are not found)
 * @region: a region index
 * @name: what the player typed
 *
 * FindLocation, without DFU's fuzzy distance library: an exact name
 * (any case) wins alone; otherwise the names starting with @name, then
 * those containing it, then those within an edit distance of two, in
 * name order.
 *
 * Returns: (transfer full) (element-type guint): location indices of
 *   @region, empty when nothing matches
 */
GArray *
lf_travel_map_find(
	LfTravelMap *self,
	LfTravel    *travel,
	guint        region,
	const gchar *name
);

/**
 * lf_travel_map_get_region_of_pixel:
 * @self: an #LfTravelMap
 * @map_x: map pixel X
 * @map_y: map pixel Y
 *
 * GetPlayerRegion's politic lookup.
 *
 * Returns: the region, or -1 (water, no POLITIC.PAK)
 */
gint
lf_travel_map_get_region_of_pixel(
	LfTravelMap *self,
	gint         map_x,
	gint         map_y
);

G_END_DECLS

#endif /* LF_TRAVEL_MAP_H */
