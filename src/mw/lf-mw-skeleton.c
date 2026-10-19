/*
 * lf-mw-skeleton.c - a posable Morrowind skeleton
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every node keeps its bind transform decomposed into translation,
 * quaternion and uniform scale (NetImmerse transforms have a uniform
 * scale), and a current pose in the same form, so animations blend
 * component-wise.  Nodes are stored parents-first (LfMwMesh numbers them
 * in a depth-first walk), so one forward pass computes the worlds; a
 * parent that comes later is still handled by a fall-back pass.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

typedef struct {
	gchar  *name;
	gint    parent;
	gfloat  bind_t[3];
	gfloat  bind_r[4];   /* w x y z */
	gfloat  bind_s;
	gfloat  t[3];
	gfloat  r[4];
	gfloat  s;
	gfloat  world[16];
	gfloat  bind_world[16];
} Node;

struct _LfMwSkeleton {
	GObject      parent_instance;

	GArray      *nodes;      /* Node */
	GHashTable  *by_name;    /* lower-case name -> index + 1 */
	gboolean     parents_first;
};

G_DEFINE_FINAL_TYPE(LfMwSkeleton, lf_mw_skeleton, G_TYPE_OBJECT)

/* --- matrix and quaternion helpers --- */

void
lf_mw_matrix_multiply(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	guint c;
	guint r;

	g_return_if_fail(a != NULL && b != NULL && out != NULL);

	for (c = 0; c < 4; c++)
		for (r = 0; r < 4; r++)
			out[c * 4 + r] = a[0 * 4 + r] * b[c * 4 + 0] + a[1 * 4 + r] * b[c * 4 + 1] +
			                 a[2 * 4 + r] * b[c * 4 + 2] + a[3 * 4 + r] * b[c * 4 + 3];
}

void
lf_mw_matrix_compose(
	const gfloat *translation,
	const gfloat *rotation,
	gfloat        scale,
	gfloat       *out
){
	gfloat w;
	gfloat x;
	gfloat y;
	gfloat z;

	g_return_if_fail(translation != NULL && rotation != NULL && out != NULL);

	w = rotation[0];
	x = rotation[1];
	y = rotation[2];
	z = rotation[3];
	out[0] = (1.0f - 2.0f * (y * y + z * z)) * scale;
	out[1] = (2.0f * (x * y + w * z)) * scale;
	out[2] = (2.0f * (x * z - w * y)) * scale;
	out[3] = 0.0f;
	out[4] = (2.0f * (x * y - w * z)) * scale;
	out[5] = (1.0f - 2.0f * (x * x + z * z)) * scale;
	out[6] = (2.0f * (y * z + w * x)) * scale;
	out[7] = 0.0f;
	out[8] = (2.0f * (x * z + w * y)) * scale;
	out[9] = (2.0f * (y * z - w * x)) * scale;
	out[10] = (1.0f - 2.0f * (x * x + y * y)) * scale;
	out[11] = 0.0f;
	out[12] = translation[0];
	out[13] = translation[1];
	out[14] = translation[2];
	out[15] = 1.0f;
}

static void
quat_normalize(gfloat *q)
{
	gfloat len;

	len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	if (len < 1e-8f) {
		q[0] = 1.0f;
		q[1] = q[2] = q[3] = 0.0f;
		return;
	}
	q[0] /= len;
	q[1] /= len;
	q[2] /= len;
	q[3] /= len;
}

/* out = a * b (w x y z); out may alias neither */
static void
quat_multiply(
	const gfloat *a,
	const gfloat *b,
	gfloat       *out
){
	out[0] = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
	out[1] = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
	out[2] = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
	out[3] = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
}

