/*
 * lf-quest-session-world-private.h - LfQuestSessionWorld internals
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not scanned.  The instance shared by
 * lf-quest-session-world.c (the LfQuestWorld members, sites, persons,
 * items, foes, the save section) and lf-quest-session-world-town.c
 * (clicks on people, quest offers), and the test seam that replaces the
 * building and dungeon readers with synthetic sites.  Tests include it
 * after librefall.h.
 */

#ifndef LF_QUEST_SESSION_WORLD_PRIVATE_H
#define LF_QUEST_SESSION_WORLD_PRIVATE_H

#include "librefall.h"
#include "quest/lf-quest-sites-private.h"

G_BEGIN_DECLS

/* the save section of the quest world (the machine saves "quests") */
#define LF_QUEST_SESSION_WORLD_SECTION "quest-world"
#define LF_QUEST_SESSION_WORLD_STATE_VERSION (1u)

/*
 * Load ids of the persons a quest creates and of the containers holding
 * placed quest items: "QP" / "QI" in the top 16 bits, the run in the
 * next 32, the resource in the low 16 (scene load ids are hashes that
 * never use these prefixes in practice; collisions only cost a skipped
 * placement).
 */
#define LF_QUEST_PERSON_LOAD_ID(uid, resource) \
	((G_GUINT64_CONSTANT(0x5150) << 48) | (((guint64)(uid) & G_GUINT64_CONSTANT(0xffffffff)) << 16) | \
	 ((guint64)(resource) & G_GUINT64_CONSTANT(0xffff)))
#define LF_QUEST_ITEM_LOAD_ID(uid, resource) \
	((G_GUINT64_CONSTANT(0x5149) << 48) | (((guint64)(uid) & G_GUINT64_CONSTANT(0xffffffff)) << 16) | \
	 ((guint64)(resource) & G_GUINT64_CONSTANT(0xffff)))

/* a foe or item a quest placed at a site, spawned when the player is there */
typedef struct {
	guint64          uid;
	guint            resource;
	LfQuestBinding   site;
	gint             marker;
	gboolean         spawned;
} LfQswPlacement;

/* the quest foe an entity was spawned for */
typedef struct {
	guint64  uid;
	guint    foe;
} LfQswSpawnedFoe;

/*
 * M7 U7.1 (main quest block): a quest item given to a foe whose enemy
 * does not exist yet ("give item to foe", DFU Foe.QueueItem); the first
 * enemy spawned for the foe carries it
 */
typedef struct {
	guint64  uid;
	guint    foe;
	guint    item;
} LfQswFoeItem;

/*
 * a quest's Person resource: the NPC the quest created (or the questor,
 * an NPC of the world), where the quest put it and its last flags
 */
typedef struct {
	guint64          uid;
	guint            resource;
	LfNpc           *npc;          /* owned */
	gboolean         questor;      /* a world NPC (never added or removed) */
	LfQuestBinding   site;         /* where it stands; site_kind NONE: nowhere */
	gint             marker;
	guint            flags;        /* LfQuestResourceFlags */
} LfQswPerson;

/*
 * LfQswBuildingsFunc:
 * The buildings of @location as quest site candidates (test seam);
 * returns (transfer full) LfQuestSiteBuilding elements, or NULL to use
 * the block readers.
 */
typedef GPtrArray *(*LfQswBuildingsFunc) (LfQuestSessionWorld *world,
                                          LfLocation          *location,
                                          gpointer             user_data);

/*
 * LfQswDungeonFunc:
 * The quest markers of @location's dungeon (test seam); FALSE to use the
 * block readers.
 */
typedef gboolean (*LfQswDungeonFunc) (LfQuestSessionWorld *world,
                                      LfLocation          *location,
                                      GArray              *spawn_markers,
                                      GArray              *item_markers,
                                      gpointer             user_data);

struct _LfQuestSessionWorld {
	GObject              parent_instance;

	LfSession           *session;       /* weak */
	LfQuestMachine      *machine;       /* weak */
	guint                died_handler;
	guint                damage_handler;
	guint                cast_handler;
	guint                effect_handler;
	guint                npc_handler;       /* npc-clicked */
	guint                inventory_handler; /* inventory-changed (quest item drops) */
	guint                new_game_handler;  /* new-game: a fresh world */
	gulong               countdown_handler; /* notify::ui-quest-clocks-as-countdown */
	gboolean             section;           /* the save section is registered */

