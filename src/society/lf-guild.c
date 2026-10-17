/*
 * lf-guild.c - one guild, temple or order the player can deal with
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * U6.2 (m6-society).  Ports Daggerfall Unity's Game/Guilds: Guild (the
 * rank requirements, training, benefits), FightersGuild, MagesGuild,
 * ThievesGuild, DarkBrotherhood, Temple (the per-deity rank data and
 * special benefits), KnightlyOrder and NonMemberGuild (MIT License,
 * Copyright (C) 2009-2023 Daggerfall Workshop).  Instead of subclasses
 * the guild reads its kind's rows of data/tables/guilds.yaml when it is
 * created: the service ranks, the benefit ranks, the skills and, for a
 * temple, its deity's row (the guild's faction id; "default" for a
 * deity the table does not know).  Witches covens are service-only:
 * nobody joins them.
 */

#include "librefall.h"
#include "society/lf-society-private.h"
#include "society/lf-guild-private.h"

#include <string.h>

/* benefits a rank opens (LF_GUILD_RANK_NEVER: none) */
typedef struct {
	gint      hall_anytime;
	gint      library;
	gint      free_rooms;
	gint      free_ships;
	gint      healing;
	gboolean  can_rest;
	gboolean  reward_scale;
	gboolean  repair_scale;
	gboolean  cure_scale;
	gboolean  fast_travel;
	gboolean  deep_breath;
	gboolean  avoid_death;
	gboolean  never_expel;
} Benefits;

struct _LfGuild {
	GObject      parent_instance;

	LfGuildKind  kind;
	gint         faction_id;

	/* membership */
	gint         rank;               /* -1: not a member */
	guint32      last_rank_change;   /* classic minute */
	gint         flags;              /* knightly order armor / house */
	gint         region;             /* knightly order's region, -1 */

	/* the kind's rules (guilds.yaml) */
	gchar       *table_key;          /* "fighters-guild", temples "21" / "default" */
	gint         service_ranks[LF_GUILD_SERVICE_RECEIVE_HOUSE + 1];
	Benefits     benefits;
	GArray      *guild_skills;       /* LfSkill */
	GArray      *training_skills;    /* LfSkill */
	GArray      *rank_reputation;    /* gint, LF_GUILD_RANK_COUNT */
	GArray      *rank_skill_high;
	GArray      *rank_skill_low;
	gint         training_max;
	gint         member_cost;
	gint         non_member_cost;

	gchar       *titles[LF_GUILD_RANK_COUNT];
};

G_DEFINE_FINAL_TYPE(LfGuild, lf_guild, G_TYPE_OBJECT)

static void
lf_guild_finalize(GObject *object)
{
	LfGuild *self;
	guint i;

	self = LF_GUILD(object);
	g_free(self->table_key);
	g_clear_pointer(&self->guild_skills, g_array_unref);
	g_clear_pointer(&self->training_skills, g_array_unref);
	g_clear_pointer(&self->rank_reputation, g_array_unref);
	g_clear_pointer(&self->rank_skill_high, g_array_unref);
	g_clear_pointer(&self->rank_skill_low, g_array_unref);
	for (i = 0; i < LF_GUILD_RANK_COUNT; i++)
		g_free(self->titles[i]);
	G_OBJECT_CLASS(lf_guild_parent_class)->finalize(object);
}

static void
lf_guild_class_init(LfGuildClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_guild_finalize;
}

static void
lf_guild_init(LfGuild *self)
{
	self->kind = LF_GUILD_KIND_NONE;
	self->rank = -1;
	self->region = -1;
}

/* the guilds.yaml key of a kind ("none" for none) */
static const gchar *
kind_key(LfGuildKind kind)
{
	const gchar *nick;

	nick = lf_enum_to_nick(LF_TYPE_GUILD_KIND, (gint)kind);
	return nick != NULL ? nick : "none";
}

