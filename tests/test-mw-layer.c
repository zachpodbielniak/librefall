/*
 * test-mw-layer.c - the Morrowind layer (M14 U14.4): races to bodies,
 * Daggerfall items to Morrowind records, swings and motions to
 * animation groups, skeleton posing and procedural poses, sheath and
 * attach transforms, actors built from synthetic NIFs, the layer and
 * its failures
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every file is synthetic (tests/fixtures/lf-test-mw.c); the values
 * asserted are the ones documented there.
 */

#include <librefall.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "fixtures/lf-test-writer.h"
#include "fixtures/lf-test-mw.h"

#define EPS (1e-3)

/* --- fixtures --- */

static LfMwCatalog *
bodies_catalog(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_esm_bodies();
	g_autoptr(LfMwEsm) esm = NULL;
	g_autoptr(GError) error = NULL;
	LfMwCatalog *catalog;

	esm = lf_mw_esm_new_from_bytes(bytes, "bodies.esm", &error);
	g_assert_no_error(error);
	catalog = lf_mw_catalog_new();
	g_assert_cmpuint(lf_mw_catalog_add_esm(catalog, esm), >, 10);
	return catalog;
}

/* an archive with the skeletons (both views), the KFs, the parts, the
 * sword and an effect; @with_skeleton FALSE leaves the skeletons out */
static LfMwVfs *
bodies_vfs(gboolean with_skeleton)
{
	const gchar *names[16];
	GBytes *files[16];
	g_autoptr(GBytes) archive = NULL;
	g_autoptr(LfMwBsa) bsa = NULL;
	g_autoptr(GError) error = NULL;
	LfMwVfs *vfs;
	guint n;
	guint i;

	n = 0;
	names[n] = "meshes\\b\\test_skins.nif";
	files[n++] = lf_test_mw_nif_skins();
	names[n] = "meshes\\b\\test_forearm.nif";
	files[n++] = lf_test_mw_nif_rigid("B_Test_Forearm");
	names[n] = "meshes\\b\\test_hand.1st.nif";
	files[n++] = lf_test_mw_nif_skins();
	names[n] = "meshes\\a\\test_cuirass.nif";
	files[n++] = lf_test_mw_nif_rigid("A_Test_Cuirass");
	names[n] = "meshes\\c\\test_shirt.nif";
	files[n++] = lf_test_mw_nif_rigid("C_Test_Shirt");
	names[n] = "meshes\\w\\test_sword.nif";
	files[n++] = lf_test_mw_nif_rigid("W_Test_Sword");
	names[n] = "meshes\\e\\magic_cast_dst.nif";
	files[n++] = lf_test_mw_nif_effect();
	names[n] = "meshes\\w\\test_bow.nif";
	files[n++] = lf_test_mw_nif_bow();
	names[n] = "meshes\\w\\test_arrow.nif";
	files[n++] = lf_test_mw_nif_rigid("W_Test_Arrow");
	names[n] = "meshes\\xbase_anim.kf";
	files[n++] = lf_test_mw_kf_biped();
	names[n] = "meshes\\xbase_anim.1st.kf";
	files[n++] = lf_test_mw_kf_biped();
	if (with_skeleton) {
		names[n] = "meshes\\base_anim.nif";
		files[n++] = lf_test_mw_nif_biped();
		names[n] = "meshes\\base_anim.1st.nif";
		files[n++] = lf_test_mw_nif_biped();
	}
	archive = lf_test_mw_bsa(n, names, files);
	for (i = 0; i < n; i++)
		g_bytes_unref(files[i]);
	bsa = lf_mw_bsa_new_from_bytes(archive, "bodies.bsa", &error);
	g_assert_no_error(error);
	vfs = lf_mw_vfs_new();
	lf_mw_vfs_add_bsa(vfs, bsa);
	return vfs;
}

static LfMwMesh *
biped_mesh(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_nif_biped();
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(GError) error = NULL;
	LfMwMesh *mesh;

	nif = lf_mw_nif_new_from_bytes(bytes, "base_anim.nif", &error);
	g_assert_no_error(error);
	mesh = lf_mw_mesh_new_from_nif(nif, &error);
	g_assert_no_error(error);
	return mesh;
}

static LfMwAnimation *
biped_kf(void)
{
	g_autoptr(GBytes) bytes = lf_test_mw_kf_biped();
	g_autoptr(LfMwNif) nif = NULL;
	g_autoptr(GError) error = NULL;
	LfMwAnimation *animation;

	nif = lf_mw_nif_new_from_bytes(bytes, "xbase_anim.kf", &error);
	g_assert_no_error(error);
	animation = lf_mw_animation_new_from_nif(nif, &error);
	g_assert_no_error(error);
	return animation;
}

static const gfloat *
node_world(
	LfMwSkeleton *skeleton,
	const gchar  *name
){
	gint node = lf_mw_skeleton_find_node(skeleton, name);

	g_assert_cmpint(node, >=, 0);
	return lf_mw_skeleton_get_world(skeleton, (guint)node);
}

/* --- races --- */

static void
test_race_mapping(void)
{
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_BRETON), ==, "Breton");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_REDGUARD), ==, "Redguard");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_NORD), ==, "Nord");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_DARK_ELF), ==, "Dark Elf");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_HIGH_ELF), ==, "High Elf");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_WOOD_ELF), ==, "Wood Elf");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_KHAJIIT), ==, "Khajiit");
	g_assert_cmpstr(lf_mw_race_id_for_daggerfall(LF_RACE_ARGONIAN), ==, "Argonian");
	g_assert_null(lf_mw_race_id_for_daggerfall(LF_RACE_NONE));
}

static void
test_slots(void)
{
	LfMwPartSlot slots[2];

	g_assert_cmpstr(lf_mw_part_slot_get_attach_node(LF_MW_PART_SLOT_CUIRASS), ==, "Chest");
	g_assert_cmpstr(lf_mw_part_slot_get_attach_node(LF_MW_PART_SLOT_LEFT_FOREARM), ==, "Left Forearm");
	g_assert_cmpstr(lf_mw_part_slot_get_attach_node(LF_MW_PART_SLOT_WEAPON), ==, "Weapon Bone");
	g_assert_cmpstr(lf_mw_part_slot_get_attach_node(LF_MW_PART_SLOT_LEFT_PAULDRON), ==, "Left Clavicle");
	g_assert_true(lf_mw_part_slot_is_left(LF_MW_PART_SLOT_LEFT_KNEE));
	g_assert_false(lf_mw_part_slot_is_left(LF_MW_PART_SLOT_RIGHT_KNEE));
	g_assert_true(lf_mw_part_slot_is_first_person(LF_MW_PART_SLOT_RIGHT_HAND));
	g_assert_false(lf_mw_part_slot_is_first_person(LF_MW_PART_SLOT_CUIRASS));
	g_assert_cmpuint(lf_mw_body_part_index_get_slots(LF_MW_BODY_PART_FOREARM, slots), ==, 2);
	g_assert_cmpint(slots[0], ==, LF_MW_PART_SLOT_RIGHT_FOREARM);
	g_assert_cmpint(slots[1], ==, LF_MW_PART_SLOT_LEFT_FOREARM);
	g_assert_cmpuint(lf_mw_body_part_index_get_slots(LF_MW_BODY_PART_CHEST, slots), ==, 1);
	g_assert_cmpint(slots[0], ==, LF_MW_PART_SLOT_CUIRASS);
}

/* --- the catalog and the body plan --- */

static void
test_catalog(void)
{
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(GPtrArray) parts = NULL;

	g_assert_cmpuint(lf_mw_catalog_count(catalog, "RACE"), ==, 2);
	g_assert_cmpuint(lf_mw_catalog_count(catalog, "BODY"), ==, 15);
	g_assert_cmpuint(lf_mw_catalog_count(catalog, "ARMO"), ==, 3);
	g_assert_cmpuint(lf_mw_catalog_count(catalog, "CLOT"), ==, 1);
	g_assert_cmpuint(lf_mw_catalog_count(catalog, "WEAP"), ==, 1);
	g_assert_cmpuint(lf_mw_catalog_count(catalog, "NPC_"), ==, 0);
	g_assert_cmpuint(lf_mw_catalog_get_skipped_count(catalog), ==, 0);
	/* ids in any case */
	g_assert_nonnull(lf_mw_catalog_get_race(catalog, "breton"));
	g_assert_true((lf_mw_catalog_get_race(catalog, "KHAJIIT")->flags & LF_MW_RACE_BEAST) != 0);
	g_assert_cmpstr(lf_mw_catalog_get_weapon(catalog, "Iron Longsword")->model, ==, "w\\test_sword.nif");
	g_assert_nonnull(lf_mw_catalog_get_armor(catalog, "test_helm"));
	g_assert_nonnull(lf_mw_catalog_get_clothing(catalog, "test_shirt"));
	g_assert_null(lf_mw_catalog_get_body_part(catalog, "nothing"));
	g_assert_null(lf_mw_catalog_get_race(catalog, NULL));
	parts = lf_mw_catalog_get_body_parts(catalog);
	g_assert_cmpuint(parts->len, ==, 15);
	g_assert_cmpstr(((LfMwBodyPart *)g_ptr_array_index(parts, 0))->id, ==, "a_test_boot");
}

