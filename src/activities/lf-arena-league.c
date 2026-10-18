/*
 * lf-arena-league.c - the offline arena league of the big cities
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M13 unit U13.9.  The ladder is ranks + 1 places: the champions and the
 * player (a NULL place).  A challenge is always one place up, so a win
 * swaps the two.  See docs/activities/arena.org.
 */

#include "librefall.h"
#include "activities/lf-activities-private.h"

#define MAX_RANKS (50)

typedef struct {
	guint   ranks;
	gint    entry_fee;
	gint    base_purse;
	gint    purse_per_rank;
	gint    level_bonus;
	gint    health_per_level;
	gint64  mobiles[MAX_RANKS];
	guint   n_mobiles;
	gchar **titles;
} Table;

static Table *
table(void)
{
	static gsize once = 0;
	static Table *t = NULL;

	if (g_once_init_enter(&once)) {
		g_autoptr(GVariant) mobiles = NULL;
		g_autoptr(GVariant) titles = NULL;
		GVariant *data;
		Table *n;
		gsize i;

		n = g_new0(Table, 1);
		data = lf_activities_table_data("arena-league");
		if (data == NULL)
			g_critical("activities: the arena-league table is missing");
		n->ranks = (guint)CLAMP(lf_activities_table_int(data, "ranks", 10), 1, MAX_RANKS);
		n->entry_fee = (gint)MAX(0, lf_activities_table_int(data, "entry-fee", 25));
		n->base_purse = (gint)lf_activities_table_int(data, "base-purse", 50);
		n->purse_per_rank = (gint)lf_activities_table_int(data, "purse-per-rank", 60);
		n->level_bonus = (gint)lf_activities_table_int(data, "level-bonus", 6);
		n->health_per_level = (gint)lf_activities_table_int(data, "health-per-level", 8);
		mobiles = lf_activities_table_member(data, "mobiles");
		for (i = 0; i < lf_activities_table_length(mobiles) && n->n_mobiles < MAX_RANKS; i++) {
			g_autoptr(GVariant) e = lf_activities_table_element(mobiles, i);

			if (e != NULL && g_variant_is_of_type(e, G_VARIANT_TYPE_INT64))
				n->mobiles[n->n_mobiles++] = g_variant_get_int64(e);
		}
		if (n->n_mobiles == 0)
			n->mobiles[n->n_mobiles++] = 7;
		titles = lf_activities_table_member(data, "titles");
		n->titles = lf_activities_table_strv(titles);
		t = n;
		g_once_init_leave(&once, 1);
	}
	return t;
}

struct _LfArenaLeague {
	GObject    parent_instance;

	GPtrArray *ladder;     /* LfArenaChampion or NULL (the player), best first */
	guint      wins;
	guint      losses;
};

G_DEFINE_FINAL_TYPE(LfArenaLeague, lf_arena_league, G_TYPE_OBJECT)

static void
champion_free(gpointer data)
{
	LfArenaChampion *c;

	c = (LfArenaChampion *)data;
	if (c == NULL)
		return;
	g_free(c->name);
	g_free(c);
}

static void
lf_arena_league_finalize(GObject *object)
{
	g_ptr_array_unref(LF_ARENA_LEAGUE(object)->ladder);
	G_OBJECT_CLASS(lf_arena_league_parent_class)->finalize(object);
}

static void
lf_arena_league_class_init(LfArenaLeagueClass *klass)
{
	G_OBJECT_CLASS(klass)->finalize = lf_arena_league_finalize;
}

static void
lf_arena_league_init(LfArenaLeague *self)
{
	self->ladder = g_ptr_array_new_with_free_func(champion_free);
}

/* re-numbers every place after a change */
static void
renumber(LfArenaLeague *self)
{
	guint i;

	for (i = 0; i < self->ladder->len; i++) {
		LfArenaChampion *c;

		c = (LfArenaChampion *)g_ptr_array_index(self->ladder, i);
		if (c != NULL)
			c->rank = i + 1;
	}
}