/* a table rank: -1 any, a number, or never when absent */
static gint
rank_or_never(
	GVariant    *row,
	const gchar *key
){
	return lf_society_variant_int(row, key, LF_GUILD_RANK_NEVER);
}

/*
 * load_temple:
 * Temple.CanAccessService: training, quests, donations and curing for
 * everyone; the rest by the deity's rank data.  Benefits: free healing
 * and the library from their ranks, the deity's special benefit.
 */
static void
load_temple(LfGuild *self)
{
	g_autofree gchar *path = NULL;
	g_autofree gchar *skills = NULL;
	g_autofree gchar *training = NULL;
	g_autoptr(GVariant) row = NULL;
	guint s;

	path = g_strdup_printf("temples/%d", self->faction_id);
	row = lf_society_table_node(NULL, "guilds", path);
	if (row == NULL) {
		row = lf_society_table_node(NULL, "guilds", "temples/default");
		self->table_key = g_strdup("default");
	} else {
		self->table_key = g_strdup_printf("%d", self->faction_id);
	}

	for (s = 0; s < G_N_ELEMENTS(self->service_ranks); s++) {
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_GUILD_SERVICE, (gint)s);
		self->service_ranks[s] = nick != NULL ? rank_or_never(row, nick) : LF_GUILD_RANK_NEVER;
	}
	self->service_ranks[LF_GUILD_SERVICE_TRAINING] = -1;
	self->service_ranks[LF_GUILD_SERVICE_QUESTS] = -1;
	self->service_ranks[LF_GUILD_SERVICE_DONATE] = -1;
	self->service_ranks[LF_GUILD_SERVICE_CURE_DISEASE] = -1;

	self->benefits.healing = rank_or_never(row, "healing");
	self->benefits.library = rank_or_never(row, "library");
	if (row != NULL) {
		gboolean flag;

		if (g_variant_lookup(row, "cure-scale", "b", &flag))
			self->benefits.cure_scale = flag;
		if (g_variant_lookup(row, "fast-travel", "b", &flag))
			self->benefits.fast_travel = flag;
		if (g_variant_lookup(row, "deep-breath", "b", &flag))
			self->benefits.deep_breath = flag;
		if (g_variant_lookup(row, "avoid-death", "b", &flag))
			self->benefits.avoid_death = flag;
	}

	skills = g_strdup_printf("temple-guild-skills/%s", self->table_key);
	training = g_strdup_printf("temple-training-skills/%s", self->table_key);
	self->guild_skills = lf_society_table_skills(NULL, "guilds", skills);
	self->training_skills = lf_society_table_skills(NULL, "guilds", training);
}

/* the other kinds: service-ranks/<kind>, benefits/<kind>, the skill lists */
static void
load_guild(LfGuild *self)
{
	g_autofree gchar *services_path = NULL;
	g_autofree gchar *benefits_path = NULL;
	g_autofree gchar *skills = NULL;
	g_autofree gchar *training = NULL;
	g_autoptr(GVariant) services = NULL;
	g_autoptr(GVariant) benefits = NULL;
	guint s;

	self->table_key = g_strdup(kind_key(self->kind));
	services_path = g_strdup_printf("service-ranks/%s", self->table_key);
	benefits_path = g_strdup_printf("benefits/%s", self->table_key);
	services = lf_society_table_node(NULL, "guilds", services_path);
	benefits = lf_society_table_node(NULL, "guilds", benefits_path);
	for (s = 0; s < G_N_ELEMENTS(self->service_ranks); s++) {
		const gchar *nick;

		nick = lf_enum_to_nick(LF_TYPE_GUILD_SERVICE, (gint)s);
		self->service_ranks[s] = nick != NULL ? rank_or_never(services, nick)
		                                      : LF_GUILD_RANK_NEVER;
	}

	self->benefits.hall_anytime = rank_or_never(benefits, "hall-anytime");
	self->benefits.library = rank_or_never(benefits, "library");
	self->benefits.free_rooms = rank_or_never(benefits, "free-rooms");
	self->benefits.free_ships = rank_or_never(benefits, "free-ships");
	if (benefits != NULL) {
		gboolean flag;

		if (g_variant_lookup(benefits, "can-rest", "b", &flag))
			self->benefits.can_rest = flag;
		if (g_variant_lookup(benefits, "reward-scale", "b", &flag))
			self->benefits.reward_scale = flag;
		if (g_variant_lookup(benefits, "repair-scale", "b", &flag))
			self->benefits.repair_scale = flag;
		if (g_variant_lookup(benefits, "never-expel", "b", &flag))
			self->benefits.never_expel = flag;
	}

	skills = g_strdup_printf("guild-skills/%s", self->table_key);
	training = g_strdup_printf("training-skills/%s", self->table_key);
	self->guild_skills = lf_society_table_skills(NULL, "guilds", skills);
	self->training_skills = lf_society_table_skills(NULL, "guilds", training);
}

