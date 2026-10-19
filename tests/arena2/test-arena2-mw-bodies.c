/*
 * test-arena2-mw-bodies.c - the Morrowind layer (M14 U14.4) against the
 * player's own Morrowind install (make test-arena2)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Skips without an install.  Builds the layer once, then for every
 * Daggerfall race and both sexes assembles a third-person body and the
 * first-person arms, animates idle and walk (and an attack with a
 * mapped weapon), and checks that parts were built and the posed body
 * stands about a man's height.  Also maps every Daggerfall armour,
 * weapon and clothing template the table names to records the
 * player's masters hold.  Gaps G8: every spell effect mesh's particle
 * systems are found and run, and give live particles; a long bow shows
 * its quiver and nocks an iron arrow; a struck guard raises his shield.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

#include "mw/lf-mw-effects-private.h"

static LfMwInstall *install = NULL;
static LfMwLayer *layer = NULL;

static LfMwLayer *
require_layer(void)
{
	if (install == NULL) {
		g_test_skip("no Morrowind install (set LIBREFALL_MORROWIND or install it; it is optional)");
		return NULL;
	}
	if (layer == NULL) {
		g_autoptr(GError) error = NULL;

		layer = lf_mw_layer_new_for_install(install, &error);
		g_assert_no_error(error);
	}
	return layer;
}

static void
animate(
	LfMwActor  *actor,
	LfMwMotion  motion
){
	guint step;

	g_assert_true(lf_mw_actor_play(actor, motion));
	for (step = 0; step < 30; step++) {
		lf_mw_actor_advance(actor, 1.0f / 15.0f);
		lf_mw_actor_update_pose(actor);
	}
}

static void
test_every_race(void)
{
	static const LfRace races[] = {
		LF_RACE_BRETON, LF_RACE_REDGUARD, LF_RACE_NORD, LF_RACE_DARK_ELF,
		LF_RACE_HIGH_ELF, LF_RACE_WOOD_ELF, LF_RACE_KHAJIIT, LF_RACE_ARGONIAN
	};
	LfMwLayer *mw;
	guint r;
	guint sex;

	if ((mw = require_layer()) == NULL)
		return;
	for (r = 0; r < G_N_ELEMENTS(races); r++) {
		for (sex = 0; sex < 2; sex++) {
			g_autoptr(LfMwActor) body = NULL;
			g_autoptr(LfMwActor) arms = NULL;
			g_autoptr(GError) error = NULL;
			gfloat lo[3];
			gfloat hi[3];

			body = lf_mw_layer_create_actor(mw, races[r], sex == 1, FALSE, 0, 0, NULL, &error);
			g_assert_no_error(error);
			g_assert_cmpuint(lf_mw_actor_get_part_count(body), >=, 10);
			animate(body, LF_MW_MOTION_IDLE);
			animate(body, LF_MW_MOTION_WALK);
			g_assert_cmpstr(lf_mw_actor_get_group(body), ==, "walkforward");
			g_assert_true(lf_mw_actor_get_bounds(body, lo, hi));
			/* 100 .. 160 units tall (about 1.4 .. 2.3 m) */
			g_assert_cmpfloat(hi[2] - lo[2], >, 100.0f);
			g_assert_cmpfloat(hi[2] - lo[2], <, 160.0f);

			arms = lf_mw_layer_create_actor(mw, races[r], sex == 1, TRUE, 0, 0, NULL, &error);
			g_assert_no_error(error);
			g_assert_cmpuint(lf_mw_actor_get_part_count(arms), >=, 2);
			animate(arms, LF_MW_MOTION_IDLE);
			g_test_message("%s %s: %u parts (%u skipped), arms %u parts",
			               lf_mw_race_id_for_daggerfall(races[r]), sex == 1 ? "female" : "male",
			               lf_mw_actor_get_part_count(body), lf_mw_actor_get_skipped_count(body),
			               lf_mw_actor_get_part_count(arms));
		}
	}
}

