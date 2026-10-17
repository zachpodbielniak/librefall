/*
 * lf-foe-rank.c - elite and champion foes: ranks, powers, names, rolls
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.2.  The idea of a per-spawn elite (a few times stronger,
 * glowing, a better drop) and of a champion with a visible power follows
 * Daggerfall Online's eliteFoes.js and champions.js (MIT); the numbers,
 * the five powers and the word lists are our own (docs/entity/foes.org).
 *
 * Meaner Monsters' table is ported from Meaner Monsters 1.5.2 for
 * Daggerfall Unity (MIT License, Copyright (C) Ralzar, "Hazelnut &
 * Ralzar"; github.com/Ralzar81/Meaner-Monsters), its rows folded in their
 * order as the mod's InitMod leaves the enemy table: the four rows the
 * mod lists under id 35 end with the last one's values, the dragonling's
 * name is never applied, the dead `pco` table is not carried.  See
 * docs/licenses.org.
 */

#include "librefall.h"

#include <string.h>

G_DEFINE_ENUM_TYPE(LfFoeRank, lf_foe_rank,
	G_DEFINE_ENUM_VALUE(LF_FOE_RANK_PLAIN, "plain"),
	G_DEFINE_ENUM_VALUE(LF_FOE_RANK_ELITE, "elite"),
	G_DEFINE_ENUM_VALUE(LF_FOE_RANK_CHAMPION, "champion"))

G_DEFINE_ENUM_TYPE(LfFoeAffix, lf_foe_affix,
	G_DEFINE_ENUM_VALUE(LF_FOE_AFFIX_SWIFT, "swift"),
	G_DEFINE_ENUM_VALUE(LF_FOE_AFFIX_SHIELDING, "shielding"),
	G_DEFINE_ENUM_VALUE(LF_FOE_AFFIX_FIRE_AURA, "fire-aura"),
	G_DEFINE_ENUM_VALUE(LF_FOE_AFFIX_SUMMONER, "summoner"),
	G_DEFINE_ENUM_VALUE(LF_FOE_AFFIX_TELEPORTER, "teleporter"))

/* =========================================================================
 * Labels and colours
 * ========================================================================= */

static const gchar * const affix_labels[LF_FOE_AFFIX_COUNT] = {
	"Swift", "Shielding", "Fire aura", "Summoner", "Teleporter"
};

/* a champion's glow by its first power: green, blue, orange, violet, cyan */
static const gfloat affix_colors[LF_FOE_AFFIX_COUNT][3] = {
	{ 0.50f, 1.00f, 0.55f },
	{ 0.45f, 0.70f, 1.00f },
	{ 1.00f, 0.45f, 0.20f },
	{ 0.75f, 0.50f, 1.00f },
	{ 0.35f, 0.95f, 1.00f }
};

const gchar *
lf_foe_rank_get_label(LfFoeRank rank)
{
	switch (rank) {
	case LF_FOE_RANK_ELITE:
		return "Elite";
	case LF_FOE_RANK_CHAMPION:
		return "Champion";
	case LF_FOE_RANK_PLAIN:
	default:
		return "";
	}
}

void
lf_foe_rank_get_color(
	LfFoeRank  rank,
	gfloat    *out_rgb
){
	g_return_if_fail(out_rgb != NULL);

	switch (rank) {
	case LF_FOE_RANK_ELITE:
		/* gold */
		out_rgb[0] = 1.0f;
		out_rgb[1] = 0.84f;
		out_rgb[2] = 0.35f;
		break;
	case LF_FOE_RANK_CHAMPION:
		/* orange-red */
		out_rgb[0] = 1.0f;
		out_rgb[1] = 0.42f;
		out_rgb[2] = 0.25f;
		break;
	case LF_FOE_RANK_PLAIN:
	default:
		out_rgb[0] = 1.0f;
		out_rgb[1] = 1.0f;
		out_rgb[2] = 1.0f;
		break;
	}
}

const gchar *
lf_foe_affix_get_label(LfFoeAffix affix)
{
	if ((guint)affix >= LF_FOE_AFFIX_COUNT)
		return "";
	return affix_labels[affix];
}

void
lf_foe_affix_get_color(
	LfFoeAffix  affix,
	gfloat     *out_rgb
){
	guint i;

	g_return_if_fail(out_rgb != NULL);

	for (i = 0; i < 3; i++)
		out_rgb[i] = (guint)affix < LF_FOE_AFFIX_COUNT ? affix_colors[affix][i] : 1.0f;
}

/* =========================================================================
 * Affix masks
 * ========================================================================= */

