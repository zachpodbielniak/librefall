/*
 * lf-mw-mesh.c - renderable geometry from a Morrowind NIF
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two passes over the scene graph:
 *
 *   1. visit() walks from every root, composing each node's local
 *      transform (rotation * scale, then translation) onto its parent's,
 *      recording the node in the skeleton and the geometry it reaches
 *      together with the properties in effect there (a node's
 *      properties override its ancestors').
 *   2. build_submesh() turns each pending shape into a submesh once all
 *      nodes are known, because a skin may name bones the walk reaches
 *      after the shape.
 *
 * NIF rotations are 3x3 matrices stored row by row and applied to
 * column vectors (v' = R v).  Skinned geometry ignores its shape's
 * transform: its vertices are in skin space and reach root space as
 * the weighted sum of world(bone) * offset(bone) * overall * v.  Body
 * part meshes store their bind pose, where that matrix is the same for
 * every bone; the real-data test checks this row-by-row reading against
 * every one of them (the transposed reading fails most).
 */

#include "librefall.h"
#include "mw/lf-mw-nif-private.h"
#include "mw/lf-mw-pixels-private.h"
#include "mw/lf-mw-effects-private.h"

#include <math.h>
#include <string.h>

#define MAX_DEPTH (256u)

typedef struct {
	gchar  *name;
	gint    parent;
	gint    block;
	gfloat  local[16];
	gfloat  world[16];
} MeshNode;

typedef struct {
	gchar        *name;
	gint          node;
	gchar        *texture;
	LfMwMaterial  material;
	guint         n_vertices;
	gfloat       *positions;
	gfloat       *normals;
	gfloat       *uvs;
	guint8       *colors;
	guint         n_indices;
	guint32      *indices;
	gboolean      skinned;
	guint         n_bones;
	gint         *bones;
	gfloat       *inverse_bind;   /* 16 per bone */
	gfloat       *skin_positions; /* skin space, 3 per vertex */
	gfloat       *skin_normals;
	guint8       *bone_indices;   /* 4 per vertex */
	gfloat       *bone_weights;   /* 4 per vertex */
	LfMwShapeControls *controls;  /* gaps G8: UV, visibility, material, morph; nullable */
} Submesh;

struct _LfMwMesh {
	gint       ref_count;
	GArray    *nodes;      /* MeshNode */
	GPtrArray *submeshes;  /* Submesh */
	guint      n_hidden;
	guint      n_collision;
	guint      n_particles;
	GPtrArray *particle_systems;  /* gaps G8: LfMwParticleSystem */
};

G_DEFINE_BOXED_TYPE(LfMwMesh, lf_mw_mesh, lf_mw_mesh_ref, lf_mw_mesh_unref)

/* --- 4x4 column-major affine helpers --- */

static void
mat_identity(gfloat *m)
{
	memset(m, 0, sizeof(gfloat) * 16);
	m[0] = 1.0f;
	m[5] = 1.0f;
	m[10] = 1.0f;
	m[15] = 1.0f;
}

/* [R * s | t] from a NIF rotation (row by row), translation and scale */
static void
mat_from_nif(
	gfloat       *m,
	const gfloat *rot,
	const gfloat *trans,
	gfloat        scale
){
	guint row;
	guint col;

	mat_identity(m);
	for (row = 0; row < 3; row++) {
		for (col = 0; col < 3; col++)
			m[col * 4 + row] = rot[row * 3 + col] * scale;
	}
	m[12] = trans[0];
	m[13] = trans[1];
	m[14] = trans[2];
}

static void
mat_mul(
	gfloat       *out,
	const gfloat *a,
	const gfloat *b
){
	gfloat r[16];
	guint row;
	guint col;
	guint k;

	for (col = 0; col < 4; col++) {
		for (row = 0; row < 4; row++) {
			gfloat sum = 0.0f;

			for (k = 0; k < 4; k++)
				sum += a[k * 4 + row] * b[col * 4 + k];
			r[col * 4 + row] = sum;
		}
	}
	memcpy(out, r, sizeof r);
}

/* inverse of an affine matrix; FALSE when the 3x3 part is singular */
static gboolean
mat_invert_affine(
	gfloat       *out,
	const gfloat *m
){
	gfloat a = m[0], b = m[4], c = m[8];
	gfloat d = m[1], e = m[5], f = m[9];
	gfloat g = m[2], h = m[6], i = m[10];
	gfloat det;
	gfloat inv[16];

	det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
	if (fabsf(det) < 1e-12f)
		return FALSE;

	mat_identity(inv);
	inv[0] = (e * i - f * h) / det;
	inv[4] = (c * h - b * i) / det;
	inv[8] = (b * f - c * e) / det;
	inv[1] = (f * g - d * i) / det;
	inv[5] = (a * i - c * g) / det;
	inv[9] = (c * d - a * f) / det;
	inv[2] = (d * h - e * g) / det;
	inv[6] = (b * g - a * h) / det;
	inv[10] = (a * e - b * d) / det;
	inv[12] = -(inv[0] * m[12] + inv[4] * m[13] + inv[8] * m[14]);
	inv[13] = -(inv[1] * m[12] + inv[5] * m[13] + inv[9] * m[14]);
	inv[14] = -(inv[2] * m[12] + inv[6] * m[13] + inv[10] * m[14]);
	memcpy(out, inv, sizeof inv);
	return TRUE;
}

