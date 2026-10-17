/*
 * lf-foe-rank.h - elite and champion foes: ranks, powers, names, rolls
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.2 (docs/entity/foes.org).  The value side of special
 * foes, free of any session: the ranks and the champions' powers with
 * their stable nicks, the one naming rule ("Name the Epithet" from our
 * own word lists, deterministic for a seed), the promotion roll on a
 * seeded #LfRandom, and Meaner Monsters' stat table (Ralzar, MIT; see
 * docs/licenses.org).  #LfFoes (foes/lf-foes.h) applies them to a
 * session's spawns.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_FOE_RANK_H
#define LF_FOE_RANK_H

#include <glib-object.h>

#include "lf-types.h"
#include "entity/lf-enemy-catalog.h"

G_BEGIN_DECLS

/**
 * LfFoeRank:
 * @LF_FOE_RANK_PLAIN: an ordinary foe (Daggerfall's)
 * @LF_FOE_RANK_ELITE: an elite: stronger, named, glowing, better loot
 * @LF_FOE_RANK_CHAMPION: a champion: rarer, stronger still, with powers
 *
 * What a foe stands as.  The nicks (`plain`, `elite`, `champion`) are
 * saved and used by hooks and scripts.
 */
typedef enum {
	LF_FOE_RANK_PLAIN = 0,
	LF_FOE_RANK_ELITE,
	LF_FOE_RANK_CHAMPION
} LfFoeRank;

GType lf_foe_rank_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FOE_RANK (lf_foe_rank_get_type())

/**
 * LfFoeAffix:
 * @LF_FOE_AFFIX_SWIFT: thirty more Speed (it runs and swings sooner)
 * @LF_FOE_AFFIX_SHIELDING: a ward that takes three quarters of every
 *   hit for four seconds of every twelve in a fight
 * @LF_FOE_AFFIX_FIRE_AURA: burns the player standing within three metres
 *   every second
 * @LF_FOE_AFFIX_SUMMONER: calls a minion every ten seconds of a fight,
 *   two at most at a time
 * @LF_FOE_AFFIX_TELEPORTER: blinks to the player's side every six
 *   seconds of a fight when kept at a distance
 *
 * A champion's powers.  A champion has one (level below 10), two (below
 * 20) or three.  An affix set is a bit mask: `1 << affix`.
 */
typedef enum {
	LF_FOE_AFFIX_SWIFT = 0,
	LF_FOE_AFFIX_SHIELDING,
	LF_FOE_AFFIX_FIRE_AURA,
	LF_FOE_AFFIX_SUMMONER,
	LF_FOE_AFFIX_TELEPORTER
} LfFoeAffix;

GType lf_foe_affix_get_type(void) G_GNUC_CONST;
#define LF_TYPE_FOE_AFFIX (lf_foe_affix_get_type())

/**
 * LF_FOE_AFFIX_COUNT:
 * The number of #LfFoeAffix values.
 */
#define LF_FOE_AFFIX_COUNT (5)

/**
 * LF_FOE_AFFIX_MASK_ALL:
 * Every affix bit.
 */
#define LF_FOE_AFFIX_MASK_ALL ((1u << LF_FOE_AFFIX_COUNT) - 1u)

/**
 * lf_foe_rank_get_label:
 * @rank: a rank
 *
 * Returns: (transfer none): the badge of the target frame ("Elite",
 *   "Champion"; "" for a plain foe)
 */
const gchar *
lf_foe_rank_get_label(LfFoeRank rank);

/**
 * lf_foe_rank_get_color:
 * @rank: a rank
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the badge's
 *   colour, 0 .. 1 (elites gold, champions orange-red; plain white)
 */
void
lf_foe_rank_get_color(
	LfFoeRank  rank,
	gfloat    *out_rgb
);

/**
 * lf_foe_affix_get_label:
 * @affix: an affix
 *
 * Returns: (transfer none): its name ("Swift", "Shielding", "Fire aura",
 *   "Summoner", "Teleporter")
 */
const gchar *
lf_foe_affix_get_label(LfFoeAffix affix);

/**
 * lf_foe_affix_get_color:
 * @affix: an affix
 * @out_rgb: (out caller-allocates) (array fixed-size=3): the glow of a
 *   champion whose first power it is, 0 .. 1
 */
void
lf_foe_affix_get_color(
	LfFoeAffix  affix,
	gfloat     *out_rgb
);

/**
 * lf_foe_affixes_count:
 * @affixes: an affix mask
 *
 * Returns: how many powers the mask holds
 */
guint
lf_foe_affixes_count(guint affixes);

/**
 * lf_foe_affixes_first:
 * @affixes: an affix mask
 *
 * Returns: the lowest affix in the mask, or -1 for none
 */
gint
lf_foe_affixes_first(guint affixes);

