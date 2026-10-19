/*
 * lf-mesh-rig.c - a glTF model that moves: skins, clips and morph targets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"
#include "world/lf-mesh-rig-private.h"
#include "world/lf-lighting-private.h"

#include <math.h>
#include <string.h>

LfMeshRig *
lf_mesh_rig_new(
	LrgGltfGeometry *geometry,
	guint            n_materials
){
	LfMeshRig *self;
	guint i;

	g_return_val_if_fail(LRG_IS_GLTF_GEOMETRY(geometry), NULL);

	self = g_new0(LfMeshRig, 1);
	self->ref_count = 1;
	self->geometry = (LrgGltfGeometry *)g_object_ref(geometry);
	self->n_materials = n_materials;
	self->materials = g_new0(LfRigMaterial, n_materials + 1);
	for (i = 0; i <= n_materials; i++)
		memset(self->materials[i].color, 0xff, sizeof(self->materials[i].color));
	/* the first clip plays; a file with morph targets but no clips shows its rest weights */
	self->clip = lrg_gltf_geometry_get_animation_count(geometry) > 0 ? 0 : -1;
	self->duration = self->clip >= 0 ? lrg_gltf_geometry_get_animation_duration(geometry, 0) : 0.0;
	return self;
}

LfMeshRig *
lf_mesh_rig_ref(LfMeshRig *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_mesh_rig_unref(LfMeshRig *self)
{
	guint i;

	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	for (i = 0; i <= self->n_materials; i++) {
		g_clear_object(&self->materials[i].image);
		g_free(self->materials[i].key);
	}
	g_free(self->materials);
	g_clear_object(&self->geometry);
	g_clear_object(&self->batch);
	g_free(self->positions);
	g_free(self->normals);
	g_free(self->texcoords);
	g_free(self);
}

/* the texture a rig material draws with, NULL when it cannot be had */
static GrlTexture *
material_texture(
	LfAssets      *assets,
	LfRigMaterial *m
){
	g_autoptr(GError) error = NULL;
	GrlTexture *texture;

	if (m->df)
		texture = lf_assets_get_texture(assets, m->archive, m->record, 0, FALSE, &error);
	else if (m->image != NULL && m->key != NULL)
		texture = lf_assets_get_image_texture(assets, m->key, m->image, m->cutout, &error);
	else
		return NULL;
	if (texture == NULL)
		g_debug("rig: material %s: %s", m->key != NULL ? m->key : "?",
		        error != NULL ? error->message : "no texture");
	return texture;
}

/*
 * rebuild:
 * Poses the geometry at @time and rebuilds the rig's batch from it: each
 * primitive's posed vertices are put into the sidecar's placement
 * (glTF to engine) and added under the primitive's material.
 */
static gboolean
rebuild(
	LfMeshRig *self,
	LfAssets  *assets,
	gdouble    time
){
	g_autoptr(GError) error = NULL;
	guint primitives;
	guint p;

	if (self->batch == NULL) {
		guint m;

		self->batch = lrg_static_batch_new();
		for (m = 0; m <= self->n_materials; m++) {
			GrlTexture *texture;

			texture = material_texture(assets, &self->materials[m]);
			if (texture != NULL)
				lrg_static_batch_set_material_texture(self->batch, m, texture);
		}
	}
	lrg_gltf_geometry_pose(self->geometry, self->clip, time, TRUE);
	lrg_static_batch_clear(self->batch);
	primitives = lrg_gltf_geometry_get_primitive_count(self->geometry);
	for (p = 0; p < primitives; p++) {
		g_autofree guint32 *indices = NULL;
		const guint32 *source;
		const gfloat *uvs;
		guint n_vertices;
		guint n_indices;
		gint material;
		guint v;
		guint t;

		lrg_gltf_geometry_get_positions(self->geometry, p, &n_vertices);
		source = lrg_gltf_geometry_get_indices(self->geometry, p, &n_indices);
		uvs = lrg_gltf_geometry_get_texcoords(self->geometry, p);
		if (n_vertices == 0 || n_indices < 3)
			continue;
		if ((gsize)n_vertices * 3 > self->scratch) {
			g_free(self->positions);
			g_free(self->normals);
			g_free(self->texcoords);
			self->scratch = (gsize)n_vertices * 3;
			self->positions = g_new(gfloat, self->scratch);
			self->normals = g_new(gfloat, self->scratch);
			self->texcoords = g_new(gfloat, self->scratch);
		}
		if (!lrg_gltf_geometry_get_posed(self->geometry, p, self->positions, self->normals))
			continue;
		for (v = 0; v < n_vertices; v++) {
			gfloat w[3];

			/* glTF to engine: the sidecar's placement */
			memcpy(w, self->positions + v * 3, sizeof(w));
			self->positions[v * 3 + 0] = self->matrix[0] * w[0] + self->matrix[1] * w[1] +
			                             self->matrix[2] * w[2] + self->offset[0];
			self->positions[v * 3 + 1] = self->matrix[3] * w[0] + self->matrix[4] * w[1] +
			                             self->matrix[5] * w[2] + self->offset[1];
			self->positions[v * 3 + 2] = self->matrix[6] * w[0] + self->matrix[7] * w[1] +
			                             self->matrix[8] * w[2] + self->offset[2];
			memcpy(w, self->normals + v * 3, sizeof(w));
			self->normals[v * 3 + 0] = self->normal[0] * w[0] + self->normal[1] * w[1] +
			                           self->normal[2] * w[2];
			self->normals[v * 3 + 1] = self->normal[3] * w[0] + self->normal[4] * w[1] +
			                           self->normal[5] * w[2];
			self->normals[v * 3 + 2] = self->normal[6] * w[0] + self->normal[7] * w[1] +
			                           self->normal[8] * w[2];
			self->texcoords[v * 2 + 0] = uvs != NULL ? uvs[v * 2] : 0.0f;
			self->texcoords[v * 2 + 1] = uvs != NULL ? uvs[v * 2 + 1] : 0.0f;
		}
		/* a mirroring placement turns the winding around */
		indices = g_memdup2(source, (gsize)n_indices * sizeof(guint32));
		if (self->mirrored) {
			for (t = 0; t + 2 < n_indices; t += 3) {
				guint32 swap;

				swap = indices[t + 1];
				indices[t + 1] = indices[t + 2];
				indices[t + 2] = swap;
			}
		}
		material = lrg_gltf_geometry_get_primitive_material(self->geometry, p);
		if (!lrg_static_batch_add_mesh(self->batch, self->positions, self->normals,
		                               self->texcoords,
		                               /* gaps G8: COLOR_0 (NULL: white) */
		                               lrg_gltf_geometry_get_colors(self->geometry, p),
		                               n_vertices, indices, n_indices, NULL,
		                               material >= 0 && (guint)material < self->n_materials ?
		                               (guint)material : self->n_materials, 0, &error)) {
			g_warning("rig: %s", error->message);
			g_clear_error(&error);
		}
	}
	if (!lrg_static_batch_upload(self->batch, &error)) {
		g_warning("rig: upload: %s", error->message);
		return FALSE;
	}
	return TRUE;
}

void
lf_mesh_rig_draw(
	LfMeshRig *self,
	LfAssets  *assets,
	gdouble    time
){
	GrlShader *shader;

	g_return_if_fail(self != NULL);

	/* the pose changes with the clock: one rebuild per clock value, however
	 * many shadow passes and the main pass draw it */
	if (self->batch == NULL || !self->built || time != self->built_time) {
		self->built = rebuild(self, assets, time);
		self->built_time = time;
	}
	if (!self->built)
		return;

	/* lit while a lighting is drawing, as the model batches are */
	shader = lf_lighting_get_draw_shader();
	if (shader != NULL)
		lrg_static_batch_set_shader(self->batch, shader);
	lrg_static_batch_draw(self->batch, LRG_STATIC_BATCH_ALL_LAYERS);
	if (shader != NULL)
		lrg_static_batch_set_shader(self->batch, NULL);
}
