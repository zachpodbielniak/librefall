/*
 * lf-delve-rules.c - the rules of delves: tiers, affixes, layouts, the
 *                    week, keys, the journey and the companion
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M12 unit U12.5 (docs/delves/delves.org).  The delve shape follows
 * World of Warcraft's delves by their behaviour (no code, data or text
 * of it): short runs, eleven tiers, the week's affixes, a bountiful
 * delve with a key-locked coffer, a companion that levels with use and a
 * journey.  The layouts re-derive Daggerfall Unity's
 * MapsFile.GenerateSmallerDungeon idea (one interior block closed by
 * border blocks, MIT) and Daggerfall Online's medium dungeons (more
 * interior blocks, never one block twice while others are left;
 * world/smallerDungeons.js, MIT) by their descriptions; no code copied.
 * Every number here is librefall's own.
 */

#include "librefall.h"

#include <math.h>
#include <string.h>

G_DEFINE_ENUM_TYPE(LfDelveLayoutKind, lf_delve_layout_kind,
	G_DEFINE_ENUM_VALUE(LF_DELVE_LAYOUT_KIND_SUBSET, "subset"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_LAYOUT_KIND_GENERATED, "generated"))

G_DEFINE_ENUM_TYPE(LfDelveAffix, lf_delve_affix,
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_CHAMPIONS, "champions"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_FIRE_AURA, "fire-aura"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_DARKNESS, "darkness"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_FORTIFIED, "fortified"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_FRENZIED, "frenzied"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_AFFIX_SWIFT, "swift"))

G_DEFINE_ENUM_TYPE(LfDelveRole, lf_delve_role,
	G_DEFINE_ENUM_VALUE(LF_DELVE_ROLE_HEALER, "healer"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_ROLE_TANK, "tank"),
	G_DEFINE_ENUM_VALUE(LF_DELVE_ROLE_DAMAGE, "damage"))

/* =========================================================================
 * Tiers
 * ========================================================================= */

/* the tier table, tier 1 first (docs/delves/delves.org "Tiers") */
static const LfDelveTier tiers[LF_DELVE_MAX_TIER] = {
	/* tier offset health damage elite champ ilvl  reward               pcs gold  jxp  cxp aff */
	{  1,   -2,   0.80,  0.80,    0,    0,   5, LF_ITEM_TIER_UNCOMMON, 1,  50, 100,  80, 0 },
	{  2,   -1,   0.90,  0.90,   20,    0,  10, LF_ITEM_TIER_UNCOMMON, 1, 100, 125, 100, 0 },
	{  3,    0,   1.00,  1.00,   40,   10,  15, LF_ITEM_TIER_UNCOMMON, 1, 150, 150, 120, 0 },
	{  4,    1,   1.15,  1.10,   60,   20,  20, LF_ITEM_TIER_RARE,     1, 200, 175, 140, 1 },
	{  5,    2,   1.30,  1.20,   80,   30,  25, LF_ITEM_TIER_RARE,     2, 250, 200, 160, 1 },
	{  6,    3,   1.50,  1.35,  100,   40,  30, LF_ITEM_TIER_RARE,     2, 300, 225, 180, 1 },
	{  7,    4,   1.75,  1.50,  130,   55,  36, LF_ITEM_TIER_RARE,     2, 350, 250, 200, 1 },
	{  8,    5,   2.00,  1.65,  160,   70,  42, LF_ITEM_TIER_EPIC,     2, 400, 275, 220, 2 },
	{  9,    6,   2.40,  1.85,  200,   90,  50, LF_ITEM_TIER_EPIC,     3, 450, 300, 240, 2 },
	{ 10,    8,   2.80,  2.05,  240,  110,  58, LF_ITEM_TIER_EPIC,     3, 500, 325, 260, 2 },
	{ 11,   10,   3.30,  2.30,  280,  130,  66, LF_ITEM_TIER_EPIC,     3, 550, 350, 280, 2 }
};

void
lf_delve_tier_get(
	gint         tier,
	LfDelveTier *out
){
	g_return_if_fail(out != NULL);

	*out = tiers[CLAMP(tier, LF_DELVE_MIN_TIER, LF_DELVE_MAX_TIER) - 1];
}

