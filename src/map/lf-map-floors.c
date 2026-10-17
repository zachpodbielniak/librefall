/*
 * lf-map-floors.c - the 2D floor plans of a dungeon or interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Re-derived from the behaviour Daggerfall Online describes for its
 * floor-based dungeon map (EM3, "Floors, which Daggerfall does not
 * have": storeys from level faces with two thresholds, area-weighted
 * heights, ramps belonging to the storeys they join, the plan as the
 * outline of the covered cells); written natively over librefall's
 * automap geometry, no code taken.  Classic winding cannot tell a floor
 * from a ceiling, so the headroom above and below a level face decides
 * (two ray casts through the geometry's BVH), the winding only breaking
 * a tie.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

/* ray casts start this far off the face so a coplanar twin is not hit */
#define RAY_OFFSET   (0.15f)
#define RAY_LENGTH   (200.0f)

/* a face whose height range comes this close to a storey is drawn on it */
#define STOREY_SLACK (0.6f)

/* a door stands on the storeys within this height of its bottom */
#define DOOR_REACH   (2.5f)

G_DEFINE_ENUM_TYPE(LfMapFloorCell, lf_map_floor_cell,
	G_DEFINE_ENUM_VALUE(LF_MAP_FLOOR_CELL_EMPTY, "empty"),
	G_DEFINE_ENUM_VALUE(LF_MAP_FLOOR_CELL_FLOOR, "floor"),
	G_DEFINE_ENUM_VALUE(LF_MAP_FLOOR_CELL_DOOR, "door"),
	G_DEFINE_ENUM_VALUE(LF_MAP_FLOOR_CELL_WATER, "water"))

struct _LfMapFloorPlan {
	GObject    parent_instance;

	GArray    *floors;    /* LfMapFloor, lowest first */
	GPtrArray *cells;     /* guint8[cols * rows] per storey */
	GPtrArray *outlines;  /* GArray of gfloat per storey */
	gfloat     origin_x;
	gfloat     origin_z;
	gfloat     cell;
	guint      cols;
	guint      rows;
	guint      source_faces;
};

G_DEFINE_FINAL_TYPE(LfMapFloorPlan, lf_map_floor_plan, G_TYPE_OBJECT)

/* what one face of the geometry is to the plan */
typedef struct {
	gfloat   corners[9];
	gfloat   centroid[3];
	gfloat   area;
	gfloat   min_y;
	gfloat   max_y;
	guint8   cell;      /* the LfMapFloorCell it marks */
	gboolean vertical;  /* a door's slab: its edges mark cells */
	gboolean voter;     /* a level floor face */
} Face;

/* --- object --- */

static void
lf_map_floor_plan_finalize(GObject *object)
{
	LfMapFloorPlan *self;

	self = LF_MAP_FLOOR_PLAN(object);
	g_array_unref(self->floors);
	g_ptr_array_unref(self->cells);
	g_ptr_array_unref(self->outlines);

	G_OBJECT_CLASS(lf_map_floor_plan_parent_class)->finalize(object);
}

static void
lf_map_floor_plan_class_init(LfMapFloorPlanClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_map_floor_plan_finalize;
}

static void
lf_map_floor_plan_init(LfMapFloorPlan *self)
{
	self->floors = g_array_new(FALSE, TRUE, sizeof(LfMapFloor));
	self->cells = g_ptr_array_new_with_free_func(g_free);
	self->outlines = g_ptr_array_new_with_free_func((GDestroyNotify)g_array_unref);
	self->cell = LF_MAP_FLOOR_CELL_SIZE;
}

/* --- classification --- */

/* the distance to the first face straight up (@dir 1) or down (-1), or
 * G_MAXFLOAT when nothing is there */
static gfloat
clearance(
	LfAutomapGeometry *geometry,
	const gfloat      *centroid,
	gfloat             dir
){
	gfloat origin[3];
	gfloat direction[3];
	gfloat distance;

	origin[0] = centroid[0];
	origin[1] = centroid[1] + dir * RAY_OFFSET;
	origin[2] = centroid[2];
	direction[0] = 0.0f;
	direction[1] = dir;
	direction[2] = 0.0f;
	if (!lf_automap_geometry_raycast(geometry, origin, direction, RAY_LENGTH, NULL, &distance))
		return G_MAXFLOAT;
	return distance + RAY_OFFSET;
}

