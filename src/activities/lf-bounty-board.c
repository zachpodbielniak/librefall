/*
 * lf-bounty-board.c - the town bounty boards: kill and fetch bounties
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  Generation reads data/tables/bounties.yaml once; each
 * notice draws from its own LfRandom seeded by (seed, town, period,
 * slot, tier), so the notices of a town are the same on every board and
 * after every load.  See docs/activities/bounties.org.
 */

#include "librefall.h"
#include "activities/lf-activities-private.h"

G_DEFINE_ENUM_TYPE(LfBountyKind, lf_bounty_kind,
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_KIND_KILL, "kill"),
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_KIND_FETCH, "fetch"))

G_DEFINE_ENUM_TYPE(LfBountyState, lf_bounty_state,
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_STATE_POSTED, "posted"),
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_STATE_TAKEN, "taken"),
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_STATE_DONE, "done"),
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_STATE_CLAIMED, "claimed"),
	G_DEFINE_ENUM_VALUE(LF_BOUNTY_STATE_EXPIRED, "expired"))

/* the saved layout of one bounty */
#define BOUNTY_STATE_TYPE "(iiiiuuiiiiiiiiiuuss)"

/* =========================================================================
 * LfBounty
 * ========================================================================= */

static LfBounty *
bounty_new(void)
{
	LfBounty *self;

	self = g_new0(LfBounty, 1);
	self->ref_count = 1;
	self->mobile_id = -1;
	self->group = LF_ITEM_GROUP_NONE;
	return self;
}

