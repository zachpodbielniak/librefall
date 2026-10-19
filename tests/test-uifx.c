/*
 * test-uifx.c - weapon glow, blood decals, the first-person widgets
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M14 (U14.5).  Hermetic: items come from the synthetic templates
 * (fixtures/lf-test-items), spells from the synthetic SPELLS.STD
 * (fixtures/lf-test-m5), decals land on hand-built collision geometry,
 * and the session tests use the synthetic world (fixtures/
 * lf-test-session).  Nothing is drawn: the drawing paths are reviewed in
 * tests/window/m14-effects.lua.
 */

#include <librefall.h>
#include "fixtures/lf-test-data.h"
#include "fixtures/lf-test-items.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"
#include "effects/lf-decals-private.h"

#include <math.h>
#include <string.h>

/* the armour group index of a round shield (DFU Armor) */
#define ROUND_SHIELD (8)

/* ------------------------------------------------------------------ */
/* helpers                                                              */

static LfItem *
make_weapon(
	LfItemTemplateTable *templates,
	gint                 index
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_weapon(templates, index, 1, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

static LfItem *
make_armor(
	LfItemTemplateTable *templates,
	gint                 index,
	gint                 material
){
	g_autoptr(GError) error = NULL;
	LfItem *item;

	item = lf_item_new_armor(templates, index, material, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* an item of a template index (the light sources) */
static LfItem *
make_template(
	LfItemTemplateTable *templates,
	gint                 template_index
){
	g_autoptr(GError) error = NULL;
	LfItemGroup group;
	LfItem *item;
	gint group_index;

	group_index = -1;
	group = lf_item_template_table_get_group(templates, template_index, &group_index);
	g_assert_cmpint(group, !=, LF_ITEM_GROUP_NONE);
	item = lf_item_new(templates, group, group_index, &error);
	g_assert_no_error(error);
	g_assert_nonnull(item);
	return item;
}

/* ------------------------------------------------------------------ */
/* weapon glow                                                          */

static void
test_glow_colors(void)
{
	static const LfSkill schools[] = {
		LF_SKILL_DESTRUCTION, LF_SKILL_RESTORATION, LF_SKILL_ILLUSION,
		LF_SKILL_ALTERATION, LF_SKILL_THAUMATURGY, LF_SKILL_MYSTICISM
	};
	gfloat seen[6][3];
	gfloat rgb[3];
	guint i;
	guint j;
	gdouble t;

	/* every school has a bright colour of its own */
	for (i = 0; i < G_N_ELEMENTS(schools); i++) {
		g_assert_true(lf_weapon_glow_get_color(schools[i], rgb));
		g_assert_cmpfloat(MAX(rgb[0], MAX(rgb[1], rgb[2])), >=, 0.9f);
		memcpy(seen[i], rgb, sizeof(rgb));
		for (j = 0; j < i; j++)
			g_assert_true(seen[j][0] != rgb[0] || seen[j][1] != rgb[1] || seen[j][2] != rgb[2]);
	}
	/* the hues the docs promise */
	lf_weapon_glow_get_color(LF_SKILL_DESTRUCTION, rgb);
	g_assert_cmpfloat(rgb[0], >, rgb[1]);
	g_assert_cmpfloat(rgb[0], >, rgb[2]);
	lf_weapon_glow_get_color(LF_SKILL_RESTORATION, rgb);
	g_assert_cmpfloat(rgb[1], >, rgb[0]);
	lf_weapon_glow_get_color(LF_SKILL_ALTERATION, rgb);
	g_assert_cmpfloat(rgb[2], >, rgb[0]);

	/* skills that are no school: black, FALSE */
	g_assert_false(lf_weapon_glow_get_color(LF_SKILL_NONE, rgb));
	g_assert_cmpfloat(rgb[0] + rgb[1] + rgb[2], ==, 0.0f);
	g_assert_false(lf_weapon_glow_get_color(LF_SKILL_LONG_BLADE, rgb));

	/* the pulse stays in its band and moves */
	for (t = 0.0; t < 2.0 * LF_WEAPON_GLOW_PERIOD; t += 0.1) {
		gfloat a;

		a = lf_weapon_glow_pulse(t);
		g_assert_cmpfloat(a, >=, LF_WEAPON_GLOW_MIN_ALPHA - 1e-4f);
		g_assert_cmpfloat(a, <=, LF_WEAPON_GLOW_MAX_ALPHA + 1e-4f);
	}
	g_assert_cmpfloat(fabsf(lf_weapon_glow_pulse(0.0) - lf_weapon_glow_pulse(LF_WEAPON_GLOW_PERIOD / 4.0)),
	                  >, 0.1f);
	g_assert_cmpfloat_with_epsilon(lf_weapon_glow_pulse(0.3),
	                               lf_weapon_glow_pulse(0.3 + LF_WEAPON_GLOW_PERIOD), 1e-4);
	g_assert_cmpfloat(lf_weapon_glow_pulse(NAN), >=, LF_WEAPON_GLOW_MIN_ALPHA - 1e-4f);
}

static void
test_glow_schools(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfEffectRegistry) registry = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(LfItem) plain = NULL;
	g_autoptr(LfItem) spark = NULL;
	g_autoptr(LfItem) balm = NULL;
	g_autoptr(LfItem) unknown = NULL;
	g_autoptr(LfItem) potent = NULL;
	g_autoptr(LfItem) vampiric = NULL;
	g_autoptr(LfItem) cursed = NULL;
	g_autoptr(LfItem) mixed = NULL;
	g_autoptr(LfItem) custom = NULL;
	g_autoptr(LfItem) missing = NULL;

	templates = lf_ti_template_table();
	registry = lf_effect_registry_new_builtin();
	spells = lf_tm5_spells();
	lf_effect_registry_set_standard_spells(registry, spells);

	/* no enchantment: no glow */
	plain = make_weapon(templates, 3);
	g_assert_cmpint(lf_weapon_glow_get_school(plain, registry), ==, LF_SKILL_NONE);

	/* cast when strikes: the school of the spell's effect */
	spark = make_weapon(templates, 3);
	lf_item_add_enchantment(spark, LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES, LF_TM5_SPELL_SPARK);
	g_assert_cmpint(lf_weapon_glow_get_school(spark, registry), ==, LF_SKILL_DESTRUCTION);
	balm = make_weapon(templates, 3);
	lf_item_add_enchantment(balm, LF_ENCHANTMENT_TYPE_CAST_WHEN_HELD, LF_TM5_SPELL_BALM);
	g_assert_cmpint(lf_weapon_glow_get_school(balm, registry), ==, LF_SKILL_RESTORATION);
	/* a spell whose only effect is not implemented, a spell not in the
	 * file: no school from it */
	unknown = make_weapon(templates, 3);
	lf_item_add_enchantment(unknown, LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES, LF_TM5_SPELL_UNKNOWN);
	lf_item_add_enchantment(unknown, LF_ENCHANTMENT_TYPE_CAST_WHEN_STRIKES, 250);
	g_assert_cmpint(lf_weapon_glow_get_school(unknown, registry), ==, LF_SKILL_NONE);

	/* the fixed schools */
	potent = make_weapon(templates, 3);
	lf_item_add_enchantment(potent, LF_ENCHANTMENT_TYPE_POTENT_VS, 1);
	g_assert_cmpint(lf_weapon_glow_get_school(potent, registry), ==, LF_SKILL_DESTRUCTION);
	vampiric = make_weapon(templates, 3);
	lf_item_add_enchantment(vampiric, LF_ENCHANTMENT_TYPE_VAMPIRIC_EFFECT, 0);
	g_assert_cmpint(lf_weapon_glow_get_school(vampiric, registry), ==, LF_SKILL_MYSTICISM);

	/* drawbacks do not glow; the first enchantment with a school wins */
	cursed = make_weapon(templates, 3);
	lf_item_add_enchantment(cursed, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 0);
	lf_item_add_enchantment(cursed, LF_ENCHANTMENT_TYPE_USER_TAKES_DAMAGE, 0);
	g_assert_cmpint(lf_weapon_glow_get_school(cursed, registry), ==, LF_SKILL_NONE);
	mixed = make_weapon(templates, 3);
	lf_item_add_enchantment(mixed, LF_ENCHANTMENT_TYPE_ITEM_DETERIORATES, 0);
	lf_item_add_enchantment(mixed, LF_ENCHANTMENT_TYPE_FEATHER_WEIGHT, 0);
	lf_item_add_enchantment(mixed, LF_ENCHANTMENT_TYPE_IMPROVES_TALENTS, 0);
	g_assert_cmpint(lf_weapon_glow_get_school(mixed, registry), ==, LF_SKILL_ALTERATION);

	/* a custom enchantment: its effect's school (an effect of the
	 * registry with one), an unknown key none */
	custom = make_weapon(templates, 3);
	{
		g_auto(GStrv) keys = NULL;
		guint i;
		const gchar *with_school;

		keys = lf_effect_registry_get_keys(registry);
		with_school = NULL;
		for (i = 0; keys[i] != NULL && with_school == NULL; i++) {
			LfEffect *effect;

			effect = lf_effect_registry_get_template(registry, keys[i]);
			if (effect != NULL && lf_effect_get_properties(effect)->magic_skill == LF_SKILL_ILLUSION)
				with_school = keys[i];
		}
		g_assert_nonnull(with_school);
		lf_item_add_custom_enchantment(custom, with_school, NULL);
		g_assert_cmpint(lf_weapon_glow_get_school(custom, registry), ==, LF_SKILL_ILLUSION);
	}
	missing = make_weapon(templates, 3);
	lf_item_add_custom_enchantment(missing, "no-such-effect", NULL);
	g_assert_cmpint(lf_weapon_glow_get_school(missing, registry), ==, LF_SKILL_NONE);
}

/* the weapon view's glow follows the option and the readied weapon */
static void
test_glow_weapon_view(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfWeaponView) view = NULL;
	gfloat rgb[3];

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	view = lf_weapon_view_new(world.config, lf_session_get_assets(session));

	/* before an update: nothing glows */
	g_assert_cmpint(lf_weapon_view_get_glow(view, rgb), ==, LF_SKILL_NONE);
	g_assert_cmpfloat(rgb[0] + rgb[1] + rgb[2], ==, 0.0f);
	if (lf_session_get_melee(session) != NULL) {
		/* bare hands with the option on: still nothing */
		g_object_set(world.config, "video-weapon-glow", TRUE, NULL);
		lf_weapon_view_update(view, lf_session_get_melee(session), 0.016f, FALSE);
		g_assert_cmpint(lf_weapon_view_get_glow(view, NULL), ==, LF_SKILL_NONE);
	}

	g_clear_object(&view);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* decals                                                               */

/* a 20 m floor at y = 0 and a wall at z = 2 facing the origin */
static LfCollisionWorld *
make_room(void)
{
	static const gfloat floor_a[3] = { -10.0f, 0.0f, -10.0f };
	static const gfloat floor_b[3] = { 10.0f, 0.0f, -10.0f };
	static const gfloat floor_c[3] = { 10.0f, 0.0f, 10.0f };
	static const gfloat floor_d[3] = { -10.0f, 0.0f, 10.0f };
	static const gfloat wall_a[3] = { -10.0f, 0.0f, 2.0f };
	static const gfloat wall_b[3] = { 10.0f, 0.0f, 2.0f };
	static const gfloat wall_c[3] = { 10.0f, 4.0f, 2.0f };
	static const gfloat wall_d[3] = { -10.0f, 4.0f, 2.0f };
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *collision;

	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_b, floor_c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_c, floor_d, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, wall_a, wall_b, wall_c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, wall_a, wall_c, wall_d, LF_COLLISION_TAG_STATIC);
	collision = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(collision, geometry, &error));
	g_assert_no_error(error);
	return collision;
}

static void
test_decal_placement(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDecals) decals = NULL;
	g_autoptr(LfCollisionWorld) room = NULL;
	g_autoptr(LfCollisionWorld) empty = NULL;
	const gfloat origin[3] = { 0.0f, 1.1f, 0.0f };
	const gfloat toward[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat away[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	guint walls;
	guint floors;
	guint i;

	config = lf_config_new();
	decals = lf_decals_new(config);
	room = make_room();
	empty = lf_collision_world_new();
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	g_assert_cmpuint(lf_decals_get_cap(decals), ==, LF_DECALS_DEFAULT_CAP);

	/* toward the wall: three splashes on it, two on the floor */
	g_assert_cmpuint(lf_decals_spray(decals, room, origin, toward, 7u), ==, 5);
	walls = 0;
	floors = 0;
	for (i = 0; i < lf_decals_get_count(decals); i++) {
		LfDecal decal;

		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		g_assert_cmpfloat_with_epsilon(sqrtf(decal.normal[0] * decal.normal[0] +
		                                     decal.normal[1] * decal.normal[1] +
		                                     decal.normal[2] * decal.normal[2]), 1.0f, 1e-4);
		g_assert_cmpfloat(decal.size, >=, 0.05f);
		g_assert_cmpfloat(decal.age, ==, 0.0f);
		g_assert_cmpfloat(decal.lifetime, ==, LF_DECALS_LIFETIME);
		if (fabsf(decal.normal[2]) > 0.99f) {
			/* lifted off the wall toward the room */
			g_assert_cmpfloat_with_epsilon(fabsf(decal.position[2] - 2.0f),
			                               LF_DECALS_SURFACE_OFFSET, 1e-3);
			g_assert_cmpfloat(decal.position[2], <, 2.0f);
			g_assert_cmpfloat(decal.position[1], >, 0.0f);
			walls++;
		} else {
			g_assert_cmpfloat(fabsf(decal.normal[1]), >, 0.99f);
			g_assert_cmpfloat_with_epsilon(fabsf(decal.position[1]), LF_DECALS_SURFACE_OFFSET, 1e-3);
			floors++;
		}
	}
	g_assert_cmpuint(walls, ==, 3);
	g_assert_cmpuint(floors, ==, 2);

	/* away from the wall: the floor rays only; no direction: straight down */
	lf_decals_clear(decals);
	g_assert_cmpuint(lf_decals_spray(decals, room, origin, away, 7u), ==, 2);
	lf_decals_clear(decals);
	g_assert_cmpuint(lf_decals_spray(decals, room, origin, none, 7u), ==, 1);
	g_assert_cmpuint(lf_decals_spray(decals, room, origin, NULL, 7u), ==, 1);
	/* nothing to land on, or out of reach */
	lf_decals_clear(decals);
	g_assert_cmpuint(lf_decals_spray(decals, empty, origin, toward, 7u), ==, 0);
	{
		const gfloat high[3] = { 0.0f, 9.0f, -5.0f };

		g_assert_cmpuint(lf_decals_spray(decals, room, high, away, 7u), ==, 0);
	}
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);

	/* the same seed lays the same splats */
	{
		LfDecal a;
		LfDecal b;

		lf_decals_spray(decals, room, origin, toward, 99u);
		g_assert_true(lf_decals_get_decal(decals, 0, &a));
		lf_decals_clear(decals);
		lf_decals_spray(decals, room, origin, toward, 99u);
		g_assert_true(lf_decals_get_decal(decals, 0, &b));
		g_assert_cmpint(memcmp(&a, &b, sizeof(a)), ==, 0);
	}

	/* failure paths: bad positions and normals are refused */
	{
		const gfloat at[3] = { 1.0f, 0.0f, 1.0f };
		const gfloat up[3] = { 0.0f, 3.0f, 0.0f };
		const gfloat bad[3] = { NAN, 0.0f, 0.0f };
		LfDecal decal;
		guint before;

		before = lf_decals_get_count(decals);
		g_assert_false(lf_decals_add(decals, at, none, 0.2f, 1u));
		g_assert_false(lf_decals_add(decals, bad, up, 0.2f, 1u));
		g_assert_false(lf_decals_add(decals, at, bad, 0.2f, 1u));
		g_assert_cmpuint(lf_decals_spray(decals, room, bad, toward, 1u), ==, 0);
		g_assert_cmpuint(lf_decals_get_count(decals), ==, before);
		/* sizes clamp, normals normalize */
		g_assert_true(lf_decals_add(decals, at, up, 50.0f, 1u));
		g_assert_true(lf_decals_get_decal(decals, before, &decal));
		g_assert_cmpfloat(decal.size, ==, 2.0f);
		g_assert_cmpfloat(decal.normal[1], ==, 1.0f);
		g_assert_false(lf_decals_get_decal(decals, before + 1, &decal));
	}
}

static void
test_decal_aging_and_cap(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfDecals) decals = NULL;
	const gfloat at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat shift[3] = { 10.0f, -2.0f, 5.0f };
	LfDecal decal;
	guint i;

	config = lf_config_new();
	decals = lf_decals_new(config);

	/* aging: whole, then fading over the last seconds, then gone */
	g_assert_true(lf_decals_add(decals, at, up, 0.3f, 1u));
	lf_decals_update(decals, LF_DECALS_LIFETIME - LF_DECALS_FADE - 1.0f);
	g_assert_true(lf_decals_get_decal(decals, 0, &decal));
	g_assert_cmpfloat(lf_decals_get_alpha(&decal), ==, 1.0f);
	lf_decals_update(decals, 1.0f + LF_DECALS_FADE * 0.5f);
	g_assert_true(lf_decals_get_decal(decals, 0, &decal));
	g_assert_cmpfloat_with_epsilon(lf_decals_get_alpha(&decal), 0.5f, 1e-3);
	/* time does not run backwards, NaN is no time */
	lf_decals_update(decals, -100.0f);
	lf_decals_update(decals, NAN);
	g_assert_true(lf_decals_get_decal(decals, 0, &decal));
	g_assert_cmpfloat_with_epsilon(lf_decals_get_alpha(&decal), 0.5f, 1e-3);
	lf_decals_update(decals, LF_DECALS_FADE * 0.5f);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	decal.age = decal.lifetime + 1.0f;
	g_assert_cmpfloat(lf_decals_get_alpha(&decal), ==, 0.0f);

	/* the cap: the oldest go first */
	lf_decals_set_cap(decals, 3);
	for (i = 1; i <= 5; i++)
		g_assert_true(lf_decals_add(decals, at, up, 0.3f, i));
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 3);
	for (i = 0; i < 3; i++) {
		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		g_assert_cmpuint(decal.seed, ==, i + 3);
	}
	lf_decals_set_cap(decals, 2);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 2);
	g_assert_true(lf_decals_get_decal(decals, 0, &decal));
	g_assert_cmpuint(decal.seed, ==, 4);
	lf_decals_set_cap(decals, 0);
	g_assert_cmpuint(lf_decals_get_cap(decals), ==, 1);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 1);

	/* a floating origin shift moves them */
	lf_decals_translate(decals, shift);
	g_assert_true(lf_decals_get_decal(decals, 0, &decal));
	g_assert_cmpfloat_with_epsilon(decal.position[0], 10.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(decal.position[1], -2.0f + LF_DECALS_SURFACE_OFFSET, 1e-4);
	g_assert_cmpfloat_with_epsilon(decal.position[2], 5.0f, 1e-4);
	lf_decals_clear(decals);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	lf_decals_set_shade(decals, NAN);
	lf_decals_set_shade(decals, -4.0f);
}