gint
lf_delve_tier_foe_level(
	gint tier,
	gint player_level,
	gint base_level
){
	LfDelveTier row;

	lf_delve_tier_get(tier, &row);
	return CLAMP(MAX(base_level, player_level + row.level_offset), 1, 100);
}

gdouble
lf_delve_party_health_scale(guint party)
{
	return 1.0 + 0.6 * (gdouble)(CLAMP(party, 1u, (guint)LF_DELVE_MAX_PARTY) - 1u);
}

gdouble
lf_delve_foe_health_scale(
	gint     tier,
	guint    party,
	guint    affixes,
	gboolean keeper
){
	LfDelveTier row;
	gdouble scale;

	lf_delve_tier_get(tier, &row);
	scale = row.health_scale * lf_delve_party_health_scale(party);
	if ((affixes & (1u << LF_DELVE_AFFIX_FORTIFIED)) != 0)
		scale *= 1.25;
	if (keeper)
		scale *= 2.0;
	return scale;
}

gdouble
lf_delve_foe_damage_scale(
	gint  tier,
	guint affixes
){
	LfDelveTier row;
	gdouble scale;

	lf_delve_tier_get(tier, &row);
	scale = row.damage_scale;
	if ((affixes & (1u << LF_DELVE_AFFIX_FRENZIED)) != 0)
		scale *= 1.2;
	return scale;
}

/* =========================================================================
 * Affixes and the week
 * ========================================================================= */

const gchar *
lf_delve_affix_get_name(LfDelveAffix affix)
{
	switch (affix) {
	case LF_DELVE_AFFIX_CHAMPIONS:
		return "Champions";
	case LF_DELVE_AFFIX_FIRE_AURA:
		return "Fire Aura";
	case LF_DELVE_AFFIX_DARKNESS:
		return "Darkness";
	case LF_DELVE_AFFIX_FORTIFIED:
		return "Fortified";
	case LF_DELVE_AFFIX_FRENZIED:
		return "Frenzied";
	case LF_DELVE_AFFIX_SWIFT:
		return "Swift";
	default:
		return "?";
	}
}

gchar *
lf_delve_affixes_to_string(guint mask)
{
	GString *text;
	gint i;

	text = g_string_new(NULL);
	for (i = 0; i < LF_DELVE_AFFIX_COUNT; i++) {
		if ((mask & (1u << i)) == 0)
			continue;
		if (text->len > 0)
			g_string_append_c(text, ',');
		g_string_append(text, lf_enum_to_nick(LF_TYPE_DELVE_AFFIX, i));
	}
	return g_string_free(text, FALSE);
}

gboolean
lf_delve_affixes_from_string(
	const gchar  *text,
	guint        *out_mask,
	GError      **error
){
	g_auto(GStrv) parts = NULL;
	guint mask;
	guint i;

	g_return_val_if_fail(text != NULL, FALSE);
	g_return_val_if_fail(out_mask != NULL, FALSE);

	mask = 0;
	parts = g_strsplit(text, ",", -1);
	for (i = 0; parts[i] != NULL; i++) {
		gchar *nick;
		gint value;

		nick = g_strstrip(parts[i]);
		if (nick[0] == '\0')
			continue;
		if (!lf_enum_from_nick(LF_TYPE_DELVE_AFFIX, nick, &value)) {
			g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA, "unknown delve affix \"%s\"", nick);
			return FALSE;
		}
		mask |= 1u << value;
	}
	*out_mask = mask;
	return TRUE;
}

guint
lf_delve_week_of_seconds(guint64 seconds)
{
	return (guint)(seconds / (G_GUINT64_CONSTANT(86400) * LF_DELVE_WEEK_DAYS));
}

/* a 32-bit mix of two numbers (a fixed hash: the week's choices are
 * the same for every game) */
static guint32
mix(
	guint32 a,
	guint32 b
){
	guint32 h;

	h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u + (a << 6) + (a >> 2));
	h ^= h >> 16;
	h *= 0x85EBCA6Bu;
	h ^= h >> 13;
	h *= 0xC2B2AE35u;
	h ^= h >> 16;
	return h;
}

