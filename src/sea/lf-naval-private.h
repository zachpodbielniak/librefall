/*
 * lf-naval-private.h - LfNaval's insides, shared by lf-naval.c and
 * lf-naval-draw.c
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_NAVAL_PRIVATE_H
#define LF_NAVAL_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* the naval side of one of the player's ships */
typedef struct {
	GPtrArray *roster;       /* LfCrewMember *, owned */
	gdouble    reload[2];    /* port, starboard: seconds to ready */
	gdouble    rigging;      /* 0 .. 1 */
} LfNavalFleetState;

struct _LfNaval {
	GObject      parent_instance;

	LfSession   *session;          /* weak */
	LfSea       *sea;              /* owned */
	gulong       sea_changed_id;
	LfConfig    *config;           /* owned */
	LfHookBus   *hooks;            /* owned */
	gchar       *owner;            /* the hook owner */
	GObject     *travel;           /* weak: the LfTravel whose "travelled" we hear */
	gulong       travel_id;

	GPtrArray   *ships;            /* LfNavalShip *, owned */
	guint        next_id;
	GArray      *shots;            /* LfNavalProjectile */
	GHashTable  *fleet;            /* fleet id -> LfNavalFleetState * */
	guint        names;            /* the crews' name counter */
	guint32      rng;              /* xorshift32 state (saved) */
	gboolean     infamous;

	/* boarding */
	guint        boarding;         /* the naval id being boarded, 0 none */
	guint        boarding_fleet;   /* the player's ship she was boarded from */
	guint        fighters_wanted;  /* foes to put on her deck */
	guint        fighters_after;   /* hands that strike when they fall */
	GArray      *fighters;         /* guint64 load ids */
	gboolean     spawned;
	gboolean     won;
	guint        prize;            /* a won ship waiting for a claim */
	GArray      *prizes;           /* guint fleet ids taken as prizes */
	guint        reboard;          /* fleet id to take the helm of once outside */
	/* the gaps unit (G6): a boarding fought on the decks (runtime only: a
	 * load cuts the grapples) */
	gboolean     deck_mode;        /* the fight is on the two ships' decks */
	guint        deck_allies;      /* the player's hands put on the decks */
	gint         deck_helm_state;  /* the player's ship's state before the fight (LfShipState) */
	gdouble      deck_off_since;   /* the clock when the player left both decks, <0 on them */
	gboolean     reboard_anchor;   /* the player's ship was at anchor: put it down again at the helm */

	/* lanes */
	GPtrArray   *lanes;            /* LfSeaLane *, owned */
	GHashTable  *surveyed;         /* survey cells looked at */
	GHashTable  *ports;            /* "x,y" -> port name (port towns found) */
	GArray      *towns;            /* TownRef: the maps' towns, read once */
	gboolean     towns_read;
	gdouble      survey_timer;
	gdouble      traffic_timer;
	gdouble      lane_ambush_timer;
	guint        lane_minutes;

	/* crossings */
	gboolean     crossing_ship;    /* the travel asked for is a ship passage */
	gint         crossing[4];      /* from x, y, to x, y */
	guint        passage;          /* the passage ship's fleet id */
	gint         passage_to[2];
	gdouble      passage_quiet;    /* seconds without a hostile near */
	/* the gaps unit: the ambush cuts the voyage on the way */
	gint         crossing_minutes; /* the voyage's minutes asked for */
	gint         crossing_cut;     /* the minute the ambush falls, -1 none */
	gint         passage_minutes;  /* the voyage's minutes still to pass (saved) */
	GHashTable  *lost;             /* "LANE:K:VOYAGE": lane merchants sunk or taken (saved) */
	/* the gaps unit: courses the captain sets (ship id -> Course*; runtime) */
	GHashTable  *courses;

	/* the helm's keys */
	gboolean     crouch_held;
	gint         last_day;
	gboolean     restored;
	gdouble      clock;            /* seconds stepped (the swell) */
};

/* lf-naval.c: the player's helm ship, or NULL */
LfShip *
lf_naval_helm_ship(LfNaval *self);

/* lf-naval.c: a boolean option */
gboolean
lf_naval_config_bool(
	LfNaval     *self,
	const gchar *name
);

/* lf-sea-draw.c: one ship of no fleet, her canvas in @canvas (r, g, b),
 * with the light of the last lf_sea_draw() */
void
lf_sea_draw_other_ship(
	LfSea        *self,
	const LfShip *ship,
	const guint8 *canvas,
	gdouble       time
);

/* lf-sea-draw.c: a shot in flight at an engine position */
void
lf_sea_draw_shot(
	LfSea        *self,
	const gfloat *at,
	gboolean      splash
);

G_END_DECLS

#endif /* LF_NAVAL_PRIVATE_H */
