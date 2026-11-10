/*
 * lf-nav-mesh.c - the navigation mesh of a dungeon or interior
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Input for libregnum's LrgNavPolyMesh, the door filter, and the
 * walk-grid semantics of #LfNavigator on top of its queries:
 *
 * - static triangles: walkable, except water (left out, as the grid
 *   does: pools are walked on their floors) and ladders (obstacles; a
 *   link per ladder instead);
 * - action models and containers: their collision at the pose the
 *   collision world holds now (walkable faces are floors: platforms,
 *   the Mantellan Crux's walkways), as the grid's rasterise_objects();
 * - action doors: not rasterised (an open door would otherwise wall
 *   off the side it swung to, a closed one its doorway); an area box
 *   around the closed slab tags the doorway instead.  Tag i + 1 is the
 *   i-th door; LADDER_TAG marks ladder links.
 */

#include "librefall.h"
#include "entity/lf-nav-mesh.h"
#include "entity/lf-nav-mesh-private.h"
#include "physics/lf-physics-private.h"

#include <math.h>
#include <string.h>

#define ATTACH_KEY "lf-nav-mesh"
#define FAILED_KEY "lf-nav-mesh-failed"
#define CACHE_KEY "lf-nav-mesh-cache"

/* the tag of every ladder link */
#define LADDER_TAG (0x7fffffffu)

/* M24: the tag of every leap link (a drop the player survives and the
 * climb back up the wall); the door filter asks the caller about
 * LF_NAV_MESH_LEAP_ID, so only the player's planners take them */
#define LEAP_TAG (0x7ffffffeu)

/* M24: a leap's drop with no wall to climb back (a balcony's edge): its
 * own tag, asked about as LF_NAV_MESH_DROP_ID */
#define DROP_TAG (0x7ffffffdu)

/* M24: jump links: tags JUMP_TAG_BASE | gap decimetres << 8 | rise
 * decimetres + 128 (jump_tag()), asked about as LF_NAV_MESH_JUMP_ID with
 * the same low bits.  A gap JUMP_MIN_GAP .. JUMP_MAX_GAP out (sampled
 * every JUMP_GAP_STEP), a landing JUMP_MAX_DROP below to JUMP_MAX_RISE
 * above the take-off; the caller's own jump decides which it takes. */
/* pass 2 (the jumps) is on (v0.25.3): Lysandus' Tomb's pit is crossed
 * on one.  Only the agent with flight on takes them (it flies each,
 * hop_ahead() in lf-agent.c); a landing below needs room for the capsule
 * up to the take-off (jump_open()).  The links join the mesh's regions,
 * so a floor projection in the feet's region may pick a floor only a
 * jump reaches (The Azargoth Web, Dunore Laboratory turned them off
 * before); see docs/entity/navigation.org, "Jump links".  2 turns them
 * off. */
#define JUMP_PASSES     (3u)

/* M24: long falls (pass 3): a floor LEAP_MAX .. FALL_MAX below a flat
 * polygon's ledge, open air down to it: a one-way link tagged
 * FALL_TAG_BASE | height decimetres, asked about as LF_NAV_MESH_FALL_ID
 * with the same low bits; dear (FALL_COST, FALL_COST_PER_METRE), so a walk
 * or a leap wins whenever there is one */
#define FALL_MAX            (40.0f)
#define FALL_TAG_BASE       (0x7ffe0000u)
#define FALL_COST           (60.0f)
#define FALL_COST_PER_METRE (5.0f)
/* ... and its landing must take the body anywhere FALL_DRIFT_STEP ..
 * FALL_DRIFT out (fall_clear()) */
#define FALL_DRIFT_STEP     (0.6f)
#define FALL_DRIFT          (3.0f)
#define FALL_SIDE           (0.8f)
#define JUMP_TAG_BASE   (0x7fff0000u)
#define JUMP_TAG_MASK   (0xffff0000u)
#define JUMP_MIN_GAP    (0.8f)
#define JUMP_MAX_GAP    (5.0f)
#define JUMP_GAP_STEP   (0.2f)
#define JUMP_MAX_RISE   (0.6f)
#define JUMP_MAX_DROP   (4.0f)

/* leaps: ledges are looked at every LEAP_STEP metres along a polygon's
 * side, LEAP_OUT past it; a floor LEAP_MIN (the bake's own drops end at
 * LF_NAV_MESH_MAX_DROP) to LEAP_MAX below (one storey of a dungeon
 * block, 6.4 m: a fall that hurts a little past 5 m, a climb a player
 * makes) is a landing when the air between is open.  A leap costs
 * LEAP_COST plus LEAP_COST_PER_METRE a metre of height, so a walk round
 * is taken when there is one. */
#define LEAP_STEP           (1.0f)
#define LEAP_OUT            (0.6f)
#define LEAP_WIDTH          (0.35f)
#define LEAP_MIN            (LF_NAV_MESH_MAX_DROP)
#define LEAP_MAX            (6.6f)
#define LEAP_COST           (6.0f)
#define LEAP_COST_PER_METRE (2.0f)
#define LEAP_CLIMB_PER_METRE (6.0f)
/* M24: the tallest climb back a leap's drop counts on (two ways) */
#define LEAP_SURE_CLIMB     (4.0f)

/* M24: steps.  A stair riser a little over LF_NAV_MESH_MAX_CLIMB (a
 * sloped tread's low end over the next floor) is neither walked (the
 * climb is measured on the real heights) nor dropped (the bake's drops
 * are measured in whole layers), so the floors of some stairs have no
 * way between them.  A floor STEP_MIN .. STEP_MAX below any polygon's
 * side (flat or not) is a step: leap links both ways, as a leap of no
 * height (the player climbs the riser: the motor steps 0.4 m). */
#define STEP_MIN            (LF_NAV_MESH_MAX_CLIMB)
#define STEP_MAX            (1.2f)

/* how far below the feet a floor may be (as the grid's PROJECT_DROP) */
#define PROJECT_DROP (3.0f)

/* feet farther than this (flat, summed axes) from their floor are off the mesh */
#define ON_MESH (0.15f)

/* extents a path's projected ends are snapped with */
#define SNAP_EXTENT (0.3f)

/* door boxes reach this far past the slab and below/above its bottom */
#define DOOR_MARGIN (LF_NAV_MESH_CELL_SIZE * 1.5f)
#define DOOR_BELOW (0.6f)
#define DOOR_ABOVE (0.6f)

struct _LfNavMesh {
	GObject         parent_instance;

	LrgNavPolyMesh *mesh;
	GArray         *doors;          /* guint64 load ids, tag = index + 1 */
	guint           n_ladders;
	gboolean        ladders;
	GArray         *ladder_ends;    /* gfloat foot[3] top[3] per ladder link */
	guint           n_leaps;
	guint           n_blocks;       /* portals the walkers' path repair removed */
	guint          *walk_regions;   /* M24: each polygon's region before the jump links */
	guint           n_walk_regions; /* polygons in walk_regions */
};

