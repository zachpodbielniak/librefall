/*
 * lf-prop-cover.c - large billboard props as cover
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 (U12.2).  Re-derived from Daggerfall Online's TACT1 cover index
 * (src/ai/cover.js, MIT License, Copyright (c) 2026 Lattymoy): the
 * clutter thresholds, the archives that are never cover, the radius and
 * height shares and the two-way rule for rays that start or end inside
 * a cylinder.  The index is a uniform grid walked with a 2D DDA.  See
 * docs/combat/tactics.org and docs/licenses.org.
 */

#include "librefall.h"
#include "physics/lf-prop-cover.h"

#include <math.h>
#include <string.h>

#define COVER_DATA_KEY "lf-prop-cover"

/* the grid's cell in metres (DFO COVER_CELL) */
#define CELL (4.0f)

/* a ray crossing more cells than this tests every cylinder instead */
#define MAX_CELLS (512)

typedef struct {
	gfloat base[3];
	gfloat radius;
	gfloat height;
	guint  group;
	guint  stamp;     /* the last query that tested it */
} Proxy;

struct _LfPropCover {
	GObject     parent_instance;

	GArray     *proxies;   /* Proxy */
	GHashTable *grid;      /* gint64 cell key -> GArray of guint indices */
	gboolean    dirty;
	guint       query;
};

G_DEFINE_FINAL_TYPE(LfPropCover, lf_prop_cover, G_TYPE_OBJECT)

static void
lf_prop_cover_finalize(GObject *object)
{
	LfPropCover *self;

	self = LF_PROP_COVER(object);
	g_clear_pointer(&self->proxies, g_array_unref);
	g_clear_pointer(&self->grid, g_hash_table_unref);
	G_OBJECT_CLASS(lf_prop_cover_parent_class)->finalize(object);
}

static void
lf_prop_cover_class_init(LfPropCoverClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_prop_cover_finalize;
}

static void
cell_free(gpointer data)
{
	g_array_unref((GArray *)data);
}

static void
lf_prop_cover_init(LfPropCover *self)
{
	self->proxies = g_array_new(FALSE, FALSE, sizeof(Proxy));
	self->grid = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, cell_free);
}

LfPropCover *
lf_prop_cover_get_for(LfCollisionWorld *collision)
{
	LfPropCover *self;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	self = lf_prop_cover_peek(collision);
	if (self != NULL)
		return self;
	self = (LfPropCover *)g_object_new(LF_TYPE_PROP_COVER, NULL);
	g_object_set_data_full(G_OBJECT(collision), COVER_DATA_KEY, self, g_object_unref);
	return self;
}

LfPropCover *
lf_prop_cover_peek(LfCollisionWorld *collision)
{
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	return (LfPropCover *)g_object_get_data(G_OBJECT(collision), COVER_DATA_KEY);
}

gboolean
lf_prop_cover_add(
	LfPropCover  *self,
	guint         group,
	const gfloat *base,
	gfloat        radius,
	gfloat        height
){
	Proxy proxy;

	g_return_val_if_fail(LF_IS_PROP_COVER(self), FALSE);
	g_return_val_if_fail(base != NULL, FALSE);

	if (!isfinite(base[0]) || !isfinite(base[1]) || !isfinite(base[2]) ||
	    !isfinite(radius) || !isfinite(height) || radius <= 0.0f || height <= 0.0f)
		return FALSE;
	memset(&proxy, 0, sizeof(proxy));
	memcpy(proxy.base, base, sizeof(proxy.base));
	proxy.radius = radius;
	proxy.height = height;
	proxy.group = group;
	g_array_append_val(self->proxies, proxy);
	self->dirty = TRUE;
	return TRUE;
}

gboolean
lf_prop_cover_is_cover_flat(
	guint  archive,
	gfloat width,
	gfloat height
){
	if (archive == 199 || archive == 201 || archive == 210 || archive == 216)
		return FALSE;
	return height >= LF_PROP_COVER_MIN_HEIGHT && width >= LF_PROP_COVER_MIN_WIDTH;
}