LfGuild *
lf_guild_new(
	LfGuildKind kind,
	gint        faction_id
){
	LfGuild *self;

	self = (LfGuild *)g_object_new(LF_TYPE_GUILD, NULL);
	self->kind = kind;
	self->faction_id = faction_id;

	self->benefits.hall_anytime = LF_GUILD_RANK_NEVER;
	self->benefits.library = LF_GUILD_RANK_NEVER;
	self->benefits.free_rooms = LF_GUILD_RANK_NEVER;
	self->benefits.free_ships = LF_GUILD_RANK_NEVER;
	self->benefits.healing = LF_GUILD_RANK_NEVER;
	if (kind == LF_GUILD_KIND_TEMPLE)
		load_temple(self);
	else
		load_guild(self);

	self->rank_reputation = lf_society_table_ints(NULL, "guilds", "rank-reputation");
	self->rank_skill_high = lf_society_table_ints(NULL, "guilds", "rank-skill-high");
	self->rank_skill_low = lf_society_table_ints(NULL, "guilds", "rank-skill-low");
	self->training_max = lf_society_table_int(NULL, "guilds", "training/default-max", 50);
	self->member_cost = lf_society_table_int(NULL, "guilds", "training/member-cost", 100);
	self->non_member_cost = lf_society_table_int(NULL, "guilds", "training/non-member-cost", 400);
	return self;
}

LfGuildKind
lf_guild_get_kind(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), LF_GUILD_KIND_NONE);

	return self->kind;
}

gint
lf_guild_get_faction_id(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	return self->faction_id;
}

gboolean
lf_guild_is_member(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0;
}

gint
lf_guild_get_rank(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), -1);

	return self->rank;
}

guint32
lf_guild_get_last_rank_change(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	return self->rank >= 0 ? self->last_rank_change : 0u;
}

const gchar *
lf_guild_get_rank_title(
	LfGuild *self,
	gint     rank
){
	g_return_val_if_fail(LF_IS_GUILD(self), NULL);

	if (rank < 0)
		rank = self->rank;
	if (rank < 0 || rank >= LF_GUILD_RANK_COUNT)
		return NULL;
	return self->titles[rank];
}

gint
lf_guild_get_required_reputation(
	LfGuild *self,
	gint     rank
){
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	if (rank < 0 || (guint)rank >= self->rank_reputation->len)
		return 0;
	return g_array_index(self->rank_reputation, gint, rank);
}

gint
lf_guild_get_service_rank(
	LfGuild        *self,
	LfGuildService  service
){
	g_return_val_if_fail(LF_IS_GUILD(self), LF_GUILD_RANK_NEVER);

	if ((guint)service >= G_N_ELEMENTS(self->service_ranks))
		return LF_GUILD_RANK_NEVER;
	return self->service_ranks[service];
}

gboolean
lf_guild_offers_service(
	LfGuild        *self,
	LfGuildService  service
){
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return lf_guild_get_service_rank(self, service) != LF_GUILD_RANK_NEVER;
}

