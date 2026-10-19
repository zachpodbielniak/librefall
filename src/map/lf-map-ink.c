/*
 * lf-map-ink.c - the hand-inked map sheets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Daggerfall Online draws its maps as ink on a held parchment: the bay
 * inked at runtime from the game's own data (the coast where land meets
 * sea, borders between regions), the dungeon as a floor plan or "in the
 * round, the way DFU's 3D automap draws it, but inked by hand" (washes by
 * facing, creases and outlines from the depth).  DFO's sprite and its
 * WebGL ink are not used; this is a native re-implementation of the
 * described look on librefall's CPU canvas: the paper is procedural,
 * every line is computed from the user's ARENA2 data, nothing is a
 * painted asset.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* the inked map's light, from the south-east and above (normalised below) */
static const gdouble light_dir[3] = { 0.35, 1.0, 0.45 };

/* a depth step larger than this (metres) between neighbours is a crease */
#define CREASE_DEPTH (0.45)

/* neighbouring faces whose normals differ more than this (cosine) crease */
#define CREASE_COS   (0.82)

/* the slice is this far above the player's feet */
#define SLICE_ABOVE  (2.0f)

G_DEFINE_ENUM_TYPE(LfMapInk, lf_map_ink,
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_PAPER, "paper"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_LINE, "line"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_FADED, "faded"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_SEA, "sea"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_LAND, "land"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_FLOOR, "floor"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_WATER, "water"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_PLAYER, "player"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_QUEST, "quest"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_PIN, "pin"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_NOTE, "note"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_ENTRANCE, "entrance"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_PLACE, "place"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_SELECTION, "selection"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_ROAD, "road"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_TRACK, "track"),
	G_DEFINE_ENUM_VALUE(LF_MAP_INK_SEA_LANE, "sea-lane"))

static const guint8 inks[][4] = {
	{ 228, 209, 164, 255 },  /* paper */
	{  58,  38,  22, 235 },  /* line: iron-gall brown */
	{ 110,  84,  56, 170 },  /* faded */
	{ 112, 140, 150, 110 },  /* sea */
	{ 196, 176, 128,  70 },  /* land */
	{ 238, 224, 186, 200 },  /* floor */
	{  88, 128, 160, 150 },  /* water */
	{ 140,  70,  30, 255 },  /* door */
	{ 196,  30,  24, 255 },  /* player */
	{ 236, 186,  34, 255 },  /* quest */
	{ 206,  48,  48, 255 },  /* pin */
	{ 232, 132,  40, 255 },  /* note */
	{  54, 150,  70, 255 },  /* entrance */
	{  92,  40,  28, 255 },  /* place */
	{ 180,  30,  30, 255 },  /* selection */
	{ 120,  62,  30, 230 },  /* road: a reddish brown */
	{ 120,  86,  52, 190 },  /* track */
	{  36,  86, 132, 210 }   /* sea lane: a deep blue */
};

void
lf_map_ink_get_color(
	LfMapInk  ink,
	guint8   *out_rgba
){
	g_return_if_fail(out_rgba != NULL);

	if ((guint)ink >= G_N_ELEMENTS(inks))
		ink = LF_MAP_INK_LINE;
	memcpy(out_rgba, inks[ink], 4);
}

/* --- the world --- */

/* the region under a sheet point, 255 for water and off the grid */
static guint8
region_under(
	const LfMapTransform *inverse,
	const guint8         *regions,
	guint                 width,
	guint                 height,
	gdouble               x,
	gdouble               y
){
	gdouble mx;
	gdouble my;
	gint cx;
	gint cy;

	lf_map_transform_apply(inverse, x, y, &mx, &my);
	cx = (gint)floor(mx);
	cy = (gint)floor(my);
	if (cx < 0 || cy < 0 || (guint)cx >= width || (guint)cy >= height)
		return 255;
	return regions[(guint)cy * width + (guint)cx];
}

void
lf_map_ink_paint_world(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *regions,
	guint                 width,
	guint                 height,
	gsize                 n_pixels,
	gint                  highlight
){
	LfMapTransform inverse;
	guint8 faded_land[4];
	guint8 ripple[4];
	guint sw;
	guint sh;
	guint x;
	guint y;

	g_return_if_fail(LF_IS_MAP_CANVAS(canvas));
	g_return_if_fail(transform != NULL);
	g_return_if_fail(regions != NULL);

	if (n_pixels != (gsize)width * height || width == 0 || height == 0 ||
	    !lf_map_transform_invert(transform, &inverse))
		return;
	memcpy(faded_land, inks[LF_MAP_INK_LAND], 4);
	faded_land[3] = 30;
	memcpy(ripple, inks[LF_MAP_INK_SEA], 4);
	ripple[3] = 70;
	sw = lf_map_canvas_get_width(canvas);
	sh = lf_map_canvas_get_height(canvas);
	for (y = 0; y < sh; y++) {
		for (x = 0; x < sw; x++) {
			gdouble px;
			gdouble py;
			guint8 here;
			guint8 east;
			guint8 south;
			guint8 west;
			guint8 north;
			gboolean land;

			px = (gdouble)x + 0.5;
			py = (gdouble)y + 0.5;
			here = region_under(&inverse, regions, width, height, px, py);
			land = here != 255;
			if (!land) {
				/* the sea: a wash and wavering ripple lines */
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, inks[LF_MAP_INK_SEA]);
				if (((gint)y + (gint)lround(sin((gdouble)x * 0.21) * 1.6)) % 7 == 0 &&
				    lf_map_canvas_noise(7u, (gint)x / 3, (gint)y) > 0.35)
					lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, ripple);
				continue;
			}
			lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y,
			                          highlight >= 0 && here != (guint8)highlight ? faded_land
			                                                                      : inks[LF_MAP_INK_LAND]);
			east = region_under(&inverse, regions, width, height, px + 1.0, py);
			south = region_under(&inverse, regions, width, height, px, py + 1.0);
			west = region_under(&inverse, regions, width, height, px - 1.0, py);
			north = region_under(&inverse, regions, width, height, px, py - 1.0);
			if (east == 255 || south == 255 || west == 255 || north == 255) {
				/* the coast: the pen on the land's side */
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, inks[LF_MAP_INK_LINE]);
			} else if ((east != here || south != here) && ((x + y) / 2u) % 2u == 0u) {
				/* a border: dashed */
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, inks[LF_MAP_INK_FADED]);
			}
		}
	}
}

/* ------------------------------------------------------------------ */
/* lettered names (G7): our own stroke font                             */
/* ------------------------------------------------------------------ */

/*
 * A capital is a few strokes on a 4 x 6 grid (y down); a stroke is
 * "x0 y0 x1 y1" in a text, so the table reads as drawn.  Drawn with the
 * canvas's pen, scaled to the label, they stay crisp at any zoom (the
 * classic FNT fonts have one size).  Only what region names need:
 * A to Z, the apostrophe and the hyphen; anything else is a gap.
 */
