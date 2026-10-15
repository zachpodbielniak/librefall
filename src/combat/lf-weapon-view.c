/*
 * lf-weapon-view.c - the first-person weapon (WEAPONxx.CIF)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M3 contract (U3.0): the type exists and the parts other units build on are real.
 * Functions marked "M3 contract stub" are U3.5's to implement; see
 * docs/design/m3-contract.org.
 *
 * lf_weapon_view_get_cif_name() is Daggerfall Unity's
 * WeaponBasics.GetWeaponFilename (Copyright (c) Daggerfall Workshop,
 * MIT License); see docs/licenses.org.
 */

#include "librefall.h"

struct _LfWeaponView {
	GObject   parent_instance;

	LfConfig *config;   /* owned */
	LfAssets *assets;   /* owned */
	gboolean  visible;
};

G_DEFINE_FINAL_TYPE(LfWeaponView, lf_weapon_view, G_TYPE_OBJECT)

static void
lf_weapon_view_dispose(GObject *object)
{
	LfWeaponView *self;

	self = LF_WEAPON_VIEW(object);
	g_clear_object(&self->assets);
	g_clear_object(&self->config);
	G_OBJECT_CLASS(lf_weapon_view_parent_class)->dispose(object);
}

static void
lf_weapon_view_class_init(LfWeaponViewClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_weapon_view_dispose;
}

static void
lf_weapon_view_init(LfWeaponView *self)
{
	self->visible = TRUE;
}

/*
 * lf_weapon_view_get_cif_name:
 * Daggerfall Unity's WeaponBasics.GetWeaponFilename (MIT), implemented
 * by the contract because the mapping is a fixed fact of the data.
 */
const gchar *
lf_weapon_view_get_cif_name(LfWeaponType weapon_type)
{
	switch (weapon_type) {
	case LF_WEAPON_TYPE_LONG_BLADE:
		return "WEAPON04.CIF";
	case LF_WEAPON_TYPE_LONG_BLADE_MAGIC:
		return "WEAPO104.CIF";
	case LF_WEAPON_TYPE_STAFF:
		return "WEAPON01.CIF";
	case LF_WEAPON_TYPE_STAFF_MAGIC:
		return "WEAPO101.CIF";
	case LF_WEAPON_TYPE_DAGGER:
		return "WEAPON02.CIF";
	case LF_WEAPON_TYPE_DAGGER_MAGIC:
		return "WEAPO102.CIF";
	case LF_WEAPON_TYPE_MACE:
		return "WEAPON05.CIF";
	case LF_WEAPON_TYPE_MACE_MAGIC:
		return "WEAPO105.CIF";
	case LF_WEAPON_TYPE_FLAIL:
		return "WEAPON06.CIF";
	case LF_WEAPON_TYPE_FLAIL_MAGIC:
		return "WEAPO106.CIF";
	case LF_WEAPON_TYPE_WARHAMMER:
		return "WEAPON07.CIF";
	case LF_WEAPON_TYPE_WARHAMMER_MAGIC:
		return "WEAPO107.CIF";
	case LF_WEAPON_TYPE_BATTLEAXE:
		return "WEAPON08.CIF";
	case LF_WEAPON_TYPE_BATTLEAXE_MAGIC:
		return "WEAPO108.CIF";
	case LF_WEAPON_TYPE_BOW:
		return "WEAPON09.CIF";
	case LF_WEAPON_TYPE_MELEE:
		return "WEAPON10.CIF";
	case LF_WEAPON_TYPE_WERECREATURE:
		return "WEAPON11.CIF";
	case LF_WEAPON_TYPE_NONE:
	default:
		return NULL;
	}
}

/* implemented by the contract (LfGame creates one) */
LfWeaponView *
lf_weapon_view_new(
	LfConfig *config,
	LfAssets *assets
){
	LfWeaponView *self;

	g_return_val_if_fail(LF_IS_CONFIG(config), NULL);
	g_return_val_if_fail(LF_IS_ASSETS(assets), NULL);

	self = (LfWeaponView *)g_object_new(LF_TYPE_WEAPON_VIEW, NULL);
	self->config = (LfConfig *)g_object_ref(config);
	self->assets = (LfAssets *)g_object_ref(assets);
	return self;
}

void
lf_weapon_view_set_visible(
	LfWeaponView *self,
	gboolean      visible
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));

	self->visible = visible;
}

/* M3 contract stub: U3.5 implements it */
void
lf_weapon_view_update(
	LfWeaponView *self,
	LfMelee      *melee,
	gfloat        delta,
	gboolean      moving
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));
	(void)melee;
	(void)delta;
	(void)moving;
}

/* M3 contract stub: U3.5 implements it */
void
lf_weapon_view_draw(
	LfWeaponView *self,
	gint          width,
	gint          height
){
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));
	(void)width;
	(void)height;
}

/* M3 contract stub: U3.5 implements it */
void
lf_weapon_view_release_gpu(LfWeaponView *self)
{
	g_return_if_fail(LF_IS_WEAPON_VIEW(self));
}