/* a damage-applied event as lf_entity_damage() emits it */
static void
emit_hit(
	LfHookBus *hooks,
	gdouble    x,
	gdouble    z,
	gint64     target
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_DAMAGE_APPLIED);
	lf_hook_event_set_int(event, "amount", 4);
	lf_hook_event_set_string(event, "source", "weapon");
	lf_hook_event_set_int(event, "target-load-id", target);
	lf_hook_event_set_double(event, "x", x);
	lf_hook_event_set_double(event, "y", 0.0);
	lf_hook_event_set_double(event, "z", z);
	lf_hook_bus_emit(hooks, event);
}

static void
test_decal_session(void)
{
	static const gfloat floor_a[3] = { -50.0f, 0.0f, -50.0f };
	static const gfloat floor_b[3] = { 50.0f, 0.0f, -50.0f };
	static const gfloat floor_c[3] = { 50.0f, 0.0f, 50.0f };
	static const gfloat floor_d[3] = { -50.0f, 0.0f, 50.0f };
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfDecals *decals;
	LfDecal decal;
	gpointer weak;
	LfWorld *space;
	guint count;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	space = lf_session_get_world(session);
	g_assert_nonnull(space);
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_b, floor_c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_c, floor_d, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(lf_world_get_collision(space), geometry, &error));
	g_assert_no_error(error);

	decals = lf_decals_new(world.config);
	lf_decals_attach(decals, session);
	g_assert_true(lf_decals_get_for_session(session) == decals);

	/* the option is off by default: hits leave nothing */
	emit_hit(lf_session_get_hooks(session), 1.0, 2.0, 42);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	g_assert_cmpuint(lf_decals_get_sprays(decals), ==, 0);

	/* on: a pool under the target at least (no attacker: a random way) */
	g_object_set(world.config, "video-blood-decals", TRUE, NULL);
	emit_hit(lf_session_get_hooks(session), 1.0, 2.0, 42);
	g_assert_cmpuint(lf_decals_get_sprays(decals), ==, 1);
	count = lf_decals_get_count(decals);
	g_assert_cmpuint(count, >=, 1);
	g_assert_true(lf_decals_get_decal(decals, count - 1, &decal));
	g_assert_cmpfloat_with_epsilon(decal.position[0], 1.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(decal.position[2], 2.0f, 1e-3);
	/* an event without a position is not a spray */
	lf_hook_bus_emit_simple(lf_session_get_hooks(session), LF_HOOK_DAMAGE_APPLIED);
	g_assert_cmpuint(lf_decals_get_sprays(decals), ==, 1);

	/* the origin shifts with the world */
	g_signal_emit_by_name(space, "origin-shifted", 100.0f, 0.0f, -50.0f);
	g_assert_true(lf_decals_get_decal(decals, count - 1, &decal));
	g_assert_cmpfloat_with_epsilon(decal.position[0], 101.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(decal.position[2], -48.0f, 1e-3);

	/* another space: the old one's blood is gone */
	lf_hook_bus_emit_simple(lf_session_get_hooks(session), LF_HOOK_SPACE_CHANGED);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);

	/* detached: hits no longer spray; the session lets go of it */
	weak = decals;
	g_object_add_weak_pointer(G_OBJECT(decals), &weak);
	lf_decals_attach(decals, NULL);
	g_assert_null(lf_decals_get_for_session(session));
	emit_hit(lf_session_get_hooks(session), 1.0, 2.0, 42);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	g_object_unref(decals);
	g_assert_null(weak);

	/* attached again, the session holds the last reference */
	decals = lf_decals_new(world.config);
	weak = decals;
	g_object_add_weak_pointer(G_OBJECT(decals), &weak);
	lf_decals_attach(decals, session);
	g_object_unref(decals);
	g_assert_nonnull(weak);
	emit_hit(lf_session_get_hooks(session), 1.0, 2.0, 7);
	g_assert_cmpuint(lf_decals_get_count(LF_DECALS(weak)), >=, 1);
	g_clear_object(&session);
	g_assert_null(weak);

	lf_ts_world_teardown(&world);
}