static const struct {
	gchar        letter;
	const gchar *strokes;
} letter_strokes[] = {
	{ 'A', "0 6 2 0  2 0 4 6  1 4 3 4" },
	{ 'B', "0 0 0 6  0 0 3 0  3 0 4 1.5  4 1.5 3 3  3 3 0 3  3 3 4 4.5  4 4.5 3 6  3 6 0 6" },
	{ 'C', "4 1 3 0  3 0 1 0  1 0 0 1  0 1 0 5  0 5 1 6  1 6 3 6  3 6 4 5" },
	{ 'D', "0 0 0 6  0 0 2.5 0  2.5 0 4 2  4 2 4 4  4 4 2.5 6  2.5 6 0 6" },
	{ 'E', "4 0 0 0  0 0 0 6  0 6 4 6  0 3 3 3" },
	{ 'F', "4 0 0 0  0 0 0 6  0 3 3 3" },
	{ 'G', "4 1 3 0  3 0 1 0  1 0 0 1  0 1 0 5  0 5 1 6  1 6 3 6  3 6 4 5  4 5 4 3  4 3 2 3" },
	{ 'H', "0 0 0 6  4 0 4 6  0 3 4 3" },
	{ 'I', "1 0 3 0  2 0 2 6  1 6 3 6" },
	{ 'J', "4 0 4 5  4 5 3 6  3 6 1 6  1 6 0 5" },
	{ 'K', "0 0 0 6  4 0 0 3  0 3 4 6" },
	{ 'L', "0 0 0 6  0 6 4 6" },
	{ 'M', "0 6 0 0  0 0 2 3  2 3 4 0  4 0 4 6" },
	{ 'N', "0 6 0 0  0 0 4 6  4 6 4 0" },
	{ 'O', "1 0 3 0  3 0 4 1  4 1 4 5  4 5 3 6  3 6 1 6  1 6 0 5  0 5 0 1  0 1 1 0" },
	{ 'P', "0 6 0 0  0 0 3 0  3 0 4 1  4 1 4 2  4 2 3 3  3 3 0 3" },
	{ 'Q', "1 0 3 0  3 0 4 1  4 1 4 5  4 5 3 6  3 6 1 6  1 6 0 5  0 5 0 1  0 1 1 0  2 4 4 6" },
	{ 'R', "0 6 0 0  0 0 3 0  3 0 4 1  4 1 4 2  4 2 3 3  3 3 0 3  2 3 4 6" },
	{ 'S', "4 1 3 0  3 0 1 0  1 0 0 1  0 1 0 2  0 2 1 3  1 3 3 3  3 3 4 4  4 4 4 5  4 5 3 6  3 6 1 6  1 6 0 5" },
	{ 'T', "0 0 4 0  2 0 2 6" },
	{ 'U', "0 0 0 5  0 5 1 6  1 6 3 6  3 6 4 5  4 5 4 0" },
	{ 'V', "0 0 2 6  2 6 4 0" },
	{ 'W', "0 0 1 6  1 6 2 3  2 3 3 6  3 6 4 0" },
	{ 'X', "0 0 4 6  4 0 0 6" },
	{ 'Y', "0 0 2 3  4 0 2 3  2 3 2 6" },
	{ 'Z', "0 0 4 0  4 0 0 6  0 6 4 6" },
	{ '\'', "2 0 2 2" },
	{ '-', "1 3 3 3" }
};

/* the strokes of a letter, NULL when the font has none */
static const gchar *
strokes_of(gchar letter)
{
	guint i;

	letter = (gchar)g_ascii_toupper(letter);
	for (i = 0; i < G_N_ELEMENTS(letter_strokes); i++)
		if (letter_strokes[i].letter == letter)
			return letter_strokes[i].strokes;
	return NULL;
}

/* a letter's advance and a word space, in grid units */
#define LETTER_ADVANCE (6.0)
#define LETTER_SPACE   (4.0)

/* the width of @text in grid units */
static gdouble
text_units(const gchar *text)
{
	gdouble units;
	const gchar *p;

	units = 0.0;
	for (p = text; *p != '\0'; p++)
		units += *p == ' ' ? LETTER_SPACE : LETTER_ADVANCE;
	return units > 0.0 ? units - 2.0 : 0.0;
}

/*
 * draw_lettered:
 * @text centred on (@cx, @cy), one grid unit @unit sheet pixels, in the pen
 * @width and @rgba.
 */
static void
draw_lettered(
	LfMapCanvas  *canvas,
	const gchar  *text,
	gdouble       cx,
	gdouble       cy,
	gdouble       unit,
	gdouble       width,
	const guint8 *rgba
){
	gdouble x;
	const gchar *p;

	x = cx - text_units(text) * unit * 0.5;
	for (p = text; *p != '\0'; p++) {
		const gchar *strokes;
		gchar *end;
		gdouble v[4];
		guint n;

		strokes = strokes_of(*p);
		n = 0;
		while (strokes != NULL && *strokes != '\0') {
			v[n] = g_ascii_strtod(strokes, &end);
			if (end == strokes)
				break;
			strokes = end;
			if (++n == 4) {
				lf_map_canvas_draw_line(canvas, x + v[0] * unit, cy + (v[1] - 3.0) * unit,
				                        x + v[2] * unit, cy + (v[3] - 3.0) * unit, width, 0.0, rgba);
				n = 0;
			}
		}
		x += (*p == ' ' ? LETTER_SPACE : LETTER_ADVANCE) * unit;
	}
}

void
lf_map_ink_paint_region_names(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *regions,
	guint                 width,
	guint                 height,
	gint                  highlight
){
	/* per region: how many map pixels, their sum of x and y, their box */
	struct {
		guint64 count;
		guint64 sum_x;
		guint64 sum_y;
		guint   min_x;
		guint   max_x;
	} box[LF_MAPS_REGION_COUNT];
	guint8 ink[4];
	gdouble scale;
	guint x;
	guint y;
	guint r;

	g_return_if_fail(LF_IS_MAP_CANVAS(canvas));
	g_return_if_fail(transform != NULL);
	g_return_if_fail(regions != NULL);

	memset(box, 0, sizeof(box));
	for (r = 0; r < LF_MAPS_REGION_COUNT; r++)
		box[r].min_x = G_MAXUINT;
	for (y = 0; y < height; y++) {
		for (x = 0; x < width; x++) {
			guint8 region;

			region = regions[(gsize)y * width + x];
			if (region >= LF_MAPS_REGION_COUNT)
				continue;
			box[region].count++;
			box[region].sum_x += x;
			box[region].sum_y += y;
			box[region].min_x = MIN(box[region].min_x, x);
			box[region].max_x = MAX(box[region].max_x, x);
		}
	}
	scale = sqrt(transform->xx * transform->xx + transform->yx * transform->yx);
	lf_map_ink_get_color(LF_MAP_INK_FADED, ink);
	ink[3] = 200;
	for (r = 0; r < LF_MAPS_REGION_COUNT; r++) {
		const gchar *name;
		gdouble mx;
		gdouble my;
		gdouble sx;
		gdouble sy;
		gdouble sheet_width;
		gdouble unit;

		if (box[r].count < 12 || (highlight >= 0 && (guint)highlight != r))
			continue;
		name = lf_maps_file_get_region_name(r);
		if (name == NULL || name[0] == '\0')
			continue;
		mx = (gdouble)box[r].sum_x / (gdouble)box[r].count + 0.5;
		my = (gdouble)box[r].sum_y / (gdouble)box[r].count + 0.5;
		lf_map_transform_apply(transform, mx, my, &sx, &sy);
		/* the name spans about four fifths of the region's width, never smaller than a
		 * readable letter nor taller than a tenth of the sheet */
		sheet_width = (gdouble)(box[r].max_x - box[r].min_x + 1u) * scale;
		unit = CLAMP(sheet_width * 0.8 / MAX(text_units(name), 1.0), 0.8, 5.0);
		if (sheet_width < 10.0)
			continue;
		draw_lettered(canvas, name, sx, sy, unit, unit > 2.0 ? 1.4 : 1.0, ink);
	}
}

