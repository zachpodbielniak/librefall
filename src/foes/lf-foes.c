/*
 * lf-foes.c - a session's elite and champion foes, Meaner Monsters
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.2.  Daggerfall Online (MIT) promotes a fresh foe to an
 * elite by a per-spawn chance (eliteFoes.js: five times its health,
 * three times its blows, drawn larger and glowing, a gear drop of its
 * own) and gives a rarer champion one trait (champions.js), and caps an
 * ordinary foe's body (foeLootCap.js).  The shape is re-derived here on
 * our own numbers and powers: the promotion on LF_HOOK_ENTITY_SPAWNED,
 * the damage on LF_HOOK_DAMAGE, the extra loot and the tier cap on the
 * loot hooks, the champions' powers on the post-update tick.  See
 * docs/entity/foes.org and docs/licenses.org.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

#define FOES_DATA_KEY     "lf-foes"
#define POWERS_DATA_KEY   "lf-foes-powers"
#define CITY_WATCH_ID     (146)

/* hook priorities: before mods see a spawn, a hit or a body; the cap last */
#define SPAWN_PRIORITY    (-1000)
#define DAMAGE_PRIORITY   (-100)
#define LOOT_EARLY        (-2000)   /* before gear tiers roll (-1000) */
#define LOOT_LATE         (1000)    /* after every handler */

/* a special foe's sprite size */
#define ELITE_SCALE       (1.15f)
#define CHAMPION_SCALE    (1.25f)

/* the extra drop: pieces, gold per level */
#define ELITE_PIECES      (1)
#define CHAMPION_PIECES   (2)
#define ELITE_GOLD_LOW    (20)
#define ELITE_GOLD_HIGH   (60)
#define CHAMPION_GOLD_LOW (40)
#define CHAMPION_GOLD_HIGH (100)

enum {
	HOOK_SPAWNED,
	HOOK_DAMAGE,
	HOOK_LOOT_EARLY,
	HOOK_LOOT_LATE,
	HOOK_LOOT_TIER,
	HOOK_POST_UPDATE,
	N_HOOKS
};

enum {
	SIGNAL_PROMOTED,
	SIGNAL_POWER,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* a champion's power clocks (object data of the enemy; not saved: a
 * reload starts its cycles again) */
typedef struct {
	gdouble  shield_clock;
	gboolean shield_up;
	gdouble  aura_clock;
	gdouble  summon_clock;
	gdouble  teleport_clock;
	guint    summoned;     /* minions called, for their spread */
} Powers;

struct _LfFoes {
	GObject     parent_instance;

	LfSession  *session;          /* weak */
	LfHookBus  *hooks;            /* owned, nullable */
	guint       hook_ids[N_HOOKS];
	gboolean    summoning;        /* a summon is being spawned: no promotion */
	LfItemTier  capping;          /* the cap of the body being filled, NONE none */
};

G_DEFINE_FINAL_TYPE(LfFoes, lf_foes, G_TYPE_OBJECT)

static void
lf_foes_dispose(GObject *object)
{
	LfFoes *self;
	guint i;

	self = LF_FOES(object);
	if (self->hooks != NULL)
		for (i = 0; i < N_HOOKS; i++)
			if (self->hook_ids[i] != 0)
				lf_hook_bus_disconnect(self->hooks, self->hook_ids[i]);
	memset(self->hook_ids, 0, sizeof(self->hook_ids));
	g_clear_object(&self->hooks);
	if (self->session != NULL)
		g_object_remove_weak_pointer(G_OBJECT(self->session), (gpointer *)&self->session);
	self->session = NULL;
	G_OBJECT_CLASS(lf_foes_parent_class)->dispose(object);
}

static void
lf_foes_class_init(LfFoesClass *klass)
{
	G_OBJECT_CLASS(klass)->dispose = lf_foes_dispose;

	signals[SIGNAL_PROMOTED] = g_signal_new("promoted", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST,
	                                        0, NULL, NULL, NULL, G_TYPE_NONE, 1, LF_TYPE_ENEMY);
	signals[SIGNAL_POWER] = g_signal_new("power", G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL,
	                                     NULL, NULL, G_TYPE_NONE, 2, LF_TYPE_ENEMY, G_TYPE_INT);
}

static void
lf_foes_init(LfFoes *self)
{
	self->capping = LF_ITEM_TIER_NONE;
}

/* =========================================================================
 * Options and helpers
 * ========================================================================= */

static LfConfig *
config_of(LfFoes *self)
{
	return self->session != NULL ? lf_session_get_config(self->session) : NULL;
}