static void
test_catalog_override(void)
{
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfMwEsm) esm = NULL;
	g_autoptr(GError) error = NULL;
	LfTestMwEsm *plugin;

	/* a later plugin moves the sword's mesh and deletes the helmet */
	plugin = lf_test_mw_esm_new(0, "tests", "override", NULL);
	lf_test_mw_esm_record(plugin, "WEAP", 0);
	lf_test_mw_esm_sub_string(plugin, "NAME", "iron longsword");
	lf_test_mw_esm_sub_string(plugin, "MODL", "w\\other_sword.nif");
	{
		guint8 wpdt[32];

		memset(wpdt, 0, sizeof wpdt);
		lf_test_mw_esm_sub(plugin, "WPDT", wpdt, sizeof wpdt);
	}
	lf_test_mw_esm_record(plugin, "ARMO", LF_MW_RECORD_FLAG_DELETED);
	lf_test_mw_esm_sub_string(plugin, "NAME", "test_helm");
	lf_test_mw_esm_sub_string(plugin, "DELE", "");
	/* a broken record is skipped and counted */
	lf_test_mw_esm_record(plugin, "RACE", 0);
	lf_test_mw_esm_sub_string(plugin, "NAME", "Broken");
	bytes = lf_test_mw_esm_finish(plugin);
	esm = lf_mw_esm_new_from_bytes(bytes, "override.esp", &error);
	g_assert_no_error(error);
	lf_mw_catalog_add_esm(catalog, esm);
	g_assert_cmpstr(lf_mw_catalog_get_weapon(catalog, "iron longsword")->model, ==, "w\\other_sword.nif");
	g_assert_null(lf_mw_catalog_get_armor(catalog, "test_helm"));
	g_assert_null(lf_mw_catalog_get_race(catalog, "Broken"));
	g_assert_cmpuint(lf_mw_catalog_get_skipped_count(catalog), ==, 1);
}

static void
test_assemble_male(void)
{
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwBodyPlan) plan = NULL;
	g_autoptr(LfMwBodyPlan) other_head = NULL;
	g_autoptr(GError) error = NULL;

	plan = lf_mw_body_assemble(catalog, "Breton", FALSE, FALSE, 0, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_mw_body_plan_get_race(plan), ==, "Breton");
	g_assert_false(lf_mw_body_plan_is_female(plan));
	g_assert_false(lf_mw_body_plan_is_first_person(plan));
	g_assert_cmpstr(lf_mw_body_plan_get_model(plan, LF_MW_PART_SLOT_CUIRASS), ==, "b\\test_skins.nif");
	/* the third-person hand, not the .1st one, on both sides */
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(plan, LF_MW_PART_SLOT_RIGHT_HAND), ==, "b_n_breton_m_hand");
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(plan, LF_MW_PART_SLOT_LEFT_HAND), ==, "b_n_breton_m_hand");
	g_assert_cmpstr(lf_mw_body_plan_get_model(plan, LF_MW_PART_SLOT_LEFT_FOREARM), ==, "b\\test_forearm.nif");
	/* the first head, never the vampire one */
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(plan, LF_MW_PART_SLOT_HEAD), ==, "b_n_breton_m_head_01");
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(plan, LF_MW_PART_SLOT_HAIR), ==, "b_n_breton_m_hair_01");
	g_assert_cmpint(lf_mw_body_plan_get_kind(plan, LF_MW_PART_SLOT_CUIRASS), ==, LF_MW_BODY_PART_KIND_SKIN);
	g_assert_null(lf_mw_body_plan_get_item(plan, LF_MW_PART_SLOT_CUIRASS));
	g_assert_null(lf_mw_body_plan_get_model(plan, LF_MW_PART_SLOT_TAIL));
	g_assert_cmpuint(lf_mw_body_plan_count_parts(plan), ==, 7);
	/* the head index wraps */
	other_head = lf_mw_body_assemble(catalog, "breton", FALSE, FALSE, 3, 7, NULL, &error);
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(other_head, LF_MW_PART_SLOT_HEAD), ==, "b_n_breton_m_head_02");
	/* out of range slots */
	g_assert_null(lf_mw_body_plan_get_model(plan, (LfMwPartSlot)99));
}

static void
test_assemble_female_and_first_person(void)
{
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwBodyPlan) female = NULL;
	g_autoptr(LfMwBodyPlan) arms = NULL;
	guint slot;

	/* the women's chest; the missing hands fall back to the men's */
	female = lf_mw_body_assemble(catalog, "Breton", TRUE, FALSE, 0, 0, NULL, NULL);
	g_assert_true(lf_mw_body_plan_is_female(female));
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(female, LF_MW_PART_SLOT_CUIRASS), ==, "b_n_breton_f_chest");
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(female, LF_MW_PART_SLOT_RIGHT_HAND), ==, "b_n_breton_m_hand");
	/* no female heads: the slot stays bare rather than a man's head */
	g_assert_null(lf_mw_body_plan_get_model(female, LF_MW_PART_SLOT_HEAD));

	/* first person: arms only, with the .1st hands */
	arms = lf_mw_body_assemble(catalog, "Breton", FALSE, TRUE, 0, 0, NULL, NULL);
	g_assert_true(lf_mw_body_plan_is_first_person(arms));
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(arms, LF_MW_PART_SLOT_RIGHT_HAND), ==, "b_n_breton_m_hand.1st");
	g_assert_nonnull(lf_mw_body_plan_get_model(arms, LF_MW_PART_SLOT_RIGHT_FOREARM));
	for (slot = 0; slot < LF_MW_PART_SLOT_COUNT; slot++)
		if (!lf_mw_part_slot_is_first_person((LfMwPartSlot)slot))
			g_assert_null(lf_mw_body_plan_get_model(arms, (LfMwPartSlot)slot));
}