void
lf_mw_matrix_invert_rigid(
	const gfloat *m,
	gfloat       *out
){
	gfloat s2;
	guint r;
	guint c;

	g_return_if_fail(m != NULL && out != NULL);

	/* (s R)^-1 = R^T / s: the transpose divided by the squared scale */
	s2 = m[0] * m[0] + m[1] * m[1] + m[2] * m[2];
	if (s2 < 1e-12f)
		s2 = 1.0f;
	for (c = 0; c < 3; c++)
		for (r = 0; r < 3; r++)
			out[c * 4 + r] = m[r * 4 + c] / s2;
	out[3] = 0.0f;
	out[7] = 0.0f;
	out[11] = 0.0f;
	for (r = 0; r < 3; r++)
		out[12 + r] = -(out[0 * 4 + r] * m[12] + out[1 * 4 + r] * m[13] + out[2 * 4 + r] * m[14]);
	out[15] = 1.0f;
}

/* decompose a rigid, uniformly scaled matrix into T, unit R, S */
static void
decompose(
	const gfloat *m,
	gfloat       *t,
	gfloat       *q,
	gfloat       *s
){
	gfloat scale;
	gfloat r[9];
	gfloat trace;
	guint i;

	t[0] = m[12];
	t[1] = m[13];
	t[2] = m[14];
	scale = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
	if (scale < 1e-8f)
		scale = 1.0f;
	*s = scale;
	/* r is column-major 3x3: r[c * 3 + row] */
	for (i = 0; i < 3; i++) {
		r[i * 3 + 0] = m[i * 4 + 0] / scale;
		r[i * 3 + 1] = m[i * 4 + 1] / scale;
		r[i * 3 + 2] = m[i * 4 + 2] / scale;
	}
	/* element (row, col) is r[col * 3 + row] */
	trace = r[0] + r[4] + r[8];
	if (trace > 0.0f) {
		gfloat k = 0.5f / sqrtf(trace + 1.0f);

		q[0] = 0.25f / k;
		q[1] = (r[1 * 3 + 2] - r[2 * 3 + 1]) * k;
		q[2] = (r[2 * 3 + 0] - r[0 * 3 + 2]) * k;
		q[3] = (r[0 * 3 + 1] - r[1 * 3 + 0]) * k;
	} else if (r[0] > r[4] && r[0] > r[8]) {
		gfloat k = 2.0f * sqrtf(1.0f + r[0] - r[4] - r[8]);

		q[0] = (r[1 * 3 + 2] - r[2 * 3 + 1]) / k;
		q[1] = 0.25f * k;
		q[2] = (r[1 * 3 + 0] + r[0 * 3 + 1]) / k;
		q[3] = (r[2 * 3 + 0] + r[0 * 3 + 2]) / k;
	} else if (r[4] > r[8]) {
		gfloat k = 2.0f * sqrtf(1.0f + r[4] - r[0] - r[8]);

		q[0] = (r[2 * 3 + 0] - r[0 * 3 + 2]) / k;
		q[1] = (r[1 * 3 + 0] + r[0 * 3 + 1]) / k;
		q[2] = 0.25f * k;
		q[3] = (r[2 * 3 + 1] + r[1 * 3 + 2]) / k;
	} else {
		gfloat k = 2.0f * sqrtf(1.0f + r[8] - r[0] - r[4]);

		q[0] = (r[0 * 3 + 1] - r[1 * 3 + 0]) / k;
		q[1] = (r[2 * 3 + 0] + r[0 * 3 + 2]) / k;
		q[2] = (r[2 * 3 + 1] + r[1 * 3 + 2]) / k;
		q[3] = 0.25f * k;
	}
	quat_normalize(q);
}

/* --- GObject --- */

static void
node_clear(gpointer data)
{
	g_free(((Node *)data)->name);
}

static void
lf_mw_skeleton_finalize(GObject *object)
{
	LfMwSkeleton *self = LF_MW_SKELETON(object);

	g_array_unref(self->nodes);
	g_hash_table_unref(self->by_name);
	G_OBJECT_CLASS(lf_mw_skeleton_parent_class)->finalize(object);
}

static void
lf_mw_skeleton_class_init(LfMwSkeletonClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_skeleton_finalize;
}

static void
lf_mw_skeleton_init(LfMwSkeleton *self)
{
	self->nodes = g_array_new(FALSE, TRUE, sizeof(Node));
	g_array_set_clear_func(self->nodes, node_clear);
	self->by_name = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	self->parents_first = TRUE;
}