static void
mat_point(
	const gfloat *m,
	const gfloat *p,
	gfloat       *out
){
	gfloat x = p[0], y = p[1], z = p[2];

	out[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
	out[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
	out[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
}

/* a normal through the inverse transpose of @inv's 3x3, renormalised */
static void
mat_normal(
	const gfloat *inv,
	const gfloat *n,
	gfloat       *out
){
	gfloat x = n[0], y = n[1], z = n[2];
	gfloat len;

	out[0] = inv[0] * x + inv[1] * y + inv[2] * z;
	out[1] = inv[4] * x + inv[5] * y + inv[6] * z;
	out[2] = inv[8] * x + inv[9] * y + inv[10] * z;
	len = sqrtf(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (len > 1e-12f) {
		out[0] /= len;
		out[1] /= len;
		out[2] /= len;
	}
}

/* --- storage --- */

static void
submesh_free(gpointer data)
{
	Submesh *s;

	s = (Submesh *)data;
	g_free(s->name);
	g_free(s->texture);
	g_free(s->positions);
	g_free(s->normals);
	g_free(s->uvs);
	g_free(s->colors);
	g_free(s->indices);
	g_free(s->bones);
	g_free(s->inverse_bind);
	g_free(s->skin_positions);
	g_free(s->skin_normals);
	g_free(s->bone_indices);
	g_free(s->bone_weights);
	lf_mw_shape_controls_free(s->controls);
	g_free(s);
}

static void
node_clear(gpointer data)
{
	g_free(((MeshNode *)data)->name);
}

LfMwMesh *
lf_mw_mesh_ref(LfMwMesh *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mw_mesh_unref(LfMwMesh *self)
{
	g_return_if_fail(self != NULL);

	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_array_unref(self->nodes);
	g_ptr_array_unref(self->submeshes);
	g_clear_pointer(&self->particle_systems, g_ptr_array_unref);
	g_free(self);
}

/* --- pass 1: the scene graph --- */

/* the property blocks in effect at a point of the walk */
typedef struct {
	gint32 texturing;
	gint32 material;
	gint32 alpha;
	gint32 vertex_color;
	gint32 zbuffer;
	gint32 wireframe;
} Props;

typedef struct {
	gint32  block;
	gint    node;
	gfloat  world[16];
	Props   props;
	gint    vis[8];     /* gaps G8: the nodes above it with a NiVisController */
	guint   n_vis;
} Pending;

typedef struct {
	LfMwNif   *nif;
	LfMwMesh  *mesh;
	gint      *node_of_block;
	gboolean  *on_stack;
	gboolean  *visited;
	GArray    *pending;   /* Pending */
	GArray    *particles; /* Pending: particle geometry (gaps G8) */
	GArray    *vis;       /* gint: the nodes on the walk's path with a NiVisController */
	GError   **error;
} Walk;

static void
apply_properties(
	LfMwNif        *nif,
	const NifBlock *b,
	Props          *props
){
	guint i;

	if (b->properties == NULL)
		return;
	for (i = 0; i < b->properties->len; i++) {
		gint32 ref;
		const NifBlock *p;

		ref = g_array_index(b->properties, gint32, i);
		if (ref < 0)
			continue;
		p = lf_mw_nif_peek_block(nif, (guint)ref);
		switch (p->kind) {
		case NIF_KIND_TEXTURING:
			props->texturing = ref;
			break;
		case NIF_KIND_MATERIAL:
			props->material = ref;
			break;
		case NIF_KIND_ALPHA:
			props->alpha = ref;
			break;
		case NIF_KIND_VERTEX_COLOR:
			props->vertex_color = ref;
			break;
		case NIF_KIND_ZBUFFER:
			props->zbuffer = ref;
			break;
		case NIF_KIND_WIREFRAME:
			props->wireframe = ref;
			break;
		case NIF_KIND_OTHER:
		case NIF_KIND_NODE:
		case NIF_KIND_TRI_SHAPE:
		case NIF_KIND_PARTICLES:
		case NIF_KIND_LINES:
		case NIF_KIND_GEOMETRY_DATA:
		case NIF_KIND_SOURCE_TEXTURE:
		case NIF_KIND_STENCIL:
		case NIF_KIND_PROPERTY:
		case NIF_KIND_SKIN_INSTANCE:
		case NIF_KIND_SKIN_DATA:
		case NIF_KIND_CONTROLLER:
		case NIF_KIND_KEYFRAME_DATA:
		case NIF_KIND_TEXT_KEYS:
		case NIF_KIND_STRING_EXTRA:
		case NIF_KIND_EXTRA:
		case NIF_KIND_SEQUENCE_HELPER:
		case NIF_KIND_DYNAMIC_EFFECT:
		case NIF_KIND_CAMERA:
		case NIF_KIND_DATA:
		default:
			break;
		}
	}
}

static gboolean
visit(
	Walk         *w,
	gint32        block,
	gint          parent_node,
	const gfloat *parent_world,
	Props         props,
	gboolean      hidden,
	gboolean      collision,
	guint         depth
){
	const NifBlock *b;
	gfloat local[16];
	gfloat world[16];

	if (block < 0)
		return TRUE;
	if (depth > MAX_DEPTH) {
		g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: the scene graph is nested more than %u levels deep",
		            lf_mw_nif_get_name(w->nif), MAX_DEPTH);
		return FALSE;
	}
	if (w->on_stack[block]) {
		g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: block %d is its own ancestor", lf_mw_nif_get_name(w->nif), block);
		return FALSE;
	}
	if (w->visited[block])
		return TRUE;
	w->visited[block] = TRUE;

	b = lf_mw_nif_peek_block(w->nif, (guint)block);
	mat_from_nif(local, b->rotation, b->translation, b->scale);
	mat_mul(world, parent_world, local);

	if (b->kind == NIF_KIND_NODE) {
		MeshNode node;
		gint index;
		gboolean pushed;
		guint i;

		node.name = g_strdup(b->name);
		node.parent = parent_node;
		node.block = block;
		memcpy(node.local, local, sizeof local);
		memcpy(node.world, world, sizeof world);
		index = (gint)w->mesh->nodes->len;
		g_array_append_val(w->mesh->nodes, node);
		w->node_of_block[block] = index;

		apply_properties(w->nif, b, &props);
		hidden = hidden || (b->flags & 1) != 0;
		collision = collision || g_strcmp0(b->type_name, "RootCollisionNode") == 0;

		/* gaps G8: a node whose visibility is animated */
		pushed = FALSE;
		if (b->controller >= 0) {
			gint32 c = b->controller;
			guint guard;

			for (guard = 0; c >= 0 && guard < 64; guard++) {
				const NifBlock *cb = lf_mw_nif_peek_block(w->nif, (guint)c);

				if (cb->kind != NIF_KIND_CONTROLLER)
					break;
				if (g_strcmp0(cb->type_name, "NiVisController") == 0) {
					gint node_block = block;

					g_array_append_val(w->vis, node_block);
					pushed = TRUE;
					break;
				}
				c = cb->next_controller;
			}
		}

		w->on_stack[block] = TRUE;
		for (i = 0; b->children != NULL && i < b->children->len; i++) {
			if (!visit(w, g_array_index(b->children, gint32, i), index, world, props,
			           hidden, collision, depth + 1))
				return FALSE;
		}
		w->on_stack[block] = FALSE;
		if (pushed)
			g_array_set_size(w->vis, w->vis->len - 1);
		return TRUE;
	}

	if (b->kind == NIF_KIND_TRI_SHAPE) {
		Pending p;

		if (hidden || (b->flags & 1) != 0) {
			w->mesh->n_hidden++;
			return TRUE;
		}
		if (collision) {
			w->mesh->n_collision++;
			return TRUE;
		}
		p.block = block;
		p.node = parent_node;
		memcpy(p.world, world, sizeof world);
		p.props = props;
		apply_properties(w->nif, b, &p.props);
		p.n_vis = MIN(w->vis->len, (guint)G_N_ELEMENTS(p.vis));
		memcpy(p.vis, w->vis->data, p.n_vis * sizeof(gint));
		g_array_append_val(w->pending, p);
		return TRUE;
	}

	if (b->kind == NIF_KIND_PARTICLES) {
		w->mesh->n_particles++;
		/* gaps G8: kept for its particle system (built after the walk) */
		if (!hidden && (b->flags & 1) == 0) {
			Pending p;

			memset(&p, 0, sizeof p);
			p.block = block;
			p.node = parent_node;
			memcpy(p.world, world, sizeof world);
			p.props = props;
			apply_properties(w->nif, b, &p.props);
			g_array_append_val(w->particles, p);
		}
	}
	return TRUE;
}

/* --- pass 2: submeshes --- */

static void
fill_material(
	LfMwNif        *nif,
	const Props    *props,
	const NifGeomData *geom,
	Submesh        *s
){
	LfMwMaterial *m;

	m = &s->material;
	memset(m, 0, sizeof *m);
	m->diffuse[0] = m->diffuse[1] = m->diffuse[2] = m->diffuse[3] = 1.0f;
	m->ambient[0] = m->ambient[1] = m->ambient[2] = 1.0f;
	m->depth_test = TRUE;
	m->depth_write = TRUE;
	m->clamp_mode = 3;
	m->filter_mode = 2;

	if (props->material >= 0) {
		const NifBlock *p = lf_mw_nif_peek_block(nif, (guint)props->material);

		memcpy(m->diffuse, p->diffuse, sizeof(gfloat) * 3);
		m->diffuse[3] = p->alpha;
		memcpy(m->ambient, p->ambient, sizeof(gfloat) * 3);
		memcpy(m->specular, p->specular, sizeof(gfloat) * 3);
		memcpy(m->emissive, p->emissive, sizeof(gfloat) * 3);
		m->glossiness = p->glossiness;
	}
	if (props->alpha >= 0) {
		const NifBlock *p = lf_mw_nif_peek_block(nif, (guint)props->alpha);

		m->alpha_blend = (p->flags & 0x1) != 0;
		m->src_blend = (p->flags >> 1) & 0xf;
		m->dst_blend = (p->flags >> 5) & 0xf;
		m->alpha_test = (p->flags & 0x200) != 0;
		m->alpha_test_function = (p->flags >> 10) & 0x7;
		m->alpha_threshold = p->threshold;
	}
	/* without a NiVertexColorProperty colours feed ambient and diffuse;
	 * vertex mode 0 ignores them */
	m->vertex_colors = geom->colors != NULL;
	if (props->vertex_color >= 0 &&
	    lf_mw_nif_peek_block(nif, (guint)props->vertex_color)->apply_mode == 0)
		m->vertex_colors = FALSE;
	if (props->zbuffer >= 0) {
		const NifBlock *p = lf_mw_nif_peek_block(nif, (guint)props->zbuffer);

		m->depth_test = (p->flags & 0x1) != 0;
		m->depth_write = (p->flags & 0x2) != 0;
	}
	if (props->wireframe >= 0)
		m->wireframe = (lf_mw_nif_peek_block(nif, (guint)props->wireframe)->flags & 1) != 0;

	if (props->texturing >= 0) {
		const NifBlock *t = lf_mw_nif_peek_block(nif, (guint)props->texturing);
		const NifTexDesc *base = &t->textures[NIF_TEX_BASE];

		if (base->present && base->source >= 0) {
			const NifBlock *src = lf_mw_nif_peek_block(nif, (guint)base->source);

			if (src->kind == NIF_KIND_SOURCE_TEXTURE && src->external &&
			    src->file_name != NULL && src->file_name[0] != '\0') {
				s->texture = g_strdup(src->file_name);
			} else if (src->kind == NIF_KIND_SOURCE_TEXTURE && !src->external && src->pixel_data >= 0) {
				/* gaps G8: pixels in the file itself, decoded and named for the loaders */
				g_autoptr(GError) pixel_error = NULL;
				g_autoptr(GrlImage) embedded = NULL;
				const NifBlock *px = lf_mw_nif_peek_block(nif, (guint)src->pixel_data);
				LfMwPixelData content;

				content.format = px->px_format;
				content.width = px->px_width;
				content.height = px->px_height;
				content.bpp = px->px_bpp;
				memcpy(content.masks, px->px_masks, sizeof(content.masks));
				content.data = px->px_data;
				content.palette = px->px_palette >= 0 ?
				                  lf_mw_nif_peek_block(nif, (guint)px->px_palette)->palette_data : NULL;
				embedded = lf_mw_pixels_decode(&content, &pixel_error);
				if (embedded != NULL)
					s->texture = lf_mw_embedded_register(embedded);
				else
					g_debug("Morrowind: embedded texture skipped: %s", pixel_error->message);
			}
			m->clamp_mode = base->clamp_mode;
			m->filter_mode = base->filter_mode;
		}
	}
}

/* keeps the four strongest influences of each vertex */
static void
add_influence(
	Submesh *s,
	guint    vertex,
	guint    bone,
	gfloat   weight
){
	guint8 *idx;
	gfloat *wt;
	guint weakest;
	guint k;

	idx = s->bone_indices + vertex * LF_MW_MESH_MAX_INFLUENCES;
	wt = s->bone_weights + vertex * LF_MW_MESH_MAX_INFLUENCES;
	weakest = 0;
	for (k = 1; k < LF_MW_MESH_MAX_INFLUENCES; k++) {
		if (wt[k] < wt[weakest])
			weakest = k;
	}
	if (weight > wt[weakest]) {
		wt[weakest] = weight;
		idx[weakest] = (guint8)bone;
	}
}

static gboolean
build_skin(
	Walk              *w,
	const NifBlock    *shape,
	const NifGeomData *g,
	Submesh           *s
){
	const NifBlock *instance;
	const NifSkinData *data;
	gfloat overall[16];
	guint i;
	guint v;

	instance = lf_mw_nif_peek_block(w->nif, (guint)shape->skin);
	if (instance->skin_data < 0 || instance->bones == NULL)
		return TRUE;
	data = lf_mw_nif_peek_block(w->nif, (guint)instance->skin_data)->skin_info;
	if (data == NULL || data->n_bones != instance->bones->len) {
		g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "%s: shape \"%s\" names %u bones but its skin data has %u",
		            lf_mw_nif_get_name(w->nif), shape->name != NULL ? shape->name : "",
		            instance->bones->len, data != NULL ? data->n_bones : 0);
		return FALSE;
	}
	if (data->n_bones > 255) {
		g_set_error(w->error, LF_ERROR, LF_ERROR_UNSUPPORTED,
		            "%s: %u bones on one shape (at most 255)", lf_mw_nif_get_name(w->nif),
		            data->n_bones);
		return FALSE;
	}
	s->skinned = TRUE;
	s->n_bones = data->n_bones;
	s->bones = g_new0(gint, MAX(s->n_bones, 1u));
	s->inverse_bind = g_new0(gfloat, (gsize)MAX(s->n_bones, 1u) * 16);
	s->bone_indices = g_new0(guint8, (gsize)s->n_vertices * LF_MW_MESH_MAX_INFLUENCES);
	s->bone_weights = g_new0(gfloat, (gsize)s->n_vertices * LF_MW_MESH_MAX_INFLUENCES);
	mat_from_nif(overall, data->rotation, data->translation, data->scale);

	for (i = 0; i < data->n_bones; i++) {
		gint32 bone_block;
		const NifBoneData *bone;
		gfloat offset[16];
		guint k;

		bone_block = g_array_index(instance->bones, gint32, i);
		if (bone_block < 0 || w->node_of_block[bone_block] < 0) {
			g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: bone %u of \"%s\" is not a node of the scene",
			            lf_mw_nif_get_name(w->nif), i, shape->name != NULL ? shape->name : "");
			return FALSE;
		}
		s->bones[i] = w->node_of_block[bone_block];

		/* skin space -> bone space */
		bone = &data->bones[i];
		mat_from_nif(offset, bone->rotation, bone->translation, bone->scale);
		mat_mul(s->inverse_bind + (gsize)i * 16, offset, overall);

		for (k = 0; k < bone->n_weights; k++) {
			if (bone->vertices[k] >= s->n_vertices) {
				g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "%s: bone %u weighs vertex %u of %u", lf_mw_nif_get_name(w->nif),
				            i, bone->vertices[k], s->n_vertices);
				return FALSE;
			}
			if (bone->weights[k] > 0.0f)
				add_influence(s, bone->vertices[k], i, bone->weights[k]);
		}
	}

	/* renormalise; a vertex no bone weighs follows the first bone */
	for (v = 0; v < s->n_vertices; v++) {
		gfloat *wt = s->bone_weights + (gsize)v * LF_MW_MESH_MAX_INFLUENCES;
		gfloat sum = wt[0] + wt[1] + wt[2] + wt[3];
		guint k;

		if (sum <= 0.0f) {
			wt[0] = 1.0f;
			continue;
		}
		for (k = 0; k < LF_MW_MESH_MAX_INFLUENCES; k++)
			wt[k] /= sum;
	}

	/* the skin-space vertices, and the pose the file's skeleton gives
	 * them: sum of weight * world(bone) * inverse_bind(bone) * v */
	s->skin_positions = g_memdup2(g->vertices, sizeof(gfloat) * 3 * s->n_vertices);
	if (g->normals != NULL)
		s->skin_normals = g_memdup2(g->normals, sizeof(gfloat) * 3 * s->n_vertices);
	{
		g_autofree gfloat *skinning = g_new(gfloat, (gsize)MAX(s->n_bones, 1u) * 16);

		for (i = 0; i < s->n_bones; i++)
			mat_mul(skinning + (gsize)i * 16,
			        g_array_index(w->mesh->nodes, MeshNode, s->bones[i]).world,
			        s->inverse_bind + (gsize)i * 16);
		for (v = 0; v < s->n_vertices; v++) {
			const guint8 *idx = s->bone_indices + (gsize)v * LF_MW_MESH_MAX_INFLUENCES;
			const gfloat *wt = s->bone_weights + (gsize)v * LF_MW_MESH_MAX_INFLUENCES;
			gfloat *out = s->positions + (gsize)v * 3;
			gfloat *nout = s->normals != NULL ? s->normals + (gsize)v * 3 : NULL;
			guint k;

			out[0] = out[1] = out[2] = 0.0f;
			if (nout != NULL)
				nout[0] = nout[1] = nout[2] = 0.0f;
			for (k = 0; k < LF_MW_MESH_MAX_INFLUENCES; k++) {
				const gfloat *m = skinning + (gsize)idx[k] * 16;
				gfloat p[3];

				if (wt[k] <= 0.0f)
					continue;
				mat_point(m, g->vertices + (gsize)v * 3, p);
				out[0] += wt[k] * p[0];
				out[1] += wt[k] * p[1];
				out[2] += wt[k] * p[2];
				if (nout != NULL) {
					const gfloat *n = g->normals + (gsize)v * 3;

					nout[0] += wt[k] * (m[0] * n[0] + m[4] * n[1] + m[8] * n[2]);
					nout[1] += wt[k] * (m[1] * n[0] + m[5] * n[1] + m[9] * n[2]);
					nout[2] += wt[k] * (m[2] * n[0] + m[6] * n[1] + m[10] * n[2]);
				}
			}
			if (nout != NULL) {
				gfloat len = sqrtf(nout[0] * nout[0] + nout[1] * nout[1] + nout[2] * nout[2]);

				if (len > 1e-12f) {
					nout[0] /= len;
					nout[1] /= len;
					nout[2] /= len;
				}
			}
		}
	}
	return TRUE;
}

static gboolean
build_submesh(
	Walk          *w,
	const Pending *p
){
	const NifBlock *shape;
	const NifGeomData *g;
	Submesh *s;
	gfloat placement[16];
	gfloat inv_world[16];
	guint uv_set;
	guint v;
	guint t;

	shape = lf_mw_nif_peek_block(w->nif, (guint)p->block);
	if (shape->data < 0)
		return TRUE;
	g = lf_mw_nif_peek_block(w->nif, (guint)shape->data)->geom;
	if (g == NULL || g->vertices == NULL || g->n_vertices == 0 || g->n_triangles == 0)
		return TRUE;

	for (t = 0; t < g->n_triangles * 3; t++) {
		if (g->triangles[t] >= g->n_vertices) {
			g_set_error(w->error, LF_ERROR, LF_ERROR_INVALID_DATA,
			            "%s: shape \"%s\" uses vertex %u of %u", lf_mw_nif_get_name(w->nif),
			            shape->name != NULL ? shape->name : "", g->triangles[t], g->n_vertices);
			return FALSE;
		}
	}

	s = g_new0(Submesh, 1);
	g_ptr_array_add(w->mesh->submeshes, s);
	s->name = g_strdup(shape->name);
	s->node = p->node;
	s->n_vertices = g->n_vertices;
	fill_material(w->nif, &p->props, g, s);

	/* rigid shapes sit where the scene graph puts them; skinned shapes
	 * are posed by build_skin() below */
	memcpy(placement, p->world, sizeof placement);

	/* positions and normals into root space */
	s->positions = g_new(gfloat, (gsize)s->n_vertices * 3);
	for (v = 0; v < s->n_vertices; v++)
		mat_point(placement, g->vertices + (gsize)v * 3, s->positions + (gsize)v * 3);
	if (g->normals != NULL && mat_invert_affine(inv_world, placement)) {
		s->normals = g_new(gfloat, (gsize)s->n_vertices * 3);
		for (v = 0; v < s->n_vertices; v++)
			mat_normal(inv_world, g->normals + (gsize)v * 3, s->normals + (gsize)v * 3);
	}

	/* the UV set the base texture samples */
	if (g->n_uv_sets > 0) {
		uv_set = 0;
		if (p->props.texturing >= 0) {
			const NifBlock *tex = lf_mw_nif_peek_block(w->nif, (guint)p->props.texturing);

			if (tex->textures[NIF_TEX_BASE].present &&
			    tex->textures[NIF_TEX_BASE].uv_set < g->n_uv_sets)
				uv_set = tex->textures[NIF_TEX_BASE].uv_set;
		}
		s->uvs = g_memdup2(g->uvs + (gsize)uv_set * s->n_vertices * 2,
		                   sizeof(gfloat) * s->n_vertices * 2);
	}

	if (g->colors != NULL) {
		s->colors = g_new(guint8, (gsize)s->n_vertices * 4);
		for (v = 0; v < s->n_vertices * 4; v++)
			s->colors[v] = (guint8)CLAMP(g->colors[v] * 255.0f + 0.5f, 0.0f, 255.0f);
	}

	s->n_indices = g->n_triangles * 3;
	s->indices = g_new(guint32, s->n_indices);
	for (t = 0; t < s->n_indices; t++)
		s->indices[t] = g->triangles[t];

	/* gaps G8: what moves it without a skeleton */
	s->controls = lf_mw_shape_controls_new(w->nif, p->block, p->props.material, p->vis, p->n_vis,
	                                       p->world);

	if (shape->skin >= 0)
		return build_skin(w, shape, g, s);
	return TRUE;
}

/*
 * build_particles:
 * gaps G8: the particle system of a pending particle geometry block: its
 * texture and blending from the properties in effect, its emitter node's
 * placement (a node of the walk).
 */
static void
build_particles(
	Walk          *w,
	const Pending *p
){
	Submesh probe;
	NifGeomData empty;
	const NifBlock *b;
	const NifBlock *controller;
	const gfloat *emitter_world;
	LfMwParticleSystem *system;
	gint32 c;
	guint guard;

	memset(&probe, 0, sizeof probe);
	memset(&empty, 0, sizeof empty);
	fill_material(w->nif, &p->props, &empty, &probe);
	b = lf_mw_nif_peek_block(w->nif, (guint)p->block);
	emitter_world = NULL;
	controller = NULL;
	for (c = b->controller, guard = 0; c >= 0 && guard < 64; guard++) {
		const NifBlock *cb = lf_mw_nif_peek_block(w->nif, (guint)c);

		if (cb->kind != NIF_KIND_CONTROLLER)
			break;
		if (cb->emitter != NULL) {
			controller = cb;
			break;
		}
		c = cb->next_controller;
	}
	if (controller != NULL && controller->emitter->emitter >= 0 &&
	    w->node_of_block[controller->emitter->emitter] >= 0)
		emitter_world = g_array_index(w->mesh->nodes, MeshNode,
		                              w->node_of_block[controller->emitter->emitter]).world;
	/* additive unless the alpha property says ordinary blending */
	system = lf_mw_particle_system_new(w->nif, p->block, p->world, emitter_world, probe.texture,
	                                   !probe.material.alpha_blend ||
	                                   probe.material.dst_blend == 0);
	g_free(probe.texture);
	if (system == NULL)
		return;
	if (w->mesh->particle_systems == NULL)
		w->mesh->particle_systems = g_ptr_array_new_with_free_func(
			(GDestroyNotify)lf_mw_particle_system_free);
	g_ptr_array_add(w->mesh->particle_systems, system);
}

LfMwMesh *
lf_mw_mesh_new_from_nif(
	LfMwNif  *nif,
	GError  **error
){
	g_autoptr(LfMwMesh) mesh = NULL;
	g_autofree gint *node_of_block = NULL;
	g_autofree gboolean *on_stack = NULL;
	g_autofree gboolean *visited = NULL;
	g_autoptr(GArray) pending = NULL;
	g_autoptr(GArray) particles = NULL;
	g_autoptr(GArray) vis = NULL;
	Walk w;
	gfloat identity[16];
	Props props;
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_MW_NIF(nif), NULL);

	mesh = g_new0(LfMwMesh, 1);
	mesh->ref_count = 1;
	mesh->nodes = g_array_new(FALSE, TRUE, sizeof(MeshNode));
	g_array_set_clear_func(mesh->nodes, node_clear);
	mesh->submeshes = g_ptr_array_new_with_free_func(submesh_free);

	n = lf_mw_nif_get_block_count(nif);
	node_of_block = g_new(gint, MAX(n, 1u));
	for (i = 0; i < n; i++)
		node_of_block[i] = -1;
	on_stack = g_new0(gboolean, MAX(n, 1u));
	visited = g_new0(gboolean, MAX(n, 1u));
	pending = g_array_new(FALSE, FALSE, sizeof(Pending));
	particles = g_array_new(FALSE, FALSE, sizeof(Pending));
	vis = g_array_new(FALSE, FALSE, sizeof(gint));

	w.nif = nif;
	w.particles = particles;
	w.vis = vis;
	w.mesh = mesh;
	w.node_of_block = node_of_block;
	w.on_stack = on_stack;
	w.visited = visited;
	w.pending = pending;
	w.error = error;

	mat_identity(identity);
	props.texturing = -1;
	props.material = -1;
	props.alpha = -1;
	props.vertex_color = -1;
	props.zbuffer = -1;
	props.wireframe = -1;

	for (i = 0; i < lf_mw_nif_get_root_count(nif); i++) {
		if (!visit(&w, lf_mw_nif_get_root(nif, i), -1, identity, props, FALSE, FALSE, 0))
			return NULL;
	}
	for (i = 0; i < pending->len; i++) {
		if (!build_submesh(&w, &g_array_index(pending, Pending, i)))
			return NULL;
	}
	for (i = 0; i < particles->len; i++)
		build_particles(&w, &g_array_index(particles, Pending, i));
	return g_steal_pointer(&mesh);
}

