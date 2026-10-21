/*
 * test-dramatic-death.c - a killing blow that waits, and the blood gap
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hermetic (G_TEST_OPTION_ISOLATE_DIRS, the synthetic session).  The
 * option off is the corpse on the blow.  On, an enemy with a brain
 * stays alive at 0 health until knockback is spent and the body has
 * stopped; a flyer falls onto a real floor first.  A save during the
 * fall is health 0 and dead false.  video.blood-fall adds a
 * damage-scaled pool, a ceiling drip and overkill splats on top of
 * the existing spray, and neither path loads a texture.
 */

#include <librefall.h>

#include <math.h>
#include <string.h>

#include "combat/lf-combat-private.h"
#include "fixtures/lf-test-session.h"

#define ID_RAT (0)
#define ID_IMP (1)
#define STEP   (1.0f / 60.0f)

/* a blood room far from the fixture dungeon, floor top at this y */
#define BLOOD_X (8000.0f)
#define BLOOD_Y (80.0f)
#define BLOOD_Z (8000.0f)

/* ------------------------------------------------------------------ */
/* A room the body can land on                                         */

static void
tri(
	LfCollisionGeometry *g,
	gfloat ax, gfloat ay, gfloat az,
	gfloat bx, gfloat by, gfloat bz,
	gfloat cx, gfloat cy, gfloat cz
){
	gfloat a[3];
	gfloat b[3];
	gfloat c[3];

	a[0] = ax; a[1] = ay; a[2] = az;
	b[0] = bx; b[1] = by; b[2] = bz;
	c[0] = cx; c[1] = cy; c[2] = cz;
	lf_collision_geometry_append_triangle(g, a, b, c, LF_COLLISION_TAG_STATIC);
}

static void
box(
	LfCollisionGeometry *g,
	gfloat x0, gfloat y0, gfloat z0,
	gfloat x1, gfloat y1, gfloat z1
){
	tri(g, x0, y0, z0, x1, y0, z0, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y0, z1, x0, y0, z1);
	tri(g, x0, y1, z0, x1, y1, z1, x1, y1, z0);
	tri(g, x0, y1, z0, x0, y1, z1, x1, y1, z1);
	tri(g, x0, y0, z0, x0, y1, z1, x0, y1, z0);
	tri(g, x0, y0, z0, x0, y0, z1, x0, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z0, x1, y1, z1);
	tri(g, x1, y0, z0, x1, y1, z1, x1, y0, z1);
	tri(g, x0, y0, z0, x1, y1, z0, x1, y0, z0);
	tri(g, x0, y0, z0, x0, y1, z0, x1, y1, z0);
	tri(g, x0, y0, z1, x1, y0, z1, x1, y1, z1);
	tri(g, x0, y0, z1, x1, y1, z1, x0, y1, z1);
}

/* floor top at y = 0, ceiling at @height */
static void
room(
	LfCollisionGeometry *g,
	gfloat x0, gfloat z0,
	gfloat x1, gfloat z1,
	gfloat height
){
	box(g, x0, -1.0f, z0, x1, 0.0f, z1);
	box(g, x0, height, z0, x1, height + 1.0f, z1);
	box(g, x0 - 1.0f, 0.0f, z0, x0, height, z1);
	box(g, x1, 0.0f, z0, x1 + 1.0f, height, z1);
	box(g, x0, 0.0f, z0 - 1.0f, x1, height, z0);
	box(g, x0, 0.0f, z1, x1, height, z1 + 1.0f);
}

static LfCollisionWorld *
make_room(gfloat height)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfCollisionWorld *world;

	geometry = lf_collision_geometry_new();
	room(geometry, -6.0f, -6.0f, 6.0f, 6.0f, height);
	world = lf_collision_world_new();
	g_assert_true(lf_collision_world_set_static(world, geometry, &error));
	g_assert_no_error(error);
	return world;
}

/* ------------------------------------------------------------------ */
/* Session, sound, an enemy with a brain                               */