guint
lf_prop_cover_add_scene(
	LfPropCover  *self,
	LfScene      *scene,
	LfAssets     *assets,
	const gfloat *origin,
	guint         group
){
	guint added;
	guint i;

	g_return_val_if_fail(LF_IS_PROP_COVER(self), 0);
	g_return_val_if_fail(LF_IS_SCENE(scene), 0);
	g_return_val_if_fail(LF_IS_ASSETS(assets), 0);

	added = 0;
	for (i = 0; i < lf_scene_get_flat_count(scene); i++) {
		gfloat position[3];
		gfloat width;
		gfloat height;
		guint archive;
		guint record;

		if (!lf_scene_get_flat(scene, i, &archive, &record, position) ||
		    !lf_scene_get_flat_visible(scene, i))
			continue;
		/* a flat whose size is unknown (no texture) is no cover */
		if (!lf_assets_get_billboard_size(assets, archive, record, &width, &height, NULL))
			continue;
		if (!lf_prop_cover_is_cover_flat(archive, width, height))
			continue;
		if (origin != NULL) {
			position[0] += origin[0];
			position[1] += origin[1];
			position[2] += origin[2];
		}
		if (lf_prop_cover_add(self, group, position, width * LF_PROP_COVER_RADIUS_SHARE,
		                      height * LF_PROP_COVER_HEIGHT_SHARE))
			added++;
	}
	return added;
}

void
lf_prop_cover_remove_group(
	LfPropCover *self,
	guint        group
){
	guint i;

	g_return_if_fail(LF_IS_PROP_COVER(self));

	i = 0;
	while (i < self->proxies->len) {
		if (g_array_index(self->proxies, Proxy, i).group == group) {
			g_array_remove_index_fast(self->proxies, i);
			self->dirty = TRUE;
			continue;
		}
		i++;
	}
}

void
lf_prop_cover_clear(LfPropCover *self)
{
	g_return_if_fail(LF_IS_PROP_COVER(self));

	g_array_set_size(self->proxies, 0);
	g_hash_table_remove_all(self->grid);
	self->dirty = FALSE;
}

void
lf_prop_cover_translate(
	LfPropCover  *self,
	const gfloat *offset
){
	guint i;

	g_return_if_fail(LF_IS_PROP_COVER(self));
	g_return_if_fail(offset != NULL);

	if (!isfinite(offset[0]) || !isfinite(offset[1]) || !isfinite(offset[2]))
		return;
	for (i = 0; i < self->proxies->len; i++) {
		Proxy *proxy;

		proxy = &g_array_index(self->proxies, Proxy, i);
		proxy->base[0] += offset[0];
		proxy->base[1] += offset[1];
		proxy->base[2] += offset[2];
	}
	if (self->proxies->len > 0)
		self->dirty = TRUE;
}

guint
lf_prop_cover_get_count(LfPropCover *self)
{
	g_return_val_if_fail(LF_IS_PROP_COVER(self), 0);

	return self->proxies->len;
}

/* --- the grid --- */

static gint64
cell_key(
	gint cx,
	gint cz
){
	return ((gint64)cx << 32) ^ (gint64)(guint32)cz;
}

static gint
cell_of(gfloat v)
{
	return (gint)floorf(v / CELL);
}

static void
rebuild(LfPropCover *self)
{
	guint i;

	g_hash_table_remove_all(self->grid);
	for (i = 0; i < self->proxies->len; i++) {
		const Proxy *proxy;
		gint x0;
		gint x1;
		gint z0;
		gint z1;
		gint cx;
		gint cz;

		proxy = &g_array_index(self->proxies, Proxy, i);
		x0 = cell_of(proxy->base[0] - proxy->radius);
		x1 = cell_of(proxy->base[0] + proxy->radius);
		z0 = cell_of(proxy->base[2] - proxy->radius);
		z1 = cell_of(proxy->base[2] + proxy->radius);
		for (cx = x0; cx <= x1; cx++) {
			for (cz = z0; cz <= z1; cz++) {
				GArray *cell;
				gint64 key;

				key = cell_key(cx, cz);
				cell = (GArray *)g_hash_table_lookup(self->grid, &key);
				if (cell == NULL) {
					gint64 *stored;

					stored = g_new(gint64, 1);
					*stored = key;
					cell = g_array_new(FALSE, FALSE, sizeof(guint));
					g_hash_table_insert(self->grid, stored, cell);
				}
				g_array_append_val(cell, i);
			}
		}
	}
	self->dirty = FALSE;
}

