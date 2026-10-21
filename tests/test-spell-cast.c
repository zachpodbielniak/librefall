/*
 * test-spell-cast.c - casting, missiles, areas and enemy spells (U5.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic tests of LfSpellCast, LfMissile and the enemy spells: the
 * cast animation's timing and release, spell point costs, missiles
 * flying into enemies and walls, area at range and area around caster
 * selection, touch targets, lifespans, spell lights, the weapon view
 * hand-off, the enemy spell lists, choice and casting, the lf.magic
 * casting functions, and the pure tables (CIF names, hand layout,
 * missile archives, sounds).  Synthetic data only (lf-test-m5's casting
 * block); nothing reads the developer's ARENA2.
 */

#include <librefall.h>
#include <math.h>
#include <string.h>

#include "combat/lf-casting-private.h"
#include "world/lf-lighting-private.h"
#include "fixtures/lf-test-m3.h"
#include "fixtures/lf-test-m5.h"
#include "fixtures/lf-test-session.h"

/* the session's tick */
#define TICK (1.0 / 60.0)

/* ------------------------------------------------------------------ */
/* helpers                                                              */

typedef struct {
	guint  hits;
	gint64 last_target;
	gint64 last_caster;
	GArray *targets;   /* gint64 load ids */
} HitLog;

static gboolean
on_spell_hit(
	LfHookEvent *event,
	gpointer     user_data
){
	HitLog *log;
	gint64 target;

	log = (HitLog *)user_data;
	log->hits++;
	target = lf_hook_event_get_int(event, "target-load-id", -1);
	log->last_target = target;
	log->last_caster = lf_hook_event_get_int(event, "caster-load-id", -1);
	g_array_append_val(log->targets, target);
	return FALSE;
}

static void
watch_hits(
	LfHookBus *hooks,
	HitLog    *log
){
	memset(log, 0, sizeof(*log));
	log->last_target = -1;
	log->targets = g_array_new(FALSE, FALSE, sizeof(gint64));
	lf_hook_bus_connect(hooks, LF_HOOK_SPELL_HIT, on_spell_hit, log, NULL,
	                    LF_HOOK_PRIORITY_DEFAULT);
}

static gboolean
was_hit(
	HitLog *log,
	gint64  load_id
){
	guint i;

	for (i = 0; i < log->targets->len; i++) {
		if (g_array_index(log->targets, gint64, i) == load_id)
			return TRUE;
	}
	return FALSE;
}

typedef struct {
	GArray *clips;   /* gint */
} SoundLog;

static void
on_sound(
	LfSession *session,
	gint       clip,
	gboolean   positional,
	gdouble    x,
	gdouble    y,
	gdouble    z,
	gdouble    volume,
	gpointer   user_data
){
	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	g_array_append_val(((SoundLog *)user_data)->clips, clip);
}

static gboolean
heard(
	SoundLog *log,
	gint      clip
){
	guint i;

	for (i = 0; i < log->clips->len; i++) {
		if (g_array_index(log->clips, gint, i) == clip)
			return TRUE;
	}
	return FALSE;
}

/* a hostile enemy with feet at (x, y, z) and a fixed load id */
static LfEnemy *
make_enemy(
	gfloat  x,
	gfloat  y,
	gfloat  z,
	guint64 load_id
){
	LfEnemy *enemy;
	gfloat feet[3];

	enemy = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_entity_set_name(LF_ENTITY(enemy), "Test Target");
	lf_entity_set_load_id(LF_ENTITY(enemy), load_id);
	lf_entity_set_max_health(LF_ENTITY(enemy), 200);
	lf_entity_set_health(LF_ENTITY(enemy), 200);
	return enemy;
}

/* an enemy added to the session's manager (the manager sets its session) */
static LfEnemy *
add_enemy(
	LfSession *session,
	gfloat     x,
	gfloat     y,
	gfloat     z,
	guint64    load_id
){
	LfEnemy *enemy;

	enemy = make_enemy(x, y, z, load_id);
	lf_entity_manager_add(lf_session_get_entities(session), LF_ENTITY(enemy));
	return enemy;
}

/* 100 spell points: Intelligence 50 x 2 */
static void
give_magicka(LfEntity *entity)
{
	LfCareer *career;

	career = lf_career_new();
	career->spell_point_multiplier_value = 2.0;
	lf_entity_set_career(entity, career);
	lf_career_unref(career);
	lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_INTELLIGENCE, 50);
	lf_entity_set_magicka(entity, 100);
}

/* a one-effect spell of Damage-Health (or Heal-Health) */
static LfEffectBundleSettings *
make_spell(
	LfEffectTarget   target,
	LfEffectElement  element,
	const gchar     *key,
	gint             magnitude
){
	LfEffectBundleSettings *spell;
	LfEffectSettings settings;

	lf_effect_settings_init_default(&settings);
	settings.magnitude_base_min = magnitude;
	settings.magnitude_base_max = magnitude;
	settings.magnitude_plus_min = 0;
	settings.magnitude_plus_max = 0;
	settings.chance_base = 100;
	spell = lf_effect_bundle_settings_new(LF_BUNDLE_TYPE_SPELL, target, element);
	lf_effect_bundle_settings_set_name(spell, "Test Spell");
	lf_effect_bundle_settings_add_effect(spell, key, &settings);
	return spell;
}

/* runs the caster @seconds in session ticks (no AI, no world) */
static void
run_cast(
	LfSpellCast *cast,
	gdouble      seconds
){
	gdouble t;

	for (t = 0.0; t < seconds; t += TICK)
		lf_spell_cast_update(cast, TICK);
}

/* a wall: the plane z = @z, x within +-20, y within -5 .. 20 */
static LfCollisionWorld *
make_wall(gfloat z)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];

	a[0] = -20.0f; a[1] = -5.0f; a[2] = z;
	b[0] = 20.0f;  b[1] = -5.0f; b[2] = z;
	c[0] = 20.0f;  c[1] = 20.0f; c[2] = z;
	d[0] = -20.0f; d[1] = 20.0f; d[2] = z;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/* the player's eye in the fixture session, looking along +Z */
static void
player_eye(
	LfSession *session,
	gfloat    *eye
){
	lf_session_set_player_look(session, 0.0f, 0.0f);
	lf_player_motor_get_eye_position(lf_session_get_player_motor(session), eye);
}

/* ------------------------------------------------------------------ */
/* tables                                                               */

