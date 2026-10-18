/*
 * lf-mw-layer.c - the opt-in Morrowind layer
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "librefall.h"

#include <string.h>

struct _LfMwLayer {
	GObject        parent_instance;

	LfMwVfs       *vfs;
	LfMwCatalog   *catalog;
	LfMwItemMap   *item_map;
	LfMwMesh      *skeleton;
	LfMwMesh      *skeleton_female;
	LfMwMesh      *skeleton_beast;
	LfMwMesh      *skeleton_1st;
	LfMwMesh      *skeleton_1st_beast;
	LfMwAnimation *animation;
	LfMwAnimation *animation_beast;
	LfMwAnimation *animation_1st;
	LfMwAnimation *animation_1st_beast;
};

G_DEFINE_FINAL_TYPE(LfMwLayer, lf_mw_layer, G_TYPE_OBJECT)

static void
lf_mw_layer_finalize(GObject *object)
{
	LfMwLayer *self = LF_MW_LAYER(object);

	g_clear_pointer(&self->skeleton, lf_mw_mesh_unref);
	g_clear_pointer(&self->skeleton_female, lf_mw_mesh_unref);
	g_clear_pointer(&self->skeleton_beast, lf_mw_mesh_unref);
	g_clear_pointer(&self->skeleton_1st, lf_mw_mesh_unref);
	g_clear_pointer(&self->skeleton_1st_beast, lf_mw_mesh_unref);
	g_clear_pointer(&self->animation, lf_mw_animation_unref);
	g_clear_pointer(&self->animation_beast, lf_mw_animation_unref);
	g_clear_pointer(&self->animation_1st, lf_mw_animation_unref);
	g_clear_pointer(&self->animation_1st_beast, lf_mw_animation_unref);
	g_clear_object(&self->item_map);
	g_clear_object(&self->catalog);
	g_clear_object(&self->vfs);
	G_OBJECT_CLASS(lf_mw_layer_parent_class)->finalize(object);
}

static void
lf_mw_layer_class_init(LfMwLayerClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_mw_layer_finalize;
}

static void
lf_mw_layer_init(LfMwLayer *self)
{
	(void)self;
}

static LfMwAnimation *
load_animation(
	LfMwVfs      *vfs,
	const gchar  *path,
	GError      **error
){
	g_autoptr(LfMwNif) nif = lf_mw_vfs_load_nif(vfs, path, error);

	if (nif == NULL)
		return NULL;
	return lf_mw_animation_new_from_nif(nif, error);
}

LfMwLayer *
lf_mw_layer_new(
	LfMwVfs      *vfs,
	LfMwCatalog  *catalog,
	LfMwItemMap  *item_map,
	GError      **error
){
	g_autoptr(LfMwLayer) self = NULL;

	g_return_val_if_fail(vfs != NULL, NULL);
	g_return_val_if_fail(LF_IS_MW_CATALOG(catalog), NULL);
	g_return_val_if_fail(LF_IS_MW_ITEM_MAP(item_map), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	self = (LfMwLayer *)g_object_new(LF_TYPE_MW_LAYER, NULL);
	self->vfs = (LfMwVfs *)g_object_ref(vfs);
	self->catalog = (LfMwCatalog *)g_object_ref(catalog);
	self->item_map = (LfMwItemMap *)g_object_ref(item_map);

	/* the base skeletons and their KFs are required */
	if ((self->skeleton = lf_mw_actor_load_mesh(vfs, LF_MW_LAYER_SKELETON, error)) == NULL ||
	    (self->skeleton_1st = lf_mw_actor_load_mesh(vfs, LF_MW_LAYER_SKELETON_1ST, error)) == NULL ||
	    (self->animation = load_animation(vfs, LF_MW_LAYER_ANIMATION, error)) == NULL ||
	    (self->animation_1st = load_animation(vfs, LF_MW_LAYER_ANIMATION_1ST, error)) == NULL) {
		if (error != NULL && *error != NULL && (*error)->domain == LF_ERROR)
			(*error)->code = LF_ERROR_NOT_FOUND;
		return NULL;
	}
	/* the variants fall back to the base ones */
	self->skeleton_female = lf_mw_actor_load_mesh(vfs, LF_MW_LAYER_SKELETON_FEMALE, NULL);
	self->skeleton_beast = lf_mw_actor_load_mesh(vfs, LF_MW_LAYER_SKELETON_BEAST, NULL);
	self->skeleton_1st_beast = lf_mw_actor_load_mesh(vfs, LF_MW_LAYER_SKELETON_1ST_BEAST, NULL);
	self->animation_beast = load_animation(vfs, LF_MW_LAYER_ANIMATION_BEAST, NULL);
	self->animation_1st_beast = load_animation(vfs, LF_MW_LAYER_ANIMATION_1ST_BEAST, NULL);
	return g_steal_pointer(&self);
}

