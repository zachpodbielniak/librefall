/*
 * lf-pvp-map.c - the match maps: their halls and their points
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.2.  A match map is one hall of the player's own
 * BLOCKS.BSA laid out as a custom interior ("pvp:MAP:ID"): the game
 * enters it, and a server with world data lays out the same hall in its
 * own headless session to put the map's points on the hall's walkable
 * floor (the walk grid baked from the hall's collision), as offsets from
 * the arrival (the start marker every client arrives at).
 */

#include "librefall.h"
#include "online/lf-pvp-map-private.h"
#include "formats/lf-block-private.h"

#include <math.h>
#include <string.h>

/* the floor is looked for this far around the arrival (metres) */
#define LAYOUT_RADIUS (40)

/* fewer connected floor samples than this: the hall is no field */
#define LAYOUT_MIN_SAMPLES (12)

/* M19 integration: a map point needs this share of the room's usual
 * space above the floor (a table or a shelf over it is no place for a
 * base); the space is measured up to LAYOUT_OPEN_MAX metres */
#define LAYOUT_OPEN_SHARE (0.8f)
#define LAYOUT_OPEN_MAX (20.0f)
/* M21 integration: the share of the room's usual height over a point that
 * must be free of furniture, looked at a metre round it too */
#define LAYOUT_OVERHEAD_SHARE (0.9f)
#define LAYOUT_OPEN_REACH (1.0f)
/* M21 integration: a point keeps this much room round it at chest height
 * (no base squeezed into a corner or against a table), while enough
 * samples are left */
#define LAYOUT_CLEARANCE (1.5f)
#define LAYOUT_CLEARANCE_HEIGHT (1.0f)

/* the blocks each map is laid out from (name prefixes), best first */
static const struct {
	const gchar *map;
	const gchar *prefix;
} map_blocks[] = {
	{ "arena", "FIGH" },
	{ "capture-the-flag", "CAST" },
	{ "resource-control", "TEMP" },
	{ "iliac-siege", "PALA" }
};

/* the building of @block whose interior has the most models */
static gint
largest_interior(
	LfRmbBlock *block,
	guint      *out_models
){
	guint n_subs;
	guint best_models;
	gint best;
	guint s;

	(void)lf_rmb_block_get_subrecords(block, &n_subs);
	best = -1;
	best_models = 0;
	for (s = 0; s < n_subs; s++) {
		guint n_models;

		(void)lf_rmb_block_get_models(block, s, LF_RMB_BLOCK_PART_INTERIOR, &n_models);
		if (n_models <= best_models)
			continue;
		best_models = n_models;
		best = (gint)s;
	}
	*out_models = best_models;
	return best;
}

/* the largest interior of the blocks starting with @prefix (any, NULL) */
static LfRmbBlock *
find_hall(
	LfBlocksFile *blocks,
	const gchar  *prefix,
	guint        *out_record
){
	g_autoptr(LfRmbBlock) best_block = NULL;
	guint best_models;
	guint count;
	guint i;

	best_models = 0;
	count = lf_blocks_file_get_count(blocks);
	for (i = 0; i < count; i++) {
		g_autoptr(LfRmbBlock) block = NULL;
		const gchar *name;
		guint models;
		gint record;

		if (lf_blocks_file_get_block_type(blocks, i) != LF_BLOCK_TYPE_RMB)
			continue;
		name = lf_blocks_file_get_block_name(blocks, i);
		if (prefix != NULL && (name == NULL || g_ascii_strncasecmp(name, prefix, strlen(prefix)) != 0))
			continue;
		block = lf_blocks_file_get_rmb(blocks, i, NULL);
		if (block == NULL || (record = largest_interior(block, &models)) < 0 || models <= best_models)
			continue;
		best_models = models;
		*out_record = (guint)record;
		g_clear_pointer(&best_block, lf_rmb_block_unref);
		best_block = g_steal_pointer(&block);
	}
	return g_steal_pointer(&best_block);
}