static void
test_tables(void)
{
	gfloat left[4];
	gfloat right[4];
	gfloat rgb[3];
	gint step;

	/* CIFs per element (WeaponBasics.GetMagicAnimFilename) */
	g_assert_cmpstr(lf_casting_anim_filename(LF_EFFECT_ELEMENT_FIRE), ==, "FIRE00C6.CIF");
	g_assert_cmpstr(lf_casting_anim_filename(LF_EFFECT_ELEMENT_COLD), ==, "FRST00C6.CIF");
	g_assert_cmpstr(lf_casting_anim_filename(LF_EFFECT_ELEMENT_POISON), ==, "POIS00C6.CIF");
	g_assert_cmpstr(lf_casting_anim_filename(LF_EFFECT_ELEMENT_SHOCK), ==, "SHOK00C6.CIF");
	g_assert_cmpstr(lf_casting_anim_filename(LF_EFFECT_ELEMENT_MAGIC), ==, "MJIC00C6.CIF");
	g_assert_null(lf_casting_anim_filename(LF_EFFECT_ELEMENT_NONE));

	/* frameIndices 0 1 2 3 4 5 0 */
	for (step = 0; step < 6; step++)
		g_assert_cmpint(lf_casting_anim_record(step), ==, step);
	g_assert_cmpint(lf_casting_anim_record(6), ==, 0);
	g_assert_cmpint(lf_casting_anim_record(7), ==, -1);
	g_assert_cmpint(lf_casting_anim_record(-1), ==, -1);

	/* the 300 x 200 design scaled to 600 x 400: a large frame 100 x 50
	 * sits on the corners, a small frame 0.134 of the width inside */
	lf_casting_hand_layout(LF_EFFECT_ELEMENT_SHOCK, 2, 100, 50, 600.0f, 400.0f, FALSE, left, right);
	g_assert_cmpfloat_with_epsilon(left[0], 0.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(left[1], 300.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(left[2], 200.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(left[3], 100.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon(right[0], 400.0f, 1e-4);
	lf_casting_hand_layout(LF_EFFECT_ELEMENT_SHOCK, 0, 100, 50, 600.0f, 400.0f, FALSE, left, right);
	g_assert_cmpfloat_with_epsilon(left[0], 600.0f * 0.134f, 1e-3);
	g_assert_cmpfloat_with_epsilon(right[0], 600.0f * (1.0f - 0.134f) - 200.0f, 1e-3);
	/* fire's frame 4 is small too, other elements' is not */
	lf_casting_hand_layout(LF_EFFECT_ELEMENT_FIRE, 4, 100, 50, 600.0f, 400.0f, FALSE, left, right);
	g_assert_cmpfloat(left[0], >, 0.0f);
	lf_casting_hand_layout(LF_EFFECT_ELEMENT_MAGIC, 4, 100, 50, 600.0f, 400.0f, FALSE, left, right);
	g_assert_cmpfloat_with_epsilon(left[0], 0.0f, 1e-4);
	/* left-handed: the same two places, the hands swapped */
	lf_casting_hand_layout(LF_EFFECT_ELEMENT_MAGIC, 0, 100, 50, 600.0f, 400.0f, TRUE, left, right);
	g_assert_cmpfloat_with_epsilon(left[0], 600.0f * 0.134f, 1e-3);
	g_assert_cmpfloat_with_epsilon(right[0], 600.0f * (1.0f - 0.134f) - 200.0f, 1e-3);

	/* missiles: archives, impact sounds, light colours */
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_FIRE), ==, 375);
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_COLD), ==, 376);
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_POISON), ==, 377);
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_SHOCK), ==, 378);
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_MAGIC), ==, 379);
	g_assert_cmpuint(lf_casting_missile_archive(LF_EFFECT_ELEMENT_NONE), ==, 376);
	g_assert_cmpint(lf_casting_impact_sound(LF_EFFECT_ELEMENT_MAGIC), ==, 86);
	g_assert_cmpint(lf_casting_impact_sound(LF_EFFECT_ELEMENT_FIRE), ==, 89);
	g_assert_cmpint(lf_casting_impact_sound(LF_EFFECT_ELEMENT_NONE), ==, -1);
	lf_casting_element_color(LF_EFFECT_ELEMENT_FIRE, rgb);
	g_assert_cmpfloat(rgb[0], >, rgb[1]);
	lf_casting_element_color(LF_EFFECT_ELEMENT_SHOCK, rgb);
	g_assert_cmpfloat(rgb[2], >, rgb[0]);
}

/* ------------------------------------------------------------------ */
/* geometry                                                             */

static void
test_geometry(void)
{
	g_autoptr(LfEnemy) enemy = NULL;
	gfloat origin[3] = { 0.0f, 1.0f, 0.0f };
	gfloat forward[3] = { 0.0f, 0.0f, 1.0f };
	gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat point[3];
	gfloat t;

	/* a cylinder of radius LF_ENEMY_AI_RADIUS, 1.8 m, 10 m ahead */
	enemy = make_enemy(0.0f, 0.0f, 10.0f, 1);
	g_assert_cmpfloat_with_epsilon(lf_casting_entity_height(LF_ENTITY(enemy)),
	                               LF_PLAYER_MOTOR_STANDING_HEIGHT, 1e-5);

	/* a ray meets its surface, a sphere earlier by its radius */
	t = lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.0f, 20.0f);
	g_assert_cmpfloat_with_epsilon(t, 10.0f - LF_ENEMY_AI_RADIUS, 1e-4);
	t = lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.45f, 20.0f);
	g_assert_cmpfloat_with_epsilon(t, 10.0f - LF_ENEMY_AI_RADIUS - 0.45f, 1e-4);
	/* out of reach, beside, above, behind */
	g_assert_cmpfloat(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.0f, 5.0f), <,
	                  0.0f);
	origin[0] = 1.0f;
	g_assert_cmpfloat(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.0f, 20.0f), <,
	                  0.0f);
	g_assert_cmpfloat(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.7f, 20.0f), >=,
	                  0.0f);
	origin[0] = 0.0f;
	origin[1] = 3.0f;
	g_assert_cmpfloat(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.0f, 20.0f), <,
	                  0.0f);
	origin[1] = 1.0f;
	forward[2] = -1.0f;
	g_assert_cmpfloat(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, forward, 0.0f, 20.0f), <,
	                  0.0f);
	/* straight down onto its head from above; starting inside is 0 */
	origin[2] = 10.0f;
	origin[1] = 5.0f;
	up[1] = -1.0f;
	t = lf_casting_sweep_entity(LF_ENTITY(enemy), origin, up, 0.0f, 10.0f);
	g_assert_cmpfloat_with_epsilon(t, 5.0f - LF_PLAYER_MOTOR_STANDING_HEIGHT, 1e-4);
	origin[1] = 1.0f;
	g_assert_cmpfloat_with_epsilon(lf_casting_sweep_entity(LF_ENTITY(enemy), origin, up, 0.0f,
	                                                       10.0f), 0.0f, 1e-6);

	/* distance to the cylinder */
	point[0] = 0.0f;
	point[1] = 1.0f;
	point[2] = 10.0f;
	g_assert_cmpfloat_with_epsilon(lf_casting_distance_to_entity(LF_ENTITY(enemy), point), 0.0f,
	                               1e-6);
	point[2] = 13.35f;
	g_assert_cmpfloat_with_epsilon(lf_casting_distance_to_entity(LF_ENTITY(enemy), point), 3.0f,
	                               1e-3);
	point[2] = 10.0f;
	point[1] = 5.8f;
	g_assert_cmpfloat_with_epsilon(lf_casting_distance_to_entity(LF_ENTITY(enemy), point), 4.0f,
	                               1e-3);
}

/* ------------------------------------------------------------------ */
/* the player's cast                                                    */

static void
test_player_cast_animation(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfPlayer *player;
	SoundLog sounds;
	gint cost;
	gint step;
	guint released;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);
	released = 0;

	/* --- a shock bolt: the cost is paid on the cast --- */
	spell = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_SHOCK,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 10);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, spell, FALSE, &error));
	g_assert_no_error(error);
	cost = lf_effect_manager_get_ready_spell_cost(manager);
	g_assert_cmpint(cost, >, 0);
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(player)), ==, 100 - cost);

	/* --- the animation plays; nothing leaves before the release frame --- */
	g_assert_true(lf_spell_cast_is_casting(cast));
	g_assert_cmpint(lf_spell_cast_get_frame(cast), ==, 0);
	g_assert_cmpfloat_with_epsilon(lf_spell_cast_get_action_progress(cast), 0.0f, 0.001f);
	g_assert_cmpint(lf_spell_cast_get_element_private(cast), ==, LF_EFFECT_ELEMENT_SHOCK);
	g_assert_true(lf_effect_manager_is_cast_in_progress(manager));
	/* a second spell cannot be readied or cast meanwhile */
	g_assert_false(lf_effect_manager_set_ready_spell(manager, spell, FALSE, &error));
	g_clear_error(&error);
	for (step = 1; step < LF_SPELL_CAST_RELEASE_FRAME; step++) {
		lf_spell_cast_update(cast, LF_SPELL_CAST_FRAME_SECONDS + 1e-6);
		g_assert_cmpint(lf_spell_cast_get_frame(cast), ==, step);
		g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);
	}
	g_assert_false(heard(&sounds, LF_MAGIC_CAST_SOUND_MAGIC + 2));

	/* --- the release frame: the cast sound, a missile, the manager free --- */
	lf_spell_cast_update(cast, LF_SPELL_CAST_FRAME_SECONDS + 1e-6);
	g_assert_cmpint(lf_spell_cast_get_frame(cast), ==, LF_SPELL_CAST_RELEASE_FRAME);
	g_assert_cmpfloat_with_epsilon(lf_spell_cast_get_action_progress(cast), 0.5f, 0.001f);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	g_assert_true(heard(&sounds, lf_magic_cast_sound(LF_EFFECT_ELEMENT_SHOCK)));
	g_assert_false(lf_effect_manager_is_cast_in_progress(manager));
	g_assert_null(lf_effect_manager_get_ready_spell(manager));
	g_assert_nonnull(lf_effect_manager_get_last_spell(manager));
	g_assert_cmpint(lf_missile_get_element(lf_spell_cast_get_missile(cast, 0)), ==,
	                LF_EFFECT_ELEMENT_SHOCK);

	/* --- the rest of the animation, then idle --- */
	lf_spell_cast_update(cast, 2.0 * LF_SPELL_CAST_FRAME_SECONDS + 1e-5);
	g_assert_false(lf_spell_cast_is_casting(cast));
	g_assert_cmpint(lf_spell_cast_get_frame(cast), ==, -1);
	g_assert_cmpfloat(lf_spell_cast_get_action_progress(cast), <, 0.0f);
	g_assert_cmpint(lf_spell_cast_get_element_private(cast), ==, LF_EFFECT_ELEMENT_NONE);
	(void)released;

	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* a bundle without casting animations, and a caster-only heal */
