/*
 * lf-captain-private.h - LfCaptain's insides, shared by lf-captain.c,
 * lf-captain-world.c and lf-captain-draw.c
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef LF_CAPTAIN_PRIVATE_H
#define LF_CAPTAIN_PRIVATE_H

#include "librefall.h"
#include "sea/lf-sea-private.h"
#include "sea/lf-naval-private.h"

G_BEGIN_DECLS

#define LF_CAPTAIN_UNITS (LF_SHIP_DF_UNITS_PER_METRE)
/* the lockers' load ids: far above the scenes' (ship id added) */
#define LF_CAPTAIN_LOCKER_LOAD_ID (G_GUINT64_CONSTANT(0xcab1000000000000))
/* where a locker is: in its ship, not in the scene */
static const gfloat nowhere[3] = { 0.0f, 0.0f, 0.0f };

/* a location with a dungeon, for the ocean holes */
typedef struct {
	gint region;
	gint index;
	gint map_x;
	gint map_y;
} LfCaptainPlace;

/* an island's collision chunk in the exterior's collision world */
typedef struct {
	guint  chunk;
	gfloat origin[3];
} LfCaptainIslandChunk;

/* M15 (U15.3): a ship's walkable deck in the exterior's collision world */
typedef struct {
	LfSceneObject *object;         /* owned: her deck's collision, moved with her */
	LfShipClass    klass;
} LfCaptainDeck;

#define LF_CAPTAIN_SHIP_CLASSES (LF_SHIP_CLASS_CARRACK + 1)

/* a source of sinkings listened to */
typedef struct {
	GWeakRef source;
	gulong   sunk_id;
	gulong   attacked_id;
} LfCaptainSource;

struct _LfCaptain {
	GObject      parent_instance;

	LfSession   *session;          /* weak */
	gchar       *owner;            /* the hook owner */
	LfConfig    *config;           /* owned */
	gulong       config_id;
	LfHookBus   *hooks;            /* owned */
	LfSea       *sea;              /* owned */
	gulong       sea_changed_id;

	LfSeaMarket *market;           /* owned */
	GPtrArray   *contracts;        /* LfSeaContract *: active first, then finished */
	GHashTable  *letters;          /* region (int) set */
	GHashTable  *charts;           /* area (int) set */
	GHashTable  *found;            /* feature id -> LfSeaFeature * (dived wrecks, holes) */
	GHashTable  *holds;            /* ship id -> guint[LF_SEA_GOOD_COUNT] */
	GHashTable  *lockers;          /* ship id -> LfContainer * */
	GHashTable  *visited;          /* island id set */
	GHashTable  *chart_cache;      /* area -> GPtrArray of the area's features (not saved) */
	GArray      *dungeons;         /* LfCaptainPlace, made on first need */
	GArray      *towns;            /* LfCaptainPlace of the towns, made on first need */
	gboolean     places_tried;
	gboolean     restored;         /* a save section was read */
	gdouble      last_delta;       /* the tick's seconds (the pre-update's) */

	/* sailing cabins */
	guint        cabin_ship;       /* the ship whose cabin the player is in */
	gboolean     cabin_anchored;   /* her anchor was down when the player went below */

	/* the drowned dungeon */
	gchar       *flooded;          /* its space key, NULL elsewhere */
	gboolean     flood_pending;    /* entered: flood once the scene is there */
	/* the gaps unit: the drowned dungeon's water monsters (sea.water-monsters) */
	gboolean     flood_entering;   /* the dive's dungeon is being built: its markers are filtered */
	gfloat       flood_y;          /* the flood's surface, engine Y (valid once flooded) */
	gboolean     flood_y_valid;
	LfEntityManager *spawn_filtered; /* weak: the manager our spawn filter is on */

	/* the Eltheric Ocean */
	gboolean     in_ocean;
	gboolean     bound_said;
	GHashTable  *island_chunks;    /* island id -> LfCaptainIslandChunk * */
	/* the gaps unit: the ocean floor under the player out there */
	guint        floor_chunk;      /* its static chunk, 0 none */
	gfloat       floor_origin[3];
	gdouble      floor_world[2];   /* its middle, world X and Z */

	/* detailed ships: the models and the walkable decks */
	LfMesh              *ship_models[LF_CAPTAIN_SHIP_CLASSES];     /* owned, resolved once */
	LfCollisionGeometry *deck_geometry[LF_CAPTAIN_SHIP_CLASSES];   /* owned, from the models */
	gboolean             builtin_model[LF_CAPTAIN_SHIP_CLASSES];   /* the gaps unit: ours, not a mod's */
	GHashTable          *decks;        /* ship id -> LfCaptainDeck * */
	LfCollisionWorld    *deck_world;   /* owned: the collision world the decks are in */
	guint                deck_ship;    /* the deck the player stands on (not at her helm) */

	/* the objective sources */
	GPtrArray   *sources;          /* LfCaptainSource * */

	/* the map's markers */
	GWeakRef     map_model;

	gpointer       view;           /* lf-captain-draw.c's side */
	GDestroyNotify view_free;
};

/* lf-captain.c: the player's world point (the helm ship's when at a helm) */
gboolean
lf_captain_reference_point(
	LfCaptain *self,
	gdouble   *world_x,
	gdouble   *world_z
);

/* lf-captain.c: a message on the HUD */
void
lf_captain_say(
	LfCaptain   *self,
	const gchar *text
);

/* lf-captain.c: emits ::changed */
void
lf_captain_emit_changed(LfCaptain *self);

/* lf-captain.c: the dungeon and town lists, read once from MAPS */
void
lf_captain_load_places(LfCaptain *self);

/* lf-captain-world.c: the cabins' interior builder on the world */
void
lf_captain_register_cabins(LfCaptain *self);

/* lf-captain-world.c: the open water function on the sea */
void
lf_captain_register_open_water(LfCaptain *self);

/* lf-captain-world.c: the space changed (cabins, drowned dungeon, islands) */
void
lf_captain_space_changed(LfCaptain *self);

/* lf-captain-world.c: forgets the islands' collision chunks */
void
lf_captain_drop_islands(
	LfCaptain *self,
	gboolean   remove
);

/* lf-captain-deck.c: the decks' tick (before the player moves) */
void
lf_captain_update_decks(LfCaptain *self);

/* lf-captain-deck.c: takes every deck out of the collision world */
void
lf_captain_drop_decks(LfCaptain *self);

/* lf-captain-deck.c: frees an LfCaptainDeck (the decks table's values) */
void
lf_captain_deck_free(gpointer data);

/* lf-captain-deck.c: forgets the resolved models (a new game, a load) */
void
lf_captain_forget_ship_models(LfCaptain *self);

/* the gaps unit: whether the escorted merchantman of @contract sails as
 * a naval ship (drawn by the sea, not by the captain) */
gboolean
lf_captain_escort_at_sea(
	LfCaptain     *self,
	LfSeaContract *contract
);


/* lf-captain-world.c: the drowned dungeons' water monsters (the gaps unit) */
void
lf_captain_watch_spawns(LfCaptain *self);

void
lf_captain_unwatch_spawns(LfCaptain *self);

void
lf_captain_wet_aquatics(LfCaptain *self);

G_END_DECLS

#endif /* LF_CAPTAIN_PRIVATE_H */
