/*
 * lf-travel-map.c - the travel map's geometry, location dots and search
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Ported from Daggerfall Unity's DaggerfallTravelMapWindow (MIT
 * License, Copyright (C) 2009-2023 Daggerfall Workshop,
 * https://github.com/Interkarma/daggerfall-unity): GetRegionMapNames,
 * the region offsets (data/tables/travel-map.yaml), UpdateMouseOverRegion,
 * UpdateMapLocationDotsTexture, GetPixelColorIndex and its filters,
 * GetCoordinates / UpdateMouseOverLocation, the arrow buttons and
 * FindLocation (with a plain prefix / substring / edit distance match
 * in place of DFU's DaggerfallDistance).  See
 * docs/travel/travel-map.org and docs/licenses.org.
 */

#include "librefall.h"
#include "travel/lf-travel-map.h"

#include <string.h>

/* how close a click must be to a dot, panel pixels */
#define PICK_RADIUS (2)

/* the largest edit distance FindLocation accepts */
#define FIND_MAX_DISTANCE (2)

/* DFU's documented dot colours, used without FMAP_PAL.COL */
static const guint8 fallback_colors[LF_TRAVEL_MAP_DOT_KINDS][3] = {
	{ 215, 119, 39 },   /* labyrinth */
	{ 191, 87, 27 },    /* keep */
	{ 171, 51, 15 },    /* ruin */
	{ 147, 15, 7 },     /* graveyard */
	{ 15, 15, 15 },     /* coven */
	{ 155, 105, 106 },  /* farm */
	{ 188, 138, 138 },  /* wealthy */
	{ 126, 81, 89 },    /* poor */
	{ 176, 205, 255 },  /* temple */
	{ 68, 124, 192 },   /* cult */
	{ 140, 86, 55 },    /* tavern */
	{ 227, 180, 144 },  /* city */
	{ 193, 133, 100 },  /* hamlet */
	{ 165, 100, 70 }    /* village */
};

static const guint8 fallback_identify[3] = { 163, 39, 15 };

G_DEFINE_FLAGS_TYPE(LfTravelMapFilter, lf_travel_map_filter,
	G_DEFINE_ENUM_VALUE(LF_TRAVEL_MAP_FILTER_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_TRAVEL_MAP_FILTER_DUNGEONS, "dungeons"),
	G_DEFINE_ENUM_VALUE(LF_TRAVEL_MAP_FILTER_HOMES, "homes"),
	G_DEFINE_ENUM_VALUE(LF_TRAVEL_MAP_FILTER_TEMPLES, "temples"),
	G_DEFINE_ENUM_VALUE(LF_TRAVEL_MAP_FILTER_TOWNS, "towns"))

/* one placed region image */
typedef struct {
	gint x;
	gint y;
	gint scale;
} MapPlace;

struct _LfTravelMap {
	GObject      parent_instance;

	LfMapsFile  *maps;          /* owned */
	GHashTable  *places;        /* upper-case image name -> MapPlace (owned) */
	guint8       colors[LF_TRAVEL_MAP_DOT_KINDS][3];
	guint8       identify[3];
	gint         color_indices[LF_TRAVEL_MAP_DOT_KINDS];
	gint         identify_index;

	guint8      *picker;        /* region picker indices, NULL none */
	guint        picker_width;
	guint        picker_height;
};

G_DEFINE_FINAL_TYPE(LfTravelMap, lf_travel_map, G_TYPE_OBJECT)

static void
lf_travel_map_finalize(GObject *object)
{
	LfTravelMap *self;

	self = LF_TRAVEL_MAP(object);
	g_clear_object(&self->maps);
	g_hash_table_unref(self->places);
	g_free(self->picker);
	G_OBJECT_CLASS(lf_travel_map_parent_class)->finalize(object);
}

static void
lf_travel_map_class_init(LfTravelMapClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_travel_map_finalize;
}

static void
lf_travel_map_init(LfTravelMap *self)
{
	guint i;

	self->places = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	memcpy(self->colors, fallback_colors, sizeof(self->colors));
	memcpy(self->identify, fallback_identify, sizeof(self->identify));
	for (i = 0; i < LF_TRAVEL_MAP_DOT_KINDS; i++)
		self->color_indices[i] = -1;
	self->identify_index = -1;
}

