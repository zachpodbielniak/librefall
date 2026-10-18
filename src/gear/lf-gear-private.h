/*
 * lf-gear-private.h - the parsed gear table (LfGearTable's records)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M11 unit U11.1.  Not installed, not scanned.  LfGear reads the records
 * of data/tables/gear.yaml through these structs; everything here was
 * validated by lf_gear_table_new_from_data().
 */

#ifndef LF_GEAR_PRIVATE_H
#define LF_GEAR_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the bands of affix words and ranges: uncommon, rare, epic and up */
#define LF_GEAR_BANDS (3)

/* one rolled tier's numbers */
typedef struct {
	gdouble  base;            /* threshold per mille at level 0 */
	gdouble  per_level;
	gdouble  cap;
	gint     affixes_min;
	gint     affixes_max;
	gint     worth;           /* per cent */
	gint     durability;      /* per cent (poor's wear) */
	gint     sockets_min;
	gint     sockets_max;
	gint     socket_chance;   /* per mille */
	gint     hones;           /* the most hones a piece of the tier takes */
	gint     level_offset;
} LfGearTier;

/* an affix of the pool */
typedef struct {
	gchar       *id;
	LfAffixKind  kind;
	gint         param;                   /* -1 none */
	guint32      groups;                  /* bit per LfItemGroup */
	gboolean     prefix;
	gchar       *words[LF_GEAR_BANDS];
	gint         lo[LF_GEAR_BANDS];
	gint         hi[LF_GEAR_BANDS];
} LfGearAffix;

/* a curse */
typedef struct {
	gchar       *id;
	LfAffixKind  kind;
	gint         param;
	gint         lo;
	gint         hi;
	gchar       *word;
	guint32      groups;                  /* 0: any eligible group */
} LfGearCurse;

/* a fixed affix of a legendary record */
typedef struct {
	const LfGearAffix *affix;
	gint               value;
} LfGearFixedAffix;

typedef struct {
	gchar            *id;
	gchar            *name;
	gchar            *lore;
	guint32           groups;
	gint              base_group;
	gint              base_index;
	gint              base_material;
	GArray           *affixes;            /* LfGearFixedAffix */
	GArray           *powers;             /* gint pairs: type, param */
} LfGearLegendary;

/* what a gem gives */
typedef struct {
	LfAffixKind kind;
	gint        param;
	gint        value;
} LfGearBonus;

typedef struct {
	gchar       *id;
	gint         index;                   /* group index in the gems group */
	LfGearBonus  weapon;
	LfGearBonus  other;
} LfGearGem;

typedef struct {
	gint         pieces;
	LfGearBonus  bonus;
} LfGearSetBonus;

typedef struct {
	gchar   *id;
	gchar   *name;
	guint32  groups;
	GArray  *bonuses;                     /* LfGearSetBonus */
} LfGearSet;

typedef struct {
	gint group;
	gint index;
	gint material;
	gint chance;                          /* per mille */
} LfGearDrop;

typedef struct {
	gchar                 *id;
	GArray                *mobiles;       /* gint */
	gboolean               tiers;
	gboolean               boss;
	gint                   multiplier;    /* per cent */
	GArray                *drops;         /* LfGearDrop */
	const LfGearLegendary *signature;
	gint                   signature_chance;
} LfGearTheme;

/* the whole table */
typedef struct {
	LfGearTier    tiers[LF_ITEM_TIER_COUNT];
	gint          poor_chance;
	gint          poor_per_level;
	gint          poor_floor;
	gint          level_scale;
	gint          source_multiplier[4];   /* by LfGearSource, per cent */
	gint          boss_level;
	GArray       *dungeon_levels;         /* gint */
	gint          drought_after;
	gint          drought_step;
	gint          drought_max;
	gint          curse_chance;
	guint32       eligible;               /* bit per LfItemGroup */
	GPtrArray    *poor_words;             /* gchar * */
	GPtrArray    *affixes;                /* LfGearAffix * */
	GPtrArray    *curses;                 /* LfGearCurse * */
	GPtrArray    *legendaries;            /* LfGearLegendary * */
	GPtrArray    *gems;                   /* LfGearGem * */
	gint          set_chance;
	GPtrArray    *sets;                   /* LfGearSet * */
	GPtrArray    *themes;                 /* LfGearTheme * */
	/* services */
	gint          hone_gold;
	gint          scry_gold;
	gint          lift_curse_gold;
	gint          lift_curse_per_level;
	gint          reforge_gold;
	gint          reforge_scrap;
	gint          socket_gold;
	gint          salvage[LF_ITEM_TIER_LEGENDARY];   /* by tier poor .. legendary */
	gint          essence[LF_ITEM_TIER_LEGENDARY];
	gchar        *materials[32];          /* by LfItemGroup, nullable */
} LfGearData;

/* the parsed records of @table (transfer none) */
G_GNUC_INTERNAL const LfGearData *
lf_gear_table_get_data(LfGearTable *table);

G_GNUC_INTERNAL const LfGearAffix *
lf_gear_table_find_affix(
	LfGearTable *table,
	const gchar *id
);

G_GNUC_INTERNAL const LfGearLegendary *
lf_gear_table_find_legendary(
	LfGearTable *table,
	const gchar *id
);

G_GNUC_INTERNAL const LfGearGem *
lf_gear_table_find_gem(
	LfGearTable *table,
	const gchar *id
);

G_GNUC_INTERNAL const LfGearSet *
lf_gear_table_find_set(
	LfGearTable *table,
	const gchar *id
);

/* the theme of a mobile id, or NULL */
G_GNUC_INTERNAL const LfGearTheme *
lf_gear_table_find_theme_for_mobile(
	LfGearTable *table,
	gint         mobile_id
);

G_GNUC_INTERNAL const LfGearTheme *
lf_gear_table_find_theme(
	LfGearTable *table,
	const gchar *id
);

G_END_DECLS

#endif /* LF_GEAR_PRIVATE_H */
