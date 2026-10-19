/*
 * lf-survival-private.h - survival's parsed tables (M13, U13.7)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The `data` nodes of data/tables/survival.yaml and
 * data/tables/tavern-menus.yaml as C records (lf-survival-table.c), and
 * the hooks other library modules call (the rest, the encounters).  Not
 * installed, not scanned.
 */

#ifndef LF_SURVIVAL_PRIVATE_H
#define LF_SURVIVAL_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

#define LF_SV_CLIMATE_FIRST (223)
#define LF_SV_CLIMATES      (10)
/* gaps (G10): the regions of MAPNAMES */
#define LF_SV_REGIONS       (62)
#define LF_SV_MONTHS        (12)
#define LF_SV_HOURS         (24)
#define LF_SV_WEATHERS      (7)

/* what a provision is */
typedef enum {
	LF_SV_KIND_FOOD,
	LF_SV_KIND_WATER,
	LF_SV_KIND_SKIN,
	LF_SV_KIND_CAMP,
	LF_SV_KIND_FUEL,
	LF_SV_KIND_TINDER,
	LF_SV_KIND_REST,
	/* tavern dishes (never in the pack) */
	LF_SV_KIND_MEAL,
	LF_SV_KIND_DRINK
} LfSvKind;

/* a provision of the pack, or a tavern dish */
typedef struct {
	gchar    *id;
	gchar    *name;
	LfSvKind  kind;
	gdouble   hunger;
	gdouble   thirst;
	gdouble   warmth;
	gdouble   weight;
	gint      value;
	gint      capacity;   /* skins: draughts */
	gint      sleep;      /* camp gear, draughts: per cent of a bed's pay */
	gint      ward;       /* camp gear: per cent of encounter rolls turned away */
	gboolean  shelter;    /* camp gear: keeps rain off */
} LfSvItem;

/* a TEXTURE flat */
typedef struct {
	gint archive;
	gint record;
} LfSvFlat;

/* one row of a menu */
typedef struct {
	gchar *item;          /* a dish or provision id */
	gint   price;
} LfSvRow;

typedef struct {
	gchar     *id;
	gchar     *name;
	GArray    *regions;   /* gint */
	GArray    *climates;  /* gint */
	GArray    *region_climates; /* gint: gaps, a region whose dominant climate is one of these (empty: none) */
	gint       map_rows[2];     /* gaps: and whose centre lies in these map rows (0 .. 499) */
	GPtrArray *rows;      /* LfSvRow* */
} LfSvMenu;

typedef struct {
	/* the felt temperature */
	gdouble     climate_base[LF_SV_CLIMATES];
	gdouble     hour_scale[LF_SV_CLIMATES];
	gdouble     month[LF_SV_MONTHS];
	gdouble     hour[LF_SV_HOURS];
	gdouble     weather[LF_SV_WEATHERS];
	gdouble     interior_scale;
	gdouble     interior_offset;
	gdouble     dungeon_scale;
	gdouble     dungeon_offset;
	gdouble     altitude_start;
	gdouble     altitude_per_degree;
	gdouble     warmth[LF_EQUIP_SLOT_COUNT];
	gdouble     breathe_above;
	gdouble     wet_per_warmth;
	gdouble     wet_per_degree;
	gdouble     bands[3];

	/* fires and water */
	gdouble     fire_warmth;
	gdouble     fire_radius;
	gdouble     fire_hours;
	GArray     *fire_flats;     /* LfSvFlat */
	GArray     *fire_models;    /* guint32 ARCH3D ids (gaps: fireplaces), never NULL after a parse */
	LfSvFlat    campfire_flat;
	GArray     *water_flats;    /* LfSvFlat */
	gdouble     water_radius;

	/* the needs */
	gdouble     hunger_stages[3];
	gdouble     thirst_stages[3];
	gdouble     sleep_stages[3];
	gdouble     wetness_stages[4];
	gdouble     thirst_per_hour;
	gdouble     thirst_heat_per_ten;
	gdouble     thirst_max;
	gdouble     awake_free_hours;
	gdouble     sleep_debt_per_hour;
	gdouble     sleep_debt_max;
	gdouble     rest_bed;
	gdouble     rest_fire;
	gdouble     rest_rough;
	gdouble     rough_floor;
	gdouble     asleep_rate;
	gdouble     wet_rain;
	gdouble     wet_thunder;
	gdouble     wet_snow;
	gdouble     wet_wading;
	gdouble     wet_swim_floor;
	gdouble     wet_max;
	gdouble     dry_base;
	gdouble     dry_interior;
	gdouble     dry_fire;
	gdouble     dry_warm;
	gdouble     exposure_fatigue;
	gdouble     hurt_minutes;

	/* provisions, the starting pack, the bag foods */
	GPtrArray  *provisions;     /* LfSvItem*, the table's order */
	GHashTable *by_provision;   /* id -> LfSvItem* */
	GPtrArray  *starting;       /* LfSvRow* (item, count in price) */
	GHashTable *bag_foods;      /* id -> LfSvItem* (hunger, thirst) */

	/* the taverns */
	GPtrArray  *dishes;         /* LfSvItem* */
	GHashTable *by_dish;        /* id -> LfSvItem* */
	GPtrArray  *menus;          /* LfSvMenu* */
} LfSvData;

/*
 * lf_sv_data_parse:
 * Parses and checks both tables into @out (zeroed first); on failure
 * @out is freed again and @error names the bad record.
 */
G_GNUC_INTERNAL gboolean
lf_sv_data_parse(
	LfSvData  *out,
	GVariant  *survival,
	GVariant  *menus,
	GError   **error
);

/* frees what lf_sv_data_parse() allocated */
G_GNUC_INTERNAL void
lf_sv_data_clear(LfSvData *data);

/* the dish or provision @id (dishes first), NULL unknown */
G_GNUC_INTERNAL const LfSvItem *
lf_sv_data_find_item(
	const LfSvData *data,
	const gchar    *id
);

/* the kind's nick ("food", "meal", ...) */
G_GNUC_INTERNAL const gchar *
lf_sv_kind_nick(LfSvKind kind);


/* the parsed tables of @self */
G_GNUC_INTERNAL const LfSvData *
lf_survival_get_data(LfSurvival *self);

G_END_DECLS

#endif /* LF_SURVIVAL_PRIVATE_H */