static void
test_no_anim_and_caster(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) heal = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfPlayer *player;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	lf_entity_set_max_health(LF_ENTITY(player), 100);
	lf_entity_set_health(LF_ENTITY(player), 50);
	g_object_set(world.config, "debug-unlimited-magicka", TRUE, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));

	/* no casting animation: healed at once */
	heal = make_spell(LF_EFFECT_TARGET_CASTER, LF_EFFECT_ELEMENT_MAGIC, LF_EFFECT_KEY_HEAL_HEALTH,
	                  10);
	heal->no_casting_anims = TRUE;
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	g_assert_false(lf_spell_cast_is_casting(cast));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 60);

	/* animated: the heal lands on the release frame */
	heal->no_casting_anims = FALSE;
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_true(lf_spell_cast_is_casting(cast));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 60);
	run_cast(cast, 0.5);
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 70);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);

	/* finish_private plays the whole animation at once (scripts) */
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	g_assert_false(lf_spell_cast_is_casting(cast));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(player)), ==, 80);

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* missiles                                                             */

static void
test_missile_hits_enemy(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) spell = NULL;
	g_autoptr(LfEnemy) near = NULL;
	g_autoptr(LfEnemy) far = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfMissile *missile;
	LfPlayer *player;
	HitLog hits;
	SoundLog sounds;
	gfloat eye[3];
	gfloat before[3];
	gfloat after[3];
	gfloat velocity[3];
	guint ticks;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	watch_hits(world.hooks, &hits);
	sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(session, "sound", G_CALLBACK(on_sound), &sounds);

	/* two enemies in the line of fire: the nearer one is hit */
	player_eye(session, eye);
	near = add_enemy(session, eye[0], eye[1] - 1.0f, eye[2] + 10.0f, 101);
	far = add_enemy(session, eye[0], eye[1] - 1.0f, eye[2] + 14.0f, 102);

	spell = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_FIRE,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 10);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, spell, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	lf_spell_cast_finish_private(cast);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	missile = lf_spell_cast_get_missile(cast, 0);

	/* from the eye along the look at LF_MISSILE_SPEED */
	lf_missile_get_position(missile, before);
	g_assert_cmpfloat_with_epsilon(before[2], eye[2], 1e-4);
	lf_missile_get_velocity(missile, velocity);
	g_assert_cmpfloat_with_epsilon(velocity[2], LF_MISSILE_SPEED, 1e-3);
	g_assert_true(lf_missile_get_caster(missile) == LF_ENTITY(player));
	lf_spell_cast_update(cast, TICK);
	lf_missile_get_position(missile, after);
	g_assert_cmpfloat_with_epsilon(after[2] - before[2], LF_MISSILE_SPEED * TICK, 1e-3);

	/* it flies until it meets the near enemy's cylinder */
	for (ticks = 0; ticks < 120 && !lf_missile_has_impacted(missile); ticks++)
		lf_spell_cast_update(cast, TICK);
	g_assert_true(lf_missile_has_impacted(missile));
	lf_missile_get_position(missile, after);
	g_assert_cmpfloat_with_epsilon(after[2] - eye[2],
	                               10.0f - LF_ENEMY_AI_RADIUS - LF_MISSILE_RADIUS, 0.05);
	g_assert_cmpuint(hits.hits, ==, 1);
	g_assert_cmpint(hits.last_target, ==, 101);
	g_assert_cmpint(hits.last_caster, ==, (gint64)LF_ENTITY_PLAYER_LOAD_ID);
	g_assert_false(was_hit(&hits, 102));
	g_assert_true(heard(&sounds, lf_casting_impact_sound(LF_EFFECT_ELEMENT_FIRE)));

	/* the impact stays for its animation, then the missile goes */
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	g_assert_false(lf_missile_is_finished(missile));
	run_cast(cast, LF_MISSILE_POST_IMPACT_LIFESPAN + 0.05);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);
	g_assert_cmpuint(hits.hits, ==, 1);

	g_array_unref(hits.targets);
	g_array_unref(sounds.clips);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* a wall stops a missile before the enemy behind it */