static void lf_nav_mesh_navigator_init(LfNavigatorInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(LfNavMesh, lf_nav_mesh, G_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(LF_TYPE_NAVIGATOR, lf_nav_mesh_navigator_init))

/* what lf_nav_mesh_attach() leaves on the collision world */
typedef struct {
	LfNavMesh *mesh;
	LfScene   *scene;           /* weak */
	gboolean   tied;
} Attachment;

static void
attachment_free(gpointer data)
{
	Attachment *attachment;

	attachment = (Attachment *)data;
	g_clear_weak_pointer(&attachment->scene);
	g_clear_object(&attachment->mesh);
	g_free(attachment);
}

static void
lf_nav_mesh_finalize(GObject *object)
{
	LfNavMesh *self;

	self = LF_NAV_MESH(object);
	g_clear_object(&self->mesh);
	g_clear_pointer(&self->doors, g_array_unref);
	g_clear_pointer(&self->ladder_ends, g_array_unref);
	g_clear_pointer(&self->walk_regions, g_free);
	G_OBJECT_CLASS(lf_nav_mesh_parent_class)->finalize(object);
}

static void
lf_nav_mesh_class_init(LfNavMeshClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_nav_mesh_finalize;
}

/* the libregnum mesh with librefall's agent */
static LrgNavPolyMesh *
new_poly_mesh(void)
{
	LrgNavPolyMesh *mesh;

	mesh = lrg_nav_poly_mesh_new();
	g_object_set(mesh,
	             "cell-size", (gfloat)LF_NAV_MESH_CELL_SIZE,
	             "cell-height", (gfloat)LF_NAV_MESH_CELL_HEIGHT,
	             "agent-radius", (gfloat)LF_NAV_MESH_AGENT_RADIUS,
	             "agent-height", (gfloat)LF_NAV_MESH_AGENT_HEIGHT,
	             "max-climb", (gfloat)LF_NAV_MESH_MAX_CLIMB,
	             "max-slope", (gfloat)LF_NAV_MESH_MAX_SLOPE,
	             "max-drop", (gfloat)LF_NAV_MESH_MAX_DROP,
	             "corner-margin", (gfloat)LF_NAV_MESH_CORNER_MARGIN,
	             NULL);
	lrg_nav_poly_mesh_set_tag_enabled(mesh, LADDER_TAG, FALSE);
	return mesh;
}

static void
lf_nav_mesh_init(LfNavMesh *self)
{
	self->mesh = new_poly_mesh();
	self->doors = g_array_new(FALSE, FALSE, sizeof(guint64));
}

LfNavMesh *
lf_nav_mesh_new(void)
{
	return (LfNavMesh *)g_object_new(LF_TYPE_NAV_MESH, NULL);
}

/* ------------------------------------------------------------------ */
/* Bake                                                                 */

/* the world-space triangles of @geometry under @transform */
static void
add_transformed(
	LrgNavPolyMesh      *mesh,
	LfCollisionGeometry *geometry,
	const LfTransform   *transform,
	gboolean             walkable
){
	g_autoptr(GArray) out = NULL;
	const gfloat *vertices;
	guint n_floats;
	guint i;

	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	if (vertices == NULL || n_floats < 9)
		return;
	out = g_array_sized_new(FALSE, FALSE, sizeof(gfloat), n_floats);
	g_array_set_size(out, n_floats - n_floats % 9);
	for (i = 0; i + 3 <= out->len; i += 3)
		lf_transform_apply(transform, vertices + i, &g_array_index(out, gfloat, i));
	lrg_nav_poly_mesh_add_triangles(mesh, (const gfloat *)(gpointer)out->data, out->len, walkable);
}

/* the box of an object's local bounds under @transform */
static void
transformed_bounds(
	LfSceneObject     *object,
	const LfTransform *transform,
	gfloat            *lo,
	gfloat            *hi
){
	gfloat min[3];
	gfloat max[3];
	guint corner;
	guint k;

	lf_scene_object_get_local_bounds(object, min, max);
	for (k = 0; k < 3; k++) {
		lo[k] = G_MAXFLOAT;
		hi[k] = -G_MAXFLOAT;
	}
	for (corner = 0; corner < 8; corner++) {
		gfloat p[3];
		gfloat q[3];

		p[0] = (corner & 1u) ? max[0] : min[0];
		p[1] = (corner & 2u) ? max[1] : min[1];
		p[2] = (corner & 4u) ? max[2] : min[2];
		lf_transform_apply(transform, p, q);
		for (k = 0; k < 3; k++) {
			lo[k] = MIN(lo[k], q[k]);
			hi[k] = MAX(hi[k], q[k]);
		}
	}
}

/* M24: an action model at least this tall is a moving wall to the mesh */
#define WALL_MIN_HEIGHT (LF_NAV_MESH_AGENT_HEIGHT * 1.5f)

/* whether @object's own action moves it (a sliding or rising wall, a
 * pillar, a turning door-like slab), as opposed to a lever's throw */
static gboolean
moving_wall(LfSceneObject *object)
{
	const LfSceneObjectAction *action;

	action = lf_scene_object_get_action(object);
	if (action == NULL)
		return FALSE;
	switch (action->kind) {
	case LF_ACTION_KIND_TRANSLATION:
	case LF_ACTION_KIND_POSITIVE_X:
	case LF_ACTION_KIND_NEGATIVE_X:
	case LF_ACTION_KIND_POSITIVE_Y:
	case LF_ACTION_KIND_NEGATIVE_Y:
	case LF_ACTION_KIND_POSITIVE_Z:
	case LF_ACTION_KIND_NEGATIVE_Z:
	case LF_ACTION_KIND_ROTATION:
		return TRUE;
	default:
		return FALSE;
	}
}

/* ladder triangles grouped into ladders by overlapping bounds */
typedef struct {
	gfloat lo[3];
	gfloat hi[3];
} Ladder;

static void
add_ladder_triangle(
	GArray       *ladders,
	const gfloat *t
){
	Ladder l;
	guint i;
	guint k;

	for (k = 0; k < 3; k++) {
		l.lo[k] = MIN(t[k], MIN(t[3 + k], t[6 + k]));
		l.hi[k] = MAX(t[k], MAX(t[3 + k], t[6 + k]));
	}
	for (i = 0; i < ladders->len; i++) {
		Ladder *o;

		o = &g_array_index(ladders, Ladder, i);
		if (o->lo[0] - 0.2f <= l.hi[0] && l.lo[0] <= o->hi[0] + 0.2f &&
		    o->lo[1] - 0.2f <= l.hi[1] && l.lo[1] <= o->hi[1] + 0.2f &&
		    o->lo[2] - 0.2f <= l.hi[2] && l.lo[2] <= o->hi[2] + 0.2f) {
			for (k = 0; k < 3; k++) {
				o->lo[k] = MIN(o->lo[k], l.lo[k]);
				o->hi[k] = MAX(o->hi[k], l.hi[k]);
			}
			return;
		}
	}
	g_array_append_val(ladders, l);
}

/* joins ladders whose bounds overlap until none do */
static void
merge_ladders(GArray *ladders)
{
	gboolean merged;
	guint i;
	guint j;
	guint k;

	do {
		merged = FALSE;
		for (i = 0; i < ladders->len && !merged; i++) {
			for (j = i + 1; j < ladders->len && !merged; j++) {
				Ladder *a = &g_array_index(ladders, Ladder, i);
				const Ladder *b = &g_array_index(ladders, Ladder, j);

				if (a->lo[0] - 0.2f <= b->hi[0] && b->lo[0] <= a->hi[0] + 0.2f &&
				    a->lo[1] - 0.2f <= b->hi[1] && b->lo[1] <= a->hi[1] + 0.2f &&
				    a->lo[2] - 0.2f <= b->hi[2] && b->lo[2] <= a->hi[2] + 0.2f) {
					for (k = 0; k < 3; k++) {
						a->lo[k] = MIN(a->lo[k], b->lo[k]);
						a->hi[k] = MAX(a->hi[k], b->hi[k]);
					}
					g_array_remove_index_fast(ladders, j);
					merged = TRUE;
				}
			}
		}
	} while (merged);
}

GArray *
lf_nav_mesh_collect_ladders(
	const gfloat  *vertices,
	guint          n_floats,
	const guint32 *tags,
	guint          n_tags
){
	g_autoptr(GArray) ladders = NULL;
	GArray *boxes;
	guint i;

	ladders = g_array_new(FALSE, FALSE, sizeof(Ladder));
	for (i = 0; vertices != NULL && tags != NULL && i + 9 <= n_floats; i += 9)
		if (i / 9 < n_tags && tags[i / 9] == LF_COLLISION_TAG_LADDER)
			add_ladder_triangle(ladders, vertices + i);
	merge_ladders(ladders);
	boxes = g_array_sized_new(FALSE, FALSE, sizeof(gfloat), ladders->len * 6);
	for (i = 0; i < ladders->len; i++) {
		const Ladder *l;

		l = &g_array_index(ladders, Ladder, i);
		g_array_append_vals(boxes, l->lo, 3);
		g_array_append_vals(boxes, l->hi, 3);
	}
	return boxes;
}

void
lf_nav_mesh_ladder_ends(
	const gfloat *box,
	gfloat       *foot,
	gfloat       *top
){
	foot[0] = top[0] = (box[0] + box[3]) * 0.5f;
	foot[2] = top[2] = (box[2] + box[5]) * 0.5f;
	foot[1] = box[1];
	top[1] = box[4];
}

/*
 * leap_open:
 * Whether the player's capsule (LEAP_WIDTH to either side of the middle)
 * walks off the ledge at @edge along @normal (flat, unit) and falls
 * free onto the floor at @landing_y: rays from just inside the ledge out
 * past LEAP_OUT at LEAP_HEIGHTS above it meet nothing, and rays down
 * from the head's height at the middle and the four sides of the spot
 * LEAP_OUT out first meet the landing; both ends are static floor (no
 * lift, platform or pillar, which move away) unless @movers (a step, or
 * a long fall: the mesh is baked again whenever the agent moves one).
 */
static gboolean
leap_open(
	LfCollisionWorld *collision,
	const gfloat     *edge,
	const gfloat     *normal,
	gfloat            landing_y,
	gboolean          movers,
	gfloat            deepest
){
	/* M24: 0.45 m too, just over the motor's step: a lip at the ledge
	 * the walker cannot step over (Lysandus' Tomb's notch over the corridor
	 * below held it for hours) is no leap */
	static const gfloat heights[4] = { 0.45f, 0.5f, 1.2f, 1.7f };
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	static const gfloat spots[5][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f } };
	gfloat along[2];
	guint h;
	guint k;

	/* the side's direction */
	along[0] = -normal[1];
	along[1] = normal[0];
	for (h = 0; h < G_N_ELEMENTS(heights); h++) {
		for (k = 0; k < 3; k++) {
			gfloat offset = ((gfloat)k - 1.0f) * LEAP_WIDTH;
			gfloat origin[3];
			gfloat direction[3];

			origin[0] = edge[0] - normal[0] * 0.1f + along[0] * offset;
			origin[1] = edge[1] + heights[h];
			origin[2] = edge[2] - normal[1] * 0.1f + along[1] * offset;
			direction[0] = normal[0];
			direction[1] = 0.0f;
			direction[2] = normal[1];
			if (lf_collision_world_raycast(collision, origin, direction, LEAP_OUT + LEAP_WIDTH + 0.1f, NULL))
				return FALSE;
		}
	}
	for (k = 0; k < G_N_ELEMENTS(spots); k++) {
		LfCollisionHit hit;
		gfloat origin[3];

		origin[0] = edge[0] + normal[0] * (LEAP_OUT + spots[k][1] * LEAP_WIDTH) + along[0] * spots[k][0] * LEAP_WIDTH;
		origin[1] = edge[1] + heights[G_N_ELEMENTS(heights) - 1];
		origin[2] = edge[2] + normal[1] * (LEAP_OUT + spots[k][1] * LEAP_WIDTH) + along[1] * spots[k][0] * LEAP_WIDTH;
		if (!lf_collision_world_raycast(collision, origin, down, deepest + 3.0f, &hit) ||
		    fabsf(hit.position[1] - landing_y) > 0.3f ||
		    (!movers && hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE))
			return FALSE;
	}
	/* the ledge itself is the dungeon's floor, not a lift or a pillar
	 * that moves away */
	{
		LfCollisionHit hit;
		gfloat origin[3];

		origin[0] = edge[0] - normal[0] * 0.3f;
		origin[1] = edge[1] + 0.5f;
		origin[2] = edge[2] - normal[1] * 0.3f;
		if (!lf_collision_world_raycast(collision, origin, down, 1.0f, &hit) ||
		    (!movers && hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE))
			return FALSE;
	}
	return TRUE;
}