static gboolean
option_bool(
	LfFoes      *self,
	const gchar *key,
	gboolean     fallback
){
	gboolean value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static gint
option_int(
	LfFoes      *self,
	const gchar *key,
	gint         fallback
){
	gint value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static gdouble
option_double(
	LfFoes      *self,
	const gchar *key,
	gdouble      fallback
){
	gdouble value;

	value = fallback;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), key, &value, NULL);
	return value;
}

static LfEntityManager *
entities_of(LfFoes *self)
{
	return self->session != NULL ? lf_session_get_entities(self->session) : NULL;
}

static LfEntity *
player_of(LfFoes *self)
{
	LfPlayer *player;

	player = self->session != NULL ? lf_session_get_player(self->session) : NULL;
	return player != NULL ? LF_ENTITY(player) : NULL;
}

static LfRandom *
random_of(LfFoes *self)
{
	return self->session != NULL ? lf_session_get_random(self->session) : NULL;
}

/* the distance between two entities' feet, metres */
static gfloat
distance_between(
	LfEntity *a,
	LfEntity *b
){
	gfloat pa[3];
	gfloat pb[3];
	gfloat dx;
	gfloat dy;
	gfloat dz;

	lf_entity_get_position(a, pa);
	lf_entity_get_position(b, pb);
	dx = pa[0] - pb[0];
	dy = pa[1] - pb[1];
	dz = pa[2] - pb[2];
	return sqrtf(dx * dx + dy * dy + dz * dz);
}

/* a champion's clocks, made on first use */
static Powers *
powers_of(LfEnemy *enemy)
{
	Powers *powers;

	powers = (Powers *)g_object_get_data(G_OBJECT(enemy), POWERS_DATA_KEY);
	if (powers == NULL) {
		powers = g_new0(Powers, 1);
		/* the first summon comes a third of the way into a fight */
		powers->summon_clock = LF_FOES_SUMMON_SECONDS * 2.0 / 3.0;
		g_object_set_data_full(G_OBJECT(enemy), POWERS_DATA_KEY, powers, g_free);
	}
	return powers;
}

static void
emit_power(
	LfFoes     *self,
	LfEnemy    *enemy,
	LfFoeAffix  affix
){
	g_signal_emit(self, signals[SIGNAL_POWER], 0, enemy, (gint)affix);
}

/* =========================================================================
 * Promotion
 * ========================================================================= */

/* may @enemy be drawn for promotion at all? */
static gboolean
eligible(
	LfFoes  *self,
	LfEnemy *enemy
){
	if (lf_entity_is_dead(LF_ENTITY(enemy)) || lf_enemy_get_rank(enemy) != LF_FOE_RANK_PLAIN ||
	    lf_enemy_get_summoner(enemy) != 0 || self->summoning)
		return FALSE;
	/* never the city watch, never a passive foe (DFO's own exclusions) */
	if (lf_enemy_get_mobile_id(enemy) == CITY_WATCH_ID || !lf_enemy_is_hostile(enemy))
		return FALSE;
	return TRUE;
}

LfFoeRank
lf_foes_roll_rank(
	LfFoes   *self,
	LfEnemy  *enemy,
	LfRandom *random,
	guint    *out_affixes
){
	gint elite;
	gint champion;

	g_return_val_if_fail(LF_IS_FOES(self), LF_FOE_RANK_PLAIN);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), LF_FOE_RANK_PLAIN);
	g_return_val_if_fail(LF_IS_RANDOM(random), LF_FOE_RANK_PLAIN);

	if (out_affixes != NULL)
		*out_affixes = 0;
	if (!eligible(self, enemy))
		return LF_FOE_RANK_PLAIN;
	elite = option_bool(self, "foes-elites", FALSE) ? option_int(self, "foes-elite-chance", 50) : 0;
	champion = option_bool(self, "foes-champions", FALSE) ? option_int(self, "foes-champion-chance", 15) : 0;
	return lf_foe_roll_rank(lf_entity_get_level(LF_ENTITY(enemy)), option_int(self, "foes-min-level", 3),
	                        elite, champion, random, out_affixes);
}