LfMwSkeleton *
lf_mw_skeleton_new(LfMwMesh *mesh)
{
	LfMwSkeleton *self;
	guint n;
	guint i;

	g_return_val_if_fail(mesh != NULL, NULL);

	self = (LfMwSkeleton *)g_object_new(LF_TYPE_MW_SKELETON, NULL);
	n = lf_mw_mesh_get_node_count(mesh);
	g_array_set_size(self->nodes, n);
	for (i = 0; i < n; i++) {
		Node *node = &g_array_index(self->nodes, Node, i);
		const gchar *name = lf_mw_mesh_get_node_name(mesh, i);
		gchar *key;

		node->name = g_strdup(name != NULL ? name : "");
		node->parent = lf_mw_mesh_get_node_parent(mesh, i);
		if (node->parent >= (gint)i)
			self->parents_first = FALSE;
		decompose(lf_mw_mesh_get_node_local(mesh, i), node->bind_t, node->bind_r, &node->bind_s);
		/* the first node of a name wins (names repeat in some files) */
		key = g_ascii_strdown(node->name, -1);
		if (!g_hash_table_contains(self->by_name, key))
			g_hash_table_insert(self->by_name, key, GUINT_TO_POINTER(i + 1));
		else
			g_free(key);
	}
	lf_mw_skeleton_reset(self);
	lf_mw_skeleton_update(self);
	for (i = 0; i < n; i++) {
		Node *node = &g_array_index(self->nodes, Node, i);

		memcpy(node->bind_world, node->world, sizeof node->world);
	}
	return self;
}

guint
lf_mw_skeleton_get_node_count(LfMwSkeleton *self)
{
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), 0);
	return self->nodes->len;
}

gint
lf_mw_skeleton_find_node(
	LfMwSkeleton *self,
	const gchar  *name
){
	g_autofree gchar *key = NULL;
	gpointer value;

	g_return_val_if_fail(LF_IS_MW_SKELETON(self), -1);
	if (name == NULL)
		return -1;
	key = g_ascii_strdown(name, -1);
	value = g_hash_table_lookup(self->by_name, key);
	return value != NULL ? (gint)GPOINTER_TO_UINT(value) - 1 : -1;
}

const gchar *
lf_mw_skeleton_get_node_name(
	LfMwSkeleton *self,
	guint         node
){
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), NULL);
	if (node >= self->nodes->len)
		return NULL;
	return g_array_index(self->nodes, Node, node).name;
}

gint
lf_mw_skeleton_get_node_parent(
	LfMwSkeleton *self,
	guint         node
){
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), -1);
	if (node >= self->nodes->len)
		return -1;
	return g_array_index(self->nodes, Node, node).parent;
}

void
lf_mw_skeleton_reset(LfMwSkeleton *self)
{
	guint i;

	g_return_if_fail(LF_IS_MW_SKELETON(self));

	for (i = 0; i < self->nodes->len; i++) {
		Node *node = &g_array_index(self->nodes, Node, i);

		memcpy(node->t, node->bind_t, sizeof node->t);
		memcpy(node->r, node->bind_r, sizeof node->r);
		node->s = node->bind_s;
	}
}

static guint apply_tracks(LfMwSkeleton *self, LfMwAnimation *animation, gfloat time, gfloat weight,
                          gboolean lock_root, gint branch);

guint
lf_mw_skeleton_apply_animation(
	LfMwSkeleton  *self,
	LfMwAnimation *animation,
	gfloat         time,
	gfloat         weight,
	gboolean       lock_root
){
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), 0);
	g_return_val_if_fail(animation != NULL, 0);

	return apply_tracks(self, animation, time, weight, lock_root, -1);
}

/* gaps G8: whether @index is @branch or below it */
static gboolean
in_branch(
	LfMwSkeleton *self,
	gint          index,
	gint          branch
){
	guint guard;

	for (guard = 0; index >= 0 && guard < self->nodes->len + 1; guard++) {
		if (index == branch)
			return TRUE;
		index = g_array_index(self->nodes, Node, index).parent;
	}
	return FALSE;
}