static void
test_missile_wall_and_area(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) bolt = NULL;
	g_autoptr(LfEffectBundleSettings) blast = NULL;
	g_autoptr(LfCollisionWorld) wall = NULL;
	g_autoptr(LfEnemy) behind = NULL;
	g_autoptr(LfEnemy) beside = NULL;
	g_autoptr(LfEnemy) away = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfMissile *missile;
	LfPlayer *player;
	HitLog hits;
	gfloat eye[3];
	gfloat position[3];
	guint ticks;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	g_object_set(world.config, "debug-unlimited-magicka", TRUE, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	watch_hits(world.hooks, &hits);
	player_eye(session, eye);

	/* a wall 12 m ahead, an enemy just behind it, one beside the impact
	 * on this side, one far away */
	wall = make_wall(eye[2] + 12.0f);
	lf_player_motor_set_collision_world(lf_session_get_player_motor(session), wall);
	behind = add_enemy(session, eye[0], eye[1] - 1.0f, eye[2] + 13.0f, 201);
	beside = add_enemy(session, eye[0] + 2.0f, eye[1] - 1.0f, eye[2] + 10.5f, 202);
	away = add_enemy(session, eye[0] + 9.0f, eye[1] - 1.0f, eye[2] + 2.0f, 203);

	/* --- a single target bolt stops at the wall and hurts nobody --- */
	bolt = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_COLD,
	                  LF_EFFECT_KEY_DAMAGE_HEALTH, 10);
	/* aim beside the near enemy: a little to the left */
	lf_session_set_player_look(session, -12.0f, 0.0f);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, bolt, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	missile = lf_spell_cast_get_missile(cast, 0);
	for (ticks = 0; ticks < 120 && !lf_missile_has_impacted(missile); ticks++)
		lf_spell_cast_update(cast, TICK);
	g_assert_true(lf_missile_has_impacted(missile));
	lf_missile_get_position(missile, position);
	g_assert_cmpfloat_with_epsilon(position[2], eye[2] + 12.0f - LF_MISSILE_RADIUS, 0.05);
	g_assert_cmpuint(hits.hits, ==, 0);
	run_cast(cast, 1.0);

	/* --- an area at range blast at the wall: everyone within 4 m of the
	 * impact, not through... the wall does not shelter (DFU's overlap
	 * sphere), the far one stays out --- */
	blast = make_spell(LF_EFFECT_TARGET_AREA_AT_RANGE, LF_EFFECT_ELEMENT_FIRE,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 10);
	lf_session_set_player_look(session, 0.0f, 0.0f);
	/* the near enemy steps aside first: the blast flies to the wall */
	{
		gfloat feet[3];

		feet[0] = eye[0] + 2.0f;
		feet[1] = eye[1] - 1.0f;
		feet[2] = eye[2] + 10.5f;
		lf_entity_set_position(LF_ENTITY(beside), feet);
	}
	g_assert_true(lf_effect_manager_set_ready_spell(manager, blast, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	missile = lf_spell_cast_get_missile(cast, 0);
	g_assert_cmpint(lf_missile_get_target(missile), ==, LF_EFFECT_TARGET_AREA_AT_RANGE);
	for (ticks = 0; ticks < 120 && !lf_missile_has_impacted(missile); ticks++)
		lf_spell_cast_update(cast, TICK);
	g_assert_true(lf_missile_has_impacted(missile));
	g_assert_true(was_hit(&hits, 201));
	g_assert_true(was_hit(&hits, 202));
	g_assert_false(was_hit(&hits, 203));
	g_assert_false(was_hit(&hits, (gint64)LF_ENTITY_PLAYER_LOAD_ID));
	g_assert_cmpuint(hits.hits, ==, 2);

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* an area at range spell cast at one's feet hurts the caster too (DFU) */
static void
test_area_at_feet(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) blast = NULL;
	g_autoptr(LfCollisionWorld) floor_world = NULL;
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfPlayer *player;
	HitLog hits;
	gfloat feet[3];
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];
	gfloat d[3];
	guint ticks;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	watch_hits(world.hooks, &hits);

	/* a floor under the player */
	lf_player_motor_get_position(lf_session_get_player_motor(session), feet);
	lf_entity_set_position(LF_ENTITY(player), feet);
	a[0] = feet[0] - 20.0f; a[1] = feet[1]; a[2] = feet[2] - 20.0f;
	b[0] = feet[0] + 20.0f; b[1] = feet[1]; b[2] = feet[2] - 20.0f;
	c[0] = feet[0] + 20.0f; c[1] = feet[1]; c[2] = feet[2] + 20.0f;
	d[0] = feet[0] - 20.0f; d[1] = feet[1]; d[2] = feet[2] + 20.0f;
	geometry = lf_collision_geometry_new();
	lf_collision_geometry_append_triangle(geometry, a, b, c, LF_COLLISION_TAG_STATIC);
	lf_collision_geometry_append_triangle(geometry, a, c, d, LF_COLLISION_TAG_STATIC);
	floor_world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(floor_world, geometry, &error));
	lf_player_motor_set_collision_world(lf_session_get_player_motor(session), floor_world);

	blast = make_spell(LF_EFFECT_TARGET_AREA_AT_RANGE, LF_EFFECT_ELEMENT_POISON,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 5);
	lf_session_set_player_look(session, 0.0f, -89.0f);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, blast, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	for (ticks = 0; ticks < 60 && !lf_missile_has_impacted(lf_spell_cast_get_missile(cast, 0));
	     ticks++)
		lf_spell_cast_update(cast, TICK);
	g_assert_true(lf_missile_has_impacted(lf_spell_cast_get_missile(cast, 0)));
	g_assert_true(was_hit(&hits, (gint64)LF_ENTITY_PLAYER_LOAD_ID));

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* lifespans: single targets fizzle, areas burst where they are */
static void
test_missile_lifespan(void)
{
	g_autoptr(LfEffectBundleSettings) bolt = NULL;
	g_autoptr(LfEffectBundleSettings) blast = NULL;
	g_autoptr(LfEffectBundle) bolt_bundle = NULL;
	g_autoptr(LfEffectBundle) blast_bundle = NULL;
	g_autoptr(LfMissile) a = NULL;
	g_autoptr(LfMissile) b = NULL;
	gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gfloat direction[3] = { 0.0f, 0.0f, 2.0f };
	gfloat position[3];
	gfloat t;

	bolt = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_MAGIC,
	                  LF_EFFECT_KEY_DAMAGE_HEALTH, 1);
	blast = make_spell(LF_EFFECT_TARGET_AREA_AT_RANGE, LF_EFFECT_ELEMENT_MAGIC,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 1);
	bolt_bundle = lf_effect_bundle_new(bolt, NULL);
	blast_bundle = lf_effect_bundle_new(blast, NULL);
	a = lf_missile_new(bolt_bundle, NULL, origin, direction);
	b = lf_missile_new(blast_bundle, NULL, origin, direction);

	/* nothing to hit without a session: straight flight */
	for (t = 0.0f; t < LF_MISSILE_LIFESPAN - 0.5f; t += 0.25f) {
		lf_missile_step(a, NULL, 0.25f);
		lf_missile_step(b, NULL, 0.25f);
	}
	lf_missile_get_position(a, position);
	g_assert_cmpfloat_with_epsilon(position[2], LF_MISSILE_SPEED * (LF_MISSILE_LIFESPAN - 0.5f),
	                               1e-2);
	g_assert_false(lf_missile_is_finished(a));
	/* non-finite or negative steps do nothing */
	lf_missile_step(a, NULL, -1.0f);
	lf_missile_step(a, NULL, (gfloat)NAN);
	g_assert_cmpfloat_with_epsilon(lf_missile_get_age(a), LF_MISSILE_LIFESPAN - 0.5f, 1e-4);

	lf_missile_step(a, NULL, 0.75f);
	lf_missile_step(b, NULL, 0.75f);
	g_assert_true(lf_missile_is_finished(a));
	g_assert_false(lf_missile_has_impacted(a));
	g_assert_true(lf_missile_has_impacted(b));
	g_assert_false(lf_missile_is_finished(b));
	lf_missile_step(b, NULL, LF_MISSILE_POST_IMPACT_LIFESPAN);
	g_assert_true(lf_missile_is_finished(b));
	/* it burst where the last step left it (8.25 s of flight) and stays */
	lf_missile_get_position(b, position);
	g_assert_cmpfloat_with_epsilon(position[2], LF_MISSILE_SPEED * (LF_MISSILE_LIFESPAN + 0.25f),
	                               0.1);
	g_assert_cmpfloat_with_epsilon(lf_missile_get_impact_age_private(b),
	                               LF_MISSILE_LIFESPAN + 0.25f, 1e-3);
}

/* ------------------------------------------------------------------ */
/* touch and area around caster                                         */