/*
 * is_floor_face:
 * A level face is a floor when a body fits above it.  Open space below
 * and nothing above is the roof of a closed room (dungeons and
 * interiors have no sky); nothing at all below is the ground.  When
 * both sides are open or both are cramped the winding breaks the tie
 * (it is right more often than not).
 */
static gboolean
is_floor_face(
	LfAutomapGeometry *geometry,
	const Face        *face,
	gfloat             winding_up
){
	gfloat up;
	gfloat down;
	gboolean up_open;
	gboolean down_open;

	up = clearance(geometry, face->centroid, 1.0f);
	down = clearance(geometry, face->centroid, -1.0f);
	if (down == G_MAXFLOAT)
		return TRUE;
	if (up == G_MAXFLOAT)
		return FALSE;
	up_open = up >= LF_MAP_FLOOR_HEADROOM;
	down_open = down >= LF_MAP_FLOOR_HEADROOM;
	if (up_open && !down_open)
		return TRUE;
	if (!up_open && down_open)
		return FALSE;
	return winding_up > 0.0f;
}

/* reads one face; FALSE for a degenerate one or one the plan ignores */
static gboolean
read_face(
	LfAutomapGeometry *geometry,
	guint              index,
	gfloat             level_ny,
	gfloat             walk_ny,
	Face              *face
){
	LfAutomapSurface surface;
	gfloat u[3];
	gfloat v[3];
	gfloat n[3];
	gfloat length;
	gfloat ny;
	guint k;

	if (!lf_automap_geometry_get_triangle(geometry, index, face->corners, &surface, NULL))
		return FALSE;
	for (k = 0; k < 3; k++) {
		u[k] = face->corners[3 + k] - face->corners[k];
		v[k] = face->corners[6 + k] - face->corners[k];
	}
	n[0] = u[1] * v[2] - u[2] * v[1];
	n[1] = u[2] * v[0] - u[0] * v[2];
	n[2] = u[0] * v[1] - u[1] * v[0];
	length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 1e-6f) || !isfinite(length))
		return FALSE;
	ny = fabsf(n[1]) / length;
	face->area = length * 0.5f;
	for (k = 0; k < 3; k++)
		face->centroid[k] = (face->corners[k] + face->corners[3 + k] + face->corners[6 + k]) / 3.0f;
	face->min_y = MIN(face->corners[1], MIN(face->corners[4], face->corners[7]));
	face->max_y = MAX(face->corners[1], MAX(face->corners[4], face->corners[7]));
	face->vertical = FALSE;
	face->voter = FALSE;

	if (surface == LF_AUTOMAP_SURFACE_DOOR) {
		face->cell = LF_MAP_FLOOR_CELL_DOOR;
		face->vertical = ny < walk_ny;
		return TRUE;
	}
	if (surface == LF_AUTOMAP_SURFACE_LADDER || ny < walk_ny)
		return FALSE;
	face->cell = surface == LF_AUTOMAP_SURFACE_WATER ? LF_MAP_FLOOR_CELL_WATER
	                                                  : LF_MAP_FLOOR_CELL_FLOOR;
	if (ny >= level_ny) {
		/* a level face: a floor votes, a ceiling is not drawn at all */
		if (!is_floor_face(geometry, face, n[1]))
			return FALSE;
		face->voter = TRUE;
	}
	return TRUE;
}

static gint
compare_height(
	gconstpointer a,
	gconstpointer b
){
	const Face *fa;
	const Face *fb;

	fa = *(const Face * const *)a;
	fb = *(const Face * const *)b;
	if (fa->centroid[1] < fb->centroid[1])
		return -1;
	return fa->centroid[1] > fb->centroid[1] ? 1 : 0;
}