void
lf_foes_apply_look(
	LfFoes  *self,
	LfEnemy *enemy
){
	LfMobileBillboard *billboard;
	LfFoeRank rank;
	gfloat scale;
	gfloat rgb[3];
	gboolean glow;

	g_return_if_fail(LF_IS_FOES(self));
	g_return_if_fail(LF_IS_ENEMY(enemy));

	billboard = lf_enemy_get_billboard(enemy);
	if (billboard == NULL)
		return;
	rank = lf_enemy_get_rank(enemy);
	glow = option_bool(self, "foes-glow", TRUE);
	scale = lf_enemy_is_meaner(enemy) && option_bool(self, "foes-meaner-sizes", TRUE)
	        ? lf_foe_meaner_monsters_get_scale(lf_enemy_get_mobile_id(enemy)) : 1.0f;
	if (glow && rank == LF_FOE_RANK_ELITE)
		scale *= ELITE_SCALE;
	else if (glow && rank == LF_FOE_RANK_CHAMPION)
		scale *= CHAMPION_SCALE;
	lf_mobile_billboard_set_scale(billboard, scale);

	if (!glow || rank == LF_FOE_RANK_PLAIN) {
		lf_mobile_billboard_set_highlight(billboard, NULL);
		return;
	}
	if (rank == LF_FOE_RANK_ELITE) {
		lf_foe_rank_get_color(rank, rgb);
	} else if (lf_foes_is_shield_up(self, enemy)) {
		/* the ward: bright blue while it is up */
		rgb[0] = 0.55f;
		rgb[1] = 0.8f;
		rgb[2] = 1.0f;
	} else {
		lf_foe_affix_get_color((LfFoeAffix)MAX(lf_foe_affixes_first(lf_enemy_get_affixes(enemy)), 0), rgb);
	}
	lf_mobile_billboard_set_highlight(billboard, rgb);
}

/*
 * emit_promoted:
 * LF_HOOK_ENEMY_PROMOTED (transform; subject: the enemy).  Fields "rank",
 * "name" and "affixes" are read back; "load-id", "mobile-id", "level"
 * and "kind-name" are for reading.
 */
static void
emit_promoted(
	LfFoes     *self,
	LfEnemy    *enemy,
	LfFoeRank  *rank,
	gchar     **name,
	guint      *affixes
){
	g_autoptr(LfHookEvent) event = NULL;
	g_autofree gchar *list = NULL;
	const gchar *nick;
	const gchar *text;
	gint value;
	guint mask;

	if (self->hooks == NULL)
		return;
	list = lf_foe_affixes_to_string(*affixes);
	event = lf_hook_event_new(LF_HOOK_ENEMY_PROMOTED);
	lf_hook_event_set_subject(event, G_OBJECT(enemy));
	lf_hook_event_set_string(event, "rank", lf_enum_to_nick(LF_TYPE_FOE_RANK, (gint)*rank));
	lf_hook_event_set_string(event, "name", *name);
	lf_hook_event_set_string(event, "affixes", list);
	lf_hook_event_set_int(event, "load-id", (gint64)lf_entity_get_load_id(LF_ENTITY(enemy)));
	lf_hook_event_set_int(event, "mobile-id", lf_enemy_get_mobile_id(enemy));
	lf_hook_event_set_int(event, "level", lf_entity_get_level(LF_ENTITY(enemy)));
	lf_hook_event_set_string(event, "kind-name", lf_enemy_get_kind_name(enemy));
	lf_hook_bus_emit(self->hooks, event);

	/* --- read back; anything unreadable keeps the engine's value --- */
	nick = lf_hook_event_get_string(event, "rank");
	if (nick != NULL && lf_enum_from_nick(LF_TYPE_FOE_RANK, nick, &value))
		*rank = (LfFoeRank)value;
	else if (nick != NULL)
		g_message("foes: enemy-promoted: unknown rank \"%s\" ignored", nick);
	text = lf_hook_event_get_string(event, "name");
	if (text != NULL && text[0] != '\0') {
		g_free(*name);
		*name = g_strdup(text);
	}
	text = lf_hook_event_get_string(event, "affixes");
	if (text != NULL) {
		g_autoptr(GError) error = NULL;

		if (lf_foe_affixes_from_string(text, &mask, &error))
			*affixes = mask;
		else
			g_message("foes: enemy-promoted: %s", error->message);
	}
}

