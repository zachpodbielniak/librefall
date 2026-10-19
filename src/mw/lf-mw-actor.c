/*
 * lf-mw-actor.c - a skinned Morrowind character
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every shape of every part becomes an LrgSkinnedMesh (libregnum's GPU
 * skinning).  Skinned shapes keep their skin-space vertices, influences
 * and inverse binds; each of their bones is mapped by name onto the
 * actor's skeleton.  Rigid shapes (forearms, wrists, armour plates,
 * weapons, effects) are one-bone meshes whose palette is the node they
 * ride; a left-side rigid shape is mirrored across X once, at build
 * time, with its winding reversed so it still faces out.
 *
 * Meshes are cached per VFS (object data on the LfMwVfs), textures too,
 * so a town of bodies shares one copy of each NIF and texture.
 */

#include "librefall.h"

#include "mw/lf-mw-effects-private.h"

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#define MESH_CACHE_KEY    "lf-mw-actor-mesh-cache"
#define TEXTURE_CACHE_KEY "lf-mw-actor-texture-cache"
#define EFFECT_CARD_SIZE  (24.0f)
#define RIGHT_HAND_BONE   "Bip01 R Hand"
#define WEAPON_BONE       "Weapon Bone"

typedef struct {
	LfMwPartSlot    slot;
	LrgSkinnedMesh *mesh;
	gchar          *texture;
	gboolean        skinned;
	gint           *bones;      /* skinned: actor node per mesh bone */
	guint           n_bones;
	gint            attach;     /* rigid: the node it rides, -1 for the caller's matrix */
	gboolean        textured;
	gfloat          alpha_cutoff;
	/* gaps G8: the shape's controllers and the source to rebuild it from */
	LfMwMesh       *source;       /* referenced when controls is set */
	guint           submesh;
	const LfMwShapeControls *controls;
	gboolean        mirrored;
	gboolean        reshaped;     /* geometry moved by a UV or morph controller */
} Part;

struct _LfMwActor {
	GObject        parent_instance;

	LfMwVfs       *vfs;
	LfMwSkeleton  *skeleton;
	LfMwBodyPlan  *plan;
	LfMwAnimation *animation;
	GPtrArray     *parts;          /* Part */
	GPtrArray     *weapon;         /* Part */
	GPtrArray     *effect;         /* Part */
	guint          skipped;

	LfMwStance     stance;
	gboolean       drawn;
	gboolean       sheathing;

	gfloat         effect_time;
	gfloat         effect_length;
	gfloat         clock;            /* gaps G8: the time the body's controllers run on */
	LfMwMesh      *effect_mesh;      /* the effect's mesh: its particle systems live there */
	GPtrArray     *effect_particles; /* LfMwParticles, one per system */
	GPtrArray     *particle_meshes;  /* LrgSkinnedMesh, the systems' quads */

	LfMwMotion     motion;
	gchar         *group;
	gfloat         start;
	gfloat         stop;
	gfloat         time;
	gboolean       loop;
	gboolean       one_shot;
	LfMwMotion     return_motion;
	gfloat         phase;
};

G_DEFINE_FINAL_TYPE(LfMwActor, lf_mw_actor, G_TYPE_OBJECT)

static void
part_free(gpointer data)
{
	Part *part = (Part *)data;

	g_clear_object(&part->mesh);
	g_free(part->texture);
	g_free(part->bones);
	g_clear_pointer(&part->source, lf_mw_mesh_unref);
	g_free(part);
}

static void
lf_mw_actor_finalize(GObject *object)
{
	LfMwActor *self = LF_MW_ACTOR(object);

	g_ptr_array_unref(self->parts);
	g_ptr_array_unref(self->weapon);
	g_ptr_array_unref(self->effect);
	g_clear_pointer(&self->effect_particles, g_ptr_array_unref);
	g_clear_pointer(&self->effect_mesh, lf_mw_mesh_unref);
	g_clear_pointer(&self->particle_meshes, g_ptr_array_unref);
	g_clear_object(&self->skeleton);
	g_clear_object(&self->vfs);
	g_clear_pointer(&self->plan, lf_mw_body_plan_unref);
	g_clear_pointer(&self->animation, lf_mw_animation_unref);
	g_free(self->group);
	G_OBJECT_CLASS(lf_mw_actor_parent_class)->finalize(object);
}

static void
lf_mw_actor_class_init(LfMwActorClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_actor_finalize;
}

static void
lf_mw_actor_init(LfMwActor *self)
{
	self->parts = g_ptr_array_new_with_free_func(part_free);
	self->weapon = g_ptr_array_new_with_free_func(part_free);
	self->effect = g_ptr_array_new_with_free_func(part_free);
	self->stance = LF_MW_STANCE_NONE;
	self->drawn = FALSE;
	self->sheathing = TRUE;
	self->motion = LF_MW_MOTION_IDLE;
	self->return_motion = LF_MW_MOTION_IDLE;
}

/* --- caches --- */

LfMwMesh *
lf_mw_actor_load_mesh(
	LfMwVfs      *vfs,
	const gchar  *model,
	GError      **error
){
	g_autofree gchar *key = NULL;
	g_autoptr(LfMwNif) nif = NULL;
	GHashTable *cache;
	LfMwMesh *mesh;
	gchar *p;

	g_return_val_if_fail(vfs != NULL, NULL);
	g_return_val_if_fail(model != NULL, NULL);

	key = g_ascii_strdown(model, -1);
	for (p = key; *p != '\0'; p++)
		if (*p == '\\')
			*p = '/';
	/* one key per file: "meshes/" is implied */
	if (g_str_has_prefix(key, "meshes/")) {
		gchar *bare = g_strdup(key + strlen("meshes/"));

		g_free(key);
		key = bare;
	}
	cache = (GHashTable *)g_object_get_data(G_OBJECT(vfs), MESH_CACHE_KEY);
	if (cache == NULL) {
		cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
		                              (GDestroyNotify)lf_mw_mesh_unref);
		g_object_set_data_full(G_OBJECT(vfs), MESH_CACHE_KEY, cache,
		                       (GDestroyNotify)g_hash_table_unref);
	}
	mesh = (LfMwMesh *)g_hash_table_lookup(cache, key);
	if (mesh != NULL)
		return lf_mw_mesh_ref(mesh);
	nif = lf_mw_vfs_load_nif(vfs, key, error);
	if (nif == NULL)
		return NULL;
	mesh = lf_mw_mesh_new_from_nif(nif, error);
	if (mesh == NULL)
		return NULL;
	g_hash_table_insert(cache, g_steal_pointer(&key), lf_mw_mesh_ref(mesh));
	return mesh;
}

