/*
 * lf-agent-mechanisms.c - the agent's mechanism planner (M24)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * When a dungeon's floors, leaps and drops have no route to a goal, the
 * way may lie behind its mechanisms: a lever that raises a wall, a
 * button that tilts a bridge, a lift ridden up, a teleporter.  This
 * planner searches the sequences of uses that open one, without using
 * anything (lf_agent_plan_mechanisms()):
 *
 * - The triggers: the action objects a player sets off by using them,
 *   standing on them or walking into them, whose action chain moves an
 *   object, teleports the player or unlocks a door.
 * - A state of the search is where each of the chains' movers rests
 *   (start or end of its move), the doors unlocked so far and where the
 *   player stands.  Its navigation mesh is baked with the movers put
 *   there at rest (lf_action_system_set_rest(): pose and collision only,
 *   no hook), through the world's bake cache, and the movers are put
 *   back at once.
 * - From a state, each trigger whose floor the player walks to (leaps
 *   and steps included; drops when the caller allows them) makes a
 *   child: its chain's movers at their other ends, its doors unlocked,
 *   and the player where the use leaves them: at the teleporter's
 *   arrival, carried by the mover it stood on (a lift, a turning
 *   platform), else where they stood.
 * - Breadth first, at most LF_AGENT_MECH_PLAN_DEPTH uses deep and the
 *   caller's number of bakes: the first state whose mesh joins the
 *   player to the goal gives the uses, in order.
 *
 * The walker then walks to each use's floor, uses it as a player does,
 * waits while the dungeon moves and bakes its navigator again
 * (lf-agent.c, follow_mechanism()).  See docs/mods/agent.org ("The
 * mechanism planner").
 */

#include "librefall.h"
#include "agent/lf-agent-private.h"
#include "entity/lf-nav-mesh-private.h"
#include "interact/lf-action-system-private.h"

#include <math.h>
#include <string.h>

/* how far a chain is followed; how far from a trigger's middle its
 * floor may be (the activation reaches 3.2 m; the walker stands within
 * 2.6 m), and how much higher or lower than a hand's height */
#define CHAIN_HOPS   (16)
#define USE_REACH    (2.6f)
#define USE_HEIGHT   (2.5f)
/* a trigger set off by standing on it or walking into it: its floor
 * within this of its middle */
#define WALK_REACH   (1.2f)
/* a ride's floor: this far inside the mover's top (the capsule
 * standing off the landing's edge, which would hold it up) */
#define RIDE_INSET   (1.0f)
/* ... and the hand's reach from there (the activation reaches 3.2 m) */
#define RIDE_REACH   (3.0f)
/* a ride left on the way: floors beside the shaft sought every
 * EXIT_STEP of its rise or fall, out to EXIT_OUT from the platform's
 * middle, and none within EXIT_END of either rest (those are the rests'
 * own floors) */
#define EXIT_STEP    (0.8f)
#define EXIT_END     (1.5f)
#define EXIT_OUT     (2.4f)
/* the floor beside a goal off the mesh (the agent's GOAL_NEAR_RADIUS) */
#define GOAL_NEAR    (2.5f)
/* a use's floor counts as reached within this of the feet (flat) */
#define AT_HAND      (0.6f)

/* one trigger of the dungeon */
typedef struct {
	LfSceneObject *object;          /* borrowed from the scene */
	gboolean       walk_on;         /* set off by the feet, not the hand */
	GArray        *movers;          /* guint indices into Plan.movers */
	GArray        *unlocks;         /* guint64 load ids of doors unlocked */
	gboolean       teleports;
	gfloat         arrival[3];      /* the teleporter's arrival (its target's place) */
} Trigger;

/* a use that opens nothing alone is kept (quiet) for one more use of a
 * trigger within QUIET_NEAR of it: levers that work in pairs (Direnni
 * Tower's pillar opens the way to Medora with two of its four, either
 * alone nothing); or of one that carries the player (a ride, a
 * teleporter) */
#define QUIET_NEAR (8.0f)

/* the middle of a trigger's object */
static void
trigger_middle(
	const Trigger *trigger,
	gfloat        *out
){
	gfloat lo[3];
	gfloat hi[3];
	guint k;

	lf_scene_object_get_world_bounds(trigger->object, lo, hi);
	for (k = 0; k < 3; k++)
		out[k] = (lo[k] + hi[k]) * 0.5f;
}

/* one state of the search */
typedef struct {
	guint8    *rest;                /* per mover: 1 at the end of its move */
	GHashTable *unlocked;           /* guint64 load ids (owned keys) */
	gfloat     feet[3];
	gint       parent;              /* index into Plan.nodes, -1 the root */
	gint       trigger;             /* the use that made it, -1 the root */
	gfloat     stand[3];            /* where that use was made from */
	guint      depth;
	gboolean   rode;                /* that use carried the player on a mover */
	LfNavMesh *mesh;                /* while it waits to be expanded */
	gfloat    *stands;              /* per trigger: its floor (3 floats) */
	gboolean  *has_stand;
	gint      *rides;               /* per trigger: the mover under its floor, -1 none */
	gfloat    *ride_stands;         /* per trigger: a floor on a mover of its chain in reach (3 floats) */
	gint      *ride_movers;         /* per trigger: that mover, -1 none */
	guint8    *reach;               /* per trigger: its floor (1) or its ride (2) walked to from the feet */
	LfTransform *poses;             /* per mover: its transform in this state */
	gboolean   quiet;               /* its use opened nothing on its own (a lever of a bank) */
	gboolean   step_off;            /* its ride is left on the way, onto @feet */
} Node;