/* inside the cylinder (feet to top, within its radius)? */
static gboolean
inside(
	const Proxy  *proxy,
	const gfloat *p
){
	gfloat dx;
	gfloat dz;

	if (p[1] < proxy->base[1] || p[1] > proxy->base[1] + proxy->height)
		return FALSE;
	dx = p[0] - proxy->base[0];
	dz = p[2] - proxy->base[2];
	return dx * dx + dz * dz <= proxy->radius * proxy->radius;
}

/*
 * ray_proxy:
 * The first t in [0, max] at which the ray meets the cylinder's side or
 * caps; -1 for none.  A ray starting inside is not blocked, nor (unless
 * @missile: a missile's step that ends inside has entered it) one
 * ending inside.
 */
static gfloat
ray_proxy(
	const Proxy  *proxy,
	const gfloat *origin,
	const gfloat *dir,
	gfloat        max,
	gboolean      missile
){
	gfloat end[3];
	gfloat ox;
	gfloat oz;
	gfloat a;
	gfloat b;
	gfloat c;
	gfloat best;
	guint i;

	for (i = 0; i < 3; i++)
		end[i] = origin[i] + dir[i] * max;
	if (inside(proxy, origin) || (!missile && inside(proxy, end)))
		return -1.0f;
	best = -1.0f;
	ox = origin[0] - proxy->base[0];
	oz = origin[2] - proxy->base[2];

	/* --- the side: |(o + t d) - c|_xz = r --- */
	a = dir[0] * dir[0] + dir[2] * dir[2];
	b = 2.0f * (ox * dir[0] + oz * dir[2]);
	c = ox * ox + oz * oz - proxy->radius * proxy->radius;
	if (a > 1e-8f) {
		gfloat disc;

		disc = b * b - 4.0f * a * c;
		if (disc >= 0.0f) {
			gfloat t;
			gfloat y;

			t = (-b - sqrtf(disc)) / (2.0f * a);
			y = origin[1] + dir[1] * t;
			if (t >= 0.0f && t <= max && y >= proxy->base[1] && y <= proxy->base[1] + proxy->height)
				best = t;
		}
	}

	/* --- the caps (rays from above or below) --- */
	if (fabsf(dir[1]) > 1e-6f) {
		gfloat caps[2];

		caps[0] = proxy->base[1];
		caps[1] = proxy->base[1] + proxy->height;
		for (i = 0; i < 2; i++) {
			gfloat t;
			gfloat px;
			gfloat pz;

			t = (caps[i] - origin[1]) / dir[1];
			if (t < 0.0f || t > max || (best >= 0.0f && t >= best))
				continue;
			px = origin[0] + dir[0] * t - proxy->base[0];
			pz = origin[2] + dir[2] * t - proxy->base[2];
			if (px * px + pz * pz <= proxy->radius * proxy->radius)
				best = t;
		}
	}
	return best;
}

/* tests the cylinders of one cell; keeps the nearest */
static void
test_cell(
	LfPropCover  *self,
	gint          cx,
	gint          cz,
	const gfloat *origin,
	const gfloat *dir,
	gfloat        max,
	gboolean      missile,
	gfloat       *best
){
	GArray *cell;
	gint64 key;
	guint i;

	key = cell_key(cx, cz);
	cell = (GArray *)g_hash_table_lookup(self->grid, &key);
	if (cell == NULL)
		return;
	for (i = 0; i < cell->len; i++) {
		Proxy *proxy;
		gfloat t;

		proxy = &g_array_index(self->proxies, Proxy, g_array_index(cell, guint, i));
		if (proxy->stamp == self->query)
			continue;
		proxy->stamp = self->query;
		t = ray_proxy(proxy, origin, dir, max, missile);
		if (t >= 0.0f && (*best < 0.0f || t < *best))
			*best = t;
	}
}