static void
texture_unref(gpointer data)
{
	if (data != NULL)
		g_object_unref(data);
}

/* the texture of @name, uploaded once per VFS; NULL when it cannot be
 * read (remembered, so it is not retried every frame) */
static GrlTexture *
load_texture(
	LfMwVfs     *vfs,
	const gchar *name
){
	g_autofree gchar *key = NULL;
	g_autoptr(GrlImage) image = NULL;
	g_autoptr(GError) error = NULL;
	GHashTable *cache;
	GrlTexture *texture;

	if (name == NULL)
		return NULL;
	key = g_ascii_strdown(name, -1);
	cache = (GHashTable *)g_object_get_data(G_OBJECT(vfs), TEXTURE_CACHE_KEY);
	if (cache == NULL) {
		cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, texture_unref);
		g_object_set_data_full(G_OBJECT(vfs), TEXTURE_CACHE_KEY, cache,
		                       (GDestroyNotify)g_hash_table_unref);
	}
	if (g_hash_table_contains(cache, key))
		return (GrlTexture *)g_hash_table_lookup(cache, key);
	image = lf_mw_texture_load_image(vfs, name, &error);
	if (image == NULL) {
		g_debug("Morrowind texture %s: %s", name, error != NULL ? error->message : "?");
		g_hash_table_insert(cache, g_steal_pointer(&key), NULL);
		return NULL;
	}
	texture = grl_texture_new_from_image(image);
	g_hash_table_insert(cache, g_steal_pointer(&key), texture);
	return texture;
}

/* --- building --- */

/* does submesh @name belong to the slot hung from @attach?  Shapes of a
 * skins file are named "Tri <node>" or "Tri <node> <n>" */
static gboolean
shape_matches(
	const gchar *name,
	const gchar *attach
){
	gsize n;

	if (name == NULL || g_ascii_strncasecmp(name, "Tri ", 4) != 0)
		return FALSE;
	n = strlen(attach);
	return g_ascii_strncasecmp(name + 4, attach, n) == 0 &&
	       (name[4 + n] == '\0' || name[4 + n] == ' ');
}

/* TRUE when some shape of @mesh is named after a body node, so the file
 * holds several parts and only the matching ones are taken */
static gboolean
mesh_has_named_shapes(LfMwMesh *mesh)
{
	static const gchar *const nodes[] = {
		"Chest", "Groin", "Neck", "Head", "Left Hand", "Right Hand", "Left Foot", "Right Foot",
		"Left Upper Leg", "Right Upper Leg", "Left Knee", "Right Knee", "Left Upper Arm",
		"Right Upper Arm", "Left Forearm", "Right Forearm", "Left Wrist", "Right Wrist",
		"Left Ankle", "Right Ankle", "Left Clavicle", "Right Clavicle", "Tail", NULL
	};
	guint i;
	guint n;

	for (i = 0; i < lf_mw_mesh_get_submesh_count(mesh); i++)
		for (n = 0; nodes[n] != NULL; n++)
			if (shape_matches(lf_mw_mesh_get_submesh_name(mesh, i), nodes[n]))
				return TRUE;
	return FALSE;
}

static gfloat
cutoff_for(
	LfMwMesh *mesh,
	guint     index
){
	LfMwMaterial material;

	if (!lf_mw_mesh_get_submesh_material(mesh, index, &material))
		return 0.0f;
	if (material.alpha_test)
		return MAX(0.05f, (gfloat)material.alpha_threshold / 255.0f);
	if (material.alpha_blend)
		return 0.1f;
	return 0.0f;
}

/* a skinned shape whose bones follow the actor's skeleton by name */
static Part *
build_skinned(
	LfMwActor    *self,
	LfMwMesh     *mesh,
	guint         index,
	LfMwPartSlot  slot,
	gint          attach,
	GError      **error
){
	g_autoptr(LrgSkinnedMesh) skinned = NULL;
	const gint *bones;
	const gfloat *weights;
	const guint8 *bone_indices;
	const guint32 *indices;
	guint n_bones;
	guint n_vertices;
	guint n_indices;
	Part *part;
	guint b;

	bones = lf_mw_mesh_get_submesh_bones(mesh, index, &n_bones);
	weights = lf_mw_mesh_get_submesh_weights(mesh, index, &bone_indices);
	indices = lf_mw_mesh_get_submesh_indices(mesh, index, &n_indices);
	lf_mw_mesh_get_submesh_positions(mesh, index, &n_vertices);
	skinned = lrg_skinned_mesh_new(n_bones);
	if (skinned == NULL || weights == NULL || indices == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "skinned shape %u has %u bones",
		            index, n_bones);
		return NULL;
	}
	if (!lrg_skinned_mesh_set_geometry(skinned, n_vertices,
	                                   lf_mw_mesh_get_submesh_skin_positions(mesh, index),
	                                   lf_mw_mesh_get_submesh_skin_normals(mesh, index),
	                                   lf_mw_mesh_get_submesh_uvs(mesh, index),
	                                   lf_mw_mesh_get_submesh_colors(mesh, index),
	                                   bone_indices, weights, n_indices, indices, error))
		return NULL;
	part = g_new0(Part, 1);
	part->slot = slot;
	part->skinned = TRUE;
	part->attach = attach;
	part->n_bones = n_bones;
	part->bones = g_new(gint, n_bones);
	for (b = 0; b < n_bones; b++) {
		const gchar *name = lf_mw_mesh_get_node_name(mesh, (guint)bones[b]);
		gint node = lf_mw_skeleton_find_node(self->skeleton, name);

		lrg_skinned_mesh_set_inverse_bind(skinned, b, lf_mw_mesh_get_submesh_inverse_bind(mesh, index, b));
		part->bones[b] = node >= 0 ? node : attach;
	}
	part->mesh = g_steal_pointer(&skinned);
	return part;
}