LfBounty *
lf_bounty_ref(LfBounty *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

void
lf_bounty_unref(LfBounty *self)
{
	g_return_if_fail(self != NULL);
	if (!g_atomic_int_dec_and_test(&self->ref_count))
		return;
	g_free(self->target);
	g_free(self->issuer);
	g_free(self);
}

G_DEFINE_BOXED_TYPE(LfBounty, lf_bounty, lf_bounty_ref, lf_bounty_unref)

static LfBounty *
bounty_copy(const LfBounty *src)
{
	LfBounty *self;

	self = bounty_new();
	*self = *src;
	self->ref_count = 1;
	self->target = g_strdup(src->target);
	self->issuer = g_strdup(src->issuer);
	return self;
}

gchar *
lf_bounty_get_key(const LfBounty *self)
{
	g_return_val_if_fail(self != NULL, NULL);
	return g_strdup_printf("%d,%d:%u:%u", self->town_x, self->town_y, self->period, self->slot);
}

gchar *
lf_bounty_describe(const LfBounty *self)
{
	g_autofree gchar *what = NULL;

	g_return_val_if_fail(self != NULL, NULL);

	if (self->kind == LF_BOUNTY_KIND_KILL) {
		what = self->target != NULL ? g_strdup(self->target) : g_strdup_printf("enemy %d", self->mobile_id);
		if (self->state == LF_BOUNTY_STATE_POSTED)
			return g_strdup_printf("Kill %d %s - %d gold", self->count, what, self->gold);
		return g_strdup_printf("Kill %d %s (%d/%d) - %d gold", self->count, what, self->progress, self->count,
		                       self->gold);
	}
	what = self->target != NULL ? g_strdup(self->target)
	                            : g_strdup_printf("item %d.%d", (gint)self->group, self->group_index);
	return g_strdup_printf("Bring %d %s - %d gold", self->count, what, self->gold);
}

/* =========================================================================
 * The table
 * ========================================================================= */

typedef struct {
	gint    min_level;
	GArray *mobiles;       /* gint */
	gint    min_count;
	gint    max_count;
	gint    gold;
	gint    reputation;
} Tier;

typedef struct {
	gint group;
	gint index;
	gint min_count;
	gint max_count;
	gint gold;
} Fetch;

typedef struct {
	guint   slots;
	guint   period_days;
	guint   max_taken;
	guint   expire_days;
	gint    fetch_chance;
	GArray *tiers;         /* Tier */
	GArray *fetch;         /* Fetch */
} Table;

static Table *
table(void)
{
	static gsize once = 0;
	static Table *t = NULL;

	if (g_once_init_enter(&once)) {
		g_autoptr(GVariant) tiers = NULL;
		g_autoptr(GVariant) fetch = NULL;
		GVariant *data;
		Table *n;
		gsize i;

		n = g_new0(Table, 1);
		n->tiers = g_array_new(FALSE, TRUE, sizeof(Tier));
		n->fetch = g_array_new(FALSE, TRUE, sizeof(Fetch));
		data = lf_activities_table_data("bounties");
		if (data == NULL)
			g_critical("activities: the bounties table is missing");
		n->slots = (guint)CLAMP(lf_activities_table_int(data, "slots", 4), 1, 16);
		n->period_days = (guint)MAX(1, lf_activities_table_int(data, "period-days", 3));
		n->max_taken = (guint)MAX(1, lf_activities_table_int(data, "max-taken", 3));
		n->expire_days = (guint)MAX(1, lf_activities_table_int(data, "expire-days", 10));
		n->fetch_chance = (gint)lf_activities_table_int(data, "fetch-chance", 30);
		tiers = lf_activities_table_member(data, "tiers");
		fetch = lf_activities_table_member(data, "fetch");
		for (i = 0; i < lf_activities_table_length(tiers); i++) {
			g_autoptr(GVariant) row = lf_activities_table_element(tiers, i);
			g_autoptr(GVariant) mobiles = lf_activities_table_member(row, "mobiles");
			Tier tier;
			gsize m;

			tier.min_level = (gint)lf_activities_table_int(row, "min-level", 1);
			tier.min_count = (gint)MAX(1, lf_activities_table_int(row, "min-count", 1));
			tier.max_count = (gint)MAX(tier.min_count, lf_activities_table_int(row, "max-count", 1));
			tier.gold = (gint)lf_activities_table_int(row, "gold-per-kill", 10);
			tier.reputation = (gint)lf_activities_table_int(row, "reputation", 1);
			tier.mobiles = g_array_new(FALSE, FALSE, sizeof(gint));
			for (m = 0; m < lf_activities_table_length(mobiles); m++) {
				g_autoptr(GVariant) e = lf_activities_table_element(mobiles, m);

				if (e != NULL && g_variant_is_of_type(e, G_VARIANT_TYPE_INT64)) {
					gint id = (gint)g_variant_get_int64(e);

					g_array_append_val(tier.mobiles, id);
				}
			}
			if (tier.mobiles->len == 0) {
				g_array_unref(tier.mobiles);
				continue;
			}
			g_array_append_val(n->tiers, tier);
		}
		for (i = 0; i < lf_activities_table_length(fetch); i++) {
			g_autoptr(GVariant) row = lf_activities_table_element(fetch, i);
			Fetch f;

			f.group = (gint)lf_activities_table_int(row, "group", -1);
			f.index = (gint)lf_activities_table_int(row, "index", 0);
			f.min_count = (gint)MAX(1, lf_activities_table_int(row, "min-count", 1));
			f.max_count = (gint)MAX(f.min_count, lf_activities_table_int(row, "max-count", 1));
			f.gold = (gint)lf_activities_table_int(row, "gold-per-item", 10);
			if (f.group >= 0)
				g_array_append_val(n->fetch, f);
		}
		if (n->tiers->len == 0)
			g_critical("activities: the bounties table has no tier");
		t = n;
		g_once_init_leave(&once, 1);
	}
	return t;
}

guint
lf_bounty_board_tier(gint level)
{
	Table *t;
	guint tier;
	guint i;

	t = table();
	tier = 0;
	for (i = 0; i < t->tiers->len; i++)
		if (level >= g_array_index(t->tiers, Tier, i).min_level)
			tier = i;
	return tier;
}

guint
lf_bounty_board_get_slots(void)
{
	return table()->slots;
}

guint
lf_bounty_board_get_period_days(void)
{
	return table()->period_days;
}

guint
lf_bounty_board_get_max_taken(void)
{
	return table()->max_taken;
}

/* gold +/- 20 percent */
static gint
vary(
	LfRandom *random,
	gint      gold
){
	return MAX(1, gold * (80 + lf_random_range(random, 0, 41)) / 100);
}


GPtrArray *
lf_bounty_board_generate(
	guint64 seed,
	gint    town_x,
	gint    town_y,
	gint    region,
	guint   day,
	gint    level
){
	GPtrArray *out;
	Table *t;
	guint period;
	guint tier_index;
	guint slot;

	t = table();
	out = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bounty_unref);
	if (t->tiers->len == 0)
		return out;
	period = day / t->period_days;
	tier_index = lf_bounty_board_tier(level);
	for (slot = 0; slot < t->slots; slot++) {
		g_autoptr(LfRandom) random = NULL;
		const Tier *tier;
		LfBounty *b;
		guint64 town;

		/* one random source per notice: the same notice on every board */
		town = ((guint64)(guint32)town_x << 32) | (guint64)(guint32)town_y;
		random = lf_random_new(lf_activities_mix(seed ^ G_GUINT64_CONSTANT(0x626f756e7479), town,
		                                         ((guint64)period << 16) | ((guint64)slot << 8) | tier_index));
		tier = &g_array_index(t->tiers, Tier, tier_index);
		b = bounty_new();
		b->state = LF_BOUNTY_STATE_POSTED;
		b->town_x = town_x;
		b->town_y = town_y;
		b->region = region;
		b->period = period;
		b->slot = slot;
		b->level = MAX(level, 1);
		b->reputation = tier->reputation;

		/* --- fetch (never the first slot) or kill --- */
		if (slot > 0 && t->fetch->len > 0 && lf_random_range(random, 0, 100) < t->fetch_chance) {
			const Fetch *f;

			f = &g_array_index(t->fetch, Fetch, lf_random_range(random, 0, (gint)t->fetch->len));
			b->kind = LF_BOUNTY_KIND_FETCH;
			b->group = (LfItemGroup)f->group;
			b->group_index = f->index;
			b->count = f->min_count + lf_random_range(random, 0, f->max_count - f->min_count + 1);
			b->gold = vary(random, f->gold * b->count);
		} else {
			b->kind = LF_BOUNTY_KIND_KILL;
			b->mobile_id = g_array_index(tier->mobiles, gint, lf_random_range(random, 0, (gint)tier->mobiles->len));
			b->count = tier->min_count + lf_random_range(random, 0, tier->max_count - tier->min_count + 1);
			b->gold = vary(random, tier->gold * b->count);
		}
		b->issuer = lf_activities_invented_name(random, TRUE);
		g_ptr_array_add(out, b);
	}
	return out;
}