typedef struct {
	GArray *clips;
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
	SoundLog *log;

	(void)session;
	(void)positional;
	(void)x;
	(void)y;
	(void)z;
	(void)volume;
	log = (SoundLog *)user_data;
	g_array_append_val(log->clips, clip);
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

typedef struct {
	LfTsWorld         world;
	LfSession        *session;
	LfPlayer         *player;
	LfCollisionWorld *room;
	SoundLog          sounds;
} Rig;

static void
place(
	LfEntity *entity,
	gfloat    x,
	gfloat    y,
	gfloat    z
){
	gfloat feet[3];

	feet[0] = x;
	feet[1] = y;
	feet[2] = z;
	lf_entity_set_position(entity, feet);
}

static void
open_rig(
	Rig      *rig,
	gboolean  dramatic
){
	memset(rig, 0, sizeof(*rig));
	lf_ts_world_setup(&rig->world);
	rig->session = lf_ts_world_new_session(&rig->world);
	g_object_set(lf_session_get_config(rig->session),
	             "combat-dramatic-deaths", dramatic,
	             NULL);
	rig->player = lf_session_get_player(rig->session);
	place(LF_ENTITY(rig->player), 0.0f, 0.0f, 0.0f);
	rig->sounds.clips = g_array_new(FALSE, FALSE, sizeof(gint));
	g_signal_connect(rig->session, "sound", G_CALLBACK(on_sound), &rig->sounds);
	rig->room = make_room(5.0f);
	lf_entity_manager_set_collision_world(lf_session_get_entities(rig->session), rig->room);
}

static void
close_rig(Rig *rig)
{
	g_array_unref(rig->sounds.clips);
	g_clear_object(&rig->session);
	g_clear_object(&rig->room);
	lf_ts_world_teardown(&rig->world);
}

/* an enemy from the catalog, so it has an AI; health is set high */
static LfEnemy *
spawn_ai(
	Rig   *rig,
	gint   mobile_id,
	gfloat x,
	gfloat y,
	gfloat z
){
	g_autoptr(GError) error = NULL;
	g_autoptr(LfEnemyCatalog) catalog = NULL;
	LfEnemy *enemy;

	/*
	 * The synthetic session has no MONSTER.BSA, so its manager's catalog
	 * is NULL.  The shipped enemies table is enough: lf_enemy_new copies
	 * the definition onto the enemy.
	 */
	catalog = lf_enemy_catalog_new(lf_tables_get_default(), NULL, NULL, &error);
	g_assert_no_error(error);
	enemy = lf_enemy_new(catalog, mobile_id, LF_MOBILE_GENDER_MALE, 1,
	                     lf_session_get_random(rig->session), &error);
	g_assert_no_error(error);
	g_assert_nonnull(enemy);
	g_assert_nonnull(lf_enemy_get_ai(enemy));
	lf_entity_set_max_health(LF_ENTITY(enemy), 400);
	lf_entity_set_health(LF_ENTITY(enemy), 400);
	place(LF_ENTITY(enemy), x, y, z);
	lf_entity_manager_add(lf_session_get_entities(rig->session), LF_ENTITY(enemy));
	place(LF_ENTITY(enemy), x, y, z);
	return enemy;
}

static void
kill_blow(
	Rig     *rig,
	LfEnemy *enemy
){
	gfloat direction[3];

	direction[0] = 1.0f;
	direction[1] = 0.0f;
	direction[2] = 0.0f;
	lf_entity_damage(LF_ENTITY(enemy), 9999, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig->player));
	lf_enemy_ai_apply_hit_knockback(lf_enemy_get_ai(enemy), LF_ENTITY(rig->player), 40, direction);
}

static void
tick(
	Rig     *rig,
	LfEnemy *enemy,
	gfloat   dt
){
	lf_enemy_ai_update(lf_enemy_get_ai(enemy), lf_session_get_entities(rig->session), dt);
}

static void
until_dead(
	Rig     *rig,
	LfEnemy *enemy
){
	guint i;

	for (i = 0; i < 600 && !lf_entity_is_dead(LF_ENTITY(enemy)); i++)
		tick(rig, enemy, STEP);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
}

static gfloat
feet_y(LfEntity *entity)
{
	gfloat feet[3];

	lf_entity_get_position(entity, feet);
	return feet[1];
}