/* a rigid shape riding @attach (or the caller's matrix for -1) */
static Part *
build_rigid(
	LfMwMesh     *mesh,
	guint         index,
	LfMwPartSlot  slot,
	gint          attach,
	gboolean      mirror,
	GError      **error
){
	g_autoptr(LrgSkinnedMesh) rigid = NULL;
	g_autofree gfloat *positions = NULL;
	g_autofree gfloat *normals = NULL;
	g_autofree guint8 *bone_indices = NULL;
	g_autofree gfloat *weights = NULL;
	g_autofree guint32 *tris = NULL;
	const gfloat *src_positions;
	const gfloat *src_normals;
	const guint32 *indices;
	guint n_vertices;
	guint n_indices;
	Part *part;
	guint v;

	src_positions = lf_mw_mesh_get_submesh_positions(mesh, index, &n_vertices);
	src_normals = lf_mw_mesh_get_submesh_normals(mesh, index);
	indices = lf_mw_mesh_get_submesh_indices(mesh, index, &n_indices);
	if (src_positions == NULL || indices == NULL || n_vertices == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "shape %u is empty", index);
		return NULL;
	}
	positions = g_memdup2(src_positions, 3 * n_vertices * sizeof(gfloat));
	normals = src_normals != NULL ? g_memdup2(src_normals, 3 * n_vertices * sizeof(gfloat)) : NULL;
	tris = g_memdup2(indices, n_indices * sizeof(guint32));
	if (mirror) {
		guint t;

		for (v = 0; v < n_vertices; v++) {
			positions[3 * v] = -positions[3 * v];
			if (normals != NULL)
				normals[3 * v] = -normals[3 * v];
		}
		/* a mirror turns the triangles inside out: swap two corners */
		for (t = 0; t + 2 < n_indices; t += 3) {
			guint32 swap = tris[t + 1];

			tris[t + 1] = tris[t + 2];
			tris[t + 2] = swap;
		}
	}
	bone_indices = g_new0(guint8, 4 * n_vertices);
	weights = g_new0(gfloat, 4 * n_vertices);
	for (v = 0; v < n_vertices; v++)
		weights[4 * v] = 1.0f;
	rigid = lrg_skinned_mesh_new(1);
	if (!lrg_skinned_mesh_set_geometry(rigid, n_vertices, positions, normals,
	                                   lf_mw_mesh_get_submesh_uvs(mesh, index),
	                                   lf_mw_mesh_get_submesh_colors(mesh, index),
	                                   bone_indices, weights, n_indices, tris, error))
		return NULL;
	part = g_new0(Part, 1);
	part->slot = slot;
	part->skinned = FALSE;
	part->attach = attach;
	part->mesh = g_steal_pointer(&rigid);
	return part;
}

/* every shape of @mesh for @slot into @into; returns the shapes added */
static guint
add_shapes(
	LfMwActor    *self,
	GPtrArray    *into,
	LfMwMesh     *mesh,
	LfMwPartSlot  slot,
	gint          attach
){
	const gchar *attach_name;
	gboolean named;
	gboolean mirror;
	guint added;
	guint i;

	attach_name = lf_mw_part_slot_get_attach_node(slot);
	named = slot != LF_MW_PART_SLOT_WEAPON && mesh_has_named_shapes(mesh);
	mirror = lf_mw_part_slot_is_left(slot);
	added = 0;
	for (i = 0; i < lf_mw_mesh_get_submesh_count(mesh); i++) {
		g_autoptr(GError) error = NULL;
		Part *part;

		if (named && !shape_matches(lf_mw_mesh_get_submesh_name(mesh, i), attach_name))
			continue;
		if (lf_mw_mesh_is_submesh_skinned(mesh, i))
			part = build_skinned(self, mesh, i, slot, attach, &error);
		else
			part = build_rigid(mesh, i, slot, attach, mirror, &error);
		if (part == NULL) {
			g_debug("Morrowind shape %s skipped: %s", lf_mw_mesh_get_submesh_name(mesh, i),
			        error != NULL ? error->message : "?");
			continue;
		}
		part->texture = g_strdup(lf_mw_mesh_get_submesh_texture(mesh, i));
		part->alpha_cutoff = cutoff_for(mesh, i);
		/* gaps G8: a shape with controllers keeps its source to evaluate them */
		part->controls = lf_mw_mesh_get_submesh_controls(mesh, i);
		if (part->controls != NULL) {
			part->source = lf_mw_mesh_ref(mesh);
			part->submesh = i;
			part->mirrored = mirror && !part->skinned;
		}
		g_ptr_array_add(into, part);
		added++;
	}
	return added;
}

LfMwActor *
lf_mw_actor_new(
	LfMwVfs       *vfs,
	LfMwMesh      *skeleton,
	LfMwBodyPlan  *plan,
	GError       **error
){
	g_autoptr(LfMwActor) self = NULL;
	guint slot;

	g_return_val_if_fail(vfs != NULL, NULL);
	g_return_val_if_fail(skeleton != NULL, NULL);
	g_return_val_if_fail(plan != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfMwActor *)g_object_new(LF_TYPE_MW_ACTOR, NULL);
	self->vfs = (LfMwVfs *)g_object_ref(vfs);
	self->skeleton = lf_mw_skeleton_new(skeleton);
	self->plan = lf_mw_body_plan_ref(plan);
	for (slot = 0; slot < LF_MW_PART_SLOT_COUNT; slot++) {
		g_autoptr(LfMwMesh) mesh = NULL;
		g_autoptr(GError) local = NULL;
		const gchar *model;
		gint attach;

		model = lf_mw_body_plan_get_model(plan, (LfMwPartSlot)slot);
		if (model == NULL)
			continue;
		attach = lf_mw_skeleton_find_node(self->skeleton,
		                                  lf_mw_part_slot_get_attach_node((LfMwPartSlot)slot));
		if (attach < 0)
			attach = lf_mw_skeleton_find_node(self->skeleton, LF_MW_SKELETON_ROOT_BONE);
		mesh = lf_mw_actor_load_mesh(vfs, model, &local);
		if (mesh == NULL || add_shapes(self, self->parts, mesh, (LfMwPartSlot)slot, attach) == 0) {
			g_debug("Morrowind part %s skipped: %s", model,
			        local != NULL ? local->message : "no shapes");
			self->skipped++;
		}
	}
	if (self->parts->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
		            "no Morrowind body part of race \"%s\" could be built",
		            lf_mw_body_plan_get_race(plan));
		return NULL;
	}
	lf_mw_actor_update_pose(self);
	return g_steal_pointer(&self);
}

/* --- accessors --- */

LfMwBodyPlan *
lf_mw_actor_get_plan(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), NULL);
	return self->plan;
}

LfMwSkeleton *
lf_mw_actor_get_skeleton(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), NULL);
	return self->skeleton;
}

guint
lf_mw_actor_get_part_count(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), 0);
	return self->parts->len;
}

static Part *
get_part(
	LfMwActor *self,
	guint      index
){
	if (index >= self->parts->len)
		return NULL;
	return (Part *)g_ptr_array_index(self->parts, index);
}