/* the combat feel's sprays leave their marks (U14.10) */
static void
test_decal_impact_sprays(void)
{
	static const gfloat floor_a[3] = { -50.0f, 0.0f, -50.0f };
	static const gfloat floor_b[3] = { 50.0f, 0.0f, -50.0f };
	static const gfloat floor_c[3] = { 50.0f, 0.0f, 50.0f };
	static const gfloat floor_d[3] = { -50.0f, 0.0f, 50.0f };
	static const gfloat chest[3] = { 3.0f, 1.1f, 4.0f };
	static const gfloat away[3] = { 1.0f, 0.0f, 0.0f };
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCombatFeel *feel;
	LfDecals *decals;
	LfDecal decal;
	guint after_blood;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_b, floor_c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, floor_a, floor_c, floor_d, LF_COLLISION_TAG_STATIC);
	g_assert_true(lf_collision_world_set_static(lf_world_get_collision(lf_session_get_world(session)),
	                                            geometry, &error));
	g_assert_no_error(error);
	feel = lf_combat_feel_get_for_session(session);
	g_assert_nonnull(feel);
	decals = lf_decals_new(world.config);
	lf_decals_attach(decals, session);

	/* off: a spray leaves nothing */
	lf_combat_feel_spray_from(feel, LF_IMPACT_KIND_BLOOD, chest, away);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);

	/* on: blood marks the floor under it, red, at the spray's place */
	g_object_set(world.config, "video-blood-decals", TRUE, NULL);
	lf_combat_feel_spray_from(feel, LF_IMPACT_KIND_BLOOD, chest, away);
	g_assert_cmpuint(lf_decals_get_sprays(decals), ==, 1);
	after_blood = lf_decals_get_count(decals);
	g_assert_cmpuint(after_blood, >=, 1);
	g_assert_true(lf_decals_get_decal(decals, after_blood - 1, &decal));
	g_assert_cmpint(decal.kind, ==, LF_IMPACT_KIND_BLOOD);
	g_assert_cmpfloat_with_epsilon(decal.position[0], 3.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(decal.position[2], 4.0f, 1e-3);

	/* dust and sparks leave their own marks, a spray with no direction too */
	lf_combat_feel_spray_from(feel, LF_IMPACT_KIND_DUST, chest, away);
	g_assert_true(lf_decals_get_decal(decals, lf_decals_get_count(decals) - 1, &decal));
	g_assert_cmpint(decal.kind, ==, LF_IMPACT_KIND_DUST);
	lf_combat_feel_spray(feel, LF_IMPACT_KIND_SPARKS, chest);
	g_assert_true(lf_decals_get_decal(decals, lf_decals_get_count(decals) - 1, &decal));
	g_assert_cmpint(decal.kind, ==, LF_IMPACT_KIND_SPARKS);
	g_assert_cmpuint(lf_decals_get_sprays(decals), ==, 3);

	/* with the sprays option on, a hit without a living target is still the
	 * decals' own (no doubling: the feel throws nothing for it) */
	g_object_set(world.config, "combat-impact-sprays", TRUE, NULL);
	lf_decals_clear(decals);
	emit_hit(lf_session_get_hooks(session), 1.0, 2.0, 42);
	g_assert_cmpuint(lf_decals_get_count(decals), >=, 1);

	/* detached: sprays leave nothing again */
	lf_decals_attach(decals, NULL);
	lf_decals_clear(decals);
	lf_combat_feel_spray_from(feel, LF_IMPACT_KIND_BLOOD, chest, away);
	g_assert_cmpuint(lf_decals_get_count(decals), ==, 0);
	g_object_unref(decals);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* the first-person widgets                                             */

static void
test_widget_items(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfItem) buckler = NULL;
	g_autoptr(LfItem) round = NULL;
	g_autoptr(LfItem) kite = NULL;
	g_autoptr(LfItem) tower = NULL;
	g_autoptr(LfItem) helm = NULL;
	g_autoptr(LfItem) torch = NULL;
	g_autoptr(LfItem) lantern = NULL;
	g_autoptr(LfItem) candle = NULL;
	g_autoptr(LfItem) sword = NULL;
	gfloat a[3];
	gfloat b[3];

	templates = lf_ti_template_table();
	buckler = make_armor(templates, 7, 0x201);
	round = make_armor(templates, 8, 0x201);
	kite = make_armor(templates, 9, 0x201);
	tower = make_armor(templates, 10, 0x201);
	helm = make_armor(templates, 5, 0x201);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(buckler), ==, LF_FP_SHIELD_SHAPE_BUCKLER);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(round), ==, LF_FP_SHIELD_SHAPE_ROUND);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(kite), ==, LF_FP_SHIELD_SHAPE_KITE);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(tower), ==, LF_FP_SHIELD_SHAPE_TOWER);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(helm), ==, LF_FP_SHIELD_SHAPE_NONE);
	g_assert_cmpint(lf_fp_widgets_shield_shape_for_item(NULL), ==, LF_FP_SHIELD_SHAPE_NONE);

	torch = make_template(templates, LF_FP_WIDGETS_TORCH_TEMPLATE);
	lantern = make_template(templates, LF_FP_WIDGETS_LANTERN_TEMPLATE);
	candle = make_template(templates, LF_FP_WIDGETS_CANDLE_TEMPLATE);
	sword = make_weapon(templates, 7);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(torch), ==, LF_FP_LIGHT_KIND_TORCH);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(lantern), ==, LF_FP_LIGHT_KIND_LANTERN);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(candle), ==, LF_FP_LIGHT_KIND_CANDLE);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(sword), ==, LF_FP_LIGHT_KIND_NONE);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(NULL), ==, LF_FP_LIGHT_KIND_NONE);
	/* a burnt-out torch is no light */
	lf_item_set_condition(torch, 0);
	g_assert_cmpint(lf_fp_widgets_light_kind_for_item(torch), ==, LF_FP_LIGHT_KIND_NONE);

	/* materials: different colours; leather is brown */
	lf_fp_widgets_material_color(0x201, a);
	lf_fp_widgets_material_color(0x209, b);
	g_assert_true(a[0] != b[0] || a[1] != b[1] || a[2] != b[2]);
	lf_fp_widgets_material_color(0, a);
	g_assert_cmpfloat(a[0], >, a[2]);
	lf_fp_widgets_material_color(0x100, b);
	g_assert_cmpfloat_with_epsilon(b[0], b[2], 0.05f);

	/* the flame flickers within its band and is not constant */
	{
		gdouble t;
		gfloat lo;
		gfloat hi;

		lo = 2.0f;
		hi = 0.0f;
		for (t = 0.0; t < 3.0; t += 0.01) {
			gfloat f;

			f = lf_fp_widgets_flicker(t);
			g_assert_cmpfloat(f, >=, 0.8f);
			g_assert_cmpfloat(f, <=, 1.15f);
			lo = MIN(lo, f);
			hi = MAX(hi, f);
		}
		g_assert_cmpfloat(hi - lo, >, 0.1f);
		g_assert_cmpfloat(lf_fp_widgets_flicker(1.25), ==, lf_fp_widgets_flicker(1.25));
		g_assert_cmpfloat(lf_fp_widgets_flicker(INFINITY), ==, lf_fp_widgets_flicker(0.0));
	}

	/* condition colours: green, yellow, red */
	lf_fp_widgets_condition_color(1.0f, a);
	g_assert_cmpfloat(a[1], >, a[0]);
	lf_fp_widgets_condition_color(0.0f, a);
	g_assert_cmpfloat(a[0], >, a[1]);
	lf_fp_widgets_condition_color(0.5f, a);
	g_assert_cmpfloat(a[0], >, 0.8f);
	g_assert_cmpfloat(a[1], >, 0.8f);
	lf_fp_widgets_condition_color(NAN, b);
	lf_fp_widgets_condition_color(0.0f, a);
	g_assert_cmpfloat(a[0], ==, b[0]);
}

