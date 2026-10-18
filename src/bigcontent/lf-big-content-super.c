/*
 * lf-big-content-super.c - super dungeons in the offline game
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M19 unit U19.4 (docs/bigcontent/super-dungeons.org).  A wing is a
 * custom dungeon (lf_world_enter_custom_dungeon()) grown from the run's
 * seed out of Daggerfall's own RDB blocks exactly as an Oblivion plane
 * is, with the wing's roster in place of the Daedra and its keeper
 * standing at the far end; the next wing opens when the keeper falls.
 * The same definitions run on the realm for a group (LfServerContent).
 */

#include "librefall.h"
#include "bigcontent/lf-big-content-private.h"

#include <math.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* The run                                                            */

void
bc_super_free_run(BcSuperRun *run)
{
	if (run == NULL)
		return;
	g_free(run->id);
	g_free(run);
}

void
bc_super_reset(LfBigContent *self)
{
	bc_super_free_run(self->run);
	self->run = NULL;
}

static gchar *
wing_tag(
	const BcSuperRun *run,
	gint              wing
){
	return g_strdup_printf("%s%u-%d", LF_SUPER_TAG_PREFIX, run->serial, wing + 1);
}

static LfWorld *
world_of(LfBigContent *self)
{
	return self->session != NULL ? lf_session_get_world(self->session) : NULL;
}

/* the wing the player stands in (the custom dungeon's tag), -1 for none */
static gint
current_wing(
	LfBigContent *self,
	const BcSuperRun *run
){
	g_autofree gchar *prefix = NULL;
	LfCustomDungeon *custom;
	LfWorld *world;
	const gchar *tag;

	world = world_of(self);
	custom = world != NULL ? lf_world_get_custom_dungeon(world) : NULL;
	if (custom == NULL || run == NULL)
		return -1;
	tag = lf_custom_dungeon_get_tag(custom);
	prefix = g_strdup_printf("%s%u-", LF_SUPER_TAG_PREFIX, run->serial);
	if (!g_str_has_prefix(tag, prefix))
		return -1;
	return (gint)g_ascii_strtoll(tag + strlen(prefix), NULL, 10) - 1;
}

/* a run that never began (a refusal after it was made) gives its serial back */
static void
abort_new_run(
	LfBigContent *self,
	gboolean      created
){
	if (!created)
		return;
	bc_super_reset(self);
	self->next_run_serial--;
}

/* whether the player is in any super dungeon wing (of any run) */
static gboolean
in_any_wing(LfBigContent *self)
{
	LfCustomDungeon *custom;
	LfWorld *world;

	world = world_of(self);
	custom = world != NULL ? lf_world_get_custom_dungeon(world) : NULL;
	return custom != NULL && g_str_has_prefix(lf_custom_dungeon_get_tag(custom), LF_SUPER_TAG_PREFIX);
}

/* the wing's layout: the same seed, the same dungeon on every visit */
static LfCustomDungeon *
make_wing(
	LfBigContent       *self,
	const BcSuperRun   *run,
	const LfSuperWing  *wing,
	gint                index,
	gint               *out_keep_x,
	gint               *out_keep_z,
	GError            **error
){
	g_autofree gchar *tag = NULL;

	tag = wing_tag(run, index);
	return lf_super_wing_make(world_of(self), wing, tag,
	                          (guint32)(bc_seed(self, run->seed, (guint64)index + 1) & 0xffffffffu),
	                          out_keep_x, out_keep_z, error);
}

/* ------------------------------------------------------------------ */
/* The keeper                                                         */

/* the keep block's marker nearest the middle of its markers that has a
 * floor under it; else the arrival */