static void
test_assemble_worn(void)
{
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwBodyPlan) shirt = NULL;
	g_autoptr(LfMwBodyPlan) armoured = NULL;
	g_autoptr(LfMwBodyPlan) beast = NULL;
	g_autoptr(LfMwBodyPlan) arms = NULL;
	g_autoptr(GError) error = NULL;
	static const gchar *const shirt_only[] = { "test_shirt", NULL };
	/* armour listed before the shirt still covers it; unknown ids skip */
	static const gchar *const kit[] = { "test_cuirass", "nothing_at_all", "test_helm", "test_shirt", "test_boots", NULL };

	shirt = lf_mw_body_assemble(catalog, "Breton", FALSE, FALSE, 0, 0, shirt_only, NULL);
	g_assert_cmpint(lf_mw_body_plan_get_kind(shirt, LF_MW_PART_SLOT_CUIRASS), ==, LF_MW_BODY_PART_KIND_CLOTHING);
	g_assert_cmpstr(lf_mw_body_plan_get_model(shirt, LF_MW_PART_SLOT_CUIRASS), ==, "c\\test_shirt.nif");
	g_assert_cmpstr(lf_mw_body_plan_get_item(shirt, LF_MW_PART_SLOT_CUIRASS), ==, "test_shirt");

	armoured = lf_mw_body_assemble(catalog, "Breton", FALSE, FALSE, 0, 0, kit, NULL);
	g_assert_cmpint(lf_mw_body_plan_get_kind(armoured, LF_MW_PART_SLOT_CUIRASS), ==, LF_MW_BODY_PART_KIND_ARMOR);
	g_assert_cmpstr(lf_mw_body_plan_get_item(armoured, LF_MW_PART_SLOT_CUIRASS), ==, "test_cuirass");
	g_assert_cmpstr(lf_mw_body_plan_get_model(armoured, LF_MW_PART_SLOT_HEAD), ==, "a\\test_helm.nif");
	/* the helmet hides the hair */
	g_assert_null(lf_mw_body_plan_get_model(armoured, LF_MW_PART_SLOT_HAIR));
	g_assert_cmpstr(lf_mw_body_plan_get_model(armoured, LF_MW_PART_SLOT_LEFT_FOOT), ==, "a\\test_boot.nif");

	/* a beast race wears no helmet and no boots */
	beast = lf_mw_body_assemble(catalog, "Khajiit", FALSE, FALSE, 0, 0, kit, NULL);
	g_assert_cmpstr(lf_mw_body_plan_get_body_id(beast, LF_MW_PART_SLOT_LEFT_FOOT), ==, "b_n_khajiit_m_foot");
	g_assert_null(lf_mw_body_plan_get_model(beast, LF_MW_PART_SLOT_HEAD));
	g_assert_cmpint(lf_mw_body_plan_get_kind(beast, LF_MW_PART_SLOT_CUIRASS), ==, LF_MW_BODY_PART_KIND_ARMOR);

	/* first person ignores worn pieces off the arms */
	arms = lf_mw_body_assemble(catalog, "Breton", FALSE, TRUE, 0, 0, kit, NULL);
	g_assert_null(lf_mw_body_plan_get_model(arms, LF_MW_PART_SLOT_CUIRASS));

	/* a race without parts */
	g_assert_null(lf_mw_body_assemble(catalog, "Orc", FALSE, FALSE, 0, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* --- the item map --- */

static void
test_item_map_builtin(void)
{
	g_autoptr(LfMwItemMap) map = NULL;
	g_autoptr(GError) error = NULL;
	g_auto(GStrv) iron = NULL;
	g_auto(GStrv) glass_gloves = NULL;
	g_auto(GStrv) silver_gloves = NULL;
	g_auto(GStrv) unknown_material = NULL;
	g_auto(GStrv) unknown_template = NULL;
	g_auto(GStrv) robe = NULL;
	g_auto(GStrv) straps = NULL;
	g_auto(GStrv) gown = NULL;
	g_auto(GStrv) missing = NULL;
	g_auto(GStrv) missing_clothing = NULL;

	map = lf_mw_item_map_new(lf_tables_get_default(), &error);
	g_assert_no_error(error);

	iron = lf_mw_item_map_get_armor(map, 102, 512);
	g_assert_cmpuint(g_strv_length(iron), ==, 1);
	g_assert_cmpstr(iron[0], ==, "iron_cuirass");
	/* Daggerfall's gauntlets are both hands; glass has bracers */
	glass_gloves = lf_mw_item_map_get_armor(map, 103, 515);
	g_assert_cmpuint(g_strv_length(glass_gloves), ==, 2);
	g_assert_cmpstr(glass_gloves[0], ==, "glass_bracer_left");
	g_assert_cmpstr(glass_gloves[1], ==, "glass_bracer_right");
	/* silver has no gauntlets: steel stands in */
	silver_gloves = lf_mw_item_map_get_armor(map, 103, 514);
	g_assert_cmpstr(silver_gloves[0], ==, "steel_gauntlet_left");
	/* an unknown material dresses as iron, an unknown template as nothing */
	unknown_material = lf_mw_item_map_get_armor(map, 107, 4242);
	g_assert_cmpstr(unknown_material[0], ==, "iron_helmet");
	unknown_template = lf_mw_item_map_get_armor(map, 9999, 512);
	g_assert_cmpuint(g_strv_length(unknown_template), ==, 0);
	/* tower shields by material, chain through iron down to leather */
	missing = lf_mw_item_map_get_armor(map, 112, 256);
	g_assert_cmpstr(missing[0], ==, "iron_towershield");

	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 120, 9), ==, "daedric longsword");
	g_assert_cmpstr(lf_mw_item_map_get_weapon_kind(map, 120), ==, "longsword");
	/* iron has no staff: steel stands in */
	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 115, 0), ==, "steel staff");
	/* mithril falls back to silver, then steel */
	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 120, 5), ==, "silver longsword");
	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 121, 5), ==, "steel katana");
	/* gaps G8: arrows for the quiver; mithril's fall back to silver */
	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 131, 0), ==, "iron arrow");
	g_assert_cmpstr(lf_mw_item_map_get_weapon(map, 131, 5), ==, "silver arrow");
	g_assert_cmpstr(lf_mw_item_map_get_weapon_kind(map, 131), ==, "arrow");
	g_assert_null(lf_mw_item_map_get_weapon(map, 132, 0));
	g_assert_null(lf_mw_item_map_get_weapon(map, 4242, 0));

	robe = lf_mw_item_map_get_clothing(map, 163);
	g_assert_cmpstr(robe[0], ==, "common_robe_01");
	straps = lf_mw_item_map_get_clothing(map, 141);
	g_assert_cmpuint(g_strv_length(straps), ==, 0);
	gown = lf_mw_item_map_get_clothing(map, 195);
	g_assert_cmpuint(g_strv_length(gown), ==, 2);
	missing_clothing = lf_mw_item_map_get_clothing(map, 4242);
	g_assert_null(missing_clothing[0]);
}

static LfMwItemMap *
map_from_yaml(
	const gchar  *yaml,
	GError      **error
){
	g_autoptr(LfTables) tables = lf_tables_new();
	g_autoptr(GError) load = NULL;

	g_assert_true(lf_tables_load_data(tables, LF_MW_ITEM_MAP_TABLE, yaml, &load));
	g_assert_no_error(load);
	return lf_mw_item_map_new(tables, error);
}

static void
test_item_map_failures(void)
{
	g_autoptr(LfTables) empty = lf_tables_new();
	g_autoptr(GError) error = NULL;
	static const gchar *const head =
		"provenance:\n  source: \"tests\"\n  license: \"AGPL-3.0-or-later\"\ndata:\n";
	g_autofree gchar *cycle = NULL;
	g_autofree gchar *dangling = NULL;
	g_autofree gchar *no_template = NULL;
	g_autofree gchar *good = NULL;
	g_autoptr(LfMwItemMap) map = NULL;
	g_auto(GStrv) mine = NULL;

	g_assert_null(lf_mw_item_map_new(empty, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	cycle = g_strconcat(head,
		"  armor: []\n  weapons: []\n  clothing: []\n"
		"  armor-materials:\n    - { material: 1, fallback: 2, ids: {} }\n    - { material: 2, fallback: 1, ids: {} }\n"
		"  weapon-materials: []\n", NULL);
	g_assert_null(map_from_yaml(cycle, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_assert_nonnull(strstr(error->message, "cycle"));
	g_clear_error(&error);

	dangling = g_strconcat(head,
		"  armor: []\n  weapons: []\n  clothing: []\n  armor-materials: []\n"
		"  weapon-materials:\n    - { material: 1, fallback: 7, ids: {} }\n", NULL);
	g_assert_null(map_from_yaml(dangling, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	no_template = g_strconcat(head,
		"  armor:\n    - { pieces: [cuirass] }\n  weapons: []\n  clothing: []\n"
		"  armor-materials: []\n  weapon-materials: []\n", NULL);
	g_assert_null(map_from_yaml(no_template, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_INVALID_DATA);
	g_clear_error(&error);

	good = g_strconcat(head,
		"  armor:\n    - { template: 1, pieces: [cuirass] }\n  weapons: []\n  clothing: []\n"
		"  armor-materials:\n    - { material: 0, fallback: -1, ids: { cuirass: my_cuirass } }\n"
		"  weapon-materials: []\n", NULL);
	map = map_from_yaml(good, &error);
	g_assert_no_error(error);
	mine = lf_mw_item_map_get_armor(map, 1, 0);
	g_assert_cmpstr(mine[0], ==, "my_cuirass");
}

/* --- moves --- */

static void
test_swing_mapping(void)
{
	g_autofree gchar *start = NULL;
	g_autofree gchar *hit = NULL;
	g_autofree gchar *stop = NULL;

	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_UP), ==, "thrust");
	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_DOWN), ==, "chop");
	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_LEFT), ==, "slash");
	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_RIGHT), ==, "slash");
	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_UP_LEFT), ==, "slash");
	g_assert_cmpstr(lf_mw_attack_for_swing(LF_SWING_DIRECTION_DOWN_RIGHT), ==, "slash");
	g_assert_null(lf_mw_attack_for_swing(LF_SWING_DIRECTION_NONE));

	g_assert_true(lf_mw_attack_get_markers(LF_MW_STANCE_ONE_HAND, "chop", &start, &hit, &stop));
	g_assert_cmpstr(start, ==, "chop start");
	g_assert_cmpstr(hit, ==, "chop hit");
	g_assert_cmpstr(stop, ==, "chop small follow stop");
	g_clear_pointer(&start, g_free);
	g_clear_pointer(&hit, g_free);
	g_clear_pointer(&stop, g_free);
	g_assert_true(lf_mw_attack_get_markers(LF_MW_STANCE_BOW, NULL, &start, &hit, &stop));
	g_assert_cmpstr(hit, ==, "shoot release");
	g_clear_pointer(&start, g_free);
	g_clear_pointer(&hit, g_free);
	g_clear_pointer(&stop, g_free);
	g_assert_false(lf_mw_attack_get_markers(LF_MW_STANCE_NONE, "chop", &start, &hit, &stop));
	g_assert_false(lf_mw_attack_get_markers(LF_MW_STANCE_ONE_HAND, "kick", &start, &hit, &stop));
	g_assert_null(start);
}