/* --- accessors --- */

static Submesh *
submesh_at(
	LfMwMesh *self,
	guint     index
){
	if (index >= self->submeshes->len)
		return NULL;
	return (Submesh *)g_ptr_array_index(self->submeshes, index);
}

guint
lf_mw_mesh_get_submesh_count(LfMwMesh *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->submeshes->len;
}

guint
lf_mw_mesh_get_vertex_count(LfMwMesh *self)
{
	guint total;
	guint i;

	g_return_val_if_fail(self != NULL, 0);

	total = 0;
	for (i = 0; i < self->submeshes->len; i++)
		total += submesh_at(self, i)->n_vertices;
	return total;
}

guint
lf_mw_mesh_get_triangle_count(LfMwMesh *self)
{
	guint total;
	guint i;

	g_return_val_if_fail(self != NULL, 0);

	total = 0;
	for (i = 0; i < self->submeshes->len; i++)
		total += submesh_at(self, i)->n_indices / 3;
	return total;
}

void
lf_mw_mesh_get_skipped_counts(
	LfMwMesh *self,
	guint    *out_hidden,
	guint    *out_collision,
	guint    *out_particles
){
	g_return_if_fail(self != NULL);

	if (out_hidden != NULL)
		*out_hidden = self->n_hidden;
	if (out_collision != NULL)
		*out_collision = self->n_collision;
	if (out_particles != NULL)
		*out_particles = self->n_particles;
}