static void
test_touch(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) grasp = NULL;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfPlayer *player;
	HitLog hits;
	gfloat eye[3];
	gfloat feet[3];
	gint magicka;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	watch_hits(world.hooks, &hits);
	player_eye(session, eye);
	grasp = make_spell(LF_EFFECT_TARGET_TOUCH, LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_KEY_DAMAGE_HEALTH,
	                   8);

	/* --- out of reach: the cast is refused and costs nothing --- */
	enemy = add_enemy(session, eye[0], eye[1] - 1.0f, eye[2] + 5.0f, 301);
	g_assert_null(lf_spell_cast_find_touch_target(cast, LF_ENTITY(player)));
	g_assert_true(lf_effect_manager_set_ready_spell(manager, grasp, FALSE, &error));
	magicka = lf_entity_get_magicka(LF_ENTITY(player));
	g_assert_false(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_error(error, LF_ERROR, LF_ERROR_NOT_FOUND);
	g_clear_error(&error);
	g_assert_cmpint(lf_entity_get_magicka(LF_ENTITY(player)), ==, magicka);

	/* --- in reach (the sphere's radius counts) --- */
	feet[0] = eye[0] + 0.5f;
	feet[1] = eye[1] - 1.0f;
	feet[2] = eye[2] + LF_SPELL_CAST_TOUCH_RANGE + LF_ENEMY_AI_RADIUS - 0.1f;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	g_assert_true(lf_spell_cast_find_touch_target(cast, LF_ENTITY(player)) == LF_ENTITY(enemy));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	g_assert_cmpuint(hits.hits, ==, 0);
	lf_spell_cast_finish_private(cast);
	g_assert_cmpuint(hits.hits, ==, 1);
	g_assert_cmpint(hits.last_target, ==, 301);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);

	/* --- the enemy stepped away before the release: dropped --- */
	g_assert_true(lf_effect_manager_set_ready_spell(manager, grasp, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	feet[2] = eye[2] + 8.0f;
	lf_entity_set_position(LF_ENTITY(enemy), feet);
	lf_spell_cast_finish_private(cast);
	g_assert_cmpuint(hits.hits, ==, 1);
	g_assert_false(lf_effect_manager_is_cast_in_progress(manager));

	/* --- a wall between: no touch --- */
	{
		g_autoptr(LfCollisionWorld) wall = NULL;

		wall = make_wall(eye[2] + 1.0f);
		lf_player_motor_set_collision_world(lf_session_get_player_motor(session), wall);
		feet[2] = eye[2] + 2.0f;
		lf_entity_set_position(LF_ENTITY(enemy), feet);
		g_assert_null(lf_spell_cast_find_touch_target(cast, LF_ENTITY(player)));
	}

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/*
 * test_townsfolk:
 * M7 parity (DFU HandleAttackFromSource through PlayerAggro): the
 * player's harmful touch, bolt and burst reach walking townsfolk; a
 * health damaging spell kills the person (murder), others are assault;
 * healing is no crime; static people are never hit.
 */
static LfNpc *
townsperson(
	LfSession *session,
	LfNpcKind  kind,
	guint64    load_id,
	gfloat     x,
	gfloat     z
){
	LfNpc *npc;
	gfloat feet[3];
	gfloat eye[3];

	lf_player_motor_get_eye_position(lf_session_get_player_motor(session), eye);
	npc = lf_npc_new(kind, load_id);
	feet[0] = x;
	feet[1] = eye[1] - 1.6f;
	feet[2] = z;
	lf_npc_set_position(npc, feet);
	lf_npc_manager_add(lf_session_get_npcs(session), npc);
	return npc;
}

static void
test_townsfolk(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) grasp = NULL;
	g_autoptr(LfEffectBundleSettings) heal = NULL;
	g_autoptr(LfEffectBundleSettings) drain = NULL;
	g_autoptr(LfEffectBundleSettings) blast = NULL;
	g_autoptr(LfEffectBundle) heal_bundle = NULL;
	g_autoptr(LfEffectBundle) drain_bundle = NULL;
	g_autoptr(LfNpc) walker = NULL;
	g_autoptr(LfNpc) statue = NULL;
	g_autoptr(LfNpc) second = NULL;
	g_autoptr(LfNpc) third = NULL;
	g_autoptr(GError) error = NULL;
	LfCrimeSystem *crime;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfMissile *missile;
	LfPlayer *player;
	gfloat eye[3];
	guint ticks;

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	crime = lf_session_get_crime(session);
	g_assert_nonnull(crime);
	player_eye(session, eye);

	/* --- the harm of bundles by their effects --- */
	heal = make_spell(LF_EFFECT_TARGET_TOUCH, LF_EFFECT_ELEMENT_MAGIC, "Heal-Health", 5);
	drain = make_spell(LF_EFFECT_TARGET_TOUCH, LF_EFFECT_ELEMENT_MAGIC, "Drain-Strength", 5);
	heal_bundle = lf_effect_bundle_new(heal, NULL);
	drain_bundle = lf_effect_bundle_new(drain, NULL);
	g_assert_cmpint(lf_casting_bundle_harm(heal_bundle), ==, LF_CASTING_HARM_NONE);
	g_assert_cmpint(lf_casting_bundle_harm(drain_bundle), ==, LF_CASTING_HARM_ASSAULT);

	/* --- a static person is never touched --- */
	statue = townsperson(session, LF_NPC_KIND_STATIC, 7001, eye[0], eye[2] + 1.5f);
	g_assert_null(lf_spell_cast_find_touch_townsperson(cast, LF_ENTITY(player)));
	lf_npc_manager_remove(lf_session_get_npcs(session), statue);

	/* --- a harmless touch on a walker: spent, no crime --- */
	walker = townsperson(session, LF_NPC_KIND_MOBILE, 7002, eye[0], eye[2] + 1.5f);
	g_assert_true(lf_spell_cast_find_touch_townsperson(cast, LF_ENTITY(player)) == walker);
	lf_entity_set_magicka(LF_ENTITY(player), 100);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, heal, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	lf_spell_cast_finish_private(cast);
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_NONE);
	g_assert_false(lf_npc_is_dead(walker));

	/* --- a draining touch: assault, the person lives --- */
	lf_entity_set_magicka(LF_ENTITY(player), 100);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, drain, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_ASSAULT);
	g_assert_false(lf_npc_is_dead(walker));

	/* --- a fiery touch: the person dies, murder --- */
	grasp = make_spell(LF_EFFECT_TARGET_TOUCH, LF_EFFECT_ELEMENT_FIRE, LF_EFFECT_KEY_DAMAGE_HEALTH,
	                   8);
	lf_entity_set_magicka(LF_ENTITY(player), 100);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, grasp, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	g_assert_true(lf_npc_is_dead(walker));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_MURDER);
	g_assert_null(lf_spell_cast_find_touch_townsperson(cast, LF_ENTITY(player)));

	/* --- a bolt stops at the next walker and kills them --- */
	lf_crime_system_clear_crime(crime);
	second = townsperson(session, LF_NPC_KIND_MOBILE, 7003, eye[0], eye[2] + 8.0f);
	blast = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_FIRE,
	                   LF_EFFECT_KEY_DAMAGE_HEALTH, 10);
	lf_entity_set_magicka(LF_ENTITY(player), 100);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, blast, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	missile = lf_spell_cast_get_missile(cast, 0);
	for (ticks = 0; ticks < 120 && !lf_missile_has_impacted(missile); ticks++)
		lf_spell_cast_update(cast, TICK);
	g_assert_true(lf_missile_has_impacted(missile));
	g_assert_true(lf_npc_is_dead(second));
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_MURDER);

	/* --- a drain burst around the player: assault on the walker near --- */
	lf_crime_system_clear_crime(crime);
	third = townsperson(session, LF_NPC_KIND_MOBILE, 7004, eye[0] + 2.0f, eye[2]);
	g_clear_pointer(&blast, lf_effect_bundle_settings_unref);
	blast = make_spell(LF_EFFECT_TARGET_AREA_AROUND_CASTER, LF_EFFECT_ELEMENT_MAGIC,
	                   "Drain-Strength", 5);
	lf_entity_set_magicka(LF_ENTITY(player), 100);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, blast, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	lf_spell_cast_finish_private(cast);
	g_assert_cmpint(lf_crime_system_get_crime(crime), ==, LF_CRIME_ASSAULT);
	g_assert_false(lf_npc_is_dead(third));

	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

