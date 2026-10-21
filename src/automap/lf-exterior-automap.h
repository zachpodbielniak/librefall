/*
 * lf-exterior-automap.h - the 2D block layout of a town for the exterior automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M8 lane (automap, U8.3), porting Daggerfall Unity's ExteriorAutomap
 * (MIT, Assets/Scripts/Game/ExteriorAutomap.cs): every RMB block of
 * the location contributes its 64 x 64 automap bytes (one building type
 * per pixel) coloured by building class (temples and guilds, shops,
 * taverns, houses), building name plates at the buildings' positions,
 * and the player's marker.  Names come through #LfAutomapNameProvider
 * (the building directory arrives with M6).  GPU-free.  See
 * docs/automap/exterior.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_EXTERIOR_AUTOMAP_H
#define LF_EXTERIOR_AUTOMAP_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "world/lf-climate.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-maps-file.h"
#include "world/lf-scene-object.h"

G_BEGIN_DECLS

/**
 * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS:
 *
 * Layout pixels per RMB block side (DFU `blockSizeWidth`; the block's
 * automap image is this many pixels square).
 */
#define LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS (64)

/**
 * LfExteriorAutomapBuilding:
 * @key: block column and row in the location grid and subrecord index
 *   (@door_index 0)
 * @building_type: the stored building type (an #LfBuildingType value)
 * @x: name plate anchor, layout pixels from the left
 * @y: name plate anchor, layout pixels from the top (north up)
 * @name_seed: MAPS.BSA / FLD name seed
 * @faction_id: faction of the building
 * @quality: shop quality
 * @model_id: the building's exterior model, 0 when it has none
 *
 * One building of the layout (DFU `RMBLayout.BuildingSummary` as the
 * exterior automap uses it).  Plain value type.
 */
typedef struct {
	LfBuildingKey key;
	gint          building_type;
	gfloat        x;
	gfloat        y;
	guint16       name_seed;
	guint16       faction_id;
	guint8        quality;
	guint32       model_id;
} LfExteriorAutomapBuilding;

GType lf_exterior_automap_building_get_type(void) G_GNUC_CONST;
#define LF_TYPE_EXTERIOR_AUTOMAP_BUILDING (lf_exterior_automap_building_get_type())

/**
 * lf_exterior_automap_building_copy:
 * @self: a building
 *
 * Returns: (transfer full): a copy
 */
LfExteriorAutomapBuilding *
lf_exterior_automap_building_copy(const LfExteriorAutomapBuilding *self);

/**
 * lf_exterior_automap_building_free:
 * @self: (nullable): a building from lf_exterior_automap_building_copy()
 */
void
lf_exterior_automap_building_free(LfExteriorAutomapBuilding *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfExteriorAutomapBuilding, lf_exterior_automap_building_free)

/**
 * lf_exterior_automap_type_color:
 * @value: one automap byte (building type + 1; 0 empty)
 * @show_all: also colour ships and special buildings (DFU `showAll`)
 * @out_rgba: (out caller-allocates) (array fixed-size=4): the colour
 *
 * DFU CreateExteriorLayoutTexture's palette: temples and guild halls
 * (69, 125, 195), shops (190, 85, 24), taverns (85, 117, 48), houses and
 * other buildings (69, 60, 40); 0 (and ground flats, 0xfb) transparent;
 * any other byte magenta-ish (255, 0, byte) so unknown data shows.
 *
 * Returns: %TRUE when the pixel is opaque
 */
gboolean
lf_exterior_automap_type_color(
	guint8    value,
	gboolean  show_all,
	guint8   *out_rgba
);

/**
 * lf_exterior_automap_type_name:
 * @building_type: an #LfBuildingType value
 *
 * English display names (DFU's exteriorAutomapBuildingType* texts:
 * "Alchemist", "Tavern", "Guild Hall", ...); houses are "Residence".
 *
 * Returns: (transfer none): the name
 */
const gchar *
lf_exterior_automap_type_name(gint building_type);

/**
 * lf_exterior_automap_is_residence:
 * @building_type: an #LfBuildingType value
 *
 * DFU RMBLayout.IsResidence: house types 1 to 4.
 *
 * Returns: %TRUE for a residence
 */
gboolean
lf_exterior_automap_is_residence(gint building_type);

#define LF_TYPE_EXTERIOR_AUTOMAP (lf_exterior_automap_get_type())

G_DECLARE_FINAL_TYPE(LfExteriorAutomap, lf_exterior_automap, LF, EXTERIOR_AUTOMAP, GObject)

#define LF_TYPE_AUTOMAP_NAME_PROVIDER (lf_automap_name_provider_get_type())

G_DECLARE_INTERFACE(LfAutomapNameProvider, lf_automap_name_provider, LF, AUTOMAP_NAME_PROVIDER,
                    GObject)