static void
test_stances(void)
{
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_NONE, NULL), ==, LF_MW_STANCE_NONE);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_MELEE, NULL), ==, LF_MW_STANCE_HAND_TO_HAND);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_BOW, NULL), ==, LF_MW_STANCE_BOW);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_STAFF, NULL), ==, LF_MW_STANCE_TWO_WIDE);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_BATTLEAXE, NULL), ==, LF_MW_STANCE_TWO_CLOSE);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_DAGGER, NULL), ==, LF_MW_STANCE_ONE_HAND);
	/* Daggerfall's long blades are one- or two-handed by their kind */
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_LONG_BLADE, "claymore"), ==, LF_MW_STANCE_TWO_CLOSE);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_LONG_BLADE, "longsword"), ==, LF_MW_STANCE_ONE_HAND);
	g_assert_cmpint(lf_mw_stance_for_weapon(LF_WEAPON_TYPE_STAFF, "staff"), ==, LF_MW_STANCE_TWO_WIDE);

	g_assert_cmpstr(lf_mw_stance_get_attack_group(LF_MW_STANCE_ONE_HAND), ==, "weapononehand");
	g_assert_cmpstr(lf_mw_stance_get_attack_group(LF_MW_STANCE_TWO_CLOSE), ==, "weapontwohand");
	g_assert_cmpstr(lf_mw_stance_get_attack_group(LF_MW_STANCE_TWO_WIDE), ==, "weapontwowide");
	g_assert_cmpstr(lf_mw_stance_get_attack_group(LF_MW_STANCE_HAND_TO_HAND), ==, "handtohand");
	g_assert_null(lf_mw_stance_get_attack_group(LF_MW_STANCE_NONE));
	g_assert_cmpstr(lf_mw_stance_get_suffix(LF_MW_STANCE_TWO_WIDE), ==, "2w");
	g_assert_cmpstr(lf_mw_stance_get_suffix(LF_MW_STANCE_NONE), ==, "");
}

static void
check_group(
	LfMwMotion   motion,
	LfMwStance   stance,
	const gchar *expected
){
	g_autofree gchar *group = lf_mw_motion_get_group(motion, stance);

	g_assert_cmpstr(group, ==, expected);
}

static void
test_motions(void)
{
	check_group(LF_MW_MOTION_IDLE, LF_MW_STANCE_NONE, "idle");
	check_group(LF_MW_MOTION_IDLE, LF_MW_STANCE_ONE_HAND, "idle1h");
	check_group(LF_MW_MOTION_IDLE, LF_MW_STANCE_SPELL, "idlespell");
	check_group(LF_MW_MOTION_WALK, LF_MW_STANCE_NONE, "walkforward");
	check_group(LF_MW_MOTION_RUN, LF_MW_STANCE_TWO_CLOSE, "runforward2c");
	check_group(LF_MW_MOTION_SNEAK, LF_MW_STANCE_HAND_TO_HAND, "sneakforwardhh");
	check_group(LF_MW_MOTION_JUMP, LF_MW_STANCE_NONE, "jump");
	check_group(LF_MW_MOTION_SWIM, LF_MW_STANCE_ONE_HAND, "swimwalkforward");
	check_group(LF_MW_MOTION_SWIM_IDLE, LF_MW_STANCE_NONE, "idleswim");
	check_group(LF_MW_MOTION_DEATH, LF_MW_STANCE_NONE, "death1");
	check_group(LF_MW_MOTION_ATTACK, LF_MW_STANCE_TWO_WIDE, "weapontwowide");
	check_group(LF_MW_MOTION_CAST, LF_MW_STANCE_NONE, "spellcast");
	check_group(LF_MW_MOTION_HANG, LF_MW_STANCE_ONE_HAND, "idle");
	check_group(LF_MW_MOTION_VAULT, LF_MW_STANCE_NONE, "jump");

	/* the M10 parkour states */
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_NONE), ==, LF_MW_MOTION_IDLE);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_MANTLE), ==, LF_MW_MOTION_MANTLE);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_CLAMBER), ==, LF_MW_MOTION_CLAMBER);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_VAULT), ==, LF_MW_MOTION_VAULT);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_HANG), ==, LF_MW_MOTION_HANG);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_CLIMB), ==, LF_MW_MOTION_CLIMB);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_LOWER), ==, LF_MW_MOTION_LOWER);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_LEAP), ==, LF_MW_MOTION_LEAP);
	g_assert_cmpint(lf_mw_motion_for_parkour(LF_PARKOUR_STATE_FLIGHT), ==, LF_MW_MOTION_JUMP);

	g_assert_true(lf_mw_motion_loops(LF_MW_MOTION_WALK));
	g_assert_true(lf_mw_motion_loops(LF_MW_MOTION_HANG));
	g_assert_false(lf_mw_motion_loops(LF_MW_MOTION_ATTACK));
	g_assert_false(lf_mw_motion_loops(LF_MW_MOTION_DEATH));
	g_assert_true(lf_mw_motion_has_pose(LF_MW_MOTION_CLIMB));
	g_assert_true(lf_mw_motion_has_pose(LF_MW_MOTION_HOLD_MAP));
	g_assert_false(lf_mw_motion_has_pose(LF_MW_MOTION_RUN));
}

static void
test_effects(void)
{
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_DESTRUCTION, LF_EFFECT_ELEMENT_FIRE, LF_MW_EFFECT_CAST),
	                ==, "meshes/e/magic_cast_dst.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_DESTRUCTION, LF_EFFECT_ELEMENT_COLD, LF_MW_EFFECT_HIT),
	                ==, "meshes/e/magic_hit_frost.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_DESTRUCTION, LF_EFFECT_ELEMENT_POISON, LF_MW_EFFECT_AREA),
	                ==, "meshes/e/magic_area_poison.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_RESTORATION, LF_EFFECT_ELEMENT_NONE, LF_MW_EFFECT_CAST),
	                ==, "meshes/e/magic_cast_restore.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_THAUMATURGY, LF_EFFECT_ELEMENT_NONE, LF_MW_EFFECT_HIT),
	                ==, "meshes/e/magic_hit_alter.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_ILLUSION, LF_EFFECT_ELEMENT_NONE, LF_MW_EFFECT_AREA),
	                ==, "meshes/e/magic_area_ill.nif");
	g_assert_cmpstr(lf_mw_effect_get_mesh(LF_SKILL_MYSTICISM, LF_EFFECT_ELEMENT_NONE, LF_MW_EFFECT_CAST),
	                ==, "meshes/e/magic_cast_myst.nif");
}

/* --- the skeleton --- */