static void
test_widget_state(void)
{
	g_autoptr(LfItemTemplateTable) templates = NULL;
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfFpWidgets) widgets = NULL;
	g_autoptr(LfPlayer) player = NULL;
	g_autoptr(LfItem) shield = NULL;
	g_autoptr(LfItem) torch = NULL;
	g_autoptr(LfItem) sword = NULL;
	g_autoptr(LfItem) bow = NULL;
	LfEquipTable *equipment;
	LfItem *held;
	gfloat rgb[3];
	gfloat steel[3];

	templates = lf_ti_template_table();
	config = lf_config_new();
	widgets = lf_fp_widgets_new(config);
	player = lf_player_new("Hands", NULL);
	equipment = lf_entity_get_equipment(LF_ENTITY(player));
	shield = make_armor(templates, ROUND_SHIELD, 0x201);
	torch = make_template(templates, LF_FP_WIDGETS_TORCH_TEMPLATE);
	sword = make_weapon(templates, 7);
	bow = make_weapon(templates, 16);
	lf_item_set_condition(sword, lf_item_get_max_condition(sword) / 2);

	/* all options off (the classic default): nothing shows */
	held = lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), torch);
	lf_item_collection_add(lf_entity_get_items(LF_ENTITY(player)), shield);
	g_assert_cmpint(lf_equip_table_equip(equipment, shield, NULL), ==, LF_EQUIP_SLOT_LEFT_HAND);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_shield_shape(widgets), ==, LF_FP_SHIELD_SHAPE_NONE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);
	g_assert_cmpfloat(lf_fp_widgets_get_weapon_condition(widgets), ==, -1.0f);
	g_assert_cmpfloat(lf_fp_widgets_get_shield_condition(widgets), ==, -1.0f);
	g_assert_cmpfloat(lf_fp_widgets_get_light_flicker(widgets), ==, 1.0f);

	/* the shield in the off hand: its shape and colour, left of a
	 * right-hand weapon, right of a left-hand one */
	g_object_set(config, "ui-shield-widget", TRUE, "ui-weapon-widget", TRUE,
	             "video-handheld-torch", TRUE, NULL);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_shield_shape(widgets), ==, LF_FP_SHIELD_SHAPE_ROUND);
	lf_fp_widgets_get_shield_color(widgets, rgb);
	lf_fp_widgets_material_color(0x201, steel);
	g_assert_cmpfloat(rgb[0], ==, steel[0]);
	g_assert_true(lf_fp_widgets_get_off_hand_left(widgets));
	/* the shield takes the hand: no torch */
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);
	/* the conditions */
	g_assert_cmpfloat_with_epsilon(lf_fp_widgets_get_weapon_condition(widgets),
	                               (gfloat)(lf_item_get_max_condition(sword) / 2) /
	                               (gfloat)lf_item_get_max_condition(sword), 1e-4);
	g_assert_cmpfloat(lf_fp_widgets_get_shield_condition(widgets), ==, 1.0f);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, TRUE, FALSE, 0.016f, FALSE);
	g_assert_false(lf_fp_widgets_get_off_hand_left(widgets));

	/* the guard: in while swinging, out after */
	g_assert_cmpfloat(lf_fp_widgets_get_guard(widgets), ==, 0.0f);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, TRUE, 0.05f, FALSE);
	g_assert_cmpfloat_with_epsilon(lf_fp_widgets_get_guard(widgets),
	                               0.05f * LF_FP_WIDGETS_GUARD_SPEED, 1e-4);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, TRUE, 1.0f, FALSE);
	g_assert_cmpfloat(lf_fp_widgets_get_guard(widgets), ==, 1.0f);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 1.0f, FALSE);
	g_assert_cmpfloat(lf_fp_widgets_get_guard(widgets), ==, 0.0f);

	/* the shield widget off: the shield still holds the hand */
	g_object_set(config, "ui-shield-widget", FALSE, NULL);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_shield_shape(widgets), ==, LF_FP_SHIELD_SHAPE_NONE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);
	g_assert_cmpfloat(lf_fp_widgets_get_shield_condition(widgets), ==, 1.0f);

	/* no shield: the carried torch goes into the free hand and flickers */
	lf_equip_table_unequip(equipment, shield);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.25f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_TORCH);
	g_assert_cmpfloat(lf_fp_widgets_get_shield_condition(widgets), ==, -1.0f);
	g_assert_cmpfloat(lf_fp_widgets_get_light_flicker(widgets), !=, 1.0f);
	/* bare hands hold it too; a bow needs both hands */
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), NULL, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_TORCH);
	g_assert_cmpfloat(lf_fp_widgets_get_weapon_condition(widgets), ==, -1.0f);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), bow, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);
	/* burnt out: none; the option off: none */
	lf_item_set_condition(held, 0);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);
	g_assert_cmpfloat(lf_fp_widgets_get_light_flicker(widgets), ==, 1.0f);
	lf_item_set_condition(held, lf_item_get_max_condition(held) > 0 ? lf_item_get_max_condition(held) : 1);
	g_object_set(config, "video-handheld-torch", FALSE, NULL);
	lf_fp_widgets_update_state(widgets, LF_ENTITY(player), sword, FALSE, FALSE, 0.016f, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_light_kind(widgets), ==, LF_FP_LIGHT_KIND_NONE);

	/* nobody's hands: everything hides; drawing headless does nothing */
	lf_fp_widgets_update_state(widgets, NULL, NULL, FALSE, FALSE, NAN, FALSE);
	g_assert_cmpint(lf_fp_widgets_get_shield_shape(widgets), ==, LF_FP_SHIELD_SHAPE_NONE);
	g_assert_cmpfloat(lf_fp_widgets_get_weapon_condition(widgets), ==, -1.0f);
	lf_fp_widgets_set_visible(widgets, FALSE);
	lf_fp_widgets_draw(widgets, 640, 400, 0.0f);
}