gboolean
lf_foes_promote(
	LfFoes    *self,
	LfEnemy   *enemy,
	LfFoeRank  rank,
	guint      affixes
){
	g_autofree gchar *name = NULL;
	LfEntity *entity;
	gdouble health_scale;
	gdouble damage_scale;
	gint health;
	gboolean humanoid;

	g_return_val_if_fail(LF_IS_FOES(self), FALSE);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);

	entity = LF_ENTITY(enemy);
	if ((rank != LF_FOE_RANK_ELITE && rank != LF_FOE_RANK_CHAMPION) || lf_entity_is_dead(entity) ||
	    lf_enemy_get_rank(enemy) != LF_FOE_RANK_PLAIN)
		return FALSE;

	/* --- a champion's powers, its name --- */
	affixes &= LF_FOE_AFFIX_MASK_ALL;
	if (rank == LF_FOE_RANK_CHAMPION && affixes == 0) {
		g_autoptr(LfRandom) fallback = NULL;
		LfRandom *random;

		random = random_of(self);
		if (random == NULL) {
			fallback = lf_random_new(lf_foe_name_seed(lf_entity_get_load_id(entity),
			                                          lf_enemy_get_mobile_id(enemy)));
			random = fallback;
		}
		affixes = lf_foe_roll_affixes(lf_foe_affixes_for_level(lf_entity_get_level(entity)), random);
	}
	humanoid = lf_entity_get_kind(entity) == LF_ENTITY_KIND_CLASS;
	name = lf_foe_make_name(rank, affixes, humanoid,
	                        lf_foe_name_seed(lf_entity_get_load_id(entity), lf_enemy_get_mobile_id(enemy)));

	/* --- the hook may change all of it --- */
	emit_promoted(self, enemy, &rank, &name, &affixes);
	if (rank != LF_FOE_RANK_ELITE && rank != LF_FOE_RANK_CHAMPION)
		return FALSE;
	if (rank == LF_FOE_RANK_CHAMPION && (affixes & LF_FOE_AFFIX_MASK_ALL) == 0)
		affixes = 1u << LF_FOE_AFFIX_SWIFT;

	/* --- stronger --- */
	if (rank == LF_FOE_RANK_ELITE) {
		health_scale = option_double(self, "foes-elite-health", 3.0);
		damage_scale = option_double(self, "foes-elite-damage", 1.5);
	} else {
		health_scale = option_double(self, "foes-champion-health", 4.0);
		damage_scale = option_double(self, "foes-champion-damage", 1.75);
	}
	lf_enemy_set_rank(enemy, rank, affixes, damage_scale);
	health = (gint)CLAMP(round((gdouble)lf_entity_get_max_health(entity) * health_scale), 1.0, 1000000.0);
	lf_entity_set_max_health(entity, health);
	lf_entity_set_health(entity, health);
	if (lf_enemy_has_affix(enemy, LF_FOE_AFFIX_SWIFT))
		lf_entity_set_permanent_attribute(entity, LF_ATTRIBUTE_SPEED,
		                                  MIN(100, lf_entity_get_permanent_attribute(entity, LF_ATTRIBUTE_SPEED) +
		                                           LF_FOES_SWIFT_SPEED));
	lf_entity_set_name(entity, name);
	lf_foes_apply_look(self, enemy);
	g_signal_emit(self, signals[SIGNAL_PROMOTED], 0, enemy);
	return TRUE;
}

/* entity-spawned: Meaner Monsters, then the promotion roll; restored
 * foes only get their look back */
static gboolean
on_spawned(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFoes *self;
	LfEnemy *enemy;
	LfRandom *random;
	LfFoeRank rank;
	guint affixes;

	self = LF_FOES(user_data);
	if (!LF_IS_ENEMY(lf_hook_event_get_subject(event)))
		return FALSE;
	enemy = LF_ENEMY(lf_hook_event_get_subject(event));
	random = random_of(self);
	if (!lf_hook_event_get_boolean(event, "restored", FALSE) && !self->summoning && random != NULL) {
		if (option_bool(self, "foes-meaner-monsters", FALSE))
			lf_enemy_apply_meaner_monsters(enemy, random);
		rank = lf_foes_roll_rank(self, enemy, random, &affixes);
		if (rank != LF_FOE_RANK_PLAIN)
			lf_foes_promote(self, enemy, rank, affixes);
	}
	lf_foes_apply_look(self, enemy);
	return FALSE;
}

/* =========================================================================
 * Damage: a special foe's blows, a raised shield
 * ========================================================================= */

static gboolean
on_damage(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFoes *self;
	LfEntityManager *entities;
	GObject *subject;
	gint64 amount;
	gdouble scaled;

	self = LF_FOES(user_data);
	amount = lf_hook_event_get_int(event, "amount", 0);
	if (amount <= 0)
		return FALSE;
	scaled = (gdouble)amount;
	entities = entities_of(self);

	/* --- the attacker's damage scale --- */
	if (entities != NULL && lf_hook_event_has_field(event, "attacker-load-id")) {
		LfEntity *attacker;

		attacker = lf_entity_manager_find(entities, (guint64)lf_hook_event_get_int(event, "attacker-load-id", 0));
		if (attacker != NULL && LF_IS_ENEMY(attacker))
			scaled *= lf_enemy_get_damage_scale(LF_ENEMY(attacker));
	}

	/* --- the target's ward --- */
	subject = lf_hook_event_get_subject(event);
	if (subject != NULL && LF_IS_ENEMY(subject) && lf_foes_is_shield_up(self, LF_ENEMY(subject)))
		scaled *= LF_FOES_SHIELD_TAKEN;

	if (scaled != (gdouble)amount)
		lf_hook_event_set_int(event, "amount", (gint64)MAX(scaled > 0.0 ? 1.0 : 0.0, round(scaled)));
	return FALSE;
}

/* =========================================================================
 * Loot: the extra drop, the summons' empty bodies, the plain cap
 * ========================================================================= */