/* the week's two affixes in their order: first, second */
static void
week_pair(
	guint  week,
	gint  *first,
	gint  *second
){
	g_autoptr(LfRandom) random = NULL;

	random = lf_random_new((guint64)mix(week, 0xDE17E5u));
	*first = lf_random_range(random, 0, LF_DELVE_AFFIX_COUNT);
	*second = lf_random_range(random, 0, LF_DELVE_AFFIX_COUNT - 1);
	if (*second >= *first)
		(*second)++;
}

guint
lf_delve_week_affixes(guint week)
{
	gint first;
	gint second;

	week_pair(week, &first, &second);
	return (1u << first) | (1u << second);
}

guint
lf_delve_affixes_for_tier(
	guint week_affixes,
	guint week,
	gint  tier
){
	LfDelveTier row;
	gint first;
	gint second;
	guint mask;

	lf_delve_tier_get(tier, &row);
	if (row.affixes <= 0 || week_affixes == 0)
		return 0;
	week_pair(week, &first, &second);
	/* the week's own pair keeps its order; a mask of another week (a
	 * script's) gives its lowest affix first */
	if ((week_affixes & (1u << first)) == 0 || (week_affixes & (1u << second)) == 0) {
		mask = week_affixes & (~week_affixes + 1u);
		return row.affixes >= 2 ? week_affixes : mask;
	}
	return row.affixes >= 2 ? week_affixes : (1u << first);
}

gint
lf_delve_week_bountiful(
	guint week,
	gint  region,
	guint n_sites
){
	if (n_sites == 0)
		return -1;
	return (gint)(mix(week, 0xB0047u ^ (guint32)region) % n_sites);
}

guint32
lf_delve_layout_seed(
	gint32 map_id,
	guint  week
){
	return mix((guint32)map_id, week);
}

/* =========================================================================
 * Layouts
 * ========================================================================= */

/* a block of a classic layout is a border block when its name starts with B */
static gboolean
is_border(const LfDungeonBlock *block)
{
	return block->block_name != NULL && g_ascii_toupper(block->block_name[0]) == 'B';
}

static gint
find_cell(
	const GArray *cells,
	gint          x,
	gint          z
){
	guint i;

	for (i = 0; i < cells->len; i++) {
		const LfDungeonBlock *b;

		b = &g_array_index(cells, LfDungeonBlock, i);
		if (b->x == x && b->z == z)
			return (gint)i;
	}
	return -1;
}

/* the classic layout's block on a cell, or NULL */
static const LfDungeonBlock *
classic_at(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	gint                  x,
	gint                  z
){
	guint i;

	for (i = 0; i < n_blocks; i++)
		if (blocks[i].x == x && blocks[i].z == z)
			return &blocks[i];
	return NULL;
}

static const gint dx[4] = { 0, -1, 1, 0 };
static const gint dz[4] = { -1, 0, 0, 1 };

/* subset: grow from the start over the classic grid's interior blocks */
static void
grow_subset(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	const LfDungeonBlock *start,
	guint                 size,
	LfRandom             *random,
	GArray               *cells
){
	g_autoptr(GPtrArray) frontier = NULL;

	frontier = g_ptr_array_new();
	g_array_append_val(cells, *start);
	while (cells->len < size) {
		guint i;
		gint d;

		/* the interior blocks next to the chosen ones, in layout order */
		g_ptr_array_set_size(frontier, 0);
		for (i = 0; i < n_blocks; i++) {
			const LfDungeonBlock *b;
			gboolean near;

			b = &blocks[i];
			if (is_border(b) || find_cell(cells, b->x, b->z) >= 0)
				continue;
			near = FALSE;
			for (d = 0; d < 4 && !near; d++)
				near = find_cell(cells, b->x + dx[d], b->z + dz[d]) >= 0;
			if (near)
				g_ptr_array_add(frontier, (gpointer)b);
		}
		if (frontier->len == 0)
			break;
		{
			LfDungeonBlock copy;

			copy = *(const LfDungeonBlock *)g_ptr_array_index(frontier,
				(guint)lf_random_range(random, 0, (gint)frontier->len));
			copy.is_starting_block = FALSE;
			g_array_append_val(cells, copy);
		}
	}
}