typedef struct {
	LfWorld          *world;
	LfActionSystem   *actions;
	LfScene          *scene;
	LfCollisionWorld *collision;
	LfCollisionGeometry *geometry;
	GPtrArray        *movers;       /* LfSceneObject * (borrowed) */
	guint8           *start_rest;   /* per mover: where it rests in the world */
	gboolean         *had_entry;
	GArray           *triggers;     /* Trigger */
	GArray           *nodes;        /* Node */
	GHashTable       *seen;         /* state keys (owned strings) */
	GHashTable       *baked;        /* state_key()s baked (owned strings) */
	LfNavObjectFunc   func;
	gpointer          data;
	guint             bakes;
} Plan;

/* what a planned path may cross: the caller's doors, the doors unlocked
 * so far, never a moving wall (the planner moves those itself) */
typedef struct {
	Plan *plan;
	Node *node;
} Filter;

static gboolean
filter_links(
	guint64  load_id,
	gpointer user_data
){
	Filter *filter = (Filter *)user_data;
	LfSceneObject *object;

	if (filter->node != NULL && g_hash_table_contains(filter->node->unlocked, &load_id))
		return TRUE;
	object = lf_scene_find_object(filter->plan->scene, load_id);
	if (object != NULL && lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_ACTION)
		return FALSE;
	return filter->plan->func != NULL && filter->plan->func(load_id, filter->plan->data);
}