static void
test_area_around_caster(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) nova = NULL;
	g_autoptr(LfEnemy) a = NULL;
	g_autoptr(LfEnemy) b = NULL;
	g_autoptr(LfEnemy) c = NULL;
	g_autoptr(LfEnemy) dead = NULL;
	g_autoptr(GPtrArray) targets = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfPlayer *player;
	HitLog hits;
	gfloat feet[3];
	gfloat centre[3];

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	manager = lf_entity_get_effects(LF_ENTITY(player));
	watch_hits(world.hooks, &hits);
	lf_player_motor_get_position(lf_session_get_player_motor(session), feet);
	lf_entity_set_position(LF_ENTITY(player), feet);

	/* two within the radius (one behind), one outside, one dead */
	a = add_enemy(session, feet[0] + 2.0f, feet[1], feet[2], 401);
	b = add_enemy(session, feet[0], feet[1], feet[2] - 3.5f, 402);
	c = add_enemy(session, feet[0] + 8.0f, feet[1], feet[2], 403);
	dead = add_enemy(session, feet[0] - 1.0f, feet[1], feet[2], 404);
	lf_entity_die(LF_ENTITY(dead), NULL);

	/* the selection itself */
	lf_casting_entity_centre(LF_ENTITY(player), centre);
	targets = lf_casting_area_targets(session, centre, LF_MISSILE_EXPLOSION_RADIUS,
	                                  LF_ENTITY(player));
	g_assert_cmpuint(targets->len, ==, 2);
	g_clear_pointer(&targets, g_ptr_array_unref);
	targets = lf_casting_area_targets(session, centre, LF_MISSILE_EXPLOSION_RADIUS, NULL);
	g_assert_cmpuint(targets->len, ==, 3);

	/* the cast: a burst at the caster, sparing it */
	nova = make_spell(LF_EFFECT_TARGET_AREA_AROUND_CASTER, LF_EFFECT_ELEMENT_COLD,
	                  LF_EFFECT_KEY_DAMAGE_HEALTH, 6);
	g_assert_true(lf_effect_manager_set_ready_spell(manager, nova, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_no_error(error);
	lf_spell_cast_finish_private(cast);
	g_assert_cmpuint(hits.hits, ==, 2);
	g_assert_true(was_hit(&hits, 401));
	g_assert_true(was_hit(&hits, 402));
	g_assert_false(was_hit(&hits, 403));
	g_assert_false(was_hit(&hits, 404));
	g_assert_false(was_hit(&hits, (gint64)LF_ENTITY_PLAYER_LOAD_ID));
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	g_assert_true(lf_missile_has_impacted(lf_spell_cast_get_missile(cast, 0)));
	run_cast(cast, 1.0);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* clear, translate, lights, the weapon view                            */

static void
test_clear_translate_lights(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfEffectBundleSettings) bolt = NULL;
	g_autoptr(LfWeaponView) view = NULL;
	g_autoptr(GError) error = NULL;
	LfSpellCast *cast;
	LfEffectManager *manager;
	LfLighting *lighting;
	LfPlayer *player;
	gfloat before[3];
	gfloat after[3];
	gfloat offset[3] = { 100.0f, 0.0f, -50.0f };

	lf_ts_world_setup(&world);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	give_magicka(LF_ENTITY(player));
	g_object_set(world.config, "debug-unlimited-magicka", TRUE, NULL);
	manager = lf_entity_get_effects(LF_ENTITY(player));
	lighting = lf_session_get_lighting(session);
	bolt = make_spell(LF_EFFECT_TARGET_SINGLE_AT_RANGE, LF_EFFECT_ELEMENT_MAGIC,
	                  LF_EFFECT_KEY_DAMAGE_HEALTH, 3);

	/* --- a cast cleared mid-animation frees the manager --- */
	g_assert_true(lf_effect_manager_set_ready_spell(manager, bolt, FALSE, &error));
	g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
	g_assert_true(lf_spell_cast_is_casting(cast));
	g_assert_true(lf_effect_manager_is_cast_in_progress(manager));
	lf_spell_cast_clear(cast);
	g_assert_false(lf_spell_cast_is_casting(cast));
	g_assert_false(lf_effect_manager_is_cast_in_progress(manager));
	g_assert_null(lf_effect_manager_get_ready_spell(manager));

	/* --- the weapon view hides while the hands play --- */
	{
		g_autoptr(LfAssets) assets = NULL;

		assets = lf_assets_new(world.vfs, world.hooks);
		view = lf_weapon_view_new(world.config, assets);
		g_assert_true(lf_effect_manager_set_ready_spell(manager, bolt, FALSE, &error));
		g_assert_true(lf_effect_manager_cast_ready_spell(manager, &error));
		g_assert_nonnull(g_object_get_data(G_OBJECT(lf_session_get_melee(session)),
		                                   LF_CASTING_MELEE_KEY));
		lf_weapon_view_update(view, lf_session_get_melee(session), 0.01f, FALSE);
		lf_spell_cast_finish_private(cast);
		lf_weapon_view_update(view, lf_session_get_melee(session), 0.01f, FALSE);
	}

	/* --- spell lights follow the missiles (on by default) --- */
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	lf_spell_cast_update(cast, TICK);
	g_assert_cmpuint(lf_lighting_get_cast_light_count(lighting), ==, 1);
	lf_missile_get_position(lf_spell_cast_get_missile(cast, 0), before);
	g_assert_cmpfloat_with_epsilon(lf_lighting_get_cast_light(lighting, 0)->position[2],
	                               before[2], 1e-4);
	g_assert_cmpfloat_with_epsilon(lf_lighting_get_cast_light(lighting, 0)->radius,
	                               LF_CASTING_LIGHT_RADIUS, 1e-4);
	g_object_set(world.config, "enhancements-spell-lighting", FALSE, NULL);
	lf_spell_cast_update(cast, TICK);
	g_assert_cmpuint(lf_lighting_get_cast_light_count(lighting), ==, 0);
	g_object_set(world.config, "enhancements-spell-lighting", TRUE, NULL);

	/* --- the floating origin moves the missiles --- */
	lf_missile_get_position(lf_spell_cast_get_missile(cast, 0), before);
	lf_spell_cast_translate(cast, offset);
	lf_missile_get_position(lf_spell_cast_get_missile(cast, 0), after);
	g_assert_cmpfloat_with_epsilon(after[0] - before[0], 100.0f, 1e-3);
	g_assert_cmpfloat_with_epsilon(after[2] - before[2], -50.0f, 1e-3);

	/* --- a space change drops them --- */
	lf_spell_cast_clear(cast);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);
	g_assert_null(lf_spell_cast_get_missile(cast, 0));
	g_assert_cmpuint(lf_lighting_get_cast_light_count(lighting), ==, 0);

	g_clear_object(&view);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* enemy spells                                                         */

static gboolean
list_equals(
	GArray     *list,
	const gint *values,
	guint       n
){
	guint i;

	if (list->len != n)
		return FALSE;
	for (i = 0; i < n; i++) {
		if (g_array_index(list, gint, i) != values[i])
			return FALSE;
	}
	return TRUE;
}

static void
test_enemy_spell_lists(void)
{
	static const gint imp[] = { 7, 10, 29, 44 };
	static const gint ghost[] = { 34 };
	static const gint frost[] = { 16, 20 };
	static const gint ancient_lich[] = { 8, 10, 14, 29, 31, 34, 60 };
	GArray *list;

	list = lf_enemy_spells_get_list(1, 1, FALSE);
	g_assert_true(list_equals(list, imp, G_N_ELEMENTS(imp)));
	g_array_unref(list);
	list = lf_enemy_spells_get_list(18, 9, FALSE);
	g_assert_true(list_equals(list, ghost, G_N_ELEMENTS(ghost)));
	g_array_unref(list);
	/* a rat casts nothing */
	list = lf_enemy_spells_get_list(0, 1, TRUE);
	g_assert_cmpuint(list->len, ==, 0);
	g_array_unref(list);
	/* classes by level / 3, capped at the last set; non-casters nothing */
	list = lf_enemy_spells_get_list(128, 2, TRUE);
	g_assert_true(list_equals(list, frost, G_N_ELEMENTS(frost)));
	g_array_unref(list);
	list = lf_enemy_spells_get_list(130, 40, TRUE);
	g_assert_true(list_equals(list, ancient_lich, G_N_ELEMENTS(ancient_lich)));
	g_array_unref(list);
	list = lf_enemy_spells_get_list(130, 40, FALSE);
	g_assert_cmpuint(list->len, ==, 0);
	g_array_unref(list);

	g_assert_cmpint(lf_enemy_spells_get_max_magicka(1), ==, 110);
	g_assert_cmpint(lf_enemy_spells_get_max_magicka(20), ==, 300);
}

/* the session spawns an imp: it learns its spells and casts them */
static void
test_enemy_spells_session(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *imp;
	LfEntity *entity;
	LfEntity *target;
	LfSpellbook *book;
	LfEffectBundleSettings *spell;
	LfSpellCast *cast;
	HitLog hits;
	gfloat feet[3];
	gfloat eye[3];
	guint i;
	guint ranged;
	guint casts;
	gint magicka;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_casting_add_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	watch_hits(world.hooks, &hits);
	target = LF_ENTITY(lf_session_get_player(session));
	player_eye(session, eye);
	lf_player_motor_get_position(lf_session_get_player_motor(session), feet);
	lf_entity_set_position(target, feet);

	/* --- the spawn: the imp's convertible spells, its spell points --- */
	feet[2] += 10.0f;
	imp = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), 1, feet, &error);
	g_assert_no_error(error);
	g_assert_nonnull(imp);
	entity = LF_ENTITY(imp);
	book = lf_entity_get_spellbook(entity);
	g_assert_cmpint(lf_spellbook_find_standard(book, LF_TM5_SPELL_BOLT), >=, 0);
	g_assert_cmpint(lf_spellbook_find_standard(book, LF_TM5_SPELL_BLAST), >=, 0);
	g_assert_cmpint(lf_spellbook_find_standard(book, LF_TM5_SPELL_MEND), >=, 0);
	g_assert_cmpint(lf_entity_get_max_magicka(entity), ==,
	                lf_enemy_spells_get_max_magicka(lf_entity_get_level(entity)));
	g_assert_cmpint(lf_entity_get_magicka(entity), ==, lf_entity_get_max_magicka(entity));
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_DESTRUCTION), ==, 80);
	g_assert_cmpint(lf_entity_get_skill(entity, LF_SKILL_MYSTICISM), ==, 80);

	/* --- choice by distance: touch range gives the self heal (classic
	 * AI), the ranged band a missile spell, in between nothing --- */
	g_object_set(world.config, "enhancements-enhanced-combat-ai", FALSE, NULL);
	spell = lf_enemy_spells_choose(imp, target, 1.0f, lf_session_get_random(session));
	g_assert_nonnull(spell);
	g_assert_cmpint(spell->target, ==, LF_EFFECT_TARGET_CASTER);
	/* enhanced AI: touch and area around caster only (the imp has none) */
	g_object_set(world.config, "enhancements-enhanced-combat-ai", TRUE, NULL);
	g_assert_null(lf_enemy_spells_choose(imp, target, 1.0f, lf_session_get_random(session)));
	g_assert_null(lf_enemy_spells_choose(imp, target, 4.0f, lf_session_get_random(session)));
	g_assert_null(lf_enemy_spells_choose(imp, target, 60.0f, lf_session_get_random(session)));
	ranged = 0;
	for (i = 0; i < 20; i++) {
		spell = lf_enemy_spells_choose(imp, target, 10.0f, lf_session_get_random(session));
		g_assert_nonnull(spell);
		g_assert_true(spell->target == LF_EFFECT_TARGET_SINGLE_AT_RANGE ||
		              spell->target == LF_EFFECT_TARGET_AREA_AT_RANGE);
		ranged++;
	}
	g_assert_cmpuint(ranged, ==, 20);

	/* --- a cast: a missile from the imp towards the player --- */
	lf_enemy_ai_set_target(lf_enemy_get_ai(imp), target);
	magicka = lf_entity_get_magicka(entity);
	g_assert_true(lf_enemy_spells_try_cast(imp, session, target, &error));
	g_assert_no_error(error);
	g_assert_cmpint(lf_entity_get_magicka(entity), <, magicka);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	g_assert_false(lf_spell_cast_is_casting(cast));
	g_assert_true(lf_missile_get_caster(lf_spell_cast_get_missile(cast, 0)) == entity);
	casts = 0;
	for (i = 0; i < 120 && hits.hits == 0; i++)
		lf_spell_cast_update(cast, TICK);
	g_assert_cmpuint(hits.hits, >=, 1);
	g_assert_true(was_hit(&hits, (gint64)LF_ENTITY_PLAYER_LOAD_ID));
	(void)casts;

	/* --- without spell points it casts nothing --- */
	lf_entity_set_magicka(entity, 0);
	g_assert_null(lf_enemy_spells_choose(imp, target, 10.0f, lf_session_get_random(session)));
	g_assert_false(lf_enemy_spells_try_cast(imp, session, target, &error));
	g_assert_no_error(error);

	/* --- a rat learns nothing (and that is no error) --- */
	{
		LfEnemy *rat;

		feet[0] += 3.0f;
		rat = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), 0, feet, &error);
		g_assert_no_error(error);
		g_assert_cmpuint(lf_spellbook_get_count(lf_entity_get_spellbook(LF_ENTITY(rat))), ==, 0);
		g_assert_true(lf_enemy_spells_assign(rat, lf_session_get_magic(session), &error));
		g_assert_no_error(error);
		g_assert_null(lf_enemy_spells_choose(rat, target, 10.0f, lf_session_get_random(session)));
	}

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* the AI's spell block: a sighted target in the ranged band draws fire */
static void
test_enemy_ai_casts(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(GError) error = NULL;
	LfEnemy *imp;
	LfSpellCast *cast;
	LfPlayer *player;
	HitLog hits;
	gfloat feet[3];
	guint ticks;
	guint launched;
	gint magicka;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_casting_add_data(world.arena2);
	/* a fixed seed and classic AI: within reach the imp heals itself,
	 * at range it throws missiles; either counts */
	g_object_set(world.config, "debug-seed", 4242, "enhancements-enhanced-combat-ai", FALSE,
	             NULL);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = lf_session_get_player(session);
	watch_hits(world.hooks, &hits);
	lf_entity_set_max_health(LF_ENTITY(player), 100000);
	lf_entity_set_health(LF_ENTITY(player), 100000);
	lf_player_motor_get_position(lf_session_get_player_motor(session), feet);

	feet[2] += 12.0f;
	imp = lf_entity_manager_spawn_enemy(lf_session_get_entities(session), 1, feet, &error);
	g_assert_no_error(error);
	lf_entity_set_yaw(LF_ENTITY(imp), 180.0f);
	lf_enemy_ai_set_target(lf_enemy_get_ai(imp), LF_ENTITY(player));

	/* a minute of the whole session: the imp casts at least once (a
	 * missile, a hit, or its spell points spent on a heal) */
	launched = 0;
	magicka = lf_entity_get_magicka(LF_ENTITY(imp));
	for (ticks = 0; ticks < 3600 && launched == 0; ticks++) {
		lf_session_step(session, TICK);
		if (lf_spell_cast_get_missile_count(cast) > 0 || hits.hits > 0 ||
		    lf_entity_get_magicka(LF_ENTITY(imp)) < magicka)
			launched++;
	}
	g_assert_cmpuint(launched, >, 0);
	g_test_message("imp cast after %u ticks: %u missiles, %u hits, magicka %d -> %d", ticks,
	               lf_spell_cast_get_missile_count(cast), hits.hits, magicka,
	               lf_entity_get_magicka(LF_ENTITY(imp)));

	g_array_unref(hits.targets);
	g_clear_object(&session);
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* the lf.magic casting functions                                       */

static const gchar casting_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then print('casting check failed: ' .. what); ok = false end\n"
	"end\n"
	"local tick = 0\n"
	"function on_tick(ev)\n"
	"  tick = tick + 1\n"
	"  if tick == 1 then\n"
	"    check(lf.magic.learn(7) >= 0, 'learn bolt')\n"
	"    check(lf.magic.cast('Invented Bolt', true), 'cast animated')\n"
	"    check(lf.magic.casting(), 'casting')\n"
	"    check(lf.magic.missiles() == 0, 'not yet released')\n"
	"  elseif tick == 30 then\n"
	"    check(not lf.magic.casting(), 'animation over')\n"
	"    check(lf.magic.missiles() == 1, 'one missile')\n"
	"    check(lf.magic.missile_position(0) ~= nil, 'position')\n"
	"    check(lf.magic.missile_position(5) == nil, 'past the end')\n"
	"    check(lf.magic.missile_impacted(0) == false, 'in flight')\n"
	"    check(lf.magic.cast_standard(7), 'cast at once')\n"
	"    check(not lf.magic.casting(), 'no animation')\n"
	"    check(lf.magic.missiles() == 2, 'two missiles')\n"
	"    if ok then lf.test.quit(0) else lf.test.quit(3) end\n"
	"  end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script_casting(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--unlimited-magicka",
	                        "--frames", "120", "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_casting_add_data(world.arena2);
	script = g_build_filename(world.root, "casting.lua", NULL);
	g_assert_true(g_file_set_contents(script, casting_script, -1, NULL));
	args[7] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	lf_ts_world_teardown(&world);
}