/*
 * leap_wall:
 * Whether the climb back from @landing is up a wall: rays from the
 * landing back toward the ledge (against @normal) at every metre from
 * the knee to a metre under the ledge's height (@height above) meet a
 * wall within LEAP_OUT + LEAP_WIDTH (a balcony's edge over open floor
 * is no wall to climb).
 */
static gboolean
leap_wall(
	LfCollisionWorld *collision,
	const gfloat     *landing,
	const gfloat     *normal,
	gfloat            height
){
	gfloat up;

	for (up = 0.5f; up < height - 1.0f; up += 1.0f) {
		gfloat origin[3];
		gfloat direction[3];

		origin[0] = landing[0];
		origin[1] = landing[1] + up;
		origin[2] = landing[2];
		direction[0] = -normal[0];
		direction[1] = 0.0f;
		direction[2] = -normal[1];
		if (!lf_collision_world_raycast(collision, origin, direction, LEAP_OUT + LEAP_WIDTH + 0.2f, NULL))
			return FALSE;
	}
	return TRUE;
}

/* the tag of a jump link with @gap_dm decimetres to reach and @rise_dm
 * of rise (-127 .. 127) */
static guint32
jump_tag(
	guint gap_dm,
	gint  rise_dm
){
	return JUMP_TAG_BASE | ((guint32)MIN(gap_dm, 255u) << 8) | (guint32)(CLAMP(rise_dm, -127, 127) + 128);
}

gboolean
lf_nav_mesh_decode_fall(
	guint64  load_id,
	gfloat  *height
){
	if ((load_id & ~G_GUINT64_CONSTANT(0xffff)) != LF_NAV_MESH_FALL_ID)
		return FALSE;
	if (height != NULL)
		*height = (gfloat)(load_id & 0xffffu) * 0.1f;
	return TRUE;
}

gboolean
lf_nav_mesh_decode_jump(
	guint64  load_id,
	gfloat  *gap,
	gfloat  *rise
){
	if ((load_id & ~G_GUINT64_CONSTANT(0xffff)) != LF_NAV_MESH_JUMP_ID)
		return FALSE;
	if (gap != NULL)
		*gap = (gfloat)((load_id >> 8) & 0xffu) * 0.1f;
	if (rise != NULL)
		*rise = (gfloat)((gint)(load_id & 0xffu) - 128) * 0.1f;
	return TRUE;
}

/*
 * jump_open:
 * Whether the capsule flies from @edge along @normal to @landing (flat
 * @gap away): rays across from just inside the ledge at the knee, the
 * chest and the head over the higher of both ends, across the
 * capsule's width, meet nothing on the way; a landing below has room
 * for the capsule straight up to the take-off's height.
 */
static gboolean
jump_open(
	LfCollisionWorld *collision,
	const gfloat     *edge,
	const gfloat     *normal,
	const gfloat     *landing,
	gfloat            gap
){
	static const gfloat heights[3] = { 0.5f, 1.2f, 1.7f };
	gfloat along[2];
	gfloat base;
	guint h;
	guint k;

	along[0] = -normal[1];
	along[1] = normal[0];
	base = MAX(edge[1], landing[1]);
	for (h = 0; h < G_N_ELEMENTS(heights); h++) {
		for (k = 0; k < 3; k++) {
			gfloat offset = ((gfloat)k - 1.0f) * LEAP_WIDTH;
			gfloat origin[3];
			gfloat direction[3];

			origin[0] = edge[0] - normal[0] * 0.1f + along[0] * offset;
			origin[1] = base + heights[h];
			origin[2] = edge[2] - normal[1] * 0.1f + along[1] * offset;
			direction[0] = normal[0];
			direction[1] = 0.0f;
			direction[2] = normal[1];
			if (lf_collision_world_raycast(collision, origin, direction, gap + 0.1f, NULL))
				return FALSE;
		}
	}
	/* M24: a landing below: the capsule stands there and rises to the
	 * take-off's height without a ceiling (in Lysandus' Tomb a corridor
	 * ran on under a slab beside the ledge, and the jump "down" to it
	 * went through the slab) */
	if (landing[1] < edge[1] - LF_NAV_MESH_MAX_CLIMB) {
		LfCollisionMove move;
		gfloat feet[3];
		gfloat motion[3];

		feet[0] = landing[0];
		feet[1] = landing[1] + 0.05f;
		feet[2] = landing[2];
		motion[0] = 0.0f;
		motion[1] = edge[1] - landing[1] + 0.3f;
		motion[2] = 0.0f;
		if (lf_collision_world_move_capsule(collision, feet, LF_PLAYER_MOTOR_RADIUS, LF_PLAYER_MOTOR_STANDING_HEIGHT,
		                                    motion, 0.0f, 45.0f, &move) &&
		    (move.hit_ceiling || move.position[1] - feet[1] < motion[1] * 0.9f))
			return FALSE;
	}
	return TRUE;
}

/*
 * add_jump:
 * M24: from the ledge at @edge (a side of polygon @p, no floor LEAP_OUT
 * out at its height), the nearest floor straight out JUMP_MIN_GAP ..
 * JUMP_MAX_GAP away and JUMP_MAX_DROP below to JUMP_MAX_RISE above it,
 * of another polygon, with open air across: a one-way jump link tagged
 * with the gap and the rise (jump_tag()).  A mover at rest may be either
 * end (a row of step blocks).  TRUE when a link was added.
 */