LfRmbBlock *
lf_pvp_map_build_block(
	LfBlocksFile  *blocks,
	const gchar   *map,
	GError       **error
){
	g_autoptr(LfRmbBlock) source = NULL;
	g_autofree gchar *name = NULL;
	const LfRmbSubRecord *subs;
	const LfRmbBuildingData *data;
	LfRmbSubRecord *sub;
	LfRmbBlock *block;
	RmbPart *part;
	const gchar *prefix;
	guint n_subs;
	guint n_data;
	guint record;
	guint i;

	g_return_val_if_fail(LF_IS_BLOCKS_FILE(blocks), NULL);
	g_return_val_if_fail(map != NULL, NULL);

	prefix = NULL;
	for (i = 0; i < G_N_ELEMENTS(map_blocks); i++)
		if (g_strcmp0(map_blocks[i].map, map) == 0)
			prefix = map_blocks[i].prefix;
	if (prefix == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no match map \"%s\"", map);
		return NULL;
	}
	record = 0;
	source = find_hall(blocks, prefix, &record);
	/* an archive without such halls (a mod's world, the tests' data) */
	if (source == NULL)
		source = find_hall(blocks, NULL, &record);
	if (source == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no building interior to lay %s out in", map);
		return NULL;
	}
	subs = lf_rmb_block_get_subrecords(source, &n_subs);
	data = lf_rmb_block_get_building_data(source, &n_data);

	/* one building at the block's origin: the hall, without its people */
	name = g_strdup_printf("LFPVP%.3s.RMB", map);
	block = lf_rmb_block_new_empty(name);
	lf_rmb_block_set_subrecord_count(block, 1);
	sub = &g_array_index(block->subrecords, LfRmbSubRecord, 0);
	sub->interior_header = subs[record].interior_header;
	sub->interior_header.num_people_records = 0;
	block->building_data[0].building_type = record < n_data ? data[record].building_type : LF_BUILDING_TYPE_HOUSE1;
	part = lf_rmb_block_get_part(block, 0, LF_RMB_BLOCK_PART_INTERIOR);
	lf_rmb_part_copy_into(part, lf_rmb_block_get_part(source, record, LF_RMB_BLOCK_PART_INTERIOR));
	g_array_set_size(part->people, 0);
	return block;
}

/* LfWorldCustomInteriorFunc for "pvp:MAP:ID" */
static LfRmbBlock *
build_map(
	LfWorld      *world,
	const gchar  *key,
	guint        *out_record,
	gchar       **out_name,
	GError      **error,
	gpointer      user_data
){
	g_autofree gchar *room = NULL;
	g_autofree gchar *map = NULL;
	LfBlocksFile *blocks;

	(void)user_data;
	room = g_strconcat("interior:custom:", key, NULL);
	if (!lf_pvp_room_key_parse(room, &map, NULL)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "\"%s\" is no match map", key);
		return NULL;
	}
	blocks = lf_world_get_blocks(world);
	if (blocks == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no blocks archive for the match map");
		return NULL;
	}
	*out_record = 0;
	if (out_name != NULL)
		*out_name = g_strdup(LF_TR("The Field of Honour"));
	return lf_pvp_map_build_block(blocks, map, error);
}


void
lf_pvp_map_register(LfWorld *world)
{
	g_return_if_fail(LF_IS_WORLD(world));
	lf_world_set_custom_interior_func(world, LF_PVP_INTERIOR_PREFIX, build_map, NULL, NULL);
}

/* ------------------------------------------------------------------ */
/* The layout                                                         */

/* g_array_sort() of floats, ascending */
static gint
compare_floats(
	gconstpointer a,
	gconstpointer b
){
	gfloat x;
	gfloat y;

	x = *(const gfloat *)a;
	y = *(const gfloat *)b;
	return x < y ? -1 : (x > y ? 1 : 0);
}

static gfloat
flat2(
	const gfloat *a,
	const gfloat *b
){
	return (a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]);
}

/* the sample of @floor nearest to @point (index) */
static guint
nearest(
	GArray       *floor,
	const gfloat *point
){
	gfloat best;
	guint found;
	guint i;

	best = G_MAXFLOAT;
	found = 0;
	for (i = 0; i < floor->len; i++) {
		const gfloat *at;
		gfloat d;

		at = &g_array_index(floor, gfloat, i * 3);
		d = flat2(at, point);
		if (d < best) {
			best = d;
			found = i;
		}
	}
	return found;
}