/* the session's player without a readied weapon: the hands are down */
static void
test_widget_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfFpWidgets) widgets = NULL;
	gpointer weak;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	widgets = lf_fp_widgets_new(world.config);
	g_assert_null(lf_fp_widgets_get_for_session(session));
	g_object_set(world.config, "ui-shield-widget", TRUE, "ui-weapon-widget", TRUE, NULL);
	lf_fp_widgets_update(widgets, session, 0.016f, FALSE);
	g_assert_true(lf_fp_widgets_get_for_session(session) == widgets);
	g_assert_cmpint(lf_fp_widgets_get_shield_shape(widgets), ==, LF_FP_SHIELD_SHAPE_NONE);
	g_assert_cmpfloat(lf_fp_widgets_get_weapon_condition(widgets), ==, -1.0f);

	/* the session's reference goes with it */
	weak = widgets;
	g_object_add_weak_pointer(G_OBJECT(widgets), &weak);
	g_clear_object(&widgets);
	g_assert_nonnull(weak);
	g_clear_object(&session);
	g_assert_null(weak);
	lf_ts_world_teardown(&world);
}

/* the player's light flickers by the factor the game passes */
static void
test_torch_flicker(void)
{
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(LfLighting) lighting = NULL;

	config = lf_config_new();
	lighting = lf_lighting_new(config);
	g_assert_cmpfloat(lf_lighting_get_torch_flicker(lighting), ==, 1.0f);
	lf_lighting_set_torch_flicker(lighting, 0.9f);
	g_assert_cmpfloat(lf_lighting_get_torch_flicker(lighting), ==, 0.9f);
	lf_lighting_set_torch_flicker(lighting, 7.0f);
	g_assert_cmpfloat(lf_lighting_get_torch_flicker(lighting), ==, 2.0f);
	lf_lighting_set_torch_flicker(lighting, -1.0f);
	g_assert_cmpfloat(lf_lighting_get_torch_flicker(lighting), ==, 0.0f);
	lf_lighting_set_torch_flicker(lighting, NAN);
	g_assert_cmpfloat(lf_lighting_get_torch_flicker(lighting), ==, 1.0f);
}