LfMwPartSlot
lf_mw_actor_get_part_slot(
	LfMwActor *self,
	guint      index
){
	Part *part;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), LF_MW_PART_SLOT_HEAD);
	part = get_part(self, index);
	return part != NULL ? part->slot : LF_MW_PART_SLOT_HEAD;
}

LrgSkinnedMesh *
lf_mw_actor_get_part_mesh(
	LfMwActor *self,
	guint      index
){
	Part *part;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), NULL);
	part = get_part(self, index);
	return part != NULL ? part->mesh : NULL;
}

const gchar *
lf_mw_actor_get_part_texture(
	LfMwActor *self,
	guint      index
){
	Part *part;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), NULL);
	part = get_part(self, index);
	return part != NULL ? part->texture : NULL;
}

gboolean
lf_mw_actor_is_part_skinned(
	LfMwActor *self,
	guint      index
){
	Part *part;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);
	part = get_part(self, index);
	return part != NULL && part->skinned;
}

guint
lf_mw_actor_get_skipped_count(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), 0);
	return self->skipped;
}

/* --- weapon --- */

gboolean
lf_mw_actor_set_weapon(
	LfMwActor    *self,
	const gchar  *model,
	LfMwStance    stance,
	GError      **error
){
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(GPtrArray) parts = NULL;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);

	if (model == NULL) {
		g_ptr_array_set_size(self->weapon, 0);
		self->stance = stance == LF_MW_STANCE_HAND_TO_HAND || stance == LF_MW_STANCE_SPELL
		               ? stance : LF_MW_STANCE_NONE;
		return TRUE;
	}
	mesh = lf_mw_actor_load_mesh(self->vfs, model, error);
	if (mesh == NULL) {
		self->skipped++;
		return FALSE;
	}
	parts = g_ptr_array_new_with_free_func(part_free);
	if (add_shapes(self, parts, mesh, LF_MW_PART_SLOT_WEAPON, -1) == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "weapon %s has no shapes", model);
		self->skipped++;
		return FALSE;
	}
	g_ptr_array_unref(self->weapon);
	self->weapon = g_steal_pointer(&parts);
	self->stance = stance;
	return TRUE;
}

LfMwStance
lf_mw_actor_get_stance(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), LF_MW_STANCE_NONE);
	return self->stance;
}

void
lf_mw_actor_set_weapon_drawn(
	LfMwActor *self,
	gboolean   drawn
){
	g_return_if_fail(LF_IS_MW_ACTOR(self));
	if (self->drawn == drawn)
		return;
	self->drawn = drawn;
	/* the stance changes the movement groups: replay the motion */
	if (!self->one_shot) {
		LfMwMotion motion = self->motion;

		g_clear_pointer(&self->group, g_free);
		lf_mw_actor_play(self, motion);
	}
}

gboolean
lf_mw_actor_get_weapon_drawn(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);
	return self->drawn;
}

void
lf_mw_actor_set_sheathing(
	LfMwActor *self,
	gboolean   sheathing
){
	g_return_if_fail(LF_IS_MW_ACTOR(self));
	self->sheathing = sheathing;
}

gboolean
lf_mw_actor_get_weapon_matrix(
	LfMwActor *self,
	gfloat    *out_matrix
){
	gint node;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);
	g_return_val_if_fail(out_matrix != NULL, FALSE);

	if (self->weapon->len == 0)
		return FALSE;
	if (!self->drawn) {
		if (!self->sheathing)
			return FALSE;
		return lf_mw_sheath_compute(self->skeleton, self->stance, out_matrix);
	}
	node = lf_mw_skeleton_find_node(self->skeleton, WEAPON_BONE);
	if (node < 0)
		node = lf_mw_skeleton_find_node(self->skeleton, RIGHT_HAND_BONE);
	if (node < 0)
		return FALSE;
	memcpy(out_matrix, lf_mw_skeleton_get_world(self->skeleton, (guint)node), 16 * sizeof(gfloat));
	return TRUE;
}

/* --- effects --- */

/* a cross of two textured cards for an effect made of particles */
static Part *
build_card(const gchar *texture)
{
	static const gfloat s = EFFECT_CARD_SIZE * 0.5f;
	const gfloat positions[] = {
		-s, 0.0f, -s,   s, 0.0f, -s,   s, 0.0f, s,   -s, 0.0f, s,
		0.0f, -s, -s,   0.0f, s, -s,   0.0f, s, s,   0.0f, -s, s
	};
	static const gfloat uvs[] = {
		0, 1, 1, 1, 1, 0, 0, 0,
		0, 1, 1, 1, 1, 0, 0, 0
	};
	static const guint32 indices[] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };
	guint8 bones[32];
	gfloat weights[32];
	Part *part;
	guint v;

	memset(bones, 0, sizeof bones);
	memset(weights, 0, sizeof weights);
	for (v = 0; v < 8; v++)
		weights[4 * v] = 1.0f;
	part = g_new0(Part, 1);
	part->slot = LF_MW_PART_SLOT_WEAPON;
	part->attach = -1;
	part->mesh = lrg_skinned_mesh_new(1);
	lrg_skinned_mesh_set_geometry(part->mesh, 8, positions, NULL, uvs, NULL, bones, weights,
	                              12, indices, NULL);
	part->texture = g_strdup(texture);
	part->alpha_cutoff = 0.02f;
	return part;
}

gboolean
lf_mw_actor_show_effect(
	LfMwActor   *self,
	const gchar *effect_mesh,
	gfloat       seconds
){
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autoptr(GPtrArray) parts = NULL;
	g_autoptr(GError) error = NULL;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);
	g_return_val_if_fail(effect_mesh != NULL, FALSE);

	mesh = lf_mw_actor_load_mesh(self->vfs, effect_mesh, &error);
	if (mesh == NULL) {
		g_debug("Morrowind effect %s: %s", effect_mesh, error != NULL ? error->message : "?");
		return FALSE;
	}
	parts = g_ptr_array_new_with_free_func(part_free);
	/* gaps G8: the mesh's particle systems run as real particles */
	g_clear_pointer(&self->effect_particles, g_ptr_array_unref);
	g_clear_pointer(&self->effect_mesh, lf_mw_mesh_unref);
	if (lf_mw_mesh_get_particle_system_count(mesh) > 0) {
		guint k;

		self->effect_mesh = lf_mw_mesh_ref(mesh);
		self->effect_particles = g_ptr_array_new_with_free_func((GDestroyNotify)lf_mw_particles_free);
		for (k = 0; k < lf_mw_mesh_get_particle_system_count(mesh); k++)
			g_ptr_array_add(self->effect_particles,
			                lf_mw_particles_new(lf_mw_mesh_get_particle_system(mesh, k),
			                                    (guint32)(g_str_hash(effect_mesh) + k)));
	}
	if (add_shapes(self, parts, mesh, LF_MW_PART_SLOT_WEAPON, -1) == 0 &&
	    self->effect_particles == NULL) {
		g_autoptr(LfMwNif) nif = lf_mw_vfs_load_nif(self->vfs, effect_mesh, NULL);
		g_auto(GStrv) textures = nif != NULL ? lf_mw_nif_get_texture_names(nif) : NULL;

		g_ptr_array_add(parts, build_card(textures != NULL ? textures[0] : NULL));
	}
	g_ptr_array_unref(self->effect);
	self->effect = g_steal_pointer(&parts);
	self->effect_length = MAX(seconds, 0.01f);
	self->effect_time = self->effect_length;
	return TRUE;
}

