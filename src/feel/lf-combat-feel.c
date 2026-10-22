/*
 * lf-combat-feel.c - combat feel: respawn, arrows, hands, hits, wallet, supplies
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.5.  The rules behind the death.*, arrows.*, combat.*,
 * wallet.* and supply.* options (docs/combat/feel.org), all re-derived
 * from what the Daggerfall Online and Daggerfall Unity community
 * features do (no code copied):
 *
 * - the respawn point follows the space changes (a dungeon's arrival,
 *   a temple's arrival, a town's map pixel) and a respawn takes the
 *   death.* penalties through LF_HOOK_PLAYER_RESPAWN;
 * - the player's arrows land through lf_combat_feel_land_arrow()
 *   (LfMelee), recovered by seeded draws, a miss stuck in the world as a
 *   pile of the loot system (so the space's loot saves it);
 * - a hit seen on LF_HOOK_DAMAGE (last, after every transform) flashes
 *   the foe's billboard and bursts a spray of its blood index's
 *   particles (LrgParticleSystem, drawn with LrgParticleBillboardRenderer);
 * - the post-update tick keeps the purse under the wallet's capacity,
 *   runs the penalty's and the cooldown's clocks and ages the sprays;
 * - bandages, healing potions and repair kits used from the inventory,
 *   the action bars or the quick-heal key share one cooldown.
 *
 * Saved: section "combat" version 1 (lf_combat_feel_save_state()).
 */

#include "librefall.h"
#include "combat/lf-casting-private.h"
#include "items/lf-items-private.h"
#include "feel/lf-arrow-sprite-private.h"
#include "save/lf-save-migrations-private.h"

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define FEEL_DATA_KEY       "lf-combat-feel"

/* the hits are seen after every damage transform */
#define DAMAGE_PRIORITY     (100000)

/* the template numbers of the wood fletching takes (DFU ItemEnums) */
#define TEMPLATE_STAFF      (115)
#define GROUP_INDEX_TORCH   (0)
#define GROUP_INDEX_BANDAGE (2)
#define GROUP_INDEX_OIL     (3)

/* the sprays: particles per hit, their life and capacity */
#define SPRAY_COUNT         (28)
#define SPRAY_CAPACITY      (512)
#define SPRAY_LIFE          (0.7f)
#define SPRAY_MAX_STEP      (0.1f)

/* the flash's colour */
static const gfloat flash_rgb[3] = { 1.0f, 0.35f, 0.3f };

G_DEFINE_ENUM_TYPE(LfDeathMode, lf_death_mode,
	G_DEFINE_ENUM_VALUE(LF_DEATH_MODE_CLASSIC, "classic"),
	G_DEFINE_ENUM_VALUE(LF_DEATH_MODE_RESPAWN, "respawn"),
	G_DEFINE_ENUM_VALUE(LF_DEATH_MODE_SPIRIT, "spirit"))

G_DEFINE_ENUM_TYPE(LfRespawnKind, lf_respawn_kind,
	G_DEFINE_ENUM_VALUE(LF_RESPAWN_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_RESPAWN_KIND_TOWN, "town"),
	G_DEFINE_ENUM_VALUE(LF_RESPAWN_KIND_TEMPLE, "temple"),
	G_DEFINE_ENUM_VALUE(LF_RESPAWN_KIND_DUNGEON, "dungeon"))

G_DEFINE_ENUM_TYPE(LfImpactKind, lf_impact_kind,
	G_DEFINE_ENUM_VALUE(LF_IMPACT_KIND_BLOOD, "blood"),
	G_DEFINE_ENUM_VALUE(LF_IMPACT_KIND_DUST, "dust"),
	G_DEFINE_ENUM_VALUE(LF_IMPACT_KIND_SPARKS, "sparks"),
	G_DEFINE_ENUM_VALUE(LF_IMPACT_KIND_FLAME, "flame"),
	G_DEFINE_ENUM_VALUE(LF_IMPACT_KIND_WARD, "ward"))

G_DEFINE_ENUM_TYPE(LfSupplyKind, lf_supply_kind,
	G_DEFINE_ENUM_VALUE(LF_SUPPLY_KIND_NONE, "none"),
	G_DEFINE_ENUM_VALUE(LF_SUPPLY_KIND_BANDAGE, "bandage"),
	G_DEFINE_ENUM_VALUE(LF_SUPPLY_KIND_HEALING_POTION, "healing-potion"),
	G_DEFINE_ENUM_VALUE(LF_SUPPLY_KIND_REPAIR_KIT, "repair-kit"))

#define N_IMPACTS (5)

enum {
	HOOK_SPACE,
	HOOK_LOCATION,
	HOOK_DAMAGE,
	HOOK_POST_UPDATE,
	HOOK_MAGIC_ROUND,
	HOOK_NEW_GAME,
	HOOK_LOAD,
	N_HOOKS
};

enum {
	SIGNAL_RESPAWNED,
	SIGNAL_IMPACT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* an arrow in a living foe: where it sits relative to the foe's feet */
typedef struct {
	guint64 load_id;
	gfloat  offset[3];
} FoeArrow;

#define FOE_ARROWS_PER_FOE (4)
#define FOE_ARROWS_MAX     (32)
#define FOE_ARROW_WIDTH    (0.45f)
#define FOE_ARROW_HEIGHT   (0.22f)

static void note_foe_arrow(LfCombatFeel *self, LfEntity *target, const gfloat *point);
static void draw_foe_arrows(LfCombatFeel *self, const gfloat *eye);

struct _LfCombatFeel {
	GObject            parent_instance;

	LfSession         *session;          /* weak */
	LfHookBus         *hooks;            /* owned, nullable */
	guint              hook_ids[N_HOOKS];

	/* respawn */
	LfRespawnPoint     point;
	gdouble            debuff_left;      /* seconds */
	gint               debuff_attributes;
	gint               debuff_applied;   /* merged into the direct mods this round */

	/* the healing supply */
	gdouble            cooldown_left;
	gdouble            cooldown_duration;

	/* load bookkeeping: whether the last load had the section */
	gboolean           section_seen;

	/* G9: arrows sticking in living foes, drawn with our own sprite */
	GArray            *foe_arrows;       /* FoeArrow */
	LrgBillboardBatch *arrow_batch;      /* made on first draw */