/* emits an action-triggered event of a cast-spell action at @feet */
static void
trigger_trap(
	LfHookBus    *hooks,
	gint64        load_id,
	gint          spell_id,
	const gfloat *feet
){
	g_autoptr(LfHookEvent) event = NULL;

	event = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_int(event, "load-id", load_id);
	lf_hook_event_set_string(event, "action", "cast-spell");
	lf_hook_event_set_int(event, "index", spell_id);
	lf_hook_event_set_double(event, "x", feet[0]);
	lf_hook_event_set_double(event, "y", feet[1]);
	lf_hook_event_set_double(event, "z", feet[2]);
	lf_hook_bus_emit(hooks, event);
}

/*
 * Integration: spell traps (DFU DaggerfallAction.CastSpell).  A
 * range spell flies at the player from the object, without a caster,
 * then waits out its cooldown; a caster-only spell is readied on the
 * player for free; other actions do nothing.
 */
static void
test_spell_trap(void)
{
	LfTsWorld world;
	g_autoptr(LfSession) session = NULL;
	g_autoptr(LfHookEvent) other = NULL;
	LfSpellCast *cast;
	LfMissile *missile;
	LfEntity *player;
	gfloat feet[3];
	gfloat trap[3];
	gfloat position[3];
	gint magicka;
	guint i;

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_casting_add_data(world.arena2);
	session = lf_ts_world_new_session(&world);
	cast = lf_session_get_spell_cast(session);
	player = LF_ENTITY(lf_session_get_player(session));
	lf_player_motor_get_position(lf_session_get_player_motor(session), feet);
	lf_entity_set_position(player, feet);
	trap[0] = feet[0];
	trap[1] = feet[1];
	trap[2] = feet[2] + 6.0f;

	/* other actions are not traps */
	other = lf_hook_event_new(LF_HOOK_ACTION_TRIGGERED);
	lf_hook_event_set_string(other, "action", "show-text");
	lf_hook_event_set_int(other, "index", LF_TM5_SPELL_BOLT);
	lf_hook_bus_emit(world.hooks, other);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 0);

	/* the first trigger fires: a casterless missile 1 m above the trap,
	 * heading for the player */
	trigger_trap(world.hooks, 77, LF_TM5_SPELL_BOLT, trap);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	missile = lf_spell_cast_get_missile(cast, 0);
	g_assert_null(lf_missile_get_caster(missile));
	lf_missile_get_position(missile, position);
	g_assert_cmpfloat_with_epsilon(position[1], trap[1] + LF_SPELL_TRAP_AIM_HEIGHT, 1e-3f);

	/* the cooldown: 1000 / 45.45 = 22 triggers (float steps may need one
	 * more, as in DFU) before it fires again */
	for (i = 0; i < 21; i++)
		trigger_trap(world.hooks, 77, LF_TM5_SPELL_BOLT, trap);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 1);
	for (i = 0; i < 2 && lf_spell_cast_get_missile_count(cast) == 1; i++)
		trigger_trap(world.hooks, 77, LF_TM5_SPELL_BOLT, trap);
	g_assert_cmpuint(lf_spell_cast_get_missile_count(cast), ==, 2);

	/* a caster-only spell is readied on the player for free */
	magicka = lf_entity_get_magicka(player);
	trigger_trap(world.hooks, 78, LF_TM5_SPELL_MEND, trap);
	g_assert_nonnull(lf_effect_manager_get_ready_spell(lf_entity_get_effects(player)));
	g_assert_cmpint(lf_entity_get_magicka(player), ==, magicka);
	lf_ts_world_teardown(&world);
}