/**
 * LfAutomapNameProviderInterface:
 * @g_iface: the parent interface
 * @get_building_name: the name plate of a building, %NULL for none (an
 *   undiscovered building, a residence); newly allocated
 *
 * Supplies building names to the exterior automap.  The building
 * directory (M6) implements it with discovered buildings, quest places
 * and user names (DFU CreateBuildingNameplates); without a provider the
 * automap labels every building that is not a residence with its type
 * name.
 */
struct _LfAutomapNameProviderInterface {
	GTypeInterface g_iface;

	gchar * (*get_building_name) (LfAutomapNameProvider           *self,
	                              LfExteriorAutomap               *automap,
	                              const LfExteriorAutomapBuilding *building);
};

/**
 * lf_automap_name_provider_get_building_name:
 * @self: an #LfAutomapNameProvider
 * @automap: the layout asking
 * @building: the building
 *
 * Returns: (transfer full) (nullable): the name plate, %NULL for none
 */
gchar *
lf_automap_name_provider_get_building_name(
	LfAutomapNameProvider           *self,
	LfExteriorAutomap               *automap,
	const LfExteriorAutomapBuilding *building
);

/**
 * LfExteriorAutomap:
 *
 * The town layout of one location: a grid of RMB blocks, block (x, y)
 * drawn with north up, block row 0 at the bottom (DFU layout).  Layout
 * pixel (0, 0) is the north-west corner; the layout is
 * width * %LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS by height *
 * %LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS pixels, one pixel per 1.6 m.
 */

/**
 * lf_exterior_automap_new:
 * @location_name: (nullable): shown in the window's caption
 * @width: blocks across (1 .. 8 for classic data, any > 0 accepted)
 * @height: blocks down
 *
 * Returns: (transfer full): an empty layout (no blocks set)
 */
LfExteriorAutomap *
lf_exterior_automap_new(
	const gchar *location_name,
	guint        width,
	guint        height
);

/**
 * lf_exterior_automap_new_for_location:
 * @blocks: BLOCKS.BSA
 * @location: a location with an exterior
 * @error: return location for a #GError
 *
 * Reads every exterior block of @location (names resolved as the
 * location builder does).
 *
 * Returns: (transfer full) (nullable): the layout, or %NULL with
 *   %LF_ERROR_NOT_FOUND (no exterior, a missing block) or the block
 *   reader's error
 */
LfExteriorAutomap *
lf_exterior_automap_new_for_location(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	GError       **error
);

/**
 * lf_exterior_automap_new_matched:
 * @blocks: BLOCKS.BSA
 * @location: a location with an exterior
 * @mode: =classic= or =matched= (the same rule the location builder uses)
 * @climate: the climate the exterior is built in
 * @from_ship: %TRUE when the player is at a ship's helm
 * @error: return location for a #GError
 *
 * As lf_exterior_automap_new_for_location(), and a hidden block (the
 * Mantellan Crux seen from a ship) is left empty instead of failing.
 * lf_exterior_automap_new_for_location() is the classic, temperate,
 * not-from-a-ship call.
 *
 * Returns: (transfer full) (nullable): the layout
 */
LfExteriorAutomap *
lf_exterior_automap_new_matched(
	LfBlocksFile           *blocks,
	LfLocation             *location,
	LfDungeonExteriorMode   mode,
	LfClimateBase           climate,
	gboolean                from_ship,
	GError                **error
);

/**
 * lf_exterior_automap_set_block:
 * @self: an #LfExteriorAutomap
 * @x: block column
 * @y: block row
 * @block: the RMB block there
 *
 * Places a block and adds its buildings (keys use @x, @y).  Setting a
 * cell twice replaces the block and its buildings.
 *
 * Returns: %FALSE when (@x, @y) is outside the grid
 */
gboolean
lf_exterior_automap_set_block(
	LfExteriorAutomap *self,
	guint              x,
	guint              y,
	LfRmbBlock        *block
);

/**
 * lf_exterior_automap_get_location_name:
 * @self: an #LfExteriorAutomap
 *
 * Returns: (transfer none) (nullable): the location's name
 */
const gchar *
lf_exterior_automap_get_location_name(LfExteriorAutomap *self);

/**
 * lf_exterior_automap_get_size:
 * @self: an #LfExteriorAutomap
 * @width: (out) (optional): blocks across
 * @height: (out) (optional): blocks down
 */
void
lf_exterior_automap_get_size(
	LfExteriorAutomap *self,
	guint             *width,
	guint             *height
);

/**
 * lf_exterior_automap_get_image_size:
 * @self: an #LfExteriorAutomap
 * @width: (out) (optional): layout pixels across
 * @height: (out) (optional): layout pixels down
 */