	/* the sprays (CPU particles; the renderer is GPU, made on first draw) */
	LrgParticleSystem *sprays[N_IMPACTS];
	GrlCamera3D       *camera;
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	LrgParticleBillboardRenderer *renderer;
#endif
};

G_DEFINE_FINAL_TYPE(LfCombatFeel, lf_combat_feel, G_TYPE_OBJECT)

static void
lf_combat_feel_dispose(GObject *object)
{
	LfCombatFeel *self;
	guint i;

	self = LF_COMBAT_FEEL(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
	for (i = 0; i < N_IMPACTS; i++)
		g_clear_object(&self->sprays[i]);
	g_clear_object(&self->camera);
	g_clear_object(&self->arrow_batch);
	g_clear_pointer(&self->foe_arrows, g_array_unref);
#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	g_clear_object(&self->renderer);
#endif
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_combat_feel_parent_class)->dispose(object);
}

static void
lf_combat_feel_class_init(LfCombatFeelClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_combat_feel_dispose;

	/**
	 * LfCombatFeel::respawned:
	 * @self: the combat feel
	 * @gold_lost: the gold the respawn took
	 *
	 * The dead player came back (lf_combat_feel_respawn()).
	 */
	signals[SIGNAL_RESPAWNED] = g_signal_new("respawned", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                         0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
	/**
	 * LfCombatFeel::impact:
	 * @self: the combat feel
	 * @kind: the #LfImpactKind thrown
	 * @point: (type gpointer) (nullable): the burst's centre, three floats
	 *   (valid during the emission only)
	 * @direction: (type gpointer) (nullable): the level direction away
	 *   from the attacker, three floats, or %NULL when the spray has none
	 *
	 * A spray burst (lf_combat_feel_spray()).  The blood decals follow it
	 * (lf_decals_attach()).
	 */
	signals[SIGNAL_IMPACT] = g_signal_new("impact", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0,
	                                      NULL, NULL, NULL, G_TYPE_NONE, 3, LF_TYPE_IMPACT_KIND,
	                                      G_TYPE_POINTER, G_TYPE_POINTER);
}

static void
lf_combat_feel_init(LfCombatFeel *self)
{
	self->point.kind = LF_RESPAWN_KIND_NONE;
}

/* =========================================================================
 * Options and helpers
 * ========================================================================= */

static LfConfig *
config_of(LfCombatFeel *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfCombatFeel *self,
	const gchar  *key
){
	gboolean value;

	value = FALSE;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static gint
option_int(
	LfCombatFeel *self,
	const gchar  *key,
	gint          fallback
){
	gint value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static LfEntity *
player_of(LfCombatFeel *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static void
post(
	LfCombatFeel *self,
	const gchar  *text
){
	if (self->session != NULL)
		lf_session_post_message(self->session, text);
}

/* a draw of 1 .. 100 against @percent, from the session's seeded source */
static gboolean
roll_percent(
	LfCombatFeel *self,
	gint          percent
){
	LfRandom *random;

	if (percent <= 0)
		return FALSE;
	if (percent >= 100)
		return TRUE;
	random = self->session != NULL ? lf_session_get_random(self->session) : NULL;
	if (random == NULL)
		return FALSE;
	return lf_random_range(random, 1, 101) <= percent;
}

/* one less of a stack; the last one leaves @items */
static void
use_one(
	LfItemCollection *items,
	LfItem           *item
){
	if (lf_item_get_stack_count(item) > 1)
		lf_item_set_stack_count(item, lf_item_get_stack_count(item) - 1);
	else if (items != NULL)
		lf_item_collection_remove(items, item);
}

/* worn or wielded by @player */
static gboolean
is_equipped(
	LfEntity *player,
	LfItem   *item
){
	LfEquipTable *equipment;

	equipment = lf_entity_get_equipment(player);
	return equipment != NULL && lf_equip_table_get_slot(equipment, item) != LF_EQUIP_SLOT_NONE;
}

/* =========================================================================
 * Respawn point
 * ========================================================================= */

LfDeathMode
lf_combat_feel_get_death_mode(LfCombatFeel *self)
{
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), LF_DEATH_MODE_CLASSIC);

	return (LfDeathMode)option_int(self, "death-mode", LF_DEATH_MODE_CLASSIC);
}

gboolean
lf_combat_feel_get_respawn_point(
	LfCombatFeel   *self,
	LfRespawnPoint *out
){
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), FALSE);
	g_return_val_if_fail(out != NULL, FALSE);

	*out = self->point;
	return self->point.kind != LF_RESPAWN_KIND_NONE;
}

void
lf_combat_feel_set_respawn_point(
	LfCombatFeel         *self,
	const LfRespawnPoint *point
){
	g_return_if_fail(LF_IS_COMBAT_FEEL(self));
	g_return_if_fail(point == NULL || ((gint)point->kind >= (gint)LF_RESPAWN_KIND_NONE &&
	                                   (gint)point->kind <= (gint)LF_RESPAWN_KIND_DUNGEON));

	memset(&self->point, 0, sizeof(self->point));
	if (point != NULL)
		self->point = *point;
}

gboolean
lf_combat_feel_note_space(LfCombatFeel *self)
{
	LfRespawnPoint point;
	LfArrivalPoint arrival;
	LfBuildingKey key;
	LfWorld *world;
	gint building_type;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), FALSE);

	world = self->session != NULL ? lf_session_get_world(self->session) : NULL;
	if (world == NULL)
		return FALSE;
	memset(&point, 0, sizeof(point));
	lf_world_get_map_pixel(world, &point.map_x, &point.map_y);

	switch (lf_world_get_space(world)) {
	case LF_SPACE_DUNGEON:
		/* where the player came in (or the start marker of a new game) */
		if (!lf_world_get_arrival(world, &arrival))
			return FALSE;
		point.kind = LF_RESPAWN_KIND_DUNGEON;
		memcpy(point.feet, arrival.position, sizeof(point.feet));
		point.yaw = arrival.yaw;
		break;
	case LF_SPACE_INTERIOR:
		building_type = -1;
		if (!lf_world_get_interior(world, &key, &building_type) ||
		    building_type != (gint)LF_BUILDING_TYPE_TEMPLE || !lf_world_get_arrival(world, &arrival))
			return FALSE;
		point.kind = LF_RESPAWN_KIND_TEMPLE;
		point.block_x = (gint)key.block_x;
		point.block_y = (gint)key.block_y;
		point.record = (gint)key.record;
		memcpy(point.feet, arrival.position, sizeof(point.feet));
		point.yaw = arrival.yaw;
		break;
	case LF_SPACE_EXTERIOR:
		/* a town; its own temple stays the better point */
		if (lf_world_get_location(world) == NULL)
			return FALSE;
		if (self->point.kind == LF_RESPAWN_KIND_TEMPLE && self->point.map_x == point.map_x &&
		    self->point.map_y == point.map_y)
			return FALSE;
		point.kind = LF_RESPAWN_KIND_TOWN;
		/*
		 * G1 (U11.5): where the player came into the town, in its map
		 * pixel's fixed frame (the floating origin moves; the frame does
		 * not), so the point survives a save and the overworld's restart.
		 */
		if (lf_world_get_overworld(world) != NULL && lf_session_get_player(self->session) != NULL) {
			gfloat frame[3];
			gfloat feet[3];

			lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), point.map_x, point.map_y, frame);
			lf_session_get_player_position(self->session, feet);
			point.feet[0] = feet[0] - frame[0];
			point.feet[1] = feet[1] - frame[1];
			point.feet[2] = feet[2] - frame[2];
			lf_session_get_player_look(self->session, &point.yaw, NULL);
		}
		break;
	case LF_SPACE_NONE:
	default:
		return FALSE;
	}
	if (memcmp(&point, &self->point, sizeof(point)) == 0)
		return FALSE;
	self->point = point;
	return TRUE;
}

/* =========================================================================
 * Respawn
 * ========================================================================= */

gint
lf_combat_feel_gold_loss(
	gint gold,
	gint percent
){
	gint64 loss;

	if (gold <= 0 || percent <= 0)
		return 0;
	loss = (gint64)gold * (gint64)MIN(percent, 100) / 100;
	return (gint)MIN(loss, (gint64)gold);
}

gint
lf_combat_feel_condition_loss(
	gint max_condition,
	gint percent
){
	gint loss;

	if (max_condition <= 0 || percent <= 0)
		return 0;
	loss = (gint)((gint64)max_condition * (gint64)MIN(percent, 100) / 100);
	return MAX(loss, 1);
}

/* the space key the point stands in (lf_world_get_space_key()'s names) */
static gchar *
point_space_key(const LfRespawnPoint *point)
{
	switch (point->kind) {
	case LF_RESPAWN_KIND_DUNGEON:
		return g_strdup_printf("dungeon:%d,%d", point->map_x, point->map_y);
	case LF_RESPAWN_KIND_TEMPLE:
		return g_strdup_printf("interior:%d,%d:%d,%d:%d", point->map_x, point->map_y, point->block_x,
		                       point->block_y, point->record);
	case LF_RESPAWN_KIND_TOWN:
	case LF_RESPAWN_KIND_NONE:
	default:
		return g_strdup("exterior");
	}
}

/* the player at @feet facing @yaw in the active space */
static void
stand_at(
	LfCombatFeel *self,
	const gfloat *feet,
	gfloat        yaw
){
	gfloat pitch;

	lf_session_teleport_player(self->session, feet);
	pitch = 0.0f;
	lf_session_get_player_look(self->session, NULL, &pitch);
	lf_session_set_player_look(self->session, yaw, pitch);
}

/* the player at the arrival of the space the world just entered */
static void
stand_at_arrival(LfCombatFeel *self)
{
	LfArrivalPoint arrival;

	if (lf_world_get_arrival(lf_session_get_world(self->session), &arrival))
		stand_at(self, arrival.position, arrival.yaw);
}

/*
 * place_at_point:
 * Takes the player to the respawn point: the same space is a teleport;
 * another is entered as fast travel does (the exterior of the point's
 * map pixel, then in through the temple's or the dungeon's door).
 * Without a point the player stands at the arrival of the space it died
 * in (a dungeon's entrance, a building's door).
 */
static gboolean
place_at_point(
	LfCombatFeel  *self,
	GError       **error
){
	g_autofree gchar *now = NULL;
	g_autofree gchar *there = NULL;
	LfRespawnPoint point;
	LfLocation *location;
	LfWorld *world;

	world = lf_session_get_world(self->session);
	point = self->point;
	if (world == NULL)
		return TRUE;
	if (point.kind == LF_RESPAWN_KIND_NONE) {
		stand_at_arrival(self);
		return TRUE;
	}
	if (point.kind == LF_RESPAWN_KIND_TOWN) {
		if (!lf_world_teleport_map_pixel(world, point.map_x, point.map_y, LF_ARRIVAL_ORIGIN, error))
			return FALSE;
		/* G1 (U11.5): where the player came into the town; a point of an older
		 * save (no feet: all zero) stands at the pixel's arrival as before */
		if ((point.feet[0] != 0.0f || point.feet[1] != 0.0f || point.feet[2] != 0.0f) &&
		    lf_world_get_overworld(world) != NULL) {
			gfloat frame[3];
			gfloat feet[3];
			gfloat ground;

			lf_overworld_get_pixel_frame_origin(lf_world_get_overworld(world), point.map_x, point.map_y, frame);
			feet[0] = frame[0] + point.feet[0];
			feet[1] = frame[1] + point.feet[1];
			feet[2] = frame[2] + point.feet[2];
			if (lf_overworld_get_ground_height(lf_world_get_overworld(world), feet[0], feet[2], &ground) &&
			    feet[1] < ground)
				feet[1] = ground;
			stand_at(self, feet, point.yaw);
			return TRUE;
		}
		stand_at_arrival(self);
		return TRUE;
	}

	now = lf_world_get_space_key(world);
	there = point_space_key(&point);
	if (g_strcmp0(now, there) != 0) {
		/* --- the point's map pixel, then in through the door --- */
		if (!lf_world_teleport_map_pixel(world, point.map_x, point.map_y, LF_ARRIVAL_ORIGIN, error))
			return FALSE;
		location = lf_world_get_location(world);
		if (location == NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND,
			            "respawn: no location at %d,%d", point.map_x, point.map_y);
			return FALSE;
		}
		if (point.kind == LF_RESPAWN_KIND_DUNGEON) {
			if (!lf_world_enter_dungeon(world, location, FALSE, error))
				return FALSE;
		} else if (!lf_world_enter_building(world, location, (guint)point.block_x, (guint)point.block_y,
		                                    (guint)point.record, -1, error)) {
			return FALSE;
		}
	}
	stand_at(self, point.feet, point.yaw);
	return TRUE;
}

/* the penalty's attribute modifiers follow debuff_attributes */
static void
apply_debuff(LfCombatFeel *self)
{
	gint mods[LF_ATTRIBUTE_COUNT];
	LfEntity *player;
	gint want;
	guint i;

	player = player_of(self);
	if (player == NULL)
		return;
	want = self->debuff_left > 0.0 ? -self->debuff_attributes : 0;
	if (want == self->debuff_applied)
		return;
	for (i = 0; i < LF_ATTRIBUTE_COUNT; i++)
		mods[i] = want - self->debuff_applied;
	lf_effect_manager_merge_direct_stat_mods(lf_entity_get_effects(player), mods);
	self->debuff_applied = want;
}

/*
 * lf_combat_feel_wear_worn:
 * Every worn piece loses @percent of its maximum condition (at least 1
 * when @percent is above 0), worn down and never broken.  The respawn's
 * and the spirit's resurrection's durability loss.
 */