/* the walk over the grid shared by sight rays and missiles */
static gboolean
cast(
	LfPropCover  *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gboolean      missile,
	gfloat       *out_distance
){
	gfloat best;
	gfloat end_x;
	gfloat end_z;
	gint cx;
	gint cz;
	gint ex;
	gint ez;
	gint step_x;
	gint step_z;
	gfloat t_max_x;
	gfloat t_max_z;
	gfloat t_delta_x;
	gfloat t_delta_z;
	gint visited;

	g_return_val_if_fail(LF_IS_PROP_COVER(self), FALSE);
	g_return_val_if_fail(origin != NULL && direction != NULL, FALSE);

	if (self->proxies->len == 0 || !isfinite(max_distance) || max_distance <= 0.0f)
		return FALSE;
	if (self->dirty)
		rebuild(self);
	self->query++;
	if (self->query == 0) {
		guint i;

		/* the stamp wrapped: forget every stamp */
		for (i = 0; i < self->proxies->len; i++)
			g_array_index(self->proxies, Proxy, i).stamp = 0;
		self->query = 1;
	}
	best = -1.0f;

	/* --- a 2D DDA over the cells the segment crosses --- */
	cx = cell_of(origin[0]);
	cz = cell_of(origin[2]);
	end_x = origin[0] + direction[0] * max_distance;
	end_z = origin[2] + direction[2] * max_distance;
	ex = cell_of(end_x);
	ez = cell_of(end_z);
	step_x = direction[0] > 0.0f ? 1 : -1;
	step_z = direction[2] > 0.0f ? 1 : -1;
	if (fabsf(direction[0]) > 1e-8f) {
		gfloat edge;

		edge = (gfloat)(cx + (step_x > 0 ? 1 : 0)) * CELL;
		t_max_x = (edge - origin[0]) / direction[0];
		t_delta_x = CELL / fabsf(direction[0]);
	} else {
		t_max_x = G_MAXFLOAT;
		t_delta_x = G_MAXFLOAT;
	}
	if (fabsf(direction[2]) > 1e-8f) {
		gfloat edge;

		edge = (gfloat)(cz + (step_z > 0 ? 1 : 0)) * CELL;
		t_max_z = (edge - origin[2]) / direction[2];
		t_delta_z = CELL / fabsf(direction[2]);
	} else {
		t_max_z = G_MAXFLOAT;
		t_delta_z = G_MAXFLOAT;
	}
	visited = 0;
	while (TRUE) {
		gfloat leave;

		test_cell(self, cx, cz, origin, direction, max_distance, missile, &best);
		visited++;
		if ((cx == ex && cz == ez) || visited > MAX_CELLS)
			break;
		leave = MIN(t_max_x, t_max_z);
		/* the nearest hit lies in a cell already passed */
		if (best >= 0.0f && best <= leave)
			break;
		if (leave > max_distance)
			break;
		if (t_max_x < t_max_z) {
			cx += step_x;
			t_max_x += t_delta_x;
		} else {
			cz += step_z;
			t_max_z += t_delta_z;
		}
	}
	if (best < 0.0f)
		return FALSE;
	if (out_distance != NULL)
		*out_distance = best;
	return TRUE;
}

gboolean
lf_prop_cover_raycast(
	LfPropCover  *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
){
	return cast(self, origin, direction, max_distance, FALSE, out_distance);
}

gboolean
lf_prop_cover_sweep_missile(
	LfPropCover  *self,
	const gfloat *origin,
	const gfloat *direction,
	gfloat        max_distance,
	gfloat       *out_distance
){
	return cast(self, origin, direction, max_distance, TRUE, out_distance);
}

/* the option, then the index */
static LfPropCover *
cover_on(
	LfConfig         *config,
	LfCollisionWorld *collision
){
	gboolean on;

	if (config == NULL || collision == NULL)
		return NULL;
	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	on = FALSE;
	g_object_get(config, "ai-prop-cover", &on, NULL);
	return on ? lf_prop_cover_peek(collision) : NULL;
}

gboolean
lf_prop_cover_blocks_missile(
	LfConfig         *config,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	gfloat           *out_distance
){
	LfPropCover *self;

	self = cover_on(config, collision);
	return self != NULL && cast(self, origin, direction, max_distance, TRUE, out_distance);
}

gboolean
lf_prop_cover_blocks(
	LfConfig         *config,
	LfCollisionWorld *collision,
	const gfloat     *origin,
	const gfloat     *direction,
	gfloat            max_distance,
	gfloat           *out_distance
){
	LfPropCover *self;

	self = cover_on(config, collision);
	return self != NULL && cast(self, origin, direction, max_distance, FALSE, out_distance);
}