/* =========================================================================
 * LfBountyBoard
 * ========================================================================= */

struct _LfBountyBoard {
	GObject     parent_instance;

	GPtrArray  *taken;   /* LfBounty */
	GHashTable *keys;    /* notices taken before: key -> 1 */
};

G_DEFINE_FINAL_TYPE(LfBountyBoard, lf_bounty_board, G_TYPE_OBJECT)

static void
lf_bounty_board_finalize(GObject *object)
{
	LfBountyBoard *self;

	self = LF_BOUNTY_BOARD(object);
	g_ptr_array_unref(self->taken);
	g_hash_table_unref(self->keys);
	G_OBJECT_CLASS(lf_bounty_board_parent_class)->finalize(object);
}

static void
lf_bounty_board_class_init(LfBountyBoardClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_bounty_board_finalize;
}

static void
lf_bounty_board_init(LfBountyBoard *self)
{
	self->taken = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bounty_unref);
	self->keys = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

LfBountyBoard *
lf_bounty_board_new(void)
{
	return (LfBountyBoard *)g_object_new(LF_TYPE_BOUNTY_BOARD, NULL);
}

GPtrArray *
lf_bounty_board_get_taken(LfBountyBoard *self)
{
	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), NULL);
	return self->taken;
}

gboolean
lf_bounty_board_was_taken(
	LfBountyBoard  *self,
	const LfBounty *posted
){
	g_autofree gchar *key = NULL;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), FALSE);
	g_return_val_if_fail(posted != NULL, FALSE);

	key = lf_bounty_get_key(posted);
	return g_hash_table_contains(self->keys, key);
}