/* the options exist and default to the classic look */
static void
test_options(void)
{
	static const gchar *const keys[] = {
		"video.weapon-glow", "video.blood-decals", "video.handheld-torch",
		"ui.shield-widget", "ui.weapon-widget"
	};
	g_autoptr(LfConfig) config = NULL;
	g_autoptr(GError) error = NULL;
	LfUiSkinKind kind;
	guint i;

	config = lf_config_new();
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		g_autofree gchar *value = NULL;

		value = lf_config_get_value_string(config, keys[i]);
		g_assert_cmpstr(value, ==, "false");
		g_assert_true(lf_config_set_from_string(config, keys[i], "true", &error));
		g_assert_no_error(error);
	}
	g_assert_true(lf_config_set_from_string(config, "ui.skin", "plus", &error));
	g_assert_no_error(error);
	g_object_get(config, "ui-skin", &kind, NULL);
	g_assert_cmpint(kind, ==, LF_UI_SKIN_KIND_PLUS);
	g_assert_false(lf_config_set_from_string(config, "ui.skin", "fancy", &error));
	g_assert_nonnull(error);
}

/*
 * gaps G8 (U14.5): a decal is lit through the light set: the sun's Lambert
 * term on its normal, a point light's reach, the ambient floor, and the
 * uniform shade without lights.
 */