static gboolean
add_jump(
	LrgNavPolyMesh   *mesh,
	LfCollisionWorld *collision,
	GHashTable       *pairs,
	guint             p,
	const gfloat     *ledge,
	const gfloat     *normal
){
	gfloat d;

	for (d = JUMP_MIN_GAP; d <= JUMP_MAX_GAP; d += JUMP_GAP_STEP) {
		gfloat centre[3];
		gfloat band[3];
		gfloat landing[3];
		gfloat edge[3];
		gint64 key;
		gint64 *stored;
		guint landing_poly;

		centre[0] = ledge[0] + normal[0] * d;
		centre[1] = ledge[1] + (JUMP_MAX_RISE - JUMP_MAX_DROP) * 0.5f;
		centre[2] = ledge[2] + normal[1] * d;
		band[0] = band[2] = JUMP_GAP_STEP * 0.6f;
		band[1] = (JUMP_MAX_RISE + JUMP_MAX_DROP) * 0.5f;
		if (!lrg_nav_poly_mesh_find_nearest(mesh, centre, band, landing, &landing_poly))
			continue;
		/* the first floor out is the landing: itself, or nothing */
		if (landing_poly == p)
			return FALSE;
		key = ((gint64)p << 32) | (gint64)landing_poly;
		if (g_hash_table_contains(pairs, &key))
			return FALSE;
		if (!jump_open(collision, ledge, normal, landing, d))
			return FALSE;
		stored = g_new(gint64, 1);
		*stored = key;
		g_hash_table_add(pairs, stored);
		memcpy(edge, ledge, sizeof(edge));
		edge[0] -= normal[0] * 0.1f;
		edge[2] -= normal[1] * 0.1f;
		return lrg_nav_poly_mesh_add_link(mesh, edge, landing, FALSE, LEAP_COST + d,
		                                  jump_tag((guint)ceilf(d * 10.0f),
		                                           (gint)floorf((landing[1] - edge[1]) * 10.0f + 0.5f))) !=
		       LRG_NAV_POLY_MESH_INVALID;
	}
	return FALSE;
}

/*
 * fall_clear:
 * M24: a long fall's landing is as wide as the body's drift: rays down
 * from @edge's height at FALL_DRIFT_STEP .. FALL_DRIFT out along
 * @normal, at the middle and to either side, all meet the
 * floor at @landing_y (within 0.3 m) first (FALL_SIDE to either side).  A body walked off an edge
 * keeps its ground speed in the air: off a 40 m fall it lands metres out.
 */
static gboolean
fall_clear(
	LfCollisionWorld *collision,
	const gfloat     *edge,
	const gfloat     *normal,
	gfloat            landing_y
){
	static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	gfloat along[2];
	gfloat d;
	gint k;

	along[0] = -normal[1];
	along[1] = normal[0];
	for (d = FALL_DRIFT_STEP; d <= FALL_DRIFT + 1e-3f; d += FALL_DRIFT_STEP) {
		for (k = -1; k <= 1; k++) {
			LfCollisionHit hit;
			gfloat origin[3];

			origin[0] = edge[0] + normal[0] * d + along[0] * (gfloat)k * FALL_SIDE;
			origin[1] = edge[1] + 0.5f;
			origin[2] = edge[2] + normal[1] * d + along[1] * (gfloat)k * FALL_SIDE;
			if (!lf_collision_world_raycast(collision, origin, down, FALL_MAX + 1.0f, &hit) ||
			    fabsf(hit.position[1] - landing_y) > 0.3f)
				return FALSE;
		}
	}
	return TRUE;
}

/*
 * add_leaps:
 * M24: after a bake, a leap link from every ledge to the floor below it
 * that the player can drop to and climb back from (LEAP_MIN .. LEAP_MAX
 * below), and both ways over every step (STEP_MIN .. STEP_MAX below).
 * Every LEAP_STEP metres along each side of each polygon (leaps: of each
 * flat one), the point LEAP_OUT past the side must have no floor at the
 * side's height, the floor below it must be a polygon, and @collision must
 * show open air between: no wall from the side out at knee height, and
 * a ray down from above the ledge meeting the landing first.  One link
 * per pair of polygons.  Returns the links added.
 */