static gboolean
find_keeper_spot(
	LfWorld *world,
	gint     keep_x,
	gint     keep_z,
	gfloat  *out_feet
){
	LfCollisionWorld *collision;
	LfArrivalPoint arrival;
	LfScene *scene;
	gfloat centre[3] = { 0.0f, 0.0f, 0.0f };
	gfloat best;
	gboolean found;
	guint in_keep;
	guint n;
	guint i;

	scene = lf_world_get_scene(world);
	if (scene == NULL || !lf_world_get_arrival(world, &arrival))
		return FALSE;
	collision = lf_world_get_collision(world);
	n = lf_scene_get_spawn_count(scene);
	in_keep = 0;
	for (i = 0; i < n; i++) {
		const LfSceneSpawn *spawn;

		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->block_x != keep_x || spawn->block_z != keep_z)
			continue;
		centre[0] += spawn->position[0];
		centre[1] += spawn->position[1];
		centre[2] += spawn->position[2];
		in_keep++;
	}
	found = FALSE;
	best = G_MAXFLOAT;
	if (in_keep > 0) {
		centre[0] /= (gfloat)in_keep;
		centre[1] /= (gfloat)in_keep;
		centre[2] /= (gfloat)in_keep;
	}
	for (i = 0; in_keep > 0 && i < n; i++) {
		const LfSceneSpawn *spawn;
		gfloat probe[3];
		gfloat floor;
		gfloat dx;
		gfloat dy;
		gfloat dz;
		gfloat d;

		spawn = lf_scene_get_spawn(scene, i);
		if (spawn->block_x != keep_x || spawn->block_z != keep_z)
			continue;
		dx = spawn->position[0] - centre[0];
		dy = spawn->position[1] - centre[1];
		dz = spawn->position[2] - centre[2];
		d = dx * dx + dy * dy + dz * dz;
		probe[0] = spawn->position[0];
		probe[1] = spawn->position[1] + 0.5f;
		probe[2] = spawn->position[2];
		if (d >= best || collision == NULL || !lf_collision_world_probe_ground(collision, probe, 4.0f, &floor))
			continue;
		best = d;
		out_feet[0] = spawn->position[0];
		out_feet[1] = floor;
		out_feet[2] = spawn->position[2];
		found = TRUE;
	}
	if (!found)
		memcpy(out_feet, arrival.position, sizeof(gfloat) * 3);
	return TRUE;
}

/* the foes' scale: health and damage by the player's level and the party */
static void
scale_enemy(
	LfBigContent *self,
	LfEnemy      *enemy,
	gdouble       health_factor,
	gdouble       damage_factor
){
	LfGroupScale scale;
	LfEntity *entity;
	gdouble health;
	gdouble damage;
	gint value;

	entity = LF_ENTITY(enemy);
	lf_group_scale_compute(lf_big_content_get_party_size(self), bc_player_level(self), &scale);
	health = scale.health * health_factor;
	damage = scale.damage * damage_factor;
	value = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * health), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, value);
	lf_entity_set_health(entity, value);
	lf_enemy_set_rank(enemy, lf_enemy_get_rank(enemy), lf_enemy_get_affixes(enemy),
	                  (gfloat)((gdouble)lf_enemy_get_damage_scale(enemy) * damage));
	lf_enemy_set_hostile(enemy, TRUE);
}

/* the wing's keeper at the keep, once */
static void
raise_keeper(
	LfBigContent       *self,
	const LfSuperWing  *wing,
	gint                keep_x,
	gint                keep_z
){
	LfEntityManager *entities;
	LfEnemy *keeper;
	LfFoes *foes;
	LfWorld *world;
	gfloat feet[3];

	world = world_of(self);
	entities = self->session != NULL ? lf_session_get_entities(self->session) : NULL;
	if (world == NULL || entities == NULL || !find_keeper_spot(world, keep_x, keep_z, feet))
		return;
	self->spawning_keeper = TRUE;
	keeper = lf_entity_manager_spawn_enemy(entities, wing->keeper_mobile, feet, NULL);
	self->spawning_keeper = FALSE;
	if (keeper == NULL)
		return;
	self->run->keeper = lf_entity_get_load_id(LF_ENTITY(keeper));
	foes = lf_foes_get_for_session(self->session);
	if (foes != NULL)
		lf_foes_promote(foes, keeper, LF_FOE_RANK_CHAMPION,
		                (1u << LF_FOE_AFFIX_SHIELDING) | (1u << LF_FOE_AFFIX_FIRE_AURA));
	scale_enemy(self, keeper, wing->keeper_health, wing->keeper_damage);
	lf_entity_set_name(LF_ENTITY(keeper), wing->keeper_name);
	if (bc_player(self) != NULL && lf_enemy_get_ai(keeper) != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(keeper), bc_player(self));
}