gint
lf_combat_feel_wear_worn(
	LfCombatFeel *self,
	gint          percent
){
	LfEquipTable *equipment;
	LfEntity *player;
	gint worn;
	gint slot;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);

	player = player_of(self);
	equipment = player != NULL ? lf_entity_get_equipment(player) : NULL;
	worn = 0;
	for (slot = (gint)LF_EQUIP_SLOT_AMULET0; equipment != NULL && slot <= (gint)LF_EQUIP_SLOT_FEET; slot++) {
		LfItem *piece;
		gint loss;
		gint condition;

		piece = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		/* a two-handed weapon fills one slot only; each piece once */
		if (piece == NULL || lf_equip_table_get_slot(equipment, piece) != (LfEquipSlot)slot)
			continue;
		loss = lf_combat_feel_condition_loss(lf_item_get_max_condition(piece), percent);
		condition = lf_item_get_condition(piece);
		/* worn down, never broken by the resurrection itself */
		lf_item_set_condition(piece, MAX(condition - loss, MIN(condition, 1)));
		if (loss > 0)
			worn++;
	}
	return worn;
}

/*
 * lf_combat_feel_start_debuff:
 * Starts the timed attribute penalty (the respawn's, and the spirit's
 * resurrection sickness): it follows its clock, is merged after every
 * magic round and is saved in the "combat" section.
 */
void
lf_combat_feel_start_debuff(
	LfCombatFeel *self,
	gint          seconds,
	gint          attributes
){
	g_return_if_fail(LF_IS_COMBAT_FEEL(self));

	self->debuff_left = (gdouble)CLAMP(seconds, 0, 86400);
	self->debuff_attributes = CLAMP(attributes, 0, 50);
	apply_debuff(self);
}

gboolean
lf_combat_feel_respawn(
	LfCombatFeel  *self,
	GError       **error
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *message = NULL;
	LfEntity *player;
	gint gold_pct;
	gint durability_pct;
	gint debuff_seconds;
	gint debuff_attributes;
	gint health_pct;
	gint lost;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), FALSE);

	player = player_of(self);
	if (player == NULL || !lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "The player is not dead.");
		return FALSE;
	}
	if (lf_combat_feel_get_death_mode(self) != LF_DEATH_MODE_RESPAWN) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "death.mode is classic.");
		return FALSE;
	}

	/* --- the penalties, through the hook --- */
	gold_pct = option_int(self, "death-gold-loss", 10);
	durability_pct = option_int(self, "death-durability-loss", 10);
	debuff_seconds = option_int(self, "death-debuff-seconds", 300);
	debuff_attributes = option_int(self, "death-debuff-attributes", 10);
	health_pct = option_int(self, "death-respawn-health", 50);
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_PLAYER_RESPAWN);
		lf_hook_event_set_subject(event, G_OBJECT(player));
		lf_hook_event_set_string(event, "kind", lf_enum_to_nick(LF_TYPE_RESPAWN_KIND, (gint)self->point.kind));
		lf_hook_event_set_int(event, "map-x", self->point.map_x);
		lf_hook_event_set_int(event, "map-y", self->point.map_y);
		lf_hook_event_set_int(event, "gold-loss", gold_pct);
		lf_hook_event_set_int(event, "durability-loss", durability_pct);
		lf_hook_event_set_int(event, "debuff-seconds", debuff_seconds);
		lf_hook_event_set_int(event, "debuff-attributes", debuff_attributes);
		lf_hook_event_set_int(event, "health", health_pct);
		lf_hook_event_set_boolean(event, "cancel", FALSE);
		lf_hook_bus_emit(self->hooks, event);
		if (lf_hook_event_get_boolean(event, "cancel", FALSE)) {
			g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Something keeps the dead from rising.");
			return FALSE;
		}
		gold_pct = (gint)CLAMP(lf_hook_event_get_int(event, "gold-loss", gold_pct), 0, 100);
		durability_pct = (gint)CLAMP(lf_hook_event_get_int(event, "durability-loss", durability_pct), 0, 100);
		debuff_seconds = (gint)CLAMP(lf_hook_event_get_int(event, "debuff-seconds", debuff_seconds), 0, 86400);
		debuff_attributes = (gint)CLAMP(lf_hook_event_get_int(event, "debuff-attributes", debuff_attributes),
		                                0, 50);
		health_pct = (gint)CLAMP(lf_hook_event_get_int(event, "health", health_pct), 1, 100);
	}

	/* --- where: a failure leaves the player dead where it lies --- */
	if (!place_at_point(self, error))
		return FALSE;

	/* --- the purse and the worn pieces --- */
	lost = lf_combat_feel_gold_loss(lf_entity_get_gold(player), gold_pct);
	lf_entity_set_gold(player, lf_entity_get_gold(player) - lost);
	lf_combat_feel_wear_worn(self, durability_pct);

	/* --- alive again, then the penalty --- */
	lf_session_revive_player(self->session, MAX(lf_entity_get_max_health(player) * health_pct / 100, 1));
	lf_entity_set_fatigue(player, lf_entity_get_max_fatigue(player));
	lf_combat_feel_start_debuff(self, debuff_seconds, debuff_attributes);
	lf_player_actions_notify_inventory(self->session, "respawn", NULL);

	if (lost > 0)
		message = g_strdup_printf("You come to, %d gold poorer.", lost);
	else
		message = g_strdup("You come to.");
	post(self, message);
	g_signal_emit(self, signals[SIGNAL_RESPAWNED], 0, lost);
	return TRUE;
}

gdouble
lf_combat_feel_get_debuff_remaining(
	LfCombatFeel *self,
	gint         *out_attributes
){
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0.0);

	if (out_attributes != NULL)
		*out_attributes = self->debuff_left > 0.0 ? self->debuff_attributes : 0;
	return MAX(self->debuff_left, 0.0);
}

/* =========================================================================
 * Arrows
 * ========================================================================= */

gboolean
lf_combat_feel_land_arrow(
	LfCombatFeel *self,
	LfEntity     *target,
	const gfloat *point
){
	g_autoptr(LfHookEvent) event = NULL;
	gboolean recover;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), target != NULL);
	g_return_val_if_fail(target == NULL || LF_IS_ENTITY(target), FALSE);
	g_return_val_if_fail(point != NULL, FALSE);

	/* --- classic, or the draws --- */
	if (!option_bool(self, "arrows-recovery"))
		recover = target != NULL;
	else if (target != NULL)
		recover = roll_percent(self, option_int(self, "arrows-hit-recovery", 50));
	else
		recover = roll_percent(self, option_int(self, "arrows-miss-recovery", 75));

	/* --- the mods' say --- */
	if (self->hooks != NULL) {
		event = lf_hook_event_new(LF_HOOK_ARROW_LANDED);
		lf_hook_event_set_boolean(event, "hit", target != NULL);
		lf_hook_event_set_double(event, "x", point[0]);
		lf_hook_event_set_double(event, "y", point[1]);
		lf_hook_event_set_double(event, "z", point[2]);
		if (target != NULL) {
			lf_hook_event_set_int(event, "target-load-id", (gint64)lf_entity_get_load_id(target));
			lf_hook_event_set_subject(event, G_OBJECT(target));
		}
		lf_hook_event_set_boolean(event, "recover", recover);
		lf_hook_bus_emit(self->hooks, event);
		recover = lf_hook_event_get_boolean(event, "recover", recover);
	}

	/* --- a recovered miss sticks where it struck --- */
	if (recover && target == NULL)
		return lf_combat_feel_stick_arrow(self, point) != NULL;
	/* --- a recovered hit stays in the living foe, drawn there --- */
	if (recover && target != NULL && LF_IS_ENEMY(target) && !lf_entity_is_dead(target))
		note_foe_arrow(self, target, point);
	return recover;
}

/*
 * note_foe_arrow:
 * An arrow that struck @target stays drawn in its body (four at most per
 * foe, thirty-two in all) until the foe dies, where it goes into the
 * body's pack as before.  @point is where it struck; the arrow sits there
 * relative to the foe's feet and moves with it.
 */
static void
note_foe_arrow(
	LfCombatFeel *self,
	LfEntity     *target,
	const gfloat *point
){
	FoeArrow arrow;
	gfloat feet[3];
	guint count;
	guint i;

	if (self->foe_arrows == NULL)
		self->foe_arrows = g_array_new(FALSE, FALSE, sizeof(FoeArrow));
	arrow.load_id = lf_entity_get_load_id(target);
	count = 0;
	for (i = 0; i < self->foe_arrows->len; i++)
		if (g_array_index(self->foe_arrows, FoeArrow, i).load_id == arrow.load_id)
			count++;
	if (count >= FOE_ARROWS_PER_FOE)
		return;
	if (self->foe_arrows->len >= FOE_ARROWS_MAX)
		g_array_remove_index(self->foe_arrows, 0);
	lf_entity_get_position(target, feet);
	arrow.offset[0] = point[0] - feet[0];
	arrow.offset[1] = CLAMP(point[1] - feet[1], 0.3f, 1.6f);
	arrow.offset[2] = point[2] - feet[2];
	g_array_append_val(self->foe_arrows, arrow);
}

/* the player's ordinary arrows: what a new arrow joins */
static LfItem *
make_arrows(
	LfCombatFeel *self,
	gint          count
){
	LfItemTemplateTable *templates;
	LfItem *arrows;
	LfEntity *player;

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL || count <= 0)
		return NULL;
	player = player_of(self);
	arrows = lf_item_builder_create_weapon(templates, LF_ITEM_TEMPLATE_ARROW, 0,
	                                       player != NULL ? lf_entity_get_gender(player)
	                                                      : LF_MOBILE_GENDER_MALE,
	                                       lf_session_get_random(self->session), NULL);
	if (arrows != NULL)
		lf_item_set_stack_count(arrows, count);
	return arrows;
}