static void
test_skeleton_bind(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	const gfloat *hand;
	const gfloat *bind;
	gfloat inverse[16];
	gfloat product[16];

	g_assert_cmpuint(lf_mw_skeleton_get_node_count(skeleton), ==, 15);
	g_assert_cmpint(lf_mw_skeleton_find_node(skeleton, "bip01 r hand"), ==,
	                lf_mw_skeleton_find_node(skeleton, "Bip01 R Hand"));
	g_assert_cmpint(lf_mw_skeleton_find_node(skeleton, "nothing"), ==, -1);
	g_assert_cmpint(lf_mw_skeleton_find_node(skeleton, NULL), ==, -1);
	g_assert_cmpint(lf_mw_skeleton_get_node_parent(skeleton, 0), ==, -1);
	g_assert_cmpint(lf_mw_skeleton_get_node_parent(skeleton, 99), ==, -1);
	g_assert_null(lf_mw_skeleton_get_world(skeleton, 99));
	hand = node_world(skeleton, "Bip01 R Hand");
	g_assert_cmpfloat_with_epsilon(hand[12], 10.0, EPS);
	g_assert_cmpfloat_with_epsilon(hand[14], 60.0, EPS);
	hand = node_world(skeleton, "Weapon Bone");
	g_assert_cmpfloat_with_epsilon(hand[13], 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(hand[14], 58.0, EPS);

	/* the rigid inverse undoes the bind */
	bind = lf_mw_skeleton_get_bind_world(skeleton, (guint)lf_mw_skeleton_find_node(skeleton, "Bip01 L Hand"));
	lf_mw_matrix_invert_rigid(bind, inverse);
	lf_mw_matrix_multiply(bind, inverse, product);
	g_assert_cmpfloat_with_epsilon(product[0], 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(product[12], 0.0, EPS);
	g_assert_cmpfloat_with_epsilon(product[14], 0.0, EPS);
}

static void
test_skeleton_animation(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwAnimation) kf = biped_kf();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	const gfloat *hand;
	const gfloat *root;
	gfloat t[3];

	/* at 4.5 s the right upper arm is turned 90 degrees about X: the
	 * hand, 40 below the shoulder, swings to 40 in front (+Y) */
	g_assert_cmpuint(lf_mw_skeleton_apply_animation(skeleton, kf, 4.5f, 1.0f, TRUE), ==, 2);
	lf_mw_skeleton_update(skeleton);
	hand = node_world(skeleton, "Bip01 R Hand");
	g_assert_cmpfloat_with_epsilon(hand[12], 10.0, EPS);
	g_assert_cmpfloat_with_epsilon(hand[13], 40.0, 1e-2);
	g_assert_cmpfloat_with_epsilon(hand[14], 100.0, 1e-2);
	/* the root's sideways motion is locked in place */
	root = node_world(skeleton, "Bip01");
	g_assert_cmpfloat_with_epsilon(root[12], 0.0, EPS);

	/* without the lock the root moves 5 to the side */
	lf_mw_skeleton_reset(skeleton);
	lf_mw_skeleton_apply_animation(skeleton, kf, 0.0f, 1.0f, FALSE);
	lf_mw_skeleton_update(skeleton);
	root = node_world(skeleton, "Bip01");
	g_assert_cmpfloat_with_epsilon(root[12], 5.0, EPS);

	/* half a blend from the bind pose gets half the turn (45 degrees) */
	lf_mw_skeleton_reset(skeleton);
	lf_mw_skeleton_apply_animation(skeleton, kf, 4.5f, 0.5f, TRUE);
	lf_mw_skeleton_update(skeleton);
	hand = node_world(skeleton, "Bip01 R Hand");
	g_assert_cmpfloat_with_epsilon(hand[13], 40.0 * sin(G_PI / 4.0), 0.05);
	g_assert_true(lf_mw_skeleton_get_local_pose(skeleton, 0, t, NULL, NULL));
	g_assert_false(lf_mw_skeleton_get_local_pose(skeleton, 99, t, NULL, NULL));
	g_assert_cmpuint(lf_mw_skeleton_apply_animation(skeleton, kf, 1.0f, 0.0f, TRUE), ==, 0);
}

static void
test_skeleton_rotations(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	static const gfloat y_axis[3] = { 0, 1, 0 };
	static const gfloat zero[3] = { 0, 0, 0 };
	const gfloat *hand;
	gint upper;

	/* a root-space turn of the upper arm about +Y by -90 degrees swings
	 * the arm out to the right: the hand goes from 40 under the shoulder
	 * to 40 beside it */
	upper = lf_mw_skeleton_find_node(skeleton, "Bip01 R UpperArm");
	g_assert_true(lf_mw_skeleton_rotate_node_world(skeleton, (guint)upper, y_axis, (gfloat)(-G_PI / 2.0)));
	hand = node_world(skeleton, "Bip01 R Hand");
	g_assert_cmpfloat_with_epsilon(hand[12], 50.0, 1e-2);
	g_assert_cmpfloat_with_epsilon(hand[14], 100.0, 1e-2);
	g_assert_false(lf_mw_skeleton_rotate_node_world(skeleton, 99, y_axis, 1.0f));
	g_assert_false(lf_mw_skeleton_rotate_node_world(skeleton, (guint)upper, zero, 1.0f));
	g_assert_false(lf_mw_skeleton_rotate_node(skeleton, (guint)upper, zero, 1.0f));
	g_assert_true(lf_mw_skeleton_rotate_node(skeleton, (guint)upper, y_axis, 0.5f));
}

static void
test_procedural_poses(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	const gfloat *hand;
	const gfloat *left;
	gfloat climb_a;
	gfloat climb_b;

	/* hanging: both hands above the shoulders */
	g_assert_cmpuint(lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_HANG, 0.0f), >=, 4);
	hand = node_world(skeleton, "Bip01 R Hand");
	left = node_world(skeleton, "Bip01 L Hand");
	g_assert_cmpfloat(hand[14], >, 130.0f);
	g_assert_cmpfloat(left[14], >, 130.0f);
	g_assert_cmpfloat(hand[12], >, 0.0f);
	g_assert_cmpfloat(left[12], <, 0.0f);

	/* holding the map: forearms raised in front */
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_HOLD_MAP, 0.0f), ==, 6);
	hand = node_world(skeleton, "Bip01 R Hand");
	g_assert_cmpfloat(hand[13], >, 15.0f);
	g_assert_cmpfloat(hand[14], >, 70.0f);

	/* climbing alternates with the phase */
	lf_mw_skeleton_reset(skeleton);
	lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_CLIMB, 0.25f);
	climb_a = node_world(skeleton, "Bip01 R Hand")[14];
	lf_mw_skeleton_reset(skeleton);
	lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_CLIMB, 0.75f);
	climb_b = node_world(skeleton, "Bip01 R Hand")[14];
	g_assert_cmpfloat(fabsf(climb_a - climb_b), >, 2.0f);

	/* mantling leans the body forward; motions without a pose add none */
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_MANTLE, 1.0f), >, 0);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 R Hand")[13], >, 10.0f);
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_VAULT, 0.5f), >, 0);
	g_assert_cmpuint(lf_mw_motion_apply_pose(skeleton, LF_MW_MOTION_WALK, 0.5f), ==, 0);
}

/* gaps (G10): photo mode's poses on the Morrowind skeleton */
static void
test_body_poses(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	gfloat rest_r[3];
	gfloat rest_l[3];
	const gfloat *hand;
	const gfloat *left;

	lf_mw_skeleton_update(skeleton);
	memcpy(rest_r, node_world(skeleton, "Bip01 R Hand") + 12, sizeof(rest_r));
	memcpy(rest_l, node_world(skeleton, "Bip01 L Hand") + 12, sizeof(rest_l));
	/* standing turns nothing */
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_STAND), ==, 0);

	/* a cheer: both hands over the head */
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_CHEER), >=, 4);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 R Hand")[14], >, 110.0f);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 L Hand")[14], >, 110.0f);

	/* a wave: the right hand up and out, the left where it was */
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_WAVE), >=, 2);
	hand = node_world(skeleton, "Bip01 R Hand");
	left = node_world(skeleton, "Bip01 L Hand");
	g_assert_cmpfloat(hand[14], >, rest_r[2] + 20.0f);
	g_assert_cmpfloat(fabsf(left[14] - rest_l[2]), <, 0.01f);

	/* a bow bends the back with the arms hanging straight; a slump brings the hands in front; at ease puts
	 * them behind */
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_BOW), >=, 3);
	g_assert_cmpfloat(fabsf(node_world(skeleton, "Bip01 R Hand")[12] - rest_r[0]), <, 0.5f);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 R Hand")[13], >=, rest_r[1] - 0.5f);
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_SLUMP), >=, 1);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 R Hand")[13], >, rest_r[1] + 2.0f);
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_LEAN), >=, 2);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 R Hand")[13], <, rest_r[1] - 2.0f);
	/* sitting: the hands planted behind, the body lowered */
	lf_mw_skeleton_reset(skeleton);
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, LF_BODY_POSE_SIT), >=, 2);
	g_assert_cmpfloat(node_world(skeleton, "Bip01 L Hand")[13], <, rest_l[1] - 2.0f);
	g_assert_cmpfloat(lf_mw_body_pose_get_drop(LF_BODY_POSE_SIT), >, 0.3f);
	g_assert_cmpfloat(lf_mw_body_pose_get_drop(LF_BODY_POSE_BOW), ==, 0.0f);
	/* a bad pose is standing */
	g_assert_cmpuint(lf_mw_body_pose_apply(skeleton, (LfBodyPose)99), ==, 0);
}

static void
test_sheath_transforms(void)
{
	g_autoptr(LfMwMesh) mesh = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = lf_mw_skeleton_new(mesh);
	static const gfloat z_axis[3] = { 0, 0, 1 };
	gfloat hip[16];
	gfloat back[16];
	gfloat turned[16];

	g_assert_cmpstr(lf_mw_sheath_get_bone(LF_MW_STANCE_ONE_HAND), ==, "Bip01 Pelvis");
	g_assert_cmpstr(lf_mw_sheath_get_bone(LF_MW_STANCE_BOW), ==, "Bip01 Spine2");
	g_assert_null(lf_mw_sheath_get_bone(LF_MW_STANCE_HAND_TO_HAND));
	g_assert_false(lf_mw_sheath_compute(skeleton, LF_MW_STANCE_NONE, hip));

	/* in the bind pose the placement is the bind-space one: the left
	 * hip, the blade (+Y of the weapon) pointing down and back */
	g_assert_true(lf_mw_sheath_compute(skeleton, LF_MW_STANCE_ONE_HAND, hip));
	g_assert_cmpfloat_with_epsilon(hip[12], -13.0, EPS);
	g_assert_cmpfloat_with_epsilon(hip[13], 3.0, EPS);
	g_assert_cmpfloat_with_epsilon(hip[14], 82.0, EPS);
	g_assert_cmpfloat(hip[6], <, -0.9f);
	g_assert_cmpfloat(hip[5], <, 0.0f);

	/* across the back: behind the body, the grip high */
	g_assert_true(lf_mw_sheath_compute(skeleton, LF_MW_STANCE_TWO_CLOSE, back));
	g_assert_cmpfloat(back[13], <, 0.0f);
	g_assert_cmpfloat(back[14], >, 110.0f);
	g_assert_cmpfloat(back[6], <, -0.8f);

	/* turning the pelvis 90 degrees about Z carries the sheath with it:
	 * the hip at (-13, 3) goes to (-3, -13) */
	lf_mw_skeleton_rotate_node_world(skeleton, (guint)lf_mw_skeleton_find_node(skeleton, "Bip01 Pelvis"),
	                                 z_axis, (gfloat)(G_PI / 2.0));
	g_assert_true(lf_mw_sheath_compute(skeleton, LF_MW_STANCE_ONE_HAND, turned));
	g_assert_cmpfloat_with_epsilon(turned[12], -3.0, 1e-2);
	g_assert_cmpfloat_with_epsilon(turned[13], -13.0, 1e-2);
	g_assert_cmpfloat_with_epsilon(turned[14], 82.0, 1e-2);
}