gfloat
lf_mw_actor_get_effect_time(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), 0.0f);
	return self->effect_time;
}

/* --- playback --- */

static void
set_group(
	LfMwActor   *self,
	const gchar *group,
	gfloat       start,
	gfloat       stop
){
	g_free(self->group);
	self->group = g_strdup(group);
	self->start = start;
	self->stop = MAX(stop, start);
	self->time = start;
}

static LfMwStance
movement_stance(LfMwActor *self)
{
	return self->drawn ? self->stance : LF_MW_STANCE_NONE;
}

gboolean
lf_mw_actor_play(
	LfMwActor  *self,
	LfMwMotion  motion
){
	g_autofree gchar *group = NULL;
	g_autofree gchar *plain = NULL;
	gfloat start;
	gfloat stop;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);

	group = lf_mw_motion_get_group(motion, movement_stance(self));
	if (!self->one_shot && self->motion == motion && self->group != NULL &&
	    g_strcmp0(self->group, group) == 0)
		return TRUE;
	self->one_shot = FALSE;
	self->motion = motion;
	self->loop = lf_mw_motion_loops(motion);
	if (self->animation == NULL) {
		g_clear_pointer(&self->group, g_free);
		return FALSE;
	}
	if (lf_mw_animation_find_group(self->animation, group, &start, &stop)) {
		set_group(self, group, start, stop);
		return TRUE;
	}
	plain = lf_mw_motion_get_group(motion, LF_MW_STANCE_NONE);
	if (lf_mw_animation_find_group(self->animation, plain, &start, &stop)) {
		set_group(self, plain, start, stop);
		return TRUE;
	}
	if (lf_mw_animation_find_group(self->animation, "idle", &start, &stop)) {
		set_group(self, "idle", start, stop);
		return TRUE;
	}
	g_clear_pointer(&self->group, g_free);
	return FALSE;
}

/* plays [start, stop] of @group once, then the motion before */
static gboolean
play_once(
	LfMwActor   *self,
	LfMwMotion   motion,
	const gchar *group,
	const gchar *start_event,
	const gchar *stop_event
){
	gfloat start;
	gfloat stop;

	if (self->animation == NULL ||
	    !lf_mw_animation_find_marker_range(self->animation, group, start_event, stop_event,
	                                       &start, &stop))
		return FALSE;
	if (!self->one_shot)
		self->return_motion = self->motion;
	set_group(self, group, start, stop);
	self->motion = motion;
	self->loop = FALSE;
	self->one_shot = TRUE;
	return TRUE;
}

gboolean
lf_mw_actor_attack(
	LfMwActor        *self,
	LfSwingDirection  direction
){
	g_autofree gchar *start = NULL;
	g_autofree gchar *hit = NULL;
	g_autofree gchar *stop = NULL;
	g_autofree gchar *stop_large = NULL;
	LfMwStance stance;
	const gchar *attack;
	const gchar *group;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);

	stance = self->stance == LF_MW_STANCE_NONE ? LF_MW_STANCE_HAND_TO_HAND : self->stance;
	attack = lf_mw_attack_for_swing(direction);
	group = lf_mw_stance_get_attack_group(stance);
	if (!lf_mw_attack_get_markers(stance, attack, &start, &hit, &stop))
		return FALSE;
	if (play_once(self, LF_MW_MOTION_ATTACK, group, start, stop))
		return TRUE;
	/* some attacks end on their large follow-through, or on the hit */
	stop_large = g_strdup_printf("%s large follow stop", attack != NULL ? attack : "");
	return play_once(self, LF_MW_MOTION_ATTACK, group, start, stop_large) ||
	       play_once(self, LF_MW_MOTION_ATTACK, group, start, hit);
}

gboolean
lf_mw_actor_cast(
	LfMwActor   *self,
	const gchar *effect_mesh
){
	gboolean played;
	gfloat length;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);

	played = play_once(self, LF_MW_MOTION_CAST, "spellcast", "target start", "target stop") ||
	         play_once(self, LF_MW_MOTION_CAST, "spellcast", "self start", "self stop");
	length = played ? self->stop - self->start : 1.0f;
	if (effect_mesh != NULL)
		lf_mw_actor_show_effect(self, effect_mesh, length);
	return played;
}

LfMwMotion
lf_mw_actor_get_motion(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), LF_MW_MOTION_IDLE);
	return self->motion;
}

const gchar *
lf_mw_actor_get_group(LfMwActor *self)
{
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), NULL);
	return self->group;
}

gfloat
lf_mw_actor_get_time(
	LfMwActor *self,
	gfloat    *out_start,
	gfloat    *out_stop
){
	g_return_val_if_fail(LF_IS_MW_ACTOR(self), 0.0f);
	if (out_start != NULL)
		*out_start = self->start;
	if (out_stop != NULL)
		*out_stop = self->stop;
	return self->time;
}

void
lf_mw_actor_set_animation(
	LfMwActor     *self,
	LfMwAnimation *animation
){
	LfMwMotion motion;

	g_return_if_fail(LF_IS_MW_ACTOR(self));

	g_clear_pointer(&self->animation, lf_mw_animation_unref);
	if (animation != NULL)
		self->animation = lf_mw_animation_ref(animation);
	motion = self->motion;
	self->one_shot = FALSE;
	g_clear_pointer(&self->group, g_free);
	lf_mw_actor_play(self, motion);
}