guint
lf_mw_skeleton_apply_animation_branch(
	LfMwSkeleton  *self,
	LfMwAnimation *animation,
	gfloat         time,
	gfloat         weight,
	const gchar   *branch
){
	gint root;

	g_return_val_if_fail(LF_IS_MW_SKELETON(self), 0);
	g_return_val_if_fail(animation != NULL, 0);
	g_return_val_if_fail(branch != NULL, 0);

	root = lf_mw_skeleton_find_node(self, branch);
	if (root < 0)
		return 0;
	return apply_tracks(self, animation, time, weight, FALSE, root);
}

/*
 * apply_tracks:
 * Samples every track of @animation that names a node of the skeleton
 * (with @branch >= 0, only nodes at or below it) into the local pose.
 */
static guint
apply_tracks(
	LfMwSkeleton  *self,
	LfMwAnimation *animation,
	gfloat         time,
	gfloat         weight,
	gboolean       lock_root,
	gint           branch
){
	guint tracks;
	guint driven;
	guint i;

	weight = CLAMP(weight, 0.0f, 1.0f);
	if (weight <= 0.0f)
		return 0;
	tracks = lf_mw_animation_get_track_count(animation);
	driven = 0;
	for (i = 0; i < tracks; i++) {
		gint index;
		Node *node;
		gfloat t[3];
		gfloat r[4];
		gfloat s;
		LfMwChannels channels;

		index = lf_mw_skeleton_find_node(self, lf_mw_animation_get_track_name(animation, i));
		if (index < 0 || (branch >= 0 && !in_branch(self, index, branch)))
			continue;
		node = &g_array_index(self->nodes, Node, index);
		/* untouched channels keep the current pose */
		memcpy(t, node->t, sizeof t);
		memcpy(r, node->r, sizeof r);
		s = node->s;
		channels = lf_mw_animation_sample(animation, i, time, t, r, &s);
		if (channels == LF_MW_CHANNEL_NONE)
			continue;
		if (lock_root && g_ascii_strcasecmp(node->name, LF_MW_SKELETON_ROOT_BONE) == 0) {
			t[0] = node->bind_t[0];
			t[1] = node->bind_t[1];
		}
		if (weight >= 1.0f) {
			memcpy(node->t, t, sizeof t);
			memcpy(node->r, r, sizeof r);
			node->s = s;
		} else {
			gfloat dot;
			guint k;

			for (k = 0; k < 3; k++)
				node->t[k] += (t[k] - node->t[k]) * weight;
			/* nlerp along the shorter arc */
			dot = node->r[0] * r[0] + node->r[1] * r[1] + node->r[2] * r[2] + node->r[3] * r[3];
			for (k = 0; k < 4; k++)
				node->r[k] += ((dot < 0.0f ? -r[k] : r[k]) - node->r[k]) * weight;
			quat_normalize(node->r);
			node->s += (s - node->s) * weight;
		}
		driven++;
	}
	return driven;
}

gboolean
lf_mw_skeleton_rotate_node(
	LfMwSkeleton *self,
	guint         node,
	const gfloat *axis,
	gfloat        radians
){
	Node *n;
	gfloat len;
	gfloat q[4];
	gfloat out[4];
	gfloat half;

	g_return_val_if_fail(LF_IS_MW_SKELETON(self), FALSE);
	g_return_val_if_fail(axis != NULL, FALSE);

	if (node >= self->nodes->len)
		return FALSE;
	len = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (len < 1e-8f)
		return FALSE;
	half = radians * 0.5f;
	q[0] = cosf(half);
	q[1] = sinf(half) * axis[0] / len;
	q[2] = sinf(half) * axis[1] / len;
	q[3] = sinf(half) * axis[2] / len;
	n = &g_array_index(self->nodes, Node, node);
	quat_multiply(n->r, q, out);
	quat_normalize(out);
	memcpy(n->r, out, sizeof out);
	return TRUE;
}

