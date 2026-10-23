/*
 * lf-dump-dfmod.c - lf-dump dfmod: Daggerfall Unity .dfmod bundles
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 (U9.2).  Prints a bundle's UnityFS header, its nodes, the ModInfo
 * manifest and every catalogued asset with the override path it is
 * exposed at (or why not); --record N details one asset; --out DIR
 * extracts the exposed assets (textures as PNG, sounds as WAV / MP3,
 * data as is) into DIR at their override paths, so DIR can be used as a
 * loose-file pack.  --record N on a prefab also reads it and lists its
 * mesh parts, materials, colliders and skipped components (the prefabs
 * replace models by id, docs/mods/models.org).  The usage line is in
 * LF_DUMP_COMMANDS (lf-dump.h).
 */

#include "lf-dump.h"
#include "mod/lf-dfmod-private.h"

static void
print_header(LfDfmod *mod)
{
	LfUnityBundle *bundle;
	const gchar * const *deps;
	guint i;

	bundle = lf_dfmod_get_bundle(mod);
	g_print("UnityFS %u, player %s, built with %s, %u block(s) (%s)\n",
	        lf_unity_bundle_get_format_version(bundle),
	        lf_unity_bundle_get_unity_version(bundle),
	        lf_unity_bundle_get_unity_revision(bundle),
	        lf_unity_bundle_get_block_count(bundle),
	        lf_unity_bundle_get_block_count(bundle) > 0 ?
	            lf_unity_bundle_get_block_compression(bundle, 0) : "-");
	for (i = 0; i < lf_unity_bundle_get_node_count(bundle); i++)
		g_print("  node %-48s %12" G_GUINT64_FORMAT " bytes%s\n",
		        lf_unity_bundle_get_node_path(bundle, i),
		        lf_unity_bundle_get_node_size(bundle, i),
		        (lf_unity_bundle_get_node_flags(bundle, i) & LF_UNITY_NODE_SERIALIZED) != 0 ?
		            " (serialized file)" : "");

	if (lf_dfmod_has_manifest(mod)) {
		g_print("mod   %s %s by %s (built for Daggerfall Unity %s)\n", lf_dfmod_get_title(mod),
		        lf_dfmod_get_version(mod) != NULL ? lf_dfmod_get_version(mod) : "-",
		        lf_dfmod_get_author(mod) != NULL ? lf_dfmod_get_author(mod) : "?",
		        lf_dfmod_get_dfu_version(mod) != NULL ? lf_dfmod_get_dfu_version(mod) : "?");
		if (lf_dfmod_get_description(mod) != NULL)
			g_print("      %s\n", lf_dfmod_get_description(mod));
		deps = lf_dfmod_get_dependencies(mod);
		for (i = 0; deps[i] != NULL; i++)
			g_print("      needs %s\n", deps[i]);
	} else {
		g_print("mod   %s (no ModInfo manifest)\n", lf_dfmod_get_name(mod));
	}
	g_print("%u asset(s), %u exposed\n\n", lf_dfmod_get_assets(mod)->len,
	        lf_dfmod_get_exposed_count(mod));
}

static void
print_asset(
	guint         index,
	LfDfmodAsset *a,
	gboolean      details
){
	const gchar *kind;

	kind = lf_enum_to_nick(LF_TYPE_DFMOD_ASSET_KIND, (gint)lf_dfmod_asset_get_kind(a));
	g_print("%4u  %-8s %-32s %-20s ", index, kind, lf_dfmod_asset_get_name(a),
	        lf_dfmod_asset_get_detail(a));
	if (lf_dfmod_asset_get_vfs_path(a) != NULL)
		g_print("-> %s\n", lf_dfmod_asset_get_vfs_path(a));
	else
		g_print("(%s)\n", lf_dfmod_asset_get_reason(a) != NULL ? lf_dfmod_asset_get_reason(a) : "-");
	if (details) {
		g_print("      class %d, path id %" G_GINT64_FORMAT "\n", lf_dfmod_asset_get_class_id(a),
		        lf_dfmod_asset_get_path_id(a));
		if (lf_dfmod_asset_get_container(a) != NULL)
			g_print("      container %s\n", lf_dfmod_asset_get_container(a));
	}
}