/* reads the image places and the colour indices of the table */
static void
load_table(
	LfTravelMap *self,
	LfTables    *tables
){
	g_autoptr(GVariant) maps = NULL;
	gsize n;
	gsize i;
	gint64 value;

	if (tables == NULL || !lf_tables_has_table(tables, "travel-map")) {
		g_warning("travel map: no \"travel-map\" table; no region can be opened");
		return;
	}

	maps = lf_tables_lookup(tables, "travel-map", "maps");
	n = maps != NULL && g_variant_is_container(maps) ? g_variant_n_children(maps) : 0;
	for (i = 0; i < n; i++) {
		g_autofree gchar *name_path = NULL;
		g_autofree gchar *name = NULL;
		g_autofree gchar *path = NULL;
		MapPlace *place;
		gint64 x;
		gint64 y;
		gint64 scale;

		name_path = g_strdup_printf("maps/%" G_GSIZE_FORMAT "/name", i);
		name = lf_tables_lookup_string(tables, "travel-map", name_path);
		g_free(path);
		path = g_strdup_printf("maps/%" G_GSIZE_FORMAT "/x", i);
		if (name == NULL || !lf_tables_lookup_int(tables, "travel-map", path, &x))
			continue;
		g_free(path);
		path = g_strdup_printf("maps/%" G_GSIZE_FORMAT "/y", i);
		if (!lf_tables_lookup_int(tables, "travel-map", path, &y))
			continue;
		g_free(path);
		path = g_strdup_printf("maps/%" G_GSIZE_FORMAT "/scale", i);
		if (!lf_tables_lookup_int(tables, "travel-map", path, &scale) || scale < 1)
			scale = 1;

		place = g_new0(MapPlace, 1);
		place->x = (gint)x;
		place->y = (gint)y;
		place->scale = (gint)scale;
		g_hash_table_replace(self->places, g_ascii_strup(name, -1), place);
	}

	for (i = 0; i < LF_TRAVEL_MAP_DOT_KINDS; i++) {
		g_autofree gchar *path = NULL;

		path = g_strdup_printf("dot-colors/%" G_GSIZE_FORMAT, i);
		if (lf_tables_lookup_int(tables, "travel-map", path, &value) && value >= 0 &&
		    value < 256)
			self->color_indices[i] = (gint)value;
	}
	if (lf_tables_lookup_int(tables, "travel-map", "identify-color", &value) && value >= 0 &&
	    value < 256)
		self->identify_index = (gint)value;
}

LfTravelMap *
lf_travel_map_new(
	LfMapsFile *maps,
	LfTables   *tables
){
	LfTravelMap *self;

	g_return_val_if_fail(LF_IS_MAPS_FILE(maps), NULL);
	g_return_val_if_fail(tables == NULL || LF_IS_TABLES(tables), NULL);

	self = (LfTravelMap *)g_object_new(LF_TYPE_TRAVEL_MAP, NULL);
	self->maps = (LfMapsFile *)g_object_ref(maps);
	load_table(self, tables != NULL ? tables : lf_tables_get_default());
	return self;
}

LfMapsFile *
lf_travel_map_get_maps(LfTravelMap *self)
{
	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), NULL);

	return self->maps;
}

void
lf_travel_map_set_picker(
	LfTravelMap  *self,
	guint         width,
	guint         height,
	const guint8 *pixels,
	gsize         n_pixels
){
	g_return_if_fail(LF_IS_TRAVEL_MAP(self));

	g_clear_pointer(&self->picker, g_free);
	self->picker_width = 0;
	self->picker_height = 0;
	if (pixels == NULL || width == 0 || height == 0 || n_pixels < (gsize)width * height)
		return;
	self->picker = (guint8 *)g_memdup2(pixels, (gsize)width * height);
	self->picker_width = width;
	self->picker_height = height;
}

/*
 * lf_travel_map_load_art:
 * The picker is an ordinary IMG whose indices are read raw; the
 * palette is a COL file.  Both are optional for the rest of the map.
 */
