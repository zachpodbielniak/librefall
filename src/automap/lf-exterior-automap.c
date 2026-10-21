/*
 * lf-exterior-automap.c - the 2D block layout of a town for the exterior automap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's ExteriorAutomap
 * (Assets/Scripts/Game/ExteriorAutomap.cs: CreateExteriorLayoutTexture,
 * CreateBuildingNameplates, UpdatePlayerMarker), RMBLayout.GetBuildingData
 * and IsResidence (Assets/Scripts/Utility/RMBLayout.cs), and the default
 * automap colours of DaggerfallUI.  MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity.
 *
 * Layout: block (x, y) covers layout pixels x * 64 .. x * 64 + 63 and,
 * counting from the top, (height - 1 - y) * 64 ..; inside a block the
 * automap bytes are stored north row first, so byte (bx, by) lands at
 * pixel (x * 64 + bx, (height - 1 - y) * 64 + by).  A building's name
 * plate sits at its subrecord position: Unity (XPos, 4096 - ZPos) times
 * the global scale, i.e. pixel x * 64 + XPos / 64 across and
 * ZPos / 64 down from the block's top edge.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* RMB side in classic units (BlocksFile.RMBDimension) */
#define RMB_DIMENSION (4096.0f)

/* the automap byte of ground flats (BlocksFile.GetBlockAutoMap) */
#define AUTOMAP_GROUND_FLAT (0xfb)

/* --- buildings --- */

LfExteriorAutomapBuilding *
lf_exterior_automap_building_copy(const LfExteriorAutomapBuilding *self)
{
	g_return_val_if_fail(self != NULL, NULL);

	return (LfExteriorAutomapBuilding *)g_memdup2(self, sizeof(*self));
}

void
lf_exterior_automap_building_free(LfExteriorAutomapBuilding *self)
{
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfExteriorAutomapBuilding, lf_exterior_automap_building,
                    lf_exterior_automap_building_copy, lf_exterior_automap_building_free)

/* --- palette and names --- */

/* DaggerfallUI.DaggerfallDefault*AutomapColor */
static const guint8 temple_color[4] = { 69, 125, 195, 255 };
static const guint8 shop_color[4] = { 190, 85, 24, 255 };
static const guint8 tavern_color[4] = { 85, 117, 48, 255 };
static const guint8 house_color[4] = { 69, 60, 40, 255 };

/*
 * lf_exterior_automap_type_color:
 * The byte is the building type plus one (CreateExteriorLayoutTexture's
 * switch).
 */
gboolean
lf_exterior_automap_type_color(
	guint8    value,
	gboolean  show_all,
	guint8   *out_rgba
){
	const guint8 *color;

	g_return_val_if_fail(out_rgba != NULL, FALSE);

	color = NULL;
	switch (value) {
	case 12:  /* guild hall */
	case 15:  /* temple */
		color = temple_color;
		break;
	case 1:   /* alchemist */
	case 3:   /* armorer */
	case 4:   /* bank */
	case 6:   /* bookseller */
	case 7:   /* clothing store */
	case 9:   /* gem store */
	case 10:  /* general store */
	case 11:  /* library */
	case 13:  /* pawn shop */
	case 14:  /* weapon smith */
		color = shop_color;
		break;
	case 16:  /* tavern */
		color = tavern_color;
		break;
	case 2:   /* house for sale */
	case 5:   /* town4 */
	case 8:   /* furniture store */
	case 17:  /* palace */
	case 18:  /* house 1 */
	case 19:  /* house 2 */
	case 20:  /* house 3 */
	case 21:  /* house 4 */
	case 22:  /* house 5 (hedge) */
	case 23:  /* house 6 */
	case 24:  /* town23 */
		color = house_color;
		break;
	case 25:  /* ship */
	case 117: /* special 1 */
	case 224: /* special 2 */
	case 250: /* special 3 */
	case 251: /* special 4; also the ground flat byte, removed by default */
		if (show_all && value != AUTOMAP_GROUND_FLAT)
			color = house_color;
		break;
	case 0:
		break;
	default:
		/* unknown: DFU's (255, 0, byte) so odd data stands out */
		out_rgba[0] = 255;
		out_rgba[1] = 0;
		out_rgba[2] = value;
		out_rgba[3] = 255;
		return TRUE;
	}
	if (color == NULL) {
		memset(out_rgba, 0, 4);
		return FALSE;
	}
	memcpy(out_rgba, color, 4);
	return TRUE;
}