static void
test_decal_light(void)
{
	g_autoptr(LrgLightSet) lights = lrg_light_set_new();
	GrlColor ambient = { 40, 40, 60, 255 };
	GrlColor sun = { 255, 240, 200, 255 };
	GrlColor torch = { 255, 150, 60, 255 };
	GrlVector3 down = { 0.0f, -1.0f, 0.0f };
	LfDecal floor_decal;
	LfDecal wall_decal;
	gfloat out[3];
	gfloat dark[3];

	memset(&floor_decal, 0, sizeof(floor_decal));
	floor_decal.position[0] = 0.0f;
	floor_decal.position[1] = 0.0f;
	floor_decal.position[2] = 0.0f;
	floor_decal.normal[1] = 1.0f;
	wall_decal = floor_decal;
	wall_decal.normal[1] = 0.0f;
	wall_decal.normal[0] = 1.0f;

	/* no lights: the uniform shade */
	lf_decals_light_at(&floor_decal, NULL, 0.6f, out);
	g_assert_cmpfloat_with_epsilon(out[0], 0.6f, 1e-5f);
	g_assert_cmpfloat_with_epsilon(out[2], 0.6f, 1e-5f);

	/* ambient only: the floor and the wall get the same dim light */
	lrg_light_set_set_ambient(lights, &ambient);
	lf_decals_light_at(&floor_decal, lights, 1.0f, out);
	lf_decals_light_at(&wall_decal, lights, 1.0f, dark);
	g_assert_cmpfloat_with_epsilon(out[0], 40.0f / 255.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon(out[2], 60.0f / 255.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon(out[0], dark[0], 1e-4f);

	/* the sun shines straight down: the floor takes its full term, the wall (edge on) none */
	lrg_light_set_set_directional(lights, &down, &sun);
	lf_decals_light_at(&floor_decal, lights, 1.0f, out);
	lf_decals_light_at(&wall_decal, lights, 1.0f, dark);
	g_assert_cmpfloat(out[0], >, 0.9f);
	g_assert_cmpfloat(out[0], >, dark[0] + 0.5f);

	/* a torch beside the wall decal lights it, warmly (red over blue) */
	lrg_light_set_set_directional(lights, NULL, NULL);
	lrg_light_set_add_point_light(lights, 3.0, 0.0, 0.0, &torch, 20.0f);
	lrg_light_set_select(lights, 0.0, 1.0, 0.0);
	lf_decals_light_at(&wall_decal, lights, 1.0f, out);
	g_assert_cmpfloat(out[0], >, dark[0] + 0.1f);
	g_assert_cmpfloat(out[0], >, out[2]);
}

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/uifx/glow/colors", test_glow_colors);
	g_test_add_func("/uifx/glow/schools", test_glow_schools);
	g_test_add_func("/uifx/glow/weapon-view", test_glow_weapon_view);
	g_test_add_func("/uifx/decals/placement", test_decal_placement);
	g_test_add_func("/uifx/decals/aging-and-cap", test_decal_aging_and_cap);
	g_test_add_func("/uifx/decals/session", test_decal_session);
	g_test_add_func("/uifx/decals/impact-sprays", test_decal_impact_sprays);
	g_test_add_func("/uifx/widgets/items", test_widget_items);
	g_test_add_func("/uifx/widgets/state", test_widget_state);
	g_test_add_func("/uifx/widgets/session", test_widget_session);
	g_test_add_func("/uifx/torch-flicker", test_torch_flicker);
	g_test_add_func("/uifx/options", test_options);
	g_test_add_func("/uifx/decal-light", test_decal_light);

	return g_test_run();
}