LfBounty *
lf_bounty_board_take(
	LfBountyBoard   *self,
	const LfBounty  *posted,
	guint            day,
	GError         **error
){
	LfBounty *b;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), NULL);
	g_return_val_if_fail(posted != NULL, NULL);

	if (lf_bounty_board_was_taken(self, posted)) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That notice has been taken already.");
		return NULL;
	}
	if (self->taken->len >= table()->max_taken) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "You already carry %u bounties.", table()->max_taken);
		return NULL;
	}
	b = bounty_copy(posted);
	b->state = LF_BOUNTY_STATE_TAKEN;
	b->progress = 0;
	b->taken_day = day;
	b->expires_day = day + table()->expire_days;
	g_ptr_array_add(self->taken, b);
	g_hash_table_add(self->keys, lf_bounty_get_key(posted));
	return b;
}

LfBounty *
lf_bounty_board_record_kill(
	LfBountyBoard *self,
	gint           mobile_id
){
	return lf_bounty_board_record_kill_in(self, mobile_id, -1);
}

LfBounty *
lf_bounty_board_record_kill_in(
	LfBountyBoard *self,
	gint           mobile_id,
	gint           region
){
	guint i;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), NULL);

	for (i = 0; i < self->taken->len; i++) {
		LfBounty *b;

		b = (LfBounty *)g_ptr_array_index(self->taken, i);
		if (b->kind != LF_BOUNTY_KIND_KILL || b->state != LF_BOUNTY_STATE_TAKEN || b->mobile_id != mobile_id)
			continue;
		if (region >= 0 && b->region != region)
			continue;
		b->progress++;
		if (b->progress >= b->count)
			b->state = LF_BOUNTY_STATE_DONE;
		return b;
	}
	return NULL;
}

guint
lf_bounty_board_expire(
	LfBountyBoard *self,
	guint          day
){
	guint n;
	guint i;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), 0);

	n = 0;
	for (i = self->taken->len; i > 0; i--) {
		LfBounty *b;

		b = (LfBounty *)g_ptr_array_index(self->taken, i - 1);
		if (b->state == LF_BOUNTY_STATE_TAKEN && day > b->expires_day) {
			b->state = LF_BOUNTY_STATE_EXPIRED;
			g_ptr_array_remove_index(self->taken, i - 1);
			n++;
		}
	}
	return n;
}

gboolean
lf_bounty_board_claim(
	LfBountyBoard  *self,
	LfBounty       *bounty,
	GError        **error
){
	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), FALSE);
	g_return_val_if_fail(bounty != NULL, FALSE);

	if (bounty->state != LF_BOUNTY_STATE_DONE) {
		g_set_error(error, LF_ERROR, LF_ERROR_NOT_ALLOWED, "That bounty is not done yet.");
		return FALSE;
	}
	bounty->state = LF_BOUNTY_STATE_CLAIMED;
	return g_ptr_array_remove(self->taken, bounty);
}

gboolean
lf_bounty_board_abandon(
	LfBountyBoard *self,
	LfBounty      *bounty
){
	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), FALSE);
	g_return_val_if_fail(bounty != NULL, FALSE);
	return g_ptr_array_remove(self->taken, bounty);
}

void
lf_bounty_board_clear(LfBountyBoard *self)
{
	g_return_if_fail(LF_IS_BOUNTY_BOARD(self));
	g_ptr_array_set_size(self->taken, 0);
	g_hash_table_remove_all(self->keys);
}

