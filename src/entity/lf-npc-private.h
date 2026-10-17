/*
 * lf-npc-private.h - rules shared by the people sources (U6.3)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  The data-free rules of Daggerfall
 * Unity's StaticNPC (name seeds, races, genders), MobilePersonNPC and
 * MobilePersonBillboard (the townsfolk archives, faces and animation
 * records), RDBLayout.IsNPCFlat, TextureReader.IsChildNPCTexture,
 * PlayerActivate.StaticNPCClick (the default service of a click) and the
 * mutable parts of CityNavigation (occupied cells, the ground) and
 * MobilePersonMotor (what the walker knows of the player).  Ported from
 * Daggerfall Unity (MIT License, Copyright (C) 2009-2023 Daggerfall
 * Workshop); the numbers below are Daggerfall Unity's code constants,
 * not game data.  Exported (not G_GNUC_INTERNAL) so tests/test-npcs.c
 * can check the rules directly.  See docs/entity/npcs.org.
 */

#ifndef LF_NPC_PRIVATE_H
#define LF_NPC_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- constants (Daggerfall Unity) --- */

/* RMB people flags: bit 5 marks a woman (StaticNPC.SetLayoutData) */
#define LF_NPC_FLAG_FEMALE           (32)

/* MobilePersonMotor */
#define LF_NPC_MOBILE_SPEED          (1.3f)   /* metres per second */
#define LF_NPC_MOBILE_IDLE_DISTANCE  (2.5f)   /* a still player this close stops them */
#define LF_NPC_MOBILE_DOWNGRADE      (0.20f)  /* chance to keep walking onto a worse tile */
#define LF_NPC_MOBILE_RANDOM_TURN    (0.025f) /* chance to turn at random on each seek */
#define LF_NPC_MOBILE_MAX_SEEKS      (4)      /* more failed seeks recycle the walker */

/* MobilePersonBillboard: 4 frames per second walking, 1 standing */
#define LF_NPC_MOBILE_MOVE_FPS       (4.0f)
#define LF_NPC_MOBILE_IDLE_FPS       (1.0f)
#define LF_NPC_MOBILE_IDLE_RECORD    (5)
#define LF_NPC_MOBILE_GUARD_IDLE_RECORD (15)

/* MobilePersonNPC: outfit and face variants per race and gender */
#define LF_NPC_OUTFIT_VARIANTS       (4)
#define LF_NPC_FACE_VARIANTS         (24)
#define LF_NPC_GUARD_ARCHIVE         (399)
#define LF_NPC_GUARD_CHANCE          (32)     /* one townsperson in 32 is a guard */

/* PopulationManager */
#define LF_NPC_POPULATION_PER_16_BLOCKS (24)
#define LF_NPC_POPULATION_TICK       (0.1)    /* seconds between population updates */
#define LF_NPC_SPAWN_RADIUS_CELLS    (96)
#define LF_NPC_RECYCLE_DISTANCE      (150.0f)
#define LF_NPC_VISIBLE_POP_RANGE     (120.0f)
#define LF_NPC_OUTSIDE_RECT_MARGIN   (2500.0f * LF_WORLD_SCALE)

/* PlayerEntity.SpawnCityGuards */
#define LF_NPC_CITY_WATCH_MOBILE_ID  (146)
#define LF_NPC_MAX_ACTIVE_GUARDS     (5)
#define LF_NPC_GUARD_FROM_NPC_RANGE  (77.5f)
#define LF_NPC_GUARD_SPAWN_MIN       (12.8f)
#define LF_NPC_GUARD_SPAWN_MAX       (51.2f)

/* how long townsfolk flee after a crime nearby, and how far it is heard */
#define LF_NPC_FLEE_SECONDS          (10.0f)
#define LF_NPC_FLEE_RANGE            (77.5f)

/* Services.GuildNpcServices.TG_Spymaster: talks outside a faction building */
#define LF_NPC_FACTION_TG_SPYMASTER  (806)
/* StaticNPC.IsChildNPCData: the faction of children */
#define LF_NPC_FACTION_CHILDREN      (514)

/* --- static NPC rules (StaticNPC, RDBLayout, TextureReader) --- */