static gfloat
flat_distance(
	const gfloat *a,
	const gfloat *b
){
	return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* whether @mesh joins @from to @to under @node's doors */
static gboolean
reaches(
	Plan         *plan,
	Node         *node,
	const gfloat *from,
	const gfloat *to
){
	g_autofree gfloat *path = NULL;
	Filter filter;
	guint n;

	if (flat_distance(from, to) < AT_HAND && fabsf(from[1] - to[1]) < 1.0f)
		return TRUE;
	filter.plan = plan;
	filter.node = node;
	path = lf_navigator_find_path(LF_NAVIGATOR(node->mesh), from, to, 0, filter_links, &filter, NULL, &n, NULL);
	return path != NULL && n >= 3;
}

/*
 * reaches_goal:
 * M24: the goal reached from @from in @node: itself, or the floor beside
 * it within GOAL_NEAR on @from's side, as the walker's route takes it
 * (Lysandus' coffin: its point is on the sarcophagus's lid, a polygon
 * of its own no walk reaches; the floor round it is the burial level's)
 */
static gboolean
reaches_goal(
	Plan         *plan,
	Node         *node,
	const gfloat *from,
	const gfloat *goal
){
	gfloat near[3];

	if (reaches(plan, node, from, goal))
		return TRUE;
	return lf_navigator_project_near(LF_NAVIGATOR(node->mesh), goal, from, GOAL_NEAR, near) &&
	       reaches(plan, node, from, near);
}

/* whether @kind moves its object */
static gboolean
moves(LfActionKind kind)
{
	switch (kind) {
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

/* the index of @object among the movers, added when new */
static guint
mover_index(
	Plan          *plan,
	LfSceneObject *object
){
	guint i;

	for (i = 0; i < plan->movers->len; i++)
		if (g_ptr_array_index(plan->movers, i) == object)
			return i;
	g_ptr_array_add(plan->movers, object);
	return plan->movers->len - 1;
}

/*
 * collect_triggers:
 * Every action object a player sets off (use, stand on, walk into)
 * whose chain moves something, teleports or unlocks a door; the movers
 * of all chains into plan->movers.
 */
static void
collect_triggers(Plan *plan)
{
	guint i;

	for (i = 0; i < lf_scene_get_object_count(plan->scene); i++) {
		LfSceneObject *object = lf_scene_get_object(plan->scene, i);
		g_autoptr(GHashTable) visited = NULL;
		LfSceneObject *cur;
		Trigger t;
		guint hops;

		if (object == NULL || lf_scene_object_get_kind(object) == LF_SCENE_OBJECT_KIND_DOOR ||
		    lf_scene_object_get_action(object) == NULL)
			continue;
		memset(&t, 0, sizeof(t));
		if (lf_action_system_accepts(plan->actions, object, LF_ACTION_TRIGGER_DIRECT))
			t.walk_on = FALSE;
		else if (lf_action_system_accepts(plan->actions, object, LF_ACTION_TRIGGER_WALK_ON) ||
		         lf_action_system_accepts(plan->actions, object, LF_ACTION_TRIGGER_WALK_INTO))
			t.walk_on = TRUE;
		else
			continue;
		t.object = object;
		t.movers = g_array_new(FALSE, FALSE, sizeof(guint));
		t.unlocks = g_array_new(FALSE, FALSE, sizeof(guint64));
		visited = g_hash_table_new(g_direct_hash, g_direct_equal);
		for (cur = object, hops = 0; cur != NULL && hops < CHAIN_HOPS; hops++) {
			const LfSceneObjectAction *action = lf_scene_object_get_action(cur);
			guint64 load_id;

			if (action == NULL || g_hash_table_contains(visited, cur))
				break;
			g_hash_table_add(visited, cur);
			load_id = lf_scene_object_get_load_id(cur);
			if (moves(action->kind)) {
				guint index = mover_index(plan, cur);

				g_array_append_val(t.movers, index);
			} else if (action->kind == LF_ACTION_KIND_TELEPORT && action->next_load_id != 0) {
				LfSceneObject *target = lf_scene_find_object(plan->scene, action->next_load_id);

				if (target != NULL) {
					LfTransform m;

					lf_scene_object_get_transform(target, &m);
					t.teleports = TRUE;
					t.arrival[0] = m.m[12];
					t.arrival[1] = m.m[13];
					t.arrival[2] = m.m[14];
				}
				break;
			} else if ((action->kind == LF_ACTION_KIND_OPEN_DOOR || action->kind == LF_ACTION_KIND_UNLOCK_DOOR) &&
			           lf_scene_object_get_kind(cur) == LF_SCENE_OBJECT_KIND_DOOR) {
				g_array_append_val(t.unlocks, load_id);
			}
			if (action->kind == LF_ACTION_KIND_SHOW_TEXT_WITH_INPUT || action->next_load_id == 0)
				break;
			cur = lf_scene_find_object(plan->scene, action->next_load_id);
		}
		if (t.movers->len == 0 && t.unlocks->len == 0 && !t.teleports) {
			g_array_unref(t.movers);
			g_array_unref(t.unlocks);
			continue;
		}
		g_array_append_val(plan->triggers, t);
	}
}

/* @a = @m^-1 (an affine placement: its 3x3 part inverted) */
static gboolean
invert(
	const LfTransform *m,
	LfTransform       *a
){
	const gfloat *s = m->m;
	gdouble det;
	gdouble c[9];
	guint i;

	/* column-major: element (row r, column c) is m[c * 4 + r] */
	c[0] = (gdouble)s[5] * s[10] - (gdouble)s[9] * s[6];
	c[1] = (gdouble)s[9] * s[2] - (gdouble)s[1] * s[10];
	c[2] = (gdouble)s[1] * s[6] - (gdouble)s[5] * s[2];
	c[3] = (gdouble)s[8] * s[6] - (gdouble)s[4] * s[10];
	c[4] = (gdouble)s[0] * s[10] - (gdouble)s[8] * s[2];
	c[5] = (gdouble)s[4] * s[2] - (gdouble)s[0] * s[6];
	c[6] = (gdouble)s[4] * s[9] - (gdouble)s[8] * s[5];
	c[7] = (gdouble)s[8] * s[1] - (gdouble)s[0] * s[9];
	c[8] = (gdouble)s[0] * s[5] - (gdouble)s[4] * s[1];
	det = (gdouble)s[0] * c[0] + (gdouble)s[4] * c[1] + (gdouble)s[8] * c[2];
	if (fabs(det) < 1e-12)
		return FALSE;
	lf_transform_identity(a);
	/* the inverse's (r, c) is the cofactor of (c, r) over det; c[] holds
	 * them by inverse column-major order already */
	a->m[0] = (gfloat)(c[0] / det);
	a->m[1] = (gfloat)(c[1] / det);
	a->m[2] = (gfloat)(c[2] / det);
	a->m[4] = (gfloat)(c[3] / det);
	a->m[5] = (gfloat)(c[4] / det);
	a->m[6] = (gfloat)(c[5] / det);
	a->m[8] = (gfloat)(c[6] / det);
	a->m[9] = (gfloat)(c[7] / det);
	a->m[10] = (gfloat)(c[8] / det);
	for (i = 0; i < 3; i++)
		a->m[12 + i] = -(a->m[i] * s[12] + a->m[4 + i] * s[13] + a->m[8 + i] * s[14]);
	return TRUE;
}

static void
node_clear(Node *node)
{
	g_free(node->rest);
	g_clear_pointer(&node->unlocked, g_hash_table_unref);
	g_clear_object(&node->mesh);
	g_free(node->stands);
	g_free(node->has_stand);
	g_free(node->rides);
	g_free(node->ride_stands);
	g_free(node->ride_movers);
	g_free(node->reach);
	g_free(node->poses);
}

/*
 * bake_node:
 * Puts the movers where @node has them, bakes its mesh (the world's
 * cache), reads each trigger's floor and the mover under it and each
 * mover's pose, then puts the movers back.  FALSE when the bake failed.
 */
static gboolean
bake_node(
	Plan *plan,
	Node *node
){
	g_autoptr(GError) error = NULL;
	gboolean baked;
	guint i;

	for (i = 0; i < plan->movers->len; i++)
		if (node->rest[i] != plan->start_rest[i])
			lf_action_system_set_rest(plan->actions, g_ptr_array_index(plan->movers, i), node->rest[i] != 0,
			                          FALSE);
	node->mesh = lf_nav_mesh_new();
	baked = lf_nav_mesh_bake_with_cache(node->mesh, plan->geometry, plan->collision, plan->scene,
	                                    lf_nav_mesh_get_world_cache(plan->world), &error);
	plan->bakes++;
	node->poses = g_new0(LfTransform, MAX(plan->movers->len, 1));
	node->stands = g_new0(gfloat, MAX(plan->triggers->len, 1) * 3);
	node->has_stand = g_new0(gboolean, MAX(plan->triggers->len, 1));
	node->rides = g_new0(gint, MAX(plan->triggers->len, 1));
	node->ride_stands = g_new0(gfloat, MAX(plan->triggers->len, 1) * 3);
	node->ride_movers = g_new0(gint, MAX(plan->triggers->len, 1));
	node->reach = g_new0(guint8, MAX(plan->triggers->len, 1));
	for (i = 0; i < plan->movers->len; i++)
		lf_scene_object_get_transform(g_ptr_array_index(plan->movers, i), &node->poses[i]);
	for (i = 0; baked && i < plan->triggers->len; i++) {
		Trigger *t = &g_array_index(plan->triggers, Trigger, i);
		gfloat lo[3];
		gfloat hi[3];
		gfloat middle[3];
		gfloat *stand = &node->stands[i * 3];
		LfCollisionHit hit;
		gfloat origin[3];
		static const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
		guint k;

		node->rides[i] = -1;
		node->ride_movers[i] = -1;
		lf_scene_object_get_world_bounds(t->object, lo, hi);
		for (k = 0; k < 3; k++)
			middle[k] = (lo[k] + hi[k]) * 0.5f;
		/* a ride: the top of a mover of the chain, in reach of the hand
		 * (a lift's platform beside its button) */
		for (k = 0; !t->walk_on && k < t->movers->len && node->ride_movers[i] < 0; k++) {
			guint m = g_array_index(t->movers, guint, k);
			LfSceneObject *mover = g_ptr_array_index(plan->movers, m);
			gfloat mlo[3];
			gfloat mhi[3];
			gfloat top[3];
			gfloat *on = &node->ride_stands[i * 3];

			if (mover == t->object)
				continue;
			lf_scene_object_get_world_bounds(mover, mlo, mhi);
			/* the point of its top nearest the hand, a capsule inside */
			top[0] = CLAMP(middle[0], MIN(mlo[0] + RIDE_INSET, (mlo[0] + mhi[0]) * 0.5f),
			               MAX(mhi[0] - RIDE_INSET, (mlo[0] + mhi[0]) * 0.5f));
			top[1] = mhi[1] + 0.1f;
			top[2] = CLAMP(middle[2], MIN(mlo[2] + RIDE_INSET, (mlo[2] + mhi[2]) * 0.5f),
			               MAX(mhi[2] - RIDE_INSET, (mlo[2] + mhi[2]) * 0.5f));
			{
				gfloat extents[3];

				extents[0] = extents[2] = RIDE_INSET;
				extents[1] = 0.3f;
				if (!lf_nav_mesh_find_floor(node->mesh, top, extents, on))
					continue;
			}
			if (fabsf(on[1] - mhi[1]) > 0.5f || flat_distance(on, middle) > RIDE_REACH ||
			    fabsf(on[1] + 1.0f - middle[1]) > USE_HEIGHT)
				continue;
			node->ride_movers[i] = (gint)m;
		}
		if (t->walk_on) {
			/* on top of it, or the floor beside its middle */
			middle[1] = hi[1];
			if (!lf_navigator_project_near(LF_NAVIGATOR(node->mesh), middle, NULL, WALK_REACH, stand))
				continue;
		} else if (!lf_navigator_project_near(LF_NAVIGATOR(node->mesh), middle, NULL, USE_REACH, stand) ||
		           fabsf(stand[1] + 1.0f - middle[1]) > USE_HEIGHT) {
			continue;
		}
		node->has_stand[i] = TRUE;
		/* the mover under that floor, carried by the use (a lift) */
		origin[0] = stand[0];
		origin[1] = stand[1] + 0.5f;
		origin[2] = stand[2];
		if (lf_collision_world_raycast(plan->collision, origin, down, 1.5f, &hit) &&
		    hit.object_load_id != LF_SCENE_OBJECT_LOAD_ID_NONE) {
			for (k = 0; k < t->movers->len; k++) {
				guint m = g_array_index(t->movers, guint, k);

				if (lf_scene_object_get_load_id(g_ptr_array_index(plan->movers, m)) == hit.object_load_id)
					node->rides[i] = (gint)m;
			}
		}
	}
	for (i = 0; i < plan->movers->len; i++)
		if (node->rest[i] != plan->start_rest[i])
			lf_action_system_set_rest(plan->actions, g_ptr_array_index(plan->movers, i),
			                          plan->start_rest[i] != 0, !plan->had_entry[i]);
	if (!baked) {
		g_debug("agent: mechanism plan: a bake failed: %s", error != NULL ? error->message : "?");
		g_clear_object(&node->mesh);
	}
	return baked;
}

/* the key of a state before its bake: its rests, its doors, its feet's
 * metre */
static gchar *
state_key(
	Plan *plan,
	Node *node
){
	GString *key = g_string_new(NULL);
	GHashTableIter iter;
	gpointer id;
	guint64 sum = 0;
	guint n = 0;
	guint i;

	for (i = 0; i < plan->movers->len; i++)
		g_string_append_c(key, node->rest[i] ? '1' : '0');
	g_hash_table_iter_init(&iter, node->unlocked);
	while (g_hash_table_iter_next(&iter, &id, NULL)) {
		sum += *(guint64 *)id;
		n++;
	}
	g_string_append_printf(key, ":%u:%" G_GUINT64_FORMAT "@%d,%d,%d", n, sum, (gint)floorf(node->feet[0]),
	                       (gint)floorf(node->feet[1]), (gint)floorf(node->feet[2]));
	return g_string_free(key, FALSE);
}

/* which triggers' floors (1) and rides (2) @node's feet walk to */
static void
compute_reach(
	Plan *plan,
	Node *node
){
	guint t;

	for (t = 0; t < plan->triggers->len; t++) {
		node->reach[t] = 0;
		if (node->mesh == NULL)
			continue;
		if (node->has_stand[t] && reaches(plan, node, node->feet, &node->stands[t * 3]))
			node->reach[t] |= 1;
		if (node->ride_movers[t] >= 0 && reaches(plan, node, node->feet, &node->ride_stands[t * 3]))
			node->reach[t] |= 2;
	}
}

/*
 * node_key:
 * What a state offers: the uses its feet walk to, the doors unlocked
 * and where the feet are (to a metre).  Two states that offer the same
 * are one: a lever whose throw changes nothing the player reaches is
 * not searched further.
 */
static gchar *
node_key(
	Plan *plan,
	Node *node
){
	GString *key = g_string_new(NULL);
	GHashTableIter iter;
	gpointer id;
	guint t;

	for (t = 0; t < plan->triggers->len; t++)
		g_string_append_c(key, (gchar)('0' + node->reach[t]));
	g_string_append_printf(key, "@%d,%d,%d", (gint)floorf(node->feet[0]), (gint)floorf(node->feet[1]),
	                       (gint)floorf(node->feet[2]));
	/* the doors unlocked, as a sum and a count (an order-free digest) */
	{
		guint64 sum = 0;
		guint n = 0;

		g_hash_table_iter_init(&iter, node->unlocked);
		while (g_hash_table_iter_next(&iter, &id, NULL)) {
			sum += *(guint64 *)id;
			n++;
		}
		g_string_append_printf(key, ":%u:%" G_GUINT64_FORMAT, n, sum);
	}
	return g_string_free(key, FALSE);
}

static void
plan_clear(Plan *plan)
{
	guint i;

	for (i = 0; plan->triggers != NULL && i < plan->triggers->len; i++) {
		Trigger *t = &g_array_index(plan->triggers, Trigger, i);

		g_array_unref(t->movers);
		g_array_unref(t->unlocks);
	}
	for (i = 0; plan->nodes != NULL && i < plan->nodes->len; i++)
		node_clear(&g_array_index(plan->nodes, Node, i));
	g_clear_pointer(&plan->triggers, g_array_unref);
	g_clear_pointer(&plan->nodes, g_array_unref);
	g_clear_pointer(&plan->movers, g_ptr_array_unref);
	g_clear_pointer(&plan->seen, g_hash_table_unref);
	g_clear_pointer(&plan->baked, g_hash_table_unref);
	g_free(plan->start_rest);
	g_free(plan->had_entry);
}

/* the uses from the root to @index, in order */
static GArray *
steps_to(
	Plan *plan,
	gint  index
){
	GArray *steps = g_array_new(FALSE, TRUE, sizeof(LfAgentMechStep));

	while (index > 0) {
		Node *node = &g_array_index(plan->nodes, Node, index);
		Trigger *t = &g_array_index(plan->triggers, Trigger, node->trigger);
		LfAgentMechStep step;

		memset(&step, 0, sizeof(step));
		step.trigger = lf_scene_object_get_load_id(t->object);
		step.walk_on = t->walk_on;
		step.teleports = t->teleports;
		step.rides = node->rode;
		step.step_off = node->step_off;
		if (node->step_off)
			memcpy(step.off, node->feet, sizeof(step.off));
		memcpy(step.stand, node->stand, sizeof(step.stand));
		memcpy(step.arrive, node->feet, sizeof(step.arrive));
		g_array_prepend_val(steps, step);
		index = node->parent;
	}
	return steps;
}

/*
 * exit_copy:
 * A copy of the ride's state @src with the feet on @floor, a floor
 * beside the shaft the ride passes: the same rests, doors, poses and
 * mesh (referenced), its reach computed again from there.
 */
static void
exit_copy(
	Plan         *plan,
	const Node   *src,
	const gfloat *floor,
	Node         *out
){
	guint n_t = MAX(plan->triggers->len, 1);
	GHashTableIter iter;
	gpointer id;

	memset(out, 0, sizeof(*out));
	out->rest = g_memdup2(src->rest, plan->movers->len + 1);
	out->unlocked = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	g_hash_table_iter_init(&iter, src->unlocked);
	while (g_hash_table_iter_next(&iter, &id, NULL))
		g_hash_table_add(out->unlocked, g_memdup2(id, sizeof(guint64)));
	memcpy(out->feet, floor, sizeof(out->feet));
	out->parent = src->parent;
	out->trigger = src->trigger;
	memcpy(out->stand, src->stand, sizeof(out->stand));
	out->depth = src->depth;
	out->rode = TRUE;
	out->step_off = TRUE;
	out->mesh = src->mesh != NULL ? g_object_ref(src->mesh) : NULL;
	out->stands = g_memdup2(src->stands, n_t * 3 * sizeof(gfloat));
	out->has_stand = g_memdup2(src->has_stand, n_t * sizeof(gboolean));
	out->rides = g_memdup2(src->rides, n_t * sizeof(gint));
	out->ride_stands = g_memdup2(src->ride_stands, n_t * 3 * sizeof(gfloat));
	out->ride_movers = g_memdup2(src->ride_movers, n_t * sizeof(gint));
	out->reach = g_new0(guint8, n_t);
	out->poses = g_memdup2(src->poses, MAX(plan->movers->len, 1) * sizeof(LfTransform));
	compute_reach(plan, out);
}

/*
 * ride_exits:
 * The floors a straight up or down ride passes (from @from, the floor
 * it was boarded at, to the ride's end at @ridden's feet) that lie beside
 * the shaft: at every EXIT_STEP of the way, the mesh's floor EXIT_OUT
 * from the platform's middle at that height, eight ways round.  Each
 * floor 1.5 m from the others is written to @exits (3 floats each, at
 * most @max).  Returns how many.
 */
static guint
ride_exits(
	const Node   *ridden,
	const gfloat *from,
	gfloat       *exits,
	guint         max
){
	static const gfloat dirs[8][2] = {
		{ 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f },
		{ 0.7071f, 0.7071f }, { -0.7071f, 0.7071f }, { 0.7071f, -0.7071f }, { -0.7071f, -0.7071f }
	};
	gfloat lo;
	gfloat hi;
	gfloat h;
	guint n = 0;

	if (ridden->mesh == NULL || flat_distance(from, ridden->feet) > 0.6f)
		return 0;
	lo = MIN(from[1], ridden->feet[1]) + EXIT_END;
	hi = MAX(from[1], ridden->feet[1]) - EXIT_END;
	for (h = lo; h <= hi && n < max; h += EXIT_STEP) {
		guint d;

		for (d = 0; d < G_N_ELEMENTS(dirs) && n < max; d++) {
			gfloat query[3];
			gfloat floor[3];
			gboolean known = FALSE;
			guint k;

			query[0] = ridden->feet[0] + dirs[d][0] * EXIT_OUT;
			query[1] = h + 0.3f;
			query[2] = ridden->feet[2] + dirs[d][1] * EXIT_OUT;
			if (!lf_navigator_project(LF_NAVIGATOR(ridden->mesh), query, floor) ||
			    fabsf(floor[1] - h) > EXIT_STEP * 0.75f || flat_distance(floor, query) > 0.6f)
				continue;
			for (k = 0; k < n; k++)
				if (fabsf(exits[k * 3 + 1] - floor[1]) < 1.0f && flat_distance(&exits[k * 3], floor) < 1.5f)
					known = TRUE;
			if (known)
				continue;
			memcpy(&exits[n * 3], floor, 3 * sizeof(gfloat));
			n++;
		}
	}
	return n;
}

GArray *
lf_agent_plan_mechanisms(
	LfWorld         *world,
	LfActionSystem  *actions,
	const gfloat    *feet,
	const gfloat    *goal,
	LfNavObjectFunc  func,
	gpointer         data,
	guint            max_bakes
){
	Plan plan;
	Node root;
	GArray *result = NULL;
	guint head;
	guint i;
	gint64 started;

	g_return_val_if_fail(LF_IS_WORLD(world), NULL);
	g_return_val_if_fail(LF_IS_ACTION_SYSTEM(actions), NULL);

	memset(&plan, 0, sizeof(plan));
	plan.world = world;
	plan.actions = actions;
	plan.scene = lf_world_get_scene(world);
	plan.collision = lf_world_get_collision(world);
	if (plan.scene == NULL || plan.collision == NULL ||
	    (plan.geometry = lf_scene_get_collision_geometry(plan.scene)) == NULL)
		return NULL;
	if (lf_action_system_get_moving_count(actions) > 0) {
		g_debug("agent: mechanism plan: not while the dungeon moves");
		return NULL;
	}
	plan.func = func;
	plan.data = data;
	plan.movers = g_ptr_array_new();
	plan.triggers = g_array_new(FALSE, TRUE, sizeof(Trigger));
	plan.nodes = g_array_new(FALSE, TRUE, sizeof(Node));
	plan.seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	plan.baked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	started = g_get_monotonic_time();
	collect_triggers(&plan);
	if (plan.triggers->len == 0) {
		plan_clear(&plan);
		return NULL;
	}
	plan.start_rest = g_new0(guint8, plan.movers->len + 1);
	plan.had_entry = g_new0(gboolean, plan.movers->len + 1);
	for (i = 0; i < plan.movers->len; i++) {
		LfSceneObject *mover = g_ptr_array_index(plan.movers, i);
		gint rest = lf_action_system_get_rest(actions, mover);

		if (rest < 0) {
			g_debug("agent: mechanism plan: not while %" G_GUINT64_FORMAT " moves",
			        lf_scene_object_get_load_id(mover));
			plan_clear(&plan);
			return NULL;
		}
		plan.start_rest[i] = (guint8)rest;
		plan.had_entry[i] = lf_action_system_has_entry(actions, mover);
	}

	/* --- the root: the dungeon as it stands --- */
	memset(&root, 0, sizeof(root));
	root.rest = g_memdup2(plan.start_rest, plan.movers->len + 1);
	root.unlocked = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	memcpy(root.feet, feet, sizeof(root.feet));
	root.parent = -1;
	root.trigger = -1;
	g_array_append_val(plan.nodes, root);
	if (!bake_node(&plan, &g_array_index(plan.nodes, Node, 0))) {
		plan_clear(&plan);
		return NULL;
	}
	compute_reach(&plan, &g_array_index(plan.nodes, Node, 0));
	g_hash_table_add(plan.seen, node_key(&plan, &g_array_index(plan.nodes, Node, 0)));
	g_hash_table_add(plan.baked, state_key(&plan, &g_array_index(plan.nodes, Node, 0)));

	/* --- breadth first: each use (from its floor, or riding) of each
	 * state, the first state that reaches the goal wins --- */
	for (head = 0; head < plan.nodes->len && result == NULL; head++) {
		Node *node = &g_array_index(plan.nodes, Node, head);
		guint t;
		guint option;

		if (node->mesh == NULL || node->depth >= LF_AGENT_MECH_PLAN_DEPTH)
			continue;
		for (t = 0; t < plan.triggers->len && result == NULL && plan.bakes < max_bakes; t++)
		for (option = 1; option <= 2 && result == NULL && plan.bakes < max_bakes; option++) {
			Trigger *trigger = &g_array_index(plan.triggers, Trigger, t);
			Node child;
			Node *parent;
			Node *made;
			gchar *key;
			gint ride;
			guint k;

			node = &g_array_index(plan.nodes, Node, head);
			if ((node->reach[t] & option) == 0)
				continue;
			/* a quiet state: only the triggers near the one that made it,
			 * or a use that carries the player elsewhere (a ride, a
			 * teleporter: Lysandus' Tomb's lever lowers the burial
			 * chamber's floor, which only the lift down to the burial
			 * level then reaches) */
			if (node->quiet && node->trigger >= 0 && option == 1 && node->rides[t] < 0 && !trigger->teleports) {
				gfloat a[3];
				gfloat b[3];

				trigger_middle(&g_array_index(plan.triggers, Trigger, node->trigger), a);
				trigger_middle(trigger, b);
				if ((gint)t == node->trigger ||
				    sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) +
				          (a[2] - b[2]) * (a[2] - b[2])) > QUIET_NEAR)
					continue;
			}
			/* the use that made this state, made again from where it
			 * was made, only puts it back */
			if ((gint)t == node->trigger && option == 1 && !node->rode && !trigger->teleports)
				continue;
			memset(&child, 0, sizeof(child));
			child.rest = g_memdup2(node->rest, plan.movers->len + 1);
			for (k = 0; k < trigger->movers->len; k++) {
				guint m = g_array_index(trigger->movers, guint, k);

				child.rest[m] = child.rest[m] ? 0 : 1;
			}
			child.unlocked = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
			{
				GHashTableIter iter;
				gpointer id;

				g_hash_table_iter_init(&iter, node->unlocked);
				while (g_hash_table_iter_next(&iter, &id, NULL))
					g_hash_table_add(child.unlocked, g_memdup2(id, sizeof(guint64)));
			}
			for (k = 0; k < trigger->unlocks->len; k++)
				g_hash_table_add(child.unlocked, g_memdup2(&g_array_index(trigger->unlocks, guint64, k),
				                                           sizeof(guint64)));
			child.parent = (gint)head;
			child.trigger = (gint)t;
			child.depth = node->depth + 1;
			memcpy(child.stand, option == 1 ? &node->stands[t * 3] : &node->ride_stands[t * 3],
			       sizeof(child.stand));
			memcpy(child.feet, child.stand, sizeof(child.feet));
			ride = option == 1 ? node->rides[t] : node->ride_movers[t];
			child.rode = ride >= 0;
			/* a state baked already (the same rests, doors and floor
			 * stood on) is not baked again */
			{
				gchar *before = state_key(&plan, &child);

				if (g_hash_table_contains(plan.baked, before)) {
					g_free(before);
					node_clear(&child);
					continue;
				}
				g_hash_table_add(plan.baked, before);
			}
			if (!bake_node(&plan, &child)) {
				node_clear(&child);
				continue;
			}
			parent = &g_array_index(plan.nodes, Node, head);
			/* where the use leaves the player */
			if (trigger->teleports) {
				if (!lf_navigator_project(LF_NAVIGATOR(child.mesh), trigger->arrival, child.feet))
					memcpy(child.feet, trigger->arrival, sizeof(child.feet));
			} else if (ride >= 0) {
				LfTransform inverse;
				gfloat local[3];

				if (invert(&parent->poses[ride], &inverse)) {
					lf_transform_apply(&inverse, child.stand, local);
					lf_transform_apply(&child.poses[ride], local, child.feet);
					child.feet[1] += 0.05f;
				}
			}
			compute_reach(&plan, &child);
			/* a use that moved the player nowhere new and opened no
			 * use the parent lacked is not searched further (the goal
			 * checked first) */
			if (!trigger->teleports && ride < 0 && trigger->unlocks->len == 0 &&
			    memcmp(child.reach, parent->reach, plan.triggers->len) == 0) {
				if (reaches_goal(&plan, &child, child.feet, goal)) {
					g_array_append_val(plan.nodes, child);
					result = steps_to(&plan, (gint)plan.nodes->len - 1);
					continue;
				}
				/* kept once, quiet, for a second lever near it */
				if (!parent->quiet && child.depth < LF_AGENT_MECH_PLAN_DEPTH) {
					child.quiet = TRUE;
					g_array_append_val(plan.nodes, child);
					g_debug("agent: mechanism plan: %u deep, %" G_GUINT64_FORMAT ": nothing new alone, kept",
					        child.depth, lf_scene_object_get_load_id(trigger->object));
					continue;
				}
				g_debug("agent: mechanism plan: %u deep, %" G_GUINT64_FORMAT ": nothing new",
				        child.depth, lf_scene_object_get_load_id(trigger->object));
				node_clear(&child);
				continue;
			}
			key = node_key(&plan, &child);
			if (g_hash_table_contains(plan.seen, key)) {
				g_free(key);
				node_clear(&child);
				continue;
			}
			g_hash_table_add(plan.seen, key);
			g_array_append_val(plan.nodes, child);
			made = &g_array_index(plan.nodes, Node, plan.nodes->len - 1);
			g_debug("agent: mechanism plan: %u deep, %" G_GUINT64_FORMAT "%s%s -> (%.1f %.1f %.1f)",
			        made->depth, lf_scene_object_get_load_id(trigger->object),
			        trigger->teleports ? " teleports" : "", ride >= 0 ? " rides" : "",
			        (gdouble)made->feet[0], (gdouble)made->feet[1], (gdouble)made->feet[2]);
			if (reaches_goal(&plan, made, made->feet, goal)) {
				result = steps_to(&plan, (gint)plan.nodes->len - 1);
				continue;
			}
			/* a ride straight up or down: each floor beside the shaft
			 * it passes is a state too, the ride left on the way */
			if (ride >= 0) {
				gfloat exits[16 * 3];
				gfloat from[3];
				guint ridden = plan.nodes->len - 1;
				guint n_exits;
				guint e;

				memcpy(from, made->stand, sizeof(from));
				{
					LfTransform inverse;
					gfloat local[3];

					/* the boarding floor where the platform started */
					parent = &g_array_index(plan.nodes, Node, head);
					if (invert(&made->poses[ride], &inverse)) {
						lf_transform_apply(&inverse, made->feet, local);
						lf_transform_apply(&parent->poses[ride], local, from);
					}
				}
				n_exits = ride_exits(made, from, exits, 16);
				for (e = 0; e < n_exits && result == NULL; e++) {
					Node off;
					gchar *off_key;

					exit_copy(&plan, &g_array_index(plan.nodes, Node, ridden), &exits[e * 3], &off);
					/* a floor that offers no use the ride's end lacks, and
					 * is not the goal, is no way on (the stairs beside a
					 * lift's shaft) */
					if (memcmp(off.reach, g_array_index(plan.nodes, Node, ridden).reach, plan.triggers->len) == 0 &&
					    !reaches_goal(&plan, &off, off.feet, goal)) {
						node_clear(&off);
						continue;
					}
					off_key = node_key(&plan, &off);
					if (g_hash_table_contains(plan.seen, off_key)) {
						g_free(off_key);
						node_clear(&off);
						continue;
					}
					g_hash_table_add(plan.seen, off_key);
					g_array_append_val(plan.nodes, off);
					g_debug("agent: mechanism plan: %u deep, %" G_GUINT64_FORMAT " rides, off at (%.1f %.1f %.1f)",
					        off.depth, lf_scene_object_get_load_id(trigger->object), (gdouble)exits[e * 3],
					        (gdouble)exits[e * 3 + 1], (gdouble)exits[e * 3 + 2]);
					if (reaches_goal(&plan, &g_array_index(plan.nodes, Node, plan.nodes->len - 1), exits + e * 3, goal))
						result = steps_to(&plan, (gint)plan.nodes->len - 1);
				}
			}
		}
		/* expanded: its mesh is no longer needed */
		node = &g_array_index(plan.nodes, Node, head);
		g_clear_object(&node->mesh);
	}
	g_debug("agent: mechanism plan: %s after %u bakes, %u states, %u triggers, %u movers (%.1f s)",
	        result != NULL ? "a way" : "no way", plan.bakes, plan.nodes->len, plan.triggers->len,
	        plan.movers->len, (gdouble)(g_get_monotonic_time() - started) / 1e6);
	plan_clear(&plan);
	return result;
}