/* ------------------------------------------------------------------ */
/* Entering                                                           */

gboolean
lf_big_content_enter_super(
	LfBigContent  *self,
	const gchar   *id,
	guint          wing,
	GError       **error
){
	g_autoptr(LfCustomDungeon) plane = NULL;
	g_autofree gchar *line = NULL;
	g_autofree gchar *key = NULL;
	const LfSuperDungeonDef *def;
	const LfSuperWing *wing_def;
	LfLocation *location;
	LfWorld *world;
	LfSpace space;
	guint region;
	guint index;
	gint keep_x;
	gint keep_z;
	gboolean created;
	gboolean ok;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	if (!lf_big_content_is_enabled(self) || !bc_option_bool(self, "bigcontent-super-dungeons")) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED,
		            "super dungeons are off (bigcontent.enabled, bigcontent.super-dungeons)");
		return FALSE;
	}
	def = lf_content_catalogue_find_super_dungeon(self->catalogue, id);
	if (def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no super dungeon \"%s\"", id != NULL ? id : "");
		return FALSE;
	}
	if (wing >= def->wings->len) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "%s has no wing %u (it has %u)", def->name, wing,
		            def->wings->len);
		return FALSE;
	}
	if (bc_player_level(self) < def->min_level) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s admits level %d and above", def->name,
		            def->min_level);
		return FALSE;
	}
	world = world_of(self);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world to enter a dungeon from");
		return FALSE;
	}

	/* from where: the street near the entrance, or a wing of this run */
	space = lf_world_get_space(world);
	if (space == LF_SPACE_EXTERIOR) {
		gint x;
		gint y;

		if (!bc_option_bool(self, "bigcontent-anywhere") &&
		    lf_world_get_map_pixel(world, &x, &y) &&
		    (ABS(x - def->map_x) > LF_BIG_CONTENT_ENTRY_PIXELS || ABS(y - def->map_y) > LF_BIG_CONTENT_ENTRY_PIXELS)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "%s is entered near map pixel %d, %d (you are at %d, %d)",
			            def->name, def->map_x, def->map_y, x, y);
			return FALSE;
		}
	} else if (!(self->run != NULL && g_strcmp0(self->run->id, def->id) == 0 && current_wing(self, self->run) >= 0)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "a super dungeon is entered from the street or from its previous wing");
		return FALSE;
	}

	/* the run: this one, or a new one when none is under way or the last was finished */
	created = FALSE;
	if (self->run != NULL && g_strcmp0(self->run->id, def->id) != 0 && !self->run->rewarded) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the run of \"%s\" is under way: abandon it first",
		            self->run->id);
		return FALSE;
	}
	if (self->run != NULL && (g_strcmp0(self->run->id, def->id) != 0 || (self->run->rewarded && wing == 0))) {
		/* a finished run, or another dungeon's, makes room for the new one */
		if (!in_any_wing(self))
			bc_super_reset(self);
		else {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "leave the wing you are in first");
			return FALSE;
		}
	}
	if (self->run == NULL) {
		key = g_strdup_printf("super:%s", def->id);
		self->run = g_new0(BcSuperRun, 1);
		self->run->id = g_strdup(def->id);
		self->run->serial = self->next_run_serial++;
		self->run->seed = bc_seed(self, self->run->serial, g_str_hash(def->id));
		self->run->wing = -1;
		self->run->locked = lf_content_ledger_is_locked(self->ledger, key, bc_now(self));
		created = TRUE;
	}
	for (index = 0; index < wing; index++) {
		if ((self->run->cleared & (1u << index)) == 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "the wing \"%s\" must be cleared first",
			            ((const LfSuperWing *)g_ptr_array_index(def->wings, index))->name);
			abort_new_run(self, created);
			return FALSE;
		}
	}

	/* the location the dungeon belongs to: the one at its pixel, else where the player is */
	location = NULL;
	if (lf_world_get_maps(world) != NULL &&
	    lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(world), def->map_x, def->map_y, &region, &index,
	                                            NULL))
		location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, NULL);
	if (location == NULL)
		location = lf_world_get_location(world);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no location for %s at map pixel %d, %d", def->name,
		            def->map_x, def->map_y);
		abort_new_run(self, created);
		return FALSE;
	}

	wing_def = (const LfSuperWing *)g_ptr_array_index(def->wings, wing);
	plane = make_wing(self, self->run, wing_def, (gint)wing, &keep_x, &keep_z, error);
	if (plane == NULL) {
		abort_new_run(self, created);
		return FALSE;
	}
	/* a wing already cleared again is entered as a plain walk: no second keeper */
	self->busy = TRUE;
	ok = lf_world_enter_custom_dungeon(world, location, plane, error);
	self->busy = FALSE;
	if (!ok) {
		abort_new_run(self, created);
		return FALSE;
	}
	self->run->wing = (gint)wing;
	self->run->keeper = 0;
	self->run->keeper_slain = (self->run->cleared & (1u << wing)) != 0;
	if (!self->run->keeper_slain)
		raise_keeper(self, wing_def, keep_x, keep_z);
	line = g_strdup_printf(LF_TR("You enter %s: %s."), def->name, wing_def->name);
	bc_announce(self, line);
	bc_emit_event(self, "wing-entered", def->id, (gint)wing);
	return TRUE;
}