static guint
add_leaps(
	LrgNavPolyMesh   *mesh,
	LfCollisionWorld *collision,
	guint           **out_walk_regions
){
	g_autoptr(GHashTable) pairs = NULL;
	guint n_polys;
	guint added;
	guint sweep;
	guint p;

	*out_walk_regions = NULL;
	if (collision == NULL)
		return 0;
	pairs = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	n_polys = lrg_nav_poly_mesh_get_polygon_count(mesh);
	added = 0;
	/* M24: sweep 0 the steps, leaps and falls; then each polygon's region
	 * is kept (the walking regions: a jump link joins two of them one
	 * way, flown by the agent alone, and a projection "in the feet's
	 * region" must not pick a floor only a jump reaches); sweep 1 the
	 * jumps */
	for (sweep = 0; sweep < 2; sweep++) {
		if (sweep == 1) {
			*out_walk_regions = g_new0(guint, MAX(n_polys, 1u));
			for (p = 0; p < n_polys; p++)
				(*out_walk_regions)[p] = lrg_nav_poly_mesh_get_polygon_region(mesh, p);
			if (JUMP_PASSES <= 2u)
				break;
		}
		for (p = 0; p < n_polys; p++) {
			gfloat lo[3];
			gfloat hi[3];
			gboolean flat;
			guint pass;
			guint side;

			if (!lrg_nav_poly_mesh_get_polygon(mesh, p, lo, hi, NULL, NULL))
				continue;
			flat = hi[1] - lo[1] <= 0.05f;
			/* pass 0: steps, from every polygon, looked for from the middle
			 * of each side outward (a stair's link in the middle of the
			 * flight, clear of the walls); pass 1: leaps, from the flat
			 * polygons, from each side's start; pass 2: jumps (on,
			 * JUMP_PASSES); pass 3: long falls, as the leaps */
			for (pass = 0; pass < 4; pass++)
			for (side = 0; side < 4 && (pass == 0 || pass == 2 || flat) && (pass != 2 || JUMP_PASSES > 2u) &&
			               (pass == 2) == (sweep == 1); side++) {
				gfloat length;
				guint n_samples;
				guint i;

				/* sides: -X, +X (along Z), -Z, +Z (along X) */
				length = side < 2 ? hi[2] - lo[2] : hi[0] - lo[0];
				n_samples = (guint)ceilf(length / LEAP_STEP) * 2u + 1u;
				for (i = 0; i < n_samples; i++) {
					static const gfloat same[3] = { 0.1f, LF_NAV_MESH_MAX_CLIMB, 0.1f };
					gfloat band[3];
					gfloat edge[3];
					gfloat out[3];
					gfloat centre[3];
					gfloat landing[3];
					gfloat normal[2];
					gboolean climb;
					guint landing_poly;
					gint64 key;
					gint64 *stored;
					gfloat t;

					if (pass == 0 || pass == 2)
						t = length * 0.5f + (gfloat)((i + 1u) / 2u) * LEAP_STEP * ((i & 1u) ? 1.0f : -1.0f);
					else
						t = MIN(0.5f * LEAP_STEP, length * 0.5f) + (gfloat)i * LEAP_STEP;
					if (t <= 0.0f || t >= length)
						continue;

					normal[0] = side == 0 ? -1.0f : side == 1 ? 1.0f : 0.0f;
					normal[1] = side == 2 ? -1.0f : side == 3 ? 1.0f : 0.0f;
					edge[0] = side == 0 ? lo[0] : side == 1 ? hi[0] : lo[0] + t;
					edge[1] = hi[1];
					edge[2] = side == 2 ? lo[2] : side == 3 ? hi[2] : lo[2] + t;
					/* a sloped polygon's side: its height there, from the
					 * surface a little inside */
					if (!flat) {
						gfloat inside[3];
						gfloat span[3];
						gfloat surface[3];
						guint at;

						inside[0] = edge[0] - normal[0] * 0.1f;
						inside[1] = (lo[1] + hi[1]) * 0.5f;
						inside[2] = edge[2] - normal[1] * 0.1f;
						span[0] = span[2] = 0.05f;
						span[1] = (hi[1] - lo[1]) * 0.5f + 0.1f;
						if (!lrg_nav_poly_mesh_find_nearest(mesh, inside, span, surface, &at) || at != p)
							continue;
						edge[1] = surface[1];
					}
					out[0] = edge[0] + normal[0] * LEAP_OUT;
					out[1] = edge[1];
					out[2] = edge[2] + normal[1] * LEAP_OUT;

					/* floor out there at this height: not a ledge */
					if (lrg_nav_poly_mesh_find_nearest(mesh, out, same, NULL, NULL))
						continue;
					/* M24: pass 2, a running jump over the gap */
					if (pass == 2) {
						if (add_jump(mesh, collision, pairs, p, edge, normal))
							added++;
						continue;
					}
					/* the landing: a step's floor STEP_MIN .. STEP_MAX below,
					 * or a leap's LEAP_MIN .. LEAP_MAX below */
					centre[0] = out[0];
					centre[1] = pass == 0 ? edge[1] - (STEP_MIN + STEP_MAX) * 0.5f :
					            pass == 3 ? edge[1] - (LEAP_MAX + FALL_MAX) * 0.5f :
					                        edge[1] - (LEAP_MIN + LEAP_MAX) * 0.5f;
					centre[2] = out[2];
					band[0] = band[2] = 0.3f;
					band[1] = pass == 0 ? (STEP_MAX - STEP_MIN) * 0.5f :
					          pass == 3 ? (FALL_MAX - LEAP_MAX) * 0.5f : (LEAP_MAX - LEAP_MIN) * 0.5f;
					/* a long fall lands on the first thing under the ledge's
					 * edge out there, when that is the mesh's floor */
					if (pass == 3) {
						static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
						static const gfloat snap[3] = { 0.3f, 0.5f, 0.3f };
						LfCollisionHit hit;
						gfloat origin[3];

						origin[0] = out[0];
						origin[1] = edge[1] + 0.5f;
						origin[2] = out[2];
						if (!lf_collision_world_raycast(collision, origin, down, FALL_MAX + 0.5f, &hit) ||
						    edge[1] - hit.position[1] <= LEAP_MAX ||
						    !lrg_nav_poly_mesh_find_nearest(mesh, hit.position, snap, landing, &landing_poly) ||
						    landing_poly == p)
							continue;
					} else if (!lrg_nav_poly_mesh_find_nearest(mesh, centre, band, landing, &landing_poly) ||
					           landing_poly == p || (pass == 0 && edge[1] - landing[1] <= STEP_MIN)) {
						continue;
					}
					/* open air for the capsule: no wall from the side out at
					 * the knee, the chest and the head, across its width, and
					 * from head height above the ledge the first thing under
					 * every corner of its footprint out there is the landing */
					/* M24: a step onto or off a mover at rest (a lift's
					 * platform waiting at its landing) is a step: the
					 * mesh is baked again whenever the agent moves one.
					 * So is a long fall onto one (Lysandus' Tomb: the
					 * burial level is reached only by the fall from the
					 * chamber onto its floor, lowered by its lever); a
					 * leap's ends stay static (leaps onto movers joined
					 * one-way floors into The Jubanxia Cavern's walks) */
					if (!leap_open(collision, edge, normal, landing[1], pass != 1, pass == 3 ? FALL_MAX : LEAP_MAX))
						continue;
					key = ((gint64)p << 32) | (gint64)landing_poly;
					if (g_hash_table_contains(pairs, &key))
						continue;
					stored = g_new(gint64, 1);
					*stored = key;
					g_hash_table_add(pairs, stored);
					/* the start a little inside the ledge's polygon */
					edge[0] -= normal[0] * 0.1f;
					edge[2] -= normal[1] * 0.1f;
					/* M24: pass 3, a long fall: one way, its height in its tag
					 * (the caller judges the landing), dear */
					if (pass == 3) {
						gfloat height = edge[1] - landing[1];

						if (!fall_clear(collision, edge, normal, landing[1]))
							continue;

						if (lrg_nav_poly_mesh_add_link(mesh, edge, landing, FALSE,
						                               FALL_COST + FALL_COST_PER_METRE * height,
						                               FALL_TAG_BASE | (guint32)MIN(ceilf(height * 10.0f), 65535.0f)) !=
						    LRG_NAV_POLY_MESH_INVALID)
							added++;
						continue;
					}
					/* down: walked off; up: the wall climbed (dearer: a climb
					 * slips and is tried again), where there is a wall.  A drop
					 * with no climb back is a one-way leap of its own tag */
					/* M24: a climb taller than LEAP_SURE_CLIMB is no sure way
					 * back (a player of little Climbing falls from it again and
					 * again: a pit of Ruins of Copperhart Orchard held two brain
					 * runs for days): its drop is one way, which walks to an
					 * exit, a waypoint or a quest's target never take; the climb
					 * itself stays, for a player already down there */
					climb = leap_wall(collision, landing, normal, edge[1] - landing[1]);
					if (climb && edge[1] - landing[1] > LEAP_SURE_CLIMB) {
						if (lrg_nav_poly_mesh_add_link(mesh, edge, landing, FALSE,
						                               LEAP_COST + LEAP_COST_PER_METRE * (edge[1] - landing[1]),
						                               DROP_TAG) != LRG_NAV_POLY_MESH_INVALID)
							added++;
						if (lrg_nav_poly_mesh_add_link(mesh, landing, edge, FALSE,
						                               LEAP_COST * 2.0f + LEAP_CLIMB_PER_METRE * (edge[1] - landing[1]),
						                               LEAP_TAG) != LRG_NAV_POLY_MESH_INVALID)
							added++;
						continue;
					}
					if (lrg_nav_poly_mesh_add_link(mesh, edge, landing, FALSE,
					                               LEAP_COST + LEAP_COST_PER_METRE * (edge[1] - landing[1]),
					                               climb ? LEAP_TAG : DROP_TAG) != LRG_NAV_POLY_MESH_INVALID)
						added++;
					if (climb &&
					    lrg_nav_poly_mesh_add_link(mesh, landing, edge, FALSE,
					                               LEAP_COST * 2.0f + LEAP_CLIMB_PER_METRE * (edge[1] - landing[1]),
					                               LEAP_TAG) != LRG_NAV_POLY_MESH_INVALID)
						added++;
				}
			}
		}
	}
	return added;
}

/*
 * lf_nav_mesh_bake:
 * Builds a fresh libregnum mesh from the inputs of the file comment and
 * swaps it in only when its bake succeeded.
 */
gboolean
lf_nav_mesh_bake(
	LfNavMesh            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	GError              **error
){
	return lf_nav_mesh_bake_with_cache(self, geometry, collision, scene, NULL, error);
}