gboolean
lf_mw_mesh_get_bounds(
	LfMwMesh *self,
	gfloat   *out_min,
	gfloat   *out_max
){
	gboolean any;
	guint i;
	guint v;
	guint k;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(out_min != NULL && out_max != NULL, FALSE);

	any = FALSE;
	for (k = 0; k < 3; k++) {
		out_min[k] = 0.0f;
		out_max[k] = 0.0f;
	}
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *s = submesh_at(self, i);

		for (v = 0; v < s->n_vertices; v++) {
			const gfloat *p = s->positions + (gsize)v * 3;

			for (k = 0; k < 3; k++) {
				if (!any || p[k] < out_min[k])
					out_min[k] = p[k];
				if (!any || p[k] > out_max[k])
					out_max[k] = p[k];
			}
			any = TRUE;
		}
	}
	return any;
}

const gchar *
lf_mw_mesh_get_submesh_name(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->name : NULL;
}

const gchar *
lf_mw_mesh_get_submesh_texture(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->texture : NULL;
}

gboolean
lf_mw_mesh_get_submesh_material(
	LfMwMesh     *self,
	guint         index,
	LfMwMaterial *out_material
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(out_material != NULL, FALSE);

	s = submesh_at(self, index);
	if (s == NULL)
		return FALSE;
	*out_material = s->material;
	return TRUE;
}