/* ------------------------------------------------------------------ */
/* The corpse                                                           */

/* the option off: the corpse is there on the blow, brain or not */
static void
test_option_off_instant(void)
{
	Rig rig;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfEnemy) bare = NULL;

	open_rig(&rig, FALSE);
	enemy = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	kill_blow(&rig, enemy);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_nonnull(lf_enemy_get_corpse(enemy));
	g_assert_true(heard(&rig.sounds, LF_COMBAT_CLIP_BODY_FALL));

	/* built with g_object_new: no AI, so the option cannot hold it */
	g_object_set(lf_session_get_config(rig.session), "combat-dramatic-deaths", TRUE, NULL);
	bare = (LfEnemy *)g_object_new(LF_TYPE_ENEMY, NULL);
	lf_entity_set_max_health(LF_ENTITY(bare), 30);
	lf_entity_set_health(LF_ENTITY(bare), 30);
	lf_entity_manager_add(lf_session_get_entities(rig.session), LF_ENTITY(bare));
	g_assert_null(lf_enemy_get_ai(bare));
	lf_entity_damage(LF_ENTITY(bare), 100, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig.player));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(bare)));

	/* the player is never held */
	lf_entity_set_max_health(LF_ENTITY(rig.player), 20);
	lf_entity_set_health(LF_ENTITY(rig.player), 20);
	lf_entity_damage(LF_ENTITY(rig.player), 50, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(enemy));
	g_assert_true(lf_entity_is_dead(LF_ENTITY(rig.player)));
	g_assert_true(lf_session_is_player_dead(rig.session));

	close_rig(&rig);
}

/*
 * set_health(0) does not die by itself.  With the option off the enemy
 * stays alive.  With it on, the next update treats health 0 as a fall
 * and, once the body is already stopped, makes the corpse.
 */
static void
test_set_health_stays_alive_until_the_option(void)
{
	Rig rig;
	g_autoptr(LfEnemy) enemy = NULL;
	guint i;

	open_rig(&rig, FALSE);
	enemy = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	lf_entity_set_health(LF_ENTITY(enemy), 0);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	for (i = 0; i < 30; i++)
		tick(&rig, enemy, STEP);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_null(lf_enemy_get_corpse(enemy));

	g_object_set(lf_session_get_config(rig.session), "combat-dramatic-deaths", TRUE, NULL);
	tick(&rig, enemy, STEP);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_nonnull(lf_enemy_get_corpse(enemy));

	close_rig(&rig);
}

/* the blow waits; a short step does not finish it; the bark is the game's */
static void
test_wait_for_the_body(void)
{
	Rig rig;
	g_autoptr(LfEnemy) enemy = NULL;
	const LfMobileEnemy *definition;
	gint bark;

	open_rig(&rig, TRUE);
	enemy = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	definition = lf_enemy_get_definition(enemy);
	g_assert_nonnull(definition);
	bark = definition->bark_sound;
	g_assert_cmpint(bark, >=, 0);
	g_assert_cmpint(bark, !=, LF_COMBAT_CLIP_BODY_FALL);

	kill_blow(&rig, enemy);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(enemy)), ==, 0);
	g_assert_null(lf_enemy_get_corpse(enemy));
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(lf_enemy_get_ai(enemy)), >, 0.0f);
	g_assert_true(heard(&rig.sounds, bark));
	g_assert_false(heard(&rig.sounds, LF_COMBAT_CLIP_BODY_FALL));

	/* one short step has not spent the knockback */
	tick(&rig, enemy, 0.01f);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(lf_enemy_get_ai(enemy)), >, 0.0f);
	g_assert_null(lf_enemy_get_corpse(enemy));

	until_dead(&rig, enemy);
	g_assert_nonnull(lf_enemy_get_corpse(enemy));
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(lf_enemy_get_ai(enemy)), ==, 0.0f);
	g_assert_true(heard(&rig.sounds, LF_COMBAT_CLIP_BODY_FALL));

	close_rig(&rig);
}