const gchar *
lf_big_content_get_super_run(
	LfBigContent *self,
	guint        *out_wings_cleared,
	gint         *out_wing
){
	guint count;
	guint bits;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), NULL);

	if (out_wings_cleared != NULL) {
		count = 0;
		for (bits = self->run != NULL ? self->run->cleared : 0; bits != 0; bits >>= 1)
			count += bits & 1u;
		*out_wings_cleared = count;
	}
	if (out_wing != NULL)
		*out_wing = self->run != NULL ? self->run->wing : -1;
	return self->run != NULL ? self->run->id : NULL;
}

guint64
lf_big_content_get_keeper(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), 0);
	return self->run != NULL ? self->run->keeper : 0;
}

gboolean
lf_big_content_abandon_super(LfBigContent *self)
{
	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);

	if (self->run == NULL)
		return FALSE;
	bc_super_reset(self);
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The wing's foes                                                    */

void
bc_super_on_spawned(
	LfBigContent *self,
	LfEnemy      *enemy
){
	/* the wing's own foes: the world's custom dungeon carries this run's tag (the
	 * foes may stand before enter_super() has noted the wing it entered) */
	if (self->spawning_keeper || self->run == NULL || current_wing(self, self->run) < 0)
		return;
	scale_enemy(self, enemy, 1.0, 1.0);
}

static void
wing_cleared(
	LfBigContent            *self,
	const LfSuperDungeonDef *def
){
	g_autofree gchar *line = NULL;
	g_autofree gchar *key = NULL;
	const LfSuperWing *wing;
	gint wing_index;

	wing_index = self->run->wing;
	wing = (const LfSuperWing *)g_ptr_array_index(def->wings, (guint)wing_index);
	self->run->cleared |= 1u << wing_index;
	self->run->keeper_slain = TRUE;
	line = g_strdup_printf(LF_TR("%s falls: the %s is cleared."), wing->keeper_name, wing->name);
	bc_announce(self, line);
	bc_emit_event(self, "wing-cleared", def->id, wing_index);
	lf_big_content_add_points(self, def->wing_points, wing->name);

	/* the last keeper: the full clear */
	if (self->run->cleared == (1u << def->wings->len) - 1u && !self->run->rewarded) {
		self->run->rewarded = TRUE;
		key = g_strdup_printf("super:%s", def->id);
		if (self->run->locked) {
			g_free(line);
			line = g_strdup_printf(LF_TR("%s is cleared, but you have run it this week: no reward."), def->name);
			bc_announce(self, line);
		} else {
			gint level;

			level = MAX(def->min_level, bc_player_level(self));
			lf_big_content_give_reward(self, &def->reward, level, lf_big_content_get_party_size(self), key,
			                           bc_seed(self, self->run->seed, 0xc1ea4ULL), NULL);
			if (def->lockout_hours > 0)
				lf_content_ledger_set_lockout(self->ledger, key, bc_now(self) + (guint64)def->lockout_hours * BC_HOUR);
		}
		bc_emit_event(self, "super-completed", def->id, self->run->locked ? 0 : 1);
	}
}