/* the sample furthest from every point of @taken (the least distance most) */
static guint
furthest(
	GArray       *floor,
	const gfloat *taken,
	guint         n_taken
){
	gfloat best;
	guint found;
	guint i;
	guint j;

	best = -1.0f;
	found = 0;
	for (i = 0; i < floor->len; i++) {
		const gfloat *at;
		gfloat least;

		at = &g_array_index(floor, gfloat, i * 3);
		least = G_MAXFLOAT;
		for (j = 0; j < n_taken; j++)
			least = MIN(least, flat2(at, &taken[j * 3]));
		if (least > best) {
			best = least;
			found = i;
		}
	}
	return found;
}

/* the sample nearest to @point but at least @apart from @not (else @point's) */
static guint
nearest_apart(
	GArray       *floor,
	const gfloat *point,
	const gfloat *not,
	gfloat        apart
){
	gfloat best;
	gint found;
	guint i;

	best = G_MAXFLOAT;
	found = -1;
	for (i = 0; i < floor->len; i++) {
		const gfloat *at;
		gfloat d;

		at = &g_array_index(floor, gfloat, i * 3);
		if (flat2(at, not) < apart * apart)
			continue;
		d = flat2(at, point);
		if (d < best) {
			best = d;
			found = (gint)i;
		}
	}
	return found >= 0 ? (guint)found : nearest(floor, point);
}

static void
add_point(
	LfPvpMapLayout     *out,
	LfPvpObjectiveKind  kind,
	gint                team,
	const gfloat       *at,
	const gfloat       *arrival
){
	LfPvpMapPoint *p;

	if (out->n_points >= LF_PVP_MAP_MAX_POINTS)
		return;
	p = &out->points[out->n_points++];
	p->kind = kind;
	p->team = team;
	p->at[0] = (gdouble)(at[0] - arrival[0]);
	p->at[1] = (gdouble)(at[1] - arrival[1]);
	p->at[2] = (gdouble)(at[2] - arrival[2]);
}

/*
 * nothing_overhead:
 * M21 integration: whether the space over @at is free up to @height
 * metres (just under the room's usual ceiling), looked at from above: a
 * ray cast down from there at @at and four points a metre round it
 * (an arm's reach: nothing to stand under or against) lands on the floor, not on furniture.  Daggerfall's models
 * have no faces underneath, so a ray cast up from the floor goes through
 * a table top or a gallery (v0.13's siege base stood under one); one cast
 * down meets it.
 */
static gboolean
nothing_overhead(
	LfCollisionWorld *collision,
	const gfloat     *at,
	gfloat            height
){
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	static const gfloat around[5][2] = {
		{ 0.0f, 0.0f }, { LAYOUT_OPEN_REACH, 0.0f }, { -LAYOUT_OPEN_REACH, 0.0f },
		{ 0.0f, LAYOUT_OPEN_REACH }, { 0.0f, -LAYOUT_OPEN_REACH }
	};
	guint k;

	for (k = 0; k < G_N_ELEMENTS(around); k++) {
		LfCollisionHit hit;
		gfloat from[3];

		from[0] = at[0] + around[k][0];
		from[1] = at[1] + height;
		from[2] = at[2] + around[k][1];
		if (lf_collision_world_raycast(collision, from, down, height, &hit) &&
		    hit.distance < height - 0.4f)
			return FALSE;
	}
	return TRUE;
}