gboolean
lf_travel_map_load_art(
	LfTravelMap  *self,
	LfVfs        *vfs,
	GError      **error
){
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfImgFile) img = NULL;
	g_autoptr(LfIndexedImage) image = NULL;
	g_autoptr(GBytes) palette_bytes = NULL;
	g_autoptr(LfPalette) palette = NULL;
	gboolean ok;
	guint i;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), FALSE);
	g_return_val_if_fail(LF_IS_VFS(vfs), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	ok = TRUE;

	/* --- the region picker --- */
	bytes = lf_vfs_map_arena2(vfs, LF_TRAVEL_MAP_PICKER_IMG, error);
	if (bytes != NULL)
		img = lf_img_file_new_from_bytes(bytes, LF_TRAVEL_MAP_PICKER_IMG, error);
	if (img != NULL)
		image = lf_img_file_get_image(img);
	if (image != NULL) {
		gsize size;
		const guint8 *pixels;

		pixels = (const guint8 *)g_bytes_get_data(lf_indexed_image_get_pixels(image), &size);
		lf_travel_map_set_picker(self, lf_indexed_image_get_width(image),
		                         lf_indexed_image_get_height(image), pixels, size);
	} else {
		ok = FALSE;
	}

	/* --- the dot colours --- */
	palette_bytes = lf_vfs_map_arena2(vfs, LF_TRAVEL_MAP_PALETTE, ok ? error : NULL);
	if (palette_bytes != NULL)
		palette = lf_palette_new_from_bytes(palette_bytes, 1, ok ? error : NULL);
	if (palette == NULL)
		return FALSE;
	for (i = 0; i < LF_TRAVEL_MAP_DOT_KINDS; i++)
		if (self->color_indices[i] >= 0)
			lf_palette_get_color(palette, (guint8)self->color_indices[i], &self->colors[i][0],
			                     &self->colors[i][1], &self->colors[i][2]);
	if (self->identify_index >= 0)
		lf_palette_get_color(palette, (guint8)self->identify_index, &self->identify[0],
		                     &self->identify[1], &self->identify[2]);
	return ok;
}

gint
lf_travel_map_region_at(
	LfTravelMap *self,
	gint         x,
	gint         y
){
	gint region;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), -1);

	if (self->picker == NULL || x < 0 || y < 0 || (guint)x >= self->picker_width ||
	    (guint)y >= self->picker_height)
		return -1;
	region = (gint)self->picker[(gsize)y * self->picker_width + (gsize)x] - 128;
	if (region < 0 || (guint)region >= lf_maps_file_get_region_count(self->maps))
		return -1;
	return region;
}

/* --- region images --- */

gchar **
lf_travel_map_get_region_map_names(guint region)
{
	GStrvBuilder *builder;
	gchar **names;

	builder = g_strv_builder_new();
	if (region == 0) {
		g_strv_builder_add(builder, "FMAPAI00.IMG");
		g_strv_builder_add(builder, "FMAPBI00.IMG");
	} else if (region == 1 || region == 16) {
		g_autofree gchar *a = g_strdup_printf("FMAPAI%02u.IMG", region);
		g_autofree gchar *b = g_strdup_printf("FMAPBI%02u.IMG", region);
		g_autofree gchar *c = g_strdup_printf("FMAPCI%02u.IMG", region);
		g_autofree gchar *d = g_strdup_printf("FMAPDI%02u.IMG", region);

		g_strv_builder_add_many(builder, a, b, c, d, NULL);
	} else {
		g_autofree gchar *name = g_strdup_printf("FMAP0I%02u.IMG", region);

		g_strv_builder_add(builder, name);
	}
	names = g_strv_builder_end(builder);
	g_strv_builder_unref(builder);
	return names;
}

/* the placement of image @map_index of @region, or NULL */
static const MapPlace *
find_place(
	LfTravelMap *self,
	guint        region,
	guint        map_index
){
	g_auto(GStrv) names = NULL;

	names = lf_travel_map_get_region_map_names(region);
	if (map_index >= g_strv_length(names))
		return NULL;
	return (const MapPlace *)g_hash_table_lookup(self->places, names[map_index]);
}

guint
lf_travel_map_get_map_count(
	LfTravelMap *self,
	guint        region
){
	g_auto(GStrv) names = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), 0);

	names = lf_travel_map_get_region_map_names(region);
	for (i = 0; names[i] != NULL; i++)
		if (!g_hash_table_contains(self->places, names[i]))
			return 0;
	return i;
}