LfMwLayer *
lf_mw_layer_new_for_install(
	LfMwInstall  *install,
	GError      **error
){
	g_autoptr(LfMwVfs) vfs = NULL;
	g_autoptr(LfMwCatalog) catalog = NULL;
	g_autoptr(LfMwItemMap) item_map = NULL;
	const gchar *const *masters;
	guint i;

	g_return_val_if_fail(install != NULL, NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	vfs = lf_mw_vfs_new_for_install(install, error);
	if (vfs == NULL)
		return NULL;
	catalog = lf_mw_catalog_new();
	masters = lf_mw_install_get_masters(install);
	for (i = 0; masters != NULL && masters[i] != NULL; i++) {
		g_autoptr(LfMwEsm) esm = NULL;
		g_autoptr(GError) local = NULL;

		esm = lf_mw_esm_new_from_file(masters[i], &local);
		if (esm == NULL) {
			g_warning("Morrowind layer: %s: %s", masters[i], local->message);
			continue;
		}
		lf_mw_catalog_add_esm(catalog, esm);
	}
	item_map = lf_mw_item_map_new(lf_tables_get_default(), error);
	if (item_map == NULL)
		return NULL;
	return lf_mw_layer_new(vfs, catalog, item_map, error);
}

LfMwLayer *
lf_mw_layer_new_from_config(
	LfConfig  *config,
	GError   **error
){
	g_autoptr(LfMwLocator) locator = NULL;
	g_autoptr(LfMwInstall) install = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	locator = lf_mw_locator_new();
	lf_mw_locator_apply_config(locator, config);
	install = lf_mw_locator_resolve(locator, &local);
	if (install == NULL) {
		g_set_error(error, local->domain, local->code,
		            "The Morrowind layer needs the player's own Morrowind install "
		            "(set morrowind.path or LIBREFALL_MORROWIND); staying classic: %s",
		            local->message);
		return NULL;
	}
	return lf_mw_layer_new_for_install(install, error);
}

LfMwVfs *
lf_mw_layer_get_vfs(LfMwLayer *self)
{
	g_return_val_if_fail(LF_IS_MW_LAYER(self), NULL);
	return self->vfs;
}

LfMwCatalog *
lf_mw_layer_get_catalog(LfMwLayer *self)
{
	g_return_val_if_fail(LF_IS_MW_LAYER(self), NULL);
	return self->catalog;
}

LfMwItemMap *
lf_mw_layer_get_item_map(LfMwLayer *self)
{
	g_return_val_if_fail(LF_IS_MW_LAYER(self), NULL);
	return self->item_map;
}

LfMwActor *
lf_mw_layer_create_actor(
	LfMwLayer          *self,
	LfRace              race,
	gboolean            female,
	gboolean            first_person,
	guint               head,
	guint               hair,
	const gchar *const *worn,
	GError            **error
){
	g_autoptr(LfMwBodyPlan) plan = NULL;
	LfMwActor *actor;
	LfMwMesh *skeleton;
	LfMwAnimation *animation;
	const gchar *race_id;
	gboolean beast;

	g_return_val_if_fail(LF_IS_MW_LAYER(self), NULL);
	g_return_val_if_fail(error == NULL || *error == NULL, NULL);

	race_id = lf_mw_race_id_for_daggerfall(race);
	if (race_id == NULL)
		race_id = "Breton";
	plan = lf_mw_body_assemble(self->catalog, race_id, female, first_person, head, hair, worn, error);
	if (plan == NULL)
		return NULL;
	beast = race == LF_RACE_KHAJIIT || race == LF_RACE_ARGONIAN;
	if (first_person) {
		/* the beast first-person KF holds only the hand-to-hand groups
		 * (the game layers it over the common one): the beast skeleton
		 * plays the common first-person KF, whose bones it shares */
		skeleton = beast && self->skeleton_1st_beast != NULL ? self->skeleton_1st_beast : self->skeleton_1st;
		animation = self->animation_1st;
	} else if (beast && self->skeleton_beast != NULL) {
		skeleton = self->skeleton_beast;
		animation = self->animation_beast != NULL ? self->animation_beast : self->animation;
	} else {
		skeleton = female && self->skeleton_female != NULL ? self->skeleton_female : self->skeleton;
		animation = self->animation;
	}
	actor = lf_mw_actor_new(self->vfs, skeleton, plan, error);
	if (actor == NULL)
		return NULL;
	lf_mw_actor_set_animation(actor, animation);
	lf_mw_actor_play(actor, LF_MW_MOTION_IDLE);
	return actor;
}

const gchar *
lf_mw_layer_get_weapon_model(
	LfMwLayer *self,
	gint       template_index,
	gint       material
){
	const gchar *id;
	LfMwWeapon *weapon;

	g_return_val_if_fail(LF_IS_MW_LAYER(self), NULL);

	id = lf_mw_item_map_get_weapon(self->item_map, template_index, material);
	weapon = id != NULL ? lf_mw_catalog_get_weapon(self->catalog, id) : NULL;
	return weapon != NULL ? weapon->model : NULL;
}