/* generated: new cells grown from the start, each a drawn interior block */
static void
grow_generated(
	const LfDungeonBlock *blocks,
	guint                 n_blocks,
	const LfDungeonBlock *start,
	guint                 size,
	LfRandom             *random,
	GArray               *cells
){
	g_autoptr(GPtrArray) pool = NULL;
	g_autoptr(GPtrArray) used = NULL;
	guint i;
	guint tries;

	pool = g_ptr_array_new();
	used = g_ptr_array_new();
	for (i = 0; i < n_blocks; i++)
		if (!is_border(&blocks[i]) && &blocks[i] != start)
			g_ptr_array_add(pool, (gpointer)&blocks[i]);
	g_array_append_val(cells, *start);
	if (pool->len == 0)
		return;

	for (tries = 0; cells->len < size && tries < 64u * size; tries++) {
		const LfDungeonBlock *from;
		const LfDungeonBlock *pick;
		LfDungeonBlock copy;
		gint d;
		gint x;
		gint z;
		guint left;
		guint k;

		from = &g_array_index(cells, LfDungeonBlock, (guint)lf_random_range(random, 0, (gint)cells->len));
		d = lf_random_range(random, 0, 4);
		x = from->x + dx[d];
		z = from->z + dz[d];
		if (x < G_MININT8 + 1 || x > G_MAXINT8 - 1 || z < G_MININT8 + 1 || z > G_MAXINT8 - 1 ||
		    find_cell(cells, x, z) >= 0)
			continue;

		/* a block not laid yet while there are some (never one twice
		 * while others are left) */
		left = 0;
		for (k = 0; k < pool->len; k++)
			if (!g_ptr_array_find(used, g_ptr_array_index(pool, k), NULL))
				left++;
		if (left == 0) {
			pick = (const LfDungeonBlock *)g_ptr_array_index(pool,
				(guint)lf_random_range(random, 0, (gint)pool->len));
		} else {
			guint n;

			n = (guint)lf_random_range(random, 0, (gint)left);
			pick = NULL;
			for (k = 0; k < pool->len && pick == NULL; k++) {
				if (g_ptr_array_find(used, g_ptr_array_index(pool, k), NULL))
					continue;
				if (n == 0)
					pick = (const LfDungeonBlock *)g_ptr_array_index(pool, k);
				else
					n--;
			}
			g_ptr_array_add(used, (gpointer)pick);
		}
		copy = *pick;
		copy.x = (gint8)x;
		copy.z = (gint8)z;
		copy.is_starting_block = FALSE;
		g_array_append_val(cells, copy);
	}
}