LfMapGlyph
lf_map_ink_place_glyph(LfLocationType location_type)
{
	switch (lf_map_place_filter_for_type(location_type)) {
	case LF_MAP_PLACE_TOWNS:
		return LF_MAP_GLYPH_SQUARE;
	case LF_MAP_PLACE_TAVERNS:
	case LF_MAP_PLACE_HOMES:
		return LF_MAP_GLYPH_HOUSE;
	case LF_MAP_PLACE_TEMPLES:
	case LF_MAP_PLACE_GRAVEYARDS:
		return LF_MAP_GLYPH_CROSS;
	case LF_MAP_PLACE_DUNGEONS:
		return LF_MAP_GLYPH_TRIANGLE;
	case LF_MAP_PLACE_COVENS:
		return LF_MAP_GLYPH_STAR;
	case LF_MAP_PLACE_NONE:
	case LF_MAP_PLACE_ALL:
	default:
		return LF_MAP_GLYPH_DOT;
	}
}

guint
lf_map_ink_place_band(LfLocationType location_type)
{
	switch (location_type) {
	case LF_LOCATION_TYPE_TOWN_CITY:
		return 0;
	case LF_LOCATION_TYPE_TOWN_HAMLET:
	case LF_LOCATION_TYPE_TOWN_VILLAGE:
	case LF_LOCATION_TYPE_RELIGION_TEMPLE:
	case LF_LOCATION_TYPE_DUNGEON_LABYRINTH:
	case LF_LOCATION_TYPE_DUNGEON_KEEP:
		return 1;
	default:
		return 2;
	}
}

guint
lf_map_ink_band_for_scale(gdouble scale)
{
	if (!(scale >= LF_MAP_INK_BAND_TOWNS))
		return 0;
	return scale >= LF_MAP_INK_BAND_ALL ? 2 : 1;
}

/* --- the floor plan --- */

static void
paint_cells(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfMapFloorPlan       *plan,
	guint                 floor
){
	const guint8 *cells;
	gfloat origin_x;
	gfloat origin_z;
	gfloat cell;
	guint cols;
	guint rows;
	guint n;
	guint r;
	guint c;

	cells = lf_map_floor_plan_get_cells(plan, floor, &n);
	if (cells == NULL)
		return;
	lf_map_floor_plan_get_grid(plan, &origin_x, &origin_z, &cols, &rows, &cell);
	for (r = 0; r < rows; r++) {
		for (c = 0; c < cols; c++) {
			const guint8 *ink;
			gdouble x0;
			gdouble y0;
			gdouble x1;
			gdouble y1;

			switch (cells[r * cols + c]) {
			case LF_MAP_FLOOR_CELL_FLOOR:
				ink = inks[LF_MAP_INK_FLOOR];
				break;
			case LF_MAP_FLOOR_CELL_DOOR:
				ink = inks[LF_MAP_INK_DOOR];
				break;
			case LF_MAP_FLOOR_CELL_WATER:
				ink = inks[LF_MAP_INK_WATER];
				break;
			default:
				continue;
			}
			lf_map_transform_apply(transform, (gdouble)origin_x + (gdouble)c * cell,
			                       (gdouble)origin_z + (gdouble)r * cell, &x0, &y0);
			lf_map_transform_apply(transform, (gdouble)origin_x + (gdouble)(c + 1) * cell,
			                       (gdouble)origin_z + (gdouble)(r + 1) * cell, &x1, &y1);
			lf_map_canvas_fill_rect(canvas, MIN(x0, x1), MIN(y0, y1), fabs(x1 - x0), fabs(y1 - y0), ink);
		}
	}
}

static void
paint_outline(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfMapFloorPlan       *plan,
	guint                 floor,
	const guint8         *ink,
	gdouble               width
){
	const gfloat *segments;
	guint n;
	guint i;

	segments = lf_map_floor_plan_get_outline(plan, floor, &n);
	for (i = 0; segments != NULL && i + 3 < n; i += 4) {
		gdouble x0;
		gdouble y0;
		gdouble x1;
		gdouble y1;

		lf_map_transform_apply(transform, segments[i], segments[i + 1], &x0, &y0);
		lf_map_transform_apply(transform, segments[i + 2], segments[i + 3], &x1, &y1);
		lf_map_canvas_draw_line(canvas, x0, y0, x1, y1, width, 0.0, ink);
	}
}

void
lf_map_ink_paint_floor(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfMapFloorPlan       *plan,
	guint                 floor,
	gboolean              others
){
	gdouble width;

	g_return_if_fail(LF_IS_MAP_CANVAS(canvas));
	g_return_if_fail(transform != NULL);
	g_return_if_fail(LF_IS_MAP_FLOOR_PLAN(plan));

	if (floor >= lf_map_floor_plan_get_floor_count(plan))
		return;
	/* the pen grows a little with the zoom: walls about 0.15 m thick */
	width = CLAMP(lf_map_transform_get_scale(transform) * 0.15, 1.0, 3.0);
	if (others && floor > 0)
		paint_outline(canvas, transform, plan, floor - 1, inks[LF_MAP_INK_FADED], 1.0);
	paint_cells(canvas, transform, plan, floor);
	paint_outline(canvas, transform, plan, floor, inks[LF_MAP_INK_LINE], width);
}

/* --- the inked 3D map --- */

/* the camera's rotation of an engine point about the pivot */
static void
view_space(
	const LfMapInkCamera *camera,
	const gfloat         *p,
	gdouble              *out_x,
	gdouble              *out_y,
	gdouble              *out_depth
){
	gdouble yaw;
	gdouble pitch;
	gdouble x;
	gdouble y;
	gdouble z;
	gdouble x1;
	gdouble z1;

	yaw = (gdouble)camera->yaw * G_PI / 180.0;
	pitch = (gdouble)CLAMP(camera->pitch, 1.0f, 90.0f) * G_PI / 180.0;
	x = (gdouble)p[0] - (gdouble)camera->pivot[0];
	y = (gdouble)p[1] - (gdouble)camera->pivot[1];
	z = (gdouble)p[2] - (gdouble)camera->pivot[2];
	/* turn about the vertical, then look down from the south at @pitch */
	x1 = cos(yaw) * x - sin(yaw) * z;
	z1 = sin(yaw) * x + cos(yaw) * z;
	*out_x = x1;
	*out_y = sin(pitch) * z1 - cos(pitch) * y;
	*out_depth = -sin(pitch) * y - cos(pitch) * z1;
}