/* a pile of stuck arrows of the active space within @range of @point */
static LfContainer *
find_stuck_pile(
	LfLootSystem *loot,
	const gfloat *point,
	gfloat        range
){
	guint i;

	for (i = 0; i < lf_loot_system_get_count(loot); i++) {
		LfContainer *container;
		gfloat at[3];
		gfloat dx;
		gfloat dy;
		gfloat dz;

		container = lf_loot_system_get_container(loot, i);
		if (lf_container_get_kind(container) != LF_CONTAINER_KIND_DROPPED_LOOT ||
		    g_strcmp0(lf_container_get_name(container), LF_COMBAT_FEEL_STUCK_ARROWS_NAME) != 0)
			continue;
		lf_container_get_position(container, at);
		dx = at[0] - point[0];
		dy = at[1] - point[1];
		dz = at[2] - point[2];
		if (dx * dx + dy * dy + dz * dz <= range * range)
			return container;
	}
	return NULL;
}

LfContainer *
lf_combat_feel_stick_arrow(
	LfCombatFeel *self,
	const gfloat *point
){
	g_autoptr(LfItem) arrow = NULL;
	LfLootSystem *loot;
	LfContainer *pile;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);
	g_return_val_if_fail(point != NULL, NULL);

	loot = self->session != NULL ? lf_session_get_loot(self->session) : NULL;
	arrow = make_arrows(self, 1);
	if (loot == NULL || arrow == NULL)
		return NULL;
	pile = find_stuck_pile(loot, point, LF_COMBAT_FEEL_STUCK_MERGE);
	if (pile != NULL) {
		/* the same kind of arrow merges into the pile's stack */
		lf_item_collection_add(lf_container_get_items(pile), arrow);
		return pile;
	}
	return lf_loot_system_add_pile(loot, arrow, point, LF_COMBAT_FEEL_STUCK_ARROWS_NAME);
}

gint
lf_combat_feel_fletch_yield(LfItem *item)
{
	g_return_val_if_fail(LF_IS_ITEM(item), 0);

	if (lf_item_get_group(item) == LF_ITEM_GROUP_WEAPONS && lf_item_get_template_index(item) == TEMPLATE_STAFF)
		return LF_COMBAT_FEEL_STAFF_ARROWS;
	if (lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS2 &&
	    lf_item_get_group_index(item) == GROUP_INDEX_TORCH)
		return LF_COMBAT_FEEL_TORCH_ARROWS;
	return 0;
}

gboolean
lf_combat_feel_is_feather(LfItem *item)
{
	g_autofree gchar *name = NULL;
	g_autofree gchar *folded = NULL;
	LfItemGroup group;

	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	group = lf_item_get_group(item);
	if (group < LF_ITEM_GROUP_PLANT_INGREDIENTS1 || group > LF_ITEM_GROUP_MISCELLANEOUS_INGREDIENTS1)
		return FALSE;
	name = lf_item_get_name(item);
	folded = name != NULL ? g_utf8_strdown(name, -1) : NULL;
	return folded != NULL && strstr(folded, "feather") != NULL;
}

gint
lf_combat_feel_fletch(
	LfCombatFeel  *self,
	GError       **error
){
	g_autoptr(LfItem) arrows = NULL;
	LfItemCollection *items;
	LfEntity *player;
	LfItem *wood;
	LfItem *feather;
	gint made;
	guint i;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);

	player = player_of(self);
	if (!option_bool(self, "arrows-fletching") || player == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You know nothing of fletching.");
		return 0;
	}
	items = lf_entity_get_items(player);

	/* --- the wood: a staff first, then a torch; a feather if any --- */
	wood = NULL;
	feather = NULL;
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		gint yield;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_quest_uid(item) != 0 || is_equipped(player, item) || lf_item_is_locked(item))
			continue;
		yield = lf_combat_feel_fletch_yield(item);
		if (yield > 0 && (wood == NULL || yield > lf_combat_feel_fletch_yield(wood)))
			wood = item;
		if (feather == NULL && lf_combat_feel_is_feather(item))
			feather = item;
	}
	if (wood == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You have no wood to fletch arrows from.");
		return 0;
	}
	/* --- with the professions on, arrows have one source: the fletching
	 * profession.  The wood and the feather become the bag's rough timber
	 * and feathers for the fletcher's bench (M13 gaps) --- */
	{
		LfProfessions *professions;

		professions = self->session != NULL ? lf_professions_get_for_session(self->session) : NULL;
		if (professions != NULL && lf_professions_is_enabled(professions)) {
			g_autofree gchar *message = NULL;
			gint timber;
			gint feathers;

			timber = lf_combat_feel_fletch_yield(wood) >= LF_COMBAT_FEEL_STAFF_ARROWS ? LF_COMBAT_FEEL_STAFF_TIMBER
			                                                                          : LF_COMBAT_FEEL_TORCH_TIMBER;
			feathers = feather != NULL ? LF_COMBAT_FEEL_FEATHER_BONUS : 0;
			use_one(items, wood);
			if (feather != NULL)
				use_one(items, feather);
			lf_materials_bag_add(lf_professions_get_bag(professions), "rough-timber", LF_ITEM_TIER_COMMON, timber);
			if (feathers > 0)
				lf_materials_bag_add(lf_professions_get_bag(professions), "feather", LF_ITEM_TIER_COMMON, feathers);
			message = g_strdup_printf("You cut %d rough timber%s for the fletcher's bench; the arrows are made there.",
			                          timber, feathers > 0 ? " and keep the feathers" : "");
			post(self, message);
			return timber + feathers;
		}
	}
	made = lf_combat_feel_fletch_yield(wood) + (feather != NULL ? LF_COMBAT_FEEL_FEATHER_BONUS : 0);
	arrows = make_arrows(self, made);
	if (arrows == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "There is nothing to make arrows of here.");
		return 0;
	}

	/* --- the materials go, the arrows join the quiver --- */
	use_one(items, wood);
	if (feather != NULL)
		use_one(items, feather);
	lf_item_collection_add(items, arrows);
	lf_player_actions_notify_inventory(self->session, "fletch", arrows);
	{
		g_autofree gchar *message = NULL;

		message = g_strdup_printf("You fletch %d arrows.", made);
		post(self, message);
	}
	return made;
}

/* =========================================================================
 * Hits: the flash and the sprays
 * ========================================================================= */

LfImpactKind
lf_combat_feel_impact_for_blood(gint blood_index)
{
	switch (blood_index) {
	case 1:
		return LF_IMPACT_KIND_DUST;
	case 2:
		return LF_IMPACT_KIND_SPARKS;
	case 0:
	default:
		return LF_IMPACT_KIND_BLOOD;
	}
}

/* a burst system per kind: blood falls dark red, dust drifts pale,
 * sparks fly bright and fast (additive) */
static LrgParticleSystem *
get_spray(
	LfCombatFeel *self,
	LfImpactKind  kind
){
	g_autoptr(LrgParticleEmitter) emitter = NULL;
	g_autoptr(LrgParticleForce) gravity = NULL;
	LrgParticleSystem *system;
	guint slot;

	slot = CLAMP((guint)kind, 0u, (guint)(N_IMPACTS - 1));
	if (self->sprays[slot] != NULL)
		return self->sprays[slot];
	system = lrg_particle_system_new(SPRAY_CAPACITY);
	emitter = lrg_particle_emitter_new();
	lrg_particle_emitter_set_emission_shape(emitter, LRG_EMISSION_SHAPE_CONE);
	lrg_particle_emitter_set_direction(emitter, 0.0f, 1.0f, 0.0f);
	lrg_particle_emitter_set_emission_rate(emitter, 0.0f);
	switch (kind) {
	case LF_IMPACT_KIND_SPARKS:
		lrg_particle_system_set_blend_mode(system, LRG_PARTICLE_BLEND_ADDITIVE);
		lrg_particle_emitter_set_spread_angle(emitter, (gfloat)G_PI * 0.6f);
		lrg_particle_emitter_set_initial_speed(emitter, 2.0f, 4.5f);
		lrg_particle_emitter_set_initial_lifetime(emitter, SPRAY_LIFE * 0.4f, SPRAY_LIFE * 0.7f);
		lrg_particle_emitter_set_initial_size(emitter, 0.05f, 0.09f);
		lrg_particle_emitter_set_start_color(emitter, 1.0f, 0.9f, 0.5f, 1.0f);
		lrg_particle_emitter_set_end_color(emitter, 1.0f, 0.4f, 0.1f, 0.0f);
		gravity = lrg_particle_force_gravity_new(0.0f, -9.0f, 0.0f);
		break;
	case LF_IMPACT_KIND_FLAME:
		/* embers rise slowly (a negative gravity), additive orange to red */
		lrg_particle_system_set_blend_mode(system, LRG_PARTICLE_BLEND_ADDITIVE);
		lrg_particle_emitter_set_spread_angle(emitter, (gfloat)G_PI * 0.35f);
		lrg_particle_emitter_set_initial_speed(emitter, 0.6f, 1.6f);
		lrg_particle_emitter_set_initial_lifetime(emitter, SPRAY_LIFE * 0.7f, SPRAY_LIFE * 1.1f);
		lrg_particle_emitter_set_initial_size(emitter, 0.06f, 0.13f);
		lrg_particle_emitter_set_start_color(emitter, 1.0f, 0.65f, 0.15f, 1.0f);
		lrg_particle_emitter_set_end_color(emitter, 0.8f, 0.1f, 0.0f, 0.0f);
		gravity = lrg_particle_force_gravity_new(0.0f, 1.2f, 0.0f);
		break;
	case LF_IMPACT_KIND_WARD:
		/* a shimmer that hangs, additive pale blue */
		lrg_particle_system_set_blend_mode(system, LRG_PARTICLE_BLEND_ADDITIVE);
		lrg_particle_emitter_set_spread_angle(emitter, (gfloat)G_PI * 0.9f);
		lrg_particle_emitter_set_initial_speed(emitter, 0.2f, 0.9f);
		lrg_particle_emitter_set_initial_lifetime(emitter, SPRAY_LIFE * 0.8f, SPRAY_LIFE * 1.3f);
		lrg_particle_emitter_set_initial_size(emitter, 0.05f, 0.1f);
		lrg_particle_emitter_set_start_color(emitter, 0.6f, 0.85f, 1.0f, 0.9f);
		lrg_particle_emitter_set_end_color(emitter, 0.3f, 0.5f, 1.0f, 0.0f);
		gravity = lrg_particle_force_gravity_new(0.0f, 0.0f, 0.0f);
		break;
	case LF_IMPACT_KIND_DUST:
		lrg_particle_emitter_set_spread_angle(emitter, (gfloat)G_PI * 0.5f);
		lrg_particle_emitter_set_initial_speed(emitter, 0.3f, 1.0f);
		lrg_particle_emitter_set_initial_lifetime(emitter, SPRAY_LIFE * 0.8f, SPRAY_LIFE * 1.2f);
		lrg_particle_emitter_set_initial_size(emitter, 0.09f, 0.18f);
		lrg_particle_emitter_set_start_color(emitter, 0.85f, 0.82f, 0.72f, 0.8f);
		lrg_particle_emitter_set_end_color(emitter, 0.7f, 0.68f, 0.6f, 0.0f);
		gravity = lrg_particle_force_gravity_new(0.0f, -1.0f, 0.0f);
		break;
	case LF_IMPACT_KIND_BLOOD:
	default:
		lrg_particle_emitter_set_spread_angle(emitter, (gfloat)G_PI * 0.45f);
		lrg_particle_emitter_set_initial_speed(emitter, 1.2f, 3.0f);
		lrg_particle_emitter_set_initial_lifetime(emitter, SPRAY_LIFE * 0.6f, SPRAY_LIFE);
		lrg_particle_emitter_set_initial_size(emitter, 0.07f, 0.15f);
		lrg_particle_emitter_set_start_color(emitter, 0.75f, 0.05f, 0.04f, 1.0f);
		lrg_particle_emitter_set_end_color(emitter, 0.35f, 0.0f, 0.0f, 0.0f);
		gravity = lrg_particle_force_gravity_new(0.0f, -9.8f, 0.0f);
		break;
	}
	lrg_particle_system_add_emitter(system, emitter);
	lrg_particle_system_add_force(system, gravity);
	lrg_particle_system_play(system);
	self->sprays[slot] = system;
	return system;
}