const gchar *
lf_exterior_automap_type_name(gint building_type)
{
	switch (building_type) {
	case LF_BUILDING_TYPE_ALCHEMIST:       return "Alchemist";
	case LF_BUILDING_TYPE_HOUSE_FOR_SALE:  return "House for Sale";
	case LF_BUILDING_TYPE_ARMORER:         return "Armorer";
	case LF_BUILDING_TYPE_BANK:            return "Bank";
	case LF_BUILDING_TYPE_BOOKSELLER:      return "Bookseller";
	case LF_BUILDING_TYPE_CLOTHING_STORE:  return "Clothing Store";
	case LF_BUILDING_TYPE_FURNITURE_STORE: return "Furniture Store";
	case LF_BUILDING_TYPE_GEM_STORE:       return "Gem Store";
	case LF_BUILDING_TYPE_GENERAL_STORE:   return "General Store";
	case LF_BUILDING_TYPE_LIBRARY:         return "Library";
	case LF_BUILDING_TYPE_GUILD_HALL:      return "Guild Hall";
	case LF_BUILDING_TYPE_PAWN_SHOP:       return "Pawn Shop";
	case LF_BUILDING_TYPE_WEAPON_SMITH:    return "Weapon Smith";
	case LF_BUILDING_TYPE_TEMPLE:          return "Temple";
	case LF_BUILDING_TYPE_TAVERN:          return "Tavern";
	case LF_BUILDING_TYPE_PALACE:          return "Palace";
	case LF_BUILDING_TYPE_HOUSE1:
	case LF_BUILDING_TYPE_HOUSE2:
	case LF_BUILDING_TYPE_HOUSE3:
	case LF_BUILDING_TYPE_HOUSE4:
	case LF_BUILDING_TYPE_HOUSE5:
	case LF_BUILDING_TYPE_HOUSE6:          return "Residence";
	case LF_BUILDING_TYPE_SHIP:            return "Ship";
	default:                               return "Building";
	}
}

gboolean
lf_exterior_automap_is_residence(gint building_type)
{
	return building_type >= LF_BUILDING_TYPE_HOUSE1 && building_type <= LF_BUILDING_TYPE_HOUSE4;
}

gfloat
lf_exterior_automap_heading(gfloat yaw)
{
	gfloat heading;

	/* the view direction (sin yaw, cos yaw) in (x, z); layout y grows with
	 * z, so clockwise from up is atan2(sin, -cos) = 180 - yaw */
	if (!isfinite(yaw))
		return 0.0f;
	heading = fmodf(180.0f - yaw, 360.0f);
	if (heading < 0.0f)
		heading += 360.0f;
	return heading;
}

/* --- name provider interface --- */

G_DEFINE_INTERFACE(LfAutomapNameProvider, lf_automap_name_provider, G_TYPE_OBJECT)

static void
lf_automap_name_provider_default_init(LfAutomapNameProviderInterface *iface)
{
	(void)iface;
}

gchar *
lf_automap_name_provider_get_building_name(
	LfAutomapNameProvider           *self,
	LfExteriorAutomap               *automap,
	const LfExteriorAutomapBuilding *building
){
	LfAutomapNameProviderInterface *iface;

	g_return_val_if_fail(LF_IS_AUTOMAP_NAME_PROVIDER(self), NULL);
	g_return_val_if_fail(building != NULL, NULL);

	iface = LF_AUTOMAP_NAME_PROVIDER_GET_IFACE(self);
	if (iface->get_building_name == NULL)
		return NULL;
	return iface->get_building_name(self, automap, building);
}

/* --- the layout --- */

struct _LfExteriorAutomap {
	GObject                parent_instance;