guint
lf_foe_affixes_count(guint affixes)
{
	guint count;
	guint i;

	count = 0;
	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++)
		if ((affixes & (1u << i)) != 0)
			count++;
	return count;
}

gint
lf_foe_affixes_first(guint affixes)
{
	guint i;

	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++)
		if ((affixes & (1u << i)) != 0)
			return (gint)i;
	return -1;
}

/* the nicks (@labels FALSE) or labels joined by @separator */
static gchar *
join_affixes(
	guint        affixes,
	gboolean     labels,
	const gchar *separator
){
	GString *out;
	guint i;

	out = g_string_new(NULL);
	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++) {
		if ((affixes & (1u << i)) == 0)
			continue;
		if (out->len > 0)
			g_string_append(out, separator);
		g_string_append(out, labels ? affix_labels[i] : lf_enum_to_nick(LF_TYPE_FOE_AFFIX, (gint)i));
	}
	return g_string_free(out, FALSE);
}

gchar *
lf_foe_affixes_to_string(guint affixes)
{
	return join_affixes(affixes, FALSE, ",");
}

gchar *
lf_foe_affixes_describe(guint affixes)
{
	return join_affixes(affixes, TRUE, ", ");
}

gboolean
lf_foe_affixes_from_string(
	const gchar  *text,
	guint        *out_affixes,
	GError      **error
){
	g_auto(GStrv) parts = NULL;
	guint mask;
	guint i;

	g_return_val_if_fail(out_affixes != NULL, FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	mask = 0;
	if (text != NULL) {
		parts = g_strsplit_set(text, ", ", -1);
		for (i = 0; parts[i] != NULL; i++) {
			gint value;

			if (parts[i][0] == '\0')
				continue;
			if (!lf_enum_from_nick(LF_TYPE_FOE_AFFIX, parts[i], &value)) {
				g_set_error(error, LF_ERROR, LF_ERROR_INVALID_DATA,
				            "unknown champion power \"%s\"", parts[i]);
				return FALSE;
			}
			mask |= 1u << (guint)value;
		}
	}
	*out_affixes = mask;
	return TRUE;
}

/* =========================================================================
 * Rolls
 * ========================================================================= */

guint
lf_foe_affixes_for_level(gint level)
{
	if (level < 10)
		return 1;
	if (level < 20)
		return 2;
	return 3;
}

guint
lf_foe_roll_affixes(
	guint     count,
	LfRandom *random
){
	guint pool[LF_FOE_AFFIX_COUNT];
	guint left;
	guint mask;
	guint i;

	g_return_val_if_fail(LF_IS_RANDOM(random), 0);

	count = CLAMP(count, 1u, (guint)LF_FOE_AFFIX_COUNT);
	for (i = 0; i < LF_FOE_AFFIX_COUNT; i++)
		pool[i] = i;
	left = LF_FOE_AFFIX_COUNT;
	mask = 0;
	/* draw without replacement: the drawn power leaves the pool */
	for (i = 0; i < count; i++) {
		gint at;

		at = lf_random_range(random, 0, (gint)left);
		mask |= 1u << pool[at];
		pool[at] = pool[left - 1];
		left--;
	}
	return mask;
}

LfFoeRank
lf_foe_roll_rank(
	gint      level,
	gint      min_level,
	gint      elite_per_mille,
	gint      champion_per_mille,
	LfRandom *random,
	guint    *out_affixes
){
	gint draw;

	g_return_val_if_fail(LF_IS_RANDOM(random), LF_FOE_RANK_PLAIN);

	if (out_affixes != NULL)
		*out_affixes = 0;
	elite_per_mille = CLAMP(elite_per_mille, 0, 1000);
	champion_per_mille = CLAMP(champion_per_mille, 0, 1000);
	/* below the floor (or with both off) no draw is made at all */
	if (level < min_level || (elite_per_mille == 0 && champion_per_mille == 0))
		return LF_FOE_RANK_PLAIN;
	draw = lf_random_range(random, 0, 1000);
	if (draw < champion_per_mille) {
		guint affixes;

		affixes = lf_foe_roll_affixes(lf_foe_affixes_for_level(level), random);
		if (out_affixes != NULL)
			*out_affixes = affixes;
		return LF_FOE_RANK_CHAMPION;
	}
	if (draw < champion_per_mille + elite_per_mille)
		return LF_FOE_RANK_ELITE;
	return LF_FOE_RANK_PLAIN;
}

/* =========================================================================
 * Names: "Given the Epithet"
 * ========================================================================= */

static const gchar * const human_names[] = {
	"Aldric", "Bronwe", "Casimir", "Dagny", "Edric", "Fenna", "Gaspard", "Hesta",
	"Ivor", "Jorunn", "Kesten", "Liesl", "Marek", "Nessa", "Orrin", "Petra",
	"Quill", "Rhoswen", "Soren", "Tamsin", "Ulric", "Vesna", "Wendel", "Yrsa"
};

static const gchar * const creature_names[] = {
	"Grawl", "Skarn", "Vothrak", "Mirefang", "Krull", "Ashmaw", "Grizzek", "Thrak",
	"Murk", "Snarl", "Bogrot", "Ruinclaw", "Gnash", "Vekka", "Hollowgut", "Brakk",
	"Scald", "Drool", "Rimetooth", "Gorrak", "Sklith", "Cindermaw", "Throgg", "Wretch"
};

static const gchar * const elite_epithets[] = {
	"Cruel", "Unbroken", "Grim", "Relentless", "Bloodied", "Merciless", "Old",
	"Scarred", "Fearless", "Hungry", "Vile", "Stubborn", "Dread", "Bitter",
	"Iron-Willed", "Restless", "Feral", "Proud", "Savage", "Unyielding"
};

#define EPITHETS_PER_POWER (8)

static const gchar * const champion_epithets[LF_FOE_AFFIX_COUNT][EPITHETS_PER_POWER] = {
	{ "Swift", "Fleet", "Quick", "Darting", "Windrunner", "Lightfoot", "Hasty", "Blur" },
	{ "Warded", "Shielded", "Bulwark", "Unscathed", "Aegis", "Stonehide", "Steadfast", "Impervious" },
	{ "Burning", "Ashen", "Smouldering", "Flamebearer", "Scorched", "Cinderborn", "Kindled", "Blazing" },
	{ "Caller", "Gatherer", "Many", "Swarmlord", "Beckoner", "Packleader", "Hivemind", "Conjurer" },
	{ "Blinking", "Unseen", "Shifting", "Wanderer", "Phantom", "Elusive", "Fleeting", "Displaced" }
};

/* FNV-1a over a 32-bit value and a salt (the name's two picks differ) */
static guint32
mix(
	guint32 value,
	guint32 salt
){
	guint32 h;
	guint i;

	h = 0x811c9dc5u;
	for (i = 0; i < 4; i++) {
		h ^= (value >> (i * 8)) & 0xffu;
		h *= 0x01000193u;
	}
	for (i = 0; i < 4; i++) {
		h ^= (salt >> (i * 8)) & 0xffu;
		h *= 0x01000193u;
	}
	/* a final avalanche so neighbouring seeds spread over the lists */
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	return h;
}

guint32
lf_foe_name_seed(
	guint64 load_id,
	gint    mobile_id
){
	guint32 h;

	h = mix((guint32)(load_id & 0xffffffffu), (guint32)(load_id >> 32));
	return mix(h, (guint32)mobile_id);
}

gchar *
lf_foe_make_name(
	LfFoeRank  rank,
	guint      affixes,
	gboolean   humanoid,
	guint32    seed
){
	const gchar *given;
	const gchar *epithet;
	gint first;

	if (rank != LF_FOE_RANK_ELITE && rank != LF_FOE_RANK_CHAMPION)
		return g_strdup("");
	given = humanoid ? human_names[mix(seed, 1u) % G_N_ELEMENTS(human_names)]
	                 : creature_names[mix(seed, 1u) % G_N_ELEMENTS(creature_names)];
	first = lf_foe_affixes_first(affixes);
	if (rank == LF_FOE_RANK_CHAMPION && first >= 0)
		epithet = champion_epithets[first][mix(seed, 2u) % EPITHETS_PER_POWER];
	else
		epithet = elite_epithets[mix(seed, 2u) % G_N_ELEMENTS(elite_epithets)];
	return g_strdup_printf("%s the %s", given, epithet);
}

/* =========================================================================
 * Meaner Monsters 1.5.2 (Ralzar, MIT)
 * ========================================================================= */

/* one folded row: -1 leaves the field as the base table has it */
typedef struct {
	gint id;
	gint level;
	gint min_health;
	gint max_health;
	gint armor;
	gint min_damage;
	gint max_damage;
	gint min_damage2;
	gint max_damage2;
	gint min_damage3;
	gint max_damage3;
} MeanerRow;

/*
 * mobEnemyDataArray folded by id.  Buffs many monsters; debuffs rats,
 * bats and zombies.  Id 35 (the fire atronach) carries the last of the
 * four rows the mod lists under it (commented as the ice atronach's);
 * 36, 37 and 38 are untouched, as in the mod.
 */
static const MeanerRow meaner_rows[] = {
	{  0,  1,  15,  25,   8,   1,   4,  -1,  -1,  -1,  -1 },   /* rat */
	{  3,  2,   5,  15,   4,   1,   4,  -1,  -1,  -1,  -1 },   /* giant bat */
	{  4, -1,  50, 100,   7,   1,   2,   8,  12,  10,  20 },   /* grizzly bear */
	{  5, -1,  40,  80,   2,   8,  15,   8,  20,  10,  25 },   /* sabertooth tiger */
	{  6,  2,  20,  50,   6,   4,  10,  -1,  -1,  -1,  -1 },   /* spider */
	{  7,  6,  30,  60,   5,   8,  15,  -1,  -1,  -1,  -1 },   /* orc */
	{  9,  8,  25,  50,   1,   8,  10,   8,  10,  15,  30 },   /* werewolf */
	{ 12,  9,  40, 100,   2,  10,  30,  -1,  -1,  -1,  -1 },   /* orc sergeant */
	{ 14,  8,  80, 120,   7,   5,   8,   5,   8,  10,  25 },   /* wereboar */
	{ 16, 10, 150, 200,   5,  10,  30,  -1,  -1,  -1,  -1 },   /* giant */
	{ 17,  5,  60, 100,   7,   1,   5,  -1,  -1,  -1,  -1 },   /* zombie */
	{ 19, 15, 120, 190,  -2,   5,  15,  -1,  -1,  -1,  -1 },   /* mummy */
	{ 20,  4,  15,  70,   2,  10,  15,  -1,  -1,  -1,  -1 },   /* giant scorpion */
	{ 21, 15,  50, 110,   6,   8,  30,  -1,  -1,  -1,  -1 },   /* orc shaman */
	{ 24, 19,  80, 150,  -5,  15,  50,  -1,  -1,  -1,  -1 },   /* orc warlord */
	{ 30, 20,  80, 200,  -5,  25,  60,  -1,  -1,  -1,  -1 },   /* vampire ancient */
	{ 31, 21, 100, 240, -10,  40, 100,  -1,  -1,  -1,  -1 },   /* daedra lord */
	{ 32, 20,  60, 200,  -8,  80, 110,  -1,  -1,  -1,  -1 },   /* lich */
	{ 33, 21,  80, 210, -12, 100, 130,  -1,  -1,  -1,  -1 },   /* ancient lich */
	{ 35, 21,  25, 130,   6,   5,  15,  -1,  -1,  -1,  -1 },   /* fire atronach (the last id-35 row) */
	{ 40, 21, 140, 250, -12,  50, 150,  -1,  -1,  -1,  -1 },   /* dragonling (the large one) */
};

static const MeanerRow *
meaner_row(gint mobile_id)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS(meaner_rows); i++)
		if (meaner_rows[i].id == mobile_id)
			return &meaner_rows[i];
	return NULL;
}