gboolean
lf_guild_can_access_service(
	LfGuild        *self,
	LfGuildService  service
){
	gint required;

	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	required = lf_guild_get_service_rank(self, service);
	return required != LF_GUILD_RANK_NEVER && required <= self->rank;
}

gboolean
lf_guild_can_access_library(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0 && self->benefits.library <= self->rank;
}

gboolean
lf_guild_can_rest(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0 && self->benefits.can_rest;
}

gboolean
lf_guild_hall_access_anytime(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0 && self->benefits.hall_anytime <= self->rank;
}

gboolean
lf_guild_free_healing(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0 && self->benefits.healing <= self->rank;
}

/* the fighters guild's and Arkay's fixed point scale: ((10 +- rank) << 8) / 10 */
static gint
scale_by_rank(
	gint value,
	gint tenths
){
	return (((tenths << 8) / 10) * value) >> 8;
}

gint
lf_guild_alter_reward(
	LfGuild *self,
	gint     reward
){
	g_return_val_if_fail(LF_IS_GUILD(self), reward);

	if (self->rank < 0 || !self->benefits.reward_scale)
		return reward;
	return scale_by_rank(reward, 10 + self->rank);
}

gint
lf_guild_reduced_repair_cost(
	LfGuild *self,
	gint     price
){
	g_return_val_if_fail(LF_IS_GUILD(self), price);

	if (self->rank < 0 || !self->benefits.repair_scale)
		return price;
	return scale_by_rank(price, 10 - self->rank);
}

/* no guild of the base game reduces identification (Guild.ReducedIdentifyCost) */
gint
lf_guild_reduced_identify_cost(
	LfGuild *self,
	gint     price
){
	g_return_val_if_fail(LF_IS_GUILD(self), price);

	return price;
}

gint
lf_guild_reduced_cure_cost(
	LfGuild *self,
	gint     price
){
	g_return_val_if_fail(LF_IS_GUILD(self), price);

	if (self->rank < 0 || !self->benefits.cure_scale)
		return price;
	return scale_by_rank(price, 10 - self->rank);
}

gboolean
lf_guild_free_tavern_rooms(
	LfGuild *self,
	gint     region
){
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	if (self->rank < 0 || self->kind != LF_GUILD_KIND_KNIGHTLY_ORDER)
		return FALSE;
	return self->benefits.free_rooms <= self->rank || (self->region >= 0 && self->region == region);
}

gboolean
lf_guild_free_ship_travel(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->rank >= 0 && self->benefits.free_ships <= self->rank;
}

gint
lf_guild_fast_travel(
	LfGuild *self,
	gint     duration
){
	g_return_val_if_fail(LF_IS_GUILD(self), duration);

	if (self->rank < 0 || !self->benefits.fast_travel)
		return duration;
	return (gint)(((95.0f - (gfloat)self->rank) / 100.0f) * (gfloat)duration);
}

gint
lf_guild_deep_breath(
	LfGuild *self,
	gint     duration
){
	g_return_val_if_fail(LF_IS_GUILD(self), duration);

	if (self->rank < 0 || !self->benefits.deep_breath)
		return duration;
	return (gint)(((10.0f + (gfloat)self->rank) / 10.0f) * (gfloat)duration);
}

gint
lf_guild_get_avoid_death_chance(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	if (self->rank < 0 || !self->benefits.avoid_death)
		return 0;
	return self->rank * 2;
}

GArray *
lf_guild_get_guild_skills(LfGuild *self)
{
	GArray *copy;

	g_return_val_if_fail(LF_IS_GUILD(self), NULL);

	copy = g_array_new(FALSE, FALSE, sizeof(LfSkill));
	g_array_append_vals(copy, self->guild_skills->data, self->guild_skills->len);
	return copy;
}

GArray *
lf_guild_get_training_skills(LfGuild *self)
{
	GArray *copy;

	g_return_val_if_fail(LF_IS_GUILD(self), NULL);

	copy = g_array_new(FALSE, FALSE, sizeof(LfSkill));
	g_array_append_vals(copy, self->training_skills->data, self->training_skills->len);
	return copy;
}