/* turning the option off while the body is still sliding finishes it */
static void
test_option_off_mid_fall(void)
{
	Rig rig;
	g_autoptr(LfEnemy) enemy = NULL;

	open_rig(&rig, TRUE);
	enemy = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	kill_blow(&rig, enemy);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_cmpfloat(lf_enemy_ai_get_knockback(lf_enemy_get_ai(enemy)), >, 0.0f);

	g_object_set(lf_session_get_config(rig.session), "combat-dramatic-deaths", FALSE, NULL);
	tick(&rig, enemy, 0.01f);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(enemy)));
	g_assert_nonnull(lf_enemy_get_corpse(enemy));

	close_rig(&rig);
}

/* a flyer drops onto the floor before the corpse exists */
static void
test_flier_falls_first(void)
{
	Rig rig;
	g_autoptr(LfEnemy) imp = NULL;
	const LfMobileEnemy *definition;

	open_rig(&rig, TRUE);
	imp = spawn_ai(&rig, ID_IMP, 1.5f, 3.0f, 0.0f);
	definition = lf_enemy_get_definition(imp);
	g_assert_nonnull(definition);
	g_assert_cmpint(definition->behaviour, ==, LF_MOBILE_BEHAVIOUR_FLYING);
	g_assert_cmpfloat(feet_y(LF_ENTITY(imp)), >, 2.5f);

	lf_entity_damage(LF_ENTITY(imp), 9999, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig.player));
	g_assert_false(lf_entity_is_dead(LF_ENTITY(imp)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(imp)), ==, 0);
	g_assert_null(lf_enemy_get_corpse(imp));

	tick(&rig, imp, STEP);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(imp)));
	g_assert_cmpfloat(feet_y(LF_ENTITY(imp)), >, 2.0f);

	until_dead(&rig, imp);
	g_assert_nonnull(lf_enemy_get_corpse(imp));
	g_assert_cmpfloat(feet_y(LF_ENTITY(imp)), <, 0.6f);
	g_assert_cmpfloat(feet_y(LF_ENTITY(imp)), >, -0.2f);

	close_rig(&rig);
}

/* a save during the fall is health 0 and not dead; loading resumes it */
static void
test_save_resumes_the_fall(void)
{
	Rig rig;
	g_autoptr(LfEnemy) rat = NULL;
	g_autoptr(LfEnemy) loaded_rat = NULL;
	g_autoptr(LfEnemy) imp = NULL;
	g_autoptr(LfEnemy) loaded_imp = NULL;
	g_autoptr(GVariant) rat_state = NULL;
	g_autoptr(GVariant) imp_state = NULL;
	g_autoptr(GError) error = NULL;
	gboolean dead;
	gint health;

	open_rig(&rig, TRUE);

	rat = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	kill_blow(&rig, rat);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(rat)));
	rat_state = lf_entity_save_state(LF_ENTITY(rat));
	health = -1;
	dead = TRUE;
	g_assert_true(g_variant_lookup(rat_state, "health", "i", &health));
	g_assert_true(g_variant_lookup(rat_state, "dead", "b", &dead));
	g_assert_cmpint(health, ==, 0);
	g_assert_false(dead);
	g_assert_null(lf_enemy_get_corpse(rat));

	loaded_rat = spawn_ai(&rig, ID_RAT, 1.5f, 0.0f, 0.0f);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(loaded_rat), rat_state,
	                                      lf_session_get_item_templates(rig.session), &error));
	g_assert_no_error(error);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(loaded_rat)));
	g_assert_cmpint(lf_entity_get_health(LF_ENTITY(loaded_rat)), ==, 0);
	until_dead(&rig, loaded_rat);
	g_assert_nonnull(lf_enemy_get_corpse(loaded_rat));

	imp = spawn_ai(&rig, ID_IMP, -1.5f, 3.0f, 0.0f);
	lf_entity_damage(LF_ENTITY(imp), 9999, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig.player));
	tick(&rig, imp, STEP);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(imp)));
	g_assert_cmpfloat(feet_y(LF_ENTITY(imp)), >, 2.0f);
	imp_state = lf_entity_save_state(LF_ENTITY(imp));
	health = -1;
	dead = TRUE;
	g_assert_true(g_variant_lookup(imp_state, "health", "i", &health));
	g_assert_true(g_variant_lookup(imp_state, "dead", "b", &dead));
	g_assert_cmpint(health, ==, 0);
	g_assert_false(dead);

	loaded_imp = spawn_ai(&rig, ID_IMP, -1.5f, 0.0f, 0.0f);
	g_assert_true(lf_entity_restore_state(LF_ENTITY(loaded_imp), imp_state,
	                                      lf_session_get_item_templates(rig.session), &error));
	g_assert_no_error(error);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(loaded_imp)));
	g_assert_cmpfloat(feet_y(LF_ENTITY(loaded_imp)), >, 2.0f);
	tick(&rig, loaded_imp, STEP);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(loaded_imp)));
	g_assert_cmpfloat(feet_y(LF_ENTITY(loaded_imp)), >, 1.5f);
	until_dead(&rig, loaded_imp);
	g_assert_nonnull(lf_enemy_get_corpse(loaded_imp));
	g_assert_cmpfloat(feet_y(LF_ENTITY(loaded_imp)), <, 0.6f);

	close_rig(&rig);
}