gint
lf_mw_mesh_get_submesh_node(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, -1);
	s = submesh_at(self, index);
	return s != NULL ? s->node : -1;
}

const gfloat *
lf_mw_mesh_get_submesh_positions(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_vertices
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(out_n_vertices != NULL, NULL);

	s = submesh_at(self, index);
	*out_n_vertices = s != NULL ? s->n_vertices : 0;
	return s != NULL ? s->positions : NULL;
}

const gfloat *
lf_mw_mesh_get_submesh_normals(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->normals : NULL;
}

const gfloat *
lf_mw_mesh_get_submesh_uvs(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->uvs : NULL;
}

const guint8 *
lf_mw_mesh_get_submesh_colors(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->colors : NULL;
}

const guint32 *
lf_mw_mesh_get_submesh_indices(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_indices
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(out_n_indices != NULL, NULL);

	s = submesh_at(self, index);
	*out_n_indices = s != NULL ? s->n_indices : 0;
	return s != NULL ? s->indices : NULL;
}

gboolean
lf_mw_mesh_is_submesh_skinned(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, FALSE);
	s = submesh_at(self, index);
	return s != NULL && s->skinned;
}

const gint *
lf_mw_mesh_get_submesh_bones(
	LfMwMesh *self,
	guint     index,
	guint    *out_n_bones
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	g_return_val_if_fail(out_n_bones != NULL, NULL);

	s = submesh_at(self, index);
	*out_n_bones = (s != NULL && s->skinned) ? s->n_bones : 0;
	return (s != NULL && s->skinned) ? s->bones : NULL;
}