	gchar                 *location_name;
	guint                  width;
	guint                  height;
	LfRmbBlock           **blocks;      /* width * height, row-major, owned refs */
	GArray                *buildings;   /* LfExteriorAutomapBuilding, rebuilt on set */
	LfAutomapNameProvider *provider;    /* ref */
};

G_DEFINE_FINAL_TYPE(LfExteriorAutomap, lf_exterior_automap, G_TYPE_OBJECT)

static void
lf_exterior_automap_finalize(GObject *object)
{
	LfExteriorAutomap *self;
	guint i;

	self = LF_EXTERIOR_AUTOMAP(object);
	for (i = 0; i < self->width * self->height; i++) {
		if (self->blocks[i] != NULL)
			lf_rmb_block_unref(self->blocks[i]);
	}
	g_free(self->blocks);
	g_array_unref(self->buildings);
	g_free(self->location_name);
	g_clear_object(&self->provider);

	G_OBJECT_CLASS(lf_exterior_automap_parent_class)->finalize(object);
}

static void
lf_exterior_automap_class_init(LfExteriorAutomapClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_exterior_automap_finalize;
}

static void
lf_exterior_automap_init(LfExteriorAutomap *self)
{
	self->buildings = g_array_new(FALSE, TRUE, sizeof(LfExteriorAutomapBuilding));
}

LfExteriorAutomap *
lf_exterior_automap_new(
	const gchar *location_name,
	guint        width,
	guint        height
){
	LfExteriorAutomap *self;

	g_return_val_if_fail(width > 0 && height > 0, NULL);
	g_return_val_if_fail(width <= 256 && height <= 256, NULL);

	self = (LfExteriorAutomap *)g_object_new(LF_TYPE_EXTERIOR_AUTOMAP, NULL);
	self->location_name = g_strdup(location_name);
	self->width = width;
	self->height = height;
	self->blocks = g_new0(LfRmbBlock *, (gsize)width * height);
	return self;
}

/*
 * rebuild_buildings:
 * RMBLayout.GetBuildingData for every block, in block row then column
 * order: type and seeds from the FLD building data, position from the
 * subrecord, the model from the first exterior model record.
 */
static void
rebuild_buildings(LfExteriorAutomap *self)
{
	gfloat block_px;
	guint x;
	guint y;

	block_px = (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
	g_array_set_size(self->buildings, 0);
	for (y = 0; y < self->height; y++) {
		for (x = 0; x < self->width; x++) {
			const LfRmbBuildingData *data;
			const LfRmbSubRecord *subs;
			LfRmbBlock *block;
			guint n_data;
			guint n_subs;
			guint i;

			block = self->blocks[y * self->width + x];
			if (block == NULL)
				continue;
			data = lf_rmb_block_get_building_data(block, &n_data);
			subs = lf_rmb_block_get_subrecords(block, &n_subs);
			for (i = 0; i < n_subs; i++) {
				LfExteriorAutomapBuilding building;
				const LfRmbModelRecord *models;
				guint n_models;

				memset(&building, 0, sizeof(building));
				building.key.block_x = x;
				building.key.block_y = y;
				building.key.record = i;
				building.key.door_index = 0;
				building.building_type = -1;
				if (data != NULL && i < n_data) {
					building.building_type = (gint)data[i].building_type;
					building.name_seed = data[i].name_seed;
					building.faction_id = data[i].faction_id;
					building.quality = data[i].quality;
				}
				building.x = (gfloat)x * block_px +
				             (gfloat)subs[i].x_pos / RMB_DIMENSION * block_px;
				building.y = (gfloat)(self->height - 1u - y) * block_px +
				             (gfloat)subs[i].z_pos / RMB_DIMENSION * block_px;
				models = lf_rmb_block_get_models(block, i, LF_RMB_BLOCK_PART_EXTERIOR, &n_models);
				if (models != NULL && n_models > 0)
					building.model_id = models[0].model_id_num;
				g_array_append_val(self->buildings, building);
			}
		}
	}
}

gboolean
lf_exterior_automap_set_block(
	LfExteriorAutomap *self,
	guint              x,
	guint              y,
	LfRmbBlock        *block
){
	LfRmbBlock **cell;

	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), FALSE);
	g_return_val_if_fail(block != NULL, FALSE);

	if (x >= self->width || y >= self->height)
		return FALSE;
	cell = &self->blocks[y * self->width + x];
	if (*cell != NULL)
		lf_rmb_block_unref(*cell);
	*cell = lf_rmb_block_ref(block);
	rebuild_buildings(self);
	return TRUE;
}