void
lf_combat_feel_spray_from(
	LfCombatFeel *self,
	LfImpactKind  kind,
	const gfloat *point,
	const gfloat *direction
){
	g_return_if_fail(LF_IS_COMBAT_FEEL(self));
	g_return_if_fail(point != NULL);

	lrg_particle_system_emit_at(get_spray(self, kind), point[0], point[1], point[2], SPRAY_COUNT);
	g_signal_emit(self, signals[SIGNAL_IMPACT], 0, (gint)kind, (gpointer)point, (gpointer)direction);
}

void
lf_combat_feel_spray(
	LfCombatFeel *self,
	LfImpactKind  kind,
	const gfloat *point
){
	lf_combat_feel_spray_from(self, kind, point, NULL);
}

guint
lf_combat_feel_get_spray_particles(
	LfCombatFeel *self,
	LfImpactKind  kind
){
	guint slot;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);

	slot = CLAMP((guint)kind, 0u, (guint)(N_IMPACTS - 1));
	return self->sprays[slot] != NULL ? lrg_particle_system_get_active_count(self->sprays[slot]) : 0;
}

void
lf_combat_feel_update_sprays(
	LfCombatFeel *self,
	gfloat        delta
){
	guint i;

	g_return_if_fail(LF_IS_COMBAT_FEEL(self));

	if (!isfinite(delta) || delta <= 0.0f)
		return;
	delta = MIN(delta, SPRAY_MAX_STEP);
	for (i = 0; i < N_IMPACTS; i++)
		if (self->sprays[i] != NULL && lrg_particle_system_get_active_count(self->sprays[i]) > 0)
			lrg_particle_system_update(self->sprays[i], delta);
}

void
lf_combat_feel_hit(
	LfCombatFeel *self,
	LfEntity     *target,
	gint          amount
){
	lf_combat_feel_hit_from(self, target, amount, NULL);
}

void
lf_combat_feel_hit_from(
	LfCombatFeel *self,
	LfEntity     *target,
	gint          amount,
	LfEntity     *attacker
){
	const LfMobileEnemy *definition;
	gfloat centre[3];
	gfloat away[3];
	gboolean has_away;

	g_return_if_fail(LF_IS_COMBAT_FEEL(self));
	g_return_if_fail(LF_IS_ENTITY(target));

	if (amount <= 0 || !LF_IS_ENEMY(target))
		return;
	if (option_bool(self, "combat-hit-flash") && lf_enemy_get_billboard(LF_ENEMY(target)) != NULL)
		lf_mobile_billboard_flash(lf_enemy_get_billboard(LF_ENEMY(target)), flash_rgb,
		                          LF_COMBAT_FEEL_FLASH_SECONDS);
	if (option_bool(self, "combat-impact-sprays")) {
		definition = lf_enemy_get_definition(LF_ENEMY(target));
		lf_casting_entity_centre(target, centre);
		/* level, away from the attacker: the decals throw the blood that way */
		has_away = FALSE;
		if (attacker != NULL && LF_IS_ENTITY(attacker) && attacker != target) {
			gfloat feet[3];

			lf_entity_get_position(attacker, feet);
			away[0] = centre[0] - feet[0];
			away[1] = 0.0f;
			away[2] = centre[2] - feet[2];
			has_away = fabsf(away[0]) + fabsf(away[2]) > 1e-4f;
		}
		lf_combat_feel_spray_from(self, lf_combat_feel_impact_for_blood(definition != NULL
		                                                                ? definition->blood_index : 0),
		                          centre, has_away ? away : NULL);
	}
}

void
lf_combat_feel_draw(
	LfCombatFeel *self,
	const gfloat *eye
){
	guint i;

	g_return_if_fail(LF_IS_COMBAT_FEEL(self));
	g_return_if_fail(eye != NULL);

	draw_foe_arrows(self, eye);

#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	for (i = 0; i < N_IMPACTS; i++) {
		if (self->sprays[i] == NULL || lrg_particle_system_get_active_count(self->sprays[i]) == 0)
			continue;
		if (self->renderer == NULL)
			self->renderer = lrg_particle_billboard_renderer_new();
		if (self->camera == NULL)
			self->camera = grl_camera3d_new();
		grl_camera3d_set_position_xyz(self->camera, eye[0], eye[1], eye[2]);
		lrg_particle_billboard_renderer_draw(self->renderer, self->sprays[i], self->camera);
	}
#else
	(void)i;
#endif
}

/*
 * draw_foe_arrows:
 * The arrows in living foes, as camera-facing sprites at their places;
 * entries of foes that died or left the space are dropped.
 */
static void
draw_foe_arrows(
	LfCombatFeel *self,
	const gfloat *eye
){
	LfEntityManager *entities;
	GrlVector3 camera;
	guint i;

	if (self->foe_arrows == NULL || self->foe_arrows->len == 0 || self->session == NULL)
		return;
	entities = lf_session_get_entities(self->session);
	if (entities == NULL)
		return;
	if (self->arrow_batch == NULL) {
		g_autoptr(GrlTexture) texture = NULL;

		texture = lf_arrow_sprite_new_texture();
		if (texture == NULL)
			return;
		self->arrow_batch = lrg_billboard_batch_new();
		lrg_billboard_batch_set_material_texture(self->arrow_batch, 0, texture);
	}
	lrg_billboard_batch_clear(self->arrow_batch);
	for (i = 0; i < self->foe_arrows->len;) {
		FoeArrow *arrow;
		LfEntity *foe;
		gfloat feet[3];
		GrlVector3 position;

		arrow = &g_array_index(self->foe_arrows, FoeArrow, i);
		foe = lf_entity_manager_find(entities, arrow->load_id);
		if (foe == NULL || lf_entity_is_dead(foe)) {
			g_array_remove_index(self->foe_arrows, i);
			continue;
		}
		lf_entity_get_position(foe, feet);
		position.x = feet[0] + arrow->offset[0];
		position.y = feet[1] + arrow->offset[1] - FOE_ARROW_HEIGHT * 0.5f;
		position.z = feet[2] + arrow->offset[2];
		lrg_billboard_batch_add(self->arrow_batch, 0, &position, FOE_ARROW_WIDTH, FOE_ARROW_HEIGHT);
		i++;
	}
	camera.x = eye[0];
	camera.y = eye[1];
	camera.z = eye[2];
	lrg_billboard_batch_draw(self->arrow_batch, &camera);
}

guint
lf_combat_feel_get_foe_arrow_count(LfCombatFeel *self)
{
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);

	return self->foe_arrows != NULL ? self->foe_arrows->len : 0;
}

void
lf_combat_feel_release_gpu(LfCombatFeel *self)
{
	g_return_if_fail(LF_IS_COMBAT_FEEL(self));

	g_clear_object(&self->arrow_batch);

#ifdef LRG_TYPE_PARTICLE_BILLBOARD_RENDERER
	if (self->renderer != NULL)
		lrg_particle_billboard_renderer_release_gpu(self->renderer);
#endif
}

/* =========================================================================
 * The wallet
 * ========================================================================= */

gint
lf_combat_feel_get_wallet_capacity(LfCombatFeel *self)
{
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), -1);

	if (!option_bool(self, "wallet-enabled"))
		return -1;
	return option_int(self, "wallet-capacity", 5000);
}

gint
lf_combat_feel_get_wallet_room(LfCombatFeel *self)
{
	LfEntity *player;
	gint capacity;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), -1);

	capacity = lf_combat_feel_get_wallet_capacity(self);
	player = player_of(self);
	if (capacity < 0)
		return -1;
	return player != NULL ? MAX(capacity - lf_entity_get_gold(player), 0) : capacity;
}