/* --- the actor --- */

static LfMwActor *
make_actor(
	LfMwVfs            *vfs,
	gboolean            first_person,
	const gchar *const *worn
){
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwBodyPlan) plan = NULL;
	g_autoptr(LfMwMesh) skeleton = biped_mesh();
	g_autoptr(GError) error = NULL;
	LfMwActor *actor;

	plan = lf_mw_body_assemble(catalog, "Breton", FALSE, first_person, 0, 0, worn, &error);
	g_assert_no_error(error);
	actor = lf_mw_actor_new(vfs, skeleton, plan, &error);
	g_assert_no_error(error);
	g_assert_nonnull(actor);
	return actor;
}

static gint
find_part(
	LfMwActor    *actor,
	LfMwPartSlot  slot
){
	guint i;

	for (i = 0; i < lf_mw_actor_get_part_count(actor); i++)
		if (lf_mw_actor_get_part_slot(actor, i) == slot)
			return (gint)i;
	return -1;
}

static void
test_actor_parts(void)
{
	g_autoptr(LfMwVfs) vfs = bodies_vfs(TRUE);
	g_autoptr(LfMwActor) actor = make_actor(vfs, FALSE, NULL);
	g_autoptr(LfMwMesh) cached_a = NULL;
	g_autoptr(LfMwMesh) cached_b = NULL;
	gfloat skinned[9];
	const gfloat *bind;
	const gfloat *palette;
	const gfloat *forearm;
	gint chest;
	gint right;
	gint left;
	gint hand;

	/* chest and right hand from the skins file (the left hand has no
	 * shape there), both forearms; the head and hair meshes are absent */
	chest = find_part(actor, LF_MW_PART_SLOT_CUIRASS);
	hand = find_part(actor, LF_MW_PART_SLOT_RIGHT_HAND);
	right = find_part(actor, LF_MW_PART_SLOT_RIGHT_FOREARM);
	left = find_part(actor, LF_MW_PART_SLOT_LEFT_FOREARM);
	g_assert_cmpint(chest, >=, 0);
	g_assert_cmpint(hand, >=, 0);
	g_assert_cmpint(right, >=, 0);
	g_assert_cmpint(left, >=, 0);
	g_assert_cmpint(find_part(actor, LF_MW_PART_SLOT_LEFT_HAND), ==, -1);
	g_assert_cmpuint(lf_mw_actor_get_part_count(actor), ==, 4);
	g_assert_cmpuint(lf_mw_actor_get_skipped_count(actor), ==, 3);
	g_assert_true(lf_mw_actor_is_part_skinned(actor, (guint)chest));
	g_assert_false(lf_mw_actor_is_part_skinned(actor, (guint)right));
	g_assert_cmpstr(lf_mw_actor_get_part_texture(actor, (guint)chest), ==, "tx_test_skin.tga");
	g_assert_null(lf_mw_actor_get_part_mesh(actor, 99));

	/* the skinned chest in the bind pose sits where the file put it */
	lrg_skinned_mesh_skin(lf_mw_actor_get_part_mesh(actor, (guint)chest), skinned, NULL);
	g_assert_cmpfloat_with_epsilon(skinned[0], -2.0, EPS);
	g_assert_cmpfloat_with_epsilon(skinned[2], 98.0, EPS);

	/* a rigid forearm's palette is its attach node; the left one is
	 * mirrored across X */
	forearm = node_world(lf_mw_actor_get_skeleton(actor), "Right Forearm");
	palette = lrg_skinned_mesh_get_palette(lf_mw_actor_get_part_mesh(actor, (guint)right));
	g_assert_cmpfloat_with_epsilon(palette[12], forearm[12], EPS);
	g_assert_cmpfloat_with_epsilon(palette[14], forearm[14], EPS);
	bind = lrg_skinned_mesh_get_bind_positions(lf_mw_actor_get_part_mesh(actor, (guint)left));
	g_assert_cmpfloat_with_epsilon(bind[0], -1.0, EPS);
	g_assert_cmpfloat_with_epsilon(bind[3], -2.0, EPS);
	lrg_skinned_mesh_skin(lf_mw_actor_get_part_mesh(actor, (guint)left), skinned, NULL);
	g_assert_cmpfloat_with_epsilon(skinned[0], -11.0, EPS);
	g_assert_cmpfloat_with_epsilon(skinned[2], 80.0, EPS);

	/* meshes are cached on the VFS */
	cached_a = lf_mw_actor_load_mesh(vfs, "b\\TEST_FOREARM.nif", NULL);
	cached_b = lf_mw_actor_load_mesh(vfs, "meshes/b/test_forearm.nif", NULL);
	g_assert_true(cached_a == cached_b);
}

static void
test_actor_animation(void)
{
	g_autoptr(LfMwVfs) vfs = bodies_vfs(TRUE);
	g_autoptr(LfMwActor) actor = make_actor(vfs, FALSE, NULL);
	g_autoptr(LfMwAnimation) kf = biped_kf();
	g_autoptr(GError) error = NULL;
	gfloat start;
	gfloat stop;
	gfloat bind_hand[9];
	gfloat posed_hand[9];
	gfloat weapon[16];
	gfloat lo[3];
	gfloat hi[3];
	gint hand;

	/* without a KF nothing plays */
	g_assert_false(lf_mw_actor_play(actor, LF_MW_MOTION_WALK));
	g_assert_null(lf_mw_actor_get_group(actor));

	lf_mw_actor_set_animation(actor, kf);
	g_assert_true(lf_mw_actor_play(actor, LF_MW_MOTION_IDLE));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "idle");
	g_assert_true(lf_mw_actor_play(actor, LF_MW_MOTION_WALK));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "walkforward");
	lf_mw_actor_get_time(actor, &start, &stop);
	g_assert_cmpfloat_with_epsilon(start, 1.0, EPS);
	g_assert_cmpfloat_with_epsilon(stop, 2.0, EPS);
	/* loops wrap */
	lf_mw_actor_advance(actor, 1.25f);
	g_assert_cmpfloat_with_epsilon(lf_mw_actor_get_time(actor, NULL, NULL), 1.25, EPS);

	/* a drawn one-handed weapon walks with walkforward1h; one the KF
	 * lacks (running) falls back to the plain group, then idle */
	g_assert_true(lf_mw_actor_set_weapon(actor, "w\\test_sword.nif", LF_MW_STANCE_ONE_HAND, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_mw_actor_get_stance(actor), ==, LF_MW_STANCE_ONE_HAND);
	lf_mw_actor_set_weapon_drawn(actor, TRUE);
	g_assert_true(lf_mw_actor_get_weapon_drawn(actor));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "walkforward1h");
	g_assert_true(lf_mw_actor_play(actor, LF_MW_MOTION_RUN));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "idle");
	g_assert_true(lf_mw_actor_play(actor, LF_MW_MOTION_IDLE));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "idle1h");

	/* the drawn weapon rides the weapon bone */
	lf_mw_actor_update_pose(actor);
	g_assert_true(lf_mw_actor_get_weapon_matrix(actor, weapon));
	g_assert_cmpfloat_with_epsilon(weapon[13], node_world(lf_mw_actor_get_skeleton(actor), "Weapon Bone")[13], EPS);
	g_assert_cmpfloat_with_epsilon(weapon[14], node_world(lf_mw_actor_get_skeleton(actor), "Weapon Bone")[14], EPS);

	/* a downward swing chops: 4 .. 5, the hand moves, then idle again */
	hand = find_part(actor, LF_MW_PART_SLOT_RIGHT_HAND);
	memcpy(bind_hand, lrg_skinned_mesh_get_bind_positions(lf_mw_actor_get_part_mesh(actor, (guint)hand)),
	       sizeof bind_hand);
	g_assert_true(lf_mw_actor_attack(actor, LF_SWING_DIRECTION_DOWN));
	g_assert_cmpint(lf_mw_actor_get_motion(actor), ==, LF_MW_MOTION_ATTACK);
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "weapononehand");
	lf_mw_actor_get_time(actor, &start, &stop);
	g_assert_cmpfloat_with_epsilon(start, 4.0, EPS);
	g_assert_cmpfloat_with_epsilon(stop, 5.0, EPS);
	lf_mw_actor_advance(actor, 0.5f);
	lf_mw_actor_update_pose(actor);
	lrg_skinned_mesh_skin(lf_mw_actor_get_part_mesh(actor, (guint)hand), posed_hand, NULL);
	g_assert_cmpfloat(posed_hand[1] - bind_hand[1], >, 30.0f);
	lf_mw_actor_advance(actor, 0.6f);
	g_assert_cmpint(lf_mw_actor_get_motion(actor), ==, LF_MW_MOTION_IDLE);
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "idle1h");

	/* a sideways swing slashes; its start is a continuation line */
	g_assert_true(lf_mw_actor_attack(actor, LF_SWING_DIRECTION_LEFT));
	lf_mw_actor_get_time(actor, &start, &stop);
	g_assert_cmpfloat_with_epsilon(start, 5.0, EPS);
	g_assert_cmpfloat_with_epsilon(stop, 6.0, EPS);
	/* the KF has no thrust */
	lf_mw_actor_advance(actor, 2.0f);
	g_assert_false(lf_mw_actor_attack(actor, LF_SWING_DIRECTION_UP));

	/* sheathed: the weapon rides the hip instead */
	lf_mw_actor_set_weapon_drawn(actor, FALSE);
	lf_mw_actor_update_pose(actor);
	g_assert_true(lf_mw_actor_get_weapon_matrix(actor, weapon));
	g_assert_cmpfloat_with_epsilon(weapon[12], -13.0, EPS);
	lf_mw_actor_set_sheathing(actor, FALSE);
	g_assert_false(lf_mw_actor_get_weapon_matrix(actor, weapon));

	/* casting plays the target cast and shows the effect (a particle
	 * effect becomes a card) for its length */
	g_assert_true(lf_mw_actor_cast(actor, "meshes/e/magic_cast_dst.nif"));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "spellcast");
	g_assert_cmpfloat_with_epsilon(lf_mw_actor_get_effect_time(actor), 1.0, EPS);
	lf_mw_actor_advance(actor, 0.5f);
	g_assert_cmpfloat_with_epsilon(lf_mw_actor_get_effect_time(actor), 0.5, EPS);
	lf_mw_actor_advance(actor, 1.0f);
	g_assert_cmpfloat_with_epsilon(lf_mw_actor_get_effect_time(actor), 0.0, EPS);
	g_assert_false(lf_mw_actor_show_effect(actor, "meshes/e/nothing.nif", 1.0f));

	/* a parkour hang: arms up over the body's bounds */
	lf_mw_actor_play(actor, LF_MW_MOTION_HANG);
	lf_mw_actor_set_pose_phase(actor, 0.5f);
	lf_mw_actor_update_pose(actor);
	g_assert_true(lf_mw_actor_get_bounds(actor, lo, hi));
	g_assert_cmpfloat(hi[2], >, 130.0f);

	/* a weapon that cannot load keeps the old one */
	g_assert_false(lf_mw_actor_set_weapon(actor, "w\\missing.nif", LF_MW_STANCE_TWO_CLOSE, &error));
	g_assert_nonnull(error);
	g_assert_cmpint(lf_mw_actor_get_stance(actor), ==, LF_MW_STANCE_ONE_HAND);
	g_assert_true(lf_mw_actor_set_weapon(actor, NULL, LF_MW_STANCE_HAND_TO_HAND, NULL));
	g_assert_cmpint(lf_mw_actor_get_stance(actor), ==, LF_MW_STANCE_HAND_TO_HAND);
}