/* one random weapon or armour piece at the foe's level */
static LfItem *
extra_piece(
	LfFoes   *self,
	gint      level,
	LfRandom *random
){
	LfItemTemplateTable *templates;
	LfEntity *player;
	LfMobileGender gender;

	templates = lf_session_get_item_templates(self->session);
	if (templates == NULL)
		return NULL;
	player = player_of(self);
	gender = player != NULL ? lf_entity_get_gender(player) : LF_MOBILE_GENDER_MALE;
	if (lf_random_range(random, 0, 2) == 0)
		return lf_item_builder_create_random_weapon(templates, level, gender, random);
	return lf_item_builder_create_random_armor(templates, level, gender, random);
}

/* a special body's extra drop: its pieces (gear tiers roll them next, as
 * a boss's) and its gold */
static void
add_extra_loot(
	LfFoes           *self,
	LfEnemy          *enemy,
	LfItemCollection *items
){
	LfItemTemplateTable *templates;
	LfRandom *random;
	gint level;
	gint pieces;
	gint low;
	gint high;
	gint i;

	random = random_of(self);
	templates = lf_session_get_item_templates(self->session);
	if (random == NULL || templates == NULL)
		return;
	level = MAX(lf_entity_get_level(LF_ENTITY(enemy)), 1);
	if (lf_enemy_get_rank(enemy) == LF_FOE_RANK_ELITE) {
		pieces = ELITE_PIECES;
		low = ELITE_GOLD_LOW;
		high = ELITE_GOLD_HIGH;
	} else {
		pieces = CHAMPION_PIECES;
		low = CHAMPION_GOLD_LOW;
		high = CHAMPION_GOLD_HIGH;
	}
	for (i = 0; i < pieces; i++) {
		g_autoptr(LfItem) piece = NULL;

		piece = extra_piece(self, level, random);
		if (piece != NULL)
			lf_item_collection_add(items, piece);
	}
	{
		g_autoptr(LfItem) coins = NULL;

		coins = lf_item_new_gold(templates, level * lf_random_range_inclusive(random, low, high));
		if (coins != NULL)
			lf_item_collection_add(items, coins);
	}
}

/* the enemy a body belongs to, or NULL */
static LfEnemy *
body_enemy(LfHookEvent *event)
{
	GObject *subject;
	LfEntity *entity;

	subject = lf_hook_event_get_subject(event);
	if (!LF_IS_CONTAINER(subject) || lf_container_get_kind(LF_CONTAINER(subject)) != LF_CONTAINER_KIND_CORPSE)
		return NULL;
	entity = lf_container_get_entity(LF_CONTAINER(subject));
	return entity != NULL && LF_IS_ENEMY(entity) ? LF_ENEMY(entity) : NULL;
}

/* loot-generated, early: summons leave nothing; special bodies take their
 * extra drop; a plain body's cap is noted for the tier rolls */
static gboolean
on_loot_early(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFoes *self;
	LfEnemy *enemy;
	LfItemCollection *items;

	self = LF_FOES(user_data);
	self->capping = LF_ITEM_TIER_NONE;
	enemy = body_enemy(event);
	if (enemy == NULL)
		return FALSE;
	items = lf_container_get_items(LF_CONTAINER(lf_hook_event_get_subject(event)));
	if (lf_enemy_get_summoner(enemy) != 0) {
		lf_item_collection_clear(items);
		return FALSE;
	}
	if (lf_enemy_get_rank(enemy) != LF_FOE_RANK_PLAIN)
		add_extra_loot(self, enemy, items);
	else
		self->capping = lf_foes_get_plain_loot_cap(self);
	return FALSE;
}

/* loot-tier: a plain body's piece never rolls above the cap */
static gboolean
on_loot_tier(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFoes *self;
	const gchar *nick;
	gint tier;

	self = LF_FOES(user_data);
	if (self->capping == LF_ITEM_TIER_NONE ||
	    g_strcmp0(lf_hook_event_get_string(event, "source"), "corpse") != 0)
		return FALSE;
	nick = lf_hook_event_get_string(event, "tier");
	if (nick != NULL && lf_enum_from_nick(LF_TYPE_ITEM_TIER, nick, &tier) && tier > (gint)self->capping)
		lf_hook_event_set_string(event, "tier", lf_enum_to_nick(LF_TYPE_ITEM_TIER, (gint)self->capping));
	return FALSE;
}

/* loot-generated, late: what still stands above the cap (a creature
 * theme's signature legendary) leaves a plain body */