/* the region of the location the player is at, -1 without one */
static gint
current_region(LfCombatFeel *self)
{
	LfLocation *location;
	LfWorld *world;

	world = lf_session_get_world(self->session);
	location = world != NULL ? lf_world_get_location(world) : NULL;
	return location != NULL ? (gint)lf_location_get_region_index(location) : -1;
}

gint
lf_combat_feel_enforce_wallet(
	LfCombatFeel *self,
	gint         *out_banked
){
	g_autofree gchar *message = NULL;
	LfEntity *player;
	LfBank *bank;
	gint capacity;
	gint excess;
	gint region;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);

	if (out_banked != NULL)
		*out_banked = 0;
	capacity = lf_combat_feel_get_wallet_capacity(self);
	player = player_of(self);
	if (self->session != NULL && lf_session_get_loot(self->session) != NULL)
		lf_loot_system_set_gold_limit(lf_session_get_loot(self->session), capacity);
	if (capacity < 0 || player == NULL || lf_entity_get_gold(player) <= capacity ||
	    lf_session_is_player_dead(self->session))
		return 0;
	excess = lf_entity_get_gold(player) - capacity;

	/* --- to the bank of the region --- */
	region = current_region(self);
	bank = lf_session_get_economy(self->session) != NULL
	       ? lf_economy_get_bank(lf_session_get_economy(self->session)) : NULL;
	if (option_bool(self, "wallet-overflow-to-bank") && bank != NULL && region >= 0) {
		g_autoptr(GError) refused = NULL;

		if (lf_bank_transact(bank, self->session, LF_BANK_TRANSACTION_DEPOSIT_GOLD, region, excess,
		                     &refused)) {
			if (out_banked != NULL)
				*out_banked = excess;
			message = g_strdup_printf("Your purse is full: %d gold sent to the bank.", excess);
			post(self, message);
			return excess;
		}
		g_debug("wallet: no deposit: %s", refused->message);
	}

	/* --- else onto the ground --- */
	lf_entity_set_gold(player, capacity);
	if (lf_session_get_loot(self->session) != NULL && lf_session_get_item_templates(self->session) != NULL) {
		g_autoptr(LfItem) coins = NULL;
		gfloat feet[3];

		coins = lf_item_new_gold(lf_session_get_item_templates(self->session), excess);
		lf_entity_get_position(player, feet);
		if (coins != NULL)
			lf_loot_system_add_pile(lf_session_get_loot(self->session), coins, feet, "Gold");
	}
	message = g_strdup_printf("Your purse is full: %d gold left on the ground.", excess);
	post(self, message);
	return excess;
}

/* =========================================================================
 * The healing supply and repair kits
 * ========================================================================= */

/* does @item's potion recipe restore health? */
static gboolean
is_healing_potion(
	LfCombatFeel *self,
	LfItem       *item
){
	const LfPotionRecipe *recipe;
	LfEffectRegistry *registry;
	LfEntity *player;

	if (lf_item_get_potion_recipe(item) == 0 || lf_item_get_group(item) != LF_ITEM_GROUP_USELESS_ITEMS1)
		return FALSE;
	player = player_of(self);
	registry = player != NULL ? lf_effect_manager_get_registry(lf_entity_get_effects(player)) : NULL;
	recipe = registry != NULL ? lf_effect_registry_get_recipe(registry, lf_item_get_potion_recipe(item)) : NULL;
	return recipe != NULL && g_strcmp0(recipe->effect_key, LF_EFFECT_KEY_HEAL_HEALTH) == 0;
}

LfSupplyKind
lf_combat_feel_supply_kind(
	LfCombatFeel *self,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), LF_SUPPLY_KIND_NONE);
	g_return_val_if_fail(LF_IS_ITEM(item), LF_SUPPLY_KIND_NONE);

	if (lf_item_get_group(item) == LF_ITEM_GROUP_USELESS_ITEMS2) {
		if (lf_item_get_group_index(item) == GROUP_INDEX_BANDAGE)
			return LF_SUPPLY_KIND_BANDAGE;
		if (lf_item_get_group_index(item) == GROUP_INDEX_OIL)
			return LF_SUPPLY_KIND_REPAIR_KIT;
	}
	if (is_healing_potion(self, item))
		return LF_SUPPLY_KIND_HEALING_POTION;
	return LF_SUPPLY_KIND_NONE;
}

gboolean
lf_combat_feel_item_is_usable(
	LfCombatFeel *self,
	LfItem       *item
){
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), FALSE);
	g_return_val_if_fail(LF_IS_ITEM(item), FALSE);

	switch (lf_combat_feel_supply_kind(self, item)) {
	case LF_SUPPLY_KIND_BANDAGE:
		return option_bool(self, "supply-quick-heal");
	case LF_SUPPLY_KIND_REPAIR_KIT:
		return option_bool(self, "supply-repair-kits");
	case LF_SUPPLY_KIND_HEALING_POTION:
	case LF_SUPPLY_KIND_NONE:
	default:
		return FALSE;
	}
}

gint
lf_combat_feel_bandage_heal(
	gint max_health,
	gint percent,
	gint medical
){
	gint64 heal;

	if (max_health <= 0)
		return 0;
	heal = (gint64)max_health * (gint64)(MAX(percent, 0) * 10 + MAX(medical, 0)) / 1000;
	return (gint)MAX(heal, 1);
}

gint
lf_combat_feel_repair_amount(
	gint max_condition,
	gint percent
){
	gint64 amount;

	if (max_condition <= 0)
		return 0;
	amount = (gint64)max_condition * (gint64)MAX(percent, 0) / 100;
	return (gint)MAX(amount, 1);
}

gdouble
lf_combat_feel_get_cooldown(
	LfCombatFeel *self,
	gdouble      *out_duration
){
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0.0);

	if (out_duration != NULL)
		*out_duration = self->cooldown_left > 0.0 ? self->cooldown_duration : 0.0;
	return MAX(self->cooldown_left, 0.0);
}

gdouble
lf_combat_feel_get_item_cooldown(
	LfCombatFeel *self,
	LfItem       *item,
	gdouble      *out_duration
){
	LfSupplyKind kind;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0.0);
	g_return_val_if_fail(LF_IS_ITEM(item), 0.0);

	if (out_duration != NULL)
		*out_duration = 0.0;
	if (!option_bool(self, "supply-quick-heal"))
		return 0.0;
	kind = lf_combat_feel_supply_kind(self, item);
	if (kind != LF_SUPPLY_KIND_BANDAGE && kind != LF_SUPPLY_KIND_HEALING_POTION)
		return 0.0;
	return lf_combat_feel_get_cooldown(self, out_duration);
}

static void
start_cooldown(LfCombatFeel *self)
{
	self->cooldown_duration = (gdouble)option_int(self, "supply-cooldown", 20);
	self->cooldown_left = self->cooldown_duration;
}

/* refuses while the cooldown runs */
static gboolean
cooled_down(
	LfCombatFeel  *self,
	GError       **error
){
	if (self->cooldown_left <= 0.0)
		return TRUE;
	g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You must wait %d more seconds.",
	            (gint)ceil(self->cooldown_left));
	return FALSE;
}

/* one bandage on the player */
static gboolean
apply_bandage(
	LfCombatFeel  *self,
	LfItem        *bandage,
	GError       **error
){
	g_autofree gchar *message = NULL;
	LfEntity *player;
	gint before;
	gint heal;

	player = player_of(self);
	if (!cooled_down(self, error))
		return FALSE;
	if (lf_entity_get_health(player) >= lf_entity_get_max_health(player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not hurt.");
		return FALSE;
	}
	heal = lf_combat_feel_bandage_heal(lf_entity_get_max_health(player),
	                                   option_int(self, "supply-bandage-heal", 15),
	                                   lf_entity_get_skill(player, LF_SKILL_MEDICAL));
	/* G9: the Medical master's Field Surgeon */
	if (self->session != NULL && lf_mastery_get_for_session(self->session) != NULL)
		heal = heal * (100 + lf_mastery_get_perk_bonus(lf_mastery_get_for_session(self->session),
		                                               LF_SKILL_MEDICAL)) / 100;
	before = lf_entity_get_health(player);
	lf_entity_set_health(player, before + heal);
	use_one(lf_entity_get_items(player), bandage);
	lf_player_tally_skill(LF_PLAYER(player), LF_SKILL_MEDICAL, 1);
	start_cooldown(self);
	message = g_strdup_printf("The bandage restores %d health.", lf_entity_get_health(player) - before);
	post(self, message);
	return TRUE;
}

/* one healing potion, under the cooldown */
static gboolean
drink_potion(
	LfCombatFeel  *self,
	LfItem        *potion,
	GError       **error
){
	LfEntity *player;

	player = player_of(self);
	if (!cooled_down(self, error))
		return FALSE;
	if (!lf_potion_drink(lf_entity_get_effects(player), potion, lf_entity_get_items(player), error))
		return FALSE;
	start_cooldown(self);
	return TRUE;
}

/* the most worn equipped piece (lowest share of its maximum), NULL when whole */
static LfItem *
most_worn(LfEntity *player)
{
	LfEquipTable *equipment;
	LfItem *best;
	gdouble best_share;
	gint slot;

	equipment = lf_entity_get_equipment(player);
	best = NULL;
	best_share = 1.0;
	for (slot = (gint)LF_EQUIP_SLOT_AMULET0; equipment != NULL && slot <= (gint)LF_EQUIP_SLOT_FEET; slot++) {
		LfItem *piece;
		gdouble share;

		piece = lf_equip_table_get_item(equipment, (LfEquipSlot)slot);
		if (piece == NULL || lf_item_get_max_condition(piece) <= 0)
			continue;
		share = (gdouble)lf_item_get_condition(piece) / (gdouble)lf_item_get_max_condition(piece);
		if (share < best_share) {
			best = piece;
			best_share = share;
		}
	}
	return best;
}

gint
lf_combat_feel_repair(
	LfCombatFeel  *self,
	LfItem        *kit,
	LfItem        *target,
	GError       **error
){
	g_autofree gchar *name = NULL;
	g_autofree gchar *message = NULL;
	LfEntity *player;
	gint restored;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), 0);
	g_return_val_if_fail(LF_IS_ITEM(kit), 0);
	g_return_val_if_fail(target == NULL || LF_IS_ITEM(target), 0);

	player = player_of(self);
	if (!option_bool(self, "supply-repair-kits") || player == NULL ||
	    lf_combat_feel_supply_kind(self, kit) != LF_SUPPLY_KIND_REPAIR_KIT) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot repair with this.");
		return 0;
	}
	if (target == NULL)
		target = most_worn(player);
	if (target == NULL || lf_item_get_max_condition(target) <= 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "Nothing you wear needs repair.");
		return 0;
	}
	if (lf_item_get_condition(target) >= lf_item_get_max_condition(target)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "It needs no repair.");
		return 0;
	}
	restored = MIN(lf_combat_feel_repair_amount(lf_item_get_max_condition(target),
	                                            option_int(self, "supply-repair-amount", 25)),
	               lf_item_get_max_condition(target) - lf_item_get_condition(target));
	lf_item_set_condition(target, lf_item_get_condition(target) + restored);
	use_one(lf_entity_get_items(player), kit);
	lf_player_actions_notify_inventory(self->session, "repair", target);
	name = lf_item_get_name(target);
	message = g_strdup_printf("You mend the %s.", name != NULL ? name : "piece");
	post(self, message);
	return restored;
}