void
lf_arena_league_reset(
	LfArenaLeague *self,
	guint64        seed
){
	g_autoptr(LfRandom) random = NULL;
	Table *t;
	guint rank;

	g_return_if_fail(LF_IS_ARENA_LEAGUE(self));

	t = table();
	random = lf_random_new(lf_activities_mix(seed, G_GUINT64_CONSTANT(0x6172656e61), 0));
	g_ptr_array_set_size(self->ladder, 0);
	for (rank = 1; rank <= t->ranks; rank++) {
		g_autofree gchar *name = NULL;
		LfArenaChampion *c;
		guint from_bottom;

		/* the mobiles list runs weakest first: the last rank fights as
		 * the first entry */
		from_bottom = t->ranks - rank;
		name = lf_activities_invented_name(random, FALSE);
		c = g_new0(LfArenaChampion, 1);
		c->rank = rank;
		c->mobile_id = (gint)t->mobiles[MIN(from_bottom, t->n_mobiles - 1)];
		c->name = g_strdup_printf("%s %s", name, lf_activities_pick(t->titles, random));
		g_ptr_array_add(self->ladder, c);
	}
	g_ptr_array_add(self->ladder, NULL);
	self->wins = 0;
	self->losses = 0;
}

LfArenaLeague *
lf_arena_league_new(guint64 seed)
{
	LfArenaLeague *self;

	self = (LfArenaLeague *)g_object_new(LF_TYPE_ARENA_LEAGUE, NULL);
	lf_arena_league_reset(self, seed);
	return self;
}

guint
lf_arena_league_get_ranks(LfArenaLeague *self)
{
	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), 0);
	return self->ladder->len - 1;
}

const LfArenaChampion *
lf_arena_league_get_champion(
	LfArenaLeague *self,
	guint          rank
){
	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), NULL);
	if (rank < 1 || rank > self->ladder->len)
		return NULL;
	return (const LfArenaChampion *)g_ptr_array_index(self->ladder, rank - 1);
}

guint
lf_arena_league_get_player_rank(LfArenaLeague *self)
{
	guint i;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), 0);
	for (i = 0; i < self->ladder->len; i++)
		if (g_ptr_array_index(self->ladder, i) == NULL)
			return i + 1;
	return self->ladder->len;
}

const LfArenaChampion *
lf_arena_league_get_opponent(LfArenaLeague *self)
{
	guint rank;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), NULL);
	rank = lf_arena_league_get_player_rank(self);
	if (rank <= 1)
		return NULL;
	return lf_arena_league_get_champion(self, rank - 1);
}

gint
lf_arena_league_opponent_level(
	LfArenaLeague *self,
	gint           player_level
){
	const LfArenaChampion *c;
	guint ranks;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), 0);
	c = lf_arena_league_get_opponent(self);
	if (c == NULL)
		return 0;
	ranks = lf_arena_league_get_ranks(self);
	return MAX(player_level, 1) + table()->level_bonus * (gint)(ranks - c->rank + 1) / (gint)MAX(ranks, 1u);
}

gint
lf_arena_league_health_percent(
	gint opponent_level,
	gint enemy_level
){
	return 100 + table()->health_per_level * MAX(0, opponent_level - enemy_level);
}

gint
lf_arena_league_get_purse(
	LfArenaLeague *self,
	guint          rank
){
	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), 0);
	if (rank < 1 || rank > lf_arena_league_get_ranks(self))
		return 0;
	return table()->base_purse + table()->purse_per_rank * (gint)(lf_arena_league_get_ranks(self) - rank + 1);
}

gint
lf_arena_league_get_entry_fee(void)
{
	return table()->entry_fee;
}

gint
lf_arena_league_record_win(LfArenaLeague *self)
{
	guint rank;
	gpointer above;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), 0);

	rank = lf_arena_league_get_player_rank(self);
	if (rank <= 1)
		return 0;
	/* the opponent steps down into the player's place */
	above = self->ladder->pdata[rank - 2];
	self->ladder->pdata[rank - 2] = NULL;
	self->ladder->pdata[rank - 1] = above;
	renumber(self);
	self->wins++;
	return lf_arena_league_get_purse(self, rank - 1);
}