void
lf_mw_actor_advance(
	LfMwActor *self,
	gfloat     delta
){
	gfloat length;

	g_return_if_fail(LF_IS_MW_ACTOR(self));

	if (delta <= 0.0f)
		return;
	self->clock += delta;
	self->effect_time = MAX(0.0f, self->effect_time - delta);
	/* gaps G8: the effect's particles fly on */
	if (self->effect_particles != NULL) {
		guint k;

		for (k = 0; k < self->effect_particles->len; k++)
			lf_mw_particles_advance((LfMwParticles *)g_ptr_array_index(self->effect_particles, k), delta);
	}
	if (self->effect_time <= 0.0f && self->effect->len > 0)
		g_ptr_array_set_size(self->effect, 0);
	if (self->effect_time <= 0.0f && self->effect_particles != NULL) {
		g_clear_pointer(&self->effect_particles, g_ptr_array_unref);
		g_clear_pointer(&self->effect_mesh, lf_mw_mesh_unref);
	}
	if (self->group == NULL)
		return;
	self->time += delta;
	length = self->stop - self->start;
	if (self->time <= self->stop)
		return;
	if (self->one_shot) {
		/* the attack or cast is over: back to what the body was doing */
		self->one_shot = FALSE;
		g_clear_pointer(&self->group, g_free);
		lf_mw_actor_play(self, self->return_motion);
		return;
	}
	if (self->loop && length > 0.0f)
		self->time = self->start + fmodf(self->time - self->start, length);
	else
		self->time = self->stop;
}

void
lf_mw_actor_set_pose_phase(
	LfMwActor *self,
	gfloat     phase
){
	g_return_if_fail(LF_IS_MW_ACTOR(self));
	self->phase = CLAMP(phase, 0.0f, 1.0f);
}

/* --- posing --- */

static void
pose_part(
	LfMwActor    *self,
	Part         *part,
	const gfloat *rigid_matrix
){
	gfloat stack_world[16 * 8];
	g_autofree gfloat *heap_world = NULL;
	g_autofree gfloat *heap_palette = NULL;
	gfloat stack_palette[16 * 8];
	gfloat *world;
	gfloat *palette;
	guint b;

	if (!part->skinned) {
		const gfloat *m = rigid_matrix;

		if (m == NULL && part->attach >= 0)
			m = lf_mw_skeleton_get_world(self->skeleton, (guint)part->attach);
		if (m != NULL)
			lrg_skinned_mesh_set_palette(part->mesh, m);
		return;
	}
	if (part->n_bones <= 8) {
		world = stack_world;
		palette = stack_palette;
	} else {
		heap_world = g_new(gfloat, 16 * part->n_bones);
		heap_palette = g_new(gfloat, 16 * part->n_bones);
		world = heap_world;
		palette = heap_palette;
	}
	for (b = 0; b < part->n_bones; b++) {
		const gfloat *m = part->bones[b] >= 0
		                  ? lf_mw_skeleton_get_world(self->skeleton, (guint)part->bones[b]) : NULL;

		if (m != NULL)
			memcpy(world + 16 * b, m, 16 * sizeof(gfloat));
		else {
			memset(world + 16 * b, 0, 16 * sizeof(gfloat));
			world[16 * b + 0] = world[16 * b + 5] = world[16 * b + 10] = world[16 * b + 15] = 1.0f;
		}
	}
	lrg_skinned_mesh_compute_palette(part->mesh, world, palette);
	lrg_skinned_mesh_set_palette(part->mesh, palette);
}

void
lf_mw_actor_update_pose(LfMwActor *self)
{
	gfloat weapon[16];
	gboolean have_weapon;
	gint hand;
	guint i;

	g_return_if_fail(LF_IS_MW_ACTOR(self));

	lf_mw_skeleton_reset(self->skeleton);
	if (self->animation != NULL && self->group != NULL)
		lf_mw_skeleton_apply_animation(self->skeleton, self->animation, self->time, 1.0f, TRUE);
	lf_mw_skeleton_update(self->skeleton);
	if (lf_mw_motion_has_pose(self->motion))
		lf_mw_motion_apply_pose(self->skeleton, self->motion, self->phase);

	for (i = 0; i < self->parts->len; i++)
		pose_part(self, (Part *)g_ptr_array_index(self->parts, i), NULL);
	have_weapon = lf_mw_actor_get_weapon_matrix(self, weapon);
	for (i = 0; have_weapon && i < self->weapon->len; i++)
		pose_part(self, (Part *)g_ptr_array_index(self->weapon, i), weapon);
	hand = lf_mw_skeleton_find_node(self->skeleton, RIGHT_HAND_BONE);
	for (i = 0; hand >= 0 && i < self->effect->len; i++)
		pose_part(self, (Part *)g_ptr_array_index(self->effect, i),
		          lf_mw_skeleton_get_world(self->skeleton, (guint)hand));
}

gboolean
lf_mw_actor_get_bounds(
	LfMwActor *self,
	gfloat    *out_min,
	gfloat    *out_max
){
	gboolean any;
	guint i;
	guint a;

	g_return_val_if_fail(LF_IS_MW_ACTOR(self), FALSE);
	g_return_val_if_fail(out_min != NULL && out_max != NULL, FALSE);

	any = FALSE;
	for (i = 0; i < self->parts->len; i++) {
		Part *part = (Part *)g_ptr_array_index(self->parts, i);
		gfloat lo[3];
		gfloat hi[3];

		if (!lrg_skinned_mesh_get_skinned_bounds(part->mesh, lo, hi))
			continue;
		for (a = 0; a < 3; a++) {
			out_min[a] = any ? MIN(out_min[a], lo[a]) : lo[a];
			out_max[a] = any ? MAX(out_max[a], hi[a]) : hi[a];
		}
		any = TRUE;
	}
	return any;
}

/* --- drawing --- */

/*
 * reshape_part:
 * gaps G8: a rigid part whose UVs scroll or whose vertices morph takes its
 * geometry again from its source with the controllers' state at @t.
 */