const gfloat *
lf_mw_mesh_get_submesh_inverse_bind(
	LfMwMesh *self,
	guint     index,
	guint     bone
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	if (s == NULL || !s->skinned || bone >= s->n_bones)
		return NULL;
	return s->inverse_bind + (gsize)bone * 16;
}

const gfloat *
lf_mw_mesh_get_submesh_skin_positions(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return (s != NULL && s->skinned) ? s->skin_positions : NULL;
}

const gfloat *
lf_mw_mesh_get_submesh_skin_normals(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return (s != NULL && s->skinned) ? s->skin_normals : NULL;
}

const gfloat *
lf_mw_mesh_get_submesh_weights(
	LfMwMesh      *self,
	guint          index,
	const guint8 **out_bone_indices
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);

	s = submesh_at(self, index);
	if (out_bone_indices != NULL)
		*out_bone_indices = (s != NULL && s->skinned) ? s->bone_indices : NULL;
	return (s != NULL && s->skinned) ? s->bone_weights : NULL;
}

guint
lf_mw_mesh_get_node_count(LfMwMesh *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->nodes->len;
}

static MeshNode *
node_at(
	LfMwMesh *self,
	guint     node
){
	if (node >= self->nodes->len)
		return NULL;
	return &g_array_index(self->nodes, MeshNode, node);
}