/* ------------------------------------------------------------------ */
/* Blood: the spray stays, the gap is added, nothing is a texture      */

static void
add_blood_room(LfSession *session)
{
	g_autoptr(LfCollisionGeometry) geometry = NULL;
	g_autoptr(GError) error = NULL;
	LfWorld *world;
	gfloat origin[3];
	guint id;

	geometry = lf_collision_geometry_new();
	room(geometry, -8.0f, -8.0f, 8.0f, 8.0f, 4.0f);
	world = lf_session_get_world(session);
	g_assert_nonnull(world);
	g_assert_nonnull(lf_world_get_collision(world));
	origin[0] = BLOOD_X;
	origin[1] = BLOOD_Y;
	origin[2] = BLOOD_Z;
	id = lf_collision_world_add_static(lf_world_get_collision(world), geometry, origin, &error);
	g_assert_no_error(error);
	g_assert_cmpuint(id, >, 0);
}

static LfEnemy *
blood_enemy(
	Rig  *rig,
	gint  health
){
	LfEnemy *enemy;

	enemy = spawn_ai(rig, ID_RAT, BLOOD_X, BLOOD_Y, BLOOD_Z);
	lf_entity_set_load_id(LF_ENTITY(enemy), 77);
	lf_entity_set_max_health(LF_ENTITY(enemy), health);
	lf_entity_set_health(LF_ENTITY(enemy), health);
	place(LF_ENTITY(enemy), BLOOD_X, BLOOD_Y, BLOOD_Z);
	return enemy;
}

static gfloat
max_size(LfDecals *decals)
{
	gfloat max;
	guint i;

	max = 0.0f;
	for (i = 0; i < lf_decals_get_count(decals); i++) {
		LfDecal decal;

		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		if (decal.size > max)
			max = decal.size;
	}
	return max;
}

static void
assert_decals_are_geometry(LfDecals *decals)
{
	guint i;

	for (i = 0; i < lf_decals_get_count(decals); i++) {
		LfDecal decal;
		gfloat length;
		guint k;

		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		g_assert_true(isfinite(decal.size));
		g_assert_cmpfloat(decal.size, >=, 0.05f);
		g_assert_cmpfloat(decal.size, <=, 2.0f);
		length = 0.0f;
		for (k = 0; k < 3; k++)
			length += decal.normal[k] * decal.normal[k];
		g_assert_cmpfloat_with_epsilon(length, 1.0f, 1e-4f);
	}
}

static gboolean
has_high_and_low(
	LfDecals *decals,
	gfloat    feet,
	gboolean *high,
	gboolean *low
){
	guint i;
	gfloat chest;

	*high = FALSE;
	*low = FALSE;
	chest = feet + LF_DECALS_CHEST_HEIGHT;
	for (i = 0; i < lf_decals_get_count(decals); i++) {
		LfDecal decal;

		g_assert_true(lf_decals_get_decal(decals, i, &decal));
		if (decal.position[1] > chest + 1.0f)
			*high = TRUE;
		if (decal.position[1] < chest - 0.5f)
			*low = TRUE;
	}
	return *high && *low;
}