/* --record N of a prefab: what librefall draws of it */
static void
print_prefab(
	LfDfmod      *mod,
	LfDfmodAsset *a
){
	g_autoptr(LfDfmodPrefab) prefab = NULL;
	g_autoptr(GError) error = NULL;
	guint i;
	guint k;

	prefab = lf_dfmod_load_prefab(mod, a, NULL, &error);
	if (prefab == NULL) {
		g_print("      prefab does not read: %s\n", error->message);
		return;
	}
	g_print("      prefab %s: %u node(s), %u part(s), %u triangle(s), %u collider(s), "
	        "%u unresolved reference(s)\n", prefab->source, prefab->n_nodes, prefab->parts->len,
	        prefab->n_triangles, prefab->colliders->len, prefab->unresolved);
	for (i = 0; i < prefab->parts->len; i++) {
		LfDfmodPrefabPart *part;

		part = (LfDfmodPrefabPart *)g_ptr_array_index(prefab->parts, i);
		g_print("      part %s: mesh %s, %u vertices, %u submesh(es), %u triangle(s)%s\n",
		        part->node, part->mesh->name, part->mesh->n_vertices, part->mesh->n_submeshes,
		        part->mesh->n_triangles, part->mesh->wide_indices ? ", 32-bit indices" : "");
		/* the part's bounds in Daggerfall units: (x, -y, z) * 40 of the root's space */
		if (part->mesh->n_vertices > 0) {
			gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
			gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
			const gfloat *m;
			guint v;

			m = part->matrix;
			for (v = 0; v < part->mesh->n_vertices; v++) {
				const gfloat *p;
				gfloat df[3];
				guint a;

				p = &part->mesh->positions[v * 3];
				df[0] = (m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12]) * 40.0f;
				df[1] = -(m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]) * 40.0f;
				df[2] = (m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]) * 40.0f;
				for (a = 0; a < 3; a++) {
					lo[a] = MIN(lo[a], df[a]);
					hi[a] = MAX(hi[a], df[a]);
				}
			}
			g_print("        bounds (%.1f %.1f %.1f)-(%.1f %.1f %.1f) Daggerfall units\n",
			        lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
		}
		/* pack-finish: a spinning part, its axis and pivot in Daggerfall
		 * units, and its mesh's own extents (the axis' disc is thinnest
		 * along it, or round about it) */
		if (part->spin != NULL) {
			const gfloat *s;
			gfloat ax[3];
			gfloat len;
			gfloat lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
			gfloat hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
			gchar clip_note[32];
			guint v;
			guint a;

			s = part->spin_matrix;
			if (part->spin->sound_clip >= 0)
				g_snprintf(clip_note, sizeof(clip_note), ", clip %d", part->spin->sound_clip);
			else
				clip_note[0] = '\0';
			/* a world axis is the Unity basis, not this matrix's column */
			if (part->spin->world) {
				ax[0] = 0.0f;
				ax[1] = 0.0f;
				ax[2] = 0.0f;
				ax[part->spin->axis] = 1.0f;
			} else {
				ax[0] = s[part->spin->axis * 4 + 0];
				ax[1] = -s[part->spin->axis * 4 + 1];
				ax[2] = s[part->spin->axis * 4 + 2];
				len = sqrtf(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
				if (len > 0.0f)
					for (a = 0; a < 3; a++)
						ax[a] /= len;
			}
			for (v = 0; v < part->mesh->n_vertices; v++)
				for (a = 0; a < 3; a++) {
					lo[a] = MIN(lo[a], part->mesh->positions[v * 3 + a]);
					hi[a] = MAX(hi[a], part->mesh->positions[v * 3 + a]);
				}
			g_print("        spins: %s with %s, %g turns a minute%s, about %s %c = (%.3f %.3f %.3f)%s "
			        "through (%.1f %.1f %.1f) Daggerfall units\n", part->spin->behaviour, part->spin_node,
			        part->spin->rpm, part->spin->clock == LF_DFMOD_SPIN_CLOCK_WORKDAY ? " by day" : "",
			        part->spin->world ? "world" : "local", "XYZ"[part->spin->axis], ax[0], ax[1], ax[2],
			        clip_note, s[12] * 40.0f, -s[13] * 40.0f, s[14] * 40.0f);
			g_print("        mesh extents (%.3f %.3f %.3f)-(%.3f %.3f %.3f) Unity units\n", lo[0], lo[1], lo[2],
			        hi[0], hi[1], hi[2]);
		}
		for (k = 0; k < part->materials->len; k++) {
			LfDfmodMaterial *m;

			m = (LfDfmodMaterial *)g_ptr_array_index(part->materials, k);
			if (m == NULL)
				g_print("        slot %u: (none)\n", k);
			else if (m->df_archive >= 0)
				g_print("        slot %u: TEXTURE.%03d %d%s (RuntimeMaterials)\n", k, m->df_archive,
				        m->df_record, m->df_climate ? ", climate" : "");
			else
				g_print("        slot %u: %s, %s%s%s\n", k, m->name,
				        m->texture != NULL ? lf_dfmod_asset_get_name(m->texture) : "untextured",
				        m->cutout ? ", cut-out" : "", m->missing != NULL ? " (unresolved texture)" : "");
		}
	}
	for (i = 0; i < prefab->colliders->len; i++) {
		LfDfmodPrefabCollider *c;

		c = (LfDfmodPrefabCollider *)g_ptr_array_index(prefab->colliders, i);
		if (c->kind == LF_DFMOD_COLLIDER_BOX)
			g_print("      collider box %.3g x %.3g x %.3g\n", c->size[0], c->size[1], c->size[2]);
		else if (c->kind == LF_DFMOD_COLLIDER_SPHERE)
			g_print("      collider sphere radius %.3g\n", c->radius);
		else if (c->kind == LF_DFMOD_COLLIDER_CAPSULE)
			g_print("      collider capsule radius %.3g height %.3g axis %c\n", c->radius, c->height,
			        "XYZ"[CLAMP(c->direction, 0, 2)]);
		else
			g_print("      collider mesh %s (%u triangles)%s\n", c->mesh->name, c->mesh->n_triangles,
			        c->spins ? ", spins (not static)" : "");
	}
	for (i = 0; i < prefab->imported->len; i++)
		g_print("      imported %s\n", (const gchar *)g_ptr_array_index(prefab->imported, i));
	/* pack gaps: the particle systems and CustomDoors */
	for (i = 0; i < prefab->particles->len; i++) {
		LfDfmodPrefabParticles *p;

		p = (LfDfmodPrefabParticles *)g_ptr_array_index(prefab->particles, i);
		g_print("      particles on %s: %g/s, life %g s, size %g, speed %g, gravity %g, shape %d, "
		        "simulation x%g%s%s, material %s%s\n", p->node,
		        lf_fx_min_max_evaluate(&p->params.rate, 0.0f, 1.0f),
		        lf_fx_min_max_evaluate(&p->params.start_lifetime, 0.0f, 1.0f),
		        lf_fx_min_max_evaluate(&p->params.start_size, 0.0f, 1.0f),
		        lf_fx_min_max_evaluate(&p->params.start_speed, 0.0f, 1.0f),
		        lf_fx_min_max_evaluate(&p->params.gravity, 0.0f, 1.0f), p->params.unity_shape,
		        p->params.simulation_speed, p->params.prewarm ? ", prewarm" : "",
		        p->params.looping ? ", loops" : "",
		        p->material != NULL ? p->material->name : "none",
		        p->material != NULL && p->material->additive ? " (additive)" : "");
		if (p->params.skipped != NULL)
			g_print("        not simulated: %s\n", p->params.skipped);
	}
	for (i = 0; i < prefab->doors->len; i++) {
		LfDfmodCustomDoor *d;

		d = &g_array_index(prefab->doors, LfDfmodCustomDoor, i);
		g_print("      custom door type %d%s%s, trigger %.3g x %.3g x %.3g at (%.3g, %.3g, %.3g)\n",
		        d->door_type, d->copied >= 0 ? ", linked" : "",
		        d->disable_classic ? ", classic doors off" : "", d->size[0], d->size[1], d->size[2],
		        d->center[0], d->center[1], d->center[2]);
	}
	for (i = 0; i < prefab->skipped->len; i++)
		g_print("      skipped %s\n", (const gchar *)g_ptr_array_index(prefab->skipped, i));
}