gboolean
lf_travel_map_get_map_origin(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint        *out_x,
	gint        *out_y,
	gint        *out_scale
){
	const MapPlace *place;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), FALSE);

	place = find_place(self, region, map_index);
	if (place == NULL)
		return FALSE;
	if (out_x != NULL)
		*out_x = place->x;
	if (out_y != NULL)
		*out_y = place->y;
	if (out_scale != NULL)
		*out_scale = place->scale;
	return TRUE;
}

guint
lf_travel_map_next_map(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gboolean     vertical
){
	guint count;
	guint next;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), map_index);

	count = lf_travel_map_get_map_count(self, region);
	if (vertical) {
		if (count <= 2)
			return map_index;
		next = map_index > 1 ? map_index - 2 : map_index + 2;
	} else {
		if (count <= 1)
			return map_index;
		next = map_index % 2 == 0 ? map_index + 1 : map_index - 1;
	}
	return next < count ? next : map_index;
}

gboolean
lf_travel_map_pixel_to_panel(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint         map_x,
	gint         map_y,
	gint        *out_x,
	gint        *out_y
){
	const MapPlace *place;
	gint x;
	gint y;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), FALSE);
	g_return_val_if_fail(out_x != NULL && out_y != NULL, FALSE);

	place = find_place(self, region, map_index);
	if (place == NULL)
		return FALSE;
	x = (map_x - place->x) * place->scale;
	y = (map_y - place->y) * place->scale;
	*out_x = x;
	*out_y = y;
	return x >= 0 && y >= 0 && x < LF_TRAVEL_MAP_REGION_W && y < LF_TRAVEL_MAP_REGION_H;
}

gboolean
lf_travel_map_panel_to_pixel(
	LfTravelMap *self,
	guint        region,
	guint        map_index,
	gint         panel_x,
	gint         panel_y,
	gint        *out_x,
	gint        *out_y
){
	const MapPlace *place;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), FALSE);
	g_return_val_if_fail(out_x != NULL && out_y != NULL, FALSE);

	place = find_place(self, region, map_index);
	if (place == NULL)
		return FALSE;
	*out_x = place->x + panel_x / place->scale;
	*out_y = place->y + panel_y / place->scale;
	return TRUE;
}

/* --- dots --- */

gint
lf_travel_map_get_dot_kind(
	LfLocationType    location_type,
	LfTravelMapFilter filters
){
	gint kind;

	switch (location_type) {
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH: kind = 0; break;
	case LF_LOCATION_TYPE_DUNGEON_KEEP: kind = 1; break;
	case LF_LOCATION_TYPE_DUNGEON_RUIN: kind = 2; break;
	case LF_LOCATION_TYPE_GRAVEYARD: kind = 3; break;
	case LF_LOCATION_TYPE_COVEN: kind = 4; break;
	case LF_LOCATION_TYPE_HOME_FARMS: kind = 5; break;
	case LF_LOCATION_TYPE_HOME_WEALTHY: kind = 6; break;
	case LF_LOCATION_TYPE_HOME_POOR: kind = 7; break;
	case LF_LOCATION_TYPE_RELIGION_TEMPLE: kind = 8; break;
	case LF_LOCATION_TYPE_RELIGION_CULT: kind = 9; break;
	case LF_LOCATION_TYPE_TAVERN: kind = 10; break;
	case LF_LOCATION_TYPE_TOWN_CITY: kind = 11; break;
	case LF_LOCATION_TYPE_TOWN_HAMLET: kind = 12; break;
	case LF_LOCATION_TYPE_TOWN_VILLAGE: kind = 13; break;
	case LF_LOCATION_TYPE_HOME_YOUR_SHIPS:
	case LF_LOCATION_TYPE_NONE:
	default:
		return -1;
	}

	if (kind < 5 && (filters & LF_TRAVEL_MAP_FILTER_DUNGEONS))
		return -1;
	if (kind >= 5 && kind < 8 && (filters & LF_TRAVEL_MAP_FILTER_HOMES))
		return -1;
	if (kind >= 8 && kind < 10 && (filters & LF_TRAVEL_MAP_FILTER_TEMPLES))
		return -1;
	if (kind >= 10 && (filters & LF_TRAVEL_MAP_FILTER_TOWNS))
		return -1;
	return kind;
}