void
lf_map_ink_camera_project(
	const LfMapInkCamera *camera,
	gdouble               sheet_width,
	gdouble               sheet_height,
	const gfloat         *position,
	gdouble              *out_x,
	gdouble              *out_y,
	gdouble              *out_depth
){
	gdouble x;
	gdouble y;
	gdouble depth;
	gdouble scale;

	g_return_if_fail(camera != NULL);
	g_return_if_fail(position != NULL);

	view_space(camera, position, &x, &y, &depth);
	scale = camera->scale > 0.0f && isfinite(camera->scale) ? (gdouble)camera->scale : 1.0;
	if (out_x != NULL)
		*out_x = sheet_width * 0.5 + x * scale;
	if (out_y != NULL)
		*out_y = sheet_height * 0.5 + y * scale;
	if (out_depth != NULL)
		*out_depth = depth;
}

/* a face's paper tone: floors pale, walls by how they face the light */
static void
face_tone(
	LfAutomapSurface  surface,
	const gdouble    *normal,
	guint8           *out_rgba
){
	gdouble l[3];
	gdouble length;
	gdouble lit;
	gdouble tone;
	guint k;

	if (surface == LF_AUTOMAP_SURFACE_WATER) {
		memcpy(out_rgba, inks[LF_MAP_INK_WATER], 4);
		out_rgba[3] = 255;
		return;
	}
	if (surface == LF_AUTOMAP_SURFACE_DOOR) {
		memcpy(out_rgba, inks[LF_MAP_INK_DOOR], 4);
		return;
	}
	length = sqrt(light_dir[0] * light_dir[0] + light_dir[1] * light_dir[1] + light_dir[2] * light_dir[2]);
	for (k = 0; k < 3; k++)
		l[k] = light_dir[k] / length;
	/* winding is unreliable: light both sides alike */
	lit = fabs(normal[0] * l[0] + normal[1] * l[1] + normal[2] * l[2]);
	tone = fabs(normal[1]) > 0.8 ? 0.98 : 0.62 + 0.30 * lit;
	out_rgba[0] = (guint8)CLAMP(238.0 * tone, 0.0, 255.0);
	out_rgba[1] = (guint8)CLAMP(222.0 * tone, 0.0, 255.0);
	out_rgba[2] = (guint8)CLAMP(182.0 * tone, 0.0, 255.0);
	out_rgba[3] = 255;
}

/* the depth / face buffers of one inked render */
typedef struct {
	guint     width;
	guint     height;
	gdouble  *depth;
	gint32   *face;     /* -1 for none */
	GArray   *normals;  /* gdouble[3] per drawn face */
	GArray   *tones;    /* guint8[4] per drawn face */
	GArray   *walls;    /* gboolean per drawn face */
} InkBuffers;

static void
raster(
	InkBuffers    *b,
	const gdouble *xy,
	const gdouble *depth,
	gint32         face
){
	gdouble min_x;
	gdouble max_x;
	gdouble min_y;
	gdouble max_y;
	gdouble area;
	gint x0;
	gint x1;
	gint y0;
	gint y1;
	gint x;
	gint y;

	area = (xy[2] - xy[0]) * (xy[5] - xy[1]) - (xy[3] - xy[1]) * (xy[4] - xy[0]);
	if (fabs(area) < 1e-9)
		return;
	min_x = MIN(xy[0], MIN(xy[2], xy[4]));
	max_x = MAX(xy[0], MAX(xy[2], xy[4]));
	min_y = MIN(xy[1], MIN(xy[3], xy[5]));
	max_y = MAX(xy[1], MAX(xy[3], xy[5]));
	x0 = (gint)MAX(floor(min_x), 0.0);
	y0 = (gint)MAX(floor(min_y), 0.0);
	x1 = (gint)MIN(ceil(max_x), (gdouble)b->width - 1.0);
	y1 = (gint)MIN(ceil(max_y), (gdouble)b->height - 1.0);
	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			gdouble px;
			gdouble py;
			gdouble w0;
			gdouble w1;
			gdouble w2;
			gdouble d;
			gsize i;

			px = (gdouble)x + 0.5;
			py = (gdouble)y + 0.5;
			w0 = ((xy[4] - xy[2]) * (py - xy[3]) - (xy[5] - xy[3]) * (px - xy[2])) / area;
			w1 = ((xy[0] - xy[4]) * (py - xy[5]) - (xy[1] - xy[5]) * (px - xy[4])) / area;
			w2 = 1.0 - w0 - w1;
			if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9)
				continue;
			d = w0 * depth[0] + w1 * depth[1] + w2 * depth[2];
			i = (gsize)y * b->width + (gsize)x;
			if (b->face[i] >= 0 && d >= b->depth[i])
				continue;
			b->depth[i] = d;
			b->face[i] = face;
		}
	}
}

/* whether the pen crosses between pixels @a and @b */
static gboolean
crease(
	InkBuffers *b,
	gsize       a,
	gsize       c
){
	const gdouble *na;
	const gdouble *nc;

	if ((b->face[a] < 0) != (b->face[c] < 0))
		return TRUE;
	if (b->face[a] < 0 || b->face[a] == b->face[c])
		return FALSE;
	if (fabs(b->depth[a] - b->depth[c]) > CREASE_DEPTH)
		return TRUE;
	na = &g_array_index(b->normals, gdouble, (gsize)b->face[a] * 3u);
	nc = &g_array_index(b->normals, gdouble, (gsize)b->face[c] * 3u);
	return fabs(na[0] * nc[0] + na[1] * nc[1] + na[2] * nc[2]) < CREASE_COS;
}