/*
 * cluster:
 * The storeys of the voters (sorted by height): a gap wider than
 * LF_MAP_FLOOR_MIN_GAP starts a new one; heights are area-weighted.
 */
static void
cluster(
	LfMapFloorPlan *self,
	GPtrArray      *voters
){
	gdouble sum;
	gdouble weight;
	gfloat last;
	guint i;

	if (voters->len == 0)
		return;
	g_ptr_array_sort(voters, compare_height);
	sum = 0.0;
	weight = 0.0;
	last = ((Face *)g_ptr_array_index(voters, 0))->centroid[1];
	for (i = 0; i <= voters->len; i++) {
		Face *face;

		face = i < voters->len ? (Face *)g_ptr_array_index(voters, i) : NULL;
		if (face == NULL || face->centroid[1] - last > LF_MAP_FLOOR_MIN_GAP) {
			LfMapFloor floor;

			memset(&floor, 0, sizeof(floor));
			floor.height = weight > 0.0 ? (gfloat)(sum / weight) : last;
			floor.area = (gfloat)weight;
			g_array_append_val(self->floors, floor);
			sum = 0.0;
			weight = 0.0;
		}
		if (face == NULL)
			break;
		sum += (gdouble)face->centroid[1] * (gdouble)face->area;
		weight += (gdouble)face->area;
		last = face->centroid[1];
	}
}

/* --- rasterising --- */

static void
mark(
	LfMapFloorPlan *self,
	guint8         *cells,
	gint            col,
	gint            row,
	guint8          value
){
	guint8 *cell;

	if (col < 0 || row < 0 || (guint)col >= self->cols || (guint)row >= self->rows)
		return;
	cell = &cells[(guint)row * self->cols + (guint)col];
	/* a door outranks water, water outranks floor */
	if (value > *cell)
		*cell = value;
}

static void
mark_point(
	LfMapFloorPlan *self,
	guint8         *cells,
	gfloat          x,
	gfloat          z,
	guint8          value
){
	mark(self, cells, (gint)floorf((x - self->origin_x) / self->cell),
	     (gint)floorf((z - self->origin_z) / self->cell), value);
}

/* the XZ edge function of the segment a -> b at p */
static gfloat
edge(
	gfloat ax,
	gfloat az,
	gfloat bx,
	gfloat bz,
	gfloat px,
	gfloat pz
){
	return (bx - ax) * (pz - az) - (bz - az) * (px - ax);
}

/*
 * raster_face:
 * Cells whose centres lie inside the face's XZ footprint, plus the cells
 * along its edges (thin faces and door slabs mark at least those).
 */
static void
raster_face(
	LfMapFloorPlan *self,
	guint8         *cells,
	const Face     *face
){
	const gfloat *c;
	gfloat min_x;
	gfloat max_x;
	gfloat min_z;
	gfloat max_z;
	gfloat area;
	gint col0;
	gint col1;
	gint row0;
	gint row1;
	gint col;
	gint row;
	guint e;

	c = face->corners;
	/* the edges: sampled at half a cell */
	for (e = 0; e < 3; e++) {
		const gfloat *a;
		const gfloat *b;
		gfloat length;
		guint steps;
		guint s;

		a = &c[e * 3];
		b = &c[((e + 1) % 3) * 3];
		length = hypotf(b[0] - a[0], b[2] - a[2]);
		steps = (guint)ceilf(length / (self->cell * 0.5f)) + 1u;
		steps = MIN(steps, 100000u);
		for (s = 0; s <= steps; s++) {
			gfloat t;

			t = (gfloat)s / (gfloat)steps;
			mark_point(self, cells, a[0] + (b[0] - a[0]) * t, a[2] + (b[2] - a[2]) * t, face->cell);
		}
	}
	if (face->vertical)
		return;

	area = edge(c[0], c[2], c[3], c[5], c[6], c[8]);
	if (fabsf(area) < 1e-9f)
		return;
	min_x = MIN(c[0], MIN(c[3], c[6]));
	max_x = MAX(c[0], MAX(c[3], c[6]));
	min_z = MIN(c[2], MIN(c[5], c[8]));
	max_z = MAX(c[2], MAX(c[5], c[8]));
	col0 = (gint)floorf((min_x - self->origin_x) / self->cell);
	col1 = (gint)floorf((max_x - self->origin_x) / self->cell);
	row0 = (gint)floorf((min_z - self->origin_z) / self->cell);
	row1 = (gint)floorf((max_z - self->origin_z) / self->cell);
	for (row = MAX(row0, 0); row <= row1 && row < (gint)self->rows; row++) {
		for (col = MAX(col0, 0); col <= col1 && col < (gint)self->cols; col++) {
			gfloat px;
			gfloat pz;
			gfloat w0;
			gfloat w1;
			gfloat w2;

			px = self->origin_x + ((gfloat)col + 0.5f) * self->cell;
			pz = self->origin_z + ((gfloat)row + 0.5f) * self->cell;
			w0 = edge(c[3], c[5], c[6], c[8], px, pz);
			w1 = edge(c[6], c[8], c[0], c[2], px, pz);
			w2 = edge(c[0], c[2], c[3], c[5], px, pz);
			if ((w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) ||
			    (w0 <= 0.0f && w1 <= 0.0f && w2 <= 0.0f))
				mark(self, cells, col, row, face->cell);
		}
	}
}