void
lf_travel_map_get_dot_color(
	LfTravelMap *self,
	gint         kind,
	guint8      *out_rgb
){
	g_return_if_fail(LF_IS_TRAVEL_MAP(self));
	g_return_if_fail(out_rgb != NULL);

	if (kind < 0 || kind >= LF_TRAVEL_MAP_DOT_KINDS) {
		out_rgb[0] = out_rgb[1] = out_rgb[2] = 255;
		return;
	}
	memcpy(out_rgb, self->colors[kind], 3);
}

void
lf_travel_map_get_identify_color(
	LfTravelMap *self,
	guint8      *out_rgb
){
	g_return_if_fail(LF_IS_TRAVEL_MAP(self));
	g_return_if_fail(out_rgb != NULL);

	memcpy(out_rgb, self->identify, 3);
}

/* the region a pixel belongs to; any when there is no POLITIC.PAK */
static gboolean
pixel_in_region(
	LfTravelMap *self,
	gint         map_x,
	gint         map_y,
	guint        region
){
	gint politic;

	politic = lf_maps_file_get_politic_index(self->maps, map_x, map_y);
	if (politic < 0)
		return lf_maps_file_get_politic_pak(self->maps) == NULL;
	return politic - 128 == (gint)region;
}

GArray *
lf_travel_map_list_dots(
	LfTravelMap       *self,
	LfTravel          *travel,
	guint              region,
	guint              map_index,
	LfTravelMapFilter  filters
){
	g_autoptr(LfRegion) info = NULL;
	const LfLocationSummary *summaries;
	GArray *dots;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), NULL);
	g_return_val_if_fail(travel == NULL || LF_IS_TRAVEL(travel), NULL);

	dots = g_array_new(FALSE, FALSE, sizeof(LfTravelMapDot));
	if (find_place(self, region, map_index) == NULL)
		return dots;
	info = lf_maps_file_get_region(self->maps, region, NULL);
	if (info == NULL)
		return dots;

	summaries = lf_region_get_locations(info, &n);
	for (i = 0; i < n; i++) {
		const LfLocationSummary *s;
		LfTravelMapDot dot;

		s = &summaries[i];
		dot.kind = lf_travel_map_get_dot_kind(s->location_type, filters);
		if (dot.kind < 0)
			continue;
		if (travel != NULL && !lf_travel_is_discovered(travel, s))
			continue;
		if (!pixel_in_region(self, s->map_pixel_x, s->map_pixel_y, region))
			continue;
		if (!lf_travel_map_pixel_to_panel(self, region, map_index, s->map_pixel_x,
		                                  s->map_pixel_y, &dot.panel_x, &dot.panel_y))
			continue;
		dot.map_x = s->map_pixel_x;
		dot.map_y = s->map_pixel_y;
		dot.location_index = i;
		dot.location_type = s->location_type;
		g_array_append_val(dots, dot);
	}
	return dots;
}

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
){
	g_autoptr(GArray) dots = NULL;
	gint best;
	gint best_distance;
	guint i;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), FALSE);

	dots = lf_travel_map_list_dots(self, travel, region, map_index, filters);
	best = -1;
	best_distance = G_MAXINT;
	for (i = 0; i < dots->len; i++) {
		const LfTravelMapDot *dot;
		gint dx;
		gint dy;
		gint d;

		dot = &g_array_index(dots, LfTravelMapDot, i);
		dx = ABS(dot->panel_x - panel_x);
		dy = ABS(dot->panel_y - panel_y);
		if (dx > PICK_RADIUS || dy > PICK_RADIUS)
			continue;
		d = dx * dx + dy * dy;
		if (d < best_distance) {
			best_distance = d;
			best = (gint)i;
		}
	}
	if (best < 0)
		return FALSE;
	if (out_dot != NULL)
		*out_dot = g_array_index(dots, LfTravelMapDot, best);
	return TRUE;
}

/* --- search --- */