GVariant *
lf_bounty_board_save_state(LfBountyBoard *self)
{
	GVariantBuilder taken;
	GVariantBuilder keys;
	GVariantBuilder state;
	GHashTableIter iter;
	gpointer key;
	guint i;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), NULL);

	g_variant_builder_init(&taken, G_VARIANT_TYPE("a" BOUNTY_STATE_TYPE));
	for (i = 0; i < self->taken->len; i++) {
		const LfBounty *b = (const LfBounty *)g_ptr_array_index(self->taken, i);

		g_variant_builder_add(&taken, BOUNTY_STATE_TYPE, (gint32)b->kind, (gint32)b->state, (gint32)b->town_x,
		                      (gint32)b->town_y, (guint32)b->period, (guint32)b->slot, (gint32)b->region,
		                      (gint32)b->level, (gint32)b->mobile_id, (gint32)b->group, (gint32)b->group_index,
		                      (gint32)b->count, (gint32)b->progress, (gint32)b->gold, (gint32)b->reputation,
		                      (guint32)b->taken_day,
		                      (guint32)b->expires_day, b->issuer != NULL ? b->issuer : "",
		                      b->target != NULL ? b->target : "");
	}
	g_variant_builder_init(&keys, G_VARIANT_TYPE_STRING_ARRAY);
	g_hash_table_iter_init(&iter, self->keys);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_variant_builder_add(&keys, "s", (const gchar *)key);
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "taken", g_variant_builder_end(&taken));
	g_variant_builder_add(&state, "{sv}", "keys", g_variant_builder_end(&keys));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_bounty_board_restore_state(
	LfBountyBoard  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) taken = NULL;
	g_autoptr(GVariant) keys = NULL;
	g_autoptr(GPtrArray) list = NULL;
	GVariantIter iter;
	gint32 kind, st, x, y, region, level, mobile, group, index, count, progress, gold, reputation;
	guint32 period, slot, taken_day, expires;
	gchar *issuer;
	gchar *target;
	const gchar *key;
	gsize i;

	g_return_val_if_fail(LF_IS_BOUNTY_BOARD(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT)) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bounties: not a dictionary");
		return FALSE;
	}
	taken = g_variant_lookup_value(state, "taken", G_VARIANT_TYPE("a" BOUNTY_STATE_TYPE));
	keys = g_variant_lookup_value(state, "keys", G_VARIANT_TYPE_STRING_ARRAY);
	if (taken == NULL || keys == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bounties: \"taken\" or \"keys\" missing");
		return FALSE;
	}

	/* --- validate into a new list; only then replace --- */
	list = g_ptr_array_new_with_free_func((GDestroyNotify)lf_bounty_unref);
	g_variant_iter_init(&iter, taken);
	while (g_variant_iter_next(&iter, BOUNTY_STATE_TYPE, &kind, &st, &x, &y, &period, &slot, &region, &level, &mobile,
	                           &group, &index, &count, &progress, &gold, &reputation, &taken_day, &expires, &issuer, &target)) {
		/* BOUNTY_STATE_TYPE's "s" copies the strings: freed each round */
		g_autofree gchar *owned_issuer = issuer;
		g_autofree gchar *owned_target = target;
		LfBounty *b;

		if (kind < LF_BOUNTY_KIND_KILL || kind > LF_BOUNTY_KIND_FETCH || st < LF_BOUNTY_STATE_TAKEN ||
		    st > LF_BOUNTY_STATE_DONE || count < 1 || progress < 0 || progress > count || gold < 0) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "bounties: a bounty is out of range");
			return FALSE;
		}
		b = bounty_new();
		b->kind = (LfBountyKind)kind;
		b->state = (LfBountyState)st;
		b->town_x = x;
		b->town_y = y;
		b->period = period;
		b->slot = slot;
		b->region = region;
		b->level = level;
		b->mobile_id = mobile;
		b->group = (LfItemGroup)group;
		b->group_index = index;
		b->count = count;
		b->progress = progress;
		b->taken_day = taken_day;
		b->expires_day = expires;
		b->issuer = g_strdup(owned_issuer);
		b->target = owned_target[0] != '\0' ? g_strdup(owned_target) : NULL;
		b->gold = MAX(gold, 0);
		b->reputation = reputation;
		g_ptr_array_add(list, b);
	}

	g_ptr_array_set_size(self->taken, 0);
	for (i = 0; i < list->len; i++)
		g_ptr_array_add(self->taken, lf_bounty_ref((LfBounty *)g_ptr_array_index(list, i)));
	g_hash_table_remove_all(self->keys);
	g_variant_iter_init(&iter, keys);
	while (g_variant_iter_next(&iter, "&s", &key))
		g_hash_table_add(self->keys, g_strdup(key));
	return TRUE;
}