const gchar *
lf_mw_mesh_get_node_name(
	LfMwMesh *self,
	guint     node
){
	MeshNode *n;

	g_return_val_if_fail(self != NULL, NULL);
	n = node_at(self, node);
	return n != NULL ? n->name : NULL;
}

gint
lf_mw_mesh_get_node_parent(
	LfMwMesh *self,
	guint     node
){
	MeshNode *n;

	g_return_val_if_fail(self != NULL, -1);
	n = node_at(self, node);
	return n != NULL ? n->parent : -1;
}

gint
lf_mw_mesh_find_node(
	LfMwMesh    *self,
	const gchar *name
){
	guint i;

	g_return_val_if_fail(self != NULL, -1);
	g_return_val_if_fail(name != NULL, -1);

	for (i = 0; i < self->nodes->len; i++) {
		const gchar *n = g_array_index(self->nodes, MeshNode, i).name;

		if (n != NULL && g_ascii_strcasecmp(n, name) == 0)
			return (gint)i;
	}
	return -1;
}

const gfloat *
lf_mw_mesh_get_node_local(
	LfMwMesh *self,
	guint     node
){
	MeshNode *n;

	g_return_val_if_fail(self != NULL, NULL);
	n = node_at(self, node);
	return n != NULL ? n->local : NULL;
}

const gfloat *
lf_mw_mesh_get_node_world(
	LfMwMesh *self,
	guint     node
){
	MeshNode *n;

	g_return_val_if_fail(self != NULL, NULL);
	n = node_at(self, node);
	return n != NULL ? n->world : NULL;
}

void
lf_mw_mesh_get_engine_transform(GrlMatrix *out_matrix)
{
	gfloat k;

	g_return_if_fail(out_matrix != NULL);

	/* (x, y, z) Z-up units -> (x, z, -y) Y-up metres */
	k = 1.0f / LF_MW_UNITS_PER_METRE;
	memset(out_matrix, 0, sizeof *out_matrix);
	out_matrix->m0 = k;
	out_matrix->m9 = k;
	out_matrix->m6 = -k;
	out_matrix->m15 = 1.0f;
}