/* the bake; @cache (nullable) loads a bake of the same input instead */
gboolean
lf_nav_mesh_bake_with_cache(
	LfNavMesh            *self,
	LfCollisionGeometry  *geometry,
	LfCollisionWorld     *collision,
	LfScene              *scene,
	LrgNavPolyMeshCache  *cache,
	GError              **error
){
	g_autoptr(LrgNavPolyMesh) mesh = NULL;
	g_autoptr(GArray) walk = NULL;
	g_autoptr(GArray) solid = NULL;
	g_autoptr(GArray) ladders = NULL;
	g_autoptr(GArray) ends = NULL;
	g_autoptr(GArray) doors = NULL;
	g_autoptr(GError) lrg_error = NULL;
	const gfloat *vertices;
	const guint32 *tags;
	guint n_floats;
	guint n_tags;
	guint n_ladders;
	guint i;

	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);
	g_return_val_if_fail(LF_IS_COLLISION_GEOMETRY(geometry), FALSE);
	g_return_val_if_fail(collision == NULL || LF_IS_COLLISION_WORLD(collision), FALSE);
	g_return_val_if_fail(scene == NULL || LF_IS_SCENE(scene), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	vertices = lf_collision_geometry_get_vertices(geometry, &n_floats);
	tags = lf_collision_geometry_get_tags(geometry, &n_tags);
	if (vertices == NULL || n_floats < 9) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation mesh: the space has no collision triangles");
		return FALSE;
	}

	/* --- static triangles by tag --- */
	mesh = new_poly_mesh();
	walk = g_array_new(FALSE, FALSE, sizeof(gfloat));
	solid = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (i = 0; i + 9 <= n_floats; i += 9) {
		guint32 tag;

		tag = (tags != NULL && i / 9 < n_tags) ? tags[i / 9] : LF_COLLISION_TAG_STATIC;
		if (tag == LF_COLLISION_TAG_WATER)
			continue;
		if (tag == LF_COLLISION_TAG_LADDER) {
			g_array_append_vals(solid, vertices + i, 9);
			continue;
		}
		g_array_append_vals(walk, vertices + i, 9);
	}
	lrg_nav_poly_mesh_add_triangles(mesh, (const gfloat *)(gpointer)walk->data, walk->len, TRUE);
	lrg_nav_poly_mesh_add_triangles(mesh, (const gfloat *)(gpointer)solid->data, solid->len, FALSE);

	/* --- the scene's objects --- */
	doors = g_array_new(FALSE, FALSE, sizeof(guint64));
	for (i = 0; scene != NULL && i < lf_scene_get_object_count(scene); i++) {
		LfSceneObject *object;
		LfCollisionGeometry *shape;
		LfTransform transform;
		LfSceneObjectKind kind;

		object = lf_scene_get_object(scene, i);
		if (object == NULL)
			continue;
		kind = lf_scene_object_get_kind(object);
		if (kind == LF_SCENE_OBJECT_KIND_DOOR) {
			guint64 load_id;
			gfloat lo[3];
			gfloat hi[3];

			/* the closed slab's box, a little wider: the doorway */
			lf_scene_object_get_start_transform(object, &transform);
			transformed_bounds(object, &transform, lo, hi);
			lo[0] -= DOOR_MARGIN;
			lo[2] -= DOOR_MARGIN;
			hi[0] += DOOR_MARGIN;
			hi[2] += DOOR_MARGIN;
			hi[1] = lo[1] + DOOR_ABOVE;
			lo[1] -= DOOR_BELOW;
			load_id = lf_scene_object_get_load_id(object);
			g_array_append_val(doors, load_id);
			lrg_nav_poly_mesh_add_area_box(mesh, lo, hi, doors->len);
			continue;
		}
		if (kind != LF_SCENE_OBJECT_KIND_ACTION && kind != LF_SCENE_OBJECT_KIND_CONTAINER)
			continue;
		shape = lf_scene_object_get_collision(object);
		if (shape == NULL)
			continue;
		if (collision == NULL ||
		    !lf_collision_world_get_object_transform(collision, lf_scene_object_get_load_id(object),
		                                             &transform))
			lf_scene_object_get_transform(object, &transform);
		add_transformed(mesh, shape, &transform, TRUE);
		/* M24: a moving wall (an action model taller than a walker,
		 * standing where it stands now) is a closed box whose inside the
		 * heightfield takes for open floor under a roof: the floor at
		 * its foot is tagged with it, as a doorway, so a path crosses it
		 * only when the caller allows its load id (the player's agent,
		 * which uses the wall's lever first; never the enemies) */
		if (kind == LF_SCENE_OBJECT_KIND_ACTION && moving_wall(object)) {
			guint64 load_id;
			gfloat lo[3];
			gfloat hi[3];

			transformed_bounds(object, &transform, lo, hi);
			if (hi[1] - lo[1] >= WALL_MIN_HEIGHT) {
				hi[1] = lo[1] + DOOR_ABOVE;
				lo[1] -= DOOR_BELOW;
				load_id = lf_scene_object_get_load_id(object);
				g_array_append_val(doors, load_id);
				lrg_nav_poly_mesh_add_area_box(mesh, lo, hi, doors->len);
			}
		}
	}

	/* --- ladders: foot to top --- */
	ladders = lf_nav_mesh_collect_ladders(vertices, n_floats, tags, n_tags);
	ends = g_array_new(FALSE, FALSE, sizeof(gfloat));
	for (i = 0; i + 6 <= ladders->len; i += 6) {
		gfloat foot[3];
		gfloat top[3];

		lf_nav_mesh_ladder_ends(&g_array_index(ladders, gfloat, i), foot, top);
		lrg_nav_poly_mesh_add_link(mesh, foot, top, TRUE, 2.0f, LADDER_TAG);
		g_array_append_vals(ends, foot, 3);
		g_array_append_vals(ends, top, 3);
	}

	if (!lrg_nav_poly_mesh_bake_cached(mesh, cache, &lrg_error)) {
		gboolean nothing;

		nothing = g_error_matches(lrg_error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
		g_set_error(error, LF_ERROR, nothing ? LF_ERROR_NOT_FOUND : LF_ERROR_INVALID_DATA,
		            "%s", lrg_error->message);
		return FALSE;
	}
	n_ladders = 0;
	for (i = 0; i < ladders->len / 6; i++)
		if (lrg_nav_poly_mesh_get_link_connected(mesh, i))
			n_ladders++;
	g_clear_pointer(&self->walk_regions, g_free);
	self->n_leaps = add_leaps(mesh, collision, &self->walk_regions);
	self->n_walk_regions = self->walk_regions != NULL ? lrg_nav_poly_mesh_get_polygon_count(mesh) : 0;
	self->n_blocks = 0;

	/* --- commit; the ladder switch carries over --- */
	lrg_nav_poly_mesh_set_tag_enabled(mesh, LADDER_TAG, self->ladders);
	g_clear_object(&self->mesh);
	self->mesh = (LrgNavPolyMesh *)g_steal_pointer(&mesh);
	g_array_unref(self->doors);
	self->doors = (GArray *)g_steal_pointer(&doors);
	self->n_ladders = n_ladders;
	g_clear_pointer(&self->ladder_ends, g_array_unref);
	self->ladder_ends = (GArray *)g_steal_pointer(&ends);
	return TRUE;
}

LrgNavPolyMesh *
lf_nav_mesh_get_poly_mesh(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), NULL);

	return self->mesh;
}

guint
lf_nav_mesh_get_door_count(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), 0);

	return self->doors->len;
}

guint
lf_nav_mesh_get_ladder_count(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), 0);

	return self->n_ladders;
}

guint
lf_nav_mesh_get_leap_count(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), 0);

	return self->n_leaps;
}

static guint32
door_tag(
	LfNavMesh *self,
	guint64    load_id
){
	guint i;

	for (i = 0; i < self->doors->len; i++)
		if (g_array_index(self->doors, guint64, i) == load_id)
			return i + 1;
	return 0;
}

gboolean
lf_nav_mesh_set_door_blocked(
	LfNavMesh *self,
	guint64    load_id,
	gboolean   blocked
){
	guint32 tag;

	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);

	tag = door_tag(self, load_id);
	if (tag == 0)
		return FALSE;
	lrg_nav_poly_mesh_set_tag_enabled(self->mesh, tag, !blocked);
	return TRUE;
}

gboolean
lf_nav_mesh_get_ladders_enabled(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);

	return self->ladders;
}

/* whether @a and @b lie within a centimetre on every axis */
static gboolean
same_point(
	const gfloat *a,
	const gfloat *b
){
	return fabsf(a[0] - b[0]) <= 0.01f && fabsf(a[1] - b[1]) <= 0.01f && fabsf(a[2] - b[2]) <= 0.01f;
}

gboolean
lf_nav_mesh_is_ladder_leg(
	LfNavMesh    *self,
	const gfloat *from,
	const gfloat *to
){
	guint i;

	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);
	g_return_val_if_fail(from != NULL && to != NULL, FALSE);

	for (i = 0; self->ladder_ends != NULL && i + 6 <= self->ladder_ends->len; i += 6) {
		const gfloat *foot;
		const gfloat *top;

		foot = &g_array_index(self->ladder_ends, gfloat, i);
		top = foot + 3;
		if ((same_point(from, foot) && same_point(to, top)) ||
		    (same_point(from, top) && same_point(to, foot)))
			return TRUE;
	}
	return FALSE;
}

void
lf_nav_mesh_set_ladders_enabled(
	LfNavMesh *self,
	gboolean   enabled
){
	g_return_if_fail(LF_IS_NAV_MESH(self));

	self->ladders = enabled ? TRUE : FALSE;
	lrg_nav_poly_mesh_set_tag_enabled(self->mesh, LADDER_TAG, self->ladders);
}

/* ------------------------------------------------------------------ */
/* Queries                                                              */

/*
 * project_poly:
 * The floor under the feet as the grid finds it: within half a metre,
 * then a metre; the floors within a step of the feet first, then the
 * bands below down to PROJECT_DROP (each nearest in 3D to its band).
 * Each reach is one banded search (lrg_nav_poly_mesh_find_nearest_banded():
 * the bands in this order, the first with a floor answering, as one
 * search per band would).
 */