/*
 * lf_npc_is_people_archive:
 * RDBLayout.NPCFlatArchives: TEXTURE archives that hold people (334,
 * 346, 357, 175 .. 184).
 */
gboolean
lf_npc_is_people_archive(gint archive);

/* TextureReader.IsChildNPCTexture */
gboolean
lf_npc_is_child_texture(
	gint archive,
	gint record
);

/* StaticNPC.GetPositionHash: x ^ y << 2 ^ z >> 2 */
gint
lf_npc_position_hash(
	gint x,
	gint y,
	gint z
);

/*
 * lf_npc_name_seed:
 * StaticNPC.SetLayoutData: (int)position ^ buildingKey + locationIndex
 * (C# precedence: the sum first).  @building_key is the packed key, or
 * LF_BUILDING_KEY_NONE outside (Daggerfall Unity's 0).
 */
gint
lf_npc_name_seed(
	gint64 position,
	gint   building_key,
	gint   location_index
);

/* the gender bit of RMB and RDB people flags */
LfMobileGender
lf_npc_gender_from_flags(guint flags);

/*
 * lf_npc_gender_from_flats_cfg:
 * StaticNPC.SetLayoutData for exterior flats: the RMB gender bit is
 * invalid there, FLATS.CFG's gender field decides ("2" anywhere means
 * female).  Returns @fallback without a field.
 */
LfMobileGender
lf_npc_gender_from_flats_cfg(
	const gchar    *gender,
	LfMobileGender  fallback
);

/* RaceTemplate.GetRaceFromFactionRace (FactionFile.FactionRaces) */
LfRace
lf_npc_race_from_faction_race(gint faction_race);

/*
 * lf_npc_region_race:
 * PlayerGPS.GetRaceOfCurrentRegion: (Races)MapsFile.RegionRaces + 1,
 * Breton for an unknown region.
 */
LfRace
lf_npc_region_race(gint region);

/* PlayerGPS.GetNameBankOfCurrentRegion: MapsFile.RegionRaces as a bank */
LfNameBank
lf_npc_region_name_bank(gint region);

/* StaticNPC.GetRaceFromFactionRace with the region fallback */
LfRace
lf_npc_race_for_faction(
	const LfFactionData *faction,
	gint                 region
);

/* the buildings RMBLayout.IsShop counts as shops */
gboolean
lf_npc_building_is_shop(gint building_type);

/* Temple.IsDivine: the eight divine factions */
gboolean
lf_npc_faction_is_divine(gint faction_id);

/*
 * lf_npc_default_service:
 * @faction: (nullable): the person's faction
 * @has_guild_services: the faction offers guild services
 *   (lf_guild_manager_get_npc_services() is not empty)
 * @building_type: the type of the building the person is in, -1 outside
 * @building_faction: (nullable): the building's owning faction
 *
 * PlayerActivate.StaticNPCClick as a service: guild members (unless a
 * holy order member outside a divine temple, or the Thieves Guild's
 * spymaster outside a faction building) serve, a witches coven serves,
 * merchants trade in shops, bank in banks, rent in taverns; everyone
 * else talks.
 */
LfNpcService
lf_npc_default_service(
	const LfFactionData *faction,
	gboolean             has_guild_services,
	gint                 building_type,
	const LfFactionData *building_faction
);

/*
 * lf_npc_people_hidden:
 * DaggerfallInterior.AddPeople: the people of a closed shop, or of a
 * closed non-shop building up to House4, stay away, except in a guild
 * hall open to its members at any hour and in a Thieves Guild or Dark
 * Brotherhood house (House2 with a faction) the player belongs to.
 */
gboolean
lf_npc_people_hidden(
	gint     building_type,
	gboolean open,
	gboolean hall_access_anytime,
	gboolean member_of_house_faction,
	gint     building_faction_id
);

/* --- townsfolk (MobilePersonNPC, MobilePersonBillboard) --- */

/*
 * lf_npc_mobile_display_race:
 * Only Breton, Redguard and Nord townsfolk have billboards; every other
 * race is shown as a Breton.
 */