gboolean
lf_mw_mesh_add_to_batch(
	LfMwMesh         *self,
	LrgStaticBatch   *batch,
	const GrlMatrix  *transform,
	guint             material_base,
	guint             layer,
	GError          **error
){
	GrlMatrix engine;
	guint i;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(LRG_IS_STATIC_BATCH(batch), FALSE);

	if (transform == NULL) {
		lf_mw_mesh_get_engine_transform(&engine);
		transform = &engine;
	}
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *s = submesh_at(self, i);

		if (!lrg_static_batch_add_mesh(batch, s->positions, s->normals, s->uvs,
		                               s->material.vertex_colors ? s->colors : NULL,
		                               s->n_vertices, s->indices, s->n_indices, transform,
		                               material_base + i, layer, error))
			return FALSE;
	}
	return TRUE;
}

/* the texture's base name with a .png extension, for the MTL file */
static gchar *
png_name(const gchar *texture)
{
	g_autofree gchar *base = NULL;
	gchar *dot;
	gchar *p;

	base = g_strdup(texture);
	for (p = base; *p != '\0'; p++) {
		if (*p == '\\')
			*p = '/';
	}
	p = strrchr(base, '/');
	p = p != NULL ? p + 1 : base;
	dot = strrchr(p, '.');
	if (dot != NULL)
		*dot = '\0';
	return g_strdup_printf("%s.png", p);
}

gboolean
lf_mw_mesh_write_obj(
	LfMwMesh     *self,
	const gchar  *obj_path,
	const gchar  *mtl_name,
	GError      **error
){
	g_autoptr(GString) obj = NULL;
	g_autoptr(GString) mtl = NULL;
	guint base;
	guint i;
	guint v;

	g_return_val_if_fail(self != NULL, FALSE);
	g_return_val_if_fail(obj_path != NULL, FALSE);

	obj = g_string_new("# Morrowind NIF geometry exported by librefall (Z up, Morrowind units)\n");
	mtl = g_string_new("# materials of the librefall OBJ export\n");
	if (mtl_name != NULL)
		g_string_append_printf(obj, "mtllib %s\n", mtl_name);

	base = 1;
	for (i = 0; i < self->submeshes->len; i++) {
		Submesh *s = submesh_at(self, i);

		g_string_append_printf(obj, "g %s\n", s->name != NULL && s->name[0] != '\0' ? s->name : "shape");
		if (mtl_name != NULL) {
			g_string_append_printf(obj, "usemtl m%u\n", i);
			g_string_append_printf(mtl, "newmtl m%u\nKd %.4f %.4f %.4f\nd %.4f\n", i,
			                       (gdouble)s->material.diffuse[0], (gdouble)s->material.diffuse[1],
			                       (gdouble)s->material.diffuse[2], (gdouble)s->material.diffuse[3]);
			if (s->texture != NULL) {
				g_autofree gchar *png = png_name(s->texture);

				g_string_append_printf(mtl, "map_Kd %s\n", png);
			}
		}
		for (v = 0; v < s->n_vertices; v++) {
			const gfloat *p = s->positions + (gsize)v * 3;

			g_string_append_printf(obj, "v %.5f %.5f %.5f\n", (gdouble)p[0], (gdouble)p[1],
			                       (gdouble)p[2]);
		}
		for (v = 0; s->uvs != NULL && v < s->n_vertices; v++) {
			/* NIF UVs start at the top row, OBJ's at the bottom */
			g_string_append_printf(obj, "vt %.5f %.5f\n", (gdouble)s->uvs[v * 2],
			                       (gdouble)(1.0f - s->uvs[v * 2 + 1]));
		}
		for (v = 0; s->normals != NULL && v < s->n_vertices; v++) {
			const gfloat *n = s->normals + (gsize)v * 3;

			g_string_append_printf(obj, "vn %.5f %.5f %.5f\n", (gdouble)n[0], (gdouble)n[1],
			                       (gdouble)n[2]);
		}
		for (v = 0; v + 2 < s->n_indices; v += 3) {
			guint a = s->indices[v] + base;
			guint b = s->indices[v + 1] + base;
			guint c = s->indices[v + 2] + base;

			if (s->uvs != NULL && s->normals != NULL)
				g_string_append_printf(obj, "f %u/%u/%u %u/%u/%u %u/%u/%u\n", a, a, a, b, b, b, c, c, c);
			else if (s->uvs != NULL)
				g_string_append_printf(obj, "f %u/%u %u/%u %u/%u\n", a, a, b, b, c, c);
			else if (s->normals != NULL)
				g_string_append_printf(obj, "f %u//%u %u//%u %u//%u\n", a, a, b, b, c, c);
			else
				g_string_append_printf(obj, "f %u %u %u\n", a, b, c);
		}
		base += s->n_vertices;
	}

	if (!g_file_set_contents(obj_path, obj->str, (gssize)obj->len, error))
		return FALSE;
	if (mtl_name != NULL) {
		g_autofree gchar *dir = g_path_get_dirname(obj_path);
		g_autofree gchar *mtl_path = g_build_filename(dir, mtl_name, NULL);

		if (!g_file_set_contents(mtl_path, mtl->str, (gssize)mtl->len, error))
			return FALSE;
	}
	return TRUE;
}

/* --- gaps G8: controllers and particle systems --- */

const LfMwShapeControls *
lf_mw_mesh_get_submesh_controls(
	LfMwMesh *self,
	guint     index
){
	Submesh *s;

	g_return_val_if_fail(self != NULL, NULL);
	s = submesh_at(self, index);
	return s != NULL ? s->controls : NULL;
}

guint
lf_mw_mesh_get_particle_system_count(LfMwMesh *self)
{
	g_return_val_if_fail(self != NULL, 0);
	return self->particle_systems != NULL ? self->particle_systems->len : 0;
}

const LfMwParticleSystem *
lf_mw_mesh_get_particle_system(
	LfMwMesh *self,
	guint     index
){
	g_return_val_if_fail(self != NULL, NULL);
	if (self->particle_systems == NULL || index >= self->particle_systems->len)
		return NULL;
	return (const LfMwParticleSystem *)g_ptr_array_index(self->particle_systems, index);
}