static void
reshape_part(
	Part                 *part,
	const LfMwShapeState *state,
	gfloat                t
){
	g_autofree gfloat *positions = NULL;
	g_autofree gfloat *normals = NULL;
	g_autofree gfloat *uvs = NULL;
	g_autofree guint8 *bone_indices = NULL;
	g_autofree gfloat *weights = NULL;
	g_autofree guint32 *tris = NULL;
	const gfloat *src_positions;
	const gfloat *src_uvs;
	const gfloat *src_normals;
	const guint32 *indices;
	guint n_vertices;
	guint n_indices;
	guint v;
	gboolean morphed;

	src_positions = lf_mw_mesh_get_submesh_positions(part->source, part->submesh, &n_vertices);
	indices = lf_mw_mesh_get_submesh_indices(part->source, part->submesh, &n_indices);
	if (src_positions == NULL || indices == NULL || n_vertices == 0)
		return;
	positions = g_memdup2(src_positions, (gsize)3 * n_vertices * sizeof(gfloat));
	morphed = lf_mw_shape_controls_get_morph_vertices(part->controls) == n_vertices &&
	          lf_mw_shape_controls_morph(part->controls, t, positions);
	/* nothing moves the geometry: leave the upload alone */
	if (!state->has_uv && !morphed)
		return;

	/* the controllers' UVs: tiling then offset */
	src_uvs = lf_mw_mesh_get_submesh_uvs(part->source, part->submesh);
	if (src_uvs != NULL) {
		uvs = g_new(gfloat, (gsize)2 * n_vertices);
		for (v = 0; v < n_vertices; v++) {
			uvs[2 * v] = src_uvs[2 * v] * state->uv_scale[0] + state->uv_offset[0];
			uvs[2 * v + 1] = src_uvs[2 * v + 1] * state->uv_scale[1] + state->uv_offset[1];
		}
	}

	/* a left-side part is mirrored as build_rigid() mirrored it */
	src_normals = lf_mw_mesh_get_submesh_normals(part->source, part->submesh);
	normals = src_normals != NULL ? g_memdup2(src_normals, (gsize)3 * n_vertices * sizeof(gfloat)) : NULL;
	tris = g_memdup2(indices, (gsize)n_indices * sizeof(guint32));
	if (part->mirrored) {
		guint k;

		for (v = 0; v < n_vertices; v++) {
			positions[3 * v] = -positions[3 * v];
			if (normals != NULL)
				normals[3 * v] = -normals[3 * v];
		}
		for (k = 0; k + 2 < n_indices; k += 3) {
			guint32 swap = tris[k + 1];

			tris[k + 1] = tris[k + 2];
			tris[k + 2] = swap;
		}
	}
	bone_indices = g_new0(guint8, (gsize)4 * n_vertices);
	weights = g_new0(gfloat, (gsize)4 * n_vertices);
	for (v = 0; v < n_vertices; v++)
		weights[4 * v] = 1.0f;
	if (lrg_skinned_mesh_set_geometry(part->mesh, n_vertices, positions, normals, uvs,
	                                  lf_mw_mesh_get_submesh_colors(part->source, part->submesh),
	                                  bone_indices, weights, n_indices, tris, NULL))
		part->reshaped = TRUE;
}

/*
 * apply_controls:
 * gaps G8: the part's controllers at @t.  FALSE when they hide it now;
 * otherwise its tint carries their alpha and colour (scaled by
 * @base_alpha, the effect's fade) and a rigid part's geometry their UVs
 * and morphs.
 */
static gboolean
apply_controls(
	Part   *part,
	gfloat  t,
	guint8  base_alpha
){
	LfMwShapeState state;
	guint8 rgb[3];
	guint k;

	if (part->controls == NULL)
		return TRUE;
	lf_mw_shape_controls_eval(part->controls, t, &state);
	if (!state.visible)
		return FALSE;
	for (k = 0; k < 3; k++)
		rgb[k] = state.has_color
		         ? (guint8)CLAMP(state.color[k] * (gfloat)base_alpha + 0.5f, 0.0f, 255.0f)
		         : base_alpha;
	lrg_skinned_mesh_set_tint(part->mesh, rgb[0], rgb[1], rgb[2],
	                          (guint8)CLAMP(state.alpha * (gfloat)base_alpha + 0.5f, 0.0f, 255.0f));
	if (!part->skinned)
		reshape_part(part, &state, t);
	return TRUE;
}

/*
 * draw_particles:
 * gaps G8: the effect's live particles as quads facing the camera, each
 * placed by the right hand's matrix (where the effect hangs) and then
 * @transform, sized and coloured by the simulation and blended as its
 * system says; @fade scales their colour and alpha.  Each system's quads
 * are one rigid mesh rebuilt in world space every frame.
 */