/* the storeys a face is drawn on, as a bit set over the first 64 */
static guint64
storeys_of(
	LfMapFloorPlan *self,
	const Face     *face
){
	guint64 set;
	gfloat best;
	guint nearest;
	guint i;

	set = 0;
	best = G_MAXFLOAT;
	nearest = 0;
	for (i = 0; i < self->floors->len && i < 64; i++) {
		gfloat height;
		gfloat d;

		height = g_array_index(self->floors, LfMapFloor, i).height;
		if (face->cell == LF_MAP_FLOOR_CELL_DOOR) {
			if (face->min_y >= height - STOREY_SLACK && face->min_y <= height + DOOR_REACH)
				set |= G_GUINT64_CONSTANT(1) << i;
		} else if (height >= face->min_y - STOREY_SLACK && height <= face->max_y + STOREY_SLACK) {
			set |= G_GUINT64_CONSTANT(1) << i;
		}
		d = fabsf(height - face->centroid[1]);
		if (d < best) {
			best = d;
			nearest = i;
		}
	}
	/* a floor face between storeys goes to the nearest; a door never */
	if (set == 0 && face->cell != LF_MAP_FLOOR_CELL_DOOR && self->floors->len > 0)
		set = G_GUINT64_CONSTANT(1) << nearest;
	return set;
}

/* --- the outline --- */

static gboolean
covered(
	LfMapFloorPlan *self,
	const guint8   *cells,
	gint            col,
	gint            row
){
	if (col < 0 || row < 0 || (guint)col >= self->cols || (guint)row >= self->rows)
		return FALSE;
	return cells[(guint)row * self->cols + (guint)col] != LF_MAP_FLOOR_CELL_EMPTY;
}

static void
push_segment(
	GArray *out,
	gfloat  x0,
	gfloat  z0,
	gfloat  x1,
	gfloat  z1
){
	g_array_append_val(out, x0);
	g_array_append_val(out, z0);
	g_array_append_val(out, x1);
	g_array_append_val(out, z1);
}

/*
 * outline:
 * Edges between covered and empty cells, collinear runs joined: the
 * north and south edges row by row, the west and east ones column by
 * column.
 */