static void
test_armed_and_armoured(void)
{
	static const gchar *const kit[] = {
		"iron_cuirass", "iron_greaves", "iron boots", "iron_helmet", "iron_pauldron_left",
		"iron_pauldron_right", "iron_gauntlet_left", "iron_gauntlet_right", "common_shirt_01",
		"common_pants_01", NULL
	};
	g_autoptr(LfMwActor) body = NULL;
	g_autoptr(LfMwActor) arms = NULL;
	g_autoptr(GError) error = NULL;
	const gchar *sword;
	LfMwLayer *mw;
	gfloat weapon[16];

	if ((mw = require_layer()) == NULL)
		return;
	body = lf_mw_layer_create_actor(mw, LF_RACE_NORD, FALSE, FALSE, 0, 0, kit, &error);
	g_assert_no_error(error);
	g_assert_cmpint(lf_mw_body_plan_get_kind(lf_mw_actor_get_plan(body), LF_MW_PART_SLOT_CUIRASS),
	                ==, LF_MW_BODY_PART_KIND_ARMOR);
	sword = lf_mw_layer_get_weapon_model(mw, 120, 1);
	g_assert_nonnull(sword);
	g_assert_true(lf_mw_actor_set_weapon(body, sword, LF_MW_STANCE_ONE_HAND, &error));
	g_assert_no_error(error);
	/* sheathed on the hip, then drawn, then a chop */
	lf_mw_actor_update_pose(body);
	g_assert_true(lf_mw_actor_get_weapon_matrix(body, weapon));
	lf_mw_actor_set_weapon_drawn(body, TRUE);
	animate(body, LF_MW_MOTION_WALK);
	g_assert_cmpstr(lf_mw_actor_get_group(body), ==, "walkforward1h");
	g_assert_true(lf_mw_actor_attack(body, LF_SWING_DIRECTION_DOWN));
	g_assert_cmpstr(lf_mw_actor_get_group(body), ==, "weapononehand");

	/* first-person arms swing every direction */
	arms = lf_mw_layer_create_actor(mw, LF_RACE_DARK_ELF, FALSE, TRUE, 0, 0, NULL, &error);
	g_assert_no_error(error);
	g_assert_true(lf_mw_actor_set_weapon(arms, sword, LF_MW_STANCE_ONE_HAND, &error));
	lf_mw_actor_set_weapon_drawn(arms, TRUE);
	g_assert_true(lf_mw_actor_attack(arms, LF_SWING_DIRECTION_UP));
	animate(arms, LF_MW_MOTION_IDLE);
	g_assert_true(lf_mw_actor_attack(arms, LF_SWING_DIRECTION_LEFT));
	g_assert_true(lf_mw_actor_cast(arms, lf_mw_effect_get_mesh(LF_SKILL_DESTRUCTION,
	                                                          LF_EFFECT_ELEMENT_FIRE,
	                                                          LF_MW_EFFECT_CAST)));

	/* gaps G8: a long bow, iron arrows in the quiver and on the string */
	{
		static const gchar *const shield_kit[] = { "iron_shield", NULL };
		g_autoptr(LfMwActor) archer = NULL;
		g_autoptr(LfMwActor) guard = NULL;
		const gchar *bow;
		const gchar *arrow;
		gfloat matrix[16];
		gboolean nocked;
		guint step;

		bow = lf_mw_layer_get_weapon_model(mw, 130, 0);
		arrow = lf_mw_layer_get_weapon_model(mw, 131, 0);
		g_assert_nonnull(bow);
		g_assert_nonnull(arrow);
		archer = lf_mw_layer_create_actor(mw, LF_RACE_WOOD_ELF, TRUE, FALSE, 0, 0, NULL, &error);
		g_assert_no_error(error);
		g_assert_true(lf_mw_actor_set_weapon(archer, bow, LF_MW_STANCE_BOW, &error));
		g_assert_true(lf_mw_actor_set_ammo(archer, arrow, &error));
		g_assert_no_error(error);
		lf_mw_actor_set_ammo_count(archer, 20);
		lf_mw_actor_set_weapon_drawn(archer, TRUE);
		animate(archer, LF_MW_MOTION_WALK);
		g_assert_cmpuint(lf_mw_actor_get_quiver_count(archer), ==, 6);
		g_assert_true(lf_mw_actor_get_quiver_matrix(archer, matrix));
		g_assert_true(lf_mw_actor_attack(archer, LF_SWING_DIRECTION_UP));
		nocked = FALSE;
		for (step = 0; step < 30; step++) {
			lf_mw_actor_advance(archer, 1.0f / 30.0f);
			lf_mw_actor_update_pose(archer);
			if (lf_mw_actor_get_arrow_matrix(archer, matrix)) {
				gfloat weapon[16];
				gfloat d;

				/* on the bow, not somewhere else */
				g_assert_true(lf_mw_actor_get_weapon_matrix(archer, weapon));
				d = sqrtf((matrix[12] - weapon[12]) * (matrix[12] - weapon[12]) +
				          (matrix[13] - weapon[13]) * (matrix[13] - weapon[13]) +
				          (matrix[14] - weapon[14]) * (matrix[14] - weapon[14]));
				g_test_message("nocked arrow %.1f units from the grip", (gdouble)d);
				g_assert_cmpfloat(d, <, 80.0f);
				nocked = TRUE;
			}
		}
		g_assert_true(nocked);

		/* a struck guard raises his shield */
		guard = lf_mw_layer_create_actor(mw, LF_RACE_NORD, FALSE, FALSE, 0, 0, shield_kit, &error);
		g_assert_no_error(error);
		g_assert_true(lf_mw_actor_set_weapon(guard, sword, LF_MW_STANCE_ONE_HAND, &error));
		lf_mw_actor_set_weapon_drawn(guard, TRUE);
		animate(guard, LF_MW_MOTION_IDLE);
		g_assert_true(lf_mw_actor_block(guard));
		lf_mw_actor_advance(guard, 0.3f);
		lf_mw_actor_update_pose(guard);
		g_assert_true(lf_mw_actor_is_blocking(guard));
		animate(guard, LF_MW_MOTION_WALK);
		g_assert_false(lf_mw_actor_is_blocking(guard));
	}
}