/* Levenshtein distance of two lower-case strings, capped at @cap + 1 */
static guint
edit_distance(
	const gchar *a,
	const gchar *b,
	guint        cap
){
	g_autofree guint *row = NULL;
	gsize la;
	gsize lb;
	gsize i;
	gsize j;
	guint result;

	la = strlen(a);
	lb = strlen(b);
	if ((la > lb ? la - lb : lb - la) > cap)
		return cap + 1;
	row = g_new(guint, lb + 1);
	for (j = 0; j <= lb; j++)
		row[j] = (guint)j;
	for (i = 1; i <= la; i++) {
		guint diagonal;

		diagonal = row[0];
		row[0] = (guint)i;
		for (j = 1; j <= lb; j++) {
			guint above;
			guint best;

			above = row[j];
			best = diagonal + (a[i - 1] == b[j - 1] ? 0u : 1u);
			best = MIN(best, above + 1);
			best = MIN(best, row[j - 1] + 1);
			row[j] = best;
			diagonal = above;
		}
	}
	result = row[lb];
	return MIN(result, cap + 1);
}

/* sorts location indices by their names */
static gint
compare_by_name(
	gconstpointer a,
	gconstpointer b,
	gpointer      user_data
){
	const LfLocationSummary *summaries;

	summaries = (const LfLocationSummary *)user_data;
	return g_ascii_strcasecmp(summaries[*(const guint *)a].name,
	                          summaries[*(const guint *)b].name);
}

GArray *
lf_travel_map_find(
	LfTravelMap *self,
	LfTravel    *travel,
	guint        region,
	const gchar *name
){
	g_autoptr(LfRegion) info = NULL;
	g_autofree gchar *needle = NULL;
	g_autofree gchar *typed = NULL;
	GArray *tiers[3];
	GArray *result;
	const LfLocationSummary *summaries;
	guint n;
	guint i;
	guint t;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), NULL);

	result = g_array_new(FALSE, FALSE, sizeof(guint));
	if (name == NULL || *name == '\0')
		return result;
	info = lf_maps_file_get_region(self->maps, region, NULL);
	if (info == NULL)
		return result;
	typed = g_strstrip(g_strdup(name));
	needle = g_ascii_strdown(typed, -1);
	if (*needle == '\0')
		return result;

	summaries = lf_region_get_locations(info, &n);
	for (t = 0; t < 3; t++)
		tiers[t] = g_array_new(FALSE, FALSE, sizeof(guint));

	for (i = 0; i < n; i++) {
		g_autofree gchar *candidate = NULL;

		if (travel != NULL && !lf_travel_is_discovered(travel, &summaries[i]))
			continue;
		if (lf_travel_map_get_dot_kind(summaries[i].location_type, LF_TRAVEL_MAP_FILTER_NONE) < 0)
			continue;
		candidate = g_ascii_strdown(summaries[i].name, -1);
		if (strcmp(candidate, needle) == 0) {
			/* an exact name wins alone */
			g_array_set_size(result, 0);
			g_array_append_val(result, i);
			for (t = 0; t < 3; t++)
				g_array_unref(tiers[t]);
			return result;
		}
		if (g_str_has_prefix(candidate, needle))
			g_array_append_val(tiers[0], i);
		else if (strstr(candidate, needle) != NULL)
			g_array_append_val(tiers[1], i);
		else if (edit_distance(candidate, needle, FIND_MAX_DISTANCE) <= FIND_MAX_DISTANCE)
			g_array_append_val(tiers[2], i);
	}

	for (t = 0; t < 3; t++) {
		if (result->len == 0 && tiers[t]->len > 0) {
			g_array_sort_with_data(tiers[t], compare_by_name, (gpointer)summaries);
			g_array_append_vals(result, tiers[t]->data, tiers[t]->len);
		}
		g_array_unref(tiers[t]);
	}
	return result;
}

gint
lf_travel_map_get_region_of_pixel(
	LfTravelMap *self,
	gint         map_x,
	gint         map_y
){
	gint politic;

	g_return_val_if_fail(LF_IS_TRAVEL_MAP(self), -1);

	politic = lf_maps_file_get_politic_index(self->maps, map_x, map_y);
	if (politic < 128 || (guint)(politic - 128) >= lf_maps_file_get_region_count(self->maps))
		return -1;
	return politic - 128;
}