static void
test_actor_armour_and_failures(void)
{
	g_autoptr(LfMwVfs) vfs = bodies_vfs(TRUE);
	static const gchar *const kit[] = { "test_cuirass", NULL };
	g_autoptr(LfMwActor) armoured = make_actor(vfs, FALSE, kit);
	g_autoptr(LfMwActor) arms = make_actor(vfs, TRUE, NULL);
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwBodyPlan) bare = NULL;
	g_autoptr(LfMwMesh) skeleton = biped_mesh();
	g_autoptr(GError) error = NULL;
	gint chest;
	guint i;

	/* the cuirass replaces the skin chest: a rigid plate on "Chest" */
	chest = find_part(armoured, LF_MW_PART_SLOT_CUIRASS);
	g_assert_cmpint(chest, >=, 0);
	g_assert_false(lf_mw_actor_is_part_skinned(armoured, (guint)chest));
	g_assert_cmpstr(lf_mw_actor_get_part_texture(armoured, (guint)chest), ==, "tx_test_part.tga");

	/* the first-person arms have only arm parts */
	g_assert_cmpuint(lf_mw_actor_get_part_count(arms), >, 0);
	for (i = 0; i < lf_mw_actor_get_part_count(arms); i++)
		g_assert_true(lf_mw_part_slot_is_first_person(lf_mw_actor_get_part_slot(arms, i)));

	/* a plan whose meshes are all missing builds nothing */
	bare = lf_mw_body_assemble(catalog, "Breton", TRUE, FALSE, 0, 0, NULL, NULL);
	{
		g_autoptr(LfMwVfs) empty = lf_mw_vfs_new();

		g_assert_null(lf_mw_actor_new(empty, skeleton, bare, &error));
		g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	}
}

/* --- the layer --- */