/* gaps G8: the spell effects' particle systems run and fly */
static void
test_effect_particles(void)
{
	static const LfEffectElement elements[] = {
		LF_EFFECT_ELEMENT_NONE, LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_ELEMENT_COLD,
		LF_EFFECT_ELEMENT_POISON, LF_EFFECT_ELEMENT_SHOCK, LF_EFFECT_ELEMENT_MAGIC
	};
	g_autoptr(GHashTable) seen = g_hash_table_new(g_str_hash, g_str_equal);
	LfMwLayer *mw;
	guint meshes;
	guint with_particles;
	guint flying;
	guint school;
	guint e;
	guint stage;

	if ((mw = require_layer()) == NULL)
		return;
	meshes = with_particles = flying = 0;
	for (school = LF_SKILL_DESTRUCTION; school <= LF_SKILL_MYSTICISM; school++)
		for (e = 0; e < G_N_ELEMENTS(elements); e++)
			for (stage = LF_MW_EFFECT_CAST; stage <= LF_MW_EFFECT_AREA; stage++) {
				g_autoptr(LfMwMesh) mesh = NULL;
				const gchar *name;
				guint k;

				name = lf_mw_effect_get_mesh((LfSkill)school, elements[e], (LfMwEffectStage)stage);
				if (name == NULL || g_hash_table_contains(seen, name))
					continue;
				g_hash_table_add(seen, (gpointer)name);
				mesh = lf_mw_actor_load_mesh(lf_mw_layer_get_vfs(mw), name, NULL);
				if (mesh == NULL)
					continue;
				meshes++;
				if (lf_mw_mesh_get_particle_system_count(mesh) > 0)
					with_particles++;
				for (k = 0; k < lf_mw_mesh_get_particle_system_count(mesh); k++) {
					LfMwParticles *run = lf_mw_particles_new(lf_mw_mesh_get_particle_system(mesh, k), k);
					guint step;
					guint n;
					guint most;

					most = 0;
					for (step = 0; step < 30; step++) {
						lf_mw_particles_advance(run, 1.0f / 15.0f);
						(void)lf_mw_particles_get(run, &n);
						g_assert_cmpuint(n, <=, MAX(lf_mw_particle_system_get_max(
							lf_mw_mesh_get_particle_system(mesh, k)), 1u));
						most = MAX(most, n);
					}
					if (most > 0)
						flying++;
					lf_mw_particles_free(run);
				}
				g_test_message("%s: %u particle systems, %u shapes", name,
				               lf_mw_mesh_get_particle_system_count(mesh),
				               lf_mw_mesh_get_submesh_count(mesh));
			}
	g_test_message("%u effect meshes, %u with particles, %u systems flying", meshes,
	               with_particles, flying);
	g_assert_cmpuint(meshes, >, 5);
	/* most of Morrowind's effects are particle systems */
	g_assert_cmpuint(with_particles, >, meshes / 2);
	g_assert_cmpuint(flying, >=, with_particles);
}