void
lf_arena_league_record_loss(LfArenaLeague *self)
{
	LfArenaChampion *c;

	g_return_if_fail(LF_IS_ARENA_LEAGUE(self));
	c = (LfArenaChampion *)lf_arena_league_get_opponent(self);
	if (c != NULL)
		c->wins++;
	self->losses++;
}

void
lf_arena_league_get_record(
	LfArenaLeague *self,
	guint         *out_wins,
	guint         *out_losses
){
	g_return_if_fail(LF_IS_ARENA_LEAGUE(self));
	if (out_wins != NULL)
		*out_wins = self->wins;
	if (out_losses != NULL)
		*out_losses = self->losses;
}

GVariant *
lf_arena_league_save_state(LfArenaLeague *self)
{
	GVariantBuilder champions;
	GVariantBuilder state;
	guint i;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), NULL);

	g_variant_builder_init(&champions, G_VARIANT_TYPE("a(sii)"));
	for (i = 0; i < self->ladder->len; i++) {
		const LfArenaChampion *c = (const LfArenaChampion *)g_ptr_array_index(self->ladder, i);

		if (c != NULL)
			g_variant_builder_add(&champions, "(sii)", c->name, (gint32)c->mobile_id, (gint32)c->wins);
	}
	g_variant_builder_init(&state, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&state, "{sv}", "rank", g_variant_new_uint32(lf_arena_league_get_player_rank(self)));
	g_variant_builder_add(&state, "{sv}", "wins", g_variant_new_uint32(self->wins));
	g_variant_builder_add(&state, "{sv}", "losses", g_variant_new_uint32(self->losses));
	g_variant_builder_add(&state, "{sv}", "champions", g_variant_builder_end(&champions));
	return g_variant_ref_sink(g_variant_builder_end(&state));
}

gboolean
lf_arena_league_restore_state(
	LfArenaLeague  *self,
	GVariant       *state,
	GError        **error
){
	g_autoptr(GVariant) champions = NULL;
	g_autoptr(GPtrArray) ladder = NULL;
	GVariantIter iter;
	const gchar *name;
	gint32 mobile;
	gint32 wins;
	guint32 rank;
	guint32 player_wins;
	guint32 player_losses;
	guint i;

	g_return_val_if_fail(LF_IS_ARENA_LEAGUE(self), FALSE);
	g_return_val_if_fail(state != NULL, FALSE);

	if (!g_variant_is_of_type(state, G_VARIANT_TYPE_VARDICT) || !g_variant_lookup(state, "rank", "u", &rank) ||
	    !g_variant_lookup(state, "wins", "u", &player_wins) ||
	    !g_variant_lookup(state, "losses", "u", &player_losses) ||
	    (champions = g_variant_lookup_value(state, "champions", G_VARIANT_TYPE("a(sii)"))) == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "arena: \"rank\", \"wins\", \"losses\" or "
		            "\"champions\" missing");
		return FALSE;
	}
	if (g_variant_n_children(champions) == 0 || rank < 1 || rank > g_variant_n_children(champions) + 1) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "arena: the rank %u is out of range", rank);
		return FALSE;
	}
	ladder = g_ptr_array_new_with_free_func(champion_free);
	g_variant_iter_init(&iter, champions);
	while (g_variant_iter_next(&iter, "(&sii)", &name, &mobile, &wins)) {
		LfArenaChampion *c;

		if ((guint)ladder->len + 1 == rank)
			g_ptr_array_add(ladder, NULL);
		c = g_new0(LfArenaChampion, 1);
		c->name = g_strdup(name);
		c->mobile_id = mobile;
		c->wins = (guint)MAX(wins, 0);
		g_ptr_array_add(ladder, c);
	}
	if (ladder->len < rank)
		g_ptr_array_add(ladder, NULL);
	g_ptr_array_set_size(self->ladder, 0);
	for (i = 0; i < ladder->len; i++)
		g_ptr_array_add(self->ladder, g_steal_pointer(&ladder->pdata[i]));
	renumber(self);
	self->wins = player_wins;
	self->losses = player_losses;
	return TRUE;
}