LfDungeonBlock *
lf_delve_layout_build(
	const LfDungeonBlock  *blocks,
	guint                  n_blocks,
	LfDelveLayoutKind      kind,
	guint                  size,
	guint32                seed,
	guint                 *out_n_blocks,
	GError               **error
){
	g_autoptr(LfRandom) random = NULL;
	g_autoptr(GPtrArray) borders = NULL;
	GArray *cells;
	const LfDungeonBlock *start;
	guint interior;
	guint i;

	g_return_val_if_fail(out_n_blocks != NULL, NULL);
	g_return_val_if_fail(blocks != NULL || n_blocks == 0, NULL);

	*out_n_blocks = 0;
	size = CLAMP(size, 1u, (guint)LF_DELVE_MAX_SIZE);

	/* --- the entrance and the border pool --- */
	start = NULL;
	borders = g_ptr_array_new();
	for (i = 0; i < n_blocks; i++) {
		if (is_border(&blocks[i]))
			g_ptr_array_add(borders, (gpointer)&blocks[i]);
		else if (start == NULL || (blocks[i].is_starting_block && !start->is_starting_block))
			start = &blocks[i];
	}
	if (start == NULL || borders->len == 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
		            "a delve needs a dungeon with interior and border blocks (%u blocks, %u border)",
		            n_blocks, borders->len);
		return NULL;
	}

	/* --- the interior blocks --- */
	random = lf_random_new((guint64)seed);
	cells = g_array_new(FALSE, FALSE, sizeof(LfDungeonBlock));
	if (kind == LF_DELVE_LAYOUT_KIND_GENERATED)
		grow_generated(blocks, n_blocks, start, size, random, cells);
	else
		grow_subset(blocks, n_blocks, start, size, random, cells);
	g_array_index(cells, LfDungeonBlock, 0).is_starting_block = TRUE;

	/* --- every open side closed by a border block: the dungeon's own
	 * when it lies there (subset), else a drawn one --- */
	interior = cells->len;
	for (i = 0; i < interior; i++) {
		gint d;

		for (d = 0; d < 4; d++) {
			const LfDungeonBlock *own;
			LfDungeonBlock border;
			gint x;
			gint z;

			x = g_array_index(cells, LfDungeonBlock, i).x + dx[d];
			z = g_array_index(cells, LfDungeonBlock, i).z + dz[d];
			if (find_cell(cells, x, z) >= 0)
				continue;
			own = kind == LF_DELVE_LAYOUT_KIND_SUBSET ? classic_at(blocks, n_blocks, x, z) : NULL;
			if (own != NULL && is_border(own))
				border = *own;
			else
				border = *(const LfDungeonBlock *)g_ptr_array_index(borders,
					(guint)lf_random_range(random, 0, (gint)borders->len));
			border.x = (gint8)x;
			border.z = (gint8)z;
			border.is_starting_block = FALSE;
			g_array_append_val(cells, border);
		}
	}

	/* names interned: the layout outlives the location it came from */
	for (i = 0; i < cells->len; i++)
		g_array_index(cells, LfDungeonBlock, i).block_name =
			g_intern_string(g_array_index(cells, LfDungeonBlock, i).block_name);
	*out_n_blocks = cells->len;
	return (LfDungeonBlock *)g_array_free(cells, FALSE);
}

gboolean
lf_delve_layout_is_connected(
	const LfDungeonBlock *blocks,
	guint                 n_blocks
){
	g_autofree gboolean *reached = NULL;
	g_autoptr(GArray) queue = NULL;
	gint start;
	guint i;
	guint j;
	guint seen;

	if (blocks == NULL || n_blocks == 0)
		return FALSE;

	/* --- one start, one block a cell --- */
	start = -1;
	for (i = 0; i < n_blocks; i++) {
		if (blocks[i].is_starting_block) {
			if (start >= 0)
				return FALSE;
			start = (gint)i;
		}
		for (j = i + 1; j < n_blocks; j++)
			if (blocks[i].x == blocks[j].x && blocks[i].z == blocks[j].z)
				return FALSE;
	}
	if (start < 0)
		return FALSE;

	/* --- closed: four neighbours round every interior block --- */
	for (i = 0; i < n_blocks; i++) {
		gint d;

		if (is_border(&blocks[i]))
			continue;
		for (d = 0; d < 4; d++)
			if (classic_at(blocks, n_blocks, blocks[i].x + dx[d], blocks[i].z + dz[d]) == NULL)
				return FALSE;
	}

	/* --- connected: a walk over neighbours from the start; borders end
	 * a walk (two borders side by side do not join their rooms) --- */
	reached = g_new0(gboolean, n_blocks);
	queue = g_array_new(FALSE, FALSE, sizeof(guint));
	reached[start] = TRUE;
	j = (guint)start;
	g_array_append_val(queue, j);
	seen = 1;
	while (queue->len > 0) {
		guint at;
		gint d;

		at = g_array_index(queue, guint, queue->len - 1);
		g_array_remove_index(queue, queue->len - 1);
		if (is_border(&blocks[at]))
			continue;
		for (d = 0; d < 4; d++)
			for (i = 0; i < n_blocks; i++)
				if (!reached[i] && blocks[i].x == blocks[at].x + dx[d] && blocks[i].z == blocks[at].z + dz[d]) {
					reached[i] = TRUE;
					seen++;
					g_array_append_val(queue, i);
				}
	}
	return seen == n_blocks;
}

guint
lf_delve_layout_count_interior(
	const LfDungeonBlock *blocks,
	guint                 n_blocks
){
	guint count;
	guint i;

	count = 0;
	for (i = 0; blocks != NULL && i < n_blocks; i++)
		if (!is_border(&blocks[i]))
			count++;
	return count;
}

/* =========================================================================
 * Tiers open, keys, the journey
 * ========================================================================= */