	GHashTable          *items;         /* "uid:resource" -> guint64 * item uid */
	GHashTable          *spawned;       /* load id (gint64 *) -> LfQswSpawnedFoe */
	GPtrArray           *placements;    /* LfQswPlacement */
	GPtrArray           *persons;       /* LfQswPerson */
	GHashTable          *reputation;    /* faction -> reputation (no FACTION.TXT data) */
	gint                 legal_reputation;
	GHashTable          *quest_factions; /* uid (gint64 *) -> faction: offered quests */
	GArray              *foe_items;     /* LfQswFoeItem (M7 U7.1) */
	GArray              *foe_spells;    /* LfQswFoeItem, item = spell id (M7 U7.1) */

	/* sites */
	GHashTable          *location_ids;  /* location id -> region << 16 | index + 1 */
	GHashTable          *site_cache;    /* "region:index" -> GPtrArray of LfQuestSiteBuilding */
	LfFactionFile       *factions;      /* FACTION.TXT when the faction table lacks it */
	gboolean             factions_tried;
	LfNameGenerator     *names;
	gboolean             names_tried;
	LfQswBuildingsFunc   buildings_func;
	LfQswDungeonFunc     dungeon_func;
	gpointer             sites_data;

	/* the world's own random stream (sites, names, offers), so binding
	 * never shifts the session's combat and loot rolls */
	LfRandom            *random;

	/* people and offers */
	LfNpc               *questor;       /* the NPC a starting quest's Questor binds to */
	LfNpc               *last_clicked;  /* QuestMachine.LastNPCClicked */
	guint64              offer_uid;     /* a prepared offer, 0 none */
	gchar               *offer_name;

	/* the notebook (DFU PlayerNotebook) */
	GPtrArray           *notes;         /* gchar ** */
	GPtrArray           *finished;      /* gchar **: finished quests' journals */
	GPtrArray           *messages;      /* gchar **: message boxes shown */
};

/* --- shared between the two source files --- */

/* the person record of a run's Person resource, or NULL */
/*
 * lf_qsw_is_questor:
 * TRUE when a world NPC (its load id) stands for a person of a running
 * quest: the questor and the other world NPCs quests bind.  The living
 * world's day plans leave them where Daggerfall puts them (the M13
 * integration).
 */
G_GNUC_INTERNAL gboolean
lf_qsw_is_questor(
	LfQuestSessionWorld *self,
	guint64              load_id
);

G_GNUC_INTERNAL LfQswPerson *
lf_qsw_find_person(
	LfQuestSessionWorld *self,
	guint64              uid,
	guint                resource
);

/* the faction record (faction table, else FACTION.TXT read here), or NULL */
G_GNUC_INTERNAL const LfFactionData *
lf_qsw_faction(
	LfQuestSessionWorld *self,
	gint                 faction_id
);

/* the player's reputation with a faction (faction table or the fallback) */
G_GNUC_INTERNAL gint
lf_qsw_get_reputation(
	LfQuestSessionWorld *self,
	gint                 faction_id
);

/* the faction of the building the player is in, 0 outside or unknown */
G_GNUC_INTERNAL gint
lf_qsw_building_faction(
	LfQuestSessionWorld *self,
	gint                 key
);

/* the world's random stream, seeded from the session seed on first use */
G_GNUC_INTERNAL LfRandom *
lf_qsw_random(LfQuestSessionWorld *self);

/* connects / disconnects the town handlers (lf-quest-session-world-town.c) */
G_GNUC_INTERNAL void
lf_qsw_town_connect(LfQuestSessionWorld *self);

G_GNUC_INTERNAL void
lf_qsw_town_disconnect(LfQuestSessionWorld *self);

/* U8.2: restores what running quests need and the world lost (the
 * guidance's "repair active quests"); returns the things restored */
G_GNUC_INTERNAL guint
lf_qsw_repair(LfQuestSessionWorld *self);

/* forgets the prepared offer (a new game, a load) */
G_GNUC_INTERNAL void
lf_qsw_clear_offer(LfQuestSessionWorld *self);

/* --- test seam --- */

/*
 * lf_quest_session_world_set_sites_funcs:
 * Replaces the building and dungeon readers (either may be NULL to keep
 * the reader); clears the site cache.
 */
void
lf_quest_session_world_set_sites_funcs(
	LfQuestSessionWorld *self,
	LfQswBuildingsFunc   buildings_func,
	LfQswDungeonFunc     dungeon_func,
	gpointer             user_data
);

/* the number of placements (items and foes) and persons the world tracks */
guint
lf_quest_session_world_get_placement_count(LfQuestSessionWorld *self);

G_END_DECLS

#endif /* LF_QUEST_SESSION_WORLD_PRIVATE_H */
