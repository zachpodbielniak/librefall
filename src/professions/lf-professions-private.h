/*
 * lf-professions-private.h - the professions table's records (M13, U13.1)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parsed records of data/tables/professions.yaml, shared by the
 * professions, fishing, their windows and their script modules.  Not
 * installed, not scanned.
 */

#ifndef LF_PROFESSIONS_PRIVATE_H
#define LF_PROFESSIONS_PRIVATE_H

#include "librefall.h"

#include <libregnum.h>

G_BEGIN_DECLS

/* where a gather node grows (bits) */
#define LF_PT_PLACE_DUNGEON  (1u << 0)
#define LF_PT_PLACE_EXTERIOR (1u << 1)
#define LF_PT_PLACE_CORPSE   (1u << 2)

/* a yield or reagent: material, count range, chance per mille */
typedef struct {
	gchar *material;
	gint   lo;
	gint   hi;
	gint   chance;
} LfPtYield;

/* a specialisation of a profession */
typedef struct {
	gchar *id;
	gchar *name;
	guint  rank;         /* the rank index it needs */
	gint   masterwork;   /* per mille added to masterwork odds */
	gint   doubled;      /* per mille chance of a doubled product */
} LfPtSpec;

typedef struct {
	gchar                  *id;
	gchar                  *name;
	gchar                  *description;
	LrgProfessionCategory   category;
	LrgProfessionDef       *def;        /* owned */
	GPtrArray              *specs;      /* LfPtSpec* */
} LfPtProfession;

/* a meal's timed effect: a magic effect key, its magnitude and its rounds (game minutes) */
typedef struct {
	gchar *effect;
	gint   magnitude;
	gint   rounds;
} LfPtBuff;

typedef struct {
	gchar    *id;
	gchar    *name;
	gchar    *kind;
	gdouble   weight;
	gint      value;
	gboolean  bait;
	gboolean  food;
	gint      food_health;
	gint      food_fatigue;
	GPtrArray *food_buffs;   /* LfPtBuff: the timed effects a meal gives (NULL for none) */
} LfPtMaterial;

typedef struct {
	gchar             *id;
	gchar             *profession;
	gint               skill;
	gdouble            respawn_hours;
	gint               archive;      /* -1: no flat (corpse nodes) */
	gint               record;
	guint              places;       /* LF_PT_PLACE_* */
	guint32            climates;     /* LfWeatherClimate bits, 0: any */
	GArray            *mobiles;      /* gint mobile ids (corpse nodes) */
	GPtrArray         *yields;       /* LfPtYield* */
	LrgGatherNodeDef  *def;          /* owned */
} LfPtNode;

typedef struct {
	gchar   *id;
	gchar   *name;
	guint64  buildings;   /* LfBuildingType bits (values below 64) */
} LfPtStation;

/* what a recipe makes */
typedef enum {
	LF_PT_PRODUCT_MATERIAL,
	LF_PT_PRODUCT_ITEM,
	LF_PT_PRODUCT_POTION,
	LF_PT_PRODUCT_GEM
} LfPtProductKind;

typedef struct {
	gchar            *id;
	gchar            *profession;
	gchar            *name;
	gint              skill;
	gchar            *station;      /* nullable: anywhere */
	gdouble           time;
	gint              cost;
	gchar            *spec;         /* nullable */
	LrgRecipeSource   source;
	GPtrArray        *reagents;     /* LfPtYield* (lo is the count) */
	LfPtProductKind   product;
	gchar            *product_id;   /* material, potion name or gem id */
	gint              group;        /* LfItemGroup (items) */
	gint              index;
	gint              material;     /* -1: none */
	gint              count;
	LrgRecipeDef     *def;          /* owned */
} LfPtRecipe;

typedef struct {
	gchar   *material;
	guint    waters;     /* LfFishingWater bits */
	guint32  climates;   /* 0: any */
	gint     from;       /* hours [from, to), wrapping past midnight */
	gint     to;
	gchar   *bait;       /* nullable: any or none */
	gint     skill;
	gint     weight;
} LfPtCatch;