gboolean
lf_delve_tier_is_open(
	gint tier,
	gint best_completed
){
	if (tier < LF_DELVE_MIN_TIER || tier > LF_DELVE_MAX_TIER)
		return FALSE;
	return tier <= LF_DELVE_FREE_TIERS || best_completed >= tier - 1;
}

gboolean
lf_delve_tier_needs_key(gint tier)
{
	return tier >= LF_DELVE_KEY_TIER;
}

gint
lf_delve_journey_level(gint64 xp)
{
	if (xp <= 0)
		return 0;
	return (gint)MIN(xp / LF_DELVE_JOURNEY_LEVEL_XP, (gint64)LF_DELVE_JOURNEY_MAX_LEVEL);
}

void
lf_delve_journey_reward(
	gint        level,
	gint       *out_gold,
	gint       *out_keys,
	LfItemTier *out_tier
){
	LfItemTier tier;

	level = CLAMP(level, 1, LF_DELVE_JOURNEY_MAX_LEVEL);
	if (out_gold != NULL)
		*out_gold = 100 * level;
	if (out_keys != NULL)
		*out_keys = level % 2 == 0 ? 1 : 0;
	tier = LF_ITEM_TIER_NONE;
	if (level % 5 == 0)
		tier = level >= LF_DELVE_JOURNEY_MAX_LEVEL ? LF_ITEM_TIER_LEGENDARY
		       : (level >= 10 ? LF_ITEM_TIER_EPIC : LF_ITEM_TIER_RARE);
	if (out_tier != NULL)
		*out_tier = tier;
}

/* =========================================================================
 * The companion
 * ========================================================================= */

gint64
lf_delve_companion_xp_for_level(gint level)
{
	gint64 n;

	level = CLAMP(level, 1, LF_DELVE_COMPANION_MAX_LEVEL);
	n = (gint64)level;
	return 50 * n * (n - 1) + 100 * (n - 1);
}

gint
lf_delve_companion_level(gint64 xp)
{
	gint level;

	level = 1;
	while (level < LF_DELVE_COMPANION_MAX_LEVEL && xp >= lf_delve_companion_xp_for_level(level + 1))
		level++;
	return level;
}

gint
lf_delve_companion_talent_points(gint level)
{
	return CLAMP(level, 1, LF_DELVE_COMPANION_MAX_LEVEL) - 1;
}

typedef struct {
	const gchar *id;
	const gchar *name;
	LfDelveRole  role;
	const gchar *description;
} Talent;

static const Talent talents[LF_DELVE_TALENT_COUNT] = {
	{ "mending", "Mending", LF_DELVE_ROLE_HEALER, "Heals restore 4% more of the health" },
	{ "quick-hands", "Quick Hands", LF_DELVE_ROLE_HEALER, "A second less between heals" },
	{ "sheltering", "Sheltering", LF_DELVE_ROLE_HEALER, "The player takes 5% less damage" },
	{ "stalwart", "Stalwart", LF_DELVE_ROLE_TANK, "15% more health" },
	{ "challenge", "Challenge", LF_DELVE_ROLE_TANK, "Taunts come a second sooner and reach 2 m farther" },
	{ "bulwark", "Bulwark", LF_DELVE_ROLE_TANK, "Takes 10% less damage" },
	{ "keen-edge", "Keen Edge", LF_DELVE_ROLE_DAMAGE, "Blows deal 12% more damage" },
	{ "vigour", "Vigour", LF_DELVE_ROLE_DAMAGE, "8% more health" },
	{ "ruthless", "Ruthless", LF_DELVE_ROLE_DAMAGE, "Blows deal 6% more damage and it takes 5% less" }
};

guint
lf_delve_talent_count(void)
{
	return LF_DELVE_TALENT_COUNT;
}

const gchar *
lf_delve_talent_get_id(guint index)
{
	return index < LF_DELVE_TALENT_COUNT ? talents[index].id : NULL;
}

gint
lf_delve_talent_find(const gchar *id)
{
	guint i;

	for (i = 0; id != NULL && i < LF_DELVE_TALENT_COUNT; i++)
		if (strcmp(talents[i].id, id) == 0)
			return (gint)i;
	return -1;
}