const gchar *
lf_combat_feel_use_item(
	LfCombatFeel  *self,
	LfItem        *item,
	gboolean      *out_handled,
	GError       **error
){
	g_autoptr(LfItem) keep = NULL;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);
	g_return_val_if_fail(LF_IS_ITEM(item), NULL);
	g_return_val_if_fail(out_handled != NULL, NULL);

	*out_handled = FALSE;
	if (player_of(self) == NULL)
		return NULL;
	keep = (LfItem *)g_object_ref(item);
	switch (lf_combat_feel_supply_kind(self, keep)) {
	case LF_SUPPLY_KIND_BANDAGE:
		if (!option_bool(self, "supply-quick-heal"))
			return NULL;
		*out_handled = TRUE;
		if (!apply_bandage(self, keep, error))
			return NULL;
		lf_player_actions_notify_inventory(self->session, "use", keep);
		return "bandage";
	case LF_SUPPLY_KIND_HEALING_POTION:
		if (!option_bool(self, "supply-quick-heal"))
			return NULL;
		*out_handled = TRUE;
		if (!drink_potion(self, keep, error))
			return NULL;
		lf_player_actions_notify_inventory(self->session, "use", keep);
		return "drink";
	case LF_SUPPLY_KIND_REPAIR_KIT:
		if (!option_bool(self, "supply-repair-kits"))
			return NULL;
		*out_handled = TRUE;
		return lf_combat_feel_repair(self, keep, NULL, error) > 0 ? "repair" : NULL;
	case LF_SUPPLY_KIND_NONE:
	default:
		return NULL;
	}
}

const gchar *
lf_combat_feel_quick_heal(
	LfCombatFeel  *self,
	GError       **error
){
	g_autoptr(LfItem) chosen = NULL;
	LfItemCollection *items;
	LfEntity *player;
	LfItem *potion;
	LfItem *bandage;
	gboolean handled;
	guint i;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);

	player = player_of(self);
	if (!option_bool(self, "supply-quick-heal") || player == NULL ||
	    lf_session_is_player_dead(self->session)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You cannot heal now.");
		return NULL;
	}
	if (!cooled_down(self, error))
		return NULL;
	if (lf_entity_get_health(player) >= lf_entity_get_max_health(player)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You are not hurt.");
		return NULL;
	}
	items = lf_entity_get_items(player);
	potion = NULL;
	bandage = NULL;
	for (i = 0; items != NULL && i < lf_item_collection_get_count(items); i++) {
		LfItem *item;
		LfSupplyKind kind;

		item = lf_item_collection_get_item(items, i);
		kind = lf_combat_feel_supply_kind(self, item);
		if (kind == LF_SUPPLY_KIND_HEALING_POTION && potion == NULL)
			potion = item;
		else if (kind == LF_SUPPLY_KIND_BANDAGE && bandage == NULL)
			bandage = item;
	}
	if (potion == NULL && bandage == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_FOUND, "You have nothing to heal with.");
		return NULL;
	}
	/* M11 integration (U11.6): one item path.  A mod's use of the item
	 * (item-used, consumed: Roleplay & Realism's bandage, U11.3) replaces
	 * the supply's, as lf_player_actions_use_item() and the inventory
	 * window ask it first; the quick heal still starts the shared cooldown */
	chosen = (LfItem *)g_object_ref(potion != NULL ? potion : bandage);
	if (lf_player_actions_emit_item_used(self->session, chosen)) {
		start_cooldown(self);
		lf_player_actions_notify_inventory(self->session, "use", chosen);
		return "mod";
	}
	return lf_combat_feel_use_item(self, chosen, &handled, error);
}

LfItem *
lf_combat_feel_create_supply(
	LfCombatFeel *self,
	LfSupplyKind  kind,
	gint          count
){
	LfItemTemplateTable *templates;
	LfItem *item;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);

	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL || count <= 0)
		return NULL;
	switch (kind) {
	case LF_SUPPLY_KIND_BANDAGE:
		item = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, GROUP_INDEX_BANDAGE, NULL);
		break;
	case LF_SUPPLY_KIND_REPAIR_KIT:
		item = lf_item_new(templates, LF_ITEM_GROUP_USELESS_ITEMS2, GROUP_INDEX_OIL, NULL);
		if (item != NULL)
			lf_item_set_custom_name(item, "Repair kit");
		break;
	case LF_SUPPLY_KIND_HEALING_POTION:
	case LF_SUPPLY_KIND_NONE:
	default:
		return NULL;
	}
	if (item != NULL)
		lf_item_set_stack_count(item, count);
	return item;
}

/* =========================================================================
 * Save
 * ========================================================================= */

void
lf_combat_feel_reset(LfCombatFeel *self)
{
	g_return_if_fail(LF_IS_COMBAT_FEEL(self));

	memset(&self->point, 0, sizeof(self->point));
	self->debuff_left = 0.0;
	apply_debuff(self);
	self->debuff_attributes = 0;
	self->cooldown_left = 0.0;
	self->cooldown_duration = 0.0;
}

GVariant *
lf_combat_feel_save_state(LfCombatFeel *self)
{
	GVariantDict point;
	GVariantDict dict;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);

	g_variant_dict_init(&point, NULL);
	g_variant_dict_insert(&point, "kind", "s", lf_enum_to_nick(LF_TYPE_RESPAWN_KIND, (gint)self->point.kind));
	g_variant_dict_insert(&point, "map-x", "i", self->point.map_x);
	g_variant_dict_insert(&point, "map-y", "i", self->point.map_y);
	g_variant_dict_insert(&point, "block-x", "i", self->point.block_x);
	g_variant_dict_insert(&point, "block-y", "i", self->point.block_y);
	g_variant_dict_insert(&point, "record", "i", self->point.record);
	g_variant_dict_insert(&point, "x", "d", (gdouble)self->point.feet[0]);
	g_variant_dict_insert(&point, "y", "d", (gdouble)self->point.feet[1]);
	g_variant_dict_insert(&point, "z", "d", (gdouble)self->point.feet[2]);
	g_variant_dict_insert(&point, "yaw", "d", (gdouble)self->point.yaw);

	g_variant_dict_init(&dict, NULL);
	g_variant_dict_insert_value(&dict, "respawn", g_variant_dict_end(&point));
	g_variant_dict_insert(&dict, "debuff-seconds", "d", MAX(self->debuff_left, 0.0));
	g_variant_dict_insert(&dict, "debuff-attributes", "i", self->debuff_attributes);
	g_variant_dict_insert(&dict, "cooldown", "d", MAX(self->cooldown_left, 0.0));
	g_variant_dict_insert(&dict, "cooldown-duration", "d", self->cooldown_duration);
	return g_variant_dict_end(&dict);
}

/* a numeric field of @dict as a double (ints and doubles both read) */
static gboolean
lookup_number(
	GVariantDict *dict,
	const gchar  *key,
	gdouble      *out
){
	g_autoptr(GVariant) value = NULL;

	value = g_variant_dict_lookup_value(dict, key, NULL);
	if (value == NULL)
		return FALSE;
	if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
		*out = g_variant_get_double(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32))
		*out = (gdouble)g_variant_get_int32(value);
	else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
		*out = (gdouble)g_variant_get_int64(value);
	else
		return FALSE;
	return isfinite(*out);
}