static void
test_layer(void)
{
	g_autoptr(LfMwVfs) vfs = bodies_vfs(TRUE);
	g_autoptr(LfMwVfs) no_skeleton = bodies_vfs(FALSE);
	g_autoptr(LfMwCatalog) catalog = bodies_catalog();
	g_autoptr(LfMwItemMap) map = NULL;
	g_autoptr(LfMwLayer) layer = NULL;
	g_autoptr(LfMwActor) body = NULL;
	g_autoptr(LfMwActor) arms = NULL;
	g_autoptr(GError) error = NULL;

	map = lf_mw_item_map_new(lf_tables_get_default(), &error);
	g_assert_no_error(error);

	g_assert_null(lf_mw_layer_new(no_skeleton, catalog, map, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);

	layer = lf_mw_layer_new(vfs, catalog, map, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mw_layer_get_vfs(layer) == vfs);
	g_assert_true(lf_mw_layer_get_catalog(layer) == catalog);
	g_assert_true(lf_mw_layer_get_item_map(layer) == map);

	/* a Daggerfall Breton idles in the Morrowind body */
	body = lf_mw_layer_create_actor(layer, LF_RACE_BRETON, FALSE, FALSE, 0, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_cmpstr(lf_mw_actor_get_group(body), ==, "idle");
	g_assert_cmpstr(lf_mw_body_plan_get_race(lf_mw_actor_get_plan(body)), ==, "Breton");
	arms = lf_mw_layer_create_actor(layer, LF_RACE_NONE, FALSE, TRUE, 0, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mw_body_plan_is_first_person(lf_mw_actor_get_plan(arms)));
	/* the fixture has no Nord parts */
	g_assert_null(lf_mw_layer_create_actor(layer, LF_RACE_NORD, FALSE, FALSE, 0, 0, NULL, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);

	/* the weapon template's mesh, through the item map and the record */
	g_assert_cmpstr(lf_mw_layer_get_weapon_model(layer, 120, 0), ==, "w\\test_sword.nif");
	g_assert_null(lf_mw_layer_get_weapon_model(layer, 120, 9));
}

static void
test_layer_without_install(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *empty = NULL;

	/* an explicit path holding no Morrowind data: a clear error, the
	 * game stays classic */
	empty = g_build_filename(g_get_user_data_dir(), "no-morrowind", NULL);
	g_mkdir_with_parents(empty, 0700);
	g_object_set(config, "morrowind-path", empty, "morrowind-autodetect", FALSE, NULL);
	g_unsetenv(LF_MW_INSTALL_ENV);
	g_assert_null(lf_mw_layer_new_from_config(config, &error));
	g_assert_nonnull(error);
	g_assert_nonnull(strstr(error->message, "morrowind.path"));
	g_assert_nonnull(strstr(error->message, "classic"));
}

static void
test_layer_fake_install(void)
{
	g_autoptr(LfConfig) config = lf_config_new();
	g_autoptr(GError) error = NULL;
	g_autofree gchar *root = NULL;

	/* the canned install has no skeletons: found, but not enough */
	root = g_build_filename(g_get_user_data_dir(), "fake-morrowind", NULL);
	lf_test_mw_write_install(root, TRUE);
	g_object_set(config, "morrowind-path", root, "morrowind-autodetect", FALSE, NULL);
	g_unsetenv(LF_MW_INSTALL_ENV);
	g_assert_null(lf_mw_layer_new_from_config(config, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
}

/* --- markers --- */

static void
test_markers(void)
{
	g_autoptr(LfMwAnimation) kf = biped_kf();
	gfloat t;
	gfloat a;
	gfloat b;

	g_assert_true(lf_mw_animation_find_marker(kf, "WEAPONONEHAND", "Chop Hit", &t));
	g_assert_cmpfloat_with_epsilon(t, 4.5, EPS);
	/* "Slash Start" is a continuation line of the 5 s key */
	g_assert_true(lf_mw_animation_find_marker(kf, "weapononehand", "slash start", &t));
	g_assert_cmpfloat_with_epsilon(t, 5.0, EPS);
	g_assert_false(lf_mw_animation_find_marker(kf, "weapononehand", "thrust start", NULL));
	g_assert_false(lf_mw_animation_find_marker(kf, "nothing", "start", NULL));
	g_assert_true(lf_mw_animation_find_marker_range(kf, "spellcast", "target start", "target stop", &a, &b));
	g_assert_cmpfloat_with_epsilon(a, 7.0, EPS);
	g_assert_cmpfloat_with_epsilon(b, 8.0, EPS);
	/* a stop before the start does not count */
	g_assert_false(lf_mw_animation_find_marker_range(kf, "weapononehand", "slash start", "chop hit", NULL, NULL));
}

/* gaps G8: a layer over one branch, the quiver, the nocked arrow, the
 * shield's block */
static void
test_actor_gear(void)
{
	g_autoptr(LfMwVfs) vfs = bodies_vfs(TRUE);
	g_autoptr(LfMwActor) actor = make_actor(vfs, FALSE, NULL);
	g_autoptr(LfMwActor) arms = make_actor(vfs, TRUE, NULL);
	g_autoptr(LfMwAnimation) kf = biped_kf();
	g_autoptr(LfMwMesh) biped = biped_mesh();
	g_autoptr(LfMwSkeleton) skeleton = NULL;
	g_autoptr(GError) error = NULL;
	gfloat weapon[16];
	gfloat arrow[16];
	gfloat quiver[16];
	gint root;
	guint k;

	/* one branch only: the arm's track, not the root's */
	skeleton = lf_mw_skeleton_new(biped);
	root = lf_mw_skeleton_find_node(skeleton, "Bip01");
	g_assert_cmpint(root, >=, 0);
	g_assert_cmpuint(lf_mw_skeleton_apply_animation_branch(skeleton, kf, 4.5f, 1.0f, "Bip01 R UpperArm"), ==, 1);
	g_assert_cmpuint(lf_mw_skeleton_apply_animation_branch(skeleton, kf, 4.5f, 1.0f, "Bip01 Pelvis"), ==, 1);
	g_assert_cmpuint(lf_mw_skeleton_apply_animation_branch(skeleton, kf, 4.5f, 1.0f, "Bip01 L UpperArm"), ==, 0);
	g_assert_cmpuint(lf_mw_skeleton_apply_animation_branch(skeleton, kf, 4.5f, 1.0f, "No Such Bone"), ==, 0);
	lf_mw_skeleton_update(skeleton);
	g_assert_cmpfloat_with_epsilon(lf_mw_skeleton_get_world(skeleton, (guint)root)[12],
	                               lf_mw_skeleton_get_bind_world(skeleton, (guint)root)[12], EPS);
	g_assert_cmpuint(lf_mw_skeleton_apply_animation_branch(skeleton, kf, 4.5f, 1.0f, "Bip01"), ==, 2);

	lf_mw_actor_set_animation(actor, kf);
	/* no shield: no block */
	g_assert_false(lf_mw_actor_block(actor));
	g_assert_false(lf_mw_actor_is_blocking(actor));

	/* a bow and its arrows: the quiver shows at most six */
	g_assert_true(lf_mw_actor_set_weapon(actor, "w\\test_bow.nif", LF_MW_STANCE_BOW, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 0);
	g_assert_false(lf_mw_actor_get_quiver_matrix(actor, quiver));
	g_assert_true(lf_mw_actor_set_ammo(actor, "w\\test_arrow.nif", &error));
	g_assert_no_error(error);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 0);
	lf_mw_actor_set_ammo_count(actor, 9);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 6);
	lf_mw_actor_set_ammo_count(actor, 2);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 2);
	lf_mw_actor_update_pose(actor);
	g_assert_true(lf_mw_actor_get_quiver_matrix(actor, quiver));
	/* on the right, below the belt */
	g_assert_cmpfloat(quiver[12], >, 5.0f);
	g_assert_true(lf_mw_actor_set_ammo(actor, "w\\test_arrow.nif", NULL));
	/* a missing model shows nothing and is not retried */
	g_assert_false(lf_mw_actor_set_ammo(actor, "w\\missing_arrow.nif", &error));
	g_assert_nonnull(error);
	g_clear_error(&error);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 0);
	g_assert_true(lf_mw_actor_set_ammo(actor, "w\\missing_arrow.nif", NULL));
	g_assert_true(lf_mw_actor_set_ammo(actor, "w\\test_arrow.nif", NULL));

	/* the shot: the arrow is on the bow's arrow bone from attach to release */
	lf_mw_actor_set_weapon_drawn(actor, TRUE);
	g_assert_true(lf_mw_actor_attack(actor, LF_SWING_DIRECTION_LEFT));
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "bowandarrow");
	lf_mw_actor_update_pose(actor);
	g_assert_false(lf_mw_actor_get_arrow_matrix(actor, arrow));
	lf_mw_actor_advance(actor, 0.4f);
	lf_mw_actor_update_pose(actor);
	g_assert_true(lf_mw_actor_get_weapon_matrix(actor, weapon));
	g_assert_true(lf_mw_actor_get_arrow_matrix(actor, arrow));
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat_with_epsilon(arrow[12 + k], weapon[12 + k] + 5.0f * weapon[4 + k], 1e-3);
	lf_mw_actor_set_ammo_count(actor, 0);
	g_assert_false(lf_mw_actor_get_arrow_matrix(actor, arrow));
	lf_mw_actor_set_ammo_count(actor, 3);
	lf_mw_actor_advance(actor, 0.5f);
	lf_mw_actor_update_pose(actor);
	g_assert_false(lf_mw_actor_get_arrow_matrix(actor, arrow));

	/* no bow, no quiver; the arms never carry one */
	g_assert_true(lf_mw_actor_set_weapon(actor, NULL, LF_MW_STANCE_HAND_TO_HAND, NULL));
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(actor), ==, 0);
	g_assert_true(lf_mw_actor_set_weapon(arms, "w\\test_bow.nif", LF_MW_STANCE_BOW, NULL));
	g_assert_true(lf_mw_actor_set_ammo(arms, "w\\test_arrow.nif", NULL));
	lf_mw_actor_set_ammo_count(arms, 4);
	g_assert_cmpuint(lf_mw_actor_get_quiver_count(arms), ==, 0);
	g_assert_false(lf_mw_actor_get_quiver_matrix(arms, quiver));

	/* a sword drawn over the walk: the upper body takes the held pose
	 * (the fixture has no "Bip01 Spine1", so the pose is the walk's) */
	g_assert_true(lf_mw_actor_set_weapon(actor, "w\\test_sword.nif", LF_MW_STANCE_ONE_HAND, NULL));
	g_assert_true(lf_mw_actor_play(actor, LF_MW_MOTION_WALK));
	lf_mw_actor_update_pose(actor);
	g_assert_cmpstr(lf_mw_actor_get_group(actor), ==, "walkforward1h");
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/mw-layer/race-mapping", test_race_mapping);
	g_test_add_func("/mw-layer/body-poses", test_body_poses);
	g_test_add_func("/mw-layer/slots", test_slots);
	g_test_add_func("/mw-layer/catalog", test_catalog);
	g_test_add_func("/mw-layer/catalog-override", test_catalog_override);
	g_test_add_func("/mw-layer/assemble/male", test_assemble_male);
	g_test_add_func("/mw-layer/assemble/female-first-person", test_assemble_female_and_first_person);
	g_test_add_func("/mw-layer/assemble/worn", test_assemble_worn);
	g_test_add_func("/mw-layer/item-map/builtin", test_item_map_builtin);
	g_test_add_func("/mw-layer/item-map/failures", test_item_map_failures);
	g_test_add_func("/mw-layer/moves/swings", test_swing_mapping);
	g_test_add_func("/mw-layer/moves/stances", test_stances);
	g_test_add_func("/mw-layer/moves/motions", test_motions);
	g_test_add_func("/mw-layer/moves/effects", test_effects);
	g_test_add_func("/mw-layer/markers", test_markers);
	g_test_add_func("/mw-layer/skeleton/bind", test_skeleton_bind);
	g_test_add_func("/mw-layer/skeleton/animation", test_skeleton_animation);
	g_test_add_func("/mw-layer/skeleton/rotations", test_skeleton_rotations);
	g_test_add_func("/mw-layer/skeleton/poses", test_procedural_poses);
	g_test_add_func("/mw-layer/sheath", test_sheath_transforms);
	g_test_add_func("/mw-layer/actor/parts", test_actor_parts);
	g_test_add_func("/mw-layer/actor/animation", test_actor_animation);
	g_test_add_func("/mw-layer/actor/armour-failures", test_actor_armour_and_failures);
	g_test_add_func("/mw-layer/actor/gear", test_actor_gear);
	g_test_add_func("/mw-layer/layer", test_layer);
	g_test_add_func("/mw-layer/layer/no-install", test_layer_without_install);
	g_test_add_func("/mw-layer/layer/fake-install", test_layer_fake_install);
	return g_test_run();
}