static gboolean
on_loot_late(
	LfHookEvent *event,
	gpointer     user_data
){
	LfFoes *self;
	LfItemCollection *items;
	LfItemTier cap;
	guint i;

	self = LF_FOES(user_data);
	cap = self->capping;
	self->capping = LF_ITEM_TIER_NONE;
	if (cap == LF_ITEM_TIER_NONE || body_enemy(event) == NULL ||
	    g_strcmp0(lf_hook_event_get_string(event, "source"), "boss") == 0)
		return FALSE;
	items = lf_container_get_items(LF_CONTAINER(lf_hook_event_get_subject(event)));
	i = lf_item_collection_get_count(items);
	while (i-- > 0) {
		LfItem *item;

		item = lf_item_collection_get_item(items, i);
		if (lf_item_get_tier(item) > cap && lf_item_get_tier(item) != LF_ITEM_TIER_ARTIFACT)
			lf_item_collection_remove(items, item);
	}
	return FALSE;
}

LfItemTier
lf_foes_get_plain_loot_cap(LfFoes *self)
{
	gint cap;

	g_return_val_if_fail(LF_IS_FOES(self), LF_ITEM_TIER_NONE);

	cap = LF_ITEM_TIER_NONE;
	if (config_of(self) != NULL)
		g_object_get(config_of(self), "foes-plain-loot-cap", &cap, NULL);
	return (LfItemTier)cap;
}

/* =========================================================================
 * The champions' powers
 * ========================================================================= */

gboolean
lf_foes_is_shield_up(
	LfFoes  *self,
	LfEnemy *enemy
){
	Powers *powers;

	g_return_val_if_fail(LF_IS_FOES(self), FALSE);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), FALSE);

	if (!lf_enemy_has_affix(enemy, LF_FOE_AFFIX_SHIELDING) || lf_entity_is_dead(LF_ENTITY(enemy)))
		return FALSE;
	powers = (Powers *)g_object_get_data(G_OBJECT(enemy), POWERS_DATA_KEY);
	return powers != NULL && powers->shield_up;
}

guint
lf_foes_count_summons(
	LfFoes  *self,
	LfEnemy *enemy
){
	LfEntityManager *entities;
	guint64 id;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_FOES(self), 0);
	g_return_val_if_fail(LF_IS_ENEMY(enemy), 0);

	entities = entities_of(self);
	if (entities == NULL)
		return 0;
	id = lf_entity_get_load_id(LF_ENTITY(enemy));
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) && lf_enemy_get_summoner(LF_ENEMY(entity)) == id)
			count++;
	}
	return count;
}

/* the minion a summoner of @level calls (its own kind when the catalog
 * lacks it) */
static gint
minion_for(gint level)
{
	if (level < 6)
		return 0;    /* rat */
	if (level < 12)
		return 6;    /* spider */
	if (level < 18)
		return 15;   /* skeletal warrior */
	return 17;       /* zombie */
}

static void
summon(
	LfFoes   *self,
	LfEnemy  *champion,
	Powers   *powers,
	LfEntity *player
){
	LfEntityManager *entities;
	LfEnemy *minion;
	gfloat feet[3];
	gfloat angle;

	entities = entities_of(self);
	if (entities == NULL)
		return;
	lf_entity_get_position(LF_ENTITY(champion), feet);
	/* spread round it, a quarter turn apart */
	angle = (gfloat)powers->summoned * (gfloat)G_PI * 0.5f;
	feet[0] += cosf(angle) * 1.5f;
	feet[2] += sinf(angle) * 1.5f;
	self->summoning = TRUE;
	minion = lf_entity_manager_spawn_enemy(entities, minion_for(lf_entity_get_level(LF_ENTITY(champion))), feet,
	                                       NULL);
	if (minion == NULL)
		minion = lf_entity_manager_spawn_enemy(entities, lf_enemy_get_mobile_id(champion), feet, NULL);
	self->summoning = FALSE;
	if (minion == NULL)
		return;
	powers->summoned++;
	lf_enemy_set_summoner(minion, lf_entity_get_load_id(LF_ENTITY(champion)));
	lf_enemy_set_hostile(minion, TRUE);
	if (lf_enemy_get_ai(minion) != NULL && player != NULL)
		lf_enemy_ai_set_target(lf_enemy_get_ai(minion), player);
	emit_power(self, champion, LF_FOE_AFFIX_SUMMONER);
}