gboolean
lf_combat_feel_restore_state(
	LfCombatFeel  *self,
	GVariant      *state,
	GError       **error
){
	g_autoptr(GVariant) respawn = NULL;
	LfRespawnPoint point;
	GVariantDict dict;
	GVariantDict pdict;
	const gchar *kind;
	gdouble debuff;
	gdouble attributes;
	gdouble cooldown;
	gdouble duration;
	gdouble numbers[9];
	static const gchar * const keys[] = { "map-x", "map-y", "block-x", "block-y", "record", "x", "y", "z",
	                                      "yaw" };
	gint nick;
	guint i;

	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: the state is not a dictionary");
		return FALSE;
	}
	g_variant_dict_init(&dict, state);

	/* --- the respawn point, every field checked --- */
	memset(&point, 0, sizeof(point));
	respawn = g_variant_dict_lookup_value(&dict, "respawn", G_VARIANT_TYPE_VARDICT);
	if (respawn == NULL) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: no respawn point");
		return FALSE;
	}
	g_variant_dict_init(&pdict, respawn);
	kind = NULL;
	if (!g_variant_dict_lookup(&pdict, "kind", "&s", &kind) ||
	    !lf_enum_from_nick(LF_TYPE_RESPAWN_KIND, kind, &nick)) {
		g_variant_dict_clear(&pdict);
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: unknown respawn kind \"%s\"",
		            kind != NULL ? kind : "");
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS(keys); i++) {
		if (!lookup_number(&pdict, keys[i], &numbers[i])) {
			g_variant_dict_clear(&pdict);
			g_variant_dict_clear(&dict);
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: respawn \"%s\" missing", keys[i]);
			return FALSE;
		}
	}
	g_variant_dict_clear(&pdict);
	point.kind = (LfRespawnKind)nick;
	point.map_x = (gint)numbers[0];
	point.map_y = (gint)numbers[1];
	point.block_x = (gint)numbers[2];
	point.block_y = (gint)numbers[3];
	point.record = (gint)numbers[4];
	point.feet[0] = (gfloat)numbers[5];
	point.feet[1] = (gfloat)numbers[6];
	point.feet[2] = (gfloat)numbers[7];
	point.yaw = (gfloat)numbers[8];
	if (point.map_x < 0 || point.map_x > 999 || point.map_y < 0 || point.map_y > 499) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: respawn map pixel %d,%d out of range",
		            point.map_x, point.map_y);
		return FALSE;
	}

	/* --- the clocks --- */
	if (!lookup_number(&dict, "debuff-seconds", &debuff) || !lookup_number(&dict, "debuff-attributes", &attributes) ||
	    !lookup_number(&dict, "cooldown", &cooldown) || !lookup_number(&dict, "cooldown-duration", &duration) ||
	    debuff < 0.0 || cooldown < 0.0 || duration < 0.0 || attributes < 0.0 || attributes > 50.0) {
		g_variant_dict_clear(&dict);
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "combat: broken clocks");
		return FALSE;
	}
	g_variant_dict_clear(&dict);

	/* --- everything checked: apply --- */
	self->point = point;
	self->debuff_left = debuff;
	self->debuff_attributes = (gint)attributes;
	/* a load restores a fresh effect state: nothing of ours is merged;
	 * the penalty is merged after every section (the load hook) or at
	 * the next tick */
	self->debuff_applied = 0;
	self->cooldown_left = cooldown;
	self->cooldown_duration = duration;
	return TRUE;
}

/* =========================================================================
 * Hooks
 * ========================================================================= */

static gboolean
on_space(
	LfHookEvent *event,
	gpointer     user_data
){
	(void)event;
	lf_combat_feel_note_space(LF_COMBAT_FEEL(user_data));
	return FALSE;
}

static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	GObject *subject;
	gint amount;

	subject = lf_hook_event_get_subject(event);
	amount = (gint)lf_hook_event_get_int(event, "amount", 0);
	if (subject != NULL && LF_IS_ENTITY(subject) && !lf_entity_is_dead(LF_ENTITY(subject))) {
		LfEntity *attacker;
		gint64 load_id;
		LfEntityManager *entities;

		/* who struck: the hook's attacker-load-id, absent when nobody (any
		 * 64-bit value: run-time ids are negative as a gint64) */
		attacker = NULL;
		load_id = lf_hook_event_get_int(event, "attacker-load-id", 0);
		entities = LF_COMBAT_FEEL(user_data)->session != NULL
		           ? lf_session_get_entities(LF_COMBAT_FEEL(user_data)->session) : NULL;
		if (lf_hook_event_has_field(event, "attacker-load-id") && entities != NULL)
			attacker = lf_entity_manager_find(entities, (guint64)load_id);
		lf_combat_feel_hit_from(LF_COMBAT_FEEL(user_data), LF_ENTITY(subject), amount, attacker);

		/* G9 (combat.poise): a spell's damage wears poise too */
		if (amount > 0 && g_strcmp0(lf_hook_event_get_string(event, "source"), "spell") == 0 &&
		    option_bool(LF_COMBAT_FEEL(user_data), "combat-poise"))
			lf_poise_apply_spell(LF_ENTITY(subject), amount);
	}
	return FALSE;
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCombatFeel *self;
	LfEntity *player;
	gdouble delta;

	self = LF_COMBAT_FEEL(user_data);
	delta = lf_hook_event_get_double(event, "delta", 0.0);
	if (!isfinite(delta) || delta < 0.0)
		delta = 0.0;

	/* --- the clocks --- */
	if (self->cooldown_left > 0.0)
		self->cooldown_left = MAX(self->cooldown_left - delta, 0.0);
	if (self->debuff_left > 0.0) {
		self->debuff_left = MAX(self->debuff_left - delta, 0.0);
		if (self->debuff_left <= 0.0)
			post(self, "You feel yourself again.");
	}

	/* the penalty follows its clock (idempotent) */
	apply_debuff(self);

	/* --- the weight of gold, the purse --- */
	player = player_of(self);
	if (player != NULL)
		lf_player_set_gold_per_kilogram(LF_PLAYER(player), option_int(self, "wallet-gold-per-kilogram", 400));
	lf_combat_feel_enforce_wallet(self, NULL);

	/* --- the sprays age --- */
	lf_combat_feel_update_sprays(self, (gfloat)delta);
	return FALSE;
}

/* the magic round cleared the direct modifiers: merge the penalty again */
static gboolean
on_magic_round(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCombatFeel *self;

	(void)event;
	self = LF_COMBAT_FEEL(user_data);
	self->debuff_applied = 0;
	apply_debuff(self);
	return FALSE;
}

static gboolean
on_new_game(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCombatFeel *self;

	(void)event;
	self = LF_COMBAT_FEEL(user_data);
	self->debuff_applied = 0;
	if (self->foe_arrows != NULL)
		g_array_set_size(self->foe_arrows, 0);
	lf_combat_feel_reset(self);
	/* the start's own space is the first point */
	lf_combat_feel_note_space(self);
	return FALSE;
}

/* after the sections: a save without "combat" (before M11) keeps nothing
 * of the session before it */
static gboolean
on_load(
	LfHookEvent *event,
	gpointer     user_data
){
	LfCombatFeel *self;

	(void)event;
	self = LF_COMBAT_FEEL(user_data);
	if (self->foe_arrows != NULL)
		g_array_set_size(self->foe_arrows, 0);
	if (!self->section_seen) {
		self->debuff_applied = 0;
		lf_combat_feel_reset(self);
		lf_combat_feel_note_space(self);
	}
	self->section_seen = FALSE;
	apply_debuff(self);
	return FALSE;
}

static GVariant *
section_save(
	gpointer   user_data,
	GError   **error
){
	(void)error;
	return lf_combat_feel_save_state(LF_COMBAT_FEEL(user_data));
}

static gboolean
section_load(
	GVariant  *state,
	gpointer   user_data,
	GError   **error
){
	g_autoptr(GError) local = NULL;
	LfCombatFeel *self;

	(void)error;
	self = LF_COMBAT_FEEL(user_data);
	self->section_seen = TRUE;
	/* a broken section costs the respawn point, never the character */
	if (!lf_combat_feel_restore_state(self, state, &local)) {
		g_message("combat: save section skipped: %s", local->message);
		self->debuff_applied = 0;
		lf_combat_feel_reset(self);
	}
	return TRUE;
}

/* the stackable bandages option changed */
static void
on_stackable_bandages_changed(
	GObject    *config,
	GParamSpec *pspec,
	gpointer    user_data
){
	LfCombatFeel *self;
	LfItemTemplateTable *templates;
	gboolean stackable;

	(void)pspec;
	self = LF_COMBAT_FEEL(user_data);
	templates = self->session != NULL ? lf_session_get_item_templates(self->session) : NULL;
	if (templates == NULL)
		return;
	stackable = FALSE;
	g_object_get(config, "supply-stackable-bandages", &stackable, NULL);
	lf_item_template_table_set_stackable_bandages(templates, stackable);
}

LfCombatFeel *
lf_combat_feel_attach(LfSession *session)
{
	LfCombatFeel *self;
	LfSaveGame *save;
	const gchar *owner;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_combat_feel_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfCombatFeel *)g_object_new(LF_TYPE_COMBAT_FEEL, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), FEEL_DATA_KEY, self, g_object_unref);
	owner = LF_COMBAT_FEEL_HOOK_OWNER;
	/* G9: supply.stackable-bandages follows the option, now and as it changes */
	if (lf_session_get_config(session) != NULL) {
		on_stackable_bandages_changed(G_OBJECT(lf_session_get_config(session)), NULL, self);
		g_signal_connect_object(lf_session_get_config(session), "notify::supply-stackable-bandages",
		                        G_CALLBACK(on_stackable_bandages_changed), self, 0);
	}
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_SPACE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_SPACE_CHANGED, owner,
			on_space, self, NULL, 0);
		self->hook_ids[HOOK_LOCATION] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOCATION_ENTER, owner,
			on_space, self, NULL, 0);
		self->hook_ids[HOOK_DAMAGE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE, owner,
			on_damage, self, NULL, DAMAGE_PRIORITY);
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE, owner,
			on_post_update, self, NULL, 0);
		self->hook_ids[HOOK_MAGIC_ROUND] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_MAGIC_ROUND, owner,
			on_magic_round, self, NULL, 0);
		self->hook_ids[HOOK_NEW_GAME] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_NEW_GAME, owner,
			on_new_game, self, NULL, 0);
		self->hook_ids[HOOK_LOAD] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOAD, owner,
			on_load, self, NULL, 0);
	}
	save = lf_session_get_save_game(session);
	if (save != NULL)
		lf_save_game_register_section(save, LF_COMBAT_FEEL_SAVE_SECTION, LF_SAVE_VERSION_COMBAT,
		                              section_save, section_load, g_object_ref(self), g_object_unref);
	return self;
}

LfCombatFeel *
lf_combat_feel_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);
	return (LfCombatFeel *)g_object_get_data(G_OBJECT(session), FEEL_DATA_KEY);
}

LfSession *
lf_combat_feel_get_session(LfCombatFeel *self)
{
	g_return_val_if_fail(LF_IS_COMBAT_FEEL(self), NULL);
	return self->session;
}