static gboolean
project_poly(
	LfNavMesh    *self,
	const gfloat *position,
	gfloat       *out,
	guint        *poly
){
	static const gfloat reach[2] = { 0.5f, 1.0f };
	gfloat band_y[LRG_NAV_POLY_MESH_MAX_BANDS];
	gfloat band_half[LRG_NAV_POLY_MESH_MAX_BANDS];
	gfloat band;
	guint n_bands;
	guint r;

	/* the step around the feet, then a metre at a time downwards */
	band_y[0] = position[1];
	band_half[0] = LF_NAV_MESH_MAX_CLIMB + LF_NAV_MESH_CELL_HEIGHT;
	n_bands = 1;
	for (band = LF_NAV_MESH_MAX_CLIMB; band < PROJECT_DROP && n_bands < LRG_NAV_POLY_MESH_MAX_BANDS;
	     band += 1.0f) {
		gfloat top;

		top = MIN(band + 1.0f, PROJECT_DROP);
		band_y[n_bands] = position[1] - (band + top) * 0.5f;
		band_half[n_bands] = (top - band) * 0.5f;
		n_bands++;
	}

	for (r = 0; r < G_N_ELEMENTS(reach); r++) {
		if (lrg_nav_poly_mesh_find_nearest_banded(self->mesh, position, reach[r], band_y, band_half,
		                                          n_bands, out, poly, NULL))
			return TRUE;
	}
	return FALSE;
}

gboolean
lf_nav_mesh_find_floor(
	LfNavMesh    *self,
	const gfloat *point,
	const gfloat *extents,
	gfloat       *out
){
	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);
	return lrg_nav_poly_mesh_find_nearest(self->mesh, point, extents, out, NULL);
}

gboolean
lf_nav_mesh_get_floor_point(
	LfNavMesh *self,
	guint      index,
	gfloat    *out
){
	gfloat lo[3];
	gfloat hi[3];

	g_return_val_if_fail(LF_IS_NAV_MESH(self), FALSE);
	if (!lrg_nav_poly_mesh_get_polygon(self->mesh, index, lo, hi, NULL, NULL))
		return FALSE;
	out[0] = (lo[0] + hi[0]) * 0.5f;
	out[1] = hi[1];
	out[2] = (lo[2] + hi[2]) * 0.5f;
	return TRUE;
}

guint
lf_nav_mesh_get_block_count(LfNavMesh *self)
{
	g_return_val_if_fail(LF_IS_NAV_MESH(self), 0);
	return self->n_blocks;
}

static LfNavigatorKind
mesh_get_kind(LfNavigator *self)
{
	(void)self;
	return LF_NAVIGATOR_KIND_NAVMESH;
}

static guint
mesh_get_node_count(LfNavigator *navigator)
{
	return lrg_nav_poly_mesh_get_polygon_count(LF_NAV_MESH(navigator)->mesh);
}

static gdouble
mesh_get_bake_seconds(LfNavigator *navigator)
{
	return lrg_nav_poly_mesh_get_bake_seconds(LF_NAV_MESH(navigator)->mesh);
}

static gboolean
mesh_project(
	LfNavigator  *navigator,
	const gfloat *position,
	gfloat       *out
){
	gfloat p[3];

	if (!project_poly(LF_NAV_MESH(navigator), position, p, NULL))
		return FALSE;
	if (out != NULL)
		memcpy(out, p, sizeof(p));
	return TRUE;
}

/* M24: @poly's walking region (before the jump links joined any) */
static guint
walk_region(
	LfNavMesh *self,
	guint      poly
){
	if (self->walk_regions != NULL && poly < self->n_walk_regions)
		return self->walk_regions[poly];
	return lrg_nav_poly_mesh_get_polygon_region(self->mesh, poly);
}

/*
 * nearest_in_walk_region:
 * M24: the floor point nearest @centre within @extents of a polygon in
 * @from's walking region (any polygon when @from is G_MAXUINT): the
 * mesh's own search in @from's joined region first, kept when its
 * polygon walks to @from; else every polygon of that walking region
 * whose box meets the search box, its floor where the box comes nearest
 * @centre.
 */
static gboolean
nearest_in_walk_region(
	LfNavMesh    *self,
	const gfloat *centre,
	const gfloat *extents,
	guint         from,
	gfloat       *out
){
	gfloat p[3];
	gfloat best_d;
	guint region;
	guint poly;
	guint n;
	guint i;

	if (from == G_MAXUINT)
		return lrg_nav_poly_mesh_find_nearest_in_region(self->mesh, centre, extents, 0, out, NULL);
	region = walk_region(self, from);
	if (!lrg_nav_poly_mesh_find_nearest_in_region(self->mesh, centre, extents,
	                                              lrg_nav_poly_mesh_get_polygon_region(self->mesh, from), p, &poly))
		return FALSE;
	if (walk_region(self, poly) == region) {
		memcpy(out, p, sizeof(p));
		return TRUE;
	}
	best_d = G_MAXFLOAT;
	n = lrg_nav_poly_mesh_get_polygon_count(self->mesh);
	for (i = 0; i < n; i++) {
		gfloat lo[3];
		gfloat hi[3];
		gfloat at[3];
		gfloat span[3];
		guint k;
		guint hit;
		gfloat d;

		if (walk_region(self, i) != region || !lrg_nav_poly_mesh_get_polygon(self->mesh, i, lo, hi, NULL, NULL))
			continue;
		for (k = 0; k < 3; k++)
			if (hi[k] < centre[k] - extents[k] || lo[k] > centre[k] + extents[k])
				break;
		if (k < 3)
			continue;
		/* the polygon's floor under the box's point nearest the centre */
		at[0] = CLAMP(centre[0], lo[0], hi[0]);
		at[1] = (lo[1] + hi[1]) * 0.5f;
		at[2] = CLAMP(centre[2], lo[2], hi[2]);
		span[0] = span[2] = 0.05f;
		span[1] = (hi[1] - lo[1]) * 0.5f + 0.1f;
		if (!lrg_nav_poly_mesh_find_nearest(self->mesh, at, span, p, &hit) || hit != i)
			continue;
		d = (p[0] - centre[0]) * (p[0] - centre[0]) + (p[2] - centre[2]) * (p[2] - centre[2]);
		if (d < best_d) {
			best_d = d;
			memcpy(out, p, sizeof(p));
		}
	}
	return best_d < G_MAXFLOAT;
}

static gboolean
mesh_project_near(
	LfNavigator  *navigator,
	const gfloat *position,
	const gfloat *from,
	gfloat        radius,
	gfloat       *out
){
	LfNavMesh *self;
	gfloat centre[3];
	gfloat extents[3];
	gfloat p[3];
	guint poly;

	self = LF_NAV_MESH(navigator);
	poly = G_MAXUINT;
	if (from != NULL && !project_poly(self, from, NULL, &poly))
		return FALSE;
	/* floors a step above the point down to PROJECT_DROP below it */
	memcpy(centre, position, sizeof(centre));
	centre[1] = position[1] - (PROJECT_DROP - LF_NAV_MESH_MAX_CLIMB) * 0.5f;
	extents[0] = extents[2] = MAX(radius, 0.0f);
	extents[1] = (PROJECT_DROP + LF_NAV_MESH_MAX_CLIMB) * 0.5f;
	if (!nearest_in_walk_region(self, centre, extents, poly, p))
		return FALSE;
	if (out != NULL)
		memcpy(out, p, sizeof(p));
	return TRUE;
}

static guint
mesh_get_region(
	LfNavigator  *navigator,
	const gfloat *position
){
	LfNavMesh *self;
	guint poly;

	self = LF_NAV_MESH(navigator);
	if (!project_poly(self, position, NULL, &poly))
		return 0;
	return walk_region(self, poly);
}

/* the door filter: a door tag asks the caller about its load id */
typedef struct {
	LfNavMesh       *self;
	LfNavObjectFunc  func;
	gpointer         data;
} DoorFilter;