/* a blink to the player's side, short of a wall between them */
static void
blink(
	LfFoes   *self,
	LfEnemy  *champion,
	LfEntity *player
){
	LfEntityManager *entities;
	LfCollisionWorld *collision;
	LfCollisionHit hit;
	gfloat from[3];
	gfloat to[3];
	gfloat dir[3];
	gfloat length;
	gfloat reach;

	lf_entity_get_position(player, from);
	lf_entity_get_position(LF_ENTITY(champion), to);
	dir[0] = to[0] - from[0];
	dir[1] = 0.0f;
	dir[2] = to[2] - from[2];
	length = sqrtf(dir[0] * dir[0] + dir[2] * dir[2]);
	if (length < 1e-3f) {
		dir[0] = 1.0f;
		dir[2] = 0.0f;
	} else {
		dir[0] /= length;
		dir[2] /= length;
	}
	reach = LF_FOES_TELEPORT_LANDING;
	entities = entities_of(self);
	collision = entities != NULL ? lf_entity_manager_get_collision_world(entities) : NULL;
	if (collision != NULL) {
		gfloat eye[3];

		eye[0] = from[0];
		eye[1] = from[1] + 1.0f;
		eye[2] = from[2];
		if (lf_collision_world_raycast(collision, eye, dir, reach, &hit))
			reach = MAX(hit.distance - 0.5f, 0.5f);
	}
	to[0] = from[0] + dir[0] * reach;
	to[1] = from[1];
	to[2] = from[2] + dir[2] * reach;
	lf_entity_set_position(LF_ENTITY(champion), to);
	emit_power(self, champion, LF_FOE_AFFIX_TELEPORTER);
}

/* one champion's powers for @delta seconds */
static void
run_powers(
	LfFoes   *self,
	LfEnemy  *champion,
	LfEntity *player,
	gdouble   delta
){
	Powers *powers;
	gboolean engaged;
	gboolean alive;
	gfloat distance;

	powers = powers_of(champion);
	alive = player != NULL && !lf_entity_is_dead(player);
	distance = alive ? distance_between(LF_ENTITY(champion), player) : G_MAXFLOAT;
	engaged = alive && lf_enemy_is_hostile(champion) && distance <= LF_FOES_ENGAGE_RANGE;

	/* --- shielding: up for the first seconds of every cycle of a fight --- */
	if (lf_enemy_has_affix(champion, LF_FOE_AFFIX_SHIELDING)) {
		gboolean up;

		if (engaged) {
			up = fmod(powers->shield_clock, LF_FOES_SHIELD_CYCLE) < LF_FOES_SHIELD_SECONDS;
			powers->shield_clock += delta;
		} else {
			up = FALSE;
			powers->shield_clock = 0.0;
		}
		if (up != powers->shield_up) {
			powers->shield_up = up;
			lf_foes_apply_look(self, champion);
			if (up)
				emit_power(self, champion, LF_FOE_AFFIX_SHIELDING);
		}
	}

	/* --- fire aura: a burn a second within reach, fighting or not --- */
	if (lf_enemy_has_affix(champion, LF_FOE_AFFIX_FIRE_AURA)) {
		powers->aura_clock += delta;
		if (powers->aura_clock >= LF_FOES_AURA_SECONDS) {
			powers->aura_clock = fmod(powers->aura_clock, LF_FOES_AURA_SECONDS);
			if (alive && distance <= LF_FOES_AURA_RANGE) {
				lf_entity_damage(player, 1 + lf_entity_get_level(LF_ENTITY(champion)) / 3,
				                 LF_DAMAGE_SOURCE_SPELL, LF_ENTITY(champion));
				emit_power(self, champion, LF_FOE_AFFIX_FIRE_AURA);
			}
		}
	}

	/* --- summoner: a minion every so often, two at a time --- */
	if (lf_enemy_has_affix(champion, LF_FOE_AFFIX_SUMMONER) && engaged) {
		powers->summon_clock += delta;
		if (powers->summon_clock >= LF_FOES_SUMMON_SECONDS) {
			powers->summon_clock -= LF_FOES_SUMMON_SECONDS;
			if (lf_foes_count_summons(self, champion) < LF_FOES_SUMMON_MAX)
				summon(self, champion, powers, player);
		}
	}

	/* --- teleporter: to the player's side when kept at a distance --- */
	if (lf_enemy_has_affix(champion, LF_FOE_AFFIX_TELEPORTER) && engaged) {
		powers->teleport_clock += delta;
		if (powers->teleport_clock >= LF_FOES_TELEPORT_SECONDS) {
			powers->teleport_clock = 0.0;
			if (distance > LF_FOES_TELEPORT_MIN_DISTANCE)
				blink(self, champion, player);
		}
	}
}

void
lf_foes_update(
	LfFoes  *self,
	gdouble  delta
){
	g_autoptr(GPtrArray) champions = NULL;
	LfEntityManager *entities;
	LfEntity *player;
	guint i;

	g_return_if_fail(LF_IS_FOES(self));

	entities = entities_of(self);
	if (entities == NULL || !isfinite(delta) || delta <= 0.0)
		return;
	/* the list may grow (summons) or shrink (an aura's kill) meanwhile */
	champions = g_ptr_array_new_with_free_func(g_object_unref);
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;

		entity = lf_entity_manager_get_entity(entities, i);
		if (LF_IS_ENEMY(entity) && !lf_entity_is_dead(entity) &&
		    lf_enemy_get_rank(LF_ENEMY(entity)) == LF_FOE_RANK_CHAMPION)
			g_ptr_array_add(champions, g_object_ref(entity));
	}
	player = player_of(self);
	for (i = 0; i < champions->len; i++) {
		LfEnemy *champion;

		champion = LF_ENEMY(g_ptr_array_index(champions, i));
		if (!lf_entity_is_dead(LF_ENTITY(champion)))
			run_powers(self, champion, player, delta);
	}
}