gint
lf_guild_get_training_max(
	LfGuild *self,
	LfSkill  skill
){
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	(void)skill;
	return self->training_max;
}

gint
lf_guild_get_training_price(
	LfGuild *self,
	gint     level
){
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	return (self->rank >= 0 ? self->member_cost : self->non_member_cost) * MAX(level, 1);
}

/*
 * count_skills:
 * CalculateNumHighLowSkills: how many guild skills reach @rank's high
 * requirement, and how many of the rest its low one.
 */
static void
count_skills(
	LfGuild  *self,
	LfEntity *player,
	gint      rank,
	gint     *high,
	gint     *low
){
	gint high_req;
	gint low_req;
	guint i;

	*high = 0;
	*low = 0;
	if (player == NULL || rank < 0 || (guint)rank >= self->rank_skill_high->len ||
	    (guint)rank >= self->rank_skill_low->len)
		return;
	high_req = g_array_index(self->rank_skill_high, gint, rank);
	low_req = g_array_index(self->rank_skill_low, gint, rank);
	for (i = 0; i < self->guild_skills->len; i++) {
		gint value;

		value = lf_society_permanent_skill(player, g_array_index(self->guild_skills, LfSkill, i));
		if (value >= high_req)
			(*high)++;
		else if (value >= low_req)
			(*low)++;
	}
}

gboolean
lf_guild_get_skill_requirements(
	LfGuild *self,
	gint     rank,
	gint    *high,
	gint    *low
){
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	if (rank < 0 || (guint)rank >= self->rank_skill_high->len || (guint)rank >= self->rank_skill_low->len)
		return FALSE;
	if (high != NULL)
		*high = g_array_index(self->rank_skill_high, gint, rank);
	if (low != NULL)
		*low = g_array_index(self->rank_skill_low, gint, rank);
	return TRUE;
}

gint
lf_guild_calculate_rank(
	LfGuild  *self,
	LfEntity *player,
	gint      reputation
){
	gint high;
	gint low;
	gint r;
	gint ranks;

	g_return_val_if_fail(LF_IS_GUILD(self), -1);

	if (reputation < 0)
		return self->benefits.never_expel ? 0 : -1;
	ranks = (gint)MIN(self->rank_reputation->len, (guint)LF_GUILD_RANK_COUNT);
	for (r = 0; r < ranks; r++) {
		count_skills(self, player, r, &high, &low);
		if (reputation < g_array_index(self->rank_reputation, gint, r) || high < 1 ||
		    low + high < 2)
			break;
	}
	r--;
	if (r < 0 && self->benefits.never_expel)
		return 0;
	return r;
}

gboolean
lf_guild_is_eligible(
	LfGuild  *self,
	LfEntity *player,
	gint      reputation
){
	gint high;
	gint low;

	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	if (self->kind == LF_GUILD_KIND_NONE || self->kind == LF_GUILD_KIND_WITCHES_COVEN)
		return FALSE;
	count_skills(self, player, 0, &high, &low);
	return reputation >= lf_guild_get_required_reputation(self, 0) && high > 0 && low + high > 1;
}

/* --- private --- */

void
lf_guild_set_membership(
	LfGuild *self,
	gint     rank,
	guint32  last_rank_change
){
	g_return_if_fail(LF_IS_GUILD(self));

	self->rank = CLAMP(rank, -1, LF_GUILD_RANK_COUNT - 1);
	self->last_rank_change = self->rank >= 0 ? last_rank_change : 0u;
	if (self->rank < 0)
		self->flags = 0;
}

void
lf_guild_set_titles(
	LfGuild             *self,
	const gchar * const *titles
){
	guint i;

	g_return_if_fail(LF_IS_GUILD(self));

	for (i = 0; i < LF_GUILD_RANK_COUNT; i++) {
		g_free(self->titles[i]);
		self->titles[i] = titles != NULL ? g_strdup(titles[i]) : NULL;
	}
}