/* the existing spray is unchanged; blood-fall adds the ceiling and the drip */
static void
test_blood_fall_gap(void)
{
	Rig rig;
	g_autoptr(LfEnemy) enemy = NULL;
	g_autoptr(LfDecals) spray_only = NULL;
	g_autoptr(LfDecals) both = NULL;
	g_autoptr(LfDecals) small = NULL;
	g_autoptr(LfDecals) large = NULL;
	g_autoptr(LfDecals) plain = NULL;
	g_autoptr(LfDecals) overkill = NULL;
	g_autoptr(LfEnemy) small_enemy = NULL;
	g_autoptr(LfEnemy) large_enemy = NULL;
	g_autoptr(LfEnemy) plain_enemy = NULL;
	g_autoptr(LfEnemy) over_enemy = NULL;
	gboolean high;
	gboolean low;
	guint spray_count;
	guint i;
	gint applied;

	open_rig(&rig, FALSE);
	add_blood_room(rig.session);
	enemy = blood_enemy(&rig, 500);

	g_object_set(lf_session_get_config(rig.session),
	             "video-blood-decals", TRUE,
	             "video-blood-fall", FALSE,
	             "combat-impact-sprays", FALSE,
	             NULL);
	spray_only = lf_decals_new(lf_session_get_config(rig.session));
	lf_decals_attach(spray_only, rig.session);
	applied = lf_entity_damage(LF_ENTITY(enemy), 10, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig.player));
	g_assert_cmpint(applied, ==, 10);
	g_assert_false(lf_entity_is_dead(LF_ENTITY(enemy)));
	spray_count = lf_decals_get_count(spray_only);
	g_assert_cmpuint(spray_count, >=, 1);
	high = FALSE;
	for (i = 0; i < spray_count; i++) {
		LfDecal decal;

		g_assert_true(lf_decals_get_decal(spray_only, i, &decal));
		if (decal.position[1] > BLOOD_Y + LF_DECALS_CHEST_HEIGHT + 0.5f)
			high = TRUE;
	}
	g_assert_false(high);

	/*
	 * attach(NULL) clears the list.  Keep a copy of the spray so the
	 * next blow can be checked against it.
	 */
	{
		g_autofree LfDecal *saved = NULL;

		saved = g_new(LfDecal, spray_count);
		for (i = 0; i < spray_count; i++)
			g_assert_true(lf_decals_get_decal(spray_only, i, &saved[i]));
		lf_decals_attach(spray_only, NULL);

		g_object_set(lf_session_get_config(rig.session), "video-blood-fall", TRUE, NULL);
		both = lf_decals_new(lf_session_get_config(rig.session));
		lf_decals_attach(both, rig.session);
		applied = lf_entity_damage(LF_ENTITY(enemy), 10, LF_DAMAGE_SOURCE_MELEE, LF_ENTITY(rig.player));
		g_assert_cmpint(applied, ==, 10);
		g_assert_cmpuint(lf_decals_get_count(both), >, spray_count);
		for (i = 0; i < spray_count; i++) {
			LfDecal after;

			g_assert_true(lf_decals_get_decal(both, i, &after));
			g_assert_cmpfloat_with_epsilon(saved[i].size, after.size, 1e-4f);
			g_assert_cmpfloat_with_epsilon(saved[i].position[0], after.position[0], 1e-3f);
			g_assert_cmpfloat_with_epsilon(saved[i].position[1], after.position[1], 1e-3f);
			g_assert_cmpfloat_with_epsilon(saved[i].position[2], after.position[2], 1e-3f);
		}
	}

	g_assert_true(has_high_and_low(both, BLOOD_Y, &high, &low));
	g_assert_true(high);
	g_assert_true(low);
	assert_decals_are_geometry(both);
	lf_decals_attach(both, NULL);

	/* size follows the blow, with the spray off so only the gap is measured */
	g_object_set(lf_session_get_config(rig.session),
	             "video-blood-decals", FALSE,
	             "video-blood-fall", TRUE,
	             NULL);
	small_enemy = blood_enemy(&rig, 500);
	small = lf_decals_new(lf_session_get_config(rig.session));
	lf_decals_attach(small, rig.session);
	applied = lf_entity_damage(LF_ENTITY(small_enemy), 10, LF_DAMAGE_SOURCE_MELEE,
	                           LF_ENTITY(rig.player));
	g_assert_cmpint(applied, ==, 10);
	g_assert_cmpfloat(max_size(small), <, 0.40f);
	g_assert_cmpuint(lf_decals_get_count(small), >=, 1);
	lf_decals_attach(small, NULL);

	large_enemy = blood_enemy(&rig, 500);
	large = lf_decals_new(lf_session_get_config(rig.session));
	lf_decals_attach(large, rig.session);
	applied = lf_entity_damage(LF_ENTITY(large_enemy), 100, LF_DAMAGE_SOURCE_MELEE,
	                           LF_ENTITY(rig.player));
	g_assert_cmpint(applied, ==, 100);
	g_assert_cmpfloat(max_size(large), >, max_size(small));
	g_assert_cmpfloat(max_size(large), >, 0.90f);
	assert_decals_are_geometry(large);
	lf_decals_attach(large, NULL);

	/* the same landed amount: overkill (struck past the health left) adds more */
	plain_enemy = blood_enemy(&rig, 200);
	plain = lf_decals_new(lf_session_get_config(rig.session));
	lf_decals_attach(plain, rig.session);
	applied = lf_entity_damage(LF_ENTITY(plain_enemy), 10, LF_DAMAGE_SOURCE_MELEE,
	                           LF_ENTITY(rig.player));
	g_assert_cmpint(applied, ==, 10);
	lf_decals_attach(plain, NULL);

	over_enemy = blood_enemy(&rig, 10);
	overkill = lf_decals_new(lf_session_get_config(rig.session));
	lf_decals_attach(overkill, rig.session);
	applied = lf_entity_damage(LF_ENTITY(over_enemy), 50, LF_DAMAGE_SOURCE_MELEE,
	                           LF_ENTITY(rig.player));
	g_assert_cmpint(applied, ==, 10);
	g_assert_true(lf_entity_is_dead(LF_ENTITY(over_enemy)));
	g_assert_cmpuint(lf_decals_get_count(overkill), >, lf_decals_get_count(plain));
	assert_decals_are_geometry(overkill);

	close_rig(&rig);
}