LfRace
lf_npc_mobile_display_race(LfRace race);

/*
 * lf_npc_mobile_population_race:
 * PopulationManager.GetEntityRace: the climate's people (a
 * FactionFile.FactionRaces value) as a townsfolk race.
 */
LfRace
lf_npc_mobile_population_race(gint climate_people);

/* the billboard archive of a townsperson (MobilePersonBillboard.SetPerson) */
gint
lf_npc_mobile_archive(
	LfRace          race,
	LfMobileGender  gender,
	gint            variant,
	gboolean        guard
);

/* the talk portrait of a townsperson (MobilePersonNPC.SetPerson) */
gint
lf_npc_mobile_face(
	LfRace          race,
	LfMobileGender  gender,
	gint            variant,
	gint            face_variant
);

/*
 * lf_npc_mobile_view:
 * MobilePersonBillboard's MoveAnims: the walking record (0 .. 4) and
 * mirroring for a viewing orientation 0 .. 7 (0 the person's front).
 */
void
lf_npc_mobile_view(
	gint      orientation,
	gint     *record,
	gboolean *flip
);

/*
 * lf_npc_view_orientation:
 * The orientation 0 .. 7 a viewer at @viewer sees a person at @position
 * heading @yaw from (as LfMobileBillboard: 0 the front, 4 the back).
 */
gint
lf_npc_view_orientation(
	const gfloat *position,
	gfloat        yaw,
	const gfloat *viewer
);

/* --- navigation internals (CityNavigation flags, the ground) --- */

/*
 * lf_npc_load_rmb:
 * The RMB block at (@x, @y) of a town's grid, resolved as the location
 * builder does.  %LF_ERROR_NOT_FOUND when the block is missing.
 */
LfRmbBlock *
lf_npc_load_rmb(
	LfBlocksFile  *blocks,
	LfLocation    *location,
	guint          x,
	guint          y,
	GError       **error
);

/* CityNavigation.TileFlags.Occupied */
void
lf_city_navigation_set_occupied(
	LfCityNavigation *self,
	gint              x,
	gint              y,
	gboolean          occupied
);

gboolean
lf_city_navigation_is_occupied(
	LfCityNavigation *self,
	gint              x,
	gint              y
);

/*
 * lf_city_navigation_set_ground_func:
 * WorldToScenePosition's refineY: cell_to_world() samples @func (the
 * overworld's terrain) for the height of a cell; without it a cell
 * lies at the origin's height.
 */
void
lf_city_navigation_set_ground_func(
	LfCityNavigation *self,
	LfGroundFunc      func,
	gpointer          user_data
);

/* the engine position of the grid's south-west corner */
void
lf_city_navigation_get_origin(
	LfCityNavigation *self,
	gfloat           *out
);

/*
 * lf_city_navigation_keep_inside_walls:
 * A walled town's people stay inside its walls.  @grid is @width x
 * @height cell bytes (0 blocked).  The walkable cells joined to the
 * grid's edge (4-neighbourhood) are the land outside the town; when
 * fewer than LF_CITY_NAVIGATION_WALLED_SHARE percent of the walkable
 * cells of the grid's central half are among them, the town is walled
 * (the gates are drawn on the automap, so the inside is cut off) and
 * the outside cells are blocked.  Open towns, whose streets run out to
 * the edge, keep every cell.  Returns the number of cells blocked.
 * Daggerfall Unity's CityNavigation has no such rule: its townsfolk
 * walk the snow outside Daggerfall's walls.
 */
guint
lf_city_navigation_keep_inside_walls(
	guint8 *grid,
	guint   width,
	guint   height
);

/* the number of RMB blocks the grid covers (population size) */
guint
lf_city_navigation_get_block_count(LfCityNavigation *self);

/* --- the walker (MobilePersonMotor) --- */

/* the walker's state, in MobilePersonMotor's terms */
typedef enum {
	LF_MOBILE_NPC_STATE_SEEKING,
	LF_MOBILE_NPC_STATE_MOVING,
	LF_MOBILE_NPC_STATE_IDLE
} LfMobileNpcState;