guint
lf_map_ink_paint_dungeon(
	LfMapCanvas          *canvas,
	LfAutomapGeometry    *geometry,
	LfAutomap            *automap,
	const LfMapInkCamera *camera
){
	InkBuffers b;
	const guint32 *segments;
	const guint8 *surfaces;
	gboolean filter;
	guint n_segments;
	guint n_surfaces;
	guint count;
	guint drawn;
	guint i;
	guint x;
	guint y;
	gdouble scale;

	g_return_val_if_fail(LF_IS_MAP_CANVAS(canvas), 0);
	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(geometry), 0);
	g_return_val_if_fail(automap == NULL || LF_IS_AUTOMAP(automap), 0);
	g_return_val_if_fail(camera != NULL, 0);

	b.width = lf_map_canvas_get_width(canvas);
	b.height = lf_map_canvas_get_height(canvas);
	b.depth = g_new(gdouble, (gsize)b.width * b.height);
	b.face = g_new(gint32, (gsize)b.width * b.height);
	memset(b.face, 0xff, sizeof(gint32) * (gsize)b.width * b.height);
	b.normals = g_array_new(FALSE, FALSE, sizeof(gdouble));
	b.tones = g_array_new(FALSE, FALSE, 4);
	b.walls = g_array_new(FALSE, FALSE, sizeof(gboolean));
	scale = camera->scale > 0.0f && isfinite(camera->scale) ? (gdouble)camera->scale : 1.0;

	/* --- pass one: every revealed face below the slice, depth-tested --- */
	filter = automap != NULL && lf_automap_get_geometry(automap) == geometry;
	segments = lf_automap_geometry_get_segments(geometry, &n_segments);
	surfaces = lf_automap_geometry_get_surfaces(geometry, &n_surfaces);
	count = lf_automap_geometry_get_triangle_count(geometry);
	drawn = 0;
	for (i = 0; i < count; i++) {
		gfloat corners[9];
		gfloat cut[18];
		gdouble normal[3];
		gdouble u[3];
		gdouble v[3];
		gdouble length;
		guint8 tone[4];
		guint pieces;
		guint piece;
		guint k;
		gint32 id;
		gboolean wall;
		LfAutomapSurface surface;

		if (filter && (i >= n_segments || !lf_automap_is_revealed(automap, segments[i])))
			continue;
		if (!lf_automap_geometry_get_triangle(geometry, i, corners, NULL, NULL))
			continue;
		surface = i < n_surfaces ? (LfAutomapSurface)surfaces[i] : LF_AUTOMAP_SURFACE_WALL;
		if (surface == LF_AUTOMAP_SURFACE_LADDER)
			surface = LF_AUTOMAP_SURFACE_WALL;
		pieces = lf_automap_clip_below(corners, camera->slice_y, cut);
		if (pieces == 0)
			continue;
		for (k = 0; k < 3; k++) {
			u[k] = (gdouble)corners[3 + k] - (gdouble)corners[k];
			v[k] = (gdouble)corners[6 + k] - (gdouble)corners[k];
		}
		normal[0] = u[1] * v[2] - u[2] * v[1];
		normal[1] = u[2] * v[0] - u[0] * v[2];
		normal[2] = u[0] * v[1] - u[1] * v[0];
		length = sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
		if (!(length > 1e-9))
			continue;
		for (k = 0; k < 3; k++)
			normal[k] /= length;
		face_tone(surface, normal, tone);
		wall = surface == LF_AUTOMAP_SURFACE_WALL && fabs(normal[1]) <= 0.8;
		id = (gint32)(b.normals->len / 3u);
		g_array_append_vals(b.normals, normal, 3);
		g_array_append_vals(b.tones, tone, 1);
		g_array_append_val(b.walls, wall);
		for (piece = 0; piece < pieces; piece++) {
			gdouble xy[6];
			gdouble depth[3];

			for (k = 0; k < 3; k++)
				lf_map_ink_camera_project(camera, (gdouble)b.width, (gdouble)b.height,
				                          &cut[piece * 9 + k * 3], &xy[k * 2], &xy[k * 2 + 1], &depth[k]);
			raster(&b, xy, depth, id);
		}
		drawn++;
	}

	/* --- the washes: faces in their tones, walls hatched --- */
	for (y = 0; y < b.height; y++) {
		for (x = 0; x < b.width; x++) {
			gsize idx = (gsize)y * b.width + x;
			guint8 tone[4];
			gint32 f;

			f = b.face[idx];
			if (f < 0)
				continue;
			memcpy(tone, &g_array_index(b.tones, guint8, (gsize)f * 4u), 4);
			if (g_array_index(b.walls, gboolean, (gsize)f) && ((x + y) % 4u) == 0u) {
				tone[0] = (guint8)(tone[0] * 0.72);
				tone[1] = (guint8)(tone[1] * 0.70);
				tone[2] = (guint8)(tone[2] * 0.66);
			}
			lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, tone);
		}
	}

	/* --- pass two: the pen along silhouettes, cuts and creases --- */
	for (y = 0; y < b.height; y++) {
		for (x = 0; x < b.width; x++) {
			gsize idx = (gsize)y * b.width + x;
			gboolean ink;

			ink = FALSE;
			if (x + 1 < b.width && crease(&b, idx, idx + 1))
				ink = TRUE;
			if (y + 1 < b.height && crease(&b, idx, idx + b.width))
				ink = TRUE;
			if (!ink)
				continue;
			/* ink the nearer side so a silhouette sits on the drawing */
			if (b.face[idx] < 0 && x + 1 < b.width && b.face[idx + 1] >= 0)
				lf_map_canvas_blend_pixel(canvas, (gint)x + 1, (gint)y, inks[LF_MAP_INK_LINE]);
			else if (b.face[idx] < 0 && y + 1 < b.height && b.face[idx + b.width] >= 0)
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y + 1, inks[LF_MAP_INK_LINE]);
			else
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, inks[LF_MAP_INK_LINE]);
			/* a heavier pen when zoomed in */
			if (scale > 6.0 && x + 1 < b.width)
				lf_map_canvas_blend_pixel(canvas, (gint)x + 1, (gint)y, inks[LF_MAP_INK_FADED]);
		}
	}

	g_free(b.depth);
	g_free(b.face);
	g_array_unref(b.normals);
	g_array_unref(b.tones);
	g_array_unref(b.walls);
	return drawn;
}

/* --- the town --- */

void
lf_map_ink_paint_town(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	const guint8         *layout,
	guint                 width,
	guint                 height,
	gsize                 n_bytes
){
	LfMapTransform inverse;
	guint sw;
	guint sh;
	guint x;
	guint y;

	g_return_if_fail(LF_IS_MAP_CANVAS(canvas));
	g_return_if_fail(transform != NULL);
	g_return_if_fail(layout != NULL);

	if (n_bytes != (gsize)width * height * 4u || width == 0 || height == 0 ||
	    !lf_map_transform_invert(transform, &inverse))
		return;
	sw = lf_map_canvas_get_width(canvas);
	sh = lf_map_canvas_get_height(canvas);
	for (y = 0; y < sh; y++) {
		for (x = 0; x < sw; x++) {
			const guint8 *p;
			guint8 wash[4];
			gdouble lx;
			gdouble ly;
			gdouble lum;
			gint cx;
			gint cy;
			gint n;
			gboolean edge;

			lf_map_transform_apply(&inverse, (gdouble)x + 0.5, (gdouble)y + 0.5, &lx, &ly);
			cx = (gint)floor(lx);
			cy = (gint)floor(ly);
			if (cx < 0 || cy < 0 || (guint)cx >= width || (guint)cy >= height)
				continue;
			p = &layout[((gsize)cy * width + (guint)cx) * 4u];
			if (p[3] == 0)
				continue;
			/* the building's colour as a sepia wash */
			lum = 0.30 * p[0] + 0.59 * p[1] + 0.11 * p[2];
			wash[0] = (guint8)CLAMP(lum * 0.55 + 70.0, 0.0, 255.0);
			wash[1] = (guint8)CLAMP(lum * 0.42 + 52.0, 0.0, 255.0);
			wash[2] = (guint8)CLAMP(lum * 0.25 + 36.0, 0.0, 255.0);
			wash[3] = 190;
			lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, wash);

			/* the outline where the next sheet pixel leaves the building */
			edge = FALSE;
			for (n = 0; n < 4 && !edge; n++) {
				gdouble ox;
				gdouble oy;
				gint nx;
				gint ny;

				ox = (n == 0) ? 1.0 : (n == 1) ? -1.0 : 0.0;
				oy = (n == 2) ? 1.0 : (n == 3) ? -1.0 : 0.0;
				lf_map_transform_apply(&inverse, (gdouble)x + 0.5 + ox, (gdouble)y + 0.5 + oy, &lx, &ly);
				nx = (gint)floor(lx);
				ny = (gint)floor(ly);
				if (nx < 0 || ny < 0 || (guint)nx >= width || (guint)ny >= height ||
				    layout[((gsize)ny * width + (guint)nx) * 4u + 3u] == 0)
					edge = TRUE;
			}
			if (edge)
				lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, inks[LF_MAP_INK_LINE]);
		}
	}
}