static GArray *
outline(
	LfMapFloorPlan *self,
	const guint8   *cells
){
	GArray *out;
	gint side;

	out = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (side = 0; side < 2; side++) {
		gint row;

		/* north (side 0) and south (side 1) edges */
		for (row = 0; row < (gint)self->rows; row++) {
			gint col;
			gint run;

			run = -1;
			for (col = 0; col <= (gint)self->cols; col++) {
				gboolean on;

				on = col < (gint)self->cols && covered(self, cells, col, row) &&
				     !covered(self, cells, col, side == 0 ? row - 1 : row + 1);
				if (on && run < 0)
					run = col;
				if (!on && run >= 0) {
					gfloat z;

					z = self->origin_z + (gfloat)(side == 0 ? row : row + 1) * self->cell;
					push_segment(out, self->origin_x + (gfloat)run * self->cell, z,
					             self->origin_x + (gfloat)col * self->cell, z);
					run = -1;
				}
			}
		}
	}
	for (side = 0; side < 2; side++) {
		gint col;

		/* west (side 0) and east (side 1) edges */
		for (col = 0; col < (gint)self->cols; col++) {
			gint row;
			gint run;

			run = -1;
			for (row = 0; row <= (gint)self->rows; row++) {
				gboolean on;

				on = row < (gint)self->rows && covered(self, cells, col, row) &&
				     !covered(self, cells, side == 0 ? col - 1 : col + 1, row);
				if (on && run < 0)
					run = row;
				if (!on && run >= 0) {
					gfloat x;

					x = self->origin_x + (gfloat)(side == 0 ? col : col + 1) * self->cell;
					push_segment(out, x, self->origin_z + (gfloat)run * self->cell,
					             x, self->origin_z + (gfloat)row * self->cell);
					run = -1;
				}
			}
		}
	}
	return out;
}

/* the storey's covered cell count and bounds */
static void
measure(
	LfMapFloorPlan *self,
	const guint8   *cells,
	LfMapFloor     *floor
){
	guint row;
	guint col;
	gboolean any;

	any = FALSE;
	floor->cells = 0;
	for (row = 0; row < self->rows; row++) {
		for (col = 0; col < self->cols; col++) {
			gfloat x;
			gfloat z;

			if (cells[row * self->cols + col] == LF_MAP_FLOOR_CELL_EMPTY)
				continue;
			x = self->origin_x + (gfloat)col * self->cell;
			z = self->origin_z + (gfloat)row * self->cell;
			if (!any) {
				floor->min_x = x;
				floor->min_z = z;
				floor->max_x = x + self->cell;
				floor->max_z = z + self->cell;
				any = TRUE;
			}
			floor->min_x = MIN(floor->min_x, x);
			floor->min_z = MIN(floor->min_z, z);
			floor->max_x = MAX(floor->max_x, x + self->cell);
			floor->max_z = MAX(floor->max_z, z + self->cell);
			floor->cells++;
		}
	}
}

/* --- building --- */