gboolean
lf_mw_skeleton_get_local_pose(
	LfMwSkeleton *self,
	guint         node,
	gfloat       *out_translation,
	gfloat       *out_rotation,
	gfloat       *out_scale
){
	const Node *n;

	g_return_val_if_fail(LF_IS_MW_SKELETON(self), FALSE);
	if (node >= self->nodes->len)
		return FALSE;
	n = &g_array_index(self->nodes, Node, node);
	if (out_translation != NULL)
		memcpy(out_translation, n->t, sizeof n->t);
	if (out_rotation != NULL)
		memcpy(out_rotation, n->r, sizeof n->r);
	if (out_scale != NULL)
		*out_scale = n->s;
	return TRUE;
}

/* world of one node from its parent's (already current) world */
static void
update_node(
	LfMwSkeleton *self,
	guint         index
){
	Node *node = &g_array_index(self->nodes, Node, index);
	gfloat local[16];

	lf_mw_matrix_compose(node->t, node->r, node->s, local);
	if (node->parent < 0 || (guint)node->parent >= self->nodes->len || node->parent == (gint)index)
		memcpy(node->world, local, sizeof local);
	else
		lf_mw_matrix_multiply(g_array_index(self->nodes, Node, node->parent).world, local, node->world);
}

void
lf_mw_skeleton_update(LfMwSkeleton *self)
{
	guint i;
	guint pass;

	g_return_if_fail(LF_IS_MW_SKELETON(self));

	for (i = 0; i < self->nodes->len; i++)
		update_node(self, i);
	if (self->parents_first)
		return;
	/* parents stored after their children: settle the chains (LfMwMesh
	 * refuses cycles and trees deeper than 256 levels) */
	for (pass = 0; pass < 256; pass++)
		for (i = 0; i < self->nodes->len; i++)
			update_node(self, i);
}

const gfloat *
lf_mw_skeleton_get_world(
	LfMwSkeleton *self,
	guint         node
){
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), NULL);
	if (node >= self->nodes->len)
		return NULL;
	return g_array_index(self->nodes, Node, node).world;
}

const gfloat *
lf_mw_skeleton_get_bind_world(
	LfMwSkeleton *self,
	guint         node
){
	g_return_val_if_fail(LF_IS_MW_SKELETON(self), NULL);
	if (node >= self->nodes->len)
		return NULL;
	return g_array_index(self->nodes, Node, node).bind_world;
}

gboolean
lf_mw_skeleton_rotate_node_world(
	LfMwSkeleton *self,
	guint         node,
	const gfloat *axis,
	gfloat        radians
){
	Node *n;
	gfloat parent[4];
	gfloat parent_inv[4];
	gfloat rot[4];
	gfloat tmp[4];
	gfloat tmp2[4];
	gfloat len;
	gfloat half;

	g_return_val_if_fail(LF_IS_MW_SKELETON(self), FALSE);
	g_return_val_if_fail(axis != NULL, FALSE);

	if (node >= self->nodes->len)
		return FALSE;
	len = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
	if (len < 1e-8f)
		return FALSE;
	n = &g_array_index(self->nodes, Node, node);

	/* the parent's world rotation (identity for a root) */
	if (n->parent >= 0 && (guint)n->parent < self->nodes->len) {
		gfloat t[3];
		gfloat s;

		decompose(g_array_index(self->nodes, Node, n->parent).world, t, parent, &s);
	} else {
		parent[0] = 1.0f;
		parent[1] = parent[2] = parent[3] = 0.0f;
	}
	parent_inv[0] = parent[0];
	parent_inv[1] = -parent[1];
	parent_inv[2] = -parent[2];
	parent_inv[3] = -parent[3];
	half = radians * 0.5f;
	rot[0] = cosf(half);
	rot[1] = sinf(half) * axis[0] / len;
	rot[2] = sinf(half) * axis[1] / len;
	rot[3] = sinf(half) * axis[2] / len;

	/* local' = parent^-1 * rot * parent * local */
	quat_multiply(rot, parent, tmp);
	quat_multiply(parent_inv, tmp, tmp2);
	quat_multiply(tmp2, n->r, tmp);
	quat_normalize(tmp);
	memcpy(n->r, tmp, sizeof tmp);
	lf_mw_skeleton_update(self);
	return TRUE;
}