/* --- markers --- */

void
lf_map_ink_paint_marker(
	LfMapCanvas     *canvas,
	LfMapMarkerKind  kind,
	gdouble          x,
	gdouble          y,
	gdouble          size,
	gdouble          heading
){
	const guint8 *line;

	g_return_if_fail(LF_IS_MAP_CANVAS(canvas));

	line = inks[LF_MAP_INK_LINE];
	switch (kind) {
	case LF_MAP_MARKER_PLAYER: {
		gdouble a;
		gdouble xy[6];

		/* an arrow along the heading, clockwise from up */
		a = heading * G_PI / 180.0;
		xy[0] = x + sin(a) * size * 0.75;
		xy[1] = y - cos(a) * size * 0.75;
		xy[2] = x + sin(a + 2.5) * size * 0.5;
		xy[3] = y - cos(a + 2.5) * size * 0.5;
		xy[4] = x + sin(a - 2.5) * size * 0.5;
		xy[5] = y - cos(a - 2.5) * size * 0.5;
		lf_map_canvas_fill_triangle(canvas, xy, inks[LF_MAP_INK_PLAYER]);
		lf_map_canvas_draw_line(canvas, xy[0], xy[1], xy[2], xy[3], 1.0, 0.0, line);
		lf_map_canvas_draw_line(canvas, xy[2], xy[3], xy[4], xy[5], 1.0, 0.0, line);
		lf_map_canvas_draw_line(canvas, xy[4], xy[5], xy[0], xy[1], 1.0, 0.0, line);
		break;
	}
	case LF_MAP_MARKER_QUEST:
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_DIAMOND, x, y, size, inks[LF_MAP_INK_QUEST], line);
		break;
	case LF_MAP_MARKER_PIN:
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_FLAG, x, y, size, inks[LF_MAP_INK_PIN], line);
		break;
	case LF_MAP_MARKER_NOTE:
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_DOT, x, y, size * 0.6, inks[LF_MAP_INK_NOTE], line);
		break;
	case LF_MAP_MARKER_ENTRANCE:
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_SQUARE, x, y, size * 0.7, inks[LF_MAP_INK_ENTRANCE],
		                         line);
		break;
	case LF_MAP_MARKER_PARTY:
		/* M16 (U16.3): a group member, a dot in the player's colour */
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_DOT, x, y, size * 0.7, inks[LF_MAP_INK_PLAYER], line);
		break;
	case LF_MAP_MARKER_CUSTOM:
	default:
		lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_RING, x, y, size, inks[LF_MAP_INK_SELECTION], NULL);
		break;
	}
}

/* --- the sheet --- */

gboolean
lf_map_ink_get_camera(
	LfMapModel     *model,
	gdouble         sheet_width,
	gdouble         sheet_height,
	LfMapInkCamera *out_camera
){
	LfAutomapGeometry *geometry;
	gfloat min[3];
	gfloat max[3];
	gfloat feet[3];
	gdouble cx;
	gdouble cz;
	gdouble span;

	g_return_val_if_fail(LF_IS_MAP_MODEL(model), FALSE);
	g_return_val_if_fail(out_camera != NULL, FALSE);

	geometry = lf_map_model_get_geometry(model);
	if (geometry == NULL || !lf_automap_geometry_get_bounds(geometry, min, max))
		return FALSE;
	lf_map_model_get_ink_angles(model, &out_camera->yaw, &out_camera->pitch);
	lf_map_model_get_centre(model, LF_MAP_TAB_DUNGEON, &cx, &cz);
	out_camera->pivot[0] = (gfloat)cx;
	out_camera->pivot[2] = (gfloat)cz;
	if (lf_map_model_get_player(model, NULL, NULL, feet)) {
		out_camera->pivot[1] = feet[1];
		out_camera->slice_y = feet[1] + SLICE_ABOVE;
	} else {
		out_camera->pivot[1] = (min[1] + max[1]) * 0.5f;
		out_camera->slice_y = max[1] + 1.0f;
	}
	/* the level's diagonal fits whatever the turn */
	span = hypot((gdouble)(max[0] - min[0]), (gdouble)(max[2] - min[2]));
	out_camera->scale = (gfloat)(lf_map_transform_fit_scale(MAX(span, 1.0), MAX(span, 1.0), sheet_width,
	                                                        sheet_height, 6.0) *
	                             lf_map_model_get_zoom(model, LF_MAP_TAB_DUNGEON));
	return TRUE;
}

/* the places of the world or region tab */
static void
paint_places(
	LfMapModel           *model,
	LfMapTab              tab,
	LfMapCanvas          *canvas,
	const LfMapTransform *transform
){
	const LfMapPlace *places;
	gint region;
	gdouble size;
	gdouble scale;
	guint band;
	guint lowest;
	guint n;
	guint i;

	places = lf_map_model_get_places(model, &n);
	region = tab == LF_MAP_TAB_REGION ? lf_map_model_get_region(model) : -1;
	scale = lf_map_transform_get_scale(transform);
	size = CLAMP(scale * 0.9, 2.0, 7.0);
	/* the band drawn is at least the lowest the shown places reach, so a
	 * filter without cities still shows its places far out */
	band = lf_map_ink_band_for_scale(scale);
	lowest = 2;
	for (i = 0; places != NULL && i < n && lowest > band; i++) {
		if (lf_map_model_place_shown(model, i, region))
			lowest = MIN(lowest, lf_map_ink_place_band(places[i].location_type));
	}
	band = MAX(band, lowest);
	for (i = 0; places != NULL && i < n; i++) {
		gdouble x;
		gdouble y;
		gdouble s;

		if (!lf_map_model_place_shown(model, i, region))
			continue;
		/* zoom bands: far out the cities only, closer the towns and the
		 * great dungeons, close in everything (the selection always) */
		if ((gint)i != lf_map_model_get_selected(model) && lf_map_ink_place_band(places[i].location_type) > band)
			continue;
		lf_map_transform_apply(transform, (gdouble)places[i].map_x + 0.5, (gdouble)places[i].map_y + 0.5,
		                       &x, &y);
		if (x < -8.0 || y < -8.0 || x > (gdouble)lf_map_canvas_get_width(canvas) + 8.0 ||
		    y > (gdouble)lf_map_canvas_get_height(canvas) + 8.0)
			continue;
		s = places[i].location_type == LF_LOCATION_TYPE_TOWN_CITY ? size * 1.4 : size;
		lf_map_canvas_draw_glyph(canvas, lf_map_ink_place_glyph(places[i].location_type), x, y, s,
		                         inks[LF_MAP_INK_PLACE], size >= 4.0 ? inks[LF_MAP_INK_LINE] : NULL);
		if ((gint)i == lf_map_model_get_selected(model))
			lf_map_canvas_draw_glyph(canvas, LF_MAP_GLYPH_RING, x, y, s * 2.4 + 4.0,
			                         inks[LF_MAP_INK_SELECTION], NULL);
	}
}