LfExteriorAutomap *
lf_exterior_automap_new_matched(
	LfBlocksFile           *blocks,
	LfLocation             *location,
	LfDungeonExteriorMode   mode,
	LfClimateBase           climate,
	gboolean                from_ship,
	GError                **error
){
	g_autoptr(LfExteriorAutomap) self = NULL;
	guint width;
	guint height;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(location != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	width = lf_location_get_width(location);
	height = lf_location_get_height(location);
	if (width == 0 || height == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no exterior blocks",
		            lf_location_get_name(location));
		return NULL;
	}

	self = lf_exterior_automap_new(lf_location_get_name(location), width, height);
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			g_autoptr(LfRmbBlock) block = NULL;
			gboolean replace_ground;

			/* the same block the location builder draws, including a hide */
			replace_ground = FALSE;
			if (!lf_dungeon_exteriors_take_block(blocks, location, x, y, mode, climate,
			                                     from_ship, &block, &replace_ground, error))
				return NULL;
			if (block == NULL)
				continue;
			self->blocks[y * width + x] = (LfRmbBlock *)g_steal_pointer(&block);
		}
	}
	rebuild_buildings(self);
	return (LfExteriorAutomap *)g_steal_pointer(&self);
}

LfExteriorAutomap *
lf_exterior_automap_new_for_location(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	GError       **error
){
	return lf_exterior_automap_new_matched(blocks, location, LF_DUNGEON_EXTERIOR_MODE_CLASSIC,
	                                      LF_CLIMATE_BASE_TEMPERATE, FALSE, error);
}

const gchar *
lf_exterior_automap_get_location_name(LfExteriorAutomap *self)
{
	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	return self->location_name;
}

void
lf_exterior_automap_get_size(
	LfExteriorAutomap *self,
	guint             *width,
	guint             *height
){
	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(self));

	if (width != NULL)
		*width = self->width;
	if (height != NULL)
		*height = self->height;
}

void
lf_exterior_automap_get_image_size(
	LfExteriorAutomap *self,
	guint             *width,
	guint             *height
){
	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(self));

	if (width != NULL)
		*width = self->width * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
	if (height != NULL)
		*height = self->height * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
}

guint
lf_exterior_automap_get_block_count(LfExteriorAutomap *self)
{
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), 0);

	count = 0;
	for (i = 0; i < self->width * self->height; i++) {
		if (self->blocks[i] != NULL)
			count++;
	}
	return count;
}

LfRmbBlock *
lf_exterior_automap_get_block(
	LfExteriorAutomap *self,
	guint              x,
	guint              y
){
	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	if (x >= self->width || y >= self->height)
		return NULL;
	return self->blocks[y * self->width + x];
}

GBytes *
lf_exterior_automap_render(
	LfExteriorAutomap *self,
	gboolean           show_all
){
	guint8 *pixels;
	gsize stride;
	guint image_w;
	guint image_h;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	lf_exterior_automap_get_image_size(self, &image_w, &image_h);
	stride = (gsize)image_w * 4u;
	pixels = g_malloc0(stride * image_h);

	for (y = 0; y < self->height; y++) {
		for (x = 0; x < self->width; x++) {
			const guint8 *bytes;
			LfRmbBlock *block;
			guint n_bytes;
			guint top;
			guint by;
			guint bx;

			block = self->blocks[y * self->width + x];
			if (block == NULL)
				continue;
			bytes = lf_rmb_block_get_automap(block, &n_bytes);
			if (bytes == NULL ||
			    n_bytes < (guint)(LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS))
				continue;
			top = (self->height - 1u - y) * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
			for (by = 0; by < LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS; by++) {
				for (bx = 0; bx < LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS; bx++) {
					guint8 *out;
					guint8 value;

					value = bytes[by * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS + bx];
					out = pixels + (gsize)(top + by) * stride +
					      ((gsize)x * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS + bx) * 4u;
					if (value == AUTOMAP_GROUND_FLAT && !show_all)
						continue;
					lf_exterior_automap_type_color(value, show_all, out);
				}
			}
		}
	}
	return g_bytes_new_take(pixels, stride * image_h);
}