gboolean
lf_foe_meaner_monsters_lists(gint mobile_id)
{
	return meaner_row(mobile_id) != NULL;
}

/* writes @value over @field unless it is the mod's -1 */
#define MEANER_SET(field, value) G_STMT_START { if ((value) != -1) (field) = (value); } G_STMT_END

gboolean
lf_foe_meaner_monsters_apply(LfMobileEnemy *definition)
{
	const MeanerRow *row;

	g_return_val_if_fail(definition != NULL, FALSE);

	row = meaner_row(definition->id);
	if (row == NULL)
		return FALSE;
	MEANER_SET(definition->level, row->level);
	MEANER_SET(definition->min_health, row->min_health);
	MEANER_SET(definition->max_health, row->max_health);
	MEANER_SET(definition->armor_value, row->armor);
	MEANER_SET(definition->min_damage, row->min_damage);
	MEANER_SET(definition->max_damage, row->max_damage);
	MEANER_SET(definition->min_damage2, row->min_damage2);
	MEANER_SET(definition->max_damage2, row->max_damage2);
	MEANER_SET(definition->min_damage3, row->min_damage3);
	MEANER_SET(definition->max_damage3, row->max_damage3);
	return TRUE;
}

gfloat
lf_foe_meaner_monsters_get_scale(gint mobile_id)
{
	/* the mod's xml files: TEXTURE.264 and .269 (records 0 .. 14) x1.2,
	 * TEXTURE.295 x2.5; its corpse file is inert without a texture
	 * replacement and is not carried */
	switch (mobile_id) {
	case 9:
	case 14:
		return 1.2f;
	case 40:
		return 2.5f;
	default:
		return 1.0f;
	}
}