/*
 * The roads (M10 U10.5): the visible map rectangle comes from the
 * inverse transform of the sheet's corners; each pixel there draws the
 * edges leaving it to the east, south-east, south and south-west (the
 * masks are symmetric, so the other four are its neighbours' strokes).
 */
guint
lf_map_ink_paint_roads(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfRoadNetwork        *roads
){
	static const struct {
		guint8 bit;
		gint   dx;
		gint   dy;
	} dirs[] = {
		{ LF_ROAD_DIR_E, 1, 0 }, { LF_ROAD_DIR_SE, 1, 1 },
		{ LF_ROAD_DIR_S, 0, 1 }, { LF_ROAD_DIR_SW, -1, 1 }
	};
	LfMapTransform inverse;
	gdouble corners[4][2];
	gdouble min_x;
	gdouble min_y;
	gdouble max_x;
	gdouble max_y;
	gdouble scale;
	gdouble sw;
	gdouble sh;
	gboolean with_tracks;
	guint drawn;
	gint x0;
	gint y0;
	gint x1;
	gint y1;
	gint x;
	gint y;
	guint k;
	guint d;

	g_return_val_if_fail(LF_IS_MAP_CANVAS(canvas), 0);
	g_return_val_if_fail(transform != NULL, 0);
	g_return_val_if_fail(LF_IS_ROAD_NETWORK(roads), 0);

	if (!lf_map_transform_invert(transform, &inverse))
		return 0;
	sw = (gdouble)lf_map_canvas_get_width(canvas);
	sh = (gdouble)lf_map_canvas_get_height(canvas);
	lf_map_transform_apply(&inverse, 0.0, 0.0, &corners[0][0], &corners[0][1]);
	lf_map_transform_apply(&inverse, sw, 0.0, &corners[1][0], &corners[1][1]);
	lf_map_transform_apply(&inverse, 0.0, sh, &corners[2][0], &corners[2][1]);
	lf_map_transform_apply(&inverse, sw, sh, &corners[3][0], &corners[3][1]);
	min_x = max_x = corners[0][0];
	min_y = max_y = corners[0][1];
	for (k = 1; k < 4; k++) {
		min_x = MIN(min_x, corners[k][0]);
		max_x = MAX(max_x, corners[k][0]);
		min_y = MIN(min_y, corners[k][1]);
		max_y = MAX(max_y, corners[k][1]);
	}
	/* one pixel of margin so strokes entering the view are drawn */
	x0 = MAX(0, (gint)floor(min_x) - 1);
	y0 = MAX(0, (gint)floor(min_y) - 1);
	x1 = MIN(999, (gint)ceil(max_x) + 1);
	y1 = MIN(499, (gint)ceil(max_y) + 1);
	scale = lf_map_transform_get_scale(transform);
	/* the tracks join the roads only from the zoom band where villages
	 * and taverns show (lf_map_ink_band_for_scale()): over the whole bay
	 * thousands of tracks would hide the land */
	with_tracks = scale >= 1.5;
	drawn = 0;

	for (y = y0; y <= y1; y++) {
		for (x = x0; x <= x1; x++) {
			guint8 road;
			guint8 track;
			gdouble ax;
			gdouble ay;

			road = lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_ROAD);
			track = with_tracks ? lf_road_network_get_mask(roads, x, y, LF_ROAD_KIND_TRACK) : 0;
			if (road == 0 && track == 0)
				continue;
			lf_map_transform_apply(transform, (gdouble)x + 0.5, (gdouble)y + 0.5, &ax, &ay);
			for (d = 0; d < G_N_ELEMENTS(dirs); d++) {
				gboolean is_road;
				gdouble bx;
				gdouble by;

				is_road = (road & dirs[d].bit) != 0;
				if (!is_road && (track & dirs[d].bit) == 0)
					continue;
				lf_map_transform_apply(transform, (gdouble)(x + dirs[d].dx) + 0.5,
				                       (gdouble)(y + dirs[d].dy) + 0.5, &bx, &by);
				if (is_road)
					lf_map_canvas_draw_line(canvas, ax, ay, bx, by, CLAMP(scale * 0.45, 0.8, 3.0),
					                        0.0, inks[LF_MAP_INK_ROAD]);
				else
					lf_map_canvas_draw_line(canvas, ax, ay, bx, by, CLAMP(scale * 0.3, 1.0, 2.0),
					                        CLAMP(scale * 0.6, 2.0, 6.0), inks[LF_MAP_INK_TRACK]);
				drawn++;
			}
		}
	}
	return drawn;
}

/*
 * The weather (M14 U14.2): the inverse transform takes each sheet pixel
 * back to a map pixel; the colours are lf_atmosphere_paint_weather()'s.
 */
guint
lf_map_ink_paint_weather(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	LfAtmosphere         *atmosphere,
	LfWorldSeason         season,
	gint64                day
){
	LfMapTransform inverse;
	gfloat wind;
	guint painted;
	guint w;
	guint h;
	guint x;
	guint y;

	g_return_val_if_fail(LF_IS_MAP_CANVAS(canvas), 0);
	g_return_val_if_fail(transform != NULL, 0);
	g_return_val_if_fail(LF_IS_ATMOSPHERE(atmosphere), 0);

	if (!lf_map_transform_invert(transform, &inverse))
		return 0;
	lf_atmosphere_get_wind(atmosphere, day, NULL, NULL, &wind);
	w = lf_map_canvas_get_width(canvas);
	h = lf_map_canvas_get_height(canvas);
	painted = 0;
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			guint8 rgba[4];
			gdouble mx;
			gdouble my;
			gfloat m;
			gfloat st;
			gfloat cover;

			lf_map_transform_apply(&inverse, (gdouble)x + 0.5, (gdouble)y + 0.5, &mx, &my);
			if (mx < 0.0 || my < 0.0 || mx >= 1000.0 || my >= 500.0)
				continue;
			m = lf_atmosphere_get_moisture_at(atmosphere, mx, my);
			st = lf_atmosphere_get_storm_at(atmosphere, mx, my);
			cover = CLAMP((m - 0.30f) / 0.40f, 0.0f, 1.0f);
			switch (lf_atmosphere_weather_from(m, st, wind, LF_CLIMATE_WOODLANDS, season)) {
			case LF_WEATHER_TYPE_THUNDER:
				rgba[0] = 96; rgba[1] = 52; rgba[2] = 140; rgba[3] = 150;
				break;
			case LF_WEATHER_TYPE_RAIN:
				rgba[0] = 52; rgba[1] = 92; rgba[2] = 176;
				rgba[3] = (guint8)(90.0f + 60.0f * MIN(1.0f, (m - 0.6f) / 0.3f));
				break;
			case LF_WEATHER_TYPE_SNOW:
				rgba[0] = 190; rgba[1] = 228; rgba[2] = 246; rgba[3] = 150;
				break;
			default:
				if (cover <= 0.05f)
					continue;
				rgba[0] = 250; rgba[1] = 250; rgba[2] = 250; rgba[3] = (guint8)(80.0f * cover);
				break;
			}
			lf_map_canvas_blend_pixel(canvas, (gint)x, (gint)y, rgba);
			painted++;
		}
	}
	return painted;
}