void
bc_super_on_died(
	LfBigContent *self,
	guint64       load_id
){
	const LfSuperDungeonDef *def;

	if (self->run == NULL || self->run->wing < 0 || current_wing(self, self->run) != self->run->wing)
		return;
	def = lf_content_catalogue_find_super_dungeon(self->catalogue, self->run->id);
	if (def == NULL)
		return;
	self->run->slain++;
	if (load_id != 0 && load_id == self->run->keeper && !self->run->keeper_slain)
		wing_cleared(self, def);
}

void
bc_super_update(
	LfBigContent *self,
	gdouble       delta
){
	const LfSuperDungeonDef *def;
	LfCustomDungeon *custom;
	gint inside;

	(void)delta;
	if (self->run == NULL || self->busy)
		return;
	inside = current_wing(self, self->run);

	/* the player left (by the exit, a journey or a load elsewhere) */
	if (inside < 0) {
		if (self->run->wing >= 0) {
			self->run->wing = -1;
			self->run->keeper = 0;
		}
		return;
	}

	/* a wing entered through a load: the keeper the save knew, else raise it */
	self->run->wing = inside;
	def = lf_content_catalogue_find_super_dungeon(self->catalogue, self->run->id);
	custom = lf_world_get_custom_dungeon(world_of(self));
	if (def != NULL && custom != NULL && self->run->keeper == 0 && !self->run->keeper_slain &&
	    (guint)inside < def->wings->len && (self->run->cleared & (1u << inside)) == 0) {
		g_autoptr(LfCustomDungeon) plane = NULL;
		gint keep_x;
		gint keep_z;

		plane = make_wing(self, self->run, (const LfSuperWing *)g_ptr_array_index(def->wings, (guint)inside), inside,
		                  &keep_x, &keep_z, NULL);
		if (plane != NULL)
			raise_keeper(self, (const LfSuperWing *)g_ptr_array_index(def->wings, (guint)inside), keep_x, keep_z);
	}
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */

GVariant *
bc_super_save(LfBigContent *self)
{
	GVariantDict dict;

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert(&dict, "active", "b", self->run != NULL);
	if (self->run != NULL) {
		g_variant_dict_insert(&dict, "id", "s", self->run->id);
		g_variant_dict_insert(&dict, "serial", "u", (guint32)self->run->serial);
		g_variant_dict_insert(&dict, "seed", "t", self->run->seed);
		g_variant_dict_insert(&dict, "cleared", "u", (guint32)self->run->cleared);
		g_variant_dict_insert(&dict, "wing", "i", (gint32)self->run->wing);
		g_variant_dict_insert(&dict, "keeper", "t", self->run->keeper);
		g_variant_dict_insert(&dict, "keeper-slain", "b", self->run->keeper_slain);
		g_variant_dict_insert(&dict, "locked", "b", self->run->locked);
		g_variant_dict_insert(&dict, "rewarded", "b", self->run->rewarded);
		g_variant_dict_insert(&dict, "slain", "u", (guint32)self->run->slain);
	}
	return g_variant_dict_end(&dict);
}

gboolean
bc_super_restore(
	LfBigContent  *self,
	GVariant      *value,
	BcSuperRun   **out_run,
	GError       **error
){
	BcSuperRun *run;
	const LfSuperDungeonDef *def;
	GVariantDict dict;
	const gchar *id;
	guint32 serial;
	guint32 cleared;
	guint32 slain;
	gint32 wing;
	guint64 seed;
	guint64 keeper;
	gboolean active;
	gboolean keeper_slain;
	gboolean locked;
	gboolean rewarded;
	gboolean ok;

	*out_run = NULL;
	g_variant_dict_init(&dict, value);
	if (!g_variant_dict_lookup(&dict, "active", "b", &active)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the super dungeon part has no \"active\"");
		return FALSE;
	}
	if (!active) {
		g_variant_dict_clear(&dict);
		return TRUE;
	}
	ok = g_variant_dict_lookup(&dict, "id", "&s", &id) && g_variant_dict_lookup(&dict, "serial", "u", &serial) &&
	     g_variant_dict_lookup(&dict, "seed", "t", &seed) && g_variant_dict_lookup(&dict, "cleared", "u", &cleared) &&
	     g_variant_dict_lookup(&dict, "wing", "i", &wing) && g_variant_dict_lookup(&dict, "keeper", "t", &keeper) &&
	     g_variant_dict_lookup(&dict, "keeper-slain", "b", &keeper_slain) &&
	     g_variant_dict_lookup(&dict, "locked", "b", &locked) &&
	     g_variant_dict_lookup(&dict, "rewarded", "b", &rewarded) && g_variant_dict_lookup(&dict, "slain", "u", &slain);
	def = ok ? lf_content_catalogue_find_super_dungeon(self->catalogue, id) : NULL;
	/* the run must name a dungeon the catalogue has and wings it has */
	if (!ok || def == NULL || serial == 0 || cleared >= (1u << def->wings->len) || wing < -1 ||
	    wing >= (gint32)def->wings->len || (wing >= 0 && keeper_slain && (cleared & (1u << wing)) == 0)) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "big content: the super dungeon run is not valid");
		return FALSE;
	}
	g_variant_dict_clear(&dict);
	run = g_new0(BcSuperRun, 1);
	run->id = g_strdup(id);
	run->serial = serial;
	run->seed = seed;
	run->cleared = cleared;
	run->wing = wing;
	run->keeper = keeper;
	run->keeper_slain = keeper_slain;
	run->locked = locked;
	run->rewarded = rewarded;
	run->slain = slain;
	*out_run = run;
	return TRUE;
}