/*
 * lf_mobile_npc_set_surroundings:
 * What the motor reads of the world each tick: the player's feet,
 * whether the player stands still (with the other conditions of
 * MobilePersonMotor's stop: weapon sheathed, visible, not in beast
 * form, no enemy nearby, folded into @stopping), and the collision world
 * IsDirectionClear casts against (nullable).
 */
void
lf_mobile_npc_set_surroundings(
	LfMobileNpc      *self,
	const gfloat     *player,
	gboolean          stopping,
	LfCollisionWorld *collision
);

LfMobileNpcState
lf_mobile_npc_get_state(LfMobileNpc *self);

/* failed seeks in a row (PopulationManager recycles above 4) */
guint
lf_mobile_npc_get_seek_count(LfMobileNpc *self);

/* whole tiles walked since the spawn (hidden until the first) */
guint
lf_mobile_npc_get_move_count(LfMobileNpc *self);

/* the cell the walker stands on (or walks from) */
void
lf_mobile_npc_get_cell(
	LfMobileNpc *self,
	gint        *x,
	gint        *y
);

/* the cell it walks to (-1, -1 while seeking) */
void
lf_mobile_npc_get_target_cell(
	LfMobileNpc *self,
	gint        *x,
	gint        *y
);

/* releases the cells it holds on @navigation (MobilePersonMotor.ClearMotor) */
void
lf_mobile_npc_release(
	LfMobileNpc      *self,
	LfCityNavigation *navigation
);

/* the floating origin: the target moves with everything else */
void
lf_mobile_npc_translate(
	LfMobileNpc  *self,
	const gfloat *offset
);

/*
 * lf_mobile_npc_flee:
 * Makes the walker prefer tiles away from @from for @seconds (crimes
 * in sight); it walks at twice the speed meanwhile.
 */
void
lf_mobile_npc_flee(
	LfMobileNpc  *self,
	const gfloat *from,
	gfloat        seconds
);

gboolean
lf_mobile_npc_is_fleeing(LfMobileNpc *self);

/* the walk animation clock in seconds (frames are picked when drawing) */
gfloat
lf_mobile_npc_get_anim_time(LfMobileNpc *self);

/* --- the manager --- */

/* orders guint64 load ids (sorted save states) */
gint
lf_npc_compare_load_ids(
	gconstpointer a,
	gconstpointer b
);

/*
 * lf_npc_manager_place:
 * Replaces the people for the session's current space at once (what a
 * space change does); exposed for tests and lf.npc.refresh().
 */
void
lf_npc_manager_place(
	LfNpcManager *self,
	LfSession    *session
);

/* the walker of a mobile person, NULL for anyone else */
LfMobileNpc *
lf_npc_manager_get_walker(
	LfNpcManager *self,
	LfNpc        *npc
);

/* the number of townsfolk walking now */
guint
lf_npc_manager_get_mobile_count(LfNpcManager *self);

/* the most townsfolk the town allows (PopulationManager.MaxPopulation) */
guint
lf_npc_manager_get_max_population(LfNpcManager *self);

/*
 * lf_npc_manager_get_flat_index:
 * The scene billboard a static person is drawn as (the interior's or
 * dungeon's scene, or the town's pixel scene); FALSE for none.
 */
gboolean
lf_npc_manager_get_flat_index(
	LfNpcManager *self,
	LfNpc        *npc,
	guint        *index
);

/*
 * lf_npc_manager_spawn_defenders_private:
 * The town watch answering @monster (U12.4, docs/crime/town-watch.org):
 * up to @count friendly city watch defenders, guards among the
 * townsfolk within @radius of the monster first, the rest from streets
 * around it.  Each is added to @out (nullable, the entity manager owns
 * them).  Returns the number spawned; 0 with %LF_ERROR_NOT_ALLOWED
 * outside a town or without enemy data, 0 without an error at the
 * watch's cap.
 */
guint
lf_npc_manager_spawn_defenders_private(
	LfNpcManager  *self,
	LfSession     *session,
	LfEntity      *monster,
	guint          count,
	gfloat         radius,
	GPtrArray     *out,
	GError       **error
);

G_END_DECLS

#endif /* LF_NPC_PRIVATE_H */