guint
lf_exterior_automap_get_building_count(LfExteriorAutomap *self)
{
	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), 0);

	return self->buildings->len;
}

const LfExteriorAutomapBuilding *
lf_exterior_automap_get_building(
	LfExteriorAutomap *self,
	guint              index
){
	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	if (index >= self->buildings->len)
		return NULL;
	return &g_array_index(self->buildings, LfExteriorAutomapBuilding, index);
}

void
lf_exterior_automap_set_name_provider(
	LfExteriorAutomap     *self,
	LfAutomapNameProvider *provider
){
	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(self));
	g_return_if_fail(provider == NULL || LF_IS_AUTOMAP_NAME_PROVIDER(provider));

	g_set_object(&self->provider, provider);
}

LfAutomapNameProvider *
lf_exterior_automap_get_name_provider(LfExteriorAutomap *self)
{
	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	return self->provider;
}

gchar *
lf_exterior_automap_get_building_label(
	LfExteriorAutomap *self,
	guint              index
){
	const LfExteriorAutomapBuilding *building;
	gint type;

	g_return_val_if_fail(LF_IS_EXTERIOR_AUTOMAP(self), NULL);

	building = lf_exterior_automap_get_building(self, index);
	if (building == NULL)
		return NULL;
	if (self->provider != NULL)
		return lf_automap_name_provider_get_building_name(self->provider, self, building);

	/* no directory yet: the type of every public building */
	type = building->building_type;
	if (type < 0 || lf_exterior_automap_is_residence(type) || type == LF_BUILDING_TYPE_HOUSE5 ||
	    type == LF_BUILDING_TYPE_HOUSE6 || type == LF_BUILDING_TYPE_SHIP ||
	    type == LF_BUILDING_TYPE_TOWN4 || type == LF_BUILDING_TYPE_TOWN23 ||
	    type > LF_BUILDING_TYPE_SHIP)
		return NULL;
	return g_strdup(lf_exterior_automap_type_name(type));
}

void
lf_exterior_automap_engine_to_layout(
	LfExteriorAutomap *self,
	const gfloat      *origin,
	const gfloat      *position,
	gfloat            *out_x,
	gfloat            *out_y
){
	gfloat block_px;
	gfloat east;
	gfloat north;

	g_return_if_fail(LF_IS_EXTERIOR_AUTOMAP(self));
	g_return_if_fail(origin != NULL && position != NULL && out_x != NULL && out_y != NULL);

	/* engine x is east; north is -z; block (0, 0) starts at the origin */
	block_px = (gfloat)LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS;
	east = position[0] - origin[0];
	north = -(position[2] - origin[2]);
	*out_x = east / LF_RMB_SIDE * block_px;
	*out_y = (gfloat)(self->height * LF_EXTERIOR_AUTOMAP_BLOCK_PIXELS) -
	         north / LF_RMB_SIDE * block_px;
}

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
){
	gdouble r;
	gdouble dx;
	gdouble dy;

	g_return_if_fail(out_x != NULL && out_y != NULL);

	/* clockwise on a y-down screen, as raylib's DrawTexturePro rotates */
	r = (gdouble)rotation * G_PI / 180.0;
	dx = ((gdouble)layout_x - (gdouble)pivot_x) * (gdouble)scale;
	dy = ((gdouble)layout_y - (gdouble)pivot_y) * (gdouble)scale;
	*out_x = (gfloat)(dx * cos(r) - dy * sin(r));
	*out_y = (gfloat)(dx * sin(r) + dy * cos(r));
}