/* ------------------------------------------------------------------ */
/* The realm's wings                                                  */

gboolean
lf_big_content_enter_realm_wing(
	LfBigContent  *self,
	const gchar   *kind,
	const gchar   *def_id,
	guint          wing,
	const gchar   *tag,
	guint32        seed,
	gint           map_x,
	gint           map_y,
	gint           level,
	GError       **error
){
	g_autoptr(LfCustomDungeon) plane = NULL;
	const LfSuperWing *wing_def;
	LfSuperWing *made;
	LfLocation *location;
	LfWorld *world;
	guint region;
	guint index;
	gboolean ok;

	g_return_val_if_fail(LF_IS_BIG_CONTENT(self), FALSE);
	g_return_val_if_fail(kind != NULL && def_id != NULL && tag != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	world = world_of(self);
	if (world == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no world to enter a dungeon from");
		return FALSE;
	}
	/* the wing as the realm's catalogue has it (ours is the same data) */
	made = NULL;
	wing_def = NULL;
	if (g_strcmp0(kind, "elite") == 0) {
		const LfEliteGateDef *grade;

		grade = lf_content_catalogue_find_elite_gate(self->catalogue, def_id);
		if (grade != NULL)
			made = lf_elite_gate_make_wing(grade, level);
		wing_def = made;
	} else {
		const LfSuperDungeonDef *def;

		def = lf_content_catalogue_find_super_dungeon(self->catalogue, def_id);
		if (def != NULL && wing < def->wings->len)
			wing_def = (const LfSuperWing *)g_ptr_array_index(def->wings, wing);
	}
	if (wing_def == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "the realm named %s \"%s\" wing %u, which this game does not know",
		            kind, def_id, wing);
		return FALSE;
	}
	plane = lf_super_wing_make(world, wing_def, tag, seed, NULL, NULL, error);
	lf_super_wing_free(made);
	if (plane == NULL)
		return FALSE;

	/* the location at the pixel the realm named, else where the player is */
	location = NULL;
	if (lf_world_get_maps(world) != NULL &&
	    lf_maps_file_find_location_at_map_pixel(lf_world_get_maps(world), map_x, map_y, &region, &index, NULL))
		location = lf_maps_file_get_location(lf_world_get_maps(world), region, index, NULL);
	if (location == NULL)
		location = lf_world_get_location(world);
	if (location == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "no location at map pixel %d, %d", map_x, map_y);
		return FALSE;
	}
	self->busy = TRUE;
	ok = lf_world_enter_custom_dungeon(world, location, plane, error);
	self->busy = FALSE;
	return ok;
}