const gchar *
lf_delve_talent_get_name(guint index)
{
	return index < LF_DELVE_TALENT_COUNT ? talents[index].name : NULL;
}

const gchar *
lf_delve_talent_get_description(guint index)
{
	return index < LF_DELVE_TALENT_COUNT ? talents[index].description : NULL;
}

LfDelveRole
lf_delve_talent_get_role(guint index)
{
	return index < LF_DELVE_TALENT_COUNT ? talents[index].role : LF_DELVE_ROLE_HEALER;
}

/* a talent's rank in the companion's role, 0 in another */
static gint
rank_of(
	const gint  *ranks,
	LfDelveRole  role,
	const gchar *id
){
	gint index;

	index = lf_delve_talent_find(id);
	if (ranks == NULL || index < 0 || talents[index].role != role)
		return 0;
	return CLAMP(ranks[index], 0, LF_DELVE_TALENT_MAX_RANK);
}

void
lf_delve_companion_stats(
	LfDelveRole            role,
	gint                   level,
	const gint            *ranks,
	LfDelveCompanionStats *out
){
	gdouble health;

	g_return_if_fail(out != NULL);

	memset(out, 0, sizeof(*out));
	level = CLAMP(level, 1, LF_DELVE_COMPANION_MAX_LEVEL);
	out->level = level;
	health = 40.0 + 12.0 * (gdouble)level;
	out->damage_scale = 1.0 + 0.04 * (gdouble)(level - 1);
	out->damage_taken = 1.0;
	out->player_ward = 1.0;

	/* --- the role's base, then its talents --- */
	switch (role) {
	case LF_DELVE_ROLE_HEALER:
		out->heal_fraction = 0.12 + 0.002 * (gdouble)level + 0.04 * rank_of(ranks, role, "mending");
		out->heal_seconds = 8.0 - (gdouble)rank_of(ranks, role, "quick-hands");
		out->player_ward = 1.0 - 0.05 * rank_of(ranks, role, "sheltering");
		out->damage_scale *= 0.7;
		break;
	case LF_DELVE_ROLE_TANK:
		health *= 1.5 * (1.0 + 0.15 * rank_of(ranks, role, "stalwart"));
		out->taunt_seconds = 5.0 - (gdouble)rank_of(ranks, role, "challenge");
		out->taunt_range = 8.0f + 2.0f * (gfloat)rank_of(ranks, role, "challenge");
		out->damage_taken = 0.8 * (1.0 - 0.1 * rank_of(ranks, role, "bulwark"));
		out->damage_scale *= 0.85;
		break;
	case LF_DELVE_ROLE_DAMAGE:
	default:
		health *= 1.0 + 0.08 * rank_of(ranks, role, "vigour");
		out->damage_scale *= 1.3 * (1.0 + 0.12 * rank_of(ranks, role, "keen-edge") +
		                            0.06 * rank_of(ranks, role, "ruthless"));
		out->damage_taken = 1.0 - 0.05 * rank_of(ranks, role, "ruthless");
		break;
	}
	out->max_health = (gint)round(health);
}

gint
lf_delve_companion_mobile_id(LfDelveRole role)
{
	switch (role) {
	case LF_DELVE_ROLE_HEALER:
		return 132;   /* Healer */
	case LF_DELVE_ROLE_TANK:
		return 145;   /* Knight */
	case LF_DELVE_ROLE_DAMAGE:
	default:
		return 143;   /* Barbarian */
	}
}

/* =========================================================================
 * G9: hand-made keepers (our own names and numbers; Daggerfall's mobile
 * ids: 4 grizzly bear, 6 spider, 13 harpy, 16 giant, 17 zombie, 19
 * mummy, 20 giant scorpion, 23 wraith, 24 orc warlord, 26 fire daedra,
 * 27 daedroth, 29 daedra seducer, 30 vampire ancient, 32 lich, 34
 * dragonling, 36 iron atronach, 37 flesh atronach; 143 barbarian, 145
 * knight, 135 nightblade among the classes)
 * ========================================================================= */

#define AFX(a) (1u << LF_FOE_AFFIX_##a)