/* every id the item map names is a record of the player's masters */
static void
test_item_map_records(void)
{
	LfMwItemMap *map;
	LfMwCatalog *catalog;
	LfMwLayer *mw;
	guint missing;
	gint t;
	gint m;

	if ((mw = require_layer()) == NULL)
		return;
	map = lf_mw_layer_get_item_map(mw);
	catalog = lf_mw_layer_get_catalog(mw);
	missing = 0;
	for (t = 102; t <= 112; t++) {
		static const gint materials[] = { 0, 256, 257, 512, 513, 514, 515, 516, 517, 518, 519, 520, 521 };

		for (m = 0; m < (gint)G_N_ELEMENTS(materials); m++) {
			g_auto(GStrv) ids = lf_mw_item_map_get_armor(map, t, materials[m]);
			guint i;

			g_assert_cmpuint(g_strv_length(ids), >, 0);
			for (i = 0; ids[i] != NULL; i++)
				if (lf_mw_catalog_get_armor(catalog, ids[i]) == NULL) {
					g_test_message("no ARMO %s", ids[i]);
					missing++;
				}
		}
	}
	for (t = 113; t <= 130; t++)
		for (m = 0; m <= 9; m++) {
			const gchar *id = lf_mw_item_map_get_weapon(map, t, m);

			g_assert_nonnull(id);
			if (lf_mw_catalog_get_weapon(catalog, id) == NULL) {
				g_test_message("no WEAP %s", id);
				missing++;
			}
		}
	for (t = 141; t <= 216; t++) {
		g_auto(GStrv) ids = lf_mw_item_map_get_clothing(map, t);
		guint i;

		for (i = 0; ids[i] != NULL; i++)
			if (lf_mw_catalog_get_clothing(catalog, ids[i]) == NULL) {
				g_test_message("no CLOT %s", ids[i]);
				missing++;
			}
	}
	g_assert_cmpuint(missing, ==, 0);
}

gint
main(
	gint    argc,
	gchar **argv
){
	g_autoptr(LfMwLocator) locator = NULL;
	gint result;

	locator = lf_mw_locator_new();
	install = lf_mw_locator_resolve(locator, NULL);
	if (install == NULL)
		g_printerr("# no Morrowind install found; every test is skipped\n");

	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/arena2/mw-bodies/every-race", test_every_race);
	g_test_add_func("/arena2/mw-bodies/armed-and-armoured", test_armed_and_armoured);
	g_test_add_func("/arena2/mw-bodies/item-map-records", test_item_map_records);
	g_test_add_func("/arena2/mw-bodies/effect-particles", test_effect_particles);

	result = g_test_run();
	g_clear_object(&layer);
	g_clear_pointer(&install, lf_mw_install_unref);
	return result;
}