/* writes one exposed asset to <out>/<override path> */
static gboolean
extract_one(
	LfDfmod      *mod,
	LfDfmodAsset *a,
	const gchar  *out
){
	g_autoptr(GError) error = NULL;
	g_autofree gchar *file = NULL;

	if (lf_dfmod_asset_get_vfs_path(a) == NULL)
		return TRUE;
	file = g_build_filename(out, lf_dfmod_asset_get_vfs_path(a), NULL);
	if (!lf_dfmod_extract(mod, a, file, &error)) {
		g_printerr("lf-dump: %s: %s\n", lf_dfmod_asset_get_name(a), error->message);
		return FALSE;
	}
	g_print("wrote %s\n", file);
	return TRUE;
}

gint
lf_dump_cmd_dfmod(
	const LfDumpOptions *opts,
	const gchar         *path
){
	g_autoptr(LfDfmod) mod = NULL;
	g_autoptr(GError) error = NULL;
	GPtrArray *assets;
	gboolean ok;
	guint i;

	if (path == NULL) {
		g_printerr("lf-dump: dfmod needs a .dfmod file\n");
		return LF_DUMP_EXIT_USAGE;
	}
	mod = lf_dfmod_new_from_file(path, &error);
	if (mod == NULL) {
		g_printerr("lf-dump: %s\n", error->message);
		return LF_DUMP_EXIT_ERROR;
	}
	assets = lf_dfmod_get_assets(mod);
	if (opts->record >= 0 && (guint)opts->record >= assets->len) {
		g_printerr("lf-dump: asset %d out of range (0 .. %u)\n", opts->record, assets->len);
		return LF_DUMP_EXIT_USAGE;
	}

	print_header(mod);
	for (i = 0; i < assets->len; i++) {
		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		print_asset(i, (LfDfmodAsset *)g_ptr_array_index(assets, i), opts->record >= 0);
		if (opts->record >= 0 &&
		    lf_dfmod_asset_get_kind((LfDfmodAsset *)g_ptr_array_index(assets, i)) ==
		    LF_DFMOD_ASSET_PREFAB)
			print_prefab(mod, (LfDfmodAsset *)g_ptr_array_index(assets, i));
	}

	if (opts->out == NULL)
		return LF_DUMP_EXIT_OK;
	if (!lf_dump_prepare_out(opts->out))
		return LF_DUMP_EXIT_ERROR;
	ok = TRUE;
	for (i = 0; i < assets->len; i++) {
		if (opts->record >= 0 && (guint)opts->record != i)
			continue;
		ok = extract_one(mod, (LfDfmodAsset *)g_ptr_array_index(assets, i), opts->out) && ok;
	}
	return ok ? LF_DUMP_EXIT_OK : LF_DUMP_EXIT_ERROR;
}