static const LfDelveKeeper keepers[] = {
	{ LF_DUNGEON_TYPE_CRYPT, 19, 17, "Ahk-Teral the Swaddled King", AFX(SUMMONER) | AFX(SHIELDING), 1.25, 1.0 },
	{ LF_DUNGEON_TYPE_ORC_STRONGHOLD, 24, 7, "Gorbash Ironmaw", AFX(SWIFT) | AFX(SHIELDING), 1.3, 1.15 },
	{ LF_DUNGEON_TYPE_HUMAN_STRONGHOLD, 145, 145, "Ser Aldric the Turncloak", AFX(SHIELDING) | AFX(SWIFT), 1.2, 1.1 },
	{ LF_DUNGEON_TYPE_PRISON, 143, 143, "Brakka the Unchained", AFX(SWIFT) | AFX(TELEPORTER), 1.15, 1.2 },
	{ LF_DUNGEON_TYPE_DESECRATED_TEMPLE, 27, 22, "The Hollow Prior", AFX(TELEPORTER) | AFX(FIRE_AURA), 1.25, 1.1 },
	{ LF_DUNGEON_TYPE_MINE, 36, 7, "The Ore-Heart", AFX(SHIELDING) | AFX(FIRE_AURA), 1.5, 1.0 },
	{ LF_DUNGEON_TYPE_NATURAL_CAVE, 4, 3, "Old Scar-Hide", AFX(SWIFT) | AFX(SUMMONER), 1.3, 1.1 },
	{ LF_DUNGEON_TYPE_COVEN, 29, 1, "Mother Vesselle", AFX(SUMMONER) | AFX(TELEPORTER), 1.1, 1.15 },
	{ LF_DUNGEON_TYPE_VAMPIRE_HAUNT, 30, 28, "Count Ilverand", AFX(TELEPORTER) | AFX(SWIFT), 1.2, 1.2 },
	{ LF_DUNGEON_TYPE_LABORATORY, 37, 17, "The Stitched Abomination", AFX(SHIELDING) | AFX(SUMMONER), 1.5, 1.0 },
	{ LF_DUNGEON_TYPE_HARPY_NEST, 13, 13, "Shriekmother", AFX(SWIFT) | AFX(SUMMONER), 1.1, 1.1 },
	{ LF_DUNGEON_TYPE_RUINED_CASTLE, 23, 15, "The Pale Castellan", AFX(TELEPORTER) | AFX(SHIELDING), 1.2, 1.1 },
	{ LF_DUNGEON_TYPE_SPIDER_NEST, 6, 6, "Weaver of Hollows", AFX(SWIFT) | AFX(SUMMONER), 1.2, 1.1 },
	{ LF_DUNGEON_TYPE_GIANT_STRONGHOLD, 16, 16, "Thrumm the Mountainous", AFX(SHIELDING) | AFX(SWIFT), 1.4, 1.2 },
	{ LF_DUNGEON_TYPE_DRAGONS_DEN, 34, 35, "Emberwing", AFX(FIRE_AURA) | AFX(SWIFT), 1.3, 1.2 },
	{ LF_DUNGEON_TYPE_BARBARIAN_STRONGHOLD, 143, 143, "Hrolfa Bloodaxe", AFX(SWIFT) | AFX(SHIELDING), 1.2, 1.2 },
	{ LF_DUNGEON_TYPE_VOLCANIC_CAVES, 26, 35, "The Cinder Lord", AFX(FIRE_AURA) | AFX(SHIELDING), 1.3, 1.15 },
	{ LF_DUNGEON_TYPE_SCORPION_NEST, 20, 20, "The Glass Stinger", AFX(SWIFT) | AFX(TELEPORTER), 1.2, 1.15 },
	{ LF_DUNGEON_TYPE_CEMETERY, 17, 18, "Gravewarden Mott", AFX(SUMMONER) | AFX(FIRE_AURA), 1.25, 1.0 }
};

#undef AFX

const LfDelveKeeper *
lf_delve_keeper_for_dungeon(LfDungeonType dungeon)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(keepers); i++)
		if (keepers[i].dungeon == dungeon)
			return &keepers[i];
	return NULL;
}

guint
lf_delve_keeper_count(void)
{
	return G_N_ELEMENTS(keepers);
}