static gboolean
on_post_update(
	LfHookEvent *event,
	gpointer     user_data
){
	lf_foes_update(LF_FOES(user_data), lf_hook_event_get_double(event, "delta", 0.0));
	return FALSE;
}

/* =========================================================================
 * Queries
 * ========================================================================= */

guint
lf_foes_count_special(
	LfFoes    *self,
	LfFoeRank  rank
){
	LfEntityManager *entities;
	guint count;
	guint i;

	g_return_val_if_fail(LF_IS_FOES(self), 0);

	entities = entities_of(self);
	if (entities == NULL)
		return 0;
	count = 0;
	for (i = 0; i < lf_entity_manager_get_count(entities); i++) {
		LfEntity *entity;
		LfFoeRank own;

		entity = lf_entity_manager_get_entity(entities, i);
		if (!LF_IS_ENEMY(entity) || lf_entity_is_dead(entity))
			continue;
		own = lf_enemy_get_rank(LF_ENEMY(entity));
		if (own != LF_FOE_RANK_PLAIN && (rank == LF_FOE_RANK_PLAIN || own == rank))
			count++;
	}
	return count;
}

gchar *
lf_foes_describe(LfEnemy *enemy)
{
	g_autofree gchar *powers = NULL;
	LfFoeRank rank;

	g_return_val_if_fail(LF_IS_ENEMY(enemy), NULL);

	rank = lf_enemy_get_rank(enemy);
	if (rank == LF_FOE_RANK_ELITE)
		return g_strdup_printf("Elite %s", lf_enemy_get_kind_name(enemy));
	if (rank != LF_FOE_RANK_CHAMPION)
		return NULL;
	powers = lf_foe_affixes_describe(lf_enemy_get_affixes(enemy));
	return g_strdup_printf("Champion %s: %s", lf_enemy_get_kind_name(enemy), powers);
}

/* =========================================================================
 * Attach
 * ========================================================================= */

LfFoes *
lf_foes_attach(LfSession *session)
{
	LfFoes *self;

	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	self = lf_foes_get_for_session(session);
	if (self != NULL)
		return self;
	self = (LfFoes *)g_object_new(LF_TYPE_FOES, NULL);
	self->session = session;
	g_object_add_weak_pointer(G_OBJECT(session), (gpointer *)&self->session);
	g_object_set_data_full(G_OBJECT(session), FOES_DATA_KEY, self, g_object_unref);
	if (lf_session_get_hooks(session) != NULL) {
		self->hooks = (LfHookBus *)g_object_ref(lf_session_get_hooks(session));
		self->hook_ids[HOOK_SPAWNED] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_ENTITY_SPAWNED,
			LF_FOES_HOOK_OWNER, on_spawned, self, NULL, SPAWN_PRIORITY);
		self->hook_ids[HOOK_DAMAGE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_DAMAGE,
			LF_FOES_HOOK_OWNER, on_damage, self, NULL, DAMAGE_PRIORITY);
		self->hook_ids[HOOK_LOOT_EARLY] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOOT_GENERATED,
			LF_FOES_HOOK_OWNER, on_loot_early, self, NULL, LOOT_EARLY);
		self->hook_ids[HOOK_LOOT_LATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOOT_GENERATED,
			LF_FOES_HOOK_OWNER, on_loot_late, self, NULL, LOOT_LATE);
		self->hook_ids[HOOK_LOOT_TIER] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_LOOT_TIER,
			LF_FOES_HOOK_OWNER, on_loot_tier, self, NULL, LOOT_LATE);
		self->hook_ids[HOOK_POST_UPDATE] = lf_hook_bus_connect_full(self->hooks, LF_HOOK_POST_UPDATE,
			LF_FOES_HOOK_OWNER, on_post_update, self, NULL, 0);
	}
	return self;
}

LfFoes *
lf_foes_get_for_session(LfSession *session)
{
	g_return_val_if_fail(LF_IS_SESSION(session), NULL);

	return (LfFoes *)g_object_get_data(G_OBJECT(session), FOES_DATA_KEY);
}

LfSession *
lf_foes_get_session(LfFoes *self)
{
	g_return_val_if_fail(LF_IS_FOES(self), NULL);

	return self->session;
}