gboolean
lf_pvp_map_layout(
	LfSession       *session,
	const gchar     *map,
	LfPvpMapLayout  *out,
	gdouble         *out_arrival,
	GError         **error
){
	g_autofree gchar *key = NULL;
	g_autoptr(GArray) floor = NULL;
	LfWorld *world;
	LfNavGrid *grid;
	gfloat arrival[3];
	gfloat a[3];
	gfloat b[3];
	gfloat taken[6 * 3];
	guint region;
	gint dx;
	gint dz;
	guint t;

	g_return_val_if_fail(LF_IS_SESSION(session), FALSE);
	g_return_val_if_fail(map != NULL && out != NULL, FALSE);

	memset(out, 0, sizeof(*out));
	world = lf_session_get_world(session);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world to lay %s out in", map);
		return FALSE;
	}

	/* --- the hall, as every client builds it --- */
	lf_pvp_map_register(world);
	key = g_strdup_printf(LF_PVP_INTERIOR_PREFIX ":%s:1", map);
	if (!lf_world_enter_custom_interior(world, key, error))
		return FALSE;
	lf_session_get_player_position(session, arrival);
	grid = lf_nav_grid_ensure_for_world(world, error);
	if (grid == NULL || !lf_nav_grid_project(grid, arrival, NULL) ||
	    (region = lf_nav_grid_get_region(grid, arrival)) == 0) {
		if (error != NULL && *error == NULL)
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: no walkable floor at the arrival", map);
		(void)lf_world_exit_interior(world, NULL);
		return FALSE;
	}

	/* --- the floor connected to the arrival, a sample per metre --- */
	/* one element is one sample: three floats */
	floor = g_array_new(FALSE, FALSE, 3 * sizeof(gfloat));
	for (dx = -LAYOUT_RADIUS; dx <= LAYOUT_RADIUS; dx++) {
		for (dz = -LAYOUT_RADIUS; dz <= LAYOUT_RADIUS; dz++) {
			gfloat probe[3];
			gfloat at[3];

			probe[0] = arrival[0] + (gfloat)dx;
			probe[1] = arrival[1] + 0.3f;
			probe[2] = arrival[2] + (gfloat)dz;
			if (!lf_nav_grid_project(grid, probe, at) || lf_nav_grid_get_region(grid, at) != region ||
			    fabsf(at[1] - arrival[1]) > 1.5f)
				continue;
			g_array_append_vals(floor, at, 1);
		}
	}
	if (floor->len < LAYOUT_MIN_SAMPLES) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s: only %u floor samples around the arrival", map,
		            floor->len);
		(void)lf_world_exit_interior(world, NULL);
		return FALSE;
	}
	/* M19 integration: the map's points stand in the open, not under a
	 * table (the walk grid lets an agent stand anywhere with head room):
	 * only samples whose space above reaches LAYOUT_OPEN_SHARE of the
	 * room's usual height (the median, the ceiling for most), while
	 * enough of them are left */
	{
		g_autoptr(GArray) open = NULL;
		g_autoptr(GArray) heights = NULL;
		g_autoptr(GArray) sorted = NULL;
		LfCollisionWorld *collision;
		gfloat median;
		guint i;

		collision = lf_world_get_collision(world);
		heights = g_array_new(FALSE, FALSE, sizeof(gfloat));
		for (i = 0; collision != NULL && i < floor->len; i++) {
			static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
			LfCollisionHit hit;
			const gfloat *at;
			gfloat from[3];
			gfloat height;

			at = &g_array_index(floor, gfloat, i * 3);
			from[0] = at[0];
			from[1] = at[1] + 0.1f;
			from[2] = at[2];
			height = lf_collision_world_raycast(collision, from, up, LAYOUT_OPEN_MAX, &hit) ? hit.distance
			                                                                                : LAYOUT_OPEN_MAX;
			g_array_append_val(heights, height);
		}
		if (heights->len == floor->len && heights->len > 0) {
			sorted = g_array_copy(heights);
			g_array_sort(sorted, compare_floats);
			median = g_array_index(sorted, gfloat, sorted->len / 2);
			open = g_array_new(FALSE, FALSE, 3 * sizeof(gfloat));
			for (i = 0; i < floor->len; i++)
				if (g_array_index(heights, gfloat, i) >= median * LAYOUT_OPEN_SHARE &&
				    nothing_overhead(collision, &g_array_index(floor, gfloat, i * 3),
				                     MAX(median * LAYOUT_OVERHEAD_SHARE, 1.0f)))
					g_array_append_vals(open, &g_array_index(floor, gfloat, i * 3), 1);
			if (open->len >= LAYOUT_MIN_SAMPLES) {
				g_array_unref(floor);
				floor = g_steal_pointer(&open);
			}
		}

		/* M21 integration: and room round it: eight rays at chest height
		 * reach LAYOUT_CLEARANCE before a wall or a piece of furniture
		 * (v0.13's siege base stood in a corner facing a tall table) */
		if (collision != NULL) {
			g_autoptr(GArray) clear = NULL;

			clear = g_array_new(FALSE, FALSE, 3 * sizeof(gfloat));
			for (i = 0; i < floor->len; i++) {
				const gfloat *at;
				gboolean roomy;
				guint k;

				at = &g_array_index(floor, gfloat, i * 3);
				roomy = TRUE;
				for (k = 0; k < 8 && roomy; k++) {
					LfCollisionHit hit;
					gfloat from[3];
					gfloat dir[3];
					gdouble angle;

					angle = (gdouble)k * G_PI / 4.0;
					dir[0] = (gfloat)cos(angle);
					dir[1] = 0.0f;
					dir[2] = (gfloat)sin(angle);
					from[0] = at[0];
					from[1] = at[1] + LAYOUT_CLEARANCE_HEIGHT;
					from[2] = at[2];
					if (lf_collision_world_raycast(collision, from, dir, LAYOUT_CLEARANCE, &hit))
						roomy = FALSE;
				}
				if (roomy)
					g_array_append_vals(clear, at, 1);
			}
			if (clear->len >= LAYOUT_MIN_SAMPLES) {
				g_array_unref(floor);
				floor = g_steal_pointer(&clear);
			}
		}
	}

	/* --- the bases: the two connected places furthest apart --- */
	memcpy(taken, arrival, sizeof(arrival));
	memcpy(a, &g_array_index(floor, gfloat, furthest(floor, taken, 1) * 3), sizeof(a));
	memcpy(b, &g_array_index(floor, gfloat, furthest(floor, a, 1) * 3), sizeof(b));
	for (t = 0; t < 3; t++) {
		out->spawn[0][t] = (gdouble)(a[t] - arrival[t]);
		out->spawn[1][t] = (gdouble)(b[t] - arrival[t]);
	}
	add_point(out, LF_PVP_OBJECTIVE_BASE, 0, a, arrival);
	add_point(out, LF_PVP_OBJECTIVE_BASE, 1, b, arrival);

	if (g_strcmp0(map, "capture-the-flag") == 0) {
		/* each flag stands by its base, a step and a half away */
		add_point(out, LF_PVP_OBJECTIVE_FLAG, 0, &g_array_index(floor, gfloat, nearest_apart(floor, a, a, 1.5f) * 3),
		          arrival);
		add_point(out, LF_PVP_OBJECTIVE_FLAG, 1, &g_array_index(floor, gfloat, nearest_apart(floor, b, b, 1.5f) * 3),
		          arrival);
	} else if (g_strcmp0(map, "resource-control") == 0) {
		gfloat middle[3];
		guint n;

		/* one well in the middle, two spread from it and from the bases */
		for (t = 0; t < 3; t++)
			middle[t] = (a[t] + b[t]) / 2.0f;
		memcpy(&taken[0], a, sizeof(a));
		memcpy(&taken[3], b, sizeof(b));
		memcpy(&taken[6], &g_array_index(floor, gfloat, nearest(floor, middle) * 3), 3 * sizeof(gfloat));
		add_point(out, LF_PVP_OBJECTIVE_NODE, -1, &taken[6], arrival);
		for (n = 0; n < 2; n++) {
			guint i;

			i = furthest(floor, taken, 3 + n);
			memcpy(&taken[(3 + n) * 3], &g_array_index(floor, gfloat, i * 3), 3 * sizeof(gfloat));
			add_point(out, LF_PVP_OBJECTIVE_NODE, -1, &taken[(3 + n) * 3], arrival);
		}
	} else if (g_strcmp0(map, "iliac-siege") == 0) {
		gfloat gate[3];
		gfloat first[3];
		gfloat banner[3];

		/* the gates a third of the way from the attackers (A), two
		 * apart; the banner by the defenders (B), a little toward A */
		for (t = 0; t < 3; t++) {
			gate[t] = a[t] + (b[t] - a[t]) * 0.35f;
			banner[t] = b[t] + (a[t] - b[t]) * 0.1f;
		}
		memcpy(first, &g_array_index(floor, gfloat, nearest(floor, gate) * 3), sizeof(first));
		add_point(out, LF_PVP_OBJECTIVE_GATE, 1, first, arrival);
		add_point(out, LF_PVP_OBJECTIVE_GATE, 1, &g_array_index(floor, gfloat, nearest_apart(floor, gate, first, 2.0f) * 3),
		          arrival);
		add_point(out, LF_PVP_OBJECTIVE_BANNER, 1, &g_array_index(floor, gfloat, nearest(floor, banner) * 3), arrival);
	}
	out->walkable = TRUE;
	if (out_arrival != NULL)
		for (t = 0; t < 3; t++)
			out_arrival[t] = (gdouble)arrival[t];
	/* the session goes back where it was (the room source re-enters its
	 * spaces from saved states anyway) */
	(void)lf_world_exit_interior(world, NULL);
	return TRUE;
}