LfMapFloorPlan *
lf_map_floor_plan_new(
	LfAutomapGeometry *geometry,
	LfAutomap         *automap,
	gfloat             cell_size
){
	g_autoptr(GArray) faces = NULL;
	g_autoptr(GPtrArray) voters = NULL;
	LfMapFloorPlan *self;
	const guint32 *segments;
	gboolean filter;
	gfloat level_ny;
	gfloat walk_ny;
	gfloat bounds[4];
	gboolean any;
	guint n_segments;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_AUTOMAP_GEOMETRY(geometry), NULL);
	g_return_val_if_fail(automap == NULL || LF_IS_AUTOMAP(automap), NULL);

	self = (LfMapFloorPlan *)g_object_new(LF_TYPE_MAP_FLOOR_PLAN, NULL);
	if (!isfinite(cell_size) || cell_size <= 0.0f)
		cell_size = LF_MAP_FLOOR_CELL_SIZE;
	self->cell = cell_size;

	/* --- read the faces the plan draws --- */
	level_ny = cosf(LF_MAP_FLOOR_LEVEL_DEGREES * (gfloat)G_PI / 180.0f);
	walk_ny = cosf(LF_PLAYER_MOTOR_MAX_SLOPE * (gfloat)G_PI / 180.0f);
	filter = automap != NULL && lf_automap_get_geometry(automap) == geometry;
	segments = lf_automap_geometry_get_segments(geometry, &n_segments);
	count = lf_automap_geometry_get_triangle_count(geometry);
	faces = g_array_sized_new(FALSE, FALSE, sizeof(Face), MIN(count, 65536u));
	for (i = 0; i < count; i++) {
		Face face;

		if (filter && (i >= n_segments || !lf_automap_is_revealed(automap, segments[i])))
			continue;
		self->source_faces++;
		if (read_face(geometry, i, level_ny, walk_ny, &face))
			g_array_append_val(faces, face);
	}

	/* --- the storeys: the voters, else (a level of slopes) every face --- */
	voters = g_ptr_array_new();
	for (i = 0; i < faces->len; i++) {
		Face *face = &g_array_index(faces, Face, i);

		if (face->voter)
			g_ptr_array_add(voters, face);
	}
	if (voters->len == 0) {
		for (i = 0; i < faces->len; i++) {
			Face *face = &g_array_index(faces, Face, i);

			if (face->cell != LF_MAP_FLOOR_CELL_DOOR)
				g_ptr_array_add(voters, face);
		}
	}
	cluster(self, voters);
	if (self->floors->len == 0)
		return self;

	/* --- the grid over everything drawn --- */
	any = FALSE;
	memset(bounds, 0, sizeof(bounds));
	for (i = 0; i < faces->len; i++) {
		const Face *face = &g_array_index(faces, Face, i);
		guint k;

		for (k = 0; k < 3; k++) {
			gfloat x;
			gfloat z;

			x = face->corners[k * 3];
			z = face->corners[k * 3 + 2];
			if (!any) {
				bounds[0] = bounds[2] = x;
				bounds[1] = bounds[3] = z;
				any = TRUE;
			}
			bounds[0] = MIN(bounds[0], x);
			bounds[1] = MIN(bounds[1], z);
			bounds[2] = MAX(bounds[2], x);
			bounds[3] = MAX(bounds[3], z);
		}
	}
	for (;;) {
		gdouble cols;
		gdouble rows;

		cols = ceil((gdouble)(bounds[2] - bounds[0]) / (gdouble)self->cell) + 2.0;
		rows = ceil((gdouble)(bounds[3] - bounds[1]) / (gdouble)self->cell) + 2.0;
		if (cols * rows <= (gdouble)LF_MAP_FLOOR_MAX_CELLS) {
			self->cols = (guint)cols;
			self->rows = (guint)rows;
			break;
		}
		self->cell *= 2.0f;
	}
	self->origin_x = bounds[0] - self->cell;
	self->origin_z = bounds[1] - self->cell;

	/* --- every storey's cells, outline and measures --- */
	for (i = 0; i < self->floors->len; i++)
		g_ptr_array_add(self->cells, g_malloc0((gsize)self->cols * self->rows));
	for (i = 0; i < faces->len; i++) {
		const Face *face = &g_array_index(faces, Face, i);
		guint64 set;
		guint s;

		set = storeys_of(self, face);
		for (s = 0; s < self->floors->len && s < 64; s++) {
			if ((set & (G_GUINT64_CONSTANT(1) << s)) == 0)
				continue;
			raster_face(self, (guint8 *)g_ptr_array_index(self->cells, s), face);
			g_array_index(self->floors, LfMapFloor, s).faces++;
		}
	}
	for (i = 0; i < self->floors->len; i++) {
		const guint8 *cells = (const guint8 *)g_ptr_array_index(self->cells, i);

		measure(self, cells, &g_array_index(self->floors, LfMapFloor, i));
		g_ptr_array_add(self->outlines, outline(self, cells));
	}
	return self;
}

/* --- queries --- */

guint
lf_map_floor_plan_get_floor_count(LfMapFloorPlan *self)
{
	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), 0);

	return self->floors->len;
}

gboolean
lf_map_floor_plan_get_floor(
	LfMapFloorPlan *self,
	guint           index,
	LfMapFloor     *out_floor
){
	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), FALSE);
	g_return_val_if_fail(out_floor != NULL, FALSE);

	if (index >= self->floors->len)
		return FALSE;
	*out_floor = g_array_index(self->floors, LfMapFloor, index);
	return TRUE;
}