typedef struct {
	GPtrArray   *ranks;          /* LrgProfessionTier* (the defaults) */
	GPtrArray   *professions;    /* LfPtProfession* */
	GPtrArray   *materials;      /* LfPtMaterial* */
	GPtrArray   *nodes;          /* LfPtNode* */
	GPtrArray   *stations;       /* LfPtStation* */
	GPtrArray   *recipes;        /* LfPtRecipe* */
	GHashTable  *by_profession;  /* id -> LfPtProfession* (not owned) */
	GHashTable  *by_material;    /* id -> LfPtMaterial* */
	GHashTable  *by_node;        /* id -> LfPtNode* */
	GHashTable  *by_station;     /* id -> LfPtStation* */
	GHashTable  *by_recipe;      /* id -> LfPtRecipe* */
	GHashTable  *profession_defs;/* id -> LrgProfessionDef* (not owned) */
	GHashTable  *recipe_defs;    /* id -> LrgRecipeDef* (not owned) */

	/* the masterwork roll (per mille) */
	gint         mw_base;
	gint         mw_per_skill;
	gint         mw_perfect;     /* per cent multiplier of a perfect act */
	gint         mw_cap;
	/* the gathering roll */
	gint         gather_per_skill;
	gint         gather_uncommon;
	gint         gather_rare;
	gint         gather_skill_cap;
	/* fishing */
	gchar       *fish_profession;
	gdouble      fish_cast;
	gdouble      fish_bite_lo;
	gdouble      fish_bite_hi;
	gdouble      fish_window;
	gint         fish_catch_base;
	gint         fish_catch_per_skill;
	gint         fish_catch_cap;
	gint         fish_bait_bite;
	GPtrArray   *catches;        /* LfPtCatch* */
} LfPtData;

G_GNUC_INTERNAL const LfPtData *
lf_professions_table_get_data(LfProfessionsTable *self);

G_GNUC_INTERNAL const LfPtProfession *
lf_professions_table_find_profession(
	LfProfessionsTable *self,
	const gchar        *id
);

G_GNUC_INTERNAL const LfPtMaterial *
lf_professions_table_find_material(
	LfProfessionsTable *self,
	const gchar        *id
);

G_GNUC_INTERNAL const LfPtNode *
lf_professions_table_find_node(
	LfProfessionsTable *self,
	const gchar        *id
);

G_GNUC_INTERNAL const LfPtStation *
lf_professions_table_find_station(
	LfProfessionsTable *self,
	const gchar        *id
);

G_GNUC_INTERNAL const LfPtRecipe *
lf_professions_table_find_recipe(
	LfProfessionsTable *self,
	const gchar        *id
);

G_GNUC_INTERNAL const LfPtSpec *
lf_professions_table_find_spec(
	LfProfessionsTable *self,
	const gchar        *profession,
	const gchar        *spec
);

/*
 * The "crafted" stock source (lf-professions-stock.c; the M13
 * integration's seam of U13.1 and U13.5): the bag's materials as the
 * goods of the player's businesses, at no cost, their quality by tier.
 */
#define LF_PROFESSIONS_STOCK_NAME "crafted"
#define LF_TYPE_PROFESSIONS_STOCK (lf_professions_stock_get_type())
G_GNUC_INTERNAL
G_DECLARE_FINAL_TYPE(LfProfessionsStock, lf_professions_stock, LF, PROFESSIONS_STOCK, GObject)

/* a new "crafted" source over @professions' bag (a weak reference) */
G_GNUC_INTERNAL LfStockSource *
lf_professions_stock_new(LfProfessions *professions);

/* adds the "crafted" source to the session's businesses once both the
 * professions and the estate are attached (lf_session_new()) */
G_GNUC_INTERNAL void
lf_professions_stock_register(LfSession *session);

G_END_DECLS

#endif /* LF_PROFESSIONS_PRIVATE_H */