/*
 * Integration: the lf.magic item and choice functions on a headless new
 * game: potions from the recipes are given and drunk, a MAGIC.DEF item
 * and the artifact are given, the ring is used; no choice is pending.
 */
static const gchar items_script[] =
	"local ok = true\n"
	"local function check(cond, what)\n"
	"  if not cond then print('items check failed: ' .. what); ok = false end\n"
	"end\n"
	"local tick = 0\n"
	"function on_tick(ev)\n"
	"  tick = tick + 1\n"
	"  if tick == 2 then\n"
	"    check(lf.magic.choice_key() == nil, 'no choice')\n"
	"    check(lf.magic.choice_count() == 0, 'no choices')\n"
	"    check(lf.magic.choice_label(0) == nil, 'no label')\n"
	"    check(lf.magic.choose(0) == false, 'nothing to choose')\n"
	"    local recipes = lf.magic.recipes()\n"
	"    check(recipes ~= nil and recipes ~= '', 'recipes')\n"
	"    local key = tonumber(string.match(recipes, '^(-?%d+)'))\n"
	"    local before = lf.items.count()\n"
	"    local potion = lf.magic.give_potion(key, 2)\n"
	"    check(potion ~= nil, 'potion given')\n"
	"    check(lf.items.count() == before + 1, 'one stack')\n"
	"    check(lf.magic.use_item(potion), 'drunk')\n"
	"    check(lf.magic.use_item(potion), 'drunk again')\n"
	"    check(lf.items.count() == before, 'both bottles gone')\n"
	"    local ring = lf.magic.give_magic_item(0)\n"
	"    check(ring ~= nil, 'ring given')\n"
	"    check(lf.magic.use_item(ring), 'ring used')\n"
	"    check(lf.magic.give_artifact('invented relic') ~= nil, 'artifact given')\n"
	"    if ok then print('m5 items script passed'); lf.test.quit(0) else lf.test.quit(3) end\n"
	"  end\n"
	"end\n"
	"lf.on('post-update', 'on_tick')\n";

static void
test_script_items(void)
{
	LfTsWorld world;
	g_autofree gchar *script = NULL;
	g_autofree gchar *out = NULL;
	gint status;
	const gchar *args[] = { "--no-window", "--new-game", "--quick-start", "--frames", "60",
	                        "--script", NULL, NULL };

	lf_ts_world_setup(&world);
	lf_tm_add_m3_data(world.arena2);
	lf_tm5_casting_add_data(world.arena2);
	script = g_build_filename(world.root, "items.lua", NULL);
	g_assert_true(g_file_set_contents(script, items_script, -1, NULL));
	args[6] = script;
	status = lf_ts_run_librefall(world.arena2, args, &out, NULL);
	if (status != 0 || out == NULL || strstr(out, "m5 items script passed") == NULL)
		g_printerr("%s\n", out != NULL ? out : "");
	g_assert_cmpint(status, ==, 0);
	g_assert_nonnull(out);
	g_assert_nonnull(strstr(out, "m5 items script passed"));
	lf_ts_world_teardown(&world);
}

/* ------------------------------------------------------------------ */
/* the fixture                                                          */

static void
test_fixture(void)
{
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(LfSpellsStd) spells = NULL;
	g_autoptr(GError) error = NULL;

	bytes = lf_tm5_casting_spells_std();
	spells = lf_spells_std_new_from_bytes(bytes, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(lf_spells_std_get_count(spells), ==, LF_TM5_CASTING_SPELL_COUNT);
	g_assert_nonnull(lf_spells_std_lookup(spells, LF_TM5_SPELL_BOLT));
	g_assert_nonnull(lf_spells_std_lookup(spells, LF_TM5_SPELL_NOVA));
}

int
main(
	int    argc,
	char **argv
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/spell-cast/tables", test_tables);
	g_test_add_func("/spell-cast/geometry", test_geometry);
	g_test_add_func("/spell-cast/fixture", test_fixture);
	g_test_add_func("/spell-cast/player-animation", test_player_cast_animation);
	g_test_add_func("/spell-cast/no-anim-and-caster", test_no_anim_and_caster);
	g_test_add_func("/spell-cast/missile/hits-enemy", test_missile_hits_enemy);
	g_test_add_func("/spell-cast/missile/wall-and-area", test_missile_wall_and_area);
	g_test_add_func("/spell-cast/missile/area-at-feet", test_area_at_feet);
	g_test_add_func("/spell-cast/missile/lifespan", test_missile_lifespan);
	g_test_add_func("/spell-cast/touch", test_touch);
	g_test_add_func("/spell-cast/area-around-caster", test_area_around_caster);
	g_test_add_func("/spell-cast/townsfolk", test_townsfolk);
	g_test_add_func("/spell-cast/clear-translate-lights", test_clear_translate_lights);
	g_test_add_func("/enemy-spells/lists", test_enemy_spell_lists);
	g_test_add_func("/enemy-spells/session", test_enemy_spells_session);
	g_test_add_func("/enemy-spells/ai", test_enemy_ai_casts);
	g_test_add_func("/spell-cast/script", test_script_casting);
	g_test_add_func("/spell-cast/script-items", test_script_items);
	g_test_add_func("/spell-cast/trap", test_spell_trap);

	return g_test_run();
}