/**
 * lf_foe_affixes_to_string:
 * @affixes: an affix mask
 *
 * Returns: (transfer full): the nicks in affix order, comma separated
 *   ("" for none), as hooks and scripts carry them
 */
gchar *
lf_foe_affixes_to_string(guint affixes);

/**
 * lf_foe_affixes_describe:
 * @affixes: an affix mask
 *
 * Returns: (transfer full): the labels in affix order ("Swift, Fire
 *   aura"; "" for none), as the target frame shows them
 */
gchar *
lf_foe_affixes_describe(guint affixes);

/**
 * lf_foe_affixes_from_string:
 * @text: nicks separated by commas or spaces ("" or %NULL: none)
 * @out_affixes: (out): the mask
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success; %LF_ERROR_INVALID_DATA names an unknown
 *   nick and leaves @out_affixes unset
 */
gboolean
lf_foe_affixes_from_string(
	const gchar  *text,
	guint        *out_affixes,
	GError      **error
);

/**
 * lf_foe_affixes_for_level:
 * @level: the foe's level
 *
 * Returns: how many powers a champion of @level has: 1 below level 10,
 *   2 below 20, else 3
 */
guint
lf_foe_affixes_for_level(gint level);

/**
 * lf_foe_roll_affixes:
 * @count: powers wanted (clamped to 1 .. %LF_FOE_AFFIX_COUNT)
 * @random: the stream to draw from
 *
 * Draws @count distinct powers, one draw per power.
 *
 * Returns: the affix mask
 */
guint
lf_foe_roll_affixes(
	guint     count,
	LfRandom *random
);

/**
 * lf_foe_roll_rank:
 * @level: the foe's level
 * @min_level: the lowest level a special foe has
 * @elite_per_mille: per mille of elites (0: none)
 * @champion_per_mille: per mille of champions (0: none)
 * @random: the stream to draw from
 * @out_affixes: (out) (optional): a champion's powers (0 otherwise)
 *
 * The promotion roll of one eligible spawn: nothing below @min_level
 * (and then no draw at all); otherwise one draw of 0 .. 999: below
 * @champion_per_mille a champion (its powers drawn next,
 * lf_foe_roll_affixes() with lf_foe_affixes_for_level()), below the sum
 * of both chances an elite, else plain.
 *
 * Returns: the rank
 */
LfFoeRank
lf_foe_roll_rank(
	gint      level,
	gint      min_level,
	gint      elite_per_mille,
	gint      champion_per_mille,
	LfRandom *random,
	guint    *out_affixes
);

/**
 * lf_foe_make_name:
 * @rank: %LF_FOE_RANK_ELITE or %LF_FOE_RANK_CHAMPION
 * @affixes: a champion's powers (its first power picks the epithet list)
 * @humanoid: a person (human given names) rather than a creature (the
 *   bestial list)
 * @seed: the name's seed (#LfFoes uses the spawn's load id and mobile id)
 *
 * The one naming rule of special foes: "Given the Epithet", the given
 * name from the humanoid or the creature list, the epithet from the
 * elites' list or the list of the champion's first power, both picked by
 * a hash of @seed.  The same arguments always give the same name.
 *
 * Returns: (transfer full): the name ("" for a plain rank)
 */
gchar *
lf_foe_make_name(
	LfFoeRank  rank,
	guint      affixes,
	gboolean   humanoid,
	guint32    seed
);

/**
 * lf_foe_name_seed:
 * @load_id: the spawn's load id
 * @mobile_id: its mobile id
 *
 * Returns: the seed #LfFoes names a spawn with (FNV-1a over both)
 */
guint32
lf_foe_name_seed(
	guint64 load_id,
	gint    mobile_id
);

/* --- Meaner Monsters (Ralzar, MIT) --- */

/**
 * lf_foe_meaner_monsters_lists:
 * @mobile_id: a mobile id
 *
 * Returns: %TRUE when Meaner Monsters 1.5.2 edits this monster
 */
gboolean
lf_foe_meaner_monsters_lists(gint mobile_id);

/**
 * lf_foe_meaner_monsters_apply:
 * @definition: a definition to edit in place (an enemy's own copy)
 *
 * Writes Meaner Monsters' row of the monster over @definition: level,
 * health range, armour and the three damage pairs, each where the mod
 * sets it (its rows in their order folded, as its InitMod leaves the
 * table).  Humanoids and unlisted monsters are left alone.
 *
 * Returns: %TRUE when a row was applied
 */
gboolean
lf_foe_meaner_monsters_apply(LfMobileEnemy *definition);

/**
 * lf_foe_meaner_monsters_get_scale:
 * @mobile_id: a mobile id
 *
 * Returns: the mod's sprite scale (the werewolf and the wereboar 1.2,
 *   the dragonling 2.5), 1 for every other monster
 */
gfloat
lf_foe_meaner_monsters_get_scale(gint mobile_id);

G_END_DECLS

#endif /* LF_FOE_RANK_H */