static gboolean
door_filter(
	guint32  tag,
	gpointer user_data
){
	DoorFilter *filter;

	filter = (DoorFilter *)user_data;
	if (tag == LADDER_TAG)
		return TRUE;    /* enabled or not, by the tag's own state */
	if (tag == LEAP_TAG)
		return filter->func != NULL && filter->func(LF_NAV_MESH_LEAP_ID, filter->data);
	if (tag == DROP_TAG)
		return filter->func != NULL && filter->func(LF_NAV_MESH_DROP_ID, filter->data);
	if ((tag & JUMP_TAG_MASK) == FALL_TAG_BASE)
		return filter->func != NULL && filter->func(LF_NAV_MESH_FALL_ID | (guint64)(tag & 0xffffu), filter->data);
	if ((tag & JUMP_TAG_MASK) == JUMP_TAG_BASE && tag < LEAP_TAG - 1u)
		return filter->func != NULL && filter->func(LF_NAV_MESH_JUMP_ID | (guint64)(tag & 0xffffu), filter->data);
	if (tag == 0 || tag > filter->self->doors->len)
		return FALSE;
	if (filter->func == NULL)
		return FALSE;
	return filter->func(g_array_index(filter->self->doors, guint64, tag - 1), filter->data);
}

static gfloat *
mesh_find_path(
	LfNavigator      *navigator,
	const gfloat     *start,
	const gfloat     *goal,
	guint             max_search,
	LfNavObjectFunc   object_func,
	gpointer          user_data,
	guint            *out_expanded,
	guint            *n_floats,
	GError          **error
){
	static const gfloat snap[3] = { SNAP_EXTENT, SNAP_EXTENT, SNAP_EXTENT };
	g_autoptr(GError) lrg_error = NULL;
	LfNavMesh *self;
	DoorFilter filter;
	gfloat s[3];
	gfloat g[3];
	gfloat *points;
	gfloat *out;
	guint n;

	self = LF_NAV_MESH(navigator);
	*n_floats = 0;
	if (out_expanded != NULL)
		*out_expanded = 0;
	if (!project_poly(self, start, s, NULL) || !project_poly(self, goal, g, NULL)) {
		g_set_error_literal(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		                    "navigation mesh: no floor under the start or the goal");
		return NULL;
	}
	filter.self = self;
	filter.func = object_func;
	filter.data = user_data;
	points = lrg_nav_poly_mesh_find_path(self->mesh, s, g, snap,
	                                     max_search > 0 ? max_search : LF_NAV_MESH_DEFAULT_SEARCH,
	                                     door_filter, &filter, out_expanded, &n, &lrg_error);
	if (points == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s", lrg_error->message);
		return NULL;
	}
	/*
	 * the waypoints start after the start (as the grid's), except when
	 * the feet stand off the mesh (beside a wall, in a nook): then the
	 * floor they were projected onto comes first
	 */
	if (n <= 3 || (fabsf(start[0] - s[0]) + fabsf(start[2] - s[2]) > ON_MESH)) {
		*n_floats = n;
		return points;
	}
	out = (gfloat *)g_memdup2(points + 3, sizeof(gfloat) * (n - 3));
	g_free(points);
	*n_floats = n - 3;
	return out;
}

static gboolean
mesh_block(
	LfNavigator  *navigator,
	const gfloat *from,
	const gfloat *toward
){
	LfNavMesh *self;
	gfloat p[3];

	self = LF_NAV_MESH(navigator);
	if (!project_poly(self, from, p, NULL))
		return FALSE;
	if (!lrg_nav_poly_mesh_block_portal(self->mesh, p, toward))
		return FALSE;
	self->n_blocks++;
	return TRUE;
}

static void
lf_nav_mesh_navigator_init(LfNavigatorInterface *iface)
{
	iface->get_kind = mesh_get_kind;
	iface->get_node_count = mesh_get_node_count;
	iface->get_bake_seconds = mesh_get_bake_seconds;
	iface->project = mesh_project;
	iface->project_near = mesh_project_near;
	iface->get_region = mesh_get_region;
	iface->find_path = mesh_find_path;
	iface->block = mesh_block;
}

/* ------------------------------------------------------------------ */
/* Attachment                                                           */

void
lf_nav_mesh_attach(
	LfNavMesh        *self,
	LfCollisionWorld *collision,
	LfScene          *scene
){
	Attachment *attachment;

	g_return_if_fail(LF_IS_NAV_MESH(self));
	g_return_if_fail(LF_IS_COLLISION_WORLD(collision));
	g_return_if_fail(scene == NULL || LF_IS_SCENE(scene));

	attachment = g_new0(Attachment, 1);
	attachment->mesh = (LfNavMesh *)g_object_ref(self);
	attachment->tied = scene != NULL;
	if (scene != NULL)
		g_set_weak_pointer(&attachment->scene, scene);
	g_object_set_data_full(G_OBJECT(collision), ATTACH_KEY, attachment, attachment_free);
}

LfNavMesh *
lf_nav_mesh_lookup(
	LfCollisionWorld *collision,
	LfScene          *scene
){
	Attachment *attachment;

	g_return_val_if_fail(LF_IS_COLLISION_WORLD(collision), NULL);

	attachment = (Attachment *)g_object_get_data(G_OBJECT(collision), ATTACH_KEY);
	if (attachment == NULL)
		return NULL;
	if (attachment->tied && (attachment->scene == NULL || (scene != NULL && attachment->scene != scene)))
		return NULL;
	return attachment->mesh;
}

/*
 * lf_nav_mesh_ensure_for_world:
 * Dungeons and interiors only; the bake runs once per scene (a failure
 * is remembered on the scene).
 */
LfNavMesh *
lf_nav_mesh_ensure_for_world(
	LfWorld  *world,
	GError  **error
){
	g_autoptr(LfNavMesh) mesh = NULL;
	LfCollisionWorld *collision;
	LfCollisionGeometry *geometry;
	LfNavMesh *found;
	LfScene *scene;
	LfSpace space;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	space = lf_world_get_space(world);
	if (space != LF_SPACE_DUNGEON && space != LF_SPACE_INTERIOR)
		return NULL;
	scene = lf_world_get_scene(world);
	collision = lf_world_get_collision(world);
	if (scene == NULL || collision == NULL)
		return NULL;
	found = lf_nav_mesh_lookup(collision, scene);
	if (found != NULL)
		return found;
	if (g_object_get_data(G_OBJECT(scene), FAILED_KEY) != NULL)
		return NULL;

	geometry = lf_scene_get_collision_geometry(scene);
	mesh = lf_nav_mesh_new();
	if (geometry == NULL ||
	    !lf_nav_mesh_bake_with_cache(mesh, geometry, collision, scene,
	                                 lf_nav_mesh_get_world_cache(world), error)) {
		g_object_set_data(G_OBJECT(scene), FAILED_KEY, GINT_TO_POINTER(1));
		return NULL;
	}
	g_debug("navigation mesh: baked %u polygons, %u portals, %u links (%u drops), %u doors, "
	        "%u ladders, %u leaps in %.3f s (bake cache: %u hits, %u misses)",
	        lrg_nav_poly_mesh_get_polygon_count(mesh->mesh), lrg_nav_poly_mesh_get_portal_count(mesh->mesh),
	        lrg_nav_poly_mesh_get_link_count(mesh->mesh), lrg_nav_poly_mesh_get_drop_link_count(mesh->mesh),
	        mesh->doors->len, mesh->n_ladders, mesh->n_leaps, lrg_nav_poly_mesh_get_bake_seconds(mesh->mesh),
	        lrg_nav_poly_mesh_cache_get_hits(lf_nav_mesh_get_world_cache(world)),
	        lrg_nav_poly_mesh_cache_get_misses(lf_nav_mesh_get_world_cache(world)));
	lf_nav_mesh_attach(mesh, collision, scene);
	return mesh;
}

LrgNavPolyMeshCache *
lf_nav_mesh_get_world_cache(LfWorld *world)
{
	LrgNavPolyMeshCache *cache;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);

	cache = (LrgNavPolyMeshCache *)g_object_get_data(G_OBJECT(world), CACHE_KEY);
	if (cache == NULL) {
		cache = lrg_nav_poly_mesh_cache_new(LF_NAV_MESH_CACHE_ENTRIES);
		g_object_set_data_full(G_OBJECT(world), CACHE_KEY, cache, g_object_unref);
	}
	return cache;
}

void
lf_nav_mesh_forget_for_world(LfWorld *world)
{
	LfCollisionWorld *collision;
	LfScene *scene;

	g_return_if_fail(LF_IS_WORLD(world));

	collision = lf_world_get_collision(world);
	scene = lf_world_get_scene(world);
	if (collision != NULL)
		g_object_set_data(G_OBJECT(collision), ATTACH_KEY, NULL);
	if (scene != NULL)
		g_object_set_data(G_OBJECT(scene), FAILED_KEY, NULL);
}