gint
lf_map_floor_plan_floor_for_height(
	LfMapFloorPlan *self,
	gfloat          y
){
	gint best;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), -1);

	if (self->floors->len == 0)
		return -1;
	best = 0;
	for (i = 0; i < self->floors->len; i++) {
		if (g_array_index(self->floors, LfMapFloor, i).height <= y + 0.5f)
			best = (gint)i;
	}
	return best;
}

void
lf_map_floor_plan_get_grid(
	LfMapFloorPlan *self,
	gfloat         *out_origin_x,
	gfloat         *out_origin_z,
	guint          *out_columns,
	guint          *out_rows,
	gfloat         *out_cell_size
){
	g_return_if_fail(LF_IS_MAP_FLOOR_PLAN(self));

	if (out_origin_x != NULL)
		*out_origin_x = self->origin_x;
	if (out_origin_z != NULL)
		*out_origin_z = self->origin_z;
	if (out_columns != NULL)
		*out_columns = self->cols;
	if (out_rows != NULL)
		*out_rows = self->rows;
	if (out_cell_size != NULL)
		*out_cell_size = self->cell;
}

LfMapFloorCell
lf_map_floor_plan_get_cell(
	LfMapFloorPlan *self,
	guint           floor,
	gfloat          x,
	gfloat          z
){
	const guint8 *cells;
	gint col;
	gint row;

	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), LF_MAP_FLOOR_CELL_EMPTY);

	if (floor >= self->cells->len || !isfinite(x) || !isfinite(z))
		return LF_MAP_FLOOR_CELL_EMPTY;
	col = (gint)floorf((x - self->origin_x) / self->cell);
	row = (gint)floorf((z - self->origin_z) / self->cell);
	if (col < 0 || row < 0 || (guint)col >= self->cols || (guint)row >= self->rows)
		return LF_MAP_FLOOR_CELL_EMPTY;
	cells = (const guint8 *)g_ptr_array_index(self->cells, floor);
	return (LfMapFloorCell)cells[(guint)row * self->cols + (guint)col];
}

const guint8 *
lf_map_floor_plan_get_cells(
	LfMapFloorPlan *self,
	guint           floor,
	guint          *n_cells
){
	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), NULL);
	g_return_val_if_fail(n_cells != NULL, NULL);

	if (floor >= self->cells->len) {
		*n_cells = 0;
		return NULL;
	}
	*n_cells = self->cols * self->rows;
	return (const guint8 *)g_ptr_array_index(self->cells, floor);
}

const gfloat *
lf_map_floor_plan_get_outline(
	LfMapFloorPlan *self,
	guint           floor,
	guint          *n_floats
){
	GArray *segments;

	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), NULL);
	g_return_val_if_fail(n_floats != NULL, NULL);

	if (floor >= self->outlines->len) {
		*n_floats = 0;
		return NULL;
	}
	segments = (GArray *)g_ptr_array_index(self->outlines, floor);
	*n_floats = segments->len;
	return (const gfloat *)(gconstpointer)segments->data;
}

gboolean
lf_map_floor_plan_get_bounds(
	LfMapFloorPlan *self,
	gfloat         *out_bounds
){
	gboolean any;
	guint i;

	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), FALSE);
	g_return_val_if_fail(out_bounds != NULL, FALSE);

	any = FALSE;
	for (i = 0; i < self->floors->len; i++) {
		const LfMapFloor *f = &g_array_index(self->floors, LfMapFloor, i);

		if (f->cells == 0)
			continue;
		if (!any) {
			out_bounds[0] = f->min_x;
			out_bounds[1] = f->min_z;
			out_bounds[2] = f->max_x;
			out_bounds[3] = f->max_z;
			any = TRUE;
		}
		out_bounds[0] = MIN(out_bounds[0], f->min_x);
		out_bounds[1] = MIN(out_bounds[1], f->min_z);
		out_bounds[2] = MAX(out_bounds[2], f->max_x);
		out_bounds[3] = MAX(out_bounds[3], f->max_z);
	}
	return any;
}

guint
lf_map_floor_plan_get_source_faces(LfMapFloorPlan *self)
{
	g_return_val_if_fail(LF_IS_MAP_FLOOR_PLAN(self), 0);

	return self->source_faces;
}