/* the two sources name no repaint and no mod archive */
static void
test_no_repaint_files(void)
{
	static const gchar *const names[] = {
		"src/combat/lf-dramatic-death.c",
		"src/effects/lf-decals.c"
	};
	static const gchar *const banned[] = { ".png", ".jpg", ".dds", ".dfmod" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS(names); i++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *text = NULL;
		guint b;

		path = g_build_filename(LF_DEV_PROJECT_DIR, names[i], NULL);
		g_assert_true(g_file_get_contents(path, &text, NULL, NULL));
		for (b = 0; b < G_N_ELEMENTS(banned); b++)
			g_assert_null(strstr(text, banned[b]));
	}
}

/* ------------------------------------------------------------------ */

int
main(
	int   argc,
	char *argv[]
){
	g_test_init(&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

	g_test_add_func("/dramatic-death/option-off-instant", test_option_off_instant);
	g_test_add_func("/dramatic-death/set-health-stays", test_set_health_stays_alive_until_the_option);
	g_test_add_func("/dramatic-death/wait", test_wait_for_the_body);
	g_test_add_func("/dramatic-death/option-off-mid-fall", test_option_off_mid_fall);
	g_test_add_func("/dramatic-death/flier", test_flier_falls_first);
	g_test_add_func("/dramatic-death/save-resumes", test_save_resumes_the_fall);
	g_test_add_func("/dramatic-death/blood-fall", test_blood_fall_gap);
	g_test_add_func("/dramatic-death/no-repaint", test_no_repaint_files);

	return g_test_run();
}