void
lf_guild_set_region(
	LfGuild *self,
	gint     region
){
	g_return_if_fail(LF_IS_GUILD(self));

	self->region = region;
}

gint
lf_guild_get_flags(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	return self->flags;
}

void
lf_guild_set_flags(
	LfGuild *self,
	gint     flags
){
	g_return_if_fail(LF_IS_GUILD(self));

	self->flags = flags;
}

guint
lf_guild_get_text_id(
	LfGuild     *self,
	const gchar *key
){
	g_autofree gchar *path = NULL;
	gint id;

	g_return_val_if_fail(LF_IS_GUILD(self), 0);
	g_return_val_if_fail(key != NULL, 0);

	/* a temple's welcome lives in its deity's row */
	if (self->kind == LF_GUILD_KIND_TEMPLE && strcmp(key, "welcome") == 0) {
		path = g_strdup_printf("temples/%s/welcome", self->table_key);
		id = lf_society_table_int(NULL, "guilds", path, 0);
		return id > 0 ? (guint)id : 0u;
	}
	path = g_strdup_printf("guild-texts/%s/%s", kind_key(self->kind), key);
	id = lf_society_table_int(NULL, "guilds", path, 0);
	return id > 0 ? (guint)id : 0u;
}

/*
 * lf_guild_get_promotion_text:
 * TokensPromotion: the temples' rank data (the highest rank, then the
 * first service the rank opens, else the deity's record), the other
 * guilds' rank overrides, else the guild's record.
 */
guint
lf_guild_get_promotion_text(
	LfGuild *self,
	gint     rank
){
	g_autofree gchar *path = NULL;
	gint id;

	g_return_val_if_fail(LF_IS_GUILD(self), 0);

	if (self->kind == LF_GUILD_KIND_TEMPLE) {
		static const gchar *const services[] = {
			"library", "healing", "buy-potions", "make-potions", "buy-magic-items",
			"make-magic-items", "buy-spells", "make-spells", "buy-soulgems", "daedra-summoning"
		};
		g_autoptr(GVariant) row = NULL;
		g_autofree gchar *row_path = NULL;
		guint i;

		if (rank == LF_GUILD_RANK_COUNT - 1) {
			id = lf_society_table_int(NULL, "guilds", "guild-texts/temple/highest", 0);
			return id > 0 ? (guint)id : 0u;
		}
		row_path = g_strdup_printf("temples/%s", self->table_key);
		row = lf_society_table_node(NULL, "guilds", row_path);
		for (i = 0; i < G_N_ELEMENTS(services); i++) {
			if (lf_society_variant_int(row, services[i], LF_GUILD_RANK_NEVER) == rank) {
				g_autofree gchar *promotion = NULL;

				promotion = g_strdup_printf("temple-promotions/%s", services[i]);
				id = lf_society_table_int(NULL, "guilds", promotion, 0);
				return id > 0 ? (guint)id : 0u;
			}
		}
		id = lf_society_variant_int(row, "promotion", 0);
		return id > 0 ? (guint)id : 0u;
	}
	path = g_strdup_printf("promotion-ranks/%s/%d", kind_key(self->kind), rank);
	id = lf_society_table_int(NULL, "guilds", path, 0);
	if (id > 0)
		return (guint)id;
	return lf_guild_get_text_id(self, "promotion");
}

gint
lf_guild_get_deity_description(LfGuild *self)
{
	g_autofree gchar *path = NULL;

	g_return_val_if_fail(LF_IS_GUILD(self), -1);

	if (self->kind != LF_GUILD_KIND_TEMPLE)
		return -1;
	path = g_strdup_printf("temples/%s/description", self->table_key);
	return lf_society_table_int(NULL, "guilds", path, -1);
}

gboolean
lf_guild_never_expels(LfGuild *self)
{
	g_return_val_if_fail(LF_IS_GUILD(self), FALSE);

	return self->benefits.never_expel;
}