/*
 * The sea lanes (M15 U15.2): each lane a dashed stroke from port to
 * port, as wide as a road.
 */
guint
lf_map_ink_paint_sea_lanes(
	LfMapCanvas          *canvas,
	const LfMapTransform *transform,
	GArray               *segments
){
	gdouble scale;
	guint drawn;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_CANVAS(canvas), 0);
	g_return_val_if_fail(transform != NULL, 0);
	g_return_val_if_fail(segments != NULL, 0);

	scale = lf_map_transform_get_scale(transform);
	drawn = 0;
	for (i = 0; i + 3 < segments->len; i += 4) {
		gdouble ax;
		gdouble ay;
		gdouble bx;
		gdouble by;

		lf_map_transform_apply(transform, g_array_index(segments, gdouble, i), g_array_index(segments, gdouble, i + 1),
		                       &ax, &ay);
		lf_map_transform_apply(transform, g_array_index(segments, gdouble, i + 2),
		                       g_array_index(segments, gdouble, i + 3), &bx, &by);
		lf_map_canvas_draw_line(canvas, ax, ay, bx, by, CLAMP(scale * 0.4, 1.0, 2.5), CLAMP(scale * 1.2, 4.0, 10.0),
		                        inks[LF_MAP_INK_SEA_LANE]);
		drawn++;
	}
	return drawn;
}

guint
lf_map_ink_paint_sheet(
	LfMapModel  *model,
	LfMapTab     tab,
	LfMapCanvas *canvas
){
	LfMapTransform transform;
	LfMapInkCamera camera;
	GPtrArray *markers;
	gboolean inked;
	gdouble w;
	gdouble h;
	gdouble size;
	guint drawn;
	guint pass;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_MODEL(model), 0);
	g_return_val_if_fail(LF_IS_MAP_CANVAS(canvas), 0);

	w = (gdouble)lf_map_canvas_get_width(canvas);
	h = (gdouble)lf_map_canvas_get_height(canvas);
	lf_map_canvas_paint_parchment(canvas, 1213u + (guint)tab * 7u);
	lf_map_model_get_transform(model, tab, w, h, &transform);
	inked = FALSE;

	/* --- the tab's own ink --- */
	switch (tab) {
	case LF_MAP_TAB_WORLD:
	case LF_MAP_TAB_REGION: {
		const guint8 *regions;
		guint rw;
		guint rh;

		regions = lf_map_model_get_regions(model, &rw, &rh);
		if (regions != NULL) {
			gint highlighted;

			highlighted = tab == LF_MAP_TAB_REGION ? lf_map_model_get_region(model) : -1;
			lf_map_ink_paint_world(canvas, &transform, regions, rw, rh, (gsize)rw * rh, highlighted);
			/* G7: the regions' names, lettered with our own strokes (the selected
			 * region's only on its tab) */
			lf_map_ink_paint_region_names(canvas, &transform, regions, rw, rh, highlighted);
		}
		/* M10 (U10.5): U10.2's roads and tracks, under the places */
		if (lf_map_model_get_roads(model) != NULL)
			lf_map_ink_paint_roads(canvas, &transform, lf_map_model_get_roads(model));
		/* M14 (U14.2): the weather fronts over the land and the roads */
		{
			LfAtmosphere *weather;
			LfWorldSeason season;
			gint64 day;

			weather = lf_map_model_get_weather(model, &season, &day);
			if (weather != NULL)
				lf_map_ink_paint_weather(canvas, &transform, weather, season, day);
		}
		/* M15 (U15.2): the sea lanes, dashed */
		if (lf_map_model_get_sea_lanes(model) != NULL)
			lf_map_ink_paint_sea_lanes(canvas, &transform, lf_map_model_get_sea_lanes(model));
		paint_places(model, tab, canvas, &transform);
		break;
	}
	case LF_MAP_TAB_TOWN: {
		LfExteriorAutomap *town;

		town = lf_map_model_get_town(model);
		if (town != NULL) {
			g_autoptr(GBytes) layout = NULL;
			guint lw;
			guint lh;
			gsize n;
			const guint8 *data;

			lf_exterior_automap_get_image_size(town, &lw, &lh);
			layout = lf_exterior_automap_render(town, FALSE);
			data = layout != NULL ? (const guint8 *)g_bytes_get_data(layout, &n) : NULL;
			if (data != NULL)
				lf_map_ink_paint_town(canvas, &transform, data, lw, lh, n);
		}
		break;
	}
	case LF_MAP_TAB_DUNGEON:
		if (lf_map_model_get_dungeon_style(model) == LF_DUNGEON_MAP_STYLE_FLOOR) {
			LfMapFloorPlan *plan;
			gint floor;

			plan = lf_map_model_get_floor_plan(model);
			floor = lf_map_model_get_floor(model);
			if (plan != NULL && floor >= 0)
				lf_map_ink_paint_floor(canvas, &transform, plan, (guint)floor, TRUE);
		} else if (lf_map_model_get_dungeon_style(model) == LF_DUNGEON_MAP_STYLE_INKED &&
		           lf_map_ink_get_camera(model, w, h, &camera)) {
			lf_map_ink_paint_dungeon(canvas, lf_map_model_get_geometry(model),
			                         lf_map_model_get_automap(model), &camera);
			inked = TRUE;
		}
		break;
	default:
		break;
	}

	/* --- the markers: the player's last, on top --- */
	markers = lf_map_model_get_markers(model);
	size = CLAMP(MIN(w, h) / 28.0, 5.0, 14.0);
	drawn = 0;
	for (pass = 0; pass < 2; pass++) {
		for (i = 0; i < markers->len; i++) {
			const LfMapMarker *m = (const LfMapMarker *)g_ptr_array_index(markers, i);
			gdouble sx;
			gdouble sy;
			gdouble px;
			gdouble py;

			if ((pass == 1) != (m->kind == LF_MAP_MARKER_PLAYER))
				continue;
			if (!lf_map_model_marker_point(model, m, tab, &px, &py))
				continue;
			if (inked)
				lf_map_ink_camera_project(&camera, w, h, m->position, &sx, &sy, NULL);
			else
				lf_map_transform_apply(&transform, px, py, &sx, &sy);
			if (sx < -size || sy < -size || sx > w + size || sy > h + size)
				continue;
			lf_map_ink_paint_marker(canvas, m->kind, sx, sy, size,
			                        (gdouble)m->heading - (inked ? (gdouble)camera.yaw : 0.0));
			drawn++;
		}
	}

	/* --- the ruled frame --- */
	lf_map_canvas_draw_line(canvas, 1.5, 1.5, w - 1.5, 1.5, 1.0, 0.0, inks[LF_MAP_INK_LINE]);
	lf_map_canvas_draw_line(canvas, w - 1.5, 1.5, w - 1.5, h - 1.5, 1.0, 0.0, inks[LF_MAP_INK_LINE]);
	lf_map_canvas_draw_line(canvas, w - 1.5, h - 1.5, 1.5, h - 1.5, 1.0, 0.0, inks[LF_MAP_INK_LINE]);
	lf_map_canvas_draw_line(canvas, 1.5, h - 1.5, 1.5, 1.5, 1.0, 0.0, inks[LF_MAP_INK_LINE]);
	return drawn;
}