static void
draw_particles(
	LfMwActor       *self,
	const GrlMatrix *transform,
	gfloat           fade
){
	static const gfloat corner_u[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
	static const gfloat corner_v[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
	static const gfloat corner_r[4] = { -1.0f, 1.0f, 1.0f, -1.0f };
	static const gfloat corner_up[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
	const gfloat *hand;
	gfloat identity[16];
	GrlMatrix world_frame;
	Matrix view;
	gfloat right[3];
	gfloat up[3];
	gfloat scale;
	gint node;
	guint k;

	node = lf_mw_skeleton_find_node(self->skeleton, RIGHT_HAND_BONE);
	hand = node >= 0 ? lf_mw_skeleton_get_world(self->skeleton, (guint)node) : NULL;
	memset(identity, 0, sizeof identity);
	identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
	memcpy(&world_frame, identity, sizeof world_frame);

	/* the camera's right and up are the view matrix's first two rows */
	view = rlGetMatrixModelview();
	right[0] = view.m0;
	right[1] = view.m4;
	right[2] = view.m8;
	up[0] = view.m1;
	up[1] = view.m5;
	up[2] = view.m9;
	/* the transform's scale (Morrowind units to the engine's) */
	scale = sqrtf(transform->m0 * transform->m0 + transform->m1 * transform->m1 +
	              transform->m2 * transform->m2);

	if (self->particle_meshes == NULL)
		self->particle_meshes = g_ptr_array_new_with_free_func(g_object_unref);
	while (self->particle_meshes->len < self->effect_particles->len) {
		LrgSkinnedMesh *quads = lrg_skinned_mesh_new(1);

		lrg_skinned_mesh_set_palette(quads, identity);
		lrg_skinned_mesh_set_alpha_cutoff(quads, 0.0f);
		g_ptr_array_add(self->particle_meshes, quads);
	}

	for (k = 0; k < self->effect_particles->len; k++) {
		LfMwParticles *run = (LfMwParticles *)g_ptr_array_index(self->effect_particles, k);
		const LfMwParticleSystem *system = lf_mw_mesh_get_particle_system(self->effect_mesh, k);
		LrgSkinnedMesh *quads = (LrgSkinnedMesh *)g_ptr_array_index(self->particle_meshes, k);
		g_autofree gfloat *positions = NULL;
		g_autofree gfloat *uvs = NULL;
		g_autofree guint8 *colors = NULL;
		g_autofree guint8 *bone_indices = NULL;
		g_autofree gfloat *weights = NULL;
		g_autofree guint32 *indices = NULL;
		const LfMwParticle *list;
		guint n;
		guint i;

		list = lf_mw_particles_get(run, &n);
		if (n == 0)
			continue;
		positions = g_new(gfloat, (gsize)12 * n);
		uvs = g_new(gfloat, (gsize)8 * n);
		colors = g_new(guint8, (gsize)16 * n);
		bone_indices = g_new0(guint8, (gsize)16 * n);
		weights = g_new0(gfloat, (gsize)16 * n);
		indices = g_new(guint32, (gsize)6 * n);
		for (i = 0; i < n; i++) {
			const LfMwParticle *p = &list[i];
			gfloat h[3];
			gfloat w[3];
			gfloat half;
			guint8 rgba[4];
			guint c;
			guint q;

			/* root space -> the hand's -> the engine's */
			if (hand != NULL) {
				for (c = 0; c < 3; c++)
					h[c] = hand[c] * p->position[0] + hand[4 + c] * p->position[1] +
					       hand[8 + c] * p->position[2] + hand[12 + c];
			} else {
				memcpy(h, p->position, sizeof h);
			}
			w[0] = transform->m0 * h[0] + transform->m4 * h[1] + transform->m8 * h[2] + transform->m12;
			w[1] = transform->m1 * h[0] + transform->m5 * h[1] + transform->m9 * h[2] + transform->m13;
			w[2] = transform->m2 * h[0] + transform->m6 * h[1] + transform->m10 * h[2] + transform->m14;
			half = 0.5f * p->size * scale;
			for (c = 0; c < 4; c++)
				rgba[c] = (guint8)CLAMP(p->color[c] * fade * 255.0f + 0.5f, 0.0f, 255.0f);

			/* the quad's four corners, two triangles */
			for (q = 0; q < 4; q++) {
				guint vtx = 4 * i + q;

				for (c = 0; c < 3; c++)
					positions[3 * vtx + c] = w[c] + (right[c] * corner_r[q] + up[c] * corner_up[q]) * half;
				uvs[2 * vtx] = corner_u[q];
				uvs[2 * vtx + 1] = corner_v[q];
				memcpy(&colors[4 * vtx], rgba, sizeof rgba);
				weights[4 * vtx] = 1.0f;
			}
			indices[6 * i] = 4 * i;
			indices[6 * i + 1] = 4 * i + 1;
			indices[6 * i + 2] = 4 * i + 2;
			indices[6 * i + 3] = 4 * i;
			indices[6 * i + 4] = 4 * i + 2;
			indices[6 * i + 5] = 4 * i + 3;
		}
		if (!lrg_skinned_mesh_set_geometry(quads, 4 * n, positions, NULL, uvs, colors,
		                                   bone_indices, weights, 6 * n, indices, NULL))
			continue;
		lrg_skinned_mesh_set_texture(quads, load_texture(self->vfs, lf_mw_particle_system_get_texture(system)));
		grl_draw_begin_blend_mode(lf_mw_particle_system_is_additive(system) ? GRL_BLEND_ADDITIVE
		                                                                     : GRL_BLEND_ALPHA);
		rlDrawRenderBatchActive();
		rlDisableDepthMask();
		rlDisableBackfaceCulling();
		lrg_skinned_mesh_draw(quads, &world_frame);
		rlDrawRenderBatchActive();
		rlEnableBackfaceCulling();
		rlEnableDepthMask();
		grl_draw_end_blend_mode();
	}
}

static void
draw_part(
	LfMwActor       *self,
	Part            *part,
	const GrlMatrix *transform
){
	if (!part->textured) {
		part->textured = TRUE;
		lrg_skinned_mesh_set_texture(part->mesh, load_texture(self->vfs, part->texture));
		lrg_skinned_mesh_set_alpha_cutoff(part->mesh, part->alpha_cutoff);
	}
	lrg_skinned_mesh_draw(part->mesh, transform);
}

void
lf_mw_actor_draw(
	LfMwActor       *self,
	const GrlMatrix *transform
){
	gfloat weapon[16];
	guint i;

	g_return_if_fail(LF_IS_MW_ACTOR(self));
	g_return_if_fail(transform != NULL);

	for (i = 0; i < self->parts->len; i++) {
		Part *part = (Part *)g_ptr_array_index(self->parts, i);

		if (apply_controls(part, self->clock, 255))
			draw_part(self, part, transform);
	}
	if (lf_mw_actor_get_weapon_matrix(self, weapon))
		for (i = 0; i < self->weapon->len; i++) {
			Part *part = (Part *)g_ptr_array_index(self->weapon, i);

			if (apply_controls(part, self->clock, 255))
				draw_part(self, part, transform);
		}
	/* gaps G8: the effect's particles, fading as its shapes do */
	if (self->effect_particles != NULL && self->effect_time > 0.0f)
		draw_particles(self, transform,
		               CLAMP(2.0f * self->effect_time / self->effect_length, 0.0f, 1.0f));
	if (self->effect->len > 0 && self->effect_time > 0.0f) {
		guint8 alpha;

		/* additive, fading out over the effect's last half */
		alpha = (guint8)CLAMP(510.0f * self->effect_time / self->effect_length, 0.0f, 255.0f);
		grl_draw_begin_blend_mode(GRL_BLEND_ADDITIVE);
		for (i = 0; i < self->effect->len; i++) {
			Part *part = (Part *)g_ptr_array_index(self->effect, i);

			lrg_skinned_mesh_set_tint(part->mesh, alpha, alpha, alpha, alpha);
			/* gaps G8: the effect's own controllers run from its start */
			if (apply_controls(part, self->effect_length - self->effect_time, alpha))
				draw_part(self, part, transform);
		}
		grl_draw_end_blend_mode();
	}
}

void
lf_mw_actor_release_gpu(LfMwActor *self)
{
	guint i;

	g_return_if_fail(LF_IS_MW_ACTOR(self));

	for (i = 0; i < self->parts->len; i++)
		lrg_skinned_mesh_unload(((Part *)g_ptr_array_index(self->parts, i))->mesh);
	for (i = 0; i < self->weapon->len; i++)
		lrg_skinned_mesh_unload(((Part *)g_ptr_array_index(self->weapon, i))->mesh);
	for (i = 0; i < self->effect->len; i++)
		lrg_skinned_mesh_unload(((Part *)g_ptr_array_index(self->effect, i))->mesh);
	if (self->particle_meshes != NULL)
		for (i = 0; i < self->particle_meshes->len; i++)
			lrg_skinned_mesh_unload((LrgSkinnedMesh *)g_ptr_array_index(self->particle_meshes, i));
}