void
lf_exterior_automap_get_image_size(
	LfExteriorAutomap *self,
	guint             *width,
	guint             *height
);

/**
 * lf_exterior_automap_get_block_count:
 * @self: an #LfExteriorAutomap
 *
 * Returns: grid cells with a block
 */
guint
lf_exterior_automap_get_block_count(LfExteriorAutomap *self);

/**
 * lf_exterior_automap_get_block:
 * @self: an #LfExteriorAutomap
 * @x: block column
 * @y: block row
 *
 * Returns: (transfer none) (nullable): the block placed there
 */
LfRmbBlock *
lf_exterior_automap_get_block(
	LfExteriorAutomap *self,
	guint              x,
	guint              y
);

/**
 * lf_exterior_automap_render:
 * @self: an #LfExteriorAutomap
 * @show_all: colour ships and special buildings too
 *
 * The layout image: RGBA, 4 bytes per pixel, rows top (north) to
 * bottom, transparent where nothing is built.
 *
 * Returns: (transfer full): the pixels
 */
GBytes *
lf_exterior_automap_render(
	LfExteriorAutomap *self,
	gboolean           show_all
);

/**
 * lf_exterior_automap_get_building_count:
 * @self: an #LfExteriorAutomap
 *
 * Returns: buildings of every block placed
 */
guint
lf_exterior_automap_get_building_count(LfExteriorAutomap *self);

/**
 * lf_exterior_automap_get_building:
 * @self: an #LfExteriorAutomap
 * @index: 0 .. lf_exterior_automap_get_building_count() - 1 (block rows,
 *   then columns, then subrecords)
 *
 * Returns: (transfer none) (nullable): the building
 */
const LfExteriorAutomapBuilding *
lf_exterior_automap_get_building(
	LfExteriorAutomap *self,
	guint              index
);

/**
 * lf_exterior_automap_set_name_provider:
 * @self: an #LfExteriorAutomap
 * @provider: (nullable): where names come from, %NULL for type names
 */
void
lf_exterior_automap_set_name_provider(
	LfExteriorAutomap     *self,
	LfAutomapNameProvider *provider
);

/**
 * lf_exterior_automap_get_name_provider:
 * @self: an #LfExteriorAutomap
 *
 * Returns: (transfer none) (nullable): the provider
 */
LfAutomapNameProvider *
lf_exterior_automap_get_name_provider(LfExteriorAutomap *self);

/**
 * lf_exterior_automap_get_building_label:
 * @self: an #LfExteriorAutomap
 * @index: a building index
 *
 * The provider's name, or without a provider the type name of a
 * building that is not a residence (ships and special buildings get
 * none).
 *
 * Returns: (transfer full) (nullable): the name plate, %NULL for none
 */
gchar *
lf_exterior_automap_get_building_label(
	LfExteriorAutomap *self,
	guint              index
);

/**
 * lf_exterior_automap_engine_to_layout:
 * @self: an #LfExteriorAutomap
 * @origin: (array fixed-size=3): engine position of the location's
 *   origin (lf_overworld_get_pixel_scene_origin())
 * @position: (array fixed-size=3): an engine position
 * @out_x: (out): layout pixels from the left
 * @out_y: (out): layout pixels from the top
 *
 * Positions outside the town map outside the layout (no clamping).
 */
void
lf_exterior_automap_engine_to_layout(
	LfExteriorAutomap *self,
	const gfloat      *origin,
	const gfloat      *position,
	gfloat            *out_x,
	gfloat            *out_y
);

/**
 * lf_exterior_automap_heading:
 * @yaw: a view heading in degrees (#LfSession convention)
 *
 * Returns: the heading on the layout in degrees clockwise from up
 *   (north), 0 .. 360
 */
gfloat
lf_exterior_automap_heading(gfloat yaw);

/**
 * lf_exterior_automap_layout_to_view:
 * @pivot_x: layout X shown at the view's centre
 * @pivot_y: layout Y shown at the view's centre
 * @scale: view pixels per layout pixel (> 0)
 * @rotation: map rotation, degrees clockwise on screen
 * @layout_x: a layout X
 * @layout_y: a layout Y
 * @out_x: (out): view X relative to the view's centre (right positive)
 * @out_y: (out): view Y relative to the view's centre (down positive)
 *
 * The transform the exterior automap view draws with: translate the
 * pivot to the centre, scale, rotate clockwise (screen Y grows down).
 */
void
lf_exterior_automap_layout_to_view(
	gfloat  pivot_x,
	gfloat  pivot_y,
	gfloat  scale,
	gfloat  rotation,
	gfloat  layout_x,
	gfloat  layout_y,
	gfloat *out_x,
	gfloat *out_y
);

G_END_DECLS

#endif /* LF_EXTERIOR_AUTOMAP_H */
