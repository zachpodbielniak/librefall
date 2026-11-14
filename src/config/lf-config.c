/*
 * lf-config.c - librefall configuration (YAML schema + values)
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The property table below is the configuration schema.  Values are
 * stored as one GValue per property; YAML loading stages every parsed
 * value, validates all of them, and only then applies them so a bad
 * file never leaves a half-applied configuration behind.
 */

#include "librefall.h"

#include <yaml-glib.h>
#include <math.h>
#include <string.h>
#include <errno.h>

/* sections whose keys are GObject properties, in output order */
static const gchar * const property_sections[] = {
	"arena2", "video", "camera", "controls", "world", "world-pack", "start", "travel", "map", "audio", "ui",
	"enhancements", "magic", "quests", "macros", "achievements", "colour", "explore", "steeds", "loot", "foes", "progression", "death", "arrows", "combat", "wallet", "supply", "ai", "delves", "professions", "fishing", "worldquests", "hunts", "gates", "world-bosses", "estate", "business", "invest", "living", "survival", "law", "activities", "weather", "vr", "a11y", "sea", "bots", "bigcontent", "controller", "transmog", "photo", "saves", "mods", "debug",
	"replacements", "dfmod", "assets", "morrowind", "online", "multibox", "sandbox", "economy", "control", "autoplay", "brain", "look",
	"guilds", "rules", NULL
};

enum {
	PROP_0,

	/* arena2: */
	PROP_ARENA2_PATH,
	PROP_ARENA2_AUTODETECT,
	PROP_ARENA2_SEARCH_PATHS,

	/* video: */
	PROP_VIDEO_WIDTH,
	PROP_VIDEO_HEIGHT,
	PROP_VIDEO_FULLSCREEN,
	PROP_VIDEO_VSYNC,
	PROP_VIDEO_TARGET_FPS,
	PROP_VIDEO_FOV,
	PROP_VIDEO_INTRO,
	PROP_VIDEO_TEXTURE_FILTER,
	PROP_VIDEO_RETRO_MODE,
	PROP_VIDEO_DUNGEON_TEXTURES,
	PROP_VIDEO_RENDER_SCALE,
	/* M14 (U14.1): lighting */
	PROP_VIDEO_SHADOWS,
	PROP_VIDEO_SHADOW_DISTANCE,
	PROP_VIDEO_SPELL_SHADOWS,
	PROP_VIDEO_VOLUMETRIC_AIR,
	PROP_VIDEO_VOLUMETRIC_DENSITY,
	PROP_VIDEO_CLUSTERED_LIGHTS,
	PROP_VIDEO_INTERIOR_LIGHTING,
	PROP_VIDEO_LUT_TIME_OF_DAY,
	PROP_VIDEO_LUT_STRENGTH,
	PROP_VIDEO_LUT_DIR,
	PROP_VIDEO_COLOUR_LUT,
	PROP_VIDEO_VR,

	/* camera: */
	PROP_CAMERA_MODE,
	PROP_CAMERA_DISTANCE,
	PROP_CAMERA_SHOULDER_OFFSET,
	PROP_CAMERA_MOUSE_SENSITIVITY,
	PROP_CAMERA_INVERT_Y,
	PROP_CAMERA_ZOOM_MIN_DISTANCE,
	PROP_CAMERA_ZOOM_MAX_DISTANCE,
	PROP_CAMERA_ZOOM_STEP,
	PROP_CAMERA_ZOOM_SPEED,

	/* controls: */
	PROP_CONTROLS_HEAD_BOBBING,
	PROP_CONTROLS_TOGGLE_SNEAK,
	PROP_CONTROLS_HANDEDNESS,
	PROP_CONTROLS_WEAPON_SWING_MODE,
	PROP_CONTROLS_WEAPON_SENSITIVITY,
	PROP_CONTROLS_CAMERA_RECOIL,
	PROP_CONTROLS_INSTANT_REPAIRS,
	PROP_CONTROLS_ALLOW_MAGIC_REPAIRS,
	PROP_CONTROLS_ENABLE_CONTROLLER,
	PROP_CONTROLS_JOYSTICK_DEADZONE,
	PROP_CONTROLS_MOUSE_SMOOTHING,
	PROP_CONTROLS_BOW_DRAWBACK,
	PROP_CONTROLS_JOYSTICK_LOOK_SENSITIVITY,
	PROP_CONTROLS_JOYSTICK_CURSOR_SENSITIVITY,
	PROP_CONTROLS_JOYSTICK_MOVEMENT_THRESHOLD,
	PROP_CONTROLS_CAMERA_ZOOM_MODIFIER,

	/* world: */
	PROP_WORLD_START_LOCATION,
	PROP_WORLD_START_REGION,
	PROP_WORLD_VIEW_DISTANCE,
	PROP_WORLD_TIME_SCALE,
	PROP_WORLD_RANDOM_ENCOUNTERS,
	PROP_WORLD_WEATHER,

	/* start: */
	PROP_START_CELL_X,
	PROP_START_CELL_Y,
	PROP_START_IN_DUNGEON,
	PROP_START_LOCATION,
	PROP_START_QUICK_CHARACTER,
	PROP_START_QUICK_CLASS,
	PROP_START_SKIP_INTRO,
	PROP_START_SKIP_CHARGEN,
	PROP_START_TUTORIAL,

	/* travel, map (M8 lanes, applied by the M6 contract) */
	PROP_TRAVEL_RANDOM_ENCOUNTERS,
	PROP_TRAVEL_SHIP_PASSAGE,
	PROP_TRAVEL_ROADS,              /* M10 (U10.2) */
	PROP_TRAVEL_REALTIME,
	PROP_TRAVEL_MAX_RATE,
	PROP_TRAVEL_STOP_AT_PLACES,
	PROP_TRAVEL_REST,
	PROP_TRAVEL_AUTOPILOT,
	PROP_TRAVEL_VIEW,
	PROP_TRAVEL_DISCOVER_ON_APPROACH,
	PROP_TRAVEL_DISCOVERY_RADIUS,
	PROP_TRAVEL_PORTAL_STONE,
	PROP_TRAVEL_CARRIAGES,
	PROP_MAP_DUNGEON_MEMORY,
	PROP_MAP_SHOW_ALL_BUILDINGS,

	/* audio: */
	PROP_AUDIO_ENABLED,
	PROP_AUDIO_MASTER_VOLUME,
	PROP_AUDIO_MUSIC_VOLUME,
	PROP_AUDIO_SFX_VOLUME,
	PROP_AUDIO_POSITIONAL_SFX,
	PROP_AUDIO_SOUNDFONT,
	PROP_AUDIO_MUSIC_ENABLED,
	PROP_AUDIO_ALTERNATE_MUSIC,

	/* ui: */
	PROP_UI_SKIN,
	PROP_UI_THEME,
	PROP_UI_SCALE,
	PROP_UI_CROSSHAIR,
	PROP_UI_QUEST_CLOCKS_AS_COUNTDOWN,
	PROP_UI_ADDONS_ENABLED,
	PROP_UI_ADDONS_DISABLED,
	PROP_UI_MODERN_TALK_STYLE,
	PROP_UI_SHOP_QUALITY,
	PROP_UI_SHOP_QUALITY_HUD_DELAY,
	PROP_UI_ILLEGAL_REST_WARNING,
	PROP_UI_LARGE_HUD,
	PROP_UI_LARGE_HUD_DOCKED,
	PROP_UI_LARGE_HUD_UNDOCKED_SCALE,
	PROP_UI_LARGE_HUD_UNDOCKED_ALIGNMENT,
	PROP_UI_LARGE_HUD_UNDOCKED_OFFSET_WEAPON,
	PROP_UI_INTERACTION_MODE_ICON,
	PROP_UI_TOOLTIPS,
	PROP_UI_DUNGEON_EXIT_WAGON_PROMPT,
	PROP_UI_ENHANCED_ITEM_LISTS,
	PROP_UI_QUEST_TRACKER,
	PROP_UI_QUEST_BEACON,
	PROP_UI_QUEST_HERALD,
	PROP_UI_ACTION_BARS,
	PROP_UI_ACTION_BAR_COUNT,
	PROP_UI_ACTION_BAR_SHOWN,
	PROP_UI_ACTION_BAR_PAGES,
	PROP_UI_MODERN_HUD,
	PROP_UI_WORLD_TOOLTIPS,
	PROP_UI_QUICK_LOOT,
	PROP_UI_TARGET_FRAME,
	PROP_UI_PICKUP_FEED,
	PROP_UI_HIT_NUMBERS,
	PROP_UI_NAMEPLATES,
	PROP_UI_DAMAGE_FLASH,
	PROP_UI_MODE_WHEEL,
	PROP_UI_HUD_TEXT_SCALE,
	PROP_UI_ACHIEVEMENT_TOASTS,
	PROP_UI_ACHIEVEMENT_TOAST_SECONDS,
	PROP_UI_MAIN_MENU,
	PROP_UI_TUTORIALS,
	PROP_UI_LOADING_SCREENSHOTS,
	PROP_UI_LANGUAGE,
	PROP_UI_TRANSLATION_PACK,
	PROP_UI_FALLBACK_FONT,
	/* M10 (U10.1) */
	PROP_UI_MAP_WINDOW,
	PROP_UI_HELD_MAP,
	PROP_UI_DUNGEON_MAP,

	/* enhancements: */
	PROP_ENHANCEMENTS_ENEMY_INFIGHTING,
	PROP_ENHANCEMENTS_ENHANCED_COMBAT_AI,
	PROP_ENHANCEMENTS_DUNGEON_AMBIENT_LIGHT_SCALE,
	PROP_ENHANCEMENTS_NIGHT_AMBIENT_LIGHT_SCALE,
	PROP_ENHANCEMENTS_PLAYER_TORCH_LIGHT_SCALE,
	PROP_ENHANCEMENTS_PLAYER_TORCH_FROM_ITEMS,
	PROP_ENHANCEMENTS_LOITER_LIMIT_HOURS,
	PROP_ENHANCEMENTS_SPELL_LIGHTING,
	PROP_ENHANCEMENTS_GUILD_QUEST_LIST_BOX,
	PROP_ENHANCEMENTS_ADVANCED_CLIMBING,
	PROP_ENHANCEMENTS_ENEMY_PATHFINDING,
	PROP_ENHANCEMENTS_REACHABLE_QUEST_ITEMS,
	PROP_ENHANCEMENTS_COMBAT_VOICES,
	PROP_ENHANCEMENTS_NEAR_DEATH_WARNING,
	PROP_ENHANCEMENTS_BOW_LEFT_HAND_WITH_SWITCHING,
	PROP_ENHANCEMENTS_SMALLER_DUNGEONS,
	PROP_ENHANCEMENTS_ALTERNATE_RANDOM_ENEMY_SELECTION,
	/* M10 (U10.4): parkour and climbing */
	PROP_ENHANCEMENTS_PARKOUR,
	PROP_ENHANCEMENTS_PARKOUR_MANTLE,
	PROP_ENHANCEMENTS_PARKOUR_VAULT,
	PROP_ENHANCEMENTS_PARKOUR_HANG,
	PROP_ENHANCEMENTS_PARKOUR_FREE_CLIMB,
	PROP_ENHANCEMENTS_PARKOUR_CLIMB_DOWN,
	PROP_ENHANCEMENTS_PARKOUR_LEAPS,
	PROP_ENHANCEMENTS_PARKOUR_HANDS,

	/* magic: */
	PROP_MAGIC_SPELLS_PATH,

	/* quests (M7 quest lane and M6) */
	PROP_QUESTS_SOURCE,
	PROP_QUESTS_DFU_PATH,
	PROP_QUESTS_DISABLED,
	PROP_QUESTS_CAN_DROP_ITEMS,
	PROP_QUESTS_RUMOR_WEIGHT,
	PROP_QUESTS_AFTER_ENDING,
	PROP_QUESTS_GUIDANCE,
	PROP_QUESTS_AUTO_TRACK,
	PROP_QUESTS_MAX_TRACKED,
	PROP_QUESTS_PROMPTS_ASK_AGAIN,

	/* macros: (M8, U8.3) */
	PROP_MACROS_FRAME_BUDGET_MS,
	PROP_MACROS_INSTRUCTION_BUDGET,
	PROP_MACROS_WATCHDOG_MS,

	/* achievements: (M8, U8.5) */
	PROP_ACHIEVEMENTS_ENABLED,

	/* colour: (M8, U8.8) */
	PROP_COLOUR_PRESET,
	PROP_COLOUR_EXPOSURE,
	PROP_COLOUR_SATURATION,
	PROP_COLOUR_WARMTH,
	PROP_COLOUR_GAMMA,
	PROP_COLOUR_CONTRAST,
	PROP_COLOUR_DUNGEON_AMBIENT_FLOOR,
	PROP_COLOUR_NIGHT_AMBIENT_FLOOR,

	/* explore: (M8, U8.8) */
	PROP_EXPLORE_WAY_OUT_COMPASS,
	PROP_EXPLORE_SENSE_PULSE,
	PROP_EXPLORE_SENSE_RADIUS,
	PROP_EXPLORE_SENSE_SECONDS,
	PROP_EXPLORE_SENSE_COOLDOWN,
	PROP_EXPLORE_LEVER_ECHO,
	PROP_EXPLORE_LEVER_ECHO_SECONDS,

	/* steeds: (M10, U10.3) */
	PROP_STEEDS_ENABLED,
	PROP_STEEDS_FOLLOW,
	PROP_STEEDS_FOLLOW_DISTANCE,
	PROP_STEEDS_CARE,
	PROP_STEEDS_YARDS,
	/* loot: (M11, U11.1) */
	PROP_LOOT_TIERS,
	PROP_LOOT_DROUGHT_PROTECTION,
	PROP_LOOT_UNIDENTIFIED,
	PROP_LOOT_CURSES,
	PROP_LOOT_CREATURE_THEMES,
	PROP_LOOT_BEAMS,
	PROP_LOOT_BANNERS,

	/* foes: (M11, U11.2) */
	PROP_FOES_ELITES,
	PROP_FOES_CHAMPIONS,
	PROP_FOES_ELITE_CHANCE,
	PROP_FOES_CHAMPION_CHANCE,
	PROP_FOES_MIN_LEVEL,
	PROP_FOES_ELITE_HEALTH,
	PROP_FOES_ELITE_DAMAGE,
	PROP_FOES_CHAMPION_HEALTH,
	PROP_FOES_CHAMPION_DAMAGE,
	PROP_FOES_GLOW,
	PROP_FOES_PLAIN_LOOT_CAP,
	PROP_FOES_MEANER_MONSTERS,
	PROP_FOES_MEANER_SIZES,
	PROP_FOES_REVENANTS,
	PROP_FOES_REVENANT_RETURN_CHANCE,
	PROP_FOES_REVENANT_FLEE_CHANCE,
	PROP_FOES_REVENANT_LAIRS,
	PROP_FOES_REVENANT_BANDS,

	/* progression: (M11, U11.4) */
	PROP_PROGRESSION_SOFTCAP,
	PROP_PROGRESSION_MASTER_PERKS,
	PROP_PROGRESSION_LEVELING,
	PROP_PROGRESSION_LEVELING_CHOICE,
	PROP_PROGRESSION_SPECIALISATIONS,
	PROP_PROGRESSION_SIGNATURE_SPELLS,
	/* death:, arrows:, combat:, wallet:, supply: (M11, U11.5) */
	PROP_DEATH_MODE,
	PROP_DEATH_GOLD_LOSS,
	PROP_DEATH_DURABILITY_LOSS,
	PROP_DEATH_DEBUFF_SECONDS,
	PROP_DEATH_DEBUFF_ATTRIBUTES,
	PROP_DEATH_RESPAWN_HEALTH,
	PROP_DEATH_SPIRIT_CORPSE_RADIUS,
	PROP_DEATH_SPIRIT_OFFER_SECONDS,
	PROP_ARROWS_RECOVERY,
	PROP_ARROWS_HIT_RECOVERY,
	PROP_ARROWS_MISS_RECOVERY,
	PROP_ARROWS_FLETCHING,
	PROP_COMBAT_READIED_HANDS,
	PROP_COMBAT_BOTH_HANDS,
	PROP_COMBAT_HIT_FLASH,
	PROP_COMBAT_IMPACT_SPRAYS,
	/* combat: (M12, U12.2) */
	PROP_COMBAT_TELEGRAPHS,
	PROP_COMBAT_POISE,
	PROP_COMBAT_TECHNIQUES,
	PROP_WALLET_ENABLED,
	PROP_WALLET_CAPACITY,
	PROP_WALLET_GOLD_PER_KILOGRAM,
	PROP_WALLET_OVERFLOW_TO_BANK,
	PROP_SUPPLY_QUICK_HEAL,
	PROP_SUPPLY_COOLDOWN,
	PROP_SUPPLY_BANDAGE_HEAL,
	PROP_SUPPLY_REPAIR_KITS,
	PROP_SUPPLY_REPAIR_AMOUNT,

	/* bigcontent: (M19 U19.4, sigils, the Firmament, super dungeons, Elite Gates, the sea serpent) */
	PROP_BIGCONTENT_ENABLED,
	PROP_BIGCONTENT_SUPER_DUNGEONS,
	PROP_BIGCONTENT_ELITE_GATES,
	PROP_BIGCONTENT_SERPENTS,
	PROP_BIGCONTENT_PARTY_SIZE,
	PROP_BIGCONTENT_ANYWHERE,
	PROP_BIGCONTENT_POINTS_PER_LEVELS,
	PROP_BIGCONTENT_RESPEC_GOLD,

	/* ai: (M12) */
	PROP_AI_NAVIGATION,
	/* ai: (M12, U12.2) */
	PROP_AI_TACTICS,
	PROP_AI_PROP_COVER,
	/* ai: (M12, U12.4) */
	PROP_AI_TOWN_WATCH,

	/* delves: (M12 U12.5, short instanced dungeons) */
	PROP_DELVES_ENABLED,
	PROP_DELVES_COMPANION,
	PROP_DELVES_LAYOUT,
	PROP_DELVES_SIZE,
	PROP_DELVES_OBJECTIVE,
	PROP_DELVES_AFFIXES,

	/* hunts: (M13 U13.3) */
	PROP_HUNTS_ENABLED,
	PROP_HUNTS_TORMENT,
	PROP_HUNTS_AMBUSH,
	PROP_HUNTS_MAP_MARKS,
	PROP_HUNTS_BOARD_ANYWHERE,

	/* bots: (M17, U17.2) */
	PROP_BOTS_ENABLED,
	PROP_BOTS_COMPANIONS,
	PROP_BOTS_MAX_COMPANIONS,
	PROP_BOTS_DIFFICULTY,
	PROP_BOTS_THINKS_PER_FRAME,
	PROP_BOTS_CHAT,
	/* gates: (M13, U13.4) */
	PROP_GATES_ENABLED,
	PROP_GATES_INTERVAL_HOURS,
	PROP_GATES_CHANCE,
	PROP_GATES_COOLDOWN_HOURS,
	PROP_GATES_LIFETIME_HOURS,
	PROP_GATES_RAID_HOURS,
	PROP_GATES_RAID_SIZE,
	PROP_GATES_PLANE_BLOCKS,
	PROP_GATES_PLANE_TINT,
	PROP_GATES_PARTY_SIZE,

	/* world-bosses: (M13, U13.4) */
	PROP_WORLD_BOSSES_ENABLED,
	PROP_WORLD_BOSSES_INTERVAL_HOURS,
	PROP_WORLD_BOSSES_HEALTH,
	PROP_WORLD_BOSSES_DAMAGE,
	PROP_WORLD_BOSSES_ADDS,
	PROP_WORLD_BOSSES_SIGNATURE_CHANCE,
	PROP_WORLD_BOSSES_PARTY_SIZE,
	PROP_WORLD_BOSSES_LEASH,
	PROP_WORLD_BOSSES_WEEKLY_LOCKOUT,
	PROP_WORLD_BOSSES_MOUNT_CHANCE,

	/* saves: */
	PROP_SAVES_DIR,
	PROP_SAVES_AUTOSAVE,
	PROP_SAVES_AUTOSAVE_ON_TRANSITION,

	/* mods: */
	PROP_MODS_ENABLED,
	PROP_MODS_SEARCH_PATHS,
	PROP_MODS_DISABLED,
	PROP_MODS_BUILTIN_ENABLED,
	PROP_MODS_WORLD_DATA,        /* M9 (U9.5) */
	PROP_MODS_WORLD_DATA_PATH,

	/* debug: */
	PROP_DEBUG_SEED,
	PROP_DEBUG_FIXED_DT,
	PROP_DEBUG_GOD_MODE,
	PROP_DEBUG_NOCLIP,
	PROP_DEBUG_UNLIMITED_MAGICKA,
	PROP_DEBUG_SPELLMAKER_ANYWHERE,
	PROP_DEBUG_REVEAL_AUTOMAP,
	PROP_DEBUG_PERF_LOG,
	PROP_DEBUG_CONSOLE,
	PROP_DEBUG_CONSOLE_RUNTIME,

	/* replacements: (M9 U9.1, loose-file packs and the Overhauls picker) */
	PROP_REPLACEMENTS_ENABLED,
	PROP_REPLACEMENTS_DIR,
	PROP_REPLACEMENTS_ORDER,
	PROP_REPLACEMENTS_DISABLED,

	/* dfmod: (M9 U9.2, Daggerfall Unity .dfmod bundles) */
	PROP_DFMOD_MODS_DIR,
	PROP_DFMOD_DFU_PATH,
	PROP_DFMOD_AUTODETECT,
	PROP_DFMOD_DISABLED,

	/* morrowind: (M9 U9.4, opt-in Morrowind assets) */
	PROP_MORROWIND_PATH,
	PROP_MORROWIND_AUTODETECT,
	/* M14 U14.4: the Morrowind layer */
	PROP_MORROWIND_BODIES,
	PROP_MORROWIND_FIRST_PERSON,
	PROP_MORROWIND_NPC_BODIES,
	PROP_MORROWIND_SHEATHING,
	PROP_MORROWIND_SPELL_EFFECTS,

	/* professions: (M13 U13.1) */
	PROP_PROFESSIONS_ENABLED,
	PROP_PROFESSIONS_GATHER_NODES,
	PROP_PROFESSIONS_TIMING_ACTS,
	PROP_PROFESSIONS_STATIONS_ANYWHERE,
	PROP_PROFESSIONS_BAG_WEIGHT,
	PROP_PROFESSIONS_AUTO_SKIN,

	/* fishing: (M13 U13.1) */
	PROP_FISHING_ENABLED,
	PROP_FISHING_REPEAT,
	PROP_FISHING_TIMING_ACT,
	/* M18 (U18.2) */
	PROP_ONLINE_PROFESSIONS,

	/* worldquests: (M13 U13.2, world quest boards) */
	PROP_WORLDQUESTS_ENABLED,
	PROP_WORLDQUESTS_BOARD_SIZE,
	PROP_WORLDQUESTS_AUTO_START,
	PROP_WORLDQUESTS_SHOW_OFFERS,
	PROP_WORLDQUESTS_EMISSARY_COUNT,
	PROP_WORLDQUESTS_EMISSARY_GOLD,

	/* estate:, business:, invest: (M13 U13.5) */
	PROP_ESTATE_ENABLED,
	PROP_BUSINESS_ENABLED,
	PROP_INVEST_ENABLED,

	/* living: (M13 U13.6, the living world) */
	PROP_LIVING_SCHEDULES,
	PROP_LIVING_TRAVELLERS,
	PROP_LIVING_CARAVANS,
	PROP_LIVING_RAIDS,
	PROP_LIVING_MAX_GROUPS,
	PROP_LIVING_NEAR_DISTANCE,
	PROP_LIVING_BANDIT_CHANCE,
	PROP_LIVING_RAID_INTERVAL,
	PROP_LIVING_RAID_DAMAGE,
	PROP_LIVING_REPAIR_DAYS,

	/* survival: (M13 U13.7) */
	PROP_SURVIVAL_ENABLED,
	PROP_SURVIVAL_RATE,
	PROP_SURVIVAL_DAMAGE,
	PROP_SURVIVAL_AUTO_CONSUME,
	PROP_SURVIVAL_REST_WARNING,
	PROP_SURVIVAL_HUD,

	/* law: (M13 U13.8) */
	PROP_LAW_ENABLED,
	PROP_LAW_CHALLENGE,
	PROP_LAW_BANISH_DAYS,
	PROP_LAW_COMMUNITY_SERVICE,
	PROP_LAW_STOLEN_GOODS,
	PROP_LAW_REPORT_CHANCE,
	PROP_LAW_FENCE_RATE,
	PROP_LAW_GUILD_PROBATION,
	PROP_LAW_PROBATION_DAYS,
	PROP_LAW_SERVICES_ANYWHERE,

	/* activities: (M13 U13.9, things to do) */
	PROP_ACTIVITIES_BOUNTY_BOARDS,
	PROP_ACTIVITIES_SEARCHABLES,
	PROP_ACTIVITIES_WORLD_ITEMS,
	PROP_ACTIVITIES_AMBIENT_TEXT,
	PROP_ACTIVITIES_AMBIENT_TEXT_SECONDS,
	PROP_ACTIVITIES_GRAVESTONES,
	PROP_ACTIVITIES_FAMILY_LINE,
	PROP_ACTIVITIES_PERMADEATH,
	PROP_ACTIVITIES_HEIR_GOLD_PERCENT,
	PROP_ACTIVITIES_TAVERN_GAMES,
	PROP_ACTIVITIES_ARENA,
	PROP_ACTIVITIES_ANYWHERE,

	/* M14 U14.2: the enhanced sky (video.sky-*) and weather (weather.*) */
	PROP_VIDEO_SKY_BODIES,
	PROP_VIDEO_SKY_PROCEDURAL,
	PROP_VIDEO_SKY_CLOUDS,
	PROP_VIDEO_SKY_CLOUD_SHADOWS,
	PROP_VIDEO_SKY_TIME_LAPSE,
	PROP_WEATHER_FRONTS,
	PROP_WEATHER_DISTANT_STORMS,
	PROP_WEATHER_THUNDER_DELAY,
	PROP_WEATHER_RAIN_CURTAINS,
	PROP_WEATHER_WIND,
	PROP_WEATHER_SNOW_COVER,
	PROP_WEATHER_SEASONAL_FLATS,

	/* video: (M14 U14.3, the world look) */
	PROP_VIDEO_WATER,
	PROP_VIDEO_WINDOWS,
	PROP_VIDEO_HEAT_HAZE,
	PROP_VIDEO_HORIZON_RING,
	PROP_VIDEO_HORIZON_DISTANCE,
	PROP_VIDEO_LANDFORMS,
	PROP_VIDEO_LANDFORM_RELIEF,
	PROP_VIDEO_GRASS,
	PROP_VIDEO_GRASS_DENSITY,
	PROP_VIDEO_GRASS_DISTANCE,
	PROP_VIDEO_TREES,

	/* M14 (U14.5): UI and effects */
	PROP_VIDEO_WEAPON_GLOW,
	PROP_VIDEO_BLOOD_DECALS,
	PROP_VIDEO_HANDHELD_TORCH,
	PROP_UI_SHIELD_WIDGET,
	PROP_UI_WEAPON_WIDGET,

	/* audio: (M14 U14.6, immersive audio; classic by default) */
	PROP_AUDIO_FOOTSTEPS,
	PROP_AUDIO_FOOTSTEP_VOLUME,
	PROP_AUDIO_ARMOR_SWAY,
	PROP_AUDIO_ARMOR_SWAY_VOLUME,
	PROP_AUDIO_GENERATED_CLIPS,
	PROP_AUDIO_REVERB,
	PROP_AUDIO_LOW_PASS,
	PROP_AUDIO_DUNGEON_FOG,
	PROP_AUDIO_SOUND_BEDS,
	PROP_AUDIO_SOUND_BED_VOLUME,
	PROP_AUDIO_MIDI_OUT,

	/* vr: (M14 U14.7, playing in a headset; inert unless video.vr) */
	PROP_VR_TURN,
	PROP_VR_SNAP_ANGLE,
	PROP_VR_TURN_SPEED,
	PROP_VR_VIGNETTE,
	PROP_VR_VIGNETTE_STRENGTH,
	PROP_VR_SEATED,
	PROP_VR_HEIGHT,
	PROP_VR_RESOLUTION_SCALE,
	PROP_VR_UI_DISTANCE,
	PROP_VR_UI_WIDTH,
	PROP_VR_SWING_SPEED,
	PROP_VR_MAIN_HAND,
	PROP_VR_LOCOMOTION,
	PROP_VR_ROOM_SCALE,
	PROP_VR_BIND_ACTIVATE,
	PROP_VR_BIND_JUMP,
	PROP_VR_BIND_RECENTER,
	PROP_VR_BIND_READY_WEAPON,
	PROP_VR_BIND_MENU,
	PROP_VR_BIND_CAST,
	PROP_VR_BIND_RUN,
	PROP_VR_ALLOW_THIRD_PERSON,
	PROP_VR_HAND_SPRITES,
	PROP_UI_HIT_NUMBER_MISSES,
	PROP_UI_HIT_NUMBER_HEALS,

	/* a11y: and the retro video keys (M14 U14.8, docs/look/accessibility.org) */
	PROP_A11Y_REDUCED_MOTION,
	PROP_A11Y_FLASH_INTENSITY,
	PROP_A11Y_COLOUR_BLIND,
	PROP_A11Y_COLOUR_BLIND_MODE,
	PROP_A11Y_HIGH_CONTRAST,
	PROP_VIDEO_PALETTIZE,
	PROP_VIDEO_DITHER,
	PROP_VIDEO_ASPECT_CORRECT,

	/* sea: (M15, U15.1) */
	PROP_SEA_ENABLED,
	PROP_SEA_DEEP_WATER,
	PROP_SEA_HARBOURS,
	PROP_SEA_LIGHTHOUSES,
	PROP_SEA_COMBAT,
	PROP_SEA_LIVING_CREWS,
	PROP_SEA_LANES,
	PROP_SEA_AMBUSHES,
	PROP_SEA_AMBUSH_CHANCE,
	/* sea: (M15, U15.3) */
	PROP_SEA_CAPTAIN,
	PROP_SEA_CABINS,
	PROP_SEA_DETAILED_SHIPS,
	PROP_SEA_OCEAN_HOLES,
	PROP_SEA_OPEN_OCEAN,
	PROP_SEA_DECK_BOARDING,
	PROP_SEA_SEABED_LIFE,
	PROP_SEA_WRECK_LOOT,
	PROP_SEA_WATER_MONSTERS,
	/* ui: (M21, U21.3) */
	PROP_UI_ITEM_TOOLTIPS,

	/* online: (M16 U16.1, the online feature's connection) */
	PROP_ONLINE_SERVER,
	PROP_ONLINE_ACCOUNT,
	PROP_ONLINE_DISPLAY_NAME,
	PROP_ONLINE_CA_FILE,
	PROP_ONLINE_AUTO_CONNECT,
	/* online: (M16 U16.2, presence) */
	PROP_ONLINE_NAME_PLATES,
	PROP_ONLINE_NAME_PLATE_DISTANCE,
	PROP_ONLINE_CHAT_LINES,
	PROP_ONLINE_CHAT_FADE,

	/* multibox: (M16 U16.4, several of the player's own clients) */
	PROP_MULTIBOX_BROADCAST,
	PROP_MULTIBOX_GROUP,
	PROP_MULTIBOX_LEADER,
	PROP_MULTIBOX_ACTIONS,
	PROP_MULTIBOX_FOLLOW_DISTANCE,
	PROP_MULTIBOX_WINDOW_X,
	PROP_MULTIBOX_WINDOW_Y,
	/* M16 (U16.5): how long a server rule may take */
	PROP_ONLINE_RULE_TIMEOUT,

	/* sandbox: (tooling lane, docs/sandbox/sandbox.org) */
	PROP_SANDBOX_ENABLED,
	PROP_SANDBOX_BUBBLEWRAP,
	PROP_SANDBOX_REQUIRE_LANDLOCK,
	PROP_SANDBOX_WRITE_PATHS,

	/* controller: (M21, U21.1) */
	PROP_CONTROLLER_FAMILY,
	PROP_CONTROLLER_PROFILE,
	PROP_CONTROLLER_OFFER,
	PROP_CONTROLLER_OFFERED,
	PROP_CONTROLLER_INVERT_LOOK_Y,
	PROP_CONTROLLER_LOOK_CURVE,
	PROP_CONTROLLER_VIBRATION,
	PROP_CONTROLLER_VIBRATION_STRENGTH,
	PROP_CONTROLLER_PROMPTS,
	PROP_CONTROLLER_STEAM_DECK_LAYOUT,
	PROP_CONTROLLER_KEYBOARD_HINT,

	/* transmog: (M21, U21.2) */
	PROP_TRANSMOG_ENABLED,
	PROP_TRANSMOG_COST_PERCENT,
	PROP_TRANSMOG_ANYWHERE,
	/* loot: (M21, U21.4) */
	PROP_LOOT_FILTER_ENABLED,
	PROP_LOOT_FILTER_PROFILE,
	PROP_LOOT_FILTER_AUTO_TAKE,
	/* photo: (M21, U21.5) */
	PROP_PHOTO_DIRECTORY,
	PROP_PHOTO_FREEZE_WORLD,
	PROP_PHOTO_HIDE_HUD,
	PROP_PHOTO_CAPTURE_SCALE,
	PROP_PHOTO_MAX_DISTANCE,
	PROP_PHOTO_COLLISION,
	PROP_PHOTO_GRID,
	PROP_PHOTO_TIMER,
	PROP_FOES_ELITE_DUNGEONS,
	PROP_FOES_ELITE_DUNGEON_CHANCE,
	PROP_LOOT_CURSES_BIND,
	PROP_COMBAT_WEAR,
	PROP_ECONOMY_LOAN_PER_LEVEL,
	PROP_ECONOMY_CONDITION_PRICES,
	PROP_ECONOMY_ALCHEMIST_POTIONS,
	PROP_SUPPLY_STACKABLE_BANDAGES,
	PROP_PROGRESSION_REAL_USE,
	PROP_FOES_TOUGH_DUNGEONS,
	PROP_LOOT_BEAM_WIDTH,
	PROP_COMBAT_ENEMY_TECHNIQUES,
	PROP_FOES_REVENANT_ARC,
	PROP_AI_TOWN_WATCH_INDOORS,
	PROP_DELVES_REWARD_CHEST,
	PROP_DELVES_HAND_MADE_KEEPERS,
	PROP_DELVES_GRANT_TIERS,
	PROP_DELVES_BOARD_OBJECT,
	PROP_TRAVEL_SHIP_PORTS,

	/* the gaps unit G2 (navigation, non-combatants, followers) */
	PROP_AI_CLIMB_LADDERS,
	PROP_FOES_REVENANT_COMPANION,
	PROP_STEEDS_COMBAT,
	PROP_ONLINE_DATAGRAMS,
	/* tab targeting */
	PROP_COMBAT_TAB_TARGETING,
	PROP_COMBAT_TAB_TARGETING_AUTO_FACE,
	PROP_COMBAT_TAB_TARGETING_AUTO_SHOT,
	PROP_COMBAT_TAB_TARGETING_CLICK_SWINGS,
	/* wallet: the gaps unit (G4) */
	PROP_WALLET_BANK_VAULT,
	/* gaps G8: rendering */
	PROP_VIDEO_BILLBOARD_SHADOWS,
	PROP_VIDEO_SHARPEN,
	PROP_AUDIO_OCCLUSION,
	PROP_VIDEO_SKY_CLOUD_VOLUME,
	PROP_VIDEO_RIVER_BEDS,
	PROP_TRAVEL_STREAMS,
	PROP_DFMOD_VORBIS_SETUPS,
	/* gaps (G10) */
	PROP_ACTIVITIES_PERMADEATH_PURGE,
	PROP_LIVING_BURNT_LOOK,
	PROP_STEEDS_RARE_EDGE,
	PROP_ACTIVITIES_GEAR_REWARDS,
	PROP_ACTIVITIES_BOUNTY_REGION_KILLS,
	PROP_PROFESSIONS_ENCHANT_MASTERWORK,
	PROP_A11Y_COLOUR_BLIND_TEXTURES,
	PROP_A11Y_OUTLINE_WIDTH,
	PROP_A11Y_HIDE_SYSTEM_CURSOR,
	PROP_TRAVEL_JOURNEY_COLLIDE,
	PROP_HUNTS_NIGHTMARE_PERMANENT,
	PROP_HUNTS_MINIONS_INDOORS,
	PROP_LAW_PROBATION_EFFECTS,
	PROP_ENH_PARKOUR_AIR_CLIMB,
	PROP_ENH_PARKOUR_CLIMB_GATE,
	PROP_ENH_PARKOUR_FEEL,
	PROP_ENH_PARKOUR_SOUNDS,
	PROP_PHOTO_FORMAT,
	PROP_PHOTO_QUALITY,
	PROP_VIDEO_ASPECT_CORRECT_UI,
	PROP_ENH_PARKOUR_CRACKS,
	PROP_ENH_PARKOUR_EAVE_SHIMMY,
	PROP_ENH_PARKOUR_WALL_RUN,
	PROP_LAW_FENCE_MARKUP,
	PROP_HUNTS_DUNGEON_LAIRS,
	PROP_WORLDQUESTS_DUNGEON_RESCUES,
	/* M22 (U22.1): the control socket and autoplay */
	PROP_CONTROL_ENABLED,
	PROP_CONTROL_TOKEN,
	PROP_CONTROL_INSTANCE,
	PROP_AUTOPLAY_RADIUS,
	PROP_AUTOPLAY_REST_BELOW,
	PROP_AUTOPLAY_MAX_MINUTES,
	PROP_AUTOPLAY_MAX_DEATHS,
	/* brain: (M24, the decision model that plays: src/brain/) */
	PROP_BRAIN_PROVIDER,
	PROP_BRAIN_MODEL,
	PROP_BRAIN_JOURNAL,
	PROP_BRAIN_GOAL,
	PROP_BRAIN_THINK_SECONDS,
	PROP_BRAIN_ANSWER_TIMEOUT,
	PROP_BRAIN_REPLAY,
	/* multibox: (M22 U22.3, layouts and the box controller) */
	PROP_MULTIBOX_BOX,
	PROP_MULTIBOX_LAYOUT,
	PROP_MULTIBOX_PLACEMENT,
	PROP_MULTIBOX_OUTPUT,
	PROP_MULTIBOX_SCREEN,
	PROP_MULTIBOX_TAG,
	PROP_MULTIBOX_KEEP_PLACED,
	PROP_MULTIBOX_FOCUS_FOLLOWS_MAIN,
	PROP_MULTIBOX_MAIN_FOLLOWS_FOCUS,
	PROP_MULTIBOX_ROUND_ROBIN,
	PROP_MULTIBOX_KEY_GROUPS,
	PROP_MULTIBOX_LABELS,
	PROP_MULTIBOX_RESTORE_SLOTS,
	PROP_MULTIBOX_COMPOSITOR_SPAWN,
	PROP_MULTIBOX_CONTROL,
	/* M23 (U23.1): world packs and matched dungeon exteriors */
	PROP_WORLD_PACK_WORLD_OF_DAGGERFALL,
	PROP_WORLD_PACK_BEAUTIFUL_CITIES,
	PROP_WORLD_PACK_BEAUTIFUL_VILLAGES,
	PROP_WORLD_PACK_WINDMILLS,
	PROP_WORLD_PACK_FISHGUARD,
	PROP_WORLD_DUNGEON_EXTERIORS,
	/* M23 (U23.2): a death that waits, and the blood M14 does not draw */
	PROP_COMBAT_DRAMATIC_DEATHS,
	PROP_VIDEO_BLOOD_FALL,
	/* M23 (U23.3): farm raids, enemy expansion, animal frames */
	PROP_LIVING_FARM_RAIDS,
	PROP_FOES_EXPANSION,
	PROP_FOES_EXPANSION_PATH,
	PROP_LOOK_ANIMAL_FRAMES,
	/* M23 (U23.4): airships, drafty doors, sitting, chalk */
	PROP_TRAVEL_AIRSHIPS,
	PROP_TRAVEL_AIR_TRAFFIC,
	PROP_AUDIO_DRAFTY_DOORS,
	PROP_AUDIO_DRAFTY_VOLUME,
	PROP_AUDIO_DRAFTY_DISTANCE,
	PROP_AUDIO_DRAFTY_PITCH,
	PROP_REST_SIT,
	PROP_REST_SIT_ONLY,
	PROP_REST_SIT_MENU,
	PROP_REST_SIT_FATIGUE,
	PROP_ITEMS_CHALK,
	/* M23 (U23.5): bards, thief rules, little events, the city sheet */
	PROP_GUILDS_BARDS,
	PROP_RULES_SKULDUGGERY,
	PROP_QUESTS_LITTLE_EVENTS,
	PROP_QUESTS_COURIER,
	/* assets: the downloaded asset packs (--fetch-assets, docs/assets/fetching.org) */
	PROP_ASSETS_DIR,
	PROP_ASSETS_NEXUS_KEY_FILE,
	PROP_ASSETS_NEXUS_URL,
	/* DREAM is the player's texture pack; distant terrain marks places
	 * on the horizon ring */
	PROP_WORLD_PACK_DREAM,
	PROP_VIDEO_DISTANT_TERRAIN,

	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum {
	SIGNAL_BINDING_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* default input bindings: action, then up to three key names */
typedef struct {
	const gchar *action;
	const gchar *keys[4];
} DefaultBinding;

static const DefaultBinding default_bindings[] = {
	{ "move-forward",       { "W", "Up", NULL } },
	{ "move-backward",      { "S", "Down", NULL } },
	{ "strafe-left",        { "A", NULL } },
	{ "strafe-right",       { "D", NULL } },
	{ "turn-left",          { "Left", NULL } },
	{ "turn-right",         { "Right", NULL } },
	{ "jump",               { "Space", NULL } },
	{ "crouch",             { "C", NULL } },
	{ "run",                { "LeftShift", NULL } },
	{ "sneak",              { "LeftControl", NULL } },
	{ "activate",           { "E", NULL } },
	{ "attack",             { "MouseLeft", NULL } },
	{ "ready-weapon",       { "Z", NULL } },
	{ "inventory",          { "I", NULL } },
	{ "character-sheet",    { "F7", NULL } },
	{ "rest",               { "R", NULL } },
	{ "cast-spell",         { "Backspace", NULL } },
	{ "spellbook",          { "B", NULL } },
	{ "recast-spell",       { "Q", NULL } },
	{ "abort-spell",        { "X", NULL } },
	{ "use-magic-item",     { "U", "N", NULL } },
	/* the crafting stations: only with debug.spellmaker-anywhere (the
	 * Mages Guild's services open them in M6) */
	{ "spellmaker",         { "F8", NULL } },
	{ "potion-maker",       { "F10", NULL } },
	{ "item-maker",         { "Equal", NULL } },
	{ "mode-steal",         { "F1", NULL } },
	{ "mode-grab",          { "F2", NULL } },
	{ "mode-info",          { "F3", NULL } },
	{ "mode-talk",          { "F4", NULL } },
	{ "toggle-camera",      { "F5", NULL } },
	{ "toggle-free-camera", { "F6", NULL } },
	/* V cycles nameplates.  The travel map has no key of its own: M
	 * opens the local map, then the world map, then closes it.  A saved
	 * input.travel-map of "V" (the binding from before nameplates) is
	 * dropped when the configuration is read, so it cannot take V. */
	{ "nameplates",         { "V", NULL } },
	{ "travel-map",         { NULL } },
	{ "transport",          { "T", NULL } },
	/* M6: the quest journal (Daggerfall Unity LogBook) */
	{ "quest-journal",      { "L", NULL } },
	/* M8 (U8.2): the quest log (World of Warcraft's is L, here the journal's) */
	{ "quest-log",          { "J", NULL } },
	/* M8 (U8.3): the macro window and the key binding catalogue */
	{ "macros",             { "O", NULL } },
	{ "keybindings",        { "K", NULL } },
	{ "automap",            { "M", NULL } },
	{ "quicksave",          { "F9", NULL } },
	{ "quickload",          { "F12", NULL } },
	{ "screenshot",         { "F11", NULL } },
	{ "pause",              { "Escape", NULL } },
	/* M7 acceptance (Daggerfall Unity's AutoRun, Slide, LookUp,
	 * LookDown, CenterView, SwitchHand and joystick UI actions) */
	{ "auto-run",           { "MouseMiddle", NULL } },
	{ "slide",              { "LeftAlt", NULL } },
	{ "look-up",            { "Insert", NULL } },
	{ "look-down",          { "Delete", NULL } },
	{ "center-view",        { "Home", NULL } },
	{ "switch-hand",        { "H", NULL } },
	{ "ui-click",           { "PadA", NULL } },
	{ "ui-right-click",     { "PadY", NULL } },
	{ "ui-middle-click",    { "PadX", NULL } },
	{ "ui-back",            { "PadB", NULL } },
	/* M21 (U21.1): the pad moves the focus ring of a window and cycles
	 * its tabs (the actions only act while a window is open) */
	{ "ui-nav-up",          { "PadUp", NULL } },
	{ "ui-nav-down",        { "PadDown", NULL } },
	{ "ui-nav-left",        { "PadLeft", NULL } },
	{ "ui-nav-right",       { "PadRight", NULL } },
	{ "ui-tab-previous",    { "PadLB", NULL } },
	{ "ui-tab-next",        { "PadRB", NULL } },
	/* M21 integration: held, a pad compares an item tooltip with what is
	 * worn (the item-tooltip-compare action for the window mode, where
	 * only the "ui-" actions read the pad) */
	{ "ui-compare",         { "PadLT", NULL } },
	/* M8 (U8.3): the first action bar's buttons and pages; they act only
	 * with ui.action-bars (the other bars' buttons start unbound) */
	{ "action-bar-1-1",     { "1", NULL } },
	{ "action-bar-1-2",     { "2", NULL } },
	{ "action-bar-1-3",     { "3", NULL } },
	{ "action-bar-1-4",     { "4", NULL } },
	{ "action-bar-1-5",     { "5", NULL } },
	{ "action-bar-1-6",     { "6", NULL } },
	{ "action-bar-1-7",     { "7", NULL } },
	{ "action-bar-1-8",     { "8", NULL } },
	{ "action-bar-1-9",     { "9", NULL } },
	{ "action-bar-1-10",    { "0", NULL } },
	{ "action-bar-1-11",    { "Minus", NULL } },
	{ "action-bar-1-12",    { "Equal", NULL } },
	{ "action-bar-page-next",     { "RightBracket", NULL } },
	{ "action-bar-page-previous", { "LeftBracket", NULL } },
	/* M8 (U8.4): the quick-loot plaque, the mode wheel and the HUD
	 * layout editor; the HUD's keys act only with their pieces on (the
	 * camera-zoom-in / -out keys start unbound: the wheel zooms with
	 * controls.camera-zoom-modifier) */
	{ "quick-loot-take",          { "Y", NULL } },
	{ "quick-loot-take-all",      { "P", NULL } },
	{ "quick-loot-next",          { "PageDown", NULL } },
	{ "quick-loot-previous",      { "PageUp", NULL } },
	{ "interaction-wheel",        { "Tab", NULL } },
	{ "hud-layout",               { "End", NULL } },
	/* M8 (U8.5): the character windows (letters are taken but F and G,
	 * which stayed free for mods until M13's fish and professions keys) */
	{ "skills",                   { "Comma", NULL } },
	{ "reputation",               { "Period", NULL } },
	{ "achievements",             { "Semicolon", NULL } },
	/* M8 (U8.6): the developer console (with debug.console) */
	{ "console",                  { "Grave", NULL } },
	/* M8 (U8.8): a map pin where the player stands, the dungeon sense
	 * pulse (only with explore.sense-pulse) */
	{ "map-pin",                  { "Slash", NULL } },
	{ "sense-pulse",              { "Backslash", NULL } },
	/* G7: every key below that lives on the keypad (or is Pause) has a second
	 * binding for keyboards without one: Right Shift and the digit, Minus,
	 * Equal, Enter or Space (a chord: the plain key it shadows reads as up
	 * while it is held) */
	/* M10 (U10.2): the road autopilot and the travel view (only with
	 * travel.autopilot and travel.view); U10.5 moved them off Apostrophe
	 * and CapsLock, which M11 takes (docs/manual/controls.org) */
	{ "follow-road",              { "RightAlt", NULL } },
	{ "travel-view",              { "KPSubtract", "RightShift+Minus", NULL } },
	/* M10 (U10.3): the holdings window, the call to the steeds (only
	 * with steeds.enabled) */
	{ "holdings",                 { "KPEnter", "RightShift+Enter", NULL } },
	{ "call-steed",               { "Pause", "RightShift+Space", NULL } },
	/* M11 (U11.1): the loot codex (with loot.tiers) */
	{ "loot-codex",               { "Apostrophe", NULL } },
	/* M11 (U11.5): the healing supply and fletching (with supply.quick-heal,
	 * arrows.fletching) */
	{ "quick-heal",               { "CapsLock", NULL } },
	{ "fletch-arrows",            { "RightControl", NULL } },
	/* M12 (U12.5): the delve window (with delves.enabled) */
	{ "delve-board",              { "KPAdd", "RightShift+Equal", NULL } },
	/* M13 (U13.1): fishing (cast, reel, auto-repeat), the professions
	 * window and the materials bag (with professions.enabled) */
	{ "fish",                     { "F", NULL } },
	{ "professions",              { "G", NULL } },
	{ "materials-bag",            { "KP1", "RightShift+1", NULL } },
	{ "loot-codex",               { "Apostrophe", NULL } },
	/* M13 (U13.2): the world quest board (with worldquests.enabled) */
	{ "world-quests",             { "KP2", "RightShift+2", NULL } },
	{ "loot-codex",               { "Apostrophe", NULL } },
	/* M13 (U13.3): the hunt board (with hunts.enabled, in taverns and
	 * guild halls) */
	{ "hunt-board",               { "KP3", "RightShift+3", NULL } },
	/* M13 (U13.5): the estate windows (properties, businesses, investments;
	 * with estate.enabled, business.enabled or invest.enabled) */
	{ "estate",                   { "KP4", "RightShift+4", NULL } },
	/* M13 gaps (U13.11): the furniture move mode inside an owned property */
	{ "furniture-move",           { "KP9", "RightShift+9", NULL } },
	/* M13 (U13.7): eat or drink, make camp, light a campfire (with
	 * survival.enabled) */
	{ "survival-use",             { "KP5", "RightShift+5", NULL } },
	{ "camp",                     { "KP6", "RightShift+6", NULL } },
	{ "campfire",                 { "KP7", "RightShift+7", NULL } },
	/* M13 (U13.8): the law page (bounties, banishments, standing; with
	 * law.enabled) */
	{ "law",                      { "KP8", "RightShift+8", NULL } },
	/* M13 (U13.9): the activities window of the place (tavern games, the
	 * bounty board, the arena, the family tree; with an activity on) */
	{ "activities",               { "Enter", NULL } }
};

/* per-feature YAML section: tri-state enabled flag plus raw options */
typedef struct {
	gint        enabled;   /* -1 unset, 0 off, 1 on */
	GHashTable *options;   /* gchar* -> gchar* */
} FeatureEntry;

struct _LfConfig {
	GObject     parent_instance;

	GValue      values[N_PROPS];
	GHashTable *bindings;   /* gchar* action -> GStrv keys */
	GHashTable *features;   /* gchar* id -> FeatureEntry* */
};

G_DEFINE_FINAL_TYPE(LfConfig, lf_config, G_TYPE_OBJECT)

/* --- small helpers --- */

static FeatureEntry *
feature_entry_new(void)
{
	FeatureEntry *entry;

	entry = g_new0(FeatureEntry, 1);
	entry->enabled = -1;
	entry->options = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                       g_free, g_free);
	return entry;
}

static void
feature_entry_free(gpointer data)
{
	FeatureEntry *entry;

	entry = (FeatureEntry *)data;
	g_hash_table_unref(entry->options);
	g_free(entry);
}

static GHashTable *
new_bindings_table(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal,
	                             g_free, (GDestroyNotify)g_strfreev);
}

static GHashTable *
new_features_table(void)
{
	return g_hash_table_new_full(g_str_hash, g_str_equal,
	                             g_free, feature_entry_free);
}

/*
 * yaml_path_for_pspec:
 * "camera-mode" -> "camera.mode": the first dash separates the section,
 * except for a section whose own name has a dash (M13: "world-bosses"),
 * which is matched whole first.
 */
static gchar *
yaml_path_for_pspec(GParamSpec *pspec)
{
	const gchar *name;
	const gchar *dash;
	guint s;

	name = g_param_spec_get_name(pspec);
	for (s = 0; property_sections[s] != NULL; s++) {
		gsize length;

		if (strchr(property_sections[s], '-') == NULL)
			continue;
		length = strlen(property_sections[s]);
		if (strncmp(name, property_sections[s], length) == 0 && name[length] == '-')
			return g_strdup_printf("%s.%s", property_sections[s], name + length + 1);
	}
	dash = strchr(name, '-');
	if (dash == NULL)
		return g_strdup(name);

	return g_strdup_printf("%.*s.%s", (gint)(dash - name), name, dash + 1);
}

/* "camera.mode" -> pspec, or NULL */
static GParamSpec *
pspec_for_yaml_path(const gchar *path)
{
	g_autofree gchar *name = NULL;
	gchar *dot;
	guint i;

	if (path == NULL)
		return NULL;

	name = g_strdup(path);
	dot = strchr(name, '.');
	if (dot == NULL)
		return NULL;
	*dot = '-';

	for (i = 1; i < N_PROPS; i++) {
		if (strcmp(g_param_spec_get_name(properties[i]), name) == 0)
			return properties[i];
	}
	return NULL;
}

static guint
prop_id_for_pspec(GParamSpec *pspec)
{
	guint i;

	for (i = 1; i < N_PROPS; i++) {
		if (properties[i] == pspec)
			return i;
	}
	return 0;
}

/* --- string <-> value conversion (shared by YAML and --set) --- */

static gboolean
parse_boolean(
	const gchar *text,
	gboolean    *out
){
	if (g_ascii_strcasecmp(text, "true") == 0 ||
	    g_ascii_strcasecmp(text, "yes") == 0 ||
	    g_ascii_strcasecmp(text, "on") == 0) {
		*out = TRUE;
		return TRUE;
	}
	if (g_ascii_strcasecmp(text, "false") == 0 ||
	    g_ascii_strcasecmp(text, "no") == 0 ||
	    g_ascii_strcasecmp(text, "off") == 0) {
		*out = FALSE;
		return TRUE;
	}
	return FALSE;
}

static gboolean
is_null_text(const gchar *text)
{
	return text == NULL || strcmp(text, "~") == 0 ||
	       g_ascii_strcasecmp(text, "null") == 0;
}

/*
 * value_from_text:
 * Converts one YAML scalar (or a comma-separated list for string list
 * options) to a GValue of the pspec's type.  Initializes @out.  Rejects
 * malformed and out-of-range input instead of clamping: a typo in a
 * config file must be reported, not silently "fixed".
 */
static gboolean
value_from_text(
	GParamSpec   *pspec,
	const gchar  *key,
	const gchar  *text,
	GValue       *out,
	GError      **error
){
	GType type;

	type = G_PARAM_SPEC_VALUE_TYPE(pspec);
	g_value_init(out, type);

	if (type == G_TYPE_STRING) {
		g_value_set_string(out, is_null_text(text) ? NULL : text);
		return TRUE;
	}

	if (text == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "%s: a value is required", key);
		return FALSE;
	}

	if (type == G_TYPE_BOOLEAN) {
		gboolean b;

		if (!parse_boolean(text, &b)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s: expected true or false, got '%s'", key, text);
			return FALSE;
		}
		g_value_set_boolean(out, b);
		return TRUE;
	}

	if (type == G_TYPE_INT) {
		GParamSpecInt *ispec;
		gint64 v;
		g_autoptr(GError) local = NULL;

		ispec = G_PARAM_SPEC_INT(pspec);
		if (!g_ascii_string_to_signed(text, 10, ispec->minimum,
		                              ispec->maximum, &v, &local)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s: expected an integer in [%d, %d], got '%s'",
			            key, ispec->minimum, ispec->maximum, text);
			return FALSE;
		}
		g_value_set_int(out, (gint)v);
		return TRUE;
	}

	if (type == G_TYPE_DOUBLE) {
		GParamSpecDouble *dspec;
		gchar *end;
		gdouble v;

		dspec = G_PARAM_SPEC_DOUBLE(pspec);
		v = g_ascii_strtod(text, &end);
		if (end == text || *end != '\0' || !isfinite(v) ||
		    v < dspec->minimum || v > dspec->maximum) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s: expected a number in [%g, %g], got '%s'",
			            key, dspec->minimum, dspec->maximum, text);
			return FALSE;
		}
		g_value_set_double(out, v);
		return TRUE;
	}

	if (G_TYPE_IS_ENUM(type)) {
		gint v;

		if (!lf_enum_from_nick(type, text, &v)) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s: unknown value '%s'", key, text);
			return FALSE;
		}
		g_value_set_enum(out, v);
		return TRUE;
	}

	if (type == G_TYPE_STRV) {
		g_auto(GStrv) parts = NULL;
		guint i;

		parts = g_strsplit(text, ",", -1);
		for (i = 0; parts[i] != NULL; i++)
			g_strstrip(parts[i]);
		g_value_take_boxed(out, g_steal_pointer(&parts));
		return TRUE;
	}

	g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
	            "%s: unsupported option type %s", key, g_type_name(type));
	return FALSE;
}

/*
 * value_from_node:
 * YAML-node flavour of value_from_text: mappings are rejected, null
 * clears string options, and list options require a sequence of
 * scalars.
 */
static gboolean
value_from_node(
	GParamSpec   *pspec,
	const gchar  *key,
	YamlNode     *node,
	GValue       *out,
	GError      **error
){
	GType type;
	YamlNodeType kind;

	type = G_PARAM_SPEC_VALUE_TYPE(pspec);
	kind = yaml_node_get_node_type(node);

	if (kind == YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "%s: expected a value, got a mapping", key);
		return FALSE;
	}

	if (type == G_TYPE_STRV) {
		YamlSequence *seq;
		GPtrArray *items;
		guint i;
		guint n;

		if (kind == YAML_NODE_NULL) {
			g_value_init(out, G_TYPE_STRV);
			return TRUE;
		}
		if (kind != YAML_NODE_SEQUENCE) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "%s: expected a list", key);
			return FALSE;
		}

		seq = yaml_node_get_sequence(node);
		n = yaml_sequence_get_length(seq);
		items = g_ptr_array_new_with_free_func(g_free);
		for (i = 0; i < n; i++) {
			YamlNode *element;

			element = yaml_sequence_get_element(seq, i);
			if (yaml_node_get_node_type(element) != YAML_NODE_SCALAR) {
				g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
				            "%s[%u]: expected a string", key, i);
				g_ptr_array_unref(items);
				return FALSE;
			}
			g_ptr_array_add(items, g_strdup(yaml_node_get_scalar(element)));
		}
		g_ptr_array_add(items, NULL);
		g_value_init(out, G_TYPE_STRV);
		g_value_take_boxed(out, g_ptr_array_free(items, FALSE));
		return TRUE;
	}

	if (kind == YAML_NODE_SEQUENCE) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "%s: expected a single value, got a list", key);
		return FALSE;
	}

	return value_from_text(pspec, key,
	                       kind == YAML_NODE_NULL ? NULL : yaml_node_get_scalar(node),
	                       out, error);
}

/* renders a value as a YAML scalar or flow sequence */
static gchar *
value_to_yaml(const GValue *value)
{
	GType type;

	type = G_VALUE_TYPE(value);

	if (type == G_TYPE_STRING) {
		const gchar *s;
		g_autofree gchar *escaped = NULL;

		s = g_value_get_string(value);
		if (s == NULL)
			return g_strdup("null");
		escaped = g_strescape(s, NULL);
		return g_strdup_printf("\"%s\"", escaped);
	}
	if (type == G_TYPE_BOOLEAN)
		return g_strdup(g_value_get_boolean(value) ? "true" : "false");
	if (type == G_TYPE_INT)
		return g_strdup_printf("%d", g_value_get_int(value));
	if (type == G_TYPE_DOUBLE) {
		gchar buf[G_ASCII_DTOSTR_BUF_SIZE];

		return g_strdup(g_ascii_dtostr(buf, sizeof(buf), g_value_get_double(value)));
	}
	if (G_TYPE_IS_ENUM(type))
		return g_strdup(lf_enum_to_nick(type, g_value_get_enum(value)));
	if (type == G_TYPE_STRV) {
		const gchar * const *strv;
		GString *out;
		guint i;

		strv = (const gchar * const *)g_value_get_boxed(value);
		out = g_string_new("[");
		for (i = 0; strv != NULL && strv[i] != NULL; i++) {
			g_autofree gchar *escaped = NULL;

			escaped = g_strescape(strv[i], NULL);
			g_string_append_printf(out, "%s\"%s\"", i > 0 ? ", " : "", escaped);
		}
		g_string_append_c(out, ']');
		return g_string_free(out, FALSE);
	}
	return g_strdup("null");
}

/* --- GObject plumbing --- */

static void
lf_config_get_property(
	GObject    *object,
	guint       prop_id,
	GValue     *value,
	GParamSpec *pspec
){
	LfConfig *self;

	self = LF_CONFIG(object);
	if (prop_id == 0 || prop_id >= N_PROPS) {
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		return;
	}
	g_value_copy(&self->values[prop_id], value);
}

static void
lf_config_set_property(
	GObject      *object,
	guint         prop_id,
	const GValue *value,
	GParamSpec   *pspec
){
	LfConfig *self;

	self = LF_CONFIG(object);
	if (prop_id == 0 || prop_id >= N_PROPS) {
		G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
		return;
	}

	/* explicit notify only on change keeps "notify" meaningful for
	 * live-reload consumers */
	if (g_param_values_cmp(pspec, &self->values[prop_id], value) == 0)
		return;

	g_value_copy(value, &self->values[prop_id]);
	g_object_notify_by_pspec(object, pspec);
}

static void
lf_config_finalize(GObject *object)
{
	LfConfig *self;
	guint i;

	self = LF_CONFIG(object);
	for (i = 1; i < N_PROPS; i++)
		g_value_unset(&self->values[i]);
	g_hash_table_unref(self->bindings);
	g_hash_table_unref(self->features);

	G_OBJECT_CLASS(lf_config_parent_class)->finalize(object);
}

#define RW_FLAGS (G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS)

static void
lf_config_class_init(LfConfigClass *klass)
{
	GObjectClass *object_class;

	object_class = G_OBJECT_CLASS(klass);
	object_class->get_property = lf_config_get_property;
	object_class->set_property = lf_config_set_property;
	object_class->finalize = lf_config_finalize;

	/**
	 * LfConfig:arena2-path:
	 *
	 * Daggerfall install root, DAGGER directory or ARENA2 directory.
	 */
	properties[PROP_ARENA2_PATH] = g_param_spec_string("arena2-path", NULL,
		"Daggerfall install root, DAGGER or ARENA2 directory (null: autodetect)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:arena2-autodetect:
	 *
	 * Search Steam, GOG/Heroic, Wine and standard directories.
	 */
	properties[PROP_ARENA2_AUTODETECT] = g_param_spec_boolean("arena2-autodetect", NULL,
		"Search Steam, GOG/Heroic, Wine and standard directories for Daggerfall",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:arena2-search-paths:
	 *
	 * Extra directories searched for a Daggerfall install.
	 */
	properties[PROP_ARENA2_SEARCH_PATHS] = g_param_spec_boxed("arena2-search-paths", NULL,
		"Extra directories searched for a Daggerfall install, after launchers",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:video-width:
	 *
	 * Window width in pixels.
	 */
	properties[PROP_VIDEO_WIDTH] = g_param_spec_int("video-width", NULL,
		"Window width in pixels", 320, 16384, 1280, RW_FLAGS);

	/**
	 * LfConfig:video-height:
	 *
	 * Window height in pixels.
	 */
	properties[PROP_VIDEO_HEIGHT] = g_param_spec_int("video-height", NULL,
		"Window height in pixels", 200, 16384, 720, RW_FLAGS);

	/**
	 * LfConfig:video-fullscreen:
	 *
	 * Start in fullscreen.
	 */
	properties[PROP_VIDEO_FULLSCREEN] = g_param_spec_boolean("video-fullscreen", NULL,
		"Start in fullscreen", FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-vsync:
	 *
	 * Synchronize frames with the display refresh.
	 */
	properties[PROP_VIDEO_VSYNC] = g_param_spec_boolean("video-vsync", NULL,
		"Synchronize frames with the display refresh", TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-target-fps:
	 *
	 * Frame rate cap; 0 means uncapped.
	 */
	properties[PROP_VIDEO_TARGET_FPS] = g_param_spec_int("video-target-fps", NULL,
		"Frame rate cap (0: uncapped)", 0, 1000, 60, RW_FLAGS);

	/**
	 * LfConfig:video-fov:
	 *
	 * Vertical field of view in degrees.
	 */
	properties[PROP_VIDEO_FOV] = g_param_spec_double("video-fov", NULL,
		"Vertical field of view in degrees", 30.0, 120.0, 65.0, RW_FLAGS);

	/**
	 * LfConfig:video-intro:
	 *
	 * Play the intro cinematics at launch.
	 */
	properties[PROP_VIDEO_INTRO] = g_param_spec_boolean("video-intro", NULL,
		"Play the intro cinematics (ANIM0000.VID, ANIM0011.VID, DAG2.VID) before the title "
		"screen; any key skips one",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-texture-filter:
	 *
	 * How world textures are sampled.
	 */
	properties[PROP_VIDEO_TEXTURE_FILTER] = g_param_spec_string("video-texture-filter", NULL,
		"How world textures are sampled: point, point-mipmapped (Daggerfall Unity's Point "
		"filter with mipmaps), bilinear or trilinear; an unknown name keeps point-mipmapped",
		"point-mipmapped", RW_FLAGS);

	/**
	 * LfConfig:video-retro-mode:
	 *
	 * Retro rendering of the 3D view.
	 */
	properties[PROP_VIDEO_RETRO_MODE] = g_param_spec_enum("video-retro-mode", NULL,
		"Draw the 3D view at a low resolution and scale it up with point sampling: off, 320x200 "
		"(200 pixels high, classic Daggerfall) or 640x400; the HUD and windows stay sharp "
		"(Daggerfall Unity RetroRenderingMode; M7)",
		LF_TYPE_RETRO_MODE, LF_RETRO_MODE_OFF, RW_FLAGS);

	/**
	 * LfConfig:video-dungeon-textures:
	 *
	 * How each dungeon's texture table is chosen.
	 */
	properties[PROP_VIDEO_DUNGEON_TEXTURES] = g_param_spec_enum("video-dungeon-textures", NULL,
		"How each dungeon's texture set is chosen: classic (classic Daggerfall's table, from the "
		"dungeon's location id and its climate), climate (by climate, the main story dungeons "
		"classic), climate-all (by climate everywhere), random (from every set, the main story "
		"dungeons classic) or random-all; the next dungeon entered uses it (Daggerfall Unity "
		"RandomDungeonTextures)",
		LF_TYPE_DUNGEON_TEXTURE_MODE, LF_DUNGEON_TEXTURE_MODE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:video-render-scale:
	 *
	 * The 3D view's resolution as a fraction of the window's.
	 */
	properties[PROP_VIDEO_RENDER_SCALE] = g_param_spec_double("video-render-scale", NULL,
		"Draw the 3D view at this fraction of the window's resolution (0.25 .. 1) and scale it "
		"up smoothly; the HUD and windows stay sharp; video.retro-mode wins when it is on (M8)",
		0.25, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:video-shadows:
	 *
	 * 3D shadow maps (M14).
	 */
	properties[PROP_VIDEO_SHADOWS] = g_param_spec_enum("video-shadows", NULL,
		"3D shadows: off (classic), low (the sun, one cascade), medium (two cascades and the "
		"torch), high (three cascades, two shadowed lights: the torch and a spell or a key "
		"light), ultra (four cascades, four shadowed lights, softer edges) (M14)",
		LF_TYPE_SHADOW_QUALITY, LF_SHADOW_QUALITY_OFF, RW_FLAGS);

	/**
	 * LfConfig:video-shadow-distance:
	 *
	 * How far the sun's and moon's shadows reach.
	 */
	properties[PROP_VIDEO_SHADOW_DISTANCE] = g_param_spec_double("video-shadow-distance", NULL,
		"How far from the eye the sun's and moon's shadows reach, in metres (low: half of it, "
		"ultra: one and a half) (M14)",
		10.0, 1000.0, 80.0, RW_FLAGS);

	/**
	 * LfConfig:video-spell-shadows:
	 *
	 * Spell lights cast shadows.
	 */
	properties[PROP_VIDEO_SPELL_SHADOWS] = g_param_spec_boolean("video-spell-shadows", NULL,
		"Spell lights (Light, missiles, impacts, the casting hand) cast shadows when "
		"video.shadows has shadowed lights (high and ultra; medium shadows the torch only) (M14)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-volumetric-air:
	 *
	 * The volumetric air pass.
	 */
	properties[PROP_VIDEO_VOLUMETRIC_AIR] = g_param_spec_boolean("video-volumetric-air", NULL,
		"Light in the air: dust that the torch and the braziers shine through in dungeons, "
		"sun shafts behind buildings at dawn and dusk; shafts need video.shadows (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-volumetric-density:
	 *
	 * How thick the volumetric air is.
	 */
	properties[PROP_VIDEO_VOLUMETRIC_DENSITY] = g_param_spec_double("video-volumetric-density", NULL,
		"How thick the volumetric air is, as a multiple of librefall's own (0 .. 4) (M14)",
		0.0, 4.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:video-clustered-lights:
	 *
	 * Clustered point lights.
	 */
	properties[PROP_VIDEO_CLUSTERED_LIGHTS] = g_param_spec_boolean("video-clustered-lights", NULL,
		"Sort the point lights into clusters of the light grid stacked 4 metres high with up "
		"to 32 lights each, so every candle and torch of stacked dungeon levels lights its "
		"own surroundings (classic: one layer of 16) (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-interior-lighting:
	 *
	 * The interior lighting rules.
	 */
	properties[PROP_VIDEO_INTERIOR_LIGHTING] = g_param_spec_enum("video-interior-lighting", NULL,
		"Building interiors: classic (the day or night ambient) or daylight (daylight "
		"through the windows by day with the candles dimmed, the candles alone at night) (M14)",
		LF_TYPE_INTERIOR_LIGHTING, LF_INTERIOR_LIGHTING_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:video-lut-time-of-day:
	 *
	 * Colour lookup tables by time of day and weather.
	 */
	properties[PROP_VIDEO_LUT_TIME_OF_DAY] = g_param_spec_boolean("video-lut-time-of-day", NULL,
		"Grade the 3D view with colour lookup tables blended by the hour (dawn, day, dusk, "
		"night), the weather (rain, snow, fog) and the space (dungeons), on top of colour.* "
		"(M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-lut-strength:
	 *
	 * How much of the lookup tables' colour is used.
	 */
	properties[PROP_VIDEO_LUT_STRENGTH] = g_param_spec_double("video-lut-strength", NULL,
		"How much of the lookup tables' colour the 3D view takes (0 .. 1) (M14)",
		0.0, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:video-lut-dir:
	 *
	 * The player's time-of-day lookup tables.
	 */
	properties[PROP_VIDEO_LUT_DIR] = g_param_spec_string("video-lut-dir", NULL,
		"A directory whose dawn.cube, day.cube, dusk.cube, night.cube, rain.cube, snow.cube, "
		"fog.cube and dungeon.cube replace the built-in tables of video.lut-time-of-day "
		"(null: none) (M14)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:video-colour-lut:
	 *
	 * The player's own lookup table.
	 */
	properties[PROP_VIDEO_COLOUR_LUT] = g_param_spec_string("video-colour-lut", NULL,
		"A .cube colour lookup table (3D or 1D) the 3D view is graded with after the "
		"time-of-day tables (null: none) (M14)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:video-vr:
	 *
	 * M14 (U14.7): play in a VR headset (--vr).
	 */
	properties[PROP_VIDEO_VR] = g_param_spec_boolean("video-vr", NULL,
		"Play in a VR headset through OpenXR (--vr): stereo, head tracking, motion controllers, "
		"the windows and HUD on a panel in front of you; without an OpenXR runtime and a "
		"connected headset the game refuses to start (exit status 9); the vr.* options tune it",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:camera-mode:
	 *
	 * Camera mode at startup.
	 */
	properties[PROP_CAMERA_MODE] = g_param_spec_enum("camera-mode", NULL,
		"Camera at startup: free, first-person or third-person",
		LF_TYPE_CAMERA_MODE, LF_CAMERA_MODE_FIRST_PERSON, RW_FLAGS);

	/**
	 * LfConfig:camera-distance:
	 *
	 * Third-person camera distance in meters.
	 */
	properties[PROP_CAMERA_DISTANCE] = g_param_spec_double("camera-distance", NULL,
		"Third-person camera distance in meters", 1.0, 30.0, 4.0, RW_FLAGS);

	/**
	 * LfConfig:camera-shoulder-offset:
	 *
	 * Third-person sideways offset in meters (negative: left shoulder).
	 */
	properties[PROP_CAMERA_SHOULDER_OFFSET] = g_param_spec_double("camera-shoulder-offset", NULL,
		"Third-person sideways offset in meters (negative: left shoulder)",
		-3.0, 3.0, 0.6, RW_FLAGS);

	/**
	 * LfConfig:camera-mouse-sensitivity:
	 *
	 * Mouse look sensitivity in degrees per pixel.
	 */
	properties[PROP_CAMERA_MOUSE_SENSITIVITY] = g_param_spec_double("camera-mouse-sensitivity", NULL,
		"Mouse look sensitivity in degrees per pixel", 0.01, 5.0, 0.15, RW_FLAGS);

	/**
	 * LfConfig:camera-invert-y:
	 *
	 * Invert vertical mouse look.
	 */
	properties[PROP_CAMERA_INVERT_Y] = g_param_spec_boolean("camera-invert-y", NULL,
		"Invert vertical mouse look", FALSE, RW_FLAGS);

	/**
	 * LfConfig:camera-zoom-min-distance:
	 *
	 * The near end of the third-person zoom.
	 */
	properties[PROP_CAMERA_ZOOM_MIN_DISTANCE] = g_param_spec_double("camera-zoom-min-distance", NULL,
		"Nearest third-person camera distance of the mouse wheel zoom; zooming in past it "
		"crosses into first person (M8)",
		0.5, 10.0, 1.5, RW_FLAGS);

	/**
	 * LfConfig:camera-zoom-max-distance:
	 *
	 * The far end of the third-person zoom.
	 */
	properties[PROP_CAMERA_ZOOM_MAX_DISTANCE] = g_param_spec_double("camera-zoom-max-distance", NULL,
		"Farthest third-person camera distance of the mouse wheel zoom (raised to camera.distance "
		"when that is farther; M8)",
		1.0, 30.0, 8.0, RW_FLAGS);

	/**
	 * LfConfig:camera-zoom-step:
	 *
	 * Distance per wheel notch.
	 */
	properties[PROP_CAMERA_ZOOM_STEP] = g_param_spec_double("camera-zoom-step", NULL,
		"How far one notch of the mouse wheel moves the third-person camera (M8)",
		0.05, 5.0, 0.75, RW_FLAGS);

	/**
	 * LfConfig:camera-zoom-speed:
	 *
	 * How fast the camera eases to the zoom.
	 */
	properties[PROP_CAMERA_ZOOM_SPEED] = g_param_spec_double("camera-zoom-speed", NULL,
		"How fast the third-person camera eases to the zoomed distance, per second (0 jumps; "
		"M8)",
		0.0, 60.0, 10.0, RW_FLAGS);

	/**
	 * LfConfig:controls-head-bobbing:
	 *
	 * Bob the first-person view while walking.
	 */
	properties[PROP_CONTROLS_HEAD_BOBBING] = g_param_spec_boolean("controls-head-bobbing", NULL,
		"Bob the first-person view while walking", TRUE, RW_FLAGS);

	/**
	 * LfConfig:controls-toggle-sneak:
	 *
	 * The sneak key toggles sneaking instead of being held.
	 */
	properties[PROP_CONTROLS_TOGGLE_SNEAK] = g_param_spec_boolean("controls-toggle-sneak", NULL,
		"The sneak key toggles sneaking instead of being held", FALSE, RW_FLAGS);

	/**
	 * LfConfig:controls-handedness:
	 *
	 * Which hand draws the first-person weapon.
	 */
	properties[PROP_CONTROLS_HANDEDNESS] = g_param_spec_enum("controls-handedness", NULL,
		"First-person weapon hand: right (classic), left, by-hand or dual-wield",
		LF_TYPE_HANDEDNESS, LF_HANDEDNESS_RIGHT, RW_FLAGS);

	/**
	 * LfConfig:controls-weapon-swing-mode:
	 *
	 * How the attack input swings the weapon.
	 */
	properties[PROP_CONTROLS_WEAPON_SWING_MODE] = g_param_spec_enum("controls-weapon-swing-mode", NULL,
		"Attack input: vanilla (hold attack and drag the mouse), click (each click swings) "
		"or hold (holding attack keeps swinging)",
		LF_TYPE_WEAPON_SWING_MODE, LF_WEAPON_SWING_MODE_VANILLA, RW_FLAGS);

	/**
	 * LfConfig:controls-weapon-sensitivity:
	 *
	 * Mouse gesture sensitivity of vanilla swings.
	 */
	properties[PROP_CONTROLS_WEAPON_SENSITIVITY] = g_param_spec_double("controls-weapon-sensitivity", NULL,
		"Mouse gesture sensitivity of vanilla swings (higher: shorter drags swing)",
		0.1, 10.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:controls-camera-recoil:
	 *
	 * Camera shake when the player is hit.
	 */
	properties[PROP_CONTROLS_CAMERA_RECOIL] = g_param_spec_enum("controls-camera-recoil", NULL,
		"Camera shake when the player is hit: off, low, medium, high or very-high",
		LF_TYPE_CAMERA_RECOIL, LF_CAMERA_RECOIL_HIGH, RW_FLAGS);

	/**
	 * LfConfig:controls-instant-repairs:
	 *
	 * Shops repair items at once.
	 */
	properties[PROP_CONTROLS_INSTANT_REPAIRS] = g_param_spec_boolean("controls-instant-repairs", NULL,
		"Shops and guilds repair items at once instead of keeping them for days (Daggerfall "
		"Unity InstantRepairs; M6)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controls-allow-magic-repairs:
	 *
	 * Shops repair magic items.
	 */
	properties[PROP_CONTROLS_ALLOW_MAGIC_REPAIRS] = g_param_spec_boolean("controls-allow-magic-repairs", NULL,
		"Shops and guilds also repair magic items, which classic Daggerfall refuses (Daggerfall "
		"Unity AllowMagicRepairs; M6)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controls-enable-controller:
	 *
	 * Read the first gamepad.
	 */
	properties[PROP_CONTROLS_ENABLE_CONTROLLER] = g_param_spec_boolean("controls-enable-controller", NULL,
		"Read the first gamepad: its buttons and stick directions are keys such as \"PadA\" or "
		"\"PadLeftUp\" in input bindings (Daggerfall Unity EnableController; M7 parity)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:controls-joystick-deadzone:
	 *
	 * Stick travel ignored around the centre.
	 */
	properties[PROP_CONTROLS_JOYSTICK_DEADZONE] = g_param_spec_double("controls-joystick-deadzone", NULL,
		"How far (0 .. 0.9 of the travel) a gamepad stick must lean before its direction counts "
		"as a held key (Daggerfall Unity JoystickDeadzone; M7 parity)",
		0.0, 0.9, 0.25, RW_FLAGS);

	/**
	 * LfConfig:controls-mouse-smoothing:
	 *
	 * Mouse look smoothing.
	 */
	properties[PROP_CONTROLS_MOUSE_SMOOTHING] = g_param_spec_double("controls-mouse-smoothing", NULL,
		"Mouse look smoothing, 0 (off, classic) .. 0.9: the share of the remaining turn kept for "
		"later frames at 60 FPS (Daggerfall Unity MouseLookSmoothingFactor, whose default is "
		"0.5; M7)",
		0.0, 0.9, 0.0, RW_FLAGS);

	/**
	 * LfConfig:controls-bow-drawback:
	 *
	 * Hold attack to draw a bow.
	 */
	properties[PROP_CONTROLS_BOW_DRAWBACK] = g_param_spec_boolean("controls-bow-drawback", NULL,
		"Bows draw while attack is held and shoot when it is released; off, a click shoots at "
		"once (Daggerfall Unity BowDrawback; M7)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controls-joystick-look-sensitivity:
	 *
	 * Right stick look speed.
	 */
	properties[PROP_CONTROLS_JOYSTICK_LOOK_SENSITIVITY] = g_param_spec_double(
		"controls-joystick-look-sensitivity", NULL,
		"Scale of the gamepad's right stick look, 120 degrees per second at full lean times "
		"this (Daggerfall Unity JoystickLookSensitivity; M7)",
		0.1, 4.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:controls-joystick-cursor-sensitivity:
	 *
	 * Left stick pointer speed in windows.
	 */
	properties[PROP_CONTROLS_JOYSTICK_CURSOR_SENSITIVITY] = g_param_spec_double(
		"controls-joystick-cursor-sensitivity", NULL,
		"Scale of the pointer the gamepad's left stick moves while a window is open, 600 "
		"pixels per second at full lean times this; PadA clicks (Daggerfall Unity "
		"JoystickCursorSensitivity; M7)",
		0.1, 5.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:controls-joystick-movement-threshold:
	 *
	 * Left stick lean for full speed.
	 */
	properties[PROP_CONTROLS_JOYSTICK_MOVEMENT_THRESHOLD] = g_param_spec_double(
		"controls-joystick-movement-threshold", NULL,
		"How far (0.1 .. 1 of the travel) the gamepad's left stick leans for full walking "
		"speed; less lean walks slower (Daggerfall Unity JoystickMovementThreshold; M7)",
		0.1, 1.0, 0.9, RW_FLAGS);

	/**
	 * LfConfig:controls-camera-zoom-modifier:
	 *
	 * The key that makes the mouse wheel zoom the camera.
	 */
	properties[PROP_CONTROLS_CAMERA_ZOOM_MODIFIER] = g_param_spec_enum("controls-camera-zoom-modifier", NULL,
		"The key held with the mouse wheel to zoom the camera from the farthest third-person "
		"distance into first person: ctrl, alt, shift, none (the wheel alone) or off (M8)",
		LF_TYPE_ZOOM_MODIFIER, LF_ZOOM_MODIFIER_CTRL, RW_FLAGS);

	/**
	 * LfConfig:world-start-location:
	 *
	 * Location to start at.
	 */
	properties[PROP_WORLD_START_LOCATION] = g_param_spec_string("world-start-location", NULL,
		"Location to start at (e.g. \"Daggerfall\", \"Privateer's Hold\")",
		"Daggerfall", RW_FLAGS);

	/**
	 * LfConfig:world-start-region:
	 *
	 * Region used to disambiguate the start location.
	 */
	properties[PROP_WORLD_START_REGION] = g_param_spec_string("world-start-region", NULL,
		"Region used to disambiguate the start location (null: any)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:world-view-distance:
	 *
	 * Streamed terrain radius in world map pixels.
	 */
	properties[PROP_WORLD_VIEW_DISTANCE] = g_param_spec_int("world-view-distance", NULL,
		"Streamed terrain radius around the player in world map pixels",
		1, 10, 2, RW_FLAGS);

	/**
	 * LfConfig:world-time-scale:
	 *
	 * Game seconds per real second.
	 */
	properties[PROP_WORLD_TIME_SCALE] = g_param_spec_double("world-time-scale", NULL,
		"Game seconds that pass per real second", 0.0, 1000.0, 12.0, RW_FLAGS);

	/**
	 * LfConfig:world-random-encounters:
	 *
	 * Wandering monsters appear.
	 */
	properties[PROP_WORLD_RANDOM_ENCOUNTERS] = g_param_spec_boolean("world-random-encounters", NULL,
		"Wandering monsters appear outside at night and in dungeons over time (Daggerfall's "
		"intermittent spawns; LfEncounters)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:world-weather:
	 *
	 * The weather changes.
	 */
	properties[PROP_WORLD_WEATHER] = g_param_spec_boolean("world-weather", NULL,
		"The regional weather changes with the climate and the day (false keeps it sunny, "
		"for reproducible screenshots)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:start-cell-x:
	 *
	 * New game start map pixel X (Daggerfall Unity StartCellX).
	 */
	properties[PROP_START_CELL_X] = g_param_spec_int("start-cell-x", NULL,
		"New game start world map pixel X (109,158 is Privateer's Hold)",
		0, 999, 109, RW_FLAGS);

	/**
	 * LfConfig:start-cell-y:
	 *
	 * New game start map pixel Y (Daggerfall Unity StartCellY).
	 */
	properties[PROP_START_CELL_Y] = g_param_spec_int("start-cell-y", NULL,
		"New game start world map pixel Y", 0, 499, 158, RW_FLAGS);

	/**
	 * LfConfig:start-in-dungeon:
	 *
	 * Start inside the start location's dungeon when it has one.
	 */
	properties[PROP_START_IN_DUNGEON] = g_param_spec_boolean("start-in-dungeon", NULL,
		"Start a new game inside the start location's dungeon when it has one",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:start-location:
	 *
	 * New game start location by name; overrides the start cell.
	 */
	properties[PROP_START_LOCATION] = g_param_spec_string("start-location", NULL,
		"New game start location by name, overriding start.cell-x/y "
		"(region from world.start-region; null: use the cell)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:start-quick-character:
	 *
	 * Start new games with a quick-start character.
	 */
	properties[PROP_START_QUICK_CHARACTER] = g_param_spec_boolean("start-quick-character", NULL,
		"Start new games with a quick-start character of start.quick-class instead of "
		"character creation (--quick-start forces it; headless runs always use it)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:start-quick-class:
	 *
	 * Class of the quick-start character.
	 */
	properties[PROP_START_QUICK_CLASS] = g_param_spec_string("start-quick-class", NULL,
		"Class of the quick-start character: a class name from CLASS*.CFG "
		"(Mage, Spellsword, Battlemage, Sorcerer, Healer, Nightblade, Bard, Burglar, "
		"Rogue, Acrobat, Thief, Assassin, Monk, Archer, Ranger, Barbarian, Warrior, Knight)",
		"Spellsword", RW_FLAGS);

	/**
	 * LfConfig:start-skip-intro:
	 *
	 * Skip the intro cinematics and the title menu.
	 */
	properties[PROP_START_SKIP_INTRO] = g_param_spec_boolean("start-skip-intro", NULL,
		"Skip the intro cinematics and the title menu: launching starts a new game at once",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:start-skip-chargen:
	 *
	 * Skip the character creation windows with a random character.
	 */
	properties[PROP_START_SKIP_CHARGEN] = g_param_spec_boolean("start-skip-chargen", NULL,
		"Skip the character creation windows with a random character (race, class, "
		"biography, name and face rolled)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:start-tutorial:
	 *
	 * Start the tutorial quest with a new game.
	 */
	properties[PROP_START_TUTORIAL] = g_param_spec_boolean("start-tutorial", NULL,
		"Start the tutorial quest (_TUTOR__) with a new game",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-random-encounters:
	 *
	 * Fast travel may be interrupted.
	 */
	properties[PROP_TRAVEL_RANDOM_ENCOUNTERS] = g_param_spec_boolean("travel-random-encounters", NULL,
		"Fast travel may be interrupted by an ambush on the way (librefall's rule; classic "
		"and Daggerfall Unity never interrupt a trip)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-ship-passage:
	 *
	 * Passage by ship can be bought.
	 */
	properties[PROP_TRAVEL_SHIP_PASSAGE] = g_param_spec_boolean("travel-ship-passage", NULL,
		"A player without a ship may pay for passage between port towns",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-roads:
	 *
	 * Generate the road network and draw it into the terrain.
	 */
	properties[PROP_TRAVEL_ROADS] = g_param_spec_boolean("travel-roads", NULL,
		"Roads between cities and hamlets and tracks to villages, generated from the map "
		"(cached) and drawn into the terrain (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-realtime:
	 *
	 * The travel map's trips are walked or ridden in real time.
	 */
	properties[PROP_TRAVEL_REALTIME] = g_param_spec_boolean("travel-realtime", NULL,
		"Trips from the travel map are walked or ridden through the world at up to "
		"travel.max-rate times speed instead of passing in a fade (Travel Options; M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-max-rate:
	 *
	 * The fastest a real-time journey runs.
	 */
	properties[PROP_TRAVEL_MAX_RATE] = g_param_spec_double("travel-max-rate", NULL,
		"Highest time compression of a real-time journey: roads run at this, open ground "
		"at 60% of it (M10)",
		1.0, 100.0, 100.0, RW_FLAGS);

	/**
	 * LfConfig:travel-stop-at-places:
	 *
	 * A journey stops when it reaches a place on the way.
	 */
	properties[PROP_TRAVEL_STOP_AT_PLACES] = g_param_spec_boolean("travel-stop-at-places", NULL,
		"A real-time journey stops once at each place it passes (M10)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-rest:
	 *
	 * Long journeys stop at inns or make camp for the night.
	 */
	properties[PROP_TRAVEL_REST] = g_param_spec_boolean("travel-rest", NULL,
		"A real-time journey rests the night at an inn on the way, or camps (M10)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-autopilot:
	 *
	 * The follow-road action walks the road the player stands on.
	 */
	properties[PROP_TRAVEL_AUTOPILOT] = g_param_spec_boolean("travel-autopilot", NULL,
		"The follow-road action walks the player along the road to the next junction; any "
		"movement key takes over again (needs travel.roads; M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-view:
	 *
	 * The travel view: a lifted camera with click-to-route.
	 */
	properties[PROP_TRAVEL_VIEW] = g_param_spec_boolean("travel-view", NULL,
		"The travel-view action lifts the camera over the world, marks far places and "
		"walks to a clicked spot in real time (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-discover-on-approach:
	 *
	 * Dungeons are discovered when the player comes near.
	 */
	properties[PROP_TRAVEL_DISCOVER_ON_APPROACH] = g_param_spec_boolean("travel-discover-on-approach", NULL,
		"Dungeons within travel.discovery-radius of the player are discovered (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-discovery-radius:
	 *
	 * How near a dungeon must be to be discovered.
	 */
	properties[PROP_TRAVEL_DISCOVERY_RADIUS] = g_param_spec_double("travel-discovery-radius", NULL,
		"Metres within which a dungeon is discovered on approach (M10)",
		50.0, 5000.0, 600.0, RW_FLAGS);

	/**
	 * LfConfig:travel-portal-stone:
	 *
	 * The Portal Stone.
	 */
	properties[PROP_TRAVEL_PORTAL_STONE] = g_param_spec_boolean("travel-portal-stone", NULL,
		"A new character carries a Portal Stone that binds up to five places and returns "
		"to them (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-carriages:
	 *
	 * Carriages at the walled cities' gates sell fares.
	 */
	properties[PROP_TRAVEL_CARRIAGES] = g_param_spec_boolean("travel-carriages", NULL,
		"A carriage and its driver stand at the gates of walled cities and sell fares to "
		"other cities (Immersive Travel, re-derived; M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:map-dungeon-memory:
	 *
	 * Spaces whose automap discovery is kept.
	 */
	properties[PROP_MAP_DUNGEON_MEMORY] = g_param_spec_int("map-dungeon-memory", NULL,
		"Dungeons and interiors whose automap discovery is remembered (Daggerfall Unity "
		"AutomapNumberOfDungeons)",
		1, 1000, 50, RW_FLAGS);

	/**
	 * LfConfig:map-show-all-buildings:
	 *
	 * The town map colours every building from the start.
	 */
	properties[PROP_MAP_SHOW_ALL_BUILDINGS] = g_param_spec_boolean("map-show-all-buildings", NULL,
		"The town map colours ships and special buildings before they are discovered",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-enabled:
	 *
	 * Open the sound device.  Off, the game never opens it: no sound
	 * effects, music, ambience or cinematic sound (`--no-sound`).
	 */
	properties[PROP_AUDIO_ENABLED] = g_param_spec_boolean("audio-enabled", NULL,
		"Open the sound device (off: no sound effects, music, ambience or cinematic sound, "
		"the device is never opened; --no-sound)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:audio-master-volume:
	 *
	 * Master volume.
	 */
	properties[PROP_AUDIO_MASTER_VOLUME] = g_param_spec_double("audio-master-volume", NULL,
		"Master volume", 0.0, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:audio-music-volume:
	 *
	 * Music volume.
	 */
	properties[PROP_AUDIO_MUSIC_VOLUME] = g_param_spec_double("audio-music-volume", NULL,
		"Music volume", 0.0, 1.0, 0.7, RW_FLAGS);

	/**
	 * LfConfig:audio-sfx-volume:
	 *
	 * Sound effect volume.
	 */
	properties[PROP_AUDIO_SFX_VOLUME] = g_param_spec_double("audio-sfx-volume", NULL,
		"Sound effect volume", 0.0, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:audio-positional-sfx:
	 *
	 * Attenuate and pan sound effects by their position.
	 */
	properties[PROP_AUDIO_POSITIONAL_SFX] = g_param_spec_boolean("audio-positional-sfx", NULL,
		"Attenuate and pan sound effects by where they come from (off: every sound is flat)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:audio-soundfont:
	 *
	 * SoundFont (SF2) the music synthesizer plays MIDI.BSA with.
	 */
	properties[PROP_AUDIO_SOUNDFONT] = g_param_spec_string("audio-soundfont", NULL,
		"SoundFont (.sf2) for the music (null: the first of "
		"/usr/share/soundfonts/default.sf2, /usr/share/soundfonts/FluidR3_GM.sf2, "
		"/usr/share/sounds/sf2/FluidR3_GM.sf2; Fedora package fluid-soundfont-gm; "
		"none found: no music)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:audio-music-enabled:
	 *
	 * Play music.
	 */
	properties[PROP_AUDIO_MUSIC_ENABLED] = g_param_spec_boolean("audio-music-enabled", NULL,
		"Play MIDI.BSA music chosen by the song manager", TRUE, RW_FLAGS);

	/**
	 * LfConfig:audio-alternate-music:
	 *
	 * Use the alternate (FM) song lists.
	 */
	properties[PROP_AUDIO_ALTERNATE_MUSIC] = g_param_spec_boolean("audio-alternate-music", NULL,
		"Use Daggerfall Unity's alternate song lists (AlternateMusic) for exteriors and dungeons",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-skin:
	 *
	 * UI skin.
	 */
	properties[PROP_UI_SKIN] = g_param_spec_enum("ui-skin", NULL,
		"UI skin: classic (Daggerfall's art, 320x200), modern (libregnum theme) or plus "
		"(modern with librefall's own panels); switches at once",
		LF_TYPE_UI_SKIN_KIND, LF_UI_SKIN_KIND_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:ui-theme:
	 *
	 * Colour set of the modern and Plus skins.
	 */
	properties[PROP_UI_THEME] = g_param_spec_enum("ui-theme", NULL,
		"Colour set of the modern and Plus skins: ellesmere (dark panels, teal accent; "
		"the default) or gilt (the original slate-and-gold panels). Switches at once",
		LF_TYPE_UI_THEME, LF_UI_THEME_ELLESMERE, RW_FLAGS);

	/**
	 * LfConfig:ui-scale:
	 *
	 * Pixels per virtual unit.  0 is automatic: classic fills the window,
	 * modern and plus hold the 1280x720 pixel size.
	 */
	properties[PROP_UI_SCALE] = g_param_spec_int("ui-scale", NULL,
		"Pixels per virtual unit (0: classic uses the largest whole factor that fits; "
		"modern and plus keep the pixel size of a 1280x720 window, so a larger window "
		"shows more instead of stretching that layout). 1..16 is an explicit size, "
		"never more than fits a 320x200 window",
		0, 16, 0, RW_FLAGS);

	/**
	 * LfConfig:ui-crosshair:
	 *
	 * Draw a crosshair in the middle of the view.
	 */
	properties[PROP_UI_CROSSHAIR] = g_param_spec_boolean("ui-crosshair", NULL,
		"Draw a crosshair in the middle of the view", TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-quest-clocks-as-countdown:
	 *
	 * Quest journal clocks show the time left.
	 */
	properties[PROP_UI_QUEST_CLOCKS_AS_COUNTDOWN] = g_param_spec_boolean(
		"ui-quest-clocks-as-countdown", NULL,
		"Quest texts show the days left on a quest clock instead of the days it was set to "
		"(Daggerfall Unity ShowQuestJournalClocksAsCountdown)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-addons-enabled:
	 *
	 * Load UI addons.
	 */
	properties[PROP_UI_ADDONS_ENABLED] = g_param_spec_boolean("ui-addons-enabled", NULL,
		"Load UI addons (mods with a ui: section; never with --no-mods)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-addons-disabled:
	 *
	 * UI addon ids that are never loaded.
	 */
	properties[PROP_UI_ADDONS_DISABLED] = g_param_spec_boxed("ui-addons-disabled", NULL,
		"UI addon ids that are never loaded (the player's own switches live in "
		"$XDG_CONFIG_HOME/librefall/addons/addons.yaml)",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:ui-modern-talk-style:
	 *
	 * The talk window's modern conversation style.
	 */
	properties[PROP_UI_MODERN_TALK_STYLE] = g_param_spec_boolean("ui-modern-talk-style", NULL,
		"The talk window keeps the whole conversation and shows the player's questions in "
		"it (Daggerfall Unity EnableModernConversationStyleInTalkWindow)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-shop-quality:
	 *
	 * How entering a shop tells its quality.
	 */
	properties[PROP_UI_SHOP_QUALITY] = g_param_spec_enum("ui-shop-quality", NULL,
		"How entering a shop tells its quality: popup (classic), hud or none (Daggerfall "
		"Unity ShopQualityPresentation)",
		LF_TYPE_SHOP_QUALITY_PRESENTATION, LF_SHOP_QUALITY_PRESENTATION_POPUP, RW_FLAGS);

	/**
	 * LfConfig:ui-shop-quality-hud-delay:
	 *
	 * Seconds the shop quality HUD line shows.
	 */
	properties[PROP_UI_SHOP_QUALITY_HUD_DELAY] = g_param_spec_int("ui-shop-quality-hud-delay", NULL,
		"Seconds the shop quality line shows with ui.shop-quality=hud (Daggerfall Unity "
		"ShopQualityHUDDelay)",
		1, 10, 4, RW_FLAGS);

	/**
	 * LfConfig:ui-illegal-rest-warning:
	 *
	 * Ask before resting where it is a crime.
	 */
	properties[PROP_UI_ILLEGAL_REST_WARNING] = g_param_spec_boolean("ui-illegal-rest-warning", NULL,
		"Ask before resting in town streets, where it is vagrancy (Daggerfall Unity "
		"IllegalRestWarning)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-large-hud:
	 *
	 * The classic bottom bar instead of the small HUD.
	 */
	properties[PROP_UI_LARGE_HUD] = g_param_spec_boolean("ui-large-hud", NULL,
		"Show classic Daggerfall's large HUD bar (MAIN00I0.IMG: portrait, vitals, interaction "
		"mode, buttons) instead of the small compass and vitals (Daggerfall Unity LargeHUD; M7 "
		"parity)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-large-hud-docked:
	 *
	 * The large HUD spans the screen's width.
	 */
	properties[PROP_UI_LARGE_HUD_DOCKED] = g_param_spec_boolean("ui-large-hud-docked", NULL,
		"The large HUD spans the bottom of the screen as in classic Daggerfall, and the "
		"first-person weapon and casting hands stand above it; undocked it keeps its own "
		"scale and alignment (Daggerfall Unity LargeHUDDocked)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-large-hud-undocked-scale:
	 *
	 * The undocked large HUD's size.
	 */
	properties[PROP_UI_LARGE_HUD_UNDOCKED_SCALE] = g_param_spec_double("ui-large-hud-undocked-scale", NULL,
		"Size of the undocked large HUD, 0.25 .. 2 times the docked bar (Daggerfall Unity "
		"LargeHUDUndockedScale)",
		0.25, 2.0, 0.75, RW_FLAGS);

	/**
	 * LfConfig:ui-large-hud-undocked-alignment:
	 *
	 * Where the undocked large HUD sits.
	 */
	properties[PROP_UI_LARGE_HUD_UNDOCKED_ALIGNMENT] = g_param_spec_enum(
		"ui-large-hud-undocked-alignment", NULL,
		"Where the undocked large HUD sits along the bottom: center, left or right (Daggerfall "
		"Unity LargeHUDUndockedAlignment)",
		LF_TYPE_HUD_ALIGNMENT, LF_HUD_ALIGNMENT_CENTER, RW_FLAGS);

	/**
	 * LfConfig:ui-large-hud-undocked-offset-weapon:
	 *
	 * The weapon stands above an undocked large HUD.
	 */
	properties[PROP_UI_LARGE_HUD_UNDOCKED_OFFSET_WEAPON] = g_param_spec_boolean(
		"ui-large-hud-undocked-offset-weapon", NULL,
		"The first-person weapon and casting hands stand above an undocked large HUD instead "
		"of behind it (always above a docked one; Daggerfall Unity "
		"LargeHUDUndockedOffsetWeapon)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-interaction-mode-icon:
	 *
	 * The steal / grab / info / talk icon beside the vitals.
	 */
	properties[PROP_UI_INTERACTION_MODE_ICON] = g_param_spec_string("ui-interaction-mode-icon", NULL,
		"The activation mode icon beside the vitals: \"classic\" (MAIN01I0.IMG's art) or "
		"\"none\" (Daggerfall Unity InteractionModeIcon; M7 parity)",
		"classic", RW_FLAGS);

	/**
	 * LfConfig:ui-tooltips:
	 *
	 * Name buttons when the pointer rests on them.
	 */
	properties[PROP_UI_TOOLTIPS] = g_param_spec_boolean("ui-tooltips", NULL,
		"Show a tooltip over the large HUD's buttons and the M7 windows' buttons while the "
		"pointer rests on them (Daggerfall Unity EnableToolTips; M7 parity)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-dungeon-exit-wagon-prompt:
	 *
	 * A cart owner at a dungeon exit is asked about the wagon.
	 */
	properties[PROP_UI_DUNGEON_EXIT_WAGON_PROMPT] = g_param_spec_boolean("ui-dungeon-exit-wagon-prompt", NULL,
		"Ask a player with a cart at a dungeon's exit door whether to open the wagon before "
		"leaving (Daggerfall Unity DungeonExitWagonPrompt; M7 parity)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-enhanced-item-lists:
	 *
	 * Sixteen-row item lists.
	 */
	properties[PROP_UI_ENHANCED_ITEM_LISTS] = g_param_spec_boolean("ui-enhanced-item-lists", NULL,
		"The inventory, loot and trade windows' item lists show sixteen smaller buttons, eight "
		"rows of two, instead of four rows; the arrows move a row (Daggerfall Unity "
		"EnableEnhancedItemLists, whose default is on; M7)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-quest-tracker:
	 *
	 * The tracked quests on the HUD.
	 */
	properties[PROP_UI_QUEST_TRACKER] = g_param_spec_boolean("ui-quest-tracker", NULL,
		"The HUD lists the tracked quests with their objectives, progress and the distance to "
		"the waypoint, in the style of World of Warcraft's quest tracker (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-quest-beacon:
	 *
	 * A beacon of light over the waypoint.
	 */
	properties[PROP_UI_QUEST_BEACON] = g_param_spec_boolean("ui-quest-beacon", NULL,
		"A beacon of light drawn in 3D over the quest waypoint (the next door, the exit, the "
		"person), with its distance, and an arrow at the screen's edge when it is out of view; "
		"needs quests.guidance town or exact (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-quest-herald:
	 *
	 * Announcements of quest events.
	 */
	properties[PROP_UI_QUEST_HERALD] = g_param_spec_boolean("ui-quest-herald", NULL,
		"Announce in the middle of the screen when a quest starts, its journal is updated, it "
		"is done or failed, and the last day of its time limit (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-action-bars:
	 *
	 * World of Warcraft style action bars.
	 */
	properties[PROP_UI_ACTION_BARS] = g_param_spec_boolean("ui-action-bars", NULL,
		"Action bars at the bottom of the screen in the style of World of Warcraft: buttons for "
		"spells, items, equipment sets, macros and actions on the keys 1 to = (first bar), with "
		"cooldowns, counts and pages (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-action-bar-count:
	 *
	 * How many action bars are in use.
	 */
	properties[PROP_UI_ACTION_BAR_COUNT] = g_param_spec_int("ui-action-bar-count", NULL,
		"How many action bars are in use (1 to 6); the keys of a bar in use work even while it "
		"is not shown (M8)",
		1, 6, 2, RW_FLAGS);

	/**
	 * LfConfig:ui-action-bar-shown:
	 *
	 * Which action bars show.
	 */
	properties[PROP_UI_ACTION_BAR_SHOWN] = g_param_spec_string("ui-action-bar-shown", NULL,
		"The action bars shown on the HUD, a comma-separated list of bar numbers such as "
		"\"1,2\" (bars beyond ui.action-bar-count never show; M8)",
		"1,2", RW_FLAGS);

	/**
	 * LfConfig:ui-action-bar-pages:
	 *
	 * Pages of the first action bar.
	 */
	properties[PROP_UI_ACTION_BAR_PAGES] = g_param_spec_int("ui-action-bar-pages", NULL,
		"Pages of the first action bar (1 to 6), turned with the action-bar-page-next and "
		"action-bar-page-previous keys or Shift and the mouse wheel over a bar (M8)",
		1, 6, 2, RW_FLAGS);

	/**
	 * LfConfig:ui-modern-hud:
	 *
	 * Every modern HUD piece at once.
	 */
	properties[PROP_UI_MODERN_HUD] = g_param_spec_boolean("ui-modern-hud", NULL,
		"The modern HUD preset: shows every HUD piece of M8 (quest tracker, beacon and herald, "
		"action bars, world tooltips, quick loot, target frame, pickup feed, hit numbers, "
		"damage flash, mode wheel, achievement toasts, tutorials) whatever their own options say (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-world-tooltips:
	 *
	 * Names of what the crosshair rests on.
	 */
	properties[PROP_UI_WORLD_TOOLTIPS] = g_param_spec_boolean("ui-world-tooltips", NULL,
		"Show the name of what the crosshair rests on (people, foes, doors, buildings, loot) and "
		"what activating it does, below the crosshair (re-derived from the World Tooltips mod; "
		"M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-quick-loot:
	 *
	 * Loot from a plaque without the loot window.
	 */
	properties[PROP_UI_QUICK_LOOT] = g_param_spec_boolean("ui-quick-loot", NULL,
		"Looking at a treasure pile or a body within reach shows a plaque listing its items: "
		"quick-loot-take (Y) takes the selected one, quick-loot-take-all (P) everything, the mouse "
		"wheel and quick-loot-next / -previous cycle (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-target-frame:
	 *
	 * The foe's name and health.
	 */
	properties[PROP_UI_TARGET_FRAME] = g_param_spec_boolean("ui-target-frame", NULL,
		"A frame at the top of the screen with the name and health of the foe the player looks "
		"at or hit last (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-pickup-feed:
	 *
	 * Items and gold taken, in a corner.
	 */
	properties[PROP_UI_PICKUP_FEED] = g_param_spec_boolean("ui-pickup-feed", NULL,
		"List the items and gold the player takes in a corner of the screen for a few seconds "
		"(M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-hit-numbers:
	 *
	 * Floating damage numbers.
	 */
	properties[PROP_UI_HIT_NUMBERS] = g_param_spec_boolean("ui-hit-numbers", NULL,
		"Damage the player deals floats up from the foe as numbers (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-nameplates:
	 *
	 * Plates over characters' heads.  The nameplates key cycles this.
	 */
	properties[PROP_UI_NAMEPLATES] = g_param_spec_enum("ui-nameplates", NULL,
		"Nameplates over characters' heads: off, enemies (hostile foes), or all "
		"(enemies, allies, town defenders and living people). The nameplates key (V) "
		"cycles off, enemies, all for this session",
		LF_TYPE_NAMEPLATE_MODE, LF_NAMEPLATE_MODE_OFF, RW_FLAGS);

	/**
	 * LfConfig:ui-damage-flash:
	 *
	 * A red flash at the screen's edges when hit.
	 */
	properties[PROP_UI_DAMAGE_FLASH] = g_param_spec_boolean("ui-damage-flash", NULL,
		"The edges of the screen flash red when the player is hurt, stronger for heavier hits "
		"(M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-mode-wheel:
	 *
	 * The interaction mode wheel.
	 */
	properties[PROP_UI_MODE_WHEEL] = g_param_spec_boolean("ui-mode-wheel", NULL,
		"Holding the interaction-wheel key shows a wheel of the steal, grab, info and talk "
		"modes; point at one and let go to choose it (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-hud-text-scale:
	 *
	 * The size of the HUD's text.
	 */
	properties[PROP_UI_HUD_TEXT_SCALE] = g_param_spec_double("ui-hud-text-scale", NULL,
		"Size of the text of the HUD's pieces (messages, quest tracker, tooltips, plaques, feed, "
		"hit numbers), apart from ui.scale (M8)",
		0.5, 3.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:ui-achievement-toasts:
	 *
	 * A toast on the HUD for every achievement earned.
	 */
	properties[PROP_UI_ACHIEVEMENT_TOASTS] = g_param_spec_boolean("ui-achievement-toasts", NULL,
		"Show a toast at the top of the screen with the name and points of every achievement "
		"earned (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-achievement-toast-seconds:
	 *
	 * How long an achievement toast shows.
	 */
	properties[PROP_UI_ACHIEVEMENT_TOAST_SECONDS] = g_param_spec_double("ui-achievement-toast-seconds", NULL,
		"Seconds an achievement toast stays on the screen, its fades included (M8)",
		1.0, 60.0, 5.0, RW_FLAGS);

	/**
	 * LfConfig:ui-main-menu:
	 *
	 * Which menu the front end shows.
	 */
	properties[PROP_UI_MAIN_MENU] = g_param_spec_enum("ui-main-menu", NULL,
		"The menu after the intro: full (Continue, New Game, Load, Options, Mods, Achievements, "
		"Profiles, Tutorials, Gallery, Features, Credits, Quit) or classic (Daggerfall's title "
		"with Load Game, Start New Game, Exit and Options) (M8)",
		LF_TYPE_MAIN_MENU_STYLE, LF_MAIN_MENU_STYLE_FULL, RW_FLAGS);

	/**
	 * LfConfig:ui-tutorials:
	 *
	 * First-use tutorial popups.
	 */
	properties[PROP_UI_TUTORIALS] = g_param_spec_boolean("ui-tutorials", NULL,
		"Show a short tutorial popup the first time the inventory, a dungeon, the spellbook "
		"and other parts of the game are used; each shows once a profile, the Tutorials page "
		"shows them again (M8; in the ui.modern-hud preset)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-loading-screenshots:
	 *
	 * Loading screens show the player's screenshots.
	 */
	properties[PROP_UI_LOADING_SCREENSHOTS] = g_param_spec_boolean("ui-loading-screenshots", NULL,
		"Loading screens show one of the profile's own screenshots (the screenshot action) "
		"behind the loading line (M8)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ui-language:
	 *
	 * The language of the interface and, with a translation pack, of
	 * the game text (M9).
	 */
	properties[PROP_UI_LANGUAGE] = g_param_spec_string("ui-language", NULL,
		"Language code of the interface (\"de\", \"pt_BR\"), or \"auto\" for the environment's; "
		"a language without a translation pack runs in English (M9)",
		"auto", RW_FLAGS);

	/**
	 * LfConfig:ui-translation-pack:
	 *
	 * A Daggerfall Unity translation pack directory (M9).
	 */
	properties[PROP_UI_TRANSLATION_PACK] = g_param_spec_string("ui-translation-pack", NULL,
		"Directory of a Daggerfall Unity translation pack (its Text folder: *.csv string tables, "
		"Books/*-LOC.txt, Quests/*-LOC.txt, NameGen.txt; null: "
		"$XDG_DATA_HOME/librefall/translations/LANGUAGE when present) (M9)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:ui-fallback-font:
	 *
	 * The TTF/OTF font characters the classic fonts lack are drawn with (M9).
	 */
	properties[PROP_UI_FALLBACK_FONT] = g_param_spec_string("ui-fallback-font", NULL,
		"TTF or OTF font for characters the classic FNT fonts lack (null: the pack's "
		"Fonts/FONT000n-SDF face, else, with a pack, an installed free font found through fontconfig) (M9)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:ui-map-window:
	 *
	 * Classic map windows or the one map window with tabs.
	 */
	properties[PROP_UI_MAP_WINDOW] = g_param_spec_enum("ui-map-window", NULL,
		"classic: M opens the automap or town map, M again the travel map, M again closes it "
		"(the wheel zooms, F finds a place); the travel-map action starts unbound; "
		"unified: M opens one map window with world, region, town and dungeon tabs, the tabs "
		"offered by where the player stands (the wheel zooms, F finds a place) (M10)",
		LF_TYPE_MAP_WINDOW_STYLE, LF_MAP_WINDOW_STYLE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:ui-held-map:
	 *
	 * The map key raises a hand-drawn map held in the view.
	 */
	properties[PROP_UI_HELD_MAP] = g_param_spec_boolean("ui-held-map", NULL,
		"The map key (and M with ui.map-window unified) raises a hand-drawn map held in the hands "
		"instead of opening a window; the held-map action raises it always (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-dungeon-map:
	 *
	 * How the map window's dungeon tab draws.
	 */
	properties[PROP_UI_DUNGEON_MAP] = g_param_spec_enum("ui-dungeon-map", NULL,
		"How the map window's dungeon tab draws first: classic (the automap's 3D render), floor "
		"(a 2D plan, one storey at a time) or inked (the 3D map inked by hand on parchment) (M10)",
		LF_TYPE_DUNGEON_MAP_STYLE, LF_DUNGEON_MAP_STYLE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:enhancements-enemy-infighting:
	 *
	 * Enemies of different teams fight each other.
	 */
	properties[PROP_ENHANCEMENTS_ENEMY_INFIGHTING] = g_param_spec_boolean("enhancements-enemy-infighting", NULL,
		"Enemies of different teams fight each other (Daggerfall Unity EnemyInfighting)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-enhanced-combat-ai:
	 *
	 * Enemies strafe, back off and flee.
	 */
	properties[PROP_ENHANCEMENTS_ENHANCED_COMBAT_AI] = g_param_spec_boolean("enhancements-enhanced-combat-ai", NULL,
		"Enemies strafe, back off and flee at low health (Daggerfall Unity EnhancedCombatAI)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-dungeon-ambient-light-scale:
	 *
	 * Scale of the ambient light in dungeons.
	 */
	properties[PROP_ENHANCEMENTS_DUNGEON_AMBIENT_LIGHT_SCALE] = g_param_spec_double(
		"enhancements-dungeon-ambient-light-scale", NULL,
		"Scale of the ambient light inside dungeons (0: only torches and light sources, 1: classic, above: brighter)",
		0.0, 4.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:enhancements-night-ambient-light-scale:
	 *
	 * Scale of the exterior ambient light at night.
	 */
	properties[PROP_ENHANCEMENTS_NIGHT_AMBIENT_LIGHT_SCALE] = g_param_spec_double(
		"enhancements-night-ambient-light-scale", NULL,
		"Scale of the exterior ambient light at night",
		0.0, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:enhancements-player-torch-light-scale:
	 *
	 * Scale of the player's torch.
	 */
	properties[PROP_ENHANCEMENTS_PLAYER_TORCH_LIGHT_SCALE] = g_param_spec_double(
		"enhancements-player-torch-light-scale", NULL,
		"Scale of the light the player carries in dungeons and at night (0: none, 1: classic, above: farther)",
		0.0, 4.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:enhancements-player-torch-from-items:
	 *
	 * The player's torch needs a light source item.
	 */
	properties[PROP_ENHANCEMENTS_PLAYER_TORCH_FROM_ITEMS] = g_param_spec_boolean(
		"enhancements-player-torch-from-items", NULL,
		"The player's light needs an equipped light source item (torch, lantern, candle) "
		"instead of always being on",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-loiter-limit-hours:
	 *
	 * Longest loiter in hours.
	 */
	properties[PROP_ENHANCEMENTS_LOITER_LIMIT_HOURS] = g_param_spec_int(
		"enhancements-loiter-limit-hours", NULL,
		"Longest loiter of the rest window, in hours",
		1, 999, 3, RW_FLAGS);

	/**
	 * LfConfig:enhancements-spell-lighting:
	 *
	 * Spells give light.
	 */
	properties[PROP_ENHANCEMENTS_SPELL_LIGHTING] = g_param_spec_boolean(
		"enhancements-spell-lighting", NULL,
		"Spell missiles, impacts and the casting hand give light (Daggerfall Unity's "
		"EnableSpellLighting)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-guild-quest-list-box:
	 *
	 * Guilds offer a list of quests to choose from.
	 */
	properties[PROP_ENHANCEMENTS_GUILD_QUEST_LIST_BOX] = g_param_spec_boolean(
		"enhancements-guild-quest-list-box", NULL,
		"Guild quest givers list the quests the player qualifies for instead of offering one "
		"at random (Daggerfall Unity GuildQuestListBox)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-advanced-climbing:
	 *
	 * Climb down and sideways, hang from ceilings, rappel.
	 */
	properties[PROP_ENHANCEMENTS_ADVANCED_CLIMBING] = g_param_spec_boolean(
		"enhancements-advanced-climbing", NULL,
		"Climb down and sideways, let go with jump or crouch, hang from ceilings and rappel "
		"(Daggerfall Unity AdvancedClimbing)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-enemy-pathfinding:
	 *
	 * Enemies that lost sight follow walk-grid paths.
	 */
	properties[PROP_ENHANCEMENTS_ENEMY_PATHFINDING] = g_param_spec_boolean(
		"enhancements-enemy-pathfinding", NULL,
		"Enemies that cannot see their target follow paths on the dungeon's walk grid "
		"(librefall's; off: Daggerfall Unity's steering and search only)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-reachable-quest-items:
	 *
	 * Quest items go to a dungeon marker the player can walk to.
	 */
	properties[PROP_ENHANCEMENTS_REACHABLE_QUEST_ITEMS] = g_param_spec_boolean(
		"enhancements-reachable-quest-items", NULL,
		"A quest item placed in a dungeon goes to the first of its markers the player can walk to "
		"from the entrance; a marker behind a door held by magic is passed over "
		"(librefall's; off: the marker Daggerfall picks)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-combat-voices:
	 *
	 * Humanoid enemies shout when they attack and are hit.
	 */
	properties[PROP_ENHANCEMENTS_COMBAT_VOICES] = g_param_spec_boolean(
		"enhancements-combat-voices", NULL,
		"Humanoid enemies shout when they attack and when they are hit (Daggerfall Unity "
		"CombatVoices)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-near-death-warning:
	 *
	 * The view flickers red at low health.
	 */
	properties[PROP_ENHANCEMENTS_NEAR_DEATH_WARNING] = g_param_spec_boolean("enhancements-near-death-warning", NULL,
		"Flicker the view red after damage below 40 % health and throb below 20 % (Daggerfall "
		"Unity NearDeathWarning; M7 parity)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-bow-left-hand-with-switching:
	 *
	 * Bows go in the left hand.
	 */
	properties[PROP_ENHANCEMENTS_BOW_LEFT_HAND_WITH_SWITCHING] = g_param_spec_boolean(
		"enhancements-bow-left-hand-with-switching", NULL,
		"A bow is equipped in the left hand only, leaving the right hand's weapon, and the "
		"switch-hand key swaps between them (Daggerfall Unity BowLeftHandWithSwitching; M7)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-smaller-dungeons:
	 *
	 * Dungeons of one block and its border.
	 */
	properties[PROP_ENHANCEMENTS_SMALLER_DUNGEONS] = g_param_spec_boolean(
		"enhancements-smaller-dungeons", NULL,
		"Dungeons other than the main story's are cut down to one interior block and four "
		"border blocks of their own layout; a quest keeps the layout it started with (Daggerfall "
		"Unity SmallerDungeons)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-alternate-random-enemy-selection:
	 *
	 * Random dungeon enemies chosen one by one.
	 */
	properties[PROP_ENHANCEMENTS_ALTERNATE_RANDOM_ENEMY_SELECTION] = g_param_spec_boolean(
		"enhancements-alternate-random-enemy-selection", NULL,
		"Each random enemy marker picks its own enemy from the dungeon type's list around the "
		"player's level, instead of classic's per-dungeon table that gives every marker of a "
		"slot the same enemy (Daggerfall Unity AlternateRandomEnemySelection)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour:
	 *
	 * Parkour and climbing (M10), off by default.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR] = g_param_spec_boolean(
		"enhancements-parkour", NULL,
		"Parkour and climbing: mantle, clamber and vault, hang and shimmy, free-climb sheer walls "
		"on the grip, climb down off roofs and leap, all scaled by the Climbing and Jumping "
		"skills (Daggerfall Online Parkour-Arc); the parts below need this on",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-mantle:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_MANTLE] = g_param_spec_boolean(
		"enhancements-parkour-mantle", NULL,
		"Parkour: Jump at a lip in reach climbs onto it, or over a top too thin to stand on",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-vault:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_VAULT] = g_param_spec_boolean(
		"enhancements-parkour-vault", NULL,
		"Parkour: Jump while moving forward at a low obstacle vaults over it",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-hang:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_HANG] = g_param_spec_boolean(
		"enhancements-parkour-hang", NULL,
		"Parkour: Jump held in the air catches a lip and hangs from it; strafe shimmies along it "
		"and round corners, Forward climbs up, Crouch lets go",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-free-climb:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_FREE_CLIMB] = g_param_spec_boolean(
		"enhancements-parkour-free-climb", NULL,
		"Parkour: Forward held against a sheer wall free-climbs it on the grip (the grip and "
		"Fatigue drain) in place of the classic climb",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-climb-down:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_CLIMB_DOWN] = g_param_spec_boolean(
		"enhancements-parkour-climb-down", NULL,
		"Parkour: crouched off an edge (backwards off a roof) lowers into a hang under it",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-leaps:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_LEAPS] = g_param_spec_boolean(
		"enhancements-parkour-leaps", NULL,
		"Parkour: Jump from a hang leaps up, sideways or back off the wall, and a running Jump at "
		"an edge is a long leap, scaled by the Jumping skill",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-hands:
	 *
	 * Parkour.
	 */
	properties[PROP_ENHANCEMENTS_PARKOUR_HANDS] = g_param_spec_boolean(
		"enhancements-parkour-hands", NULL,
		"Parkour: first-person hands on the ledge while climbing, in place of the weapon",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:magic-spells-path:
	 *
	 * SPELLS.STD to read the standard spells from.
	 */
	properties[PROP_MAGIC_SPELLS_PATH] = g_param_spec_string("magic-spells-path", NULL,
		"SPELLS.STD to read the standard spells from (null: ARENA2/SPELLS.STD, then the "
		"DAGGER directory above it; not found: a message and no standard spells)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:quests-source:
	 *
	 * Where quests are loaded from.
	 */
	properties[PROP_QUESTS_SOURCE] = g_param_spec_string("quests-source", NULL,
		"Where quests come from: qbn (the QBN/QRC files of ARENA2), dfu (Daggerfall Unity "
		"quest text from quests.dfu-path) or qbn+dfu-override (QBN, but a quest that also "
		"exists as text uses the text)",
		"qbn", RW_FLAGS);

	/**
	 * LfConfig:quests-dfu-path:
	 *
	 * A Daggerfall Unity install for quest text.
	 */
	properties[PROP_QUESTS_DFU_PATH] = g_param_spec_string("quests-dfu-path", NULL,
		"A Daggerfall Unity install, its StreamingAssets or its Quests directory (Tables "
		"beside it); an explicitly set path without them is an error",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:quests-disabled:
	 *
	 * Quest names that are never started.
	 */
	properties[PROP_QUESTS_DISABLED] = g_param_spec_boxed("quests-disabled", NULL,
		"Quest names that are never started (e.g. _BRISIEN)", G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:quests-can-drop-items:
	 *
	 * Quest items may be dropped.
	 */
	properties[PROP_QUESTS_CAN_DROP_ITEMS] = g_param_spec_boolean("quests-can-drop-items", NULL,
		"Quest items may be dropped like other items (Daggerfall Unity CanDropQuestItems)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:quests-rumor-weight:
	 *
	 * Chance in percent that "any news" tells a quest rumour.
	 */
	properties[PROP_QUESTS_RUMOR_WEIGHT] = g_param_spec_int("quests-rumor-weight", NULL,
		"Chance in percent that \"any news?\" answers with a rumour of a running quest "
		"rather than a general one (Daggerfall Unity QuestRumorWeight)",
		1, 100, 50, RW_FLAGS);

	/**
	 * LfConfig:quests-after-ending:
	 *
	 * What follows an ending of the main quest.
	 */
	properties[PROP_QUESTS_AFTER_ENDING] = g_param_spec_enum("quests-after-ending", NULL,
		"What follows the main quest's ending cinematic: continue (play on, as Daggerfall "
		"Unity), credits (the credits, then play on) or title (back to the title menu)",
		LF_TYPE_AFTER_ENDING, LF_AFTER_ENDING_CONTINUE, RW_FLAGS);

	/**
	 * LfConfig:quests-guidance:
	 *
	 * How much the quest guidance shows.
	 */
	properties[PROP_QUESTS_GUIDANCE] = g_param_spec_enum("quests-guidance", NULL,
		"How much the quest guidance shows: journal (classic: the journal's words only), town "
		"(the town or dungeon of a target is marked and pointed at) or exact (the door, the "
		"room and the person, through doors and dungeon levels); a character may choose its own "
		"in the quest log (M8)",
		LF_TYPE_QUEST_GUIDANCE_TIER, LF_QUEST_GUIDANCE_TIER_JOURNAL, RW_FLAGS);

	/**
	 * LfConfig:quests-auto-track:
	 *
	 * Track quests as they start.
	 */
	properties[PROP_QUESTS_AUTO_TRACK] = g_param_spec_boolean("quests-auto-track", NULL,
		"Track every quest as it enters the quest log, while there is room (M8)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:quests-max-tracked:
	 *
	 * How many quests may be tracked.
	 */
	properties[PROP_QUESTS_MAX_TRACKED] = g_param_spec_int("quests-max-tracked", NULL,
		"How many quests may be tracked at once (M8)",
		1, 25, 5, RW_FLAGS);

	/**
	 * LfConfig:quests-prompts-ask-again:
	 *
	 * Dismissed quest questions come back.
	 */
	properties[PROP_QUESTS_PROMPTS_ASK_AGAIN] = g_param_spec_boolean("quests-prompts-ask-again", NULL,
		"A quest's yes or no question closed without an answer (Escape) is asked again a few "
		"seconds later, so the quest never waits for an answer it cannot get (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:macros-frame-budget-ms:
	 *
	 * Time per frame for macros and script tasks.
	 */
	properties[PROP_MACROS_FRAME_BUDGET_MS] = g_param_spec_double("macros-frame-budget-ms", NULL,
		"Milliseconds of every frame that macros and script tasks (lf.spawn) may use; a loop "
		"that needs more continues on the next frame (M8)",
		0.1, 50.0, 2.0, RW_FLAGS);

	/**
	 * LfConfig:macros-instruction-budget:
	 *
	 * Lua instructions per frame for macros and script tasks.
	 */
	properties[PROP_MACROS_INSTRUCTION_BUDGET] = g_param_spec_int("macros-instruction-budget", NULL,
		"Lua instructions every frame that macros and script tasks may run, counted in slices of "
		"1000 (M8)",
		1000, 100000000, 200000, RW_FLAGS);

	/**
	 * LfConfig:macros-watchdog-ms:
	 *
	 * How long one step of a script task may hold a frame.
	 */
	properties[PROP_MACROS_WATCHDOG_MS] = g_param_spec_double("macros-watchdog-ms", NULL,
		"Milliseconds past the frame budget after which a script task that cannot be paused "
		"(Python, Gjs and C step functions; Lua inside a C call) is stopped with an error (M8)",
		1.0, 10000.0, 250.0, RW_FLAGS);

	/**
	 * LfConfig:achievements-enabled:
	 *
	 * Whether achievements count.
	 */
	properties[PROP_ACHIEVEMENTS_ENABLED] = g_param_spec_boolean("achievements-enabled", NULL,
		"Count achievements (quests, guilds, exploration, combat, the story, the endings) for the "
		"character and the account; the achievements window lists them either way (M8)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:colour-preset:
	 *
	 * The colour and brightness preset of the 3D view.
	 */
	properties[PROP_COLOUR_PRESET] = g_param_spec_enum("colour-preset", NULL,
		"The look of the 3D view: classic (the base game's colours and darkness), bright "
		"(brighter, with light in dungeons and at night: no torch needed), soft (calmer and "
		"warmer) or vivid (stronger colours); the other colour options adjust it (M8)",
		LF_TYPE_COLOUR_PRESET, LF_COLOUR_PRESET_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:colour-exposure:
	 *
	 * Exposure added to the preset's, in stops.
	 */
	properties[PROP_COLOUR_EXPOSURE] = g_param_spec_double("colour-exposure", NULL,
		"Brightness of the 3D view in stops, added to the preset's (one stop doubles; 0 keeps "
		"the preset's) (M8)",
		-2.0, 2.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:colour-saturation:
	 *
	 * Saturation multiplying the preset's.
	 */
	properties[PROP_COLOUR_SATURATION] = g_param_spec_double("colour-saturation", NULL,
		"Colour strength of the 3D view, times the preset's (0 grey, 1 keeps the preset's) (M8)",
		0.0, 2.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:colour-warmth:
	 *
	 * Warmth added to the preset's.
	 */
	properties[PROP_COLOUR_WARMTH] = g_param_spec_double("colour-warmth", NULL,
		"Warmth of the 3D view, added to the preset's (-1 cool .. 1 warm; 0 keeps the preset's) (M8)",
		-1.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:colour-gamma:
	 *
	 * Gamma multiplying the preset's.
	 */
	properties[PROP_COLOUR_GAMMA] = g_param_spec_double("colour-gamma", NULL,
		"Gamma of the 3D view, times the preset's (above 1 brightens the midtones and keeps "
		"black and white; 1 keeps the preset's) (M8)",
		0.5, 2.5, 1.0, RW_FLAGS);

	/**
	 * LfConfig:colour-contrast:
	 *
	 * Contrast multiplying the preset's.
	 */
	properties[PROP_COLOUR_CONTRAST] = g_param_spec_double("colour-contrast", NULL,
		"Contrast of the 3D view, times the preset's (1 keeps the preset's) (M8)",
		0.5, 1.5, 1.0, RW_FLAGS);

	/**
	 * LfConfig:colour-dungeon-ambient-floor:
	 *
	 * The least ambient light in dungeons.
	 */
	properties[PROP_COLOUR_DUNGEON_AMBIENT_FLOOR] = g_param_spec_double("colour-dungeon-ambient-floor", NULL,
		"The least ambient light in dungeons, 0 .. 1 of white (0: classic darkness; about 0.35 "
		"needs no torch); the higher of this and the preset's applies (M8)",
		0.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:colour-night-ambient-floor:
	 *
	 * The least ambient light outside at night.
	 */
	properties[PROP_COLOUR_NIGHT_AMBIENT_FLOOR] = g_param_spec_double("colour-night-ambient-floor", NULL,
		"The least ambient light outside at night, 0 .. 1 of white (0: classic nights); the "
		"higher of this and the preset's applies (M8)",
		0.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:explore-way-out-compass:
	 *
	 * A compass mark towards the nearest dungeon exit.
	 */
	properties[PROP_EXPLORE_WAY_OUT_COMPASS] = g_param_spec_boolean("explore-way-out-compass", NULL,
		"In dungeons, a green mark on the compass towards the nearest exit along the walk "
		"grid's path (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:explore-sense-pulse:
	 *
	 * Whether the dungeon sense pulse action works.
	 */
	properties[PROP_EXPLORE_SENSE_PULSE] = g_param_spec_boolean("explore-sense-pulse", NULL,
		"The sense-pulse action briefly shows the doors, mechanisms and items near the player "
		"through walls, in dungeons and interiors (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:explore-sense-radius:
	 *
	 * How far the sense pulse reaches.
	 */
	properties[PROP_EXPLORE_SENSE_RADIUS] = g_param_spec_double("explore-sense-radius", NULL,
		"Metres the sense pulse reaches (M8)",
		2.0, 100.0, 25.0, RW_FLAGS);

	/**
	 * LfConfig:explore-sense-seconds:
	 *
	 * How long the pulse shows what it found.
	 */
	properties[PROP_EXPLORE_SENSE_SECONDS] = g_param_spec_double("explore-sense-seconds", NULL,
		"Seconds the sense pulse shows what it found (M8)",
		0.5, 60.0, 6.0, RW_FLAGS);

	/**
	 * LfConfig:explore-sense-cooldown:
	 *
	 * Seconds between two pulses.
	 */
	properties[PROP_EXPLORE_SENSE_COOLDOWN] = g_param_spec_double("explore-sense-cooldown", NULL,
		"Seconds of game time before the sense pulse can be used again (M8)",
		0.0, 3600.0, 30.0, RW_FLAGS);

	/**
	 * LfConfig:explore-lever-echo:
	 *
	 * Show what a lever moved.
	 */
	properties[PROP_EXPLORE_LEVER_ECHO] = g_param_spec_boolean("explore-lever-echo", NULL,
		"When a lever or switch is used, mark what it moved (through walls) and say where (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:explore-lever-echo-seconds:
	 *
	 * How long the echo marks show.
	 */
	properties[PROP_EXPLORE_LEVER_ECHO_SECONDS] = g_param_spec_double("explore-lever-echo-seconds", NULL,
		"Seconds the lever echo marks what moved (M8)",
		0.5, 60.0, 5.0, RW_FLAGS);

	/**
	 * LfConfig:steeds-enabled:
	 *
	 * Owned horses and wagons in the world (M10, U10.3).
	 */
	properties[PROP_STEEDS_ENABLED] = g_param_spec_boolean("steeds-enabled", NULL,
		"Your horse and wagon walk the world: they follow you or wait where you leave them, need "
		"care (stamina, hunger, bond), come in coats and three wagon sizes (the large one a "
		"caravan to step into), wear with distance, and are bought, fed, stabled and mended at the "
		"towns' stables and wagon yards (M10)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:steeds-follow:
	 *
	 * Dismounted steeds follow the player.
	 */
	properties[PROP_STEEDS_FOLLOW] = g_param_spec_boolean("steeds-follow", NULL,
		"When you dismount your steeds follow you (false: they wait where you got off until "
		"called) (M10)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:steeds-follow-distance:
	 *
	 * How far behind a following steed walks.
	 */
	properties[PROP_STEEDS_FOLLOW_DISTANCE] = g_param_spec_double("steeds-follow-distance", NULL,
		"Metres behind you a following horse keeps (the wagon a little more) (M10)",
		1.5, 20.0, 3.5, RW_FLAGS);

	/**
	 * LfConfig:steeds-care:
	 *
	 * Horses have needs.
	 */
	properties[PROP_STEEDS_CARE] = g_param_spec_boolean("steeds-care", NULL,
		"Horses tire, hunger and bond with you on game time, and a tired, hungry or neglected "
		"horse is slower (false: they never change) (M10)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:steeds-yards:
	 *
	 * Merchant yards in towns.
	 */
	properties[PROP_STEEDS_YARDS] = g_param_spec_boolean("steeds-yards", NULL,
		"A stable and a wagon yard beside every town's tavern, placed through the world data "
		"(needs mods.world-data) (M10)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-tiers:
	 *
	 * Gear tiers on generated loot.
	 */
	properties[PROP_LOOT_TIERS] = g_param_spec_boolean("loot-tiers", NULL,
		"Gear tiers in World of Warcraft's colours on the loot of piles and bodies: item levels, "
		"affixes, legendaries, sockets, sets, the loot codex and the item services (M11; "
		"false: Daggerfall's loot)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:loot-drought-protection:
	 *
	 * Bad-luck protection for tier rolls.
	 */
	properties[PROP_LOOT_DROUGHT_PROTECTION] = g_param_spec_boolean("loot-drought-protection", NULL,
		"After a run of poor and common drops the odds of better tiers rise until one drops (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-unidentified:
	 *
	 * Rare and better pieces drop unidentified.
	 */
	properties[PROP_LOOT_UNIDENTIFIED] = g_param_spec_boolean("loot-unidentified", NULL,
		"Rare, epic and legendary pieces drop unidentified until scried (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-curses:
	 *
	 * Cursed finds.
	 */
	properties[PROP_LOOT_CURSES] = g_param_spec_boolean("loot-curses", NULL,
		"Some uncommon, rare and epic finds are cursed until a temple lifts it (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-creature-themes:
	 *
	 * Creature-themed loot.
	 */
	properties[PROP_LOOT_CREATURE_THEMES] = g_param_spec_boolean("loot-creature-themes", NULL,
		"Foes drop from their kind's own table (undead, orcs, daedra, people; beasts carry no "
		"gear) and their signature legendaries (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-beams:
	 *
	 * Beams of light over dropped loot.
	 */
	properties[PROP_LOOT_BEAMS] = g_param_spec_boolean("loot-beams", NULL,
		"A beam of light in the best tier's colour over piles and bodies holding uncommon or "
		"better gear (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:loot-banners:
	 *
	 * The pickup banner.
	 */
	properties[PROP_LOOT_BANNERS] = g_param_spec_boolean("loot-banners", NULL,
		"A banner in the tier's colour when a rare or better piece is picked up (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:foes-elites:
	 *
	 * Elite foes.
	 */
	properties[PROP_FOES_ELITES] = g_param_spec_boolean("foes-elites", NULL,
		"Now and then a freshly spawned foe is an elite: stronger, named \"Name the Epithet\", "
		"glowing, with better loot (M11; false: Daggerfall's foes)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-champions:
	 *
	 * Champion foes.
	 */
	properties[PROP_FOES_CHAMPIONS] = g_param_spec_boolean("foes-champions", NULL,
		"Rarely a freshly spawned foe is a champion with powers (swift, shielding, fire aura, "
		"summoner, teleporter), named, glowing, with the best loot (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-elite-chance:
	 *
	 * Per mille of eligible spawns that are elites.
	 */
	properties[PROP_FOES_ELITE_CHANCE] = g_param_spec_int("foes-elite-chance", NULL,
		"Per mille of eligible foes that spawn as elites (M11)",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfConfig:foes-champion-chance:
	 *
	 * Per mille of eligible spawns that are champions.
	 */
	properties[PROP_FOES_CHAMPION_CHANCE] = g_param_spec_int("foes-champion-chance", NULL,
		"Per mille of eligible foes that spawn as champions, drawn before the elite chance (M11)",
		0, 1000, 15, RW_FLAGS);

	/**
	 * LfConfig:foes-min-level:
	 *
	 * The lowest level a special foe has.
	 */
	properties[PROP_FOES_MIN_LEVEL] = g_param_spec_int("foes-min-level", NULL,
		"Foes below this level are never elites or champions (M11)",
		1, 100, 3, RW_FLAGS);

	/**
	 * LfConfig:foes-elite-health:
	 *
	 * An elite's health multiplier.
	 */
	properties[PROP_FOES_ELITE_HEALTH] = g_param_spec_double("foes-elite-health", NULL,
		"An elite's health is its rolled health times this (M11)",
		1.0, 20.0, 3.0, RW_FLAGS);

	/**
	 * LfConfig:foes-elite-damage:
	 *
	 * An elite's damage multiplier.
	 */
	properties[PROP_FOES_ELITE_DAMAGE] = g_param_spec_double("foes-elite-damage", NULL,
		"An elite's blows do this many times their damage (M11)",
		1.0, 10.0, 1.5, RW_FLAGS);

	/**
	 * LfConfig:foes-champion-health:
	 *
	 * A champion's health multiplier.
	 */
	properties[PROP_FOES_CHAMPION_HEALTH] = g_param_spec_double("foes-champion-health", NULL,
		"A champion's health is its rolled health times this (M11)",
		1.0, 20.0, 4.0, RW_FLAGS);

	/**
	 * LfConfig:foes-champion-damage:
	 *
	 * A champion's damage multiplier.
	 */
	properties[PROP_FOES_CHAMPION_DAMAGE] = g_param_spec_double("foes-champion-damage", NULL,
		"A champion's blows do this many times their damage (M11)",
		1.0, 10.0, 1.75, RW_FLAGS);

	/**
	 * LfConfig:foes-glow:
	 *
	 * Special foes glow.
	 */
	properties[PROP_FOES_GLOW] = g_param_spec_boolean("foes-glow", NULL,
		"Elites glow gold and champions in their first power's colour, drawn a little larger (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:foes-plain-loot-cap:
	 *
	 * The best tier a plain foe drops.
	 */
	properties[PROP_FOES_PLAIN_LOOT_CAP] = g_param_spec_enum("foes-plain-loot-cap", NULL,
		"With gear tiers, the best tier an ordinary foe's body holds (none: no cap); elites, "
		"champions and bosses are not capped (M11)",
		LF_TYPE_ITEM_TIER, LF_ITEM_TIER_NONE, RW_FLAGS);

	/**
	 * LfConfig:foes-meaner-monsters:
	 *
	 * Meaner Monsters' stat table.
	 */
	properties[PROP_FOES_MEANER_MONSTERS] = g_param_spec_boolean("foes-meaner-monsters", NULL,
		"Meaner Monsters (Ralzar, MIT): many monsters spawn with harder levels, health, armour and "
		"blows, rats, bats and zombies weaker; the werewolf, wereboar and dragonling larger (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-meaner-sizes:
	 *
	 * Meaner Monsters' larger sprites.
	 */
	properties[PROP_FOES_MEANER_SIZES] = g_param_spec_boolean("foes-meaner-sizes", NULL,
		"With Meaner Monsters, the werewolf and the wereboar stand a fifth larger and the dragonling "
		"two and a half times (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:foes-revenants:
	 *
	 * Revenants and feuds.
	 */
	properties[PROP_FOES_REVENANTS] = g_param_spec_boolean("foes-revenants", NULL,
		"Revenants: a foe that kills the player, or escapes at low health, is remembered by the character "
		"(across deaths and reloads) and returns later stronger, promoted, renamed and taunting, in other "
		"dungeons and wilderness encounters; beaten, it yields: kill it for a trophy or spare it (M12; "
		"false: Daggerfall's foes)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-return-chance:
	 *
	 * Per mille of fresh spawns a due revenant joins.
	 */
	properties[PROP_FOES_REVENANT_RETURN_CHANCE] = g_param_spec_int("foes-revenant-return-chance", NULL,
		"Per mille of fresh hostile spawns (a dungeon's foes, a wilderness encounter) that a due revenant "
		"joins; in its own lair it always stands (M12)",
		0, 1000, 250, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-flee-chance:
	 *
	 * Per mille of eligible foes that flee at low health.
	 */
	properties[PROP_FOES_REVENANT_FLEE_CHANCE] = g_param_spec_int("foes-revenant-flee-chance", NULL,
		"Per mille of eligible foes that break and run when the player's blows bring them under a fifth "
		"of their health (a revenant three times as often); one that gets away becomes a revenant (M12)",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-lairs:
	 *
	 * Revenants claim lairs.
	 */
	properties[PROP_FOES_REVENANT_LAIRS] = g_param_spec_boolean("foes-revenant-lairs", NULL,
		"A revenant of the second grade and up claims a dungeon near where it was made as its lair, "
		"marked on the travel map; beating it there ends the feud (M12)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-bands:
	 *
	 * Revenants gather followers.
	 */
	properties[PROP_FOES_REVENANT_BANDS] = g_param_spec_boolean("foes-revenant-bands", NULL,
		"A returning revenant brings a band of its own kind, one follower a grade past the first, "
		"three at most (M12)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:progression-softcap:
	 *
	 * Skills past 100.
	 */
	properties[PROP_PROGRESSION_SOFTCAP] = g_param_spec_boolean("progression-softcap", NULL,
		"Career skills keep rising past 100 up to 200, each point much slower to earn and worth a "
		"quarter of one below 100, with milestones at 125, 150, 175 and 200; the 95 lock is lifted "
		"(M11; false: Daggerfall's 100)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:progression-master-perks:
	 *
	 * A perk for every mastered skill.
	 */
	properties[PROP_PROGRESSION_MASTER_PERKS] = g_param_spec_boolean("progression-master-perks", NULL,
		"A skill at 100 grants its master perk: harder blows with its weapons, surer hits, dodges, "
		"locks and prices, faster running and swimming, softer falls, cheaper spells of its school "
		"(M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:progression-leveling:
	 *
	 * New characters' leveling.
	 */
	properties[PROP_PROGRESSION_LEVELING] = g_param_spec_enum("progression-leveling", NULL,
		"How new characters level: classic (Daggerfall's level-up skill sum) or remastered (a level "
		"every 10 skill points, attribute bonuses from the skills used, 12 points to spend); the "
		"character keeps the mode it was created with (M11)",
		LF_TYPE_LEVELING_MODE, LF_LEVELING_MODE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:progression-leveling-choice:
	 *
	 * Choose the leveling at character creation.
	 */
	properties[PROP_PROGRESSION_LEVELING_CHOICE] = g_param_spec_boolean("progression-leveling-choice", NULL,
		"Character creation shows the path page, where the leveling mode is chosen (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:progression-specialisations:
	 *
	 * Arcane specialisations.
	 */
	properties[PROP_PROGRESSION_SPECIALISATIONS] = g_param_spec_boolean("progression-specialisations", NULL,
		"A character may specialise in one school of magic (on the path page or later): its spells "
		"cost less and work stronger, with a perk tree that grows with the school's skill (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:progression-signature-spells:
	 *
	 * A signature spell that grows with use.
	 */
	properties[PROP_PROGRESSION_SIGNATURE_SPELLS] = g_param_spec_boolean("progression-signature-spells", NULL,
		"One spell of the spellbook may be the character's signature: it grows a level with use (to "
		"5), costing less and working stronger, and carries an extra effect from level 4 (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:death-mode:
	 *
	 * What a death leads to.
	 */
	properties[PROP_DEATH_MODE] = g_param_spec_enum("death-mode", NULL,
		"classic: the death screen, then the title or the load window; respawn: back at the last "
		"temple, town or dungeon entrance with the death.* penalties (M11); spirit: WoW style, "
		"release your spirit, run back as a ghost from the closest spirit healer (resurrection "
		"stone in dungeons) and resurrect at your corpse or at the healer with a sickness (M21)",
		LF_TYPE_DEATH_MODE, LF_DEATH_MODE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:death-gold-loss:
	 *
	 * A respawn's gold loss.
	 */
	properties[PROP_DEATH_GOLD_LOSS] = g_param_spec_int("death-gold-loss", NULL,
		"With death.mode respawn, the percent of the gold carried a death costs (M11)",
		0, 100, 10, RW_FLAGS);

	/**
	 * LfConfig:death-durability-loss:
	 *
	 * A respawn's durability loss.
	 */
	properties[PROP_DEATH_DURABILITY_LOSS] = g_param_spec_int("death-durability-loss", NULL,
		"With death.mode respawn, the percent of its maximum condition every worn piece loses (M11)",
		0, 100, 10, RW_FLAGS);

	/**
	 * LfConfig:death-debuff-seconds:
	 *
	 * A respawn's penalty length.
	 */
	properties[PROP_DEATH_DEBUFF_SECONDS] = g_param_spec_int("death-debuff-seconds", NULL,
		"With death.mode respawn, the seconds the attribute penalty lasts after a respawn, 0 for none (M11)",
		0, 86400, 300, RW_FLAGS);

	/**
	 * LfConfig:death-debuff-attributes:
	 *
	 * A respawn's attribute penalty.
	 */
	properties[PROP_DEATH_DEBUFF_ATTRIBUTES] = g_param_spec_int("death-debuff-attributes", NULL,
		"With death.mode respawn, the points every attribute loses while the penalty lasts (M11)",
		0, 50, 10, RW_FLAGS);

	/**
	 * LfConfig:death-respawn-health:
	 *
	 * A respawn's health.
	 */
	properties[PROP_DEATH_RESPAWN_HEALTH] = g_param_spec_int("death-respawn-health", NULL,
		"With death.mode respawn, the percent of the maximum health the player comes back with (M11)",
		1, 100, 50, RW_FLAGS);

	/**
	 * LfConfig:death-spirit-corpse-radius:
	 *
	 * How near a ghost must come to its corpse to resurrect there.
	 */
	properties[PROP_DEATH_SPIRIT_CORPSE_RADIUS] = g_param_spec_int("death-spirit-corpse-radius", NULL,
		"With death.mode spirit, the metres within which a ghost resurrects at its corpse (M21)",
		2, 500, 30, RW_FLAGS);

	/**
	 * LfConfig:death-spirit-offer-seconds:
	 *
	 * How long an offered resurrection waits.
	 */
	properties[PROP_DEATH_SPIRIT_OFFER_SECONDS] = g_param_spec_int("death-spirit-offer-seconds", NULL,
		"With death.mode spirit, the seconds an offered resurrection (a spell, a script, a mod) "
		"can be accepted, 0 for no limit (M21)",
		0, 3600, 60, RW_FLAGS);

	/**
	 * LfConfig:arrows-recovery:
	 *
	 * Recoverable arrows.
	 */
	properties[PROP_ARROWS_RECOVERY] = g_param_spec_boolean("arrows-recovery", NULL,
		"Arrows are recovered by chance: from a foe's body by arrows.hit-recovery, stuck in the world by arrows.miss-recovery (classic: every hit lands in the body, every miss is lost) (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:arrows-hit-recovery:
	 *
	 * The recovery chance of a hit.
	 */
	properties[PROP_ARROWS_HIT_RECOVERY] = g_param_spec_int("arrows-hit-recovery", NULL,
		"With arrows.recovery, the percent of arrows that hit a foe and stay whole in its body (M11)",
		0, 100, 50, RW_FLAGS);

	/**
	 * LfConfig:arrows-miss-recovery:
	 *
	 * The recovery chance of a miss.
	 */
	properties[PROP_ARROWS_MISS_RECOVERY] = g_param_spec_int("arrows-miss-recovery", NULL,
		"With arrows.recovery, the percent of arrows that miss and stick in the world to be picked up (M11)",
		0, 100, 75, RW_FLAGS);

	/**
	 * LfConfig:arrows-fletching:
	 *
	 * Fletching.
	 */
	properties[PROP_ARROWS_FLETCHING] = g_param_spec_boolean("arrows-fletching", NULL,
		"The fletch-arrows action makes arrows of a staff or a torch carried, a feather adding a few (M11); with professions.enabled it cuts the wood into the materials bag instead, and the fletching profession makes the arrows",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-readied-hands:
	 *
	 * Readied spellcasting hands.
	 */
	properties[PROP_COMBAT_READIED_HANDS] = g_param_spec_boolean("combat-readied-hands", NULL,
		"The casting hands are held up while a spell is ready to cast, and the weapon lowered (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-both-hands:
	 *
	 * Both hands drawn when dual wielding.
	 */
	properties[PROP_COMBAT_BOTH_HANDS] = g_param_spec_boolean("combat-both-hands", NULL,
		"With controls.handedness dual-wield and a weapon in each hand, the off-hand weapon is drawn too (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-hit-flash:
	 *
	 * Hit flash.
	 */
	properties[PROP_COMBAT_HIT_FLASH] = g_param_spec_boolean("combat-hit-flash", NULL,
		"A struck foe flashes red for a moment (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-impact-sprays:
	 *
	 * Impact sprays.
	 */
	properties[PROP_COMBAT_IMPACT_SPRAYS] = g_param_spec_boolean("combat-impact-sprays", NULL,
		"A hit throws a spray of the foe's blood, bone dust or sparks (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-telegraphs:
	 *
	 * M12 (U12.2): enemies wind up their melee blows with a tell.
	 */
	properties[PROP_COMBAT_TELEGRAPHS] = g_param_spec_boolean("combat-telegraphs", NULL,
		"Enemies wind up every melee blow with a glow and a sound before it lands, so it can be dodged by backing away or stepping aside (M12)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-poise:
	 *
	 * M12 (U12.2): hits wear down poise; at zero the one hit staggers.
	 */
	properties[PROP_COMBAT_POISE] = g_param_spec_boolean("combat-poise", NULL,
		"Hits wear down poise, heavy weapons more; at zero an enemy (or the player) staggers briefly and takes more damage (M12)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-techniques:
	 *
	 * M12 (U12.2): charged swings become weapon techniques.
	 */
	properties[PROP_COMBAT_TECHNIQUES] = g_param_spec_boolean("combat-techniques", NULL,
		"Holding attack charges a weapon technique: a power attack, a blade's lunge (thrust), an axe's sweep (side swing), a blunt weapon's stun bash (chop); each costs fatigue (M12)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:wallet-enabled:
	 *
	 * The wallet.
	 */
	properties[PROP_WALLET_ENABLED] = g_param_spec_boolean("wallet-enabled", NULL,
		"The purse holds at most wallet.capacity gold; more goes to the region's bank or onto the ground (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:wallet-capacity:
	 *
	 * The wallet's capacity.
	 */
	properties[PROP_WALLET_CAPACITY] = g_param_spec_int("wallet-capacity", NULL,
		"With wallet.enabled, the gold the purse holds (M11)",
		100, 10000000, 5000, RW_FLAGS);

	/**
	 * LfConfig:wallet-gold-per-kilogram:
	 *
	 * The weight of gold.
	 */
	properties[PROP_WALLET_GOLD_PER_KILOGRAM] = g_param_spec_int("wallet-gold-per-kilogram", NULL,
		"Gold pieces per kilogram of carried weight (classic 400) (M11)",
		1, 100000, 400, RW_FLAGS);

	/**
	 * LfConfig:wallet-overflow-to-bank:
	 *
	 * Where the wallet's overflow goes.
	 */
	properties[PROP_WALLET_OVERFLOW_TO_BANK] = g_param_spec_boolean("wallet-overflow-to-bank", NULL,
		"With wallet.enabled, gold above the capacity is deposited in the region's bank (false: dropped at the feet) (M11)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:supply-quick-heal:
	 *
	 * The healing supply.
	 */
	properties[PROP_SUPPLY_QUICK_HEAL] = g_param_spec_boolean("supply-quick-heal", NULL,
		"Bandages heal and healing potions are drunk with the quick-heal action and from the action bars, under a shared cooldown (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:supply-cooldown:
	 *
	 * The healing supply's cooldown.
	 */
	properties[PROP_SUPPLY_COOLDOWN] = g_param_spec_int("supply-cooldown", NULL,
		"With supply.quick-heal, the seconds between two bandages or healing potions (M11)",
		0, 600, 20, RW_FLAGS);

	/**
	 * LfConfig:supply-bandage-heal:
	 *
	 * A bandage's healing.
	 */
	properties[PROP_SUPPLY_BANDAGE_HEAL] = g_param_spec_int("supply-bandage-heal", NULL,
		"With supply.quick-heal, the percent of the maximum health a bandage restores, plus a tenth of the Medical skill (M11)",
		1, 100, 15, RW_FLAGS);

	/**
	 * LfConfig:supply-repair-kits:
	 *
	 * Repair kits.
	 */
	properties[PROP_SUPPLY_REPAIR_KITS] = g_param_spec_boolean("supply-repair-kits", NULL,
		"A flask of oil used from the inventory or an action bar mends the most worn equipped piece (M11)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:supply-repair-amount:
	 *
	 * A repair kit's amount.
	 */
	properties[PROP_SUPPLY_REPAIR_AMOUNT] = g_param_spec_int("supply-repair-amount", NULL,
		"With supply.repair-kits, the percent of a piece's maximum condition one kit restores (M11)",
		1, 100, 25, RW_FLAGS);

	/**
	 * LfConfig:ai-navigation:
	 *
	 * The navigator of dungeons and interiors (M12).
	 */
	properties[PROP_AI_NAVIGATION] = g_param_spec_enum("ai-navigation", NULL,
		"How enemies, the agent and the quest guidance find their way in dungeons and "
		"interiors: grid (the walk grid of floor samples, librefall's since M7) or navmesh "
		"(the space voxel-baked into a navigation mesh for the enemies' capsule, with doors, "
		"drops and ladders); baked when a space is entered (M12)",
		LF_TYPE_NAVIGATOR_KIND, LF_NAVIGATOR_KIND_GRID, RW_FLAGS);

	/**
	 * LfConfig:ai-tactics:
	 *
	 * M12 (U12.2): the tactics layer over the enhanced combat AI.
	 */
	properties[PROP_AI_TACTICS] = g_param_spec_boolean("ai-tactics", NULL,
		"Enemies fight as a group: strike tokens, back off after a blow, wait their turn on a ring, flank, call allies, shooters use cover (M12; implies the enhanced combat AI's motor)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ai-prop-cover:
	 *
	 * M12 (U12.2): large billboard props block sight and missiles.
	 */
	properties[PROP_AI_PROP_COVER] = g_param_spec_boolean("ai-prop-cover", NULL,
		"Large billboard props (trees, statues, crates) block enemies' sight and every arrow and spell missile (M12)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ai-town-watch:
	 *
	 * The town watch fights hostile monsters in town (M12).
	 */
	properties[PROP_AI_TOWN_WATCH] = g_param_spec_boolean("ai-town-watch", NULL,
		"The town watch fights hostile monsters in town: guards within the call radius "
		"come to a monster, fight it and respawn after a while; helping them raises the "
		"region's reputation (M12; off: classic, the watch only answers crimes)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:delves-enabled:
	 *
	 * Delves (M12, U12.5).
	 */
	properties[PROP_DELVES_ENABLED] = g_param_spec_boolean("delves-enabled", NULL,
		"Delves: short runs through a few blocks of a dungeon at tiers 1 .. 11 with affixes, rewards, a "
		"companion, keys, a weekly bountiful delve and a journey; the delve-board action opens the delve "
		"window in towns and at dungeons (M12)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:delves-companion:
	 *
	 * The delve companion.
	 */
	properties[PROP_DELVES_COMPANION] = g_param_spec_boolean("delves-companion", NULL,
		"With delves.enabled, the delve companion follows and fights beside the player in delves (M12)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:delves-layout:
	 *
	 * How a delve's blocks are chosen.
	 */
	properties[PROP_DELVES_LAYOUT] = g_param_spec_enum("delves-layout", NULL,
		"How a delve is laid out: subset (a connected few of the dungeon's own blocks where they lie) or "
		"generated (the dungeon's blocks laid out anew around its entrance) (M12)",
		LF_TYPE_DELVE_LAYOUT_KIND, LF_DELVE_LAYOUT_KIND_SUBSET, RW_FLAGS);

	/**
	 * LfConfig:delves-size:
	 *
	 * Interior blocks of a delve.
	 */
	properties[PROP_DELVES_SIZE] = g_param_spec_int("delves-size", NULL,
		"With delves.enabled, the interior blocks of a delve, closed by border blocks (M12)",
		1, LF_DELVE_MAX_SIZE, 2, RW_FLAGS);

	/**
	 * LfConfig:delves-objective:
	 *
	 * The share of foes a delve's objective asks for.
	 */
	properties[PROP_DELVES_OBJECTIVE] = g_param_spec_int("delves-objective", NULL,
		"With delves.enabled, the percent of a delve's foes to slay before its keeper comes (M12)",
		10, 100, 60, RW_FLAGS);

	/**
	 * LfConfig:delves-affixes:
	 *
	 * The week's affixes.
	 */
	properties[PROP_DELVES_AFFIXES] = g_param_spec_boolean("delves-affixes", NULL,
		"With delves.enabled, the week's affixes change delves from tier 4 (one) and tier 8 (two) (M12)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:hunts-enabled:
	 *
	 * Hunts: prey from the hunt boards.
	 */
	properties[PROP_HUNTS_ENABLED] = g_param_spec_boolean("hunts-enabled", NULL,
		"Hunts: take a named prey from the hunt board of a tavern or guild hall at normal, hard or "
		"nightmare difficulty, follow its signs across the wilderness, survive its torment and ambush, "
		"kill it for gold, a tiered piece of gear and hunt marks for the hunt vendor (M13; false: "
		"Daggerfall's taverns)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:hunts-torment:
	 *
	 * The prey harries its hunter.
	 */
	properties[PROP_HUNTS_TORMENT] = g_param_spec_boolean("hunts-torment", NULL,
		"On hard and nightmare hunts the prey harries its hunter every few hours: its minions attack, "
		"a curse slows the player's steps or spoils the aim, or it steals gold (M13)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:hunts-ambush:
	 *
	 * The prey may strike first.
	 */
	properties[PROP_HUNTS_AMBUSH] = g_param_spec_boolean("hunts-ambush", NULL,
		"A prey tracked close may ambush the player: it appears behind them and strikes first (M13)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:hunts-map-marks:
	 *
	 * Signs and lairs on the map.
	 */
	properties[PROP_HUNTS_MAP_MARKS] = g_param_spec_boolean("hunts-map-marks", NULL,
		"Mark the next sign of a hunt (and the found ones, and the revealed lair) as map pins, the next "
		"one chosen so its beacon and compass mark lead there (M13)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:hunts-board-anywhere:
	 *
	 * The hunt board opens anywhere.
	 */
	properties[PROP_HUNTS_BOARD_ANYWHERE] = g_param_spec_boolean("hunts-board-anywhere", NULL,
		"The hunt board key opens the board anywhere, not only in taverns and guild halls (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:gates-enabled:
	 *
	 * Oblivion gates open near towns.
	 */
	properties[PROP_GATES_ENABLED] = g_param_spec_boolean("gates-enabled", NULL,
		"Now and then an Oblivion gate opens near a town of the region the player is in: announced, "
		"marked on the map, leading to an Oblivion plane with a sigil keep; taking the sigil stone "
		"closes it (M13; false: Daggerfall's world)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:gates-interval-hours:
	 *
	 * Game hours of one scheduling window.
	 */
	properties[PROP_GATES_INTERVAL_HOURS] = g_param_spec_int("gates-interval-hours", NULL,
		"Game hours of one gate window: each window may open one gate at a time drawn from the "
		"game's seed (M13)",
		1, 24 * 365, 72, RW_FLAGS);

	/**
	 * LfConfig:gates-chance:
	 *
	 * Per mille of windows that open a gate.
	 */
	properties[PROP_GATES_CHANCE] = g_param_spec_int("gates-chance", NULL,
		"Per mille of gate windows that open a gate (M13)",
		0, 1000, 600, RW_FLAGS);

	/**
	 * LfConfig:gates-cooldown-hours:
	 *
	 * Game hours without a new gate after one closed.
	 */
	properties[PROP_GATES_COOLDOWN_HOURS] = g_param_spec_int("gates-cooldown-hours", NULL,
		"Game hours after a gate closed or collapsed before another opens (M13)",
		0, 24 * 365, 48, RW_FLAGS);

	/**
	 * LfConfig:gates-lifetime-hours:
	 *
	 * Game hours a gate stays open.
	 */
	properties[PROP_GATES_LIFETIME_HOURS] = g_param_spec_int("gates-lifetime-hours", NULL,
		"Game hours an unclosed gate stays open before it collapses on its own (M13)",
		1, 24 * 365, 168, RW_FLAGS);

	/**
	 * LfConfig:gates-raid-hours:
	 *
	 * Game hours between two raids of an open gate.
	 */
	properties[PROP_GATES_RAID_HOURS] = g_param_spec_int("gates-raid-hours", NULL,
		"Game hours between two Daedra raids of an open gate on its town (0: no raids) (M13)",
		0, 24 * 30, 12, RW_FLAGS);

	/**
	 * LfConfig:gates-raid-size:
	 *
	 * Daedra of one raid.
	 */
	properties[PROP_GATES_RAID_SIZE] = g_param_spec_int("gates-raid-size", NULL,
		"Daedra that come out of an open gate in one raid (M13)",
		1, 12, 3, RW_FLAGS);

	/**
	 * LfConfig:gates-plane-blocks:
	 *
	 * Dungeon blocks of an Oblivion plane.
	 */
	properties[PROP_GATES_PLANE_BLOCKS] = g_param_spec_int("gates-plane-blocks", NULL,
		"Dungeon blocks of an Oblivion plane, the sigil keep included (border blocks come on top) (M13)",
		2, 24, 5, RW_FLAGS);

	/**
	 * LfConfig:gates-plane-tint:
	 *
	 * The red look of an Oblivion plane.
	 */
	properties[PROP_GATES_PLANE_TINT] = g_param_spec_boolean("gates-plane-tint", NULL,
		"An Oblivion plane is drawn through a red, burning colour grade (M13)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:gates-party-size:
	 *
	 * The party the planes scale to.
	 */
	properties[PROP_GATES_PARTY_SIZE] = g_param_spec_int("gates-party-size", NULL,
		"Players the Daedra of a plane and a raid are scaled for (1 offline; online raids set it) (M13)",
		1, 40, 1, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-enabled:
	 *
	 * Rare bosses in each region.
	 */
	properties[PROP_WORLD_BOSSES_ENABLED] = g_param_spec_boolean("world-bosses-enabled", NULL,
		"Each region has a rare named boss at a wilderness site on a respawn timer: announced, marked "
		"on the map, with phases, adds and a signature drop (M13; false: Daggerfall's world)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-interval-hours:
	 *
	 * Game hours before a region's boss comes back.
	 */
	properties[PROP_WORLD_BOSSES_INTERVAL_HOURS] = g_param_spec_int("world-bosses-interval-hours", NULL,
		"Game hours after a world boss fell before its region's next boss stirs (M13)",
		1, 24 * 365, 120, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-health:
	 *
	 * A world boss's health multiplier.
	 */
	properties[PROP_WORLD_BOSSES_HEALTH] = g_param_spec_double("world-bosses-health", NULL,
		"A world boss's health is its rolled health times this, before the level and party scaling (M13)",
		1.0, 100.0, 8.0, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-damage:
	 *
	 * A world boss's damage multiplier.
	 */
	properties[PROP_WORLD_BOSSES_DAMAGE] = g_param_spec_double("world-bosses-damage", NULL,
		"A world boss's blows do this many times their damage in its first phase (M13)",
		1.0, 10.0, 1.5, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-adds:
	 *
	 * Adds a boss calls in each later phase.
	 */
	properties[PROP_WORLD_BOSSES_ADDS] = g_param_spec_int("world-bosses-adds", NULL,
		"Foes a world boss calls to its side when it enters its second and its third phase (M13)",
		0, 8, 2, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-signature-chance:
	 *
	 * Per mille of kills that drop the boss's signature piece.
	 */
	properties[PROP_WORLD_BOSSES_SIGNATURE_CHANCE] = g_param_spec_int("world-bosses-signature-chance", NULL,
		"Per mille of world boss kills that drop its signature legendary (the first kill of each boss "
		"always does) (M13)",
		0, 1000, 250, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-party-size:
	 *
	 * The party the bosses scale to.
	 */
	properties[PROP_WORLD_BOSSES_PARTY_SIZE] = g_param_spec_int("world-bosses-party-size", NULL,
		"Players a world boss is scaled for (1 offline; online raids set it) (M13)",
		1, 40, 1, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-leash:
	 *
	 * How far a boss may be drawn from its site.
	 */
	properties[PROP_WORLD_BOSSES_LEASH] = g_param_spec_double("world-bosses-leash", NULL,
		"Metres a world boss may be drawn from its site before it breaks off and resets there with full "
		"health (0 turns the leash off; the player's death resets it too) (M13)",
		0.0, 5000.0, 150.0, RW_FLAGS);

	/**
	 * LfConfig:bots-enabled:
	 *
	 * Bot brains for scripts and the player's own character.
	 */
	properties[PROP_BOTS_ENABLED] = g_param_spec_boolean("bots-enabled", NULL,
		"Bot brains (roles, difficulty, personality) that scripts attach to the player's own "
		"character or to other actors: lf.bots.attach_player, lf.bots.add (M17)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:bots-companions:
	 *
	 * Bot companions in single player.
	 */
	properties[PROP_BOTS_COMPANIONS] = g_param_spec_boolean("bots-companions", NULL,
		"Recruit bot companions (tank, healer, damage) that follow, fight, heal and loot beside "
		"the player: /companion recruit, lf.bots.spawn (M17)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:bots-max-companions:
	 *
	 * How many companions at once.
	 */
	properties[PROP_BOTS_MAX_COMPANIONS] = g_param_spec_int("bots-max-companions", NULL,
		"With bots.companions, how many companions the party holds at once (M17)",
		1, 8, 3, RW_FLAGS);

	/**
	 * LfConfig:bots-difficulty:
	 *
	 * The difficulty new bots get.
	 */
	properties[PROP_BOTS_DIFFICULTY] = g_param_spec_enum("bots-difficulty", NULL,
		"The difficulty of new bots: easy, normal, hard or expert (reaction time, aim error, "
		"decision quality) (M17)",
		LF_TYPE_BOT_DIFFICULTY, LF_BOT_DIFFICULTY_NORMAL, RW_FLAGS);

	/**
	 * LfConfig:bots-thinks-per-frame:
	 *
	 * The bots' budget per frame.
	 */
	properties[PROP_BOTS_THINKS_PER_FRAME] = g_param_spec_int("bots-thinks-per-frame", NULL,
		"At most this many bots decide in one frame; the others wait for the next (M17)",
		1, 256, 8, RW_FLAGS);

	/**
	 * LfConfig:bots-chat:
	 *
	 * Bots say their lines.
	 */
	properties[PROP_BOTS_CHAT] = g_param_spec_boolean("bots-chat", NULL,
		"Bots greet, acknowledge commands and (chatty ones) remark on fights on the message "
		"line (M17)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-weekly-lockout:
	 *
	 * One boss reward per region per game week.
	 */
	properties[PROP_WORLD_BOSSES_WEEKLY_LOCKOUT] = g_param_spec_boolean("world-bosses-weekly-lockout", NULL,
		"A region's world boss pays its signature legendary and its mount once per game week: a kill in "
		"the same week still drops the body's pieces, nothing more (the single-player form of an online "
		"realm's weekly loot lockout) (M19)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-bosses-mount-chance:
	 *
	 * The rare mount of a world boss.
	 */
	properties[PROP_WORLD_BOSSES_MOUNT_CHANCE] = g_param_spec_int("world-bosses-mount-chance", NULL,
		"Per mille of kills of a region's boss that drop its mount, once per region: a horse in one of "
		"the rarest coats named for the boss, added to the player's stable when steeds are on "
		"(M19; 0: never)",
		0, 1000, 50, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-enabled:
	 *
	 * The big content: sigil sets, the Firmament, super dungeons, Elite Gates and the sea serpent
	 * (M19, U19.4).
	 */
	properties[PROP_BIGCONTENT_ENABLED] = g_param_spec_boolean("bigcontent-enabled", NULL,
		"Sigil sets, the Firmament's stars, super dungeons, Elite Gates and the sea serpent: the "
		"character's sigils and stars change the formulas, the content runs as the realm runs it "
		"for a group of bigcontent.party-size (M19)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-super-dungeons:
	 *
	 * Super dungeons, with bigcontent.enabled.
	 */
	properties[PROP_BIGCONTENT_SUPER_DUNGEONS] = g_param_spec_boolean("bigcontent-super-dungeons", NULL,
		"With bigcontent.enabled, the super dungeons can be entered (/content enter): several wings "
		"grown from Daggerfall's dungeon blocks, a keeper at the end of each, a lockout on the full "
		"reward (M19)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-elite-gates:
	 *
	 * Elite Gates, with bigcontent.enabled and gates.enabled.
	 */
	properties[PROP_BIGCONTENT_ELITE_GATES] = g_param_spec_boolean("bigcontent-elite-gates", NULL,
		"With bigcontent.enabled and gates.enabled, harder Oblivion gates open now and then once enough "
		"ordinary gates are closed: stronger Daedra and warden, a sigil of the Ember Oath (M19)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-serpents:
	 *
	 * The sea serpent, with bigcontent.enabled and sea.enabled.
	 */
	properties[PROP_BIGCONTENT_SERPENTS] = g_param_spec_boolean("bigcontent-serpents", NULL,
		"With bigcontent.enabled and sea.enabled, a sea serpent may rise while you sail in deep water: "
		"it strikes the ship's hull and is struck with harpoons (M19)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-party-size:
	 *
	 * The players the big content scales for.
	 */
	properties[PROP_BIGCONTENT_PARTY_SIZE] = g_param_spec_int("bigcontent-party-size", NULL,
		"The number of players the big content's foes, serpents and rewards scale for; one offline, "
		"the realm uses the group's size (M19)",
		1, 40, 1, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-anywhere:
	 *
	 * Super dungeons from anywhere.
	 */
	properties[PROP_BIGCONTENT_ANYWHERE] = g_param_spec_boolean("bigcontent-anywhere", NULL,
		"Enter a super dungeon from anywhere in the overworld, not only near its entrance (for scripts "
		"and testing)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-points-per-levels:
	 *
	 * Levels per Firmament point.
	 */
	properties[PROP_BIGCONTENT_POINTS_PER_LEVELS] = g_param_spec_int("bigcontent-points-per-levels", NULL,
		"Every this many character levels earns a Firmament point (0: none from levels); the big content "
		"gives more (M19)", 0, 100, 5, RW_FLAGS);

	/**
	 * LfConfig:bigcontent-respec-gold:
	 *
	 * Gold per point to take the stars back.
	 */
	properties[PROP_BIGCONTENT_RESPEC_GOLD] = g_param_spec_int("bigcontent-respec-gold", NULL,
		"Gold for each Firmament point spent to take every star back (/content respec); 0 is free (M19)",
		0, 100000, 200, RW_FLAGS);

	/**
	 * LfConfig:saves-dir:
	 *
	 * Directory of save games.
	 */
	properties[PROP_SAVES_DIR] = g_param_spec_string("saves-dir", NULL,
		"Directory of save games (null: $XDG_DATA_HOME/librefall/saves)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:saves-autosave:
	 *
	 * Keep an automatic save slot.
	 */
	properties[PROP_SAVES_AUTOSAVE] = g_param_spec_boolean("saves-autosave", NULL,
		"Keep an automatic save slot (\"autosave\")", TRUE, RW_FLAGS);

	/**
	 * LfConfig:saves-autosave-on-transition:
	 *
	 * Autosave when entering or leaving a dungeon or building.
	 */
	properties[PROP_SAVES_AUTOSAVE_ON_TRANSITION] = g_param_spec_boolean("saves-autosave-on-transition", NULL,
		"Autosave whenever the player enters or leaves a dungeon or building (needs saves.autosave)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:mods-enabled:
	 *
	 * Load mods at startup.
	 */
	properties[PROP_MODS_ENABLED] = g_param_spec_boolean("mods-enabled", NULL,
		"Load mods at startup", TRUE, RW_FLAGS);

	/**
	 * LfConfig:mods-search-paths:
	 *
	 * Extra mod directories, searched after the XDG data directory.
	 */
	properties[PROP_MODS_SEARCH_PATHS] = g_param_spec_boxed("mods-search-paths", NULL,
		"Extra mod directories (searched after $XDG_DATA_HOME/librefall/mods)",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:mods-disabled:
	 *
	 * Mod ids that are never loaded.
	 */
	properties[PROP_MODS_DISABLED] = g_param_spec_boxed("mods-disabled", NULL,
		"Mod ids that are never loaded", G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:mods-builtin-enabled:
	 *
	 * Built-in mods (data/mods, U8.7) that are switched on; every other
	 * built-in mod is off.
	 */
	properties[PROP_MODS_BUILTIN_ENABLED] = g_param_spec_boxed("mods-builtin-enabled", NULL,
		"Built-in mods (shipped in data/mods) that are switched on; the others stay off",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:mods-world-data:
	 *
	 * Serve world-data overrides (M9 U9.5): blocks, locations and
	 * buildings from the mods' WorldData directories and from
	 * mods.world-data-path.  Without any such file the world is classic.
	 */
	properties[PROP_MODS_WORLD_DATA] = g_param_spec_boolean("mods-world-data", NULL,
		"Use world-data overrides (Daggerfall Unity WorldData JSON or YAML: blocks, locations, "
		"buildings) from mods and the loose WorldData directory", TRUE, RW_FLAGS);

	/**
	 * LfConfig:mods-world-data-path:
	 *
	 * The loose world-data directory (Daggerfall Unity's
	 * StreamingAssets/WorldData); its files win over every mod's.
	 */
	properties[PROP_MODS_WORLD_DATA_PATH] = g_param_spec_string("mods-world-data-path", NULL,
		"Directory of loose world-data files, which win over every mod's "
		"(null: $XDG_DATA_HOME/librefall/WorldData)", NULL, RW_FLAGS);

	/**
	 * LfConfig:debug-seed:
	 *
	 * Seed of the session's random source.
	 */
	properties[PROP_DEBUG_SEED] = g_param_spec_int("debug-seed", NULL,
		"Seed of the simulation's random source (0: seed from the clock)",
		0, G_MAXINT, 0, RW_FLAGS);

	/**
	 * LfConfig:debug-fixed-dt:
	 *
	 * Fixed simulation tick in seconds.
	 */
	properties[PROP_DEBUG_FIXED_DT] = g_param_spec_double("debug-fixed-dt", NULL,
		"Fixed simulation tick in seconds, for reproducible runs (0: follow the frame time)",
		0.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:debug-god-mode:
	 *
	 * The player takes no damage.
	 */
	properties[PROP_DEBUG_GOD_MODE] = g_param_spec_boolean("debug-god-mode", NULL,
		"The player takes no damage", FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-noclip:
	 *
	 * The player flies through walls.
	 */
	properties[PROP_DEBUG_NOCLIP] = g_param_spec_boolean("debug-noclip", NULL,
		"The player flies through walls and ignores gravity", FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-unlimited-magicka:
	 *
	 * The player's spells cost nothing.
	 */
	properties[PROP_DEBUG_UNLIMITED_MAGICKA] = g_param_spec_boolean(
		"debug-unlimited-magicka", NULL,
		"The player's spells cost no spell points and are never refused for lack of them",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-spellmaker-anywhere:
	 *
	 * The crafting stations open anywhere.
	 */
	properties[PROP_DEBUG_SPELLMAKER_ANYWHERE] = g_param_spec_boolean(
		"debug-spellmaker-anywhere", NULL,
		"The spellmaker, potion maker and item maker open anywhere, not only through the "
		"Mages Guild's services (M6)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-reveal-automap:
	 *
	 * The automap shows every space whole.
	 */
	properties[PROP_DEBUG_REVEAL_AUTOMAP] = g_param_spec_boolean("debug-reveal-automap", NULL,
		"The automap reveals every dungeon and interior whole on arrival",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-perf-log:
	 *
	 * Where the frame timing log goes.
	 */
	properties[PROP_DEBUG_PERF_LOG] = g_param_spec_string("debug-perf-log", NULL,
		"Write the frame timing breakdown (docs/world/performance.org) to this file, or to "
		"standard error for \"-\" or \"stderr\" (null: off unless LIBREFALL_PERF_LOG is set)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:debug-console:
	 *
	 * The developer console on the grave key.
	 */
	properties[PROP_DEBUG_CONSOLE] = g_param_spec_boolean("debug-console", NULL,
		"The developer console drops down on the console key (Grave, ~) and runs code in a "
		"scripting runtime; always on in debug builds (M8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:debug-console-runtime:
	 *
	 * The scripting runtime the console runs code in.
	 */
	properties[PROP_DEBUG_CONSOLE_RUNTIME] = g_param_spec_string("debug-console-runtime", NULL,
		"The runtime the developer console runs its lines in: lua, python, pygobject, js or c "
		"(the macro runtimes; one this build lacks is reported when a line runs) (M8)",
		"lua", RW_FLAGS);

	/**
	 * LfConfig:replacements-enabled:
	 *
	 * Use the loose-file packs of the replacements directory (M9, U9.1).
	 */
	properties[PROP_REPLACEMENTS_ENABLED] = g_param_spec_boolean("replacements-enabled", NULL,
		"Use the Daggerfall Unity loose-file packs (textures, UI art, sounds, music, fonts) of "
		"replacements.dir; off mounts none (mods still bring their own files)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:replacements-dir:
	 *
	 * Where the replacement packs live.
	 */
	properties[PROP_REPLACEMENTS_DIR] = g_param_spec_string("replacements-dir", NULL,
		"The directory of replacement packs, one subdirectory per pack in Daggerfall Unity's "
		"StreamingAssets layout (null: $XDG_DATA_HOME/librefall/replacements; a set directory "
		"must exist)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:replacements-order:
	 *
	 * The packs' order, the one that wins first.
	 */
	properties[PROP_REPLACEMENTS_ORDER] = g_param_spec_boxed("replacements-order", NULL,
		"Pack ids in their order, the one that wins first (the Overhauls window writes it); "
		"packs not named follow by id",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:replacements-disabled:
	 *
	 * Packs that are switched off.
	 */
	properties[PROP_REPLACEMENTS_DISABLED] = g_param_spec_boxed("replacements-disabled", NULL,
		"Pack ids that are switched off (the Overhauls window writes it)",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:dfmod-mods-dir:
	 *
	 * A directory of Daggerfall Unity .dfmod bundles to load.
	 */
	properties[PROP_DFMOD_MODS_DIR] = g_param_spec_string("dfmod-mods-dir", NULL,
		"A directory of Daggerfall Unity .dfmod bundles whose textures, sounds and data "
		"are used as loose-file overrides (null: none besides dfmod.dfu-path)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:dfmod-dfu-path:
	 *
	 * A Daggerfall Unity install whose StreamingAssets/Mods bundles load.
	 */
	properties[PROP_DFMOD_DFU_PATH] = g_param_spec_string("dfmod-dfu-path", NULL,
		"Your Daggerfall Unity install; the .dfmod bundles in its "
		"DaggerfallUnity_Data/StreamingAssets/Mods load (null: see dfmod.autodetect)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:dfmod-autodetect:
	 *
	 * Look for a Daggerfall Unity install in the usual places when
	 * dfmod.dfu-path is unset.
	 */
	properties[PROP_DFMOD_AUTODETECT] = g_param_spec_boolean("dfmod-autodetect", NULL,
		"Look for a Daggerfall Unity install (~/DaggerfallUnity, ~/Games/DaggerfallUnity, ...) "
		"and load its StreamingAssets/Mods bundles when dfmod.dfu-path is unset",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:dfmod-disabled:
	 *
	 * .dfmod bundles (file names without ".dfmod") that never load.
	 */
	properties[PROP_DFMOD_DISABLED] = g_param_spec_boxed("dfmod-disabled", NULL,
		".dfmod bundles (file names without .dfmod, any case) that are never loaded",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:morrowind-path:
	 *
	 * The player's own Morrowind install (opt-in, never required).
	 */
	properties[PROP_MORROWIND_PATH] = g_param_spec_string("morrowind-path", NULL,
		"Your own Morrowind install root or its Data Files directory, for the opt-in "
		"Morrowind assets (null: autodetect when morrowind.autodetect is on)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:morrowind-autodetect:
	 *
	 * Search Steam, GOG/Heroic, Wine and standard directories for
	 * Morrowind when morrowind.path is unset.
	 */
	properties[PROP_MORROWIND_AUTODETECT] = g_param_spec_boolean("morrowind-autodetect", NULL,
		"Search Steam, GOG/Heroic, Wine and standard directories for Morrowind when "
		"morrowind.path is unset", TRUE, RW_FLAGS);

	/**
	 * LfConfig:professions-enabled:
	 *
	 * Professions: gathering, crafting, the materials bag (M13 U13.1).
	 */
	properties[PROP_PROFESSIONS_ENABLED] = g_param_spec_boolean("professions-enabled", NULL,
		"Professions: gathering, crafting at stations, recipes, ranks and the materials bag (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:professions-gather-nodes:
	 *
	 * Place gather nodes in dungeons and outside (with professions on).
	 */
	properties[PROP_PROFESSIONS_GATHER_NODES] = g_param_spec_boolean("professions-gather-nodes", NULL,
		"Place ore veins in dungeons and herbs, wood and stone outside by climate (with professions on)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:professions-timing-acts:
	 *
	 * Crafts at a station play a timing act (off: every craft is good).
	 */
	properties[PROP_PROFESSIONS_TIMING_ACTS] = g_param_spec_boolean("professions-timing-acts", NULL,
		"A craft is a timing act: strike while the marker is in the zone (off: every craft counts as good)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:professions-stations-anywhere:
	 *
	 * Craft without standing at the recipe's station.
	 */
	properties[PROP_PROFESSIONS_STATIONS_ANYWHERE] = g_param_spec_boolean("professions-stations-anywhere", NULL,
		"Craft anywhere, without the recipe's station", FALSE, RW_FLAGS);

	/**
	 * LfConfig:professions-bag-weight:
	 *
	 * How much of the materials bag's weight the player carries.
	 */
	properties[PROP_PROFESSIONS_BAG_WEIGHT] = g_param_spec_double("professions-bag-weight", NULL,
		"How much of the materials bag's weight counts against encumbrance (0: weightless, 1: full)",
		0.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:professions-auto-skin:
	 *
	 * Skin a beast's corpse when it is opened (with skinning learned).
	 */
	properties[PROP_PROFESSIONS_AUTO_SKIN] = g_param_spec_boolean("professions-auto-skin", NULL,
		"Skin a slain beast when its body is opened (with skinning learned)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:fishing-enabled:
	 *
	 * Fishing with the fish key (M13 U13.1).
	 */
	properties[PROP_FISHING_ENABLED] = g_param_spec_boolean("fishing-enabled", NULL,
		"Fishing: cast near water with the fish key, catches by water, climate, time and bait (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:fishing-repeat:
	 *
	 * How the fish key repeats casts.
	 */
	properties[PROP_FISHING_REPEAT] = g_param_spec_enum("fishing-repeat", NULL,
		"How the fish key repeats: off (one cast a press), hold (cast again while held), toggle (cast "
		"again until pressed again or cancelled)", LF_TYPE_FISHING_REPEAT, LF_FISHING_REPEAT_TOGGLE,
		RW_FLAGS);

	/**
	 * LfConfig:fishing-timing-act:
	 *
	 * The bite is a timing act.
	 */
	properties[PROP_FISHING_TIMING_ACT] = g_param_spec_boolean("fishing-timing-act", NULL,
		"A bite shows a timing act: reel while the marker is in the zone for a sure catch (off: the "
		"skill alone decides)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:worldquests-enabled:
	 *
	 * World quest boards.
	 */
	properties[PROP_WORLDQUESTS_ENABLED] = g_param_spec_boolean("worldquests-enabled", NULL,
		"World quests: every region keeps a board of timed objectives on the map (kill, gather, "
		"rescue, escort, deliver, clear a camp, defend a town) that roll in as old ones expire, in "
		"the quest log, on the travel map and with the 3D waypoint (M13; false: Daggerfall's quests "
		"only)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:worldquests-board-size:
	 *
	 * World quests per region.
	 */
	properties[PROP_WORLDQUESTS_BOARD_SIZE] = g_param_spec_int("worldquests-board-size", NULL,
		"World quests on a region's board at a time (M13)", 1, 8, 4, RW_FLAGS);

	/**
	 * LfConfig:worldquests-auto-start:
	 *
	 * Take up a world quest by coming to its spot.
	 */
	properties[PROP_WORLDQUESTS_AUTO_START] = g_param_spec_boolean("worldquests-auto-start", NULL,
		"A world quest on offer is taken up when the player comes within about 110 m of its spot, "
		"without the board (M13)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:worldquests-show-offers:
	 *
	 * Mark the boards' offers on the maps.
	 */
	properties[PROP_WORLDQUESTS_SHOW_OFFERS] = g_param_spec_boolean("worldquests-show-offers", NULL,
		"Mark every world quest on offer on the travel map, not only the tracked ones (M13)", TRUE,
		RW_FLAGS);

	/**
	 * LfConfig:worldquests-emissary-count:
	 *
	 * World quests in one region on one day for the emissary's bonus.
	 */
	properties[PROP_WORLDQUESTS_EMISSARY_COUNT] = g_param_spec_int("worldquests-emissary-count", NULL,
		"World quests done in one region on one game day that earn the emissary's bonus (0: no "
		"emissary) (M13)", 0, 8, 3, RW_FLAGS);

	/**
	 * LfConfig:worldquests-emissary-gold:
	 *
	 * The emissary's gold.
	 */
	properties[PROP_WORLDQUESTS_EMISSARY_GOLD] = g_param_spec_int("worldquests-emissary-gold", NULL,
		"Gold the emissary's bonus pays besides a rare piece of gear (M13)", 0, 100000, 500, RW_FLAGS);

	/**
	 * LfConfig:estate-enabled:
	 *
	 * Real estate (M13): buy, sell, rent and let houses and buildings.
	 */
	properties[PROP_ESTATE_ENABLED] = g_param_spec_boolean("estate-enabled", NULL,
		"Real estate: the property market of towns, owned and rented properties, tenants, upkeep and "
		"furniture (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:business-enabled:
	 *
	 * Businesses in the player's buildings (M13).
	 */
	properties[PROP_BUSINESS_ENABLED] = g_param_spec_boolean("business-enabled", NULL,
		"Businesses in your buildings: staff, prices, stock, accounts and a weekly result (M13; needs "
		"estate.enabled to own a building)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:invest-enabled:
	 *
	 * Investments at the banks (M13).
	 */
	properties[PROP_INVEST_ENABLED] = g_param_spec_boolean("invest-enabled", NULL,
		"Investments at the banks: term deposits, caravan ventures, trade company shares, treasury bonds "
		"and stakes in shops (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-schedules:
	 *
	 * Townspeople follow day plans (M13 U13.6).
	 */
	properties[PROP_LIVING_SCHEDULES] = g_param_spec_boolean("living-schedules", NULL,
		"Townspeople follow day plans: keepers work their shop's hours and go home, people "
		"sleep in their houses at night, taverns fill in the evening, the streets empty (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-travellers:
	 *
	 * Travellers walk the roads between towns.
	 */
	properties[PROP_LIVING_TRAVELLERS] = g_param_spec_boolean("living-travellers", NULL,
		"Travellers walk the roads between towns, seen near you and simulated far away (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-caravans:
	 *
	 * Guarded merchant caravans travel the roads.
	 */
	properties[PROP_LIVING_CARAVANS] = g_param_spec_boolean("living-caravans", NULL,
		"Guarded merchant caravans travel the roads; trade with their people, defend them "
		"from bandits (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-raids:
	 *
	 * Raiding parties march on towns now and then.
	 */
	properties[PROP_LIVING_RAIDS] = g_param_spec_boolean("living-raids", NULL,
		"Now and then a raiding party marches on a town near you along the roads, announced "
		"when it sets out (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-max-groups:
	 *
	 * The most travellers and caravans on the roads at once.
	 */
	properties[PROP_LIVING_MAX_GROUPS] = g_param_spec_int("living-max-groups", NULL,
		"The most traveller parties and caravans on the roads at once (raids not counted)",
		0, 64, 12, RW_FLAGS);

	/**
	 * LfConfig:living-near-distance:
	 *
	 * Map pixels within which parties stand in the world.
	 */
	properties[PROP_LIVING_NEAR_DISTANCE] = g_param_spec_int("living-near-distance", NULL,
		"Parties within this many map pixels of you (each way) stand in the world; farther "
		"ones are simulated", 0, 4, 1, RW_FLAGS);

	/**
	 * LfConfig:living-bandit-chance:
	 *
	 * Percent chance a day of walking that bandits beset a party.
	 */
	properties[PROP_LIVING_BANDIT_CHANCE] = g_param_spec_int("living-bandit-chance", NULL,
		"Percent chance, per day of walking off the roads, that bandits beset a party "
		"(half on a road)", 0, 100, 10, RW_FLAGS);

	/**
	 * LfConfig:living-raid-interval:
	 *
	 * Days between raids, on average.
	 */
	properties[PROP_LIVING_RAID_INTERVAL] = g_param_spec_int("living-raid-interval", NULL,
		"Days between raids on the towns near you, on average", 1, 365, 14, RW_FLAGS);

	/**
	 * LfConfig:living-raid-damage:
	 *
	 * Plundered towns lose buildings and townspeople.
	 */
	properties[PROP_LIVING_RAID_DAMAGE] = g_param_spec_boolean("living-raid-damage", NULL,
		"A raid that plunders a town wrecks some of its buildings (their doors stay shut) and kills "
		"townspeople until the town mends or you pay for the repairs (living.raids only; M13)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:living-repair-days:
	 *
	 * Days a town takes to repair one wrecked building.
	 */
	properties[PROP_LIVING_REPAIR_DAYS] = g_param_spec_int("living-repair-days", NULL,
		"Game days a plundered town takes to repair one wrecked building (and refill one of the "
		"lost townspeople's places)", 1, 60, 3, RW_FLAGS);

	/**
	 * LfConfig:survival-enabled:
	 *
	 * Survival: hunger, thirst, sleep, wetness and the felt temperature
	 * (M13; off: Daggerfall's rules).
	 */
	properties[PROP_SURVIVAL_ENABLED] = g_param_spec_boolean("survival-enabled", NULL,
		"Survival: hunger, thirst, sleep debt, wetness and a felt temperature from climate, season, "
		"hour, weather, clothes and fires; camping, campfires, regional tavern menus (M13; false: "
		"Daggerfall's rules)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:survival-rate:
	 *
	 * How fast hunger, thirst and sleep debt grow.
	 */
	properties[PROP_SURVIVAL_RATE] = g_param_spec_double("survival-rate", NULL,
		"How fast hunger, thirst and sleep debt grow (1: the table's rates; M13)",
		0.1, 10.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:survival-damage:
	 *
	 * Starving, dehydration, freezing and scorching heat hurt.
	 */
	properties[PROP_SURVIVAL_DAMAGE] = g_param_spec_boolean("survival-damage", NULL,
		"Starving, dehydration, freezing and scorching heat cost health (M13; false: only "
		"attribute penalties and fatigue)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:survival-auto-consume:
	 *
	 * The pack answers hunger and thirst by itself; a rough rest takes a
	 * sleeping draught.
	 */
	properties[PROP_SURVIVAL_AUTO_CONSUME] = g_param_spec_boolean("survival-auto-consume", NULL,
		"Eat from the survival pack when hungry, drink from the waterskins when thirsty and take a "
		"sleeping draught before a rough rest (M13)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:survival-rest-warning:
	 *
	 * A warning before resting poisoned or diseased.
	 */
	properties[PROP_SURVIVAL_REST_WARNING] = g_param_spec_boolean("survival-rest-warning", NULL,
		"Warn before resting while poisoned or diseased; resting again within the hour rests "
		"anyway (M13; works without survival.enabled)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:survival-hud:
	 *
	 * The survival indicators on the HUD.
	 */
	properties[PROP_SURVIVAL_HUD] = g_param_spec_boolean("survival-hud", NULL,
		"Show the survival indicators (hunger, thirst, sleep, wetness, temperature) on the HUD "
		"while survival is on (M13)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:law-enabled:
	 *
	 * Law and standing beyond the classic crime system.
	 */
	properties[PROP_LAW_ENABLED] = g_param_spec_boolean("law-enabled", NULL,
		"Law and standing: bounties per region that sentences and fines pay, guards who "
		"challenge a known criminal, timed banishment, pardons, temple penance, guild "
		"probation, stolen goods and fences (M13; false: Daggerfall's crime and court only)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:law-challenge:
	 *
	 * Guards challenge known criminals on sight.
	 */
	properties[PROP_LAW_CHALLENGE] = g_param_spec_boolean("law-challenge", NULL,
		"A guard who sees a player the region's watch knows (a bounty, a banishment, a legal "
		"reputation below -10) stops them: pay the fine, come quietly or resist, instead of "
		"the classic call of the watch (M13, with law.enabled)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:law-banish-days:
	 *
	 * Days a court's banishment lasts.
	 */
	properties[PROP_LAW_BANISH_DAYS] = g_param_spec_int("law-banish-days", NULL,
		"Days a court's banishment lasts before it lifts by itself; 0: for ever, as "
		"Daggerfall (M13, with law.enabled)",
		0, 3650, 30, RW_FLAGS);

	/**
	 * LfConfig:law-community-service:
	 *
	 * The court offers community service instead of prison.
	 */
	properties[PROP_LAW_COMMUNITY_SERVICE] = g_param_spec_boolean("law-community-service", NULL,
		"A prison sentence may be served as community service instead: 8 hours of work per "
		"day of prison, within twice the days, while staying in the region (M13, with "
		"law.enabled)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:law-stolen-goods:
	 *
	 * Stolen items carry a mark.
	 */
	properties[PROP_LAW_STOLEN_GOODS] = g_param_spec_boolean("law-stolen-goods", NULL,
		"Items stolen from houses and shops are marked stolen: merchants refuse them, fences "
		"buy them at a discount, a guilty verdict takes them (M13, with law.enabled)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:law-report-chance:
	 *
	 * The chance a merchant offered stolen goods calls the watch.
	 */
	properties[PROP_LAW_REPORT_CHANCE] = g_param_spec_int("law-report-chance", NULL,
		"Percent chance that a merchant offered stolen goods reports a witnessed theft (M13, "
		"with law.stolen-goods)",
		0, 100, 25, RW_FLAGS);

	/**
	 * LfConfig:law-fence-rate:
	 *
	 * What fences pay.
	 */
	properties[PROP_LAW_FENCE_RATE] = g_param_spec_int("law-fence-rate", NULL,
		"Percent of a shop's price a fence (a Thieves Guild hall, a shady tavern) pays for "
		"stolen goods (M13, with law.stolen-goods)",
		1, 100, 50, RW_FLAGS);

	/**
	 * LfConfig:law-guild-probation:
	 *
	 * Guild breaches put the player on probation.
	 */
	properties[PROP_LAW_GUILD_PROBATION] = g_param_spec_boolean("law-guild-probation", NULL,
		"A breach of a guild's rules (a crime it forbids, a rank fallen below its lowest) puts "
		"the player on probation instead of expelling them; a second breach expels (M13, with "
		"law.enabled)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:law-probation-days:
	 *
	 * Days a guild probation lasts.
	 */
	properties[PROP_LAW_PROBATION_DAYS] = g_param_spec_int("law-probation-days", NULL,
		"Days a guild probation lasts (M13, with law.guild-probation)",
		1, 365, 14, RW_FLAGS);

	/**
	 * LfConfig:law-services-anywhere:
	 *
	 * Pardons, penance and fences anywhere.
	 */
	properties[PROP_LAW_SERVICES_ANYWHERE] = g_param_spec_boolean("law-services-anywhere", NULL,
		"Buy pardons, do penance and fence goods from the law page anywhere, not only in "
		"temples, palaces and fences (M13, with law.enabled)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-bounty-boards:
	 *
	 * Every other town bulletin board posts kill and fetch bounties (M13).
	 */
	properties[PROP_ACTIVITIES_BOUNTY_BOARDS] = g_param_spec_boolean("activities-bounty-boards", NULL,
		"Bounty boards: every other bulletin board of a town posts kill and fetch bounties for gold and "
		"reputation (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-searchables:
	 *
	 * Furniture, containers and remains can be searched once a day (M13).
	 */
	properties[PROP_ACTIVITIES_SEARCHABLES] = g_param_spec_boolean("activities-searchables", NULL,
		"Searchables: chests, crates, coffins, shelves, gravestones, sacks and remains can be searched once "
		"a day for small finds with a Luck roll (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-world-items:
	 *
	 * Small items lie in houses, shops and taverns (M13).
	 */
	properties[PROP_ACTIVITIES_WORLD_ITEMS] = g_param_spec_boolean("activities-world-items", NULL,
		"World items: small items lie on the floors of houses, shops and taverns and can be picked up "
		"(M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-ambient-text:
	 *
	 * Occasional flavour lines about the place, time and weather (M13).
	 */
	properties[PROP_ACTIVITIES_AMBIENT_TEXT] = g_param_spec_boolean("activities-ambient-text", NULL,
		"Ambient text: now and then a line about the place, the time of day and the weather (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-ambient-text-seconds:
	 *
	 * Seconds of play between two checks for an ambient line.
	 */
	properties[PROP_ACTIVITIES_AMBIENT_TEXT_SECONDS] = g_param_spec_int("activities-ambient-text-seconds", NULL,
		"Seconds of play between two checks for an ambient line (with activities.ambient-text)",
		5, 3600, 90, RW_FLAGS);

	/**
	 * LfConfig:activities-gravestones:
	 *
	 * Gravestones are read for their epitaphs (M13).
	 */
	properties[PROP_ACTIVITIES_GRAVESTONES] = g_param_spec_boolean("activities-gravestones", NULL,
		"Gravestone lore: the activate key reads a gravestone's epitaph (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-family-line:
	 *
	 * The family tree and heirs (M13, re-derived from Project Legacy).
	 */
	properties[PROP_ACTIVITIES_FAMILY_LINE] = g_param_spec_boolean("activities-family-line", NULL,
		"The family line: the account's family tree; retiring hands the game to an heir with part of the "
		"gold, the house and an heirloom (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-permadeath:
	 *
	 * With the family line, death hands the game to the heir.
	 */
	properties[PROP_ACTIVITIES_PERMADEATH] = g_param_spec_boolean("activities-permadeath", NULL,
		"Permadeath (with activities.family-line): after a death the heir continues instead of a load",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-permadeath-purge:
	 *
	 * Permadeath deletes the dead character's saves.
	 */
	properties[PROP_ACTIVITIES_PERMADEATH_PURGE] = g_param_spec_boolean("activities-permadeath-purge", NULL,
		"With activities.permadeath: the death deletes every save slot of the dead character, so no load "
		"brings the ancestor back (the heir's saves stay)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-burnt-look:
	 *
	 * Wrecked buildings are drawn burnt.
	 */
	properties[PROP_LIVING_BURNT_LOOK] = g_param_spec_boolean("living-burnt-look", NULL,
		"A building wrecked by a raid (living.raid-damage) is drawn charred (its models darkened) the next "
		"time its town is built",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:steeds-rare-edge:
	 *
	 * A rare mount's extra speed.
	 */
	properties[PROP_STEEDS_RARE_EDGE] = g_param_spec_int("steeds-rare-edge", NULL,
		"Percent a rare mount (a world quest's reward) runs faster than a common horse (0: its bond is the "
		"whole edge)",
		0, 50, 0, RW_FLAGS);

	/**
	 * LfConfig:activities-gear-rewards:
	 *
	 * Bounties and arena bouts pay tiered gear too.
	 */
	properties[PROP_ACTIVITIES_GEAR_REWARDS] = g_param_spec_boolean("activities-gear-rewards", NULL,
		"A claimed bounty and a won arena bout also pay a piece of gear that rolls a tier "
		"(with loot.tiers; otherwise a plain piece) in addition to the gold",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-bounty-region-kills:
	 *
	 * A kill bounty counts only in its own region.
	 */
	properties[PROP_ACTIVITIES_BOUNTY_REGION_KILLS] = g_param_spec_boolean("activities-bounty-region-kills", NULL,
		"A kill bounty counts only the beasts killed in the region of the board that posted it (otherwise "
		"anywhere)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:professions-enchant-masterwork:
	 *
	 * Enchanting can come out a tier better.
	 */
	properties[PROP_PROFESSIONS_ENCHANT_MASTERWORK] = g_param_spec_boolean("professions-enchant-masterwork", NULL,
		"With professions.enabled: an item the item maker enchants may come out a tier better (a masterwork "
		"roll at the enchanting skill)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-heir-gold-percent:
	 *
	 * The share of the gold an heir inherits.
	 */
	properties[PROP_ACTIVITIES_HEIR_GOLD_PERCENT] = g_param_spec_int("activities-heir-gold-percent", NULL,
		"Percent of the gold an heir inherits (with activities.family-line)", 0, 100, 50, RW_FLAGS);

	/**
	 * LfConfig:activities-tavern-games:
	 *
	 * Cards and the mill board against tavern patrons (M13).
	 */
	properties[PROP_ACTIVITIES_TAVERN_GAMES] = g_param_spec_boolean("activities-tavern-games", NULL,
		"Tavern games: Twenty-One and the mill board against patrons, for wagers (M13)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-arena:
	 *
	 * The arena league of the big cities (M13).
	 */
	properties[PROP_ACTIVITIES_ARENA] = g_param_spec_boolean("activities-arena", NULL,
		"The arena league: a ladder of champions to fight in the big cities, with ranks and purses (M13)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:activities-anywhere:
	 *
	 * Tavern games and arena bouts anywhere (scripts, tests, testing).
	 */
	properties[PROP_ACTIVITIES_ANYWHERE] = g_param_spec_boolean("activities-anywhere", NULL,
		"Play the tavern games and arena bouts anywhere, not only in taverns and cities (for scripts and "
		"testing)", FALSE, RW_FLAGS);

	/* --- M14 U14.2: the enhanced sky and weather (docs/world/sky.org) --- */

	/**
	 * LfConfig:video-sky-bodies:
	 *
	 * Sun disc, Masser and Secunda, stars.
	 */
	properties[PROP_VIDEO_SKY_BODIES] = g_param_spec_boolean("video-sky-bodies", NULL,
		"Draw the sun's disc, Masser and Secunda with their phases from the calendar and a star "
		"field that turns with the night and the season over the sky", TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-sky-procedural:
	 *
	 * The procedural sky gradient instead of the painted sky.
	 */
	properties[PROP_VIDEO_SKY_PROCEDURAL] = g_param_spec_boolean("video-sky-procedural", NULL,
		"Replace the painted SKY pictures with a procedural sky whose colours follow the time of "
		"day and the weather's preset sky (sunny, cloudy, overcast, fog, rain, storm, snow)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-sky-clouds:
	 *
	 * Volumetric cloud deck.
	 */
	properties[PROP_VIDEO_SKY_CLOUDS] = g_param_spec_boolean("video-sky-clouds", NULL,
		"Draw a drifting, layered cloud deck whose cover follows the weather", TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-sky-cloud-shadows:
	 *
	 * Cloud shadows on the ground.
	 */
	properties[PROP_VIDEO_SKY_CLOUD_SHADOWS] = g_param_spec_boolean("video-sky-cloud-shadows", NULL,
		"The clouds' shadows drift over the ground by day (with video.sky-clouds)", FALSE,
		RW_FLAGS);

	/**
	 * LfConfig:video-sky-time-lapse:
	 *
	 * Smooth sky while resting.
	 */
	properties[PROP_VIDEO_SKY_TIME_LAPSE] = g_param_spec_boolean("video-sky-time-lapse", NULL,
		"While you rest or loiter the sun, moons, stars and clouds glide through the hours "
		"instead of jumping an hour at a time", FALSE, RW_FLAGS);

	/**
	 * LfConfig:weather-fronts:
	 *
	 * The simulated regional weather.
	 */
	properties[PROP_WEATHER_FRONTS] = g_param_spec_boolean("weather-fronts", NULL,
		"Weather fronts drift across the Iliac Bay on the day's wind instead of each climate "
		"rolling its weather every morning; the world and region maps show them", FALSE,
		RW_FLAGS);

	/**
	 * LfConfig:weather-distant-storms:
	 *
	 * Storms on the horizon.
	 */
	properties[PROP_WEATHER_DISTANT_STORMS] = g_param_spec_boolean("weather-distant-storms", NULL,
		"Storm clouds and their lightning on the horizon where a storm is near (with "
		"weather.fronts)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:weather-thunder-delay:
	 *
	 * Lightning bolts, thunder after the light.
	 */
	properties[PROP_WEATHER_THUNDER_DELAY] = g_param_spec_boolean("weather-thunder-delay", NULL,
		"Storms strike with visible bolts and each thunder follows its flash by the bolt's "
		"distance at the speed of sound", FALSE, RW_FLAGS);

	/**
	 * LfConfig:weather-rain-curtains:
	 *
	 * Distant rain shafts.
	 */
	properties[PROP_WEATHER_RAIN_CURTAINS] = g_param_spec_boolean("weather-rain-curtains", NULL,
		"Curtains of rain hang under the clouds where it rains in the distance (with "
		"weather.fronts)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:weather-wind:
	 *
	 * The daily wind.
	 */
	properties[PROP_WEATHER_WIND] = g_param_spec_boolean("weather-wind", NULL,
		"Each day has its wind (direction and strength): trees and plants sway with it, "
		"clouds and fronts drift with it and ships' sails take it (sea.enabled)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:weather-snow-cover:
	 *
	 * Snow that builds and takes tracks.
	 */
	properties[PROP_WEATHER_SNOW_COVER] = g_param_spec_boolean("weather-snow-cover", NULL,
		"Snow settles on the ground and on roofs while it snows and melts away in warm weather, and your "
		"footsteps leave tracks in it (instead of winter swapping in snowy ground)", FALSE,
		RW_FLAGS);

	/**
	 * LfConfig:weather-seasonal-flats:
	 *
	 * Seasonal trees and plants.
	 */
	properties[PROP_WEATHER_SEASONAL_FLATS] = g_param_spec_boolean("weather-seasonal-flats", NULL,
		"Trees and plants change with the season: fresh in spring, full in summer, turning in "
		"autumn, bare or snowy in winter", FALSE, RW_FLAGS);

	/* --- M14 (U14.3): the world look (docs/look/world-look.org) --- */

	/**
	 * LfConfig:video-water:
	 *
	 * The look of water.
	 */
	properties[PROP_VIDEO_WATER] = g_param_spec_enum("video-water", NULL,
		"The look of water outside and in dungeons: classic (the animated water tiles) or shader "
		"(waves, reflections of the sky and the scene, refraction and shoreline foam) (M14)",
		LF_TYPE_WATER_LOOK, LF_WATER_LOOK_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:video-windows:
	 *
	 * The look of building windows.
	 */
	properties[PROP_VIDEO_WINDOWS] = g_param_spec_enum("video-windows", NULL,
		"Building windows: classic (an even glow at night) or real (glass: rooms glowing behind "
		"the windows at night, each its own, some dark; the sky and the sun reflected by day) (M14)",
		LF_TYPE_WINDOW_LOOK, LF_WINDOW_LOOK_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:video-heat-haze:
	 *
	 * Heat shimmer over hot ground.
	 */
	properties[PROP_VIDEO_HEAT_HAZE] = g_param_spec_boolean("video-heat-haze", NULL,
		"A heat shimmer about the horizon outside when the air is hot (deserts and the "
		"subtropics on sunny afternoons, by climate, hour, season and weather) (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-horizon-ring:
	 *
	 * Distant terrain beyond the streamed world.
	 */
	properties[PROP_VIDEO_HORIZON_RING] = g_param_spec_boolean("video-horizon-ring", NULL,
		"Draw the distant land beyond the streamed terrain (a low-detail ring from the world "
		"map's heights and climates) fading into an aerial haze, instead of the fog's edge (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-distant-terrain:
	 *
	 * Distant Terrain's look: the horizon ring, with a location brighter.
	 */
	properties[PROP_VIDEO_DISTANT_TERRAIN] = g_param_spec_boolean("video-distant-terrain", NULL,
		"Draw the distant land and mark each map pixel that holds a location with a brighter "
		"spot on it (turns video.horizon-ring on). On by default. Off leaves that ring to "
		"video.horizon-ring",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-horizon-distance:
	 *
	 * How far the horizon ring reaches beyond the streamed terrain.
	 */
	properties[PROP_VIDEO_HORIZON_DISTANCE] = g_param_spec_int("video-horizon-distance", NULL,
		"How many map pixels (819 m each) the horizon ring reaches beyond the streamed terrain "
		"(M14)",
		1, 64, 8, RW_FLAGS);

	/**
	 * LfConfig:video-landforms:
	 *
	 * Terrain detail on top of the world map's heights.
	 */
	properties[PROP_VIDEO_LANDFORMS] = g_param_spec_boolean("video-landforms", NULL,
		"Add rolling hills, ridges and gullies to the wilderness terrain (deterministic, the same "
		"for everyone); towns, roads, water and the coast stay as they are, and what you walk on "
		"is what you see; applies from the next game or load (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-landform-relief:
	 *
	 * The height of the landform detail.
	 */
	properties[PROP_VIDEO_LANDFORM_RELIEF] = g_param_spec_double("video-landform-relief", NULL,
		"The largest rise or fall the landforms add to the terrain, in metres (M14)",
		1.0, 40.0, 10.0, RW_FLAGS);

	/**
	 * LfConfig:video-grass:
	 *
	 * Grass blades on grass ground.
	 */
	properties[PROP_VIDEO_GRASS] = g_param_spec_boolean("video-grass", NULL,
		"Grow grass on grassy ground near you, by climate (none on snow), swaying in the wind "
		"and fading out with distance (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-grass-density:
	 *
	 * How thick the grass grows.
	 */
	properties[PROP_VIDEO_GRASS_DENSITY] = g_param_spec_double("video-grass-density", NULL,
		"How thick the grass grows, 0.1 .. 1 (M14)",
		0.1, 1.0, 0.7, RW_FLAGS);

	/**
	 * LfConfig:video-grass-distance:
	 *
	 * How far the grass reaches.
	 */
	properties[PROP_VIDEO_GRASS_DISTANCE] = g_param_spec_double("video-grass-distance", NULL,
		"How far from you grass grows, in metres (it thins out over the last third) (M14)",
		10.0, 120.0, 45.0, RW_FLAGS);

	/**
	 * LfConfig:video-trees:
	 *
	 * The look of trees.
	 */
	properties[PROP_VIDEO_TREES] = g_param_spec_enum("video-trees", NULL,
		"Trees: classic (the nature billboards) or low-poly (librefall's own low-poly tree "
		"models by climate: conifers, broadleaf trees, palms, dead trees; bushes and rocks stay "
		"billboards); applies to the land streamed after it changes (M14)",
		LF_TYPE_TREE_LOOK, LF_TREE_LOOK_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:morrowind-bodies:
	 *
	 * M14 U14.4: draw the player in third person as a skinned Morrowind
	 * body of their race, dressed in the Morrowind pieces their armour
	 * and clothing map to, animated from base_anim.  Needs the player's
	 * Morrowind install; without one the game stays classic.
	 */
	properties[PROP_MORROWIND_BODIES] = g_param_spec_boolean("morrowind-bodies", NULL,
		"Third person: the player as a skinned Morrowind body of their race, wearing the "
		"Morrowind armour and clothing their gear maps to (needs your Morrowind install)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:morrowind-first-person:
	 *
	 * M14 U14.4: Morrowind's first-person arms, hands and weapon models
	 * (with its swing animations) instead of Daggerfall's weapon sprites.
	 */
	properties[PROP_MORROWIND_FIRST_PERSON] = g_param_spec_boolean("morrowind-first-person", NULL,
		"First person: Morrowind arms, hands and weapon models with Morrowind's swings "
		"instead of the weapon sprites (needs your Morrowind install)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:morrowind-npc-bodies:
	 *
	 * M14 U14.4: the walking townspeople as Morrowind bodies of their
	 * race (the player's when they have none) instead of their sprites.
	 */
	properties[PROP_MORROWIND_NPC_BODIES] = g_param_spec_boolean("morrowind-npc-bodies", NULL,
		"The walking townspeople as Morrowind bodies of their race (the player's when they have "
		"none) instead of sprites (needs your Morrowind install)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:morrowind-sheathing:
	 *
	 * M14 U14.4: with Morrowind bodies, a weapon put away rides in its
	 * sheath on the hip or the back.
	 */
	properties[PROP_MORROWIND_SHEATHING] = g_param_spec_boolean("morrowind-sheathing", NULL,
		"With Morrowind bodies: a weapon put away shows on the hip (one-handed) or the back "
		"(two-handed, bows)", TRUE, RW_FLAGS);

	/**
	 * LfConfig:morrowind-spell-effects:
	 *
	 * M14 U14.4: with the Morrowind layer, casting shows Morrowind's
	 * magic effect at the hands, by the spell's element.
	 */
	properties[PROP_MORROWIND_SPELL_EFFECTS] = g_param_spec_boolean("morrowind-spell-effects", NULL,
		"With the Morrowind layer: casting shows Morrowind's magic effect at the hands, by the "
		"spell's element", TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-weapon-glow:
	 *
	 * M14 (U14.5): enchanted weapons glow in the first-person view.
	 */
	properties[PROP_VIDEO_WEAPON_GLOW] = g_param_spec_boolean("video-weapon-glow", NULL,
		"Enchanted weapons glow in the first-person view, coloured by the school of "
		"their enchantment", FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-blood-decals:
	 *
	 * M14 (U14.5): blood sprays leave decals on walls and floors.
	 */
	properties[PROP_VIDEO_BLOOD_DECALS] = g_param_spec_boolean("video-blood-decals", NULL,
		"Hits leave blood decals on the walls and floors the spray reaches; they fade "
		"after a while", FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-handheld-torch:
	 *
	 * M14 (U14.5): a carried light source is held in the off hand.
	 */
	properties[PROP_VIDEO_HANDHELD_TORCH] = g_param_spec_boolean("video-handheld-torch", NULL,
		"A carried torch, lantern or candle is held in the free hand in first person, "
		"and the player's light flickers with its flame", FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-shield-widget:
	 *
	 * M14 (U14.5): the equipped shield is drawn in first person.
	 */
	properties[PROP_UI_SHIELD_WIDGET] = g_param_spec_boolean("ui-shield-widget", NULL,
		"Draw the equipped shield in the off hand in first person", FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-weapon-widget:
	 *
	 * M14 (U14.5): the weapon condition widget.
	 */
	properties[PROP_UI_WEAPON_WIDGET] = g_param_spec_boolean("ui-weapon-widget", NULL,
		"Show the condition of the readied weapon (and shield) beside the first-person "
		"view", FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-footsteps:
	 *
	 * Classic footsteps, or immersive ones from the surface under the
	 * feet (M14 U14.6).
	 */
	properties[PROP_AUDIO_FOOTSTEPS] = g_param_spec_enum("audio-footsteps", NULL,
		"Footsteps: classic (one pair of clips per space, a step every 2.5 m) or immersive "
		"(Immersive Footsteps: the ground, floor and boots choose the clips, the armour's "
		"weight their volume)",
		LF_TYPE_FOOTSTEP_MODE, LF_FOOTSTEP_MODE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:audio-footstep-volume:
	 *
	 * Volume factor of the immersive footsteps.
	 */
	properties[PROP_AUDIO_FOOTSTEP_VOLUME] = g_param_spec_double("audio-footstep-volume", NULL,
		"Volume factor of the immersive footsteps", 0.0, 2.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:audio-armor-sway:
	 *
	 * Worn armour clinks while moving.
	 */
	properties[PROP_AUDIO_ARMOR_SWAY] = g_param_spec_boolean("audio-armor-sway", NULL,
		"Worn leather, chain and plate sway and clink while you move (Immersive Footsteps' "
		"armour sway, with Daggerfall's equip sounds)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-generated-clips:
	 *
	 * Footstep and armour clip families no pack provides are synthesized.
	 */
	properties[PROP_AUDIO_GENERATED_CLIPS] = g_param_spec_boolean("audio-generated-clips", NULL,
		"The immersive footsteps' and the armour sway's clip families that no pack installs "
		"are made by code (a thud, a crunch, a clink per surface) instead of falling back to "
		"Daggerfall's own clip pairs", TRUE, RW_FLAGS);

	/**
	 * LfConfig:audio-armor-sway-volume:
	 *
	 * Volume factor of the armour sway.
	 */
	properties[PROP_AUDIO_ARMOR_SWAY_VOLUME] = g_param_spec_double("audio-armor-sway-volume", NULL,
		"Volume factor of the armour sway", 0.0, 2.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:audio-reverb:
	 *
	 * Reverb zones (Better Ambience's dungeon reverb, extended).
	 */
	properties[PROP_AUDIO_REVERB] = g_param_spec_enum("audio-reverb", NULL,
		"Reverb of the space you are in (Better Ambience): off, low, medium or high; "
		"dungeons, caves, halls, rooms and under water each have their room",
		LF_TYPE_REVERB_LEVEL, LF_REVERB_LEVEL_OFF, RW_FLAGS);

	/**
	 * LfConfig:audio-low-pass:
	 *
	 * Muffle everything with the head under water.
	 */
	properties[PROP_AUDIO_LOW_PASS] = g_param_spec_boolean("audio-low-pass", NULL,
		"Muffle every sound while your head is under water (a low-pass on the mix)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-dungeon-fog:
	 *
	 * Better Ambience's random fog per dungeon.
	 */
	properties[PROP_AUDIO_DUNGEON_FOG] = g_param_spec_boolean("audio-dungeon-fog", NULL,
		"Give every dungeon its own coloured fog (Better Ambience's foggy dungeons; not in "
		"castles)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-sound-beds:
	 *
	 * Layered ambient loops per environment.
	 */
	properties[PROP_AUDIO_SOUND_BEDS] = g_param_spec_boolean("audio-sound-beds", NULL,
		"Layered ambient loops: a wind bed and rain outside (muffled indoors), birds, "
		"crickets, the crowd of a town, drips in dungeons", FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-sound-bed-volume:
	 *
	 * Volume of the sound beds.
	 */
	properties[PROP_AUDIO_SOUND_BED_VOLUME] = g_param_spec_double("audio-sound-bed-volume", NULL,
		"Volume of the sound beds (times the sound effect and master volumes)",
		0.0, 1.0, 0.6, RW_FLAGS);

	/**
	 * LfConfig:audio-midi-out:
	 *
	 * A system MIDI port for the music instead of the synthesizer.
	 */
	properties[PROP_AUDIO_MIDI_OUT] = g_param_spec_string("audio-midi-out", NULL,
		"Send the music to a system MIDI port instead of the SoundFont synthesizer: an ALSA "
		"sequencer port (\"128:0\", a client name such as \"FLUID Synth\") or \"auto\" "
		"(null: the synthesizer)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:vr-turn:
	 *
	 * M14 (U14.7): how the turn stick turns.
	 */
	properties[PROP_VR_TURN] = g_param_spec_enum("vr-turn", NULL,
		"How the main hand's stick turns you: snap (by vr.snap-angle, once per push; the "
		"comfortable one) or smooth (at vr.turn-speed)",
		LRG_TYPE_VR_TURN_MODE, LRG_VR_TURN_MODE_SNAP, RW_FLAGS);

	/**
	 * LfConfig:vr-snap-angle:
	 *
	 * Degrees of one snap turn.
	 */
	properties[PROP_VR_SNAP_ANGLE] = g_param_spec_double("vr-snap-angle", NULL,
		"Degrees one snap turn turns you", 15.0, 90.0, 45.0, RW_FLAGS);

	/**
	 * LfConfig:vr-turn-speed:
	 *
	 * Smooth turning at full stick, degrees per second.
	 */
	properties[PROP_VR_TURN_SPEED] = g_param_spec_double("vr-turn-speed", NULL,
		"Smooth turning at full stick, degrees per second", 10.0, 360.0, 120.0, RW_FLAGS);

	/**
	 * LfConfig:vr-vignette:
	 *
	 * Darken the edges of the view while moving or turning.
	 */
	properties[PROP_VR_VIGNETTE] = g_param_spec_boolean("vr-vignette", NULL,
		"Darken the edges of the view while you move or turn by stick (and blink on a snap "
		"turn): eases motion sickness", TRUE, RW_FLAGS);

	/**
	 * LfConfig:vr-vignette-strength:
	 *
	 * How far the vignette closes.
	 */
	properties[PROP_VR_VIGNETTE_STRENGTH] = g_param_spec_double("vr-vignette-strength", NULL,
		"How far the comfort vignette closes at full speed (0 .. 1)", 0.0, 1.0, 0.6, RW_FLAGS);

	/**
	 * LfConfig:vr-seated:
	 *
	 * Seated play.
	 */
	properties[PROP_VR_SEATED] = g_param_spec_boolean("vr-seated", NULL,
		"Seated play: your view stays at standing height whatever your head's height (a "
		"real crouch does not crouch); standing, a real crouch lowers the view", FALSE, RW_FLAGS);

	/**
	 * LfConfig:vr-height:
	 *
	 * Metres added to the calibrated eye height.
	 */
	properties[PROP_VR_HEIGHT] = g_param_spec_double("vr-height", NULL,
		"Metres added to the eye height the headset is calibrated to (the main stick's click "
		"recalibrates): negative for a shorter view", -1.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:vr-resolution-scale:
	 *
	 * Eye image size relative to the runtime's recommendation.
	 */
	properties[PROP_VR_RESOLUTION_SCALE] = g_param_spec_double("vr-resolution-scale", NULL,
		"Each eye's image size relative to the runtime's recommendation (sharper text above "
		"1, faster below); read when the headset starts", 0.5, 2.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:vr-ui-distance:
	 *
	 * Metres from the eyes to the UI panel.
	 */
	properties[PROP_VR_UI_DISTANCE] = g_param_spec_double("vr-ui-distance", NULL,
		"How far ahead (metres) the panel with the windows and the HUD stands", 0.5, 4.0, 1.4,
		RW_FLAGS);

	/**
	 * LfConfig:vr-ui-width:
	 *
	 * The UI panel's width in metres.
	 */
	properties[PROP_VR_UI_WIDTH] = g_param_spec_double("vr-ui-width", NULL,
		"The panel's width in metres (its height follows the window's shape)", 0.4, 4.0, 1.6,
		RW_FLAGS);

	/**
	 * LfConfig:vr-swing-speed:
	 *
	 * Hand speed that swings the weapon.
	 */
	properties[PROP_VR_SWING_SPEED] = g_param_spec_double("vr-swing-speed", NULL,
		"How fast (metres per second) the main hand must move to swing the weapon; the "
		"swing's direction picks the strike", 0.5, 10.0, 2.0, RW_FLAGS);

	/**
	 * LfConfig:vr-main-hand:
	 *
	 * The hand that aims, swings and activates.
	 */
	properties[PROP_VR_MAIN_HAND] = g_param_spec_enum("vr-main-hand", NULL,
		"The hand that aims, swings, activates and turns (right or left); the other moves "
		"and casts", LRG_TYPE_VR_HAND, LRG_VR_HAND_RIGHT, RW_FLAGS);

	/**
	 * LfConfig:ui-hit-number-misses:
	 *
	 * Floating "Miss" numbers.
	 */
	properties[PROP_UI_HIT_NUMBER_MISSES] = g_param_spec_boolean("ui-hit-number-misses", NULL,
		"With ui.hit-numbers: a blow of yours that misses shows a grey \"Miss\" on the foe (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-hit-number-heals:
	 *
	 * Floating green numbers for healing.
	 */
	properties[PROP_UI_HIT_NUMBER_HEALS] = g_param_spec_boolean("ui-hit-number-heals", NULL,
		"With ui.hit-numbers: health you get back (a potion, a spell, a rest) shows a green number at "
		"your feet (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:vr-locomotion:
	 *
	 * Smooth movement or teleporting.
	 */
	properties[PROP_VR_LOCOMOTION] = g_param_spec_enum("vr-locomotion", NULL,
		"How you move: smooth (the off hand's stick walks) or teleport (push the stick forward to aim an arc "
		"from the off hand, let go to blink there; the stick moves nothing) (gaps)",
		LRG_TYPE_VR_LOCOMOTION_MODE, LRG_VR_LOCOMOTION_SMOOTH, RW_FLAGS);

	/**
	 * LfConfig:vr-room-scale:
	 *
	 * Walking in the room walks the body.
	 */
	properties[PROP_VR_ROOM_SCALE] = g_param_spec_boolean("vr-room-scale", NULL,
		"Room-scale walking: stepping in your room walks the character the same step (stopped by walls), "
		"instead of moving only the view (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:vr-bind-activate:
	 *
	 * The button that activates.
	 */
	properties[PROP_VR_BIND_ACTIVATE] = g_param_spec_string("vr-bind-activate", NULL,
		"The controller button that activates along the aim: hand:button, hand main, off or any, button a, "
		"b, x, y, menu, grip, trigger or stick; several separated by commas, none for no button (gaps)",
		"main:a", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-jump:
	 *
	 * The button that jumps.
	 */
	properties[PROP_VR_BIND_JUMP] = g_param_spec_string("vr-bind-jump", NULL,
		"The controller button that jumps (same form as vr.bind-activate) (gaps)", "main:b", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-recenter:
	 *
	 * The button that recentres.
	 */
	properties[PROP_VR_BIND_RECENTER] = g_param_spec_string("vr-bind-recenter", NULL,
		"The controller button that recentres and recalibrates the height (same form as vr.bind-activate) "
		"(gaps)", "main:stick", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-ready-weapon:
	 *
	 * The button that draws or sheathes.
	 */
	properties[PROP_VR_BIND_READY_WEAPON] = g_param_spec_string("vr-bind-ready-weapon", NULL,
		"The controller button that draws or sheathes the weapon (same form as vr.bind-activate) (gaps)",
		"off:a", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-menu:
	 *
	 * The button that backs out or opens the pause menu.
	 */
	properties[PROP_VR_BIND_MENU] = g_param_spec_string("vr-bind-menu", NULL,
		"The controller button that backs out of a window or opens the pause menu (same form as "
		"vr.bind-activate) (gaps)", "any:menu,off:b", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-cast:
	 *
	 * The button that casts the ready spell.
	 */
	properties[PROP_VR_BIND_CAST] = g_param_spec_string("vr-bind-cast", NULL,
		"The controller button that casts the ready spell, or readies the last one (same form as "
		"vr.bind-activate; the off hand's thrust always casts) (gaps)", "off:trigger", RW_FLAGS);

	/**
	 * LfConfig:vr-bind-run:
	 *
	 * The button held to run.
	 */
	properties[PROP_VR_BIND_RUN] = g_param_spec_string("vr-bind-run", NULL,
		"The controller button held to run (same form as vr.bind-activate) (gaps)", "off:stick", RW_FLAGS);

	/**
	 * LfConfig:vr-allow-third-person:
	 *
	 * Third person in a headset.
	 */
	properties[PROP_VR_ALLOW_THIRD_PERSON] = g_param_spec_boolean("vr-allow-third-person", NULL,
		"Let the third-person camera stand in a headset (the view then follows the character from behind; "
		"off: the headset is always the character's eyes) (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:vr-hand-sprites:
	 *
	 * The weapon and the casting hand in the headset.
	 */
	properties[PROP_VR_HAND_SPRITES] = g_param_spec_boolean("vr-hand-sprites", NULL,
		"Draw the first-person weapon and the casting hand in both eyes, on the main hand (gaps)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:a11y-reduced-motion:
	 *
	 * Limit the camera and view motion and the screen flashes.
	 */
	properties[PROP_A11Y_REDUCED_MOTION] = g_param_spec_boolean("a11y-reduced-motion", NULL,
		"Reduced motion: no head bob, no weapon or held-map sway, the hit's camera shake at most "
		"controls.camera-recoil's low, and screen flashes (the damage flash, lightning) at most a "
		"quarter of their strength (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:a11y-flash-intensity:
	 *
	 * The strength of full-screen flashes.
	 */
	properties[PROP_A11Y_FLASH_INTENSITY] = g_param_spec_double("a11y-flash-intensity", NULL,
		"The strength of every full-screen flash (the damage flash, lightning), 0 (none) .. 1 "
		"(classic); a11y.reduced-motion caps it at 0.25 (M14)",
		0.0, 1.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:a11y-colour-blind:
	 *
	 * A colour-blind filter over the 3D view and the UI's colours.
	 */
	properties[PROP_A11Y_COLOUR_BLIND] = g_param_spec_enum("a11y-colour-blind", NULL,
		"A colour vision filter over the 3D view (after the colour grade) and the UI's text and "
		"fill colours: off, protanopia, deuteranopia or tritanopia (M14)",
		LF_TYPE_COLOUR_BLIND, LF_COLOUR_BLIND_OFF, RW_FLAGS);

	/**
	 * LfConfig:a11y-colour-blind-mode:
	 *
	 * Correct the colours for such a viewer, or simulate what they see.
	 */
	properties[PROP_A11Y_COLOUR_BLIND_MODE] = g_param_spec_enum("a11y-colour-blind-mode", NULL,
		"What a11y.colour-blind does: correct (shift what the viewer cannot tell apart into "
		"colours they can) or simulate (show what such a viewer sees) (M14)",
		LF_TYPE_COLOUR_BLIND_MODE, LF_COLOUR_BLIND_MODE_CORRECT, RW_FLAGS);

	/**
	 * LfConfig:a11y-high-contrast:
	 *
	 * The high-contrast UI theme.
	 */
	properties[PROP_A11Y_HIGH_CONTRAST] = g_param_spec_boolean("a11y-high-contrast", NULL,
		"High-contrast UI in both skins: bright outlined text, dark opaque backdrops, a larger "
		"crosshair and a large pointer (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:a11y-colour-blind-textures:
	 *
	 * The colour-blind filter on the UI's textures too.
	 */
	properties[PROP_A11Y_COLOUR_BLIND_TEXTURES] = g_param_spec_boolean("a11y-colour-blind-textures", NULL,
		"With a11y.colour-blind: the UI's textures (the classic art, icons, borders) are recoloured by the "
		"filter too, not only its text and fills",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:a11y-outline-width:
	 *
	 * The high-contrast text outline's width.
	 */
	properties[PROP_A11Y_OUTLINE_WIDTH] = g_param_spec_double("a11y-outline-width", NULL,
		"With a11y.high-contrast: how thick the black outline round text is, in UI units (a unit is a "
		"pixel of the 320 x 200 canvas; never thinner than one screen pixel) (gaps)",
		0.1, 2.0, 0.34, RW_FLAGS);

	/**
	 * LfConfig:a11y-hide-system-cursor:
	 *
	 * The operating system's pointer is hidden under the large one.
	 */
	properties[PROP_A11Y_HIDE_SYSTEM_CURSOR] = g_param_spec_boolean("a11y-hide-system-cursor", NULL,
		"With a11y.high-contrast: hide the operating system's mouse pointer while the large yellow pointer "
		"is drawn, so there is only one (gaps)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-journey-collide:
	 *
	 * An accelerated journey is stopped by walls.
	 */
	properties[PROP_TRAVEL_JOURNEY_COLLIDE] = g_param_spec_boolean("travel-journey-collide", NULL,
		"An accelerated journey carries the traveller through the character's collision a couple of metres "
		"at a time, so a wall or a tree on the way stops it (\"blocked\") instead of being passed through "
		"(gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:hunts-nightmare-permanent:
	 *
	 * A nightmare hunt's death is not undone by a load.
	 */
	properties[PROP_HUNTS_NIGHTMARE_PERMANENT] = g_param_spec_boolean("hunts-nightmare-permanent", NULL,
		"A nightmare hunt that kills you stays failed: the death is kept with the account, so loading a "
		"save from before it fails the hunt again (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:hunts-minions-indoors:
	 *
	 * A torment's minions follow into buildings.
	 */
	properties[PROP_HUNTS_MINIONS_INDOORS] = g_param_spec_boolean("hunts-minions-indoors", NULL,
		"A hard or nightmare prey's brood (torment) comes for you inside a building too, three metres "
		"from you, instead of waiting until you are outside (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:law-probation-effects:
	 *
	 * Probation withholds the guild's services.
	 */
	properties[PROP_LAW_PROBATION_EFFECTS] = g_param_spec_boolean("law-probation-effects", NULL,
		"With law.guild-probation: while you are on probation with a guild it withholds its services "
		"(training, the spellmaker, the potion and item makers, its trade) until the probation ends (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-air-climb:
	 *
	 * The free climb may start in the air.
	 */
	properties[PROP_ENH_PARKOUR_AIR_CLIMB] = g_param_spec_boolean("enhancements-parkour-air-climb", NULL,
		"With enhancements.parkour-free-climb: a sheer wall grasped in a jump or a fall (Forward and Jump "
		"held) starts the free climb too, not only from the ground (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-climb-gate:
	 *
	 * The Climbing skill the free climb needs.
	 */
	properties[PROP_ENH_PARKOUR_CLIMB_GATE] = g_param_spec_int("enhancements-parkour-climb-gate", NULL,
		"The Climbing skill the free climb asks for before it takes hold of a wall (0: none; Roleplay and "
		"Realism's climbing gate) (gaps)",
		0, 100, 0, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-feel:
	 *
	 * The camera sways with the parkour moves.
	 */
	properties[PROP_ENH_PARKOUR_FEEL] = g_param_spec_boolean("enhancements-parkour-feel", NULL,
		"The view sways a little as parkour moves catch, land on top and leap (reduced by a11y.reduced-motion) "
		"(gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-sounds:
	 *
	 * Parkour moves are heard.
	 */
	properties[PROP_ENH_PARKOUR_SOUNDS] = g_param_spec_boolean("enhancements-parkour-sounds", NULL,
		"Parkour moves sound: a hand slap on a catch, a footfall on top, a swing for a vault or a leap, "
		"handholds while climbing (Daggerfall's own clips) (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-palettize:
	 *
	 * Draw the 3D view with Daggerfall's 256 colours.
	 */
	properties[PROP_VIDEO_PALETTIZE] = g_param_spec_boolean("video-palettize", NULL,
		"Draw the 3D view with the 256 colours of Daggerfall's palette (ART_PAL.COL), each pixel "
		"the nearest colour, after the colour grade (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-dither:
	 *
	 * An ordered dither before the palette.
	 */
	properties[PROP_VIDEO_DITHER] = g_param_spec_boolean("video-dither", NULL,
		"With video.palettize, an ordered (8 x 8 Bayer) dither before the palette, so gradients "
		"become patterns instead of bands (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-aspect-correct:
	 *
	 * The 3D view at 4:3, retro pixels 1.2 tall.
	 */
	properties[PROP_VIDEO_ASPECT_CORRECT] = g_param_spec_boolean("video-aspect-correct", NULL,
		"Show the 3D view at 4:3 in the middle of the window; with video.retro-mode it is drawn "
		"at Daggerfall's 320x200 (or 640x400) and stretched, each pixel 1.2 times as tall as "
		"wide, as on a 1990s monitor (M14)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-enabled:
	 *
	 * Real-time sailing (M15, U15.1).
	 */
	properties[PROP_SEA_ENABLED] = g_param_spec_boolean("sea-enabled", NULL,
		"Sail your own ships in real time, from a rowboat to a carrack: buy them at the coastal "
		"towns' shipyards, hire hands at their crew halls, take the helm at the quay (the movement "
		"keys row and steer, Run with Forward / Back sets the sails, Jump drops the anchor) and dock "
		"at the berths; Daggerfall's ship travel stays as it is (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-deep-water:
	 *
	 * The sea has a floor.
	 */
	properties[PROP_SEA_DEEP_WATER] = g_param_spec_boolean("sea-deep-water", NULL,
		"The sea is deep: its ground is lowered to a seabed (Daggerfall's hidden relief) and you "
		"swim and dive down to it (terrain loaded from then on; inert while sea.enabled is off) (M15)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:sea-harbours:
	 *
	 * Harbours at the coastal towns.
	 */
	properties[PROP_SEA_HARBOURS] = g_param_spec_boolean("sea-harbours", NULL,
		"A quay with berths, a shipyard, a crew hall and a lighthouse at every coastal town "
		"(inert while sea.enabled is off) (M15)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:sea-lighthouses:
	 *
	 * The harbours' lighthouses burn at night.
	 */
	properties[PROP_SEA_LIGHTHOUSES] = g_param_spec_boolean("sea-lighthouses", NULL,
		"The harbours' lighthouses, lit from dusk to dawn with a beam seen far out at sea "
		"(inert while sea.enabled is off) (M15)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:sea-combat:
	 *
	 * Naval combat and boarding (M15, U15.2).
	 */
	properties[PROP_SEA_COMBAT] = g_param_spec_boolean("sea-combat", NULL,
		"Naval combat: pirates, privateers and (once you attack a merchant or the navy) navy patrols "
		"sail out to fight you; your ballistae fire broadsides to port and starboard (Crouch at the "
		"helm fires the side you look at), Activate alongside throws the grapples and you fight her "
		"crew on her deck for her hull or her hold (inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-living-crews:
	 *
	 * Wages and morale for the player's hands.
	 */
	properties[PROP_SEA_LIVING_CREWS] = g_param_spec_boolean("sea-living-crews", NULL,
		"Your hands draw 2 gold a day each: paid, their morale holds; unpaid, it falls, and the "
		"unhappiest desert in port.  Morale speeds the reload and wins boardings (inert while "
		"sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-lanes:
	 *
	 * Merchants on sea lanes between the port towns.
	 */
	properties[PROP_SEA_LANES] = g_param_spec_boolean("sea-lanes", NULL,
		"Trade routes between the port towns, drawn on the map, with merchant ships sailing them "
		"(inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-ambushes:
	 *
	 * Ambushes on crossings.
	 */
	properties[PROP_SEA_AMBUSHES] = g_param_spec_boolean("sea-ambushes", NULL,
		"Pirates may ambush a crossing: Daggerfall's ship travel stops at sea with you at the "
		"passage ship's helm, and a sea lane sailed at the helm may be watched (needs sea.combat) "
		"(M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-ambush-chance:
	 *
	 * The chance of an ambush on one crossing.
	 */
	properties[PROP_SEA_AMBUSH_CHANCE] = g_param_spec_double("sea-ambush-chance", NULL,
		"The chance that pirates ambush one crossing (a ship passage, or twenty minutes on a sea "
		"lane at the helm) with sea.ambushes (M15)",
		0.0, 1.0, 0.15, RW_FLAGS);

	/**
	 * LfConfig:sea-captain:
	 *
	 * Captain's Sea (M15, U15.3).
	 */
	properties[PROP_SEA_CAPTAIN] = g_param_spec_boolean("sea-captain", NULL,
		"Captain's Sea: a harbourmaster at every harbour posts contracts (carry a consignment by a "
		"deadline, escort a merchantman, hunt pirates, survey the coast), sells letters of marque "
		"(a kingdom's enemies become lawful prizes) and sea charts (reefs, wrecks, lanes and holes on "
		"the map), and keeps the harbour's market of trade goods carried in your ship's hold "
		"(inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-cabins:
	 *
	 * Sailing cabins (M15, U15.3).
	 */
	properties[PROP_SEA_CABINS] = g_param_spec_boolean("sea-cabins", NULL,
		"The cog, the caravel and the carrack have a cabin: go below at the helm (the ship-cabin "
		"action) with the anchor down to rest, save and keep things in her locker "
		"(inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-detailed-ships:
	 *
	 * Detailed ships (M15, U15.3).
	 */
	properties[PROP_SEA_DETAILED_SHIPS] = g_param_spec_boolean("sea-detailed-ships", NULL,
		"Ships as models (ours, or a mod's models/ship-NICK.glb) with walkable decks, stays, shrouds "
		"and ratlines, gun ports with their guns, a bowsprit, a crow's nest, pennants and lanterns lit "
		"from dusk to dawn, less of it farther off; Activate at the helm steps onto her deck "
		"(inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-ocean-holes:
	 *
	 * Ocean holes (M15, U15.3).
	 */
	properties[PROP_SEA_OCEAN_HOLES] = g_param_spec_boolean("sea-ocean-holes", NULL,
		"Rare holes in the deep seabed: dive into one to come out in a drowned dungeon, flooded to "
		"its roof (inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-open-ocean:
	 *
	 * The Eltheric Ocean past the map's edge (M15, U15.3).
	 */
	properties[PROP_SEA_OPEN_OCEAN] = g_param_spec_boolean("sea-open-ocean", NULL,
		"Sail past the edge of the map into the Eltheric Ocean: open water with weather of its "
		"own and rare small islands with a camp or a ruin, up to 24 map pixels out; sail back "
		"over the edge to return (inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-deck-boarding:
	 *
	 * Boardings fought on the decks (the gaps unit, G6).
	 */
	properties[PROP_SEA_DECK_BOARDING] = g_param_spec_boolean("sea-deck-boarding", NULL,
		"A boarding is fought on the two ships' decks instead of in a hold and in numbers: the "
		"grapples draw the ships together, the enemy's sailors, marines and captain are entities on "
		"her deck, your own hands stand beside you as allies, and the hands who fall are your "
		"crew's losses (needs sea.combat and sea.detailed-ships; inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-seabed-life:
	 *
	 * Rocks, kelp and wrecks on the seabed (the gaps unit, G6).
	 */
	properties[PROP_SEA_SEABED_LIFE] = g_param_spec_boolean("sea-seabed-life", NULL,
		"Rocks, kelp beds and sunken wrecks on the deep seabed (our own shapes, the same on every "
		"visit to a tile) instead of bare sand (terrain loaded from then on; inert while "
		"sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-wreck-loot:
	 *
	 * Lootable wrecks (the gaps unit, G6).
	 */
	properties[PROP_SEA_WRECK_LOOT] = g_param_spec_boolean("sea-wreck-loot", NULL,
		"With sea.seabed-life, a sunken wreck holds a chest to search once, with a little gold and "
		"salvage (inert while sea.enabled is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sea-water-monsters:
	 *
	 * Water monsters in the drowned dungeons (the gaps unit, G6).
	 */
	properties[PROP_SEA_WATER_MONSTERS] = g_param_spec_boolean("sea-water-monsters", NULL,
		"With sea.ocean-holes, the flooded parts of a drowned dungeon hold Daggerfall's water "
		"monsters (slaughterfish, dreugh and lamia) instead of its dry foes (inert while sea.enabled "
		"is off) (M15)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:online-server:
	 *
	 * M16: the realm the online feature connects to.
	 */
	properties[PROP_ONLINE_SERVER] = g_param_spec_string("online-server", NULL,
		"The realm server for online play (features: online), HOST or HOST:PORT "
		"(default port 7710); null: none", NULL, RW_FLAGS);

	/**
	 * LfConfig:online-account:
	 *
	 * M16: the account the connect window offers.
	 */
	properties[PROP_ONLINE_ACCOUNT] = g_param_spec_string("online-account", NULL,
		"The account the online window logs in with (null: play as a guest); the password "
		"is never stored", NULL, RW_FLAGS);

	/**
	 * LfConfig:online-display-name:
	 *
	 * M16: the name other players see.
	 */
	properties[PROP_ONLINE_DISPLAY_NAME] = g_param_spec_string("online-display-name", NULL,
		"The name other players see (null: the account, or a guest name)", NULL, RW_FLAGS);

	/**
	 * LfConfig:online-ca-file:
	 *
	 * M16: trusted certificates for a private realm.
	 */
	properties[PROP_ONLINE_CA_FILE] = g_param_spec_string("online-ca-file", NULL,
		"A PEM file of certificates to trust for the realm (a self-signed server's "
		"certificate); null: the system's trust store", NULL, RW_FLAGS);

	/**
	 * LfConfig:online-auto-connect:
	 *
	 * M16: connect when the game starts.
	 */
	properties[PROP_ONLINE_AUTO_CONNECT] = g_param_spec_boolean("online-auto-connect", NULL,
		"Connect to online.server when a game starts (as a guest without online.account, "
		"else the online window asks for the password)", FALSE, RW_FLAGS);

	/**
	 * LfConfig:online-name-plates:
	 *
	 * M16 (U16.2): names over the other players.
	 */
	properties[PROP_ONLINE_NAME_PLATES] = g_param_spec_boolean("online-name-plates", NULL,
		"Show the other players' names (with their guild tag and the staff's mark) over "
		"their heads", TRUE, RW_FLAGS);

	/**
	 * LfConfig:online-name-plate-distance:
	 *
	 * M16 (U16.2): how far name plates show.
	 */
	properties[PROP_ONLINE_NAME_PLATE_DISTANCE] = g_param_spec_double("online-name-plate-distance",
		NULL, "How far away the other players' name plates show, in world units",
		1.0, 1000.0, 60.0, RW_FLAGS);

	/**
	 * LfConfig:online-chat-lines:
	 *
	 * M16 (U16.2): the HUD's chat lines.
	 */
	properties[PROP_ONLINE_CHAT_LINES] = g_param_spec_int("online-chat-lines", NULL,
		"Chat lines the HUD shows at the bottom left while online (0: none; the chat "
		"window keeps them all)", 0, 20, 6, RW_FLAGS);

	/**
	 * LfConfig:online-chat-fade:
	 *
	 * M16 (U16.2): how long a chat line stays on the HUD.
	 */
	properties[PROP_ONLINE_CHAT_FADE] = g_param_spec_double("online-chat-fade", NULL,
		"Seconds a chat line stays on the HUD", 1.0, 3600.0, 30.0, RW_FLAGS);

	/**
	 * LfConfig:multibox-broadcast:
	 *
	 * M16: join the local key broadcast of the player's own clients.
	 */
	properties[PROP_MULTIBOX_BROADCAST] = g_param_spec_boolean("multibox-broadcast", NULL,
		"Join a broadcast group of your own clients on this machine (features: online): the "
		"leader's presses of multibox.actions are replayed in the others; a private Unix socket, "
		"never the network", FALSE, RW_FLAGS);

	/**
	 * LfConfig:multibox-group:
	 *
	 * M16: the broadcast group's name.
	 */
	properties[PROP_MULTIBOX_GROUP] = g_param_spec_string("multibox-group", NULL,
		"The broadcast group's name (letters, digits, '-' and '_'); clients of one group share "
		"one leader", "main", RW_FLAGS);

	/**
	 * LfConfig:multibox-leader:
	 *
	 * M16: this client broadcasts.
	 */
	properties[PROP_MULTIBOX_LEADER] = g_param_spec_boolean("multibox-leader", NULL,
		"This client leads its broadcast group (sends its presses); the others replay them",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:multibox-actions:
	 *
	 * M16: what the broadcast sends.
	 */
	properties[PROP_MULTIBOX_ACTIONS] = g_param_spec_string("multibox-actions", NULL,
		"Input actions the leader broadcasts and members replay, held as long as the leader holds them, "
		"comma separated, '*' patterns allowed (the console, saving, pause and UI clicks never are)",
		"action-bar-1-*,jump,ready-weapon,recast-spell,move-forward,move-backward,strafe-left,strafe-right,"
		"turn-left,turn-right,run", RW_FLAGS);

	/**
	 * LfConfig:multibox-follow-distance:
	 *
	 * M16: how close /follow stays.
	 */
	properties[PROP_MULTIBOX_FOLLOW_DISTANCE] = g_param_spec_double("multibox-follow-distance", NULL,
		"Metres /follow stays behind the member it follows", 1.0, 20.0, 3.0, RW_FLAGS);

	/**
	 * LfConfig:multibox-window-x:
	 *
	 * M16: the window's place (librefall --multibox sets it).
	 */
	properties[PROP_MULTIBOX_WINDOW_X] = g_param_spec_int("multibox-window-x", NULL,
		"The game window's left edge on the desktop when it opens (-1: where the system "
		"puts it; Wayland compositors may ignore it)", -1, 16384, -1, RW_FLAGS);

	/**
	 * LfConfig:multibox-window-y:
	 *
	 * M16: the window's place (librefall --multibox sets it).
	 */
	properties[PROP_MULTIBOX_WINDOW_Y] = g_param_spec_int("multibox-window-y", NULL,
		"The game window's top edge on the desktop when it opens (-1: where the system "
		"puts it)", -1, 16384, -1, RW_FLAGS);

	/**
	 * LfConfig:online-rule-timeout:
	 *
	 * M16 (U16.5): how long a formula the server decides may wait.
	 */
	properties[PROP_ONLINE_RULE_TIMEOUT] = g_param_spec_int("online-rule-timeout", NULL,
		"Milliseconds a formula the realm's mods decide (formula-gold, ...) waits for the "
		"server's value before the game's own value stands; 0 never waits: the question goes "
		"out in the background and its answer serves the next same formula (an answer stands "
		"ten seconds for the same fields; nothing is asked in a realm-run room)", 0, 10000, 0, RW_FLAGS);

	/**
	 * LfConfig:sandbox-enabled:
	 *
	 * tooling lane: run sandboxed (--sandbox).
	 */
	properties[PROP_SANDBOX_ENABLED] = g_param_spec_boolean("sandbox-enabled", NULL,
		"Run sandboxed (--sandbox): once the mods are loaded the game can no longer start "
		"programs, escalate privileges or write anywhere but the save directory and the "
		"saved variables (Landlock + seccomp; online play keeps only its server's port) (tooling lane)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:sandbox-bubblewrap:
	 *
	 * tooling lane: bubblewrap as an outer sandbox layer.
	 */
	properties[PROP_SANDBOX_BUBBLEWRAP] = g_param_spec_enum("sandbox-bubblewrap", NULL,
		"With sandbox.enabled: also run inside bubblewrap (own PID, IPC and, offline, network "
		"namespaces, a read-only root, a private /tmp): never, auto (when bwrap is installed) "
		"or always (refuse to start without it) (tooling lane)",
		LF_TYPE_SANDBOX_BUBBLEWRAP, LF_SANDBOX_BUBBLEWRAP_NEVER, RW_FLAGS);

	/**
	 * LfConfig:sandbox-require-landlock:
	 *
	 * tooling lane: refuse --sandbox on a kernel without Landlock.
	 */
	properties[PROP_SANDBOX_REQUIRE_LANDLOCK] = g_param_spec_boolean("sandbox-require-landlock", NULL,
		"With sandbox.enabled: refuse to start when the kernel has no Landlock (Linux 5.13+, "
		"landlock in lsm=); off, such a kernel gets only no_new_privs and the seccomp filter "
		"and the files are not protected (tooling lane)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:sandbox-write-paths:
	 *
	 * tooling lane: extra directories a sandboxed game may write.
	 */
	properties[PROP_SANDBOX_WRITE_PATHS] = g_param_spec_boxed("sandbox-write-paths", NULL,
		"With sandbox.enabled: extra directories the game may write besides the saves and the "
		"saved variables (e.g. the screenshots directory, ~/.cache/mesa_shader_cache; a relative "
		"path is below the working directory); created when missing (tooling lane)",
		G_TYPE_STRV, RW_FLAGS);

	/**
	 * LfConfig:online-professions:
	 *
	 * M18 (U18.2): while online, gathering goes to the realm.
	 */
	properties[PROP_ONLINE_PROFESSIONS] = g_param_spec_boolean("online-professions", NULL,
		"While online, gathering a node or skinning a body goes to the realm: its server rolls the "
		"yield with your realm professions into your realm materials (off: the game's own professions)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controller-family:
	 *
	 * Which controller family to assume.
	 */
	properties[PROP_CONTROLLER_FAMILY] = g_param_spec_string("controller-family", NULL,
		"The controller family the button glyphs and the preset follow: \"auto\" detects the pad "
		"(Steam Deck, Xbox, PlayStation ids and names), or one of generic, xbox-360, xbox-one, "
		"xbox-series, dualshock4, dualsense, dualsense-edge, switch-pro, steam-controller, "
		"steam-deck, steam-frame to force it (M21)",
		"auto", RW_FLAGS);

	/**
	 * LfConfig:controller-profile:
	 *
	 * The family whose preset the one-click setup applied.
	 */
	properties[PROP_CONTROLLER_PROFILE] = g_param_spec_string("controller-profile", NULL,
		"The controller family whose preset the \"Use controller\" setup applied (null while "
		"none was); the pad's bindings themselves are in the input section, this only records "
		"what applied them (M21)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:controller-offer:
	 *
	 * Offer the setup when a controller first connects.
	 */
	properties[PROP_CONTROLLER_OFFER] = g_param_spec_boolean("controller-offer", NULL,
		"When a controller connects and no controller profile was applied, offer the \"Use "
		"controller\" setup once (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:controller-offered:
	 *
	 * The offer was made.
	 */
	properties[PROP_CONTROLLER_OFFERED] = g_param_spec_boolean("controller-offered", NULL,
		"The \"Use controller\" offer was already shown; it is never made twice (set by the "
		"game, reset it to see the offer again) (M21)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controller-invert-look-y:
	 *
	 * Invert the right stick's vertical look.
	 */
	properties[PROP_CONTROLLER_INVERT_LOOK_Y] = g_param_spec_boolean("controller-invert-look-y", NULL,
		"Invert the right stick's vertical look (push up to look down), apart from camera.invert-y "
		"which is the mouse's (M21)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controller-look-curve:
	 *
	 * Response curve of the right stick.
	 */
	properties[PROP_CONTROLLER_LOOK_CURVE] = g_param_spec_double("controller-look-curve", NULL,
		"Response curve of the right stick's look: 1 is linear (classic), higher bends it so small "
		"leans turn slowly and a full lean still turns at full speed (the lean is raised to this "
		"power) (M21)",
		1.0, 3.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:controller-vibration:
	 *
	 * Rumble the pad on hits.
	 */
	properties[PROP_CONTROLLER_VIBRATION] = g_param_spec_boolean("controller-vibration", NULL,
		"Rumble the controller when you are hit or hit hard, through Linux force feedback (inert "
		"on other systems and for pads Steam Input owns, whose rumble comes from Steam) (M21)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:controller-vibration-strength:
	 *
	 * How strong the rumble is.
	 */
	properties[PROP_CONTROLLER_VIBRATION_STRENGTH] = g_param_spec_double("controller-vibration-strength", NULL,
		"Strength of the rumble, 0.1 .. 1 of the motors' power (needs controller.vibration) (M21)",
		0.1, 1.0, 0.7, RW_FLAGS);

	/**
	 * LfConfig:controller-prompts:
	 *
	 * Button prompts for the pad.
	 */
	properties[PROP_CONTROLLER_PROMPTS] = g_param_spec_boolean("controller-prompts", NULL,
		"Show the pad's button prompts (Select, Back, Tabs) along the bottom while a window is "
		"open and the pad was used last, with the glyph names of the detected controller (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:controller-steam-deck-layout:
	 *
	 * Handheld layout on a Steam Deck.
	 */
	properties[PROP_CONTROLLER_STEAM_DECK_LAYOUT] = g_param_spec_boolean("controller-steam-deck-layout", NULL,
		"On a Steam Deck (SteamDeck=1 or the Deck's DMI name) start at the Deck's own 1280x800 "
		"with a larger HUD text (ui.hud-text-scale 1.25) when video.width, video.height and "
		"ui.hud-text-scale are still at their defaults; set any of them to keep it (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:controller-keyboard-hint:
	 *
	 * Point at the on-screen keyboard.
	 */
	properties[PROP_CONTROLLER_KEYBOARD_HINT] = g_param_spec_boolean("controller-keyboard-hint", NULL,
		"While a text field has the focus and the pad was used last on a Steam Deck, Steam "
		"Controller or Steam Frame, show a hint to open Steam's on-screen keyboard (Steam button "
		"and X) (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:transmog-enabled:
	 *
	 * The appearance collection and transmogrification (M21, U21.2).
	 */
	properties[PROP_TRANSMOG_ENABLED] = g_param_spec_boolean("transmog-enabled", NULL,
		"Appearance collection and transmogrification: every wearable item's look is collected as it "
		"comes into the player's keeping (looted, bought, rewarded, crafted, picked up: selling it "
		"unworn leaves it collected), and tailors and armourers change what an item looks like for "
		"gold; stats never change.  false: no collection, no service, every item shows its own look "
		"(M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:transmog-cost-percent:
	 *
	 * What the service costs, a percentage of the item's classic value.
	 */
	properties[PROP_TRANSMOG_COST_PERCENT] = g_param_spec_int("transmog-cost-percent", NULL,
		"What changing an item's look costs at a tailor or armourer, in percent of that item's value "
		"(at least 5 gold; 0 makes it free; putting the item's own look back is always free) (M21)",
		0, 1000, 10, RW_FLAGS);

	/**
	 * LfConfig:transmog-anywhere:
	 *
	 * The transmog window opens anywhere.
	 */
	properties[PROP_TRANSMOG_ANYWHERE] = g_param_spec_boolean("transmog-anywhere", NULL,
		"The transmog window opens anywhere (its key, lf.transmog.open()), not only at the tailors' "
		"and armourers' counters (M21)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:ui-item-tooltips:
	 *
	 * World of Warcraft style item tooltips (M21, U21.3).
	 */
	properties[PROP_UI_ITEM_TOOLTIPS] = g_param_spec_boolean("ui-item-tooltips", NULL,
		"Show a World of Warcraft style tooltip while the pointer rests on an item in the "
		"inventory, the paper doll, the loot window, shops and the action bars: the name in "
		"its tier colour, slot and kind, damage or armour, material, durability, enchantments, "
		"requirements in red, weight, stack and value, and with the compare key held (Shift, "
		"or the item-tooltip-compare action) the equipped item beside it with green and red "
		"deltas; mods add lines (lf.tooltip); off keeps the classic info box (M21)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:loot-filter-enabled:
	 *
	 * The loot filter.
	 */
	properties[PROP_LOOT_FILTER_ENABLED] = g_param_spec_boolean("loot-filter-enabled", NULL,
		"The loot filter acts on corpses and treasure piles: rules by rarity, value, weight, kind, "
		"material and more take, highlight, hide or leave items (M21; false: Daggerfall's looting)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:loot-filter-profile:
	 *
	 * The loot filter profile.
	 */
	properties[PROP_LOOT_FILTER_PROFILE] = g_param_spec_string("loot-filter-profile", NULL,
		"The loot filter's profile: a file in the loot-filters directory beside config.yaml, or a "
		"preset (classic, hoarder, valuables, rare-and-better) (M21)",
		"classic", RW_FLAGS);

	/**
	 * LfConfig:loot-filter-auto-take:
	 *
	 * Whether "take" rules act on opening.
	 */
	properties[PROP_LOOT_FILTER_AUTO_TAKE] = g_param_spec_boolean("loot-filter-auto-take", NULL,
		"With loot.filter-enabled, items a rule says to take are taken as the container opens "
		"(false: only by take all) (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:photo-directory:
	 *
	 * Where photo mode saves its photos (M21, U21.5).
	 */
	properties[PROP_PHOTO_DIRECTORY] = g_param_spec_string("photo-directory", NULL,
		"The directory photo mode saves its photos in, as PNG files with the camera, lens, time and "
		"weather in their metadata (null: librefall under your pictures directory) (M21)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:photo-freeze-world:
	 *
	 * Photo mode stops the world.
	 */
	properties[PROP_PHOTO_FREEZE_WORLD] = g_param_spec_boolean("photo-freeze-world", NULL,
		"Entering photo mode (the photo-mode action, unbound by default) stops the world while you "
		"frame the shot; off, or in an online session, the world keeps running behind the free "
		"camera (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:photo-hide-hud:
	 *
	 * Photo mode hides the HUD.
	 */
	properties[PROP_PHOTO_HIDE_HUD] = g_param_spec_boolean("photo-hide-hud", NULL,
		"Photo mode starts with the game's HUD hidden (the panel's HUD row shows it again) (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:photo-capture-scale:
	 *
	 * The resolution of a photo.
	 */
	properties[PROP_PHOTO_CAPTURE_SCALE] = g_param_spec_int("photo-capture-scale", NULL,
		"A photo is rendered at this many times the window's width and height (1 to 4; 2 and 4 are "
		"supersampled and smoother; limited to 8192 pixels on the longer side) (M21)",
		1, 4, 2, RW_FLAGS);

	/**
	 * LfConfig:photo-max-distance:
	 *
	 * How far the photo camera may stray from the player.
	 */
	properties[PROP_PHOTO_MAX_DISTANCE] = g_param_spec_double("photo-max-distance", NULL,
		"The photo camera stays within this many metres of the player (0: no limit) (M21)",
		0.0, 100000.0, 60.0, RW_FLAGS);

	/**
	 * LfConfig:photo-collision:
	 *
	 * The photo camera collides with the world.
	 */
	properties[PROP_PHOTO_COLLISION] = g_param_spec_boolean("photo-collision", NULL,
		"The photo camera is stopped by walls and the ground instead of passing through them (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:photo-grid:
	 *
	 * The rule of thirds grid.
	 */
	properties[PROP_PHOTO_GRID] = g_param_spec_boolean("photo-grid", NULL,
		"Photo mode starts with the rule of thirds grid over the view (the panel's Grid row picks "
		"another; a grid is never in the photo) (M21)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:photo-timer:
	 *
	 * The self timer.
	 */
	properties[PROP_PHOTO_TIMER] = g_param_spec_double("photo-timer", NULL,
		"Seconds the photo mode's shutter waits before the photo is taken (0: at once) (M21)",
		0.0, 60.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:ai-climb-ladders:
	 *
	 * The gaps unit (G2): foes and companions climb ladders on their way.
	 */
	properties[PROP_AI_CLIMB_LADDERS] = g_param_spec_boolean("ai-climb-ladders", NULL,
		"Foes and companions climb a dungeon's ladders on their way to a target (ai.navigation navmesh); classic walkers never do",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-companion:
	 *
	 * The gaps unit (G2): a spared revenant that becomes an ally fights
	 * at the player's side in that space.
	 */
	properties[PROP_FOES_REVENANT_COMPANION] = g_param_spec_boolean("foes-revenant-companion", NULL,
		"A spared revenant that becomes your ally fights at your side (a companion with a bot brain) until it falls or you leave the place (off: it leaves at once, as M12)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:steeds-combat:
	 *
	 * The gaps unit (G2): following horses fight and get hurt.
	 */
	properties[PROP_STEEDS_COMBAT] = g_param_spec_boolean("steeds-combat", NULL,
		"Following horses kick the foes near them and are hurt by them; a horse beaten down stops until it mends (off: classic, horses never fight)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-elite-dungeons:
	 *
	 * Elite Dungeons: a share of the dungeons are marked, and in a marked dungeon half of the eligible foes spawn as elites and a fifth as champions whatever foes.elites and foes.champions say (G9)
	 */
	properties[PROP_FOES_ELITE_DUNGEONS] = g_param_spec_boolean("foes-elite-dungeons", NULL,
		"Elite Dungeons: a share of the dungeons are marked, and in a marked dungeon half of the eligible foes spawn as elites and a fifth as champions whatever foes.elites and foes.champions say (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-elite-dungeon-chance:
	 *
	 * Per mille of the dungeons Elite Dungeons marks (a stable draw per dungeon and game) (G9)
	 */
	properties[PROP_FOES_ELITE_DUNGEON_CHANCE] = g_param_spec_int("foes-elite-dungeon-chance", NULL,
		"Per mille of the dungeons Elite Dungeons marks (a stable draw per dungeon and game) (G9)",
		0, 1000, 100, RW_FLAGS);

	/**
	 * LfConfig:loot-curses-bind:
	 *
	 * Curses bind: a cursed piece is revealed the moment it is worn and then cannot be taken off, dropped or swapped out until a temple lifts the curse (G9)
	 */
	properties[PROP_LOOT_CURSES_BIND] = g_param_spec_boolean("loot-curses-bind", NULL,
		"Curses bind: a cursed piece is revealed the moment it is worn and then cannot be taken off, dropped or swapped out until a temple lifts the curse (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-wear:
	 *
	 * Combat wear per blow (Roleplay and Realism equipDamage): a landed blow wears the striker's weapon (a condition point per twelve damage dealt) and the armour piece it struck (a point per six); a piece at zero breaks (G9)
	 */
	properties[PROP_COMBAT_WEAR] = g_param_spec_boolean("combat-wear", NULL,
		"Combat wear per blow (Roleplay and Realism equipDamage): a landed blow wears the striker's weapon (a condition point per twelve damage dealt) and the armour piece it struck (a point per six); a piece at zero breaks (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:economy-loan-per-level:
	 *
	 * Roleplay and Realism: the bank lends this much gold per character level (50000 is the classic rule) (G9)
	 */
	properties[PROP_ECONOMY_LOAN_PER_LEVEL] = g_param_spec_int("economy-loan-per-level", NULL,
		"Roleplay and Realism: the bank lends this much gold per character level (50000 is the classic rule) (G9)",
		1000, 1000000, 50000, RW_FLAGS);

	/**
	 * LfConfig:economy-condition-prices:
	 *
	 * Roleplay and Realism: Items: a worn piece is worth less, bought or sold (a quarter plus three quarters of its condition share), and a poor shop stocks worn pieces (G9)
	 */
	properties[PROP_ECONOMY_CONDITION_PRICES] = g_param_spec_boolean("economy-condition-prices", NULL,
		"Roleplay and Realism: Items: a worn piece is worth less, bought or sold (a quarter plus three quarters of its condition share), and a poor shop stocks worn pieces (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:economy-alchemist-potions:
	 *
	 * Roleplay and Realism: Items: alchemists also keep ready-made potions on the shelf, more in a finer shop (G9)
	 */
	properties[PROP_ECONOMY_ALCHEMIST_POTIONS] = g_param_spec_boolean("economy-alchemist-potions", NULL,
		"Roleplay and Realism: Items: alchemists also keep ready-made potions on the shelf, more in a finer shop (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:supply-stackable-bandages:
	 *
	 * Roleplay and Realism: Items: bandages stack in the pack like arrows (G9)
	 */
	properties[PROP_SUPPLY_STACKABLE_BANDAGES] = g_param_spec_boolean("supply-stackable-bandages", NULL,
		"Roleplay and Realism: Items: bandages stack in the pack like arrows (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:progression-real-use:
	 *
	 * Real use past 100 (Daggerfall Online's law, re-derived): a fighting skill at 100 or more learns only from fights against foes of at least level 4 plus a fifth of the points above 100 (G9)
	 */
	properties[PROP_PROGRESSION_REAL_USE] = g_param_spec_boolean("progression-real-use", NULL,
		"Real use past 100 (Daggerfall Online's law, re-derived): a fighting skill at 100 or more learns only from fights against foes of at least level 4 plus a fifth of the points above 100 (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-tough-dungeons:
	 *
	 * Tougher dungeons past 100 (Daggerfall Online, re-derived): foes spawned in a dungeon have more health and hit harder in step with the best skill the character has past 100, up to double health and a half more damage at 200 (G9)
	 */
	properties[PROP_FOES_TOUGH_DUNGEONS] = g_param_spec_boolean("foes-tough-dungeons", NULL,
		"Tougher dungeons past 100 (Daggerfall Online, re-derived): foes spawned in a dungeon have more health and hit harder in step with the best skill the character has past 100, up to double health and a half more damage at 200 (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:loot-beam-width:
	 *
	 * How wide the loot beams of tiered pieces are: 1 the thin classic beam, up to 5 times as wide (and a little taller) (G9)
	 */
	properties[PROP_LOOT_BEAM_WIDTH] = g_param_spec_double("loot-beam-width", NULL,
		"How wide the loot beams of tiered pieces are: 1 the thin classic beam, up to 5 times as wide (and a little taller) (G9)",
		0.5, 5.0, 1.0, RW_FLAGS);

	/**
	 * LfConfig:combat-enemy-techniques:
	 *
	 * Enemy weapon techniques: with combat.telegraphs, a quarter of a weapon-bearing foe's wound-up blows are a technique of its weapon (a power attack, lunge, sweep or stun bash), with a longer tell and the technique's weight in damage and poise (G9)
	 */
	properties[PROP_COMBAT_ENEMY_TECHNIQUES] = g_param_spec_boolean("combat-enemy-techniques", NULL,
		"Enemy weapon techniques: with combat.telegraphs, a quarter of a weapon-bearing foe's wound-up blows are a technique of its weapon (a power attack, lunge, sweep or stun bash), with a longer tell and the technique's weight in damage and poise (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-revenant-arc:
	 *
	 * The feud's later arc (with foes.revenants): a revenant learns the way the player fought it and meets it better, hides a weakness, makes a last stand under a quarter of its health and strikes a signature blow (G9)
	 */
	properties[PROP_FOES_REVENANT_ARC] = g_param_spec_boolean("foes-revenant-arc", NULL,
		"The feud's later arc (with foes.revenants): a revenant learns the way the player fought it and meets it better, hides a weakness, makes a last stand under a quarter of its health and strikes a signature blow (G9)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:ai-town-watch-indoors:
	 *
	 * With ai.town-watch: the watch also answers monsters inside the town's shops, taverns and houses, coming in at the door (G9)
	 */
	properties[PROP_AI_TOWN_WATCH_INDOORS] = g_param_spec_boolean("ai-town-watch-indoors", NULL,
		"With ai.town-watch: the watch also answers monsters inside the town's shops, taverns and houses, coming in at the door (G9)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:delves-reward-chest:
	 *
	 * A completed delve's rewards (its pieces and gold) lie in a reward chest where the keeper fell, not in the pack (G9)
	 */
	properties[PROP_DELVES_REWARD_CHEST] = g_param_spec_boolean("delves-reward-chest", NULL,
		"A completed delve's rewards (its pieces and gold) lie in a reward chest where the keeper fell, not in the pack (G9)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:delves-hand-made-keepers:
	 *
	 * Each kind of dungeon has its own hand-made delve keeper (a name, powers, weight, and minions it calls at half health) instead of a promoted foe of the delve (G9)
	 */
	properties[PROP_DELVES_HAND_MADE_KEEPERS] = g_param_spec_boolean("delves-hand-made-keepers", NULL,
		"Each kind of dungeon has its own hand-made delve keeper (a name, powers, weight, and minions it calls at half health) instead of a promoted foe of the delve (G9)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:delves-grant-tiers:
	 *
	 * Scripts may raise the best delve tier past the tiers completed (lf.delves.set_best_tier); off, a grant is refused (G9)
	 */
	properties[PROP_DELVES_GRANT_TIERS] = g_param_spec_boolean("delves-grant-tiers", NULL,
		"Scripts may raise the best delve tier past the tiers completed (lf.delves.set_best_tier); off, a grant is refused (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:delves-board-object:
	 *
	 * With delves.enabled: a delve board stands beside a town's first bulletin board and a delve stone beside a dungeon's entrance; activating either opens the delve window (G9)
	 */
	properties[PROP_DELVES_BOARD_OBJECT] = g_param_spec_boolean("delves-board-object", NULL,
		"With delves.enabled: a delve board stands beside a town's first bulletin board and a delve stone beside a dungeon's entrance; activating either opens the delve window (G9)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:travel-ship-ports:
	 *
	 * Roleplay and Realism's ship ports: a ship, hired or owned, sails only from a port town to a port town (G9)
	 */
	properties[PROP_TRAVEL_SHIP_PORTS] = g_param_spec_boolean("travel-ship-ports", NULL,
		"Roleplay and Realism's ship ports: a ship, hired or owned, sails only from a port town to a port town (G9)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:online-datagrams:
	 *
	 * The gaps unit (M16): ask the realm for the room state's DTLS
	 * datagram channel.
	 */
	properties[PROP_ONLINE_DATAGRAMS] = g_param_spec_boolean("online-datagrams", NULL,
		"Ask the realm for the room state over a DTLS datagram channel (UDP) after the log-in; "
		"the TLS stream carries it until the channel is up and again when UDP is blocked or falls silent",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:combat-tab-targeting:
	 *
	 * Tab targeting: a World of Warcraft style target, focus and
	 * auto-attack (`--tab-targeting`).  Off: classic Daggerfall, a swing
	 * strikes whatever is in front.
	 */
	properties[PROP_COMBAT_TAB_TARGETING] = g_param_spec_boolean("combat-tab-targeting", NULL,
		"Tab targeting: left-click selects a foe, a person or a player under the crosshair, Tab cycles the foes in front (Shift+Tab back, Control+Tab friends), right-click auto-attacks the target with Daggerfall's own swings, the side mouse button sets the focus, the target-of-target, macros like /assist and /startattack, spells and arrows aimed at the target; while on, Tab is the target key and the mode wheel moves to keypad 0; off: classic Daggerfall, a swing strikes whatever is in front (--tab-targeting)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-tab-targeting-auto-face:
	 *
	 * Auto-attack turns the player toward the target.
	 */
	properties[PROP_COMBAT_TAB_TARGETING_AUTO_FACE] = g_param_spec_boolean("combat-tab-targeting-auto-face", NULL,
		"While auto-attacking, the view turns toward the target; off: the player keeps the target in front (within 60 degrees) to swing (with combat.tab-targeting)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-tab-targeting-auto-shot:
	 *
	 * Auto-attack with a bow keeps shooting.
	 */
	properties[PROP_COMBAT_TAB_TARGETING_AUTO_SHOT] = g_param_spec_boolean("combat-tab-targeting-auto-shot", NULL,
		"With a bow, auto-attack keeps loosing arrows at the target within 40 metres (each arrow still used up); off: auto-attack only swings melee weapons (with combat.tab-targeting)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:combat-tab-targeting-click-swings:
	 *
	 * The mouse-look mode: the left click always swings.
	 */
	properties[PROP_COMBAT_TAB_TARGETING_CLICK_SWINGS] = g_param_spec_boolean("combat-tab-targeting-click-swings", NULL,
		"Mouse-look mode: the left click always swings as in classic Daggerfall and never selects; targets come from Tab, the right click and macros (with combat.tab-targeting)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:wallet-bank-vault:
	 *
	 * Banks keep a vault of items (the gaps unit, G4).
	 */
	properties[PROP_WALLET_BANK_VAULT] = g_param_spec_boolean("wallet-bank-vault", NULL,
		"Every region's bank keeps a vault of up to 40 items for the player, put in and taken out at "
		"the bank's window (Daggerfall's banks keep gold and letters of credit only; what is in a vault "
		"can always be taken out, also with this off) (the gaps unit)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-billboard-shadows:
	 *
	 * Trees, flats and actors in the shadow maps.
	 */
	properties[PROP_VIDEO_BILLBOARD_SHADOWS] = g_param_spec_boolean("video-billboard-shadows", NULL,
		"Trees, flats and actors cast and receive the sun's shadows and the clouds' shadows "
		"(with video.shadows on; the quads stand upright facing the light) (gaps G8)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:video-sharpen:
	 *
	 * The contrast-adaptive sharpening pass.
	 */
	properties[PROP_VIDEO_SHARPEN] = g_param_spec_double("video-sharpen", NULL,
		"Strength of the contrast-adaptive sharpening pass over the 3D view, 0 (off) to 1; it "
		"pays back the softness of video.render-scale below 1 and leaves flat areas and "
		"full-range edges alone (gaps G8)",
		0.0, 1.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:audio-occlusion:
	 *
	 * Sounds behind walls are muffled.
	 */
	properties[PROP_AUDIO_OCCLUSION] = g_param_spec_boolean("audio-occlusion", NULL,
		"Positional sound effects behind walls are muffled and quieter, per voice (one wall: a "
		"low-passed copy at 0.65 of the volume; two or more: a duller copy at 0.4), decided when "
		"the voice starts; needs audio.positional-sfx (gaps G8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-sky-cloud-volume:
	 *
	 * The clouds raymarched as a volume.
	 */
	properties[PROP_VIDEO_SKY_CLOUD_VOLUME] = g_param_spec_boolean("video-sky-cloud-volume", NULL,
		"Draw the clouds as a raymarched volume (twelve samples through the deck along the eye ray, "
		"Beer's-law absorption, sun shading) instead of stacked slices; needs video.sky-clouds "
		"(gaps G8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-river-beds:
	 *
	 * River beds cut into the landforms.
	 */
	properties[PROP_VIDEO_RIVER_BEDS] = g_param_spec_double("video-river-beds", NULL,
		"Depth in metres of the river beds cut into the land along meandering lines (0: none), "
		"filled with water to a little over their middle; applies from the next game or load, "
		"as video.landforms does; roads on hillsides are cut into benches whenever video.landforms is on (gaps G8)",
		0.0, 40.0, 0.0, RW_FLAGS);

	/**
	 * LfConfig:travel-streams:
	 *
	 * Streams generated from the map and painted into the terrain (gaps G8).
	 */
	properties[PROP_TRAVEL_STREAMS] = g_param_spec_boolean("travel-streams", NULL,
		"Streams running from the uplands down to the sea, generated from the map's heights and "
		"painted into the terrain as water in a shallow bed (Basic Roads' streams; applies from "
		"the next game or load) (gaps G8)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:dfmod-vorbis-setups:
	 *
	 * Where the Vorbis setup headers of .dfmod AudioClips are (gaps G8).
	 */
	properties[PROP_DFMOD_VORBIS_SETUPS] = g_param_spec_string("dfmod-vorbis-setups", NULL,
		"A directory of Vorbis setup headers (setup_XXXXXXXX.bin, named by their CRC-32) that "
		"Vorbis AudioClips in .dfmod bundles are rebuilt with; FMOD keeps only the header's CRC "
		"(null: <your data directory>/librefall/vorbis-setups) (gaps G8)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:photo-format:
	 *
	 * The file a photo is saved as.
	 */
	properties[PROP_PHOTO_FORMAT] = g_param_spec_enum("photo-format", NULL,
		"The file a photo is saved as: png (lossless, always there), jpeg or webp (smaller; need libjpeg / "
		"libwebp at build time, else the PNG is kept); the photo's text entries go along (gaps)",
		LF_TYPE_PHOTO_FORMAT, LF_PHOTO_FORMAT_PNG, RW_FLAGS);

	/**
	 * LfConfig:photo-quality:
	 *
	 * The JPEG and WebP quality.
	 */
	properties[PROP_PHOTO_QUALITY] = g_param_spec_int("photo-quality", NULL,
		"The quality of a JPEG or WebP photo, 1 (smallest) .. 100 (best) (gaps)",
		1, 100, 92, RW_FLAGS);

	/**
	 * LfConfig:video-aspect-correct-ui:
	 *
	 * The HUD and windows at 4:3 with pixels 1.2 tall too.
	 */
	properties[PROP_VIDEO_ASPECT_CORRECT_UI] = g_param_spec_boolean("video-aspect-correct-ui", NULL,
		"With video.aspect-correct, the HUD and the windows go into the same 4:3 rectangle, their "
		"pixels 1.2 times as tall as wide (the classic art as a 1990s monitor showed it), the pointer "
		"mapped along (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-cracks:
	 *
	 * The free climb's crack scan.
	 */
	properties[PROP_ENH_PARKOUR_CRACKS] = g_param_spec_boolean("enhancements-parkour-cracks", NULL,
		"With the free climb, a hand in a crack (a seam or a recess in the face, an inside corner) rests the "
		"grip and climbs a little faster (Parkour-Arc's crack scans) (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-eave-shimmy:
	 *
	 * The shimmy along an eave.
	 */
	properties[PROP_ENH_PARKOUR_EAVE_SHIMMY] = g_param_spec_boolean("enhancements-parkour-eave-shimmy", NULL,
		"Hanging from an eave, Left and Right shimmy along its edge (up and down a rake) until it ends (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:enhancements-parkour-wall-run:
	 *
	 * The wall run.
	 */
	properties[PROP_ENH_PARKOUR_WALL_RUN] = g_param_spec_boolean("enhancements-parkour-wall-run", NULL,
		"A running jump beside a wall, Jump and Forward held, runs on along the wall for 0.6 .. 1.4 s by "
		"Jumping; Jump kicks off it (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:law-fence-markup:
	 *
	 * What a fence asks for its stock.
	 */
	properties[PROP_LAW_FENCE_MARKUP] = g_param_spec_int("law-fence-markup", NULL,
		"A fence sells the stolen goods it bought for this percent of what it paid (gaps)",
		100, 1000, 200, RW_FLAGS);

	/**
	 * LfConfig:hunts-dungeon-lairs:
	 *
	 * Prey lair in dungeons.
	 */
	properties[PROP_HUNTS_DUNGEON_LAIRS] = g_param_spec_boolean("hunts-dungeon-lairs", NULL,
		"A prey whose lair lies within two map pixels of a dungeon lairs in it: revealed, the lair is the dungeon, "
		"and the prey waits deep inside (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:worldquests-dungeon-rescues:
	 *
	 * Captives held in dungeons.
	 */
	properties[PROP_WORLDQUESTS_DUNGEON_RESCUES] = g_param_spec_boolean("worldquests-dungeon-rescues", NULL,
		"A rescue rolls in one of the region's dungeons: the captive and the guards wait deep inside it, taken up "
		"on entering (gaps)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:control-enabled:
	 *
	 * The control socket in a windowed game (M22, U22.1).
	 */
	properties[PROP_CONTROL_ENABLED] = g_param_spec_boolean("control-enabled", NULL,
		"Open the control socket ($XDG_RUNTIME_DIR/librefall/<instance>.sock: librefallctl, agents, MCP) in a "
		"windowed game too; a --headless game always opens it unless --no-control (M22)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:control-token:
	 *
	 * A secret the control socket's clients must give.
	 */
	properties[PROP_CONTROL_TOKEN] = g_param_spec_string("control-token", NULL,
		"A secret every control connection must give first (auth TOKEN; librefallctl --token or "
		"LIBREFALL_CONTROL_TOKEN); null: the socket's owner-only permissions are the only check (M22)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:control-instance:
	 *
	 * The control socket's instance name.
	 */
	properties[PROP_CONTROL_INSTANCE] = g_param_spec_string("control-instance", NULL,
		"The instance's name, the control socket's file name (librefallctl -i NAME); null: the --profile "
		"name, else pid-<pid> (M22)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:autoplay-radius:
	 *
	 * How far autoplay hunts.
	 */
	properties[PROP_AUTOPLAY_RADIUS] = g_param_spec_double("autoplay-radius", NULL,
		"Metres around the player within which autoplay's grind and hunt fight foes, and how far grind "
		"wanders from where it started (M22) [4 .. 500]",
		4.0, 500.0, 40.0, RW_FLAGS);

	/**
	 * LfConfig:autoplay-rest-below:
	 *
	 * When autoplay rests.
	 */
	properties[PROP_AUTOPLAY_REST_BELOW] = g_param_spec_int("autoplay-rest-below", NULL,
		"Autoplay rests until healed when health falls below this percent and no foe is within 20 metres; "
		"0 never rests (M22) [0 .. 100]",
		0, 100, 40, RW_FLAGS);

	/**
	 * LfConfig:autoplay-max-minutes:
	 *
	 * How long autoplay runs.
	 */
	properties[PROP_AUTOPLAY_MAX_MINUTES] = g_param_spec_int("autoplay-max-minutes", NULL,
		"Autoplay stops after this many minutes of simulation (real minutes at time-scale 1); 0: no limit "
		"(M22) [0 .. 100000]",
		0, 100000, 0, RW_FLAGS);

	/**
	 * LfConfig:autoplay-max-deaths:
	 *
	 * How often autoplay comes back from a death.
	 */
	properties[PROP_AUTOPLAY_MAX_DEATHS] = g_param_spec_int("autoplay-max-deaths", NULL,
		"With death.mode respawn or spirit, autoplay brings the player back and goes on this many times; a "
		"death more (and any death with death.mode classic) stops it (M22) [0 .. 1000]",
		0, 1000, 0, RW_FLAGS);

	/**
	 * LfConfig:brain-provider:
	 *
	 * M24: the decision model the brain asks (lrg_decider_new()).
	 */
	properties[PROP_BRAIN_PROVIDER] = g_param_spec_string("brain-provider", NULL,
		"The decision model the brain asks (M24): typesafe (TypeSafe's Jev; jev is the same), ollama, "
		"laya, or auto (Jev when TYPESAFE_API_KEY is set, else Ollama)",
		"auto", RW_FLAGS);

	/**
	 * LfConfig:brain-model:
	 *
	 * M24: the model of the provider.
	 */
	properties[PROP_BRAIN_MODEL] = g_param_spec_string("brain-model", NULL,
		"The provider's model (jev-latest, jev-1.14.0, tev1, ...); empty: the provider's default (M24)",
		"", RW_FLAGS);

	/**
	 * LfConfig:brain-journal:
	 *
	 * M24: where the brain writes its questions and answers.
	 */
	properties[PROP_BRAIN_JOURNAL] = g_param_spec_string("brain-journal", NULL,
		"A JSON-lines file every question the brain asks and its answer are appended to (the training "
		"journal, docs/brain/training.org); empty: $XDG_STATE_HOME/librefall/brain.jsonl, none: no "
		"journal (M24)",
		"", RW_FLAGS);

	/**
	 * LfConfig:brain-goal:
	 *
	 * M24: what the brain plays for when started without a goal.
	 */
	properties[PROP_BRAIN_GOAL] = g_param_spec_string("brain-goal", NULL,
		"What the brain plays for when it starts without one (docs/brain/goals.org): play, opening, "
		"guild:NAME, daedra:NAME, mainquest, ending:NAME (M24)",
		"play", RW_FLAGS);

	/**
	 * LfConfig:brain-think-seconds:
	 *
	 * M24: how often the brain thinks.
	 */
	properties[PROP_BRAIN_THINK_SECONDS] = g_param_spec_double("brain-think-seconds", NULL,
		"Game seconds between two of the brain's decisions while nothing it started is running (M24) "
		"[0.05 .. 10]",
		0.05, 10.0, 0.25, RW_FLAGS);

	/**
	 * LfConfig:brain-answer-timeout:
	 *
	 * M24: how long the brain waits for an answer it needs.
	 */
	properties[PROP_BRAIN_ANSWER_TIMEOUT] = g_param_spec_int("brain-answer-timeout", NULL,
		"Real seconds the brain holds the game for an answer it needs before it goes on without it "
		"(M24) [1 .. 600]",
		1, 600, 60, RW_FLAGS);

	/**
	 * LfConfig:brain-replay:
	 *
	 * M24: a journal the brain answers from instead of a model.
	 */
	properties[PROP_BRAIN_REPLAY] = g_param_spec_string("brain-replay", NULL,
		"A brain journal the brain answers every question from instead of asking a model (a replay of a "
		"tuned run: make test-brain-replay); empty: ask the model (M24)",
		"", RW_FLAGS);

	/**
	 * LfConfig:multibox-box:
	 *
	 * M22 (U22.3): the box number a `--multibox` launch gave this client.
	 */
	properties[PROP_MULTIBOX_BOX] = g_param_spec_int("multibox-box", NULL,
		"The box number librefall --multibox gave this client (it connects to the launcher's box "
		"controller: its slot, render scale, frame rate cap, label and /box commands); 0: not a box",
		0, 10, 0, RW_FLAGS);

	/**
	 * LfConfig:multibox-layout:
	 *
	 * M22 (U22.3): the multibox layout.
	 */
	properties[PROP_MULTIBOX_LAYOUT] = g_param_spec_string("multibox-layout", NULL,
		"The multibox layout of a --multibox launch: auto (chosen by the main output's resolution and "
		"aspect ratio) or a layout's name (tall-16x18, wide-16x9, ultrawide-21x9, superwide-32x9, "
		"dual-monitor, fallback, or one of multibox-layouts/*.yaml in the configuration directory)",
		"auto", RW_FLAGS);

	/**
	 * LfConfig:multibox-placement:
	 *
	 * M22 (U22.3): how box windows are placed.
	 */
	properties[PROP_MULTIBOX_PLACEMENT] = g_param_spec_string("multibox-placement", NULL,
		"How a --multibox launch places its windows: auto (gowl when its IPC socket answers, else sway "
		"through swaymsg, else none), gowl, sway, or none (each client sizes, and where the system "
		"allows moves, its own window)",
		"auto", RW_FLAGS);

	/**
	 * LfConfig:multibox-output:
	 *
	 * M22 (U22.3): the output the main box goes on.
	 */
	properties[PROP_MULTIBOX_OUTPUT] = g_param_spec_string("multibox-output", NULL,
		"The output (monitor) the main box's window goes on, by name (DP-1); empty: the focused one",
		"", RW_FLAGS);

	/**
	 * LfConfig:multibox-screen:
	 *
	 * M22 (U22.3): the screen without a compositor protocol.
	 */
	properties[PROP_MULTIBOX_SCREEN] = g_param_spec_string("multibox-screen", NULL,
		"The screen size a --multibox launch lays out on when no compositor tells it (placement none): "
		"WIDTHxHEIGHT, or several joined by commas for monitors side by side; empty: 1920x1080",
		"", RW_FLAGS);

	/**
	 * LfConfig:multibox-tag:
	 *
	 * M22 (U22.3): the gowl tag of the box windows.
	 */
	properties[PROP_MULTIBOX_TAG] = g_param_spec_int("multibox-tag", NULL,
		"The gowl tag (workspace) the box windows are put on; 0: the tags their output shows",
		0, 31, 0, RW_FLAGS);

	/**
	 * LfConfig:multibox-keep-placed:
	 *
	 * M22 (U22.3): put moved box windows back.
	 */
	properties[PROP_MULTIBOX_KEEP_PLACED] = g_param_spec_boolean("multibox-keep-placed", NULL,
		"Under gowl, a box window moved or resized out of its slot is put back (once per new place: a "
		"window that cannot take its size is left alone)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:multibox-focus-follows-main:
	 *
	 * M22 (U22.3): the focus goes to the new main box.
	 */
	properties[PROP_MULTIBOX_FOCUS_FOLLOWS_MAIN] = g_param_spec_boolean("multibox-focus-follows-main", NULL,
		"Making a box the main one (/box main N) gives its window the keyboard focus",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:multibox-main-follows-focus:
	 *
	 * M22 (U22.3): the focused box becomes main.
	 */
	properties[PROP_MULTIBOX_MAIN_FOLLOWS_FOCUS] = g_param_spec_boolean("multibox-main-follows-focus", NULL,
		"A box whose window gets the keyboard focus (a click, the compositor's keys, /box focus N) "
		"swaps into the main slot",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:multibox-round-robin:
	 *
	 * M22 (U22.3): broadcast presses go to one box at a time.
	 */
	properties[PROP_MULTIBOX_ROUND_ROBIN] = g_param_spec_boolean("multibox-round-robin", NULL,
		"Each broadcast key press goes to the next box in turn instead of every box (held keys such as "
		"movement still go to all); /box round-robin on or off switches it while playing",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:multibox-key-groups:
	 *
	 * M22 (U22.3): named groups of broadcast actions.
	 */
	properties[PROP_MULTIBOX_KEY_GROUPS] = g_param_spec_string("multibox-key-groups", NULL,
		"Named groups of broadcast actions that /box broadcast on or off GROUP switches one at a time: "
		"NAME=pattern,pattern;NAME=... ('*' patterns allowed)",
		"movement=move-*,strafe-*,turn-*,jump,run;bars=action-bar-*;combat=ready-weapon,recast-spell",
		RW_FLAGS);

	/**
	 * LfConfig:multibox-labels:
	 *
	 * M22 (U22.3): the box overlay.
	 */
	properties[PROP_MULTIBOX_LABELS] = g_param_spec_boolean("multibox-labels", NULL,
		"A box client of a --multibox launch shows its box number and character name in a corner of "
		"its window (the main box's highlighted)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:multibox-restore-slots:
	 *
	 * M22 (U22.3): seat the boxes as last saved.
	 */
	properties[PROP_MULTIBOX_RESTORE_SLOTS] = g_param_spec_boolean("multibox-restore-slots", NULL,
		"A --multibox launch seats its boxes as /box save last left them (which character in which "
		"slot, the layout, the labels)",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:multibox-compositor-spawn:
	 *
	 * M22 (U22.3): the compositor starts the boxes.
	 */
	properties[PROP_MULTIBOX_COMPOSITOR_SPAWN] = g_param_spec_boolean("multibox-compositor-spawn", NULL,
		"Under gowl a --multibox launch has the compositor start each box (gowl's spawn), so its window "
		"opens floating in its slot with no tiled first frame; off, or where the compositor cannot, the "
		"launcher starts them itself",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:multibox-control:
	 *
	 * M22 (U22.3): each box's control socket.
	 */
	properties[PROP_MULTIBOX_CONTROL] = g_param_spec_boolean("multibox-control", NULL,
		"A --multibox launch opens each box's control socket (control.enabled, control.instance = its "
		"profile), so librefallctl -i box-3 reaches box 3",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-world-of-daggerfall:
	 *
	 * Require the player's World of Daggerfall files (M23).
	 */
	properties[PROP_WORLD_PACK_WORLD_OF_DAGGERFALL] = g_param_spec_boolean(
		"world-pack-world-of-daggerfall", NULL,
		"Require the player's World of Daggerfall files (wilderness rocks, mountains, docks, camps, "
		"forts, towers, ruins, shrines) in the loose world-data directory or a mounted .dfmod; "
		"session start fails when the switch is on and those files are absent (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-beautiful-cities:
	 *
	 * Require the player's Beautiful Cities files, and the packs that
	 * layout is built on (M23).
	 */
	properties[PROP_WORLD_PACK_BEAUTIFUL_CITIES] = g_param_spec_boolean(
		"world-pack-beautiful-cities", NULL,
		"Require the player's Beautiful Cities files and the packs that layout needs (the RMB "
		"Resource Pack, Fixed Desert Architecture, Daggerfall Expanded Textures, DET Harvestable "
		"Crops, Rosy's Resources, New Paintings and Windmills, which this turns on); Visitable "
		"Crypts and Town Graveyard Dungeons are refused (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-beautiful-villages:
	 *
	 * Require the player's Beautiful Villages files (M23).
	 */
	properties[PROP_WORLD_PACK_BEAUTIFUL_VILLAGES] = g_param_spec_boolean(
		"world-pack-beautiful-villages", NULL,
		"Require the player's Beautiful Villages files in the loose world-data directory or a "
		"mounted .dfmod (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-windmills:
	 *
	 * Require the player's Windmills files (M23).
	 */
	properties[PROP_WORLD_PACK_WINDMILLS] = g_param_spec_boolean(
		"world-pack-windmills", NULL,
		"Require the player's Windmills files; Beautiful Cities turns this on itself (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-fishguard:
	 *
	 * Require the player's Fishguard files (M23).
	 */
	properties[PROP_WORLD_PACK_FISHGUARD] = g_param_spec_boolean(
		"world-pack-fishguard", NULL,
		"Require the player's Fishguard files (the Betony settlement) in the loose world-data "
		"directory or a mounted .dfmod (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:world-pack-dream:
	 *
	 * Require the player's DREAM files.  Nothing of that pack is shipped.
	 */
	properties[PROP_WORLD_PACK_DREAM] = g_param_spec_boolean(
		"world-pack-dream", NULL,
		"Use the player's DREAM files (King of Worms' texture pack) when they are in the loose "
		"world-data directory, a mounted .dfmod or assets.dir. On by default: a missing pack does "
		"not stop the session, and off leaves an installed copy unmounted. Nothing of the pack is "
		"shipped",
		TRUE, RW_FLAGS);

	/**
	 * LfConfig:world-dungeon-exteriors:
	 *
	 * How a dungeon's exterior block is chosen (M23).
	 */
	properties[PROP_WORLD_DUNGEON_EXTERIORS] = g_param_spec_enum(
		"world-dungeon-exteriors", NULL,
		"How a dungeon's exterior is chosen: classic (the block the map stored) or matched (a block "
		"of the game's own set that agrees with the dungeon's type and name; Privateer's Hold is "
		"unchanged, and a ship does not draw the Mantellan Crux entrance). Applied as the location "
		"is built, not saved (M23)",
		LF_TYPE_DUNGEON_EXTERIOR_MODE, LF_DUNGEON_EXTERIOR_MODE_CLASSIC, RW_FLAGS);

	/**
	 * LfConfig:combat-dramatic-deaths:
	 *
	 * A killing blow waits until the body has stopped (M23).
	 */
	properties[PROP_COMBAT_DRAMATIC_DEATHS] = g_param_spec_boolean(
		"combat-dramatic-deaths", NULL,
		"A killed enemy stays up until its knockback is spent and the body has stopped, then "
		"becomes the usual lootable corpse; a flying enemy falls first. Off, the corpse appears "
		"on the blow. A save during the fall stores the enemy still alive (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:video-blood-fall:
	 *
	 * Damage-scaled blood, ceiling drips and overkill (M23).
	 */
	properties[PROP_VIDEO_BLOOD_FALL] = g_param_spec_boolean(
		"video-blood-fall", NULL,
		"On top of video.blood-decals (or with that option off): a floor pool that grows with the "
		"blow, a drip from the ceiling, and extra pools when the blow was more than the health "
		"left. Generated splats, no texture (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:living-farm-raids:
	 *
	 * Entering a farm rolls a recruiting visit or a raid (M23).
	 */
	properties[PROP_LIVING_FARM_RAIDS] = g_param_spec_boolean(
		"living-farm-raids", NULL,
		"On, entering a farm rolls a bandit party that recruits a criminal, or a raid a "
		"non-criminal defends (bandits, orcs or a giant). Losing shuts that farm's doors and "
		"is remembered in the farms save section. Off, farms are unchanged and town raids are "
		"untouched (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-expansion:
	 *
	 * Load an enemy pack's new enemies, changes and encounter tables (M23).
	 */
	properties[PROP_FOES_EXPANSION] = g_param_spec_boolean(
		"foes-expansion", NULL,
		"On, an installed enemy pack (Daggerfall Enemy Expansion) adds its new monsters and "
		"classes with their own sprites, changes the classic enemies it changes and replaces "
		"the random encounter tables; an enemy whose sprites are missing is left out. Off, the "
		"classic enemies and tables are unchanged (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:foes-expansion-path:
	 *
	 * An enemy pack unpacked in Daggerfall Unity's layout (M23).
	 */
	properties[PROP_FOES_EXPANSION_PATH] = g_param_spec_string(
		"foes-expansion-path", NULL,
		"Directory of an enemy pack in Daggerfall Unity's layout (Text/ definitions, Textures/ "
		"sprites; what lf-dump dfmod --out writes), used instead of the installed pack. Empty, "
		"with foes.expansion on, uses the installed enemy-expansion pack or a mounted bundle, "
		"and warns once when there is none. A path that is set and missing or not a directory "
		"is an error at session start when the option is on (M23)",
		"", RW_FLAGS);

	/**
	 * LfConfig:look-animal-frames:
	 *
	 * Directory of frames that overlay the passive animals (M23).
	 */
	properties[PROP_LOOK_ANIMAL_FRAMES] = g_param_spec_string(
		"look-animal-frames", NULL,
		"Directory of frames for horse, dog, pig, cow, cat, camel and seagull "
		"(Textures/201_<record>-<frame>.png), overlaid over the game's sprites and any mounted "
		"pack, as many frames as it holds. Empty uses the installed reanimated-animals pack, "
		"else the game's sprites. A path that is set and missing or not a directory is an "
		"error at session start (M23)",
		"", RW_FLAGS);

	/**
	 * LfConfig:travel-airships:
	 *
	 * A shipwright in each major city sells one flyable airship (M23).
	 */
	properties[PROP_TRAVEL_AIRSHIPS] = g_param_spec_boolean(
		"travel-airships", NULL,
		"On, a shipwright in Daggerfall, Wayrest and Sentinel sells one flyable airship, and a "
		"charter desk sells a passage. Choosing a destination on the travel map while aboard "
		"flies there in real time on a walkable deck. Off, there is no airship (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:travel-air-traffic:
	 *
	 * Other airships cross the bay and cannot be boarded (M23).
	 */
	properties[PROP_TRAVEL_AIR_TRAFFIC] = g_param_spec_boolean(
		"travel-air-traffic", NULL,
		"On, other airships cross the bay. They cannot be boarded. Off, none are drawn (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-drafty-doors:
	 *
	 * A hand-opened dungeon door lets in a quiet wind (M23).
	 */
	properties[PROP_AUDIO_DRAFTY_DOORS] = g_param_spec_boolean(
		"audio-drafty-doors", NULL,
		"On, a dungeon door opened by hand plays a quiet wind from the game's clips while you "
		"are in range. A door opened by a lever or a switch stays silent. Off, no wind (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:audio-drafty-volume:
	 *
	 * Volume of that wind at the door (M23).
	 */
	properties[PROP_AUDIO_DRAFTY_VOLUME] = g_param_spec_double(
		"audio-drafty-volume", NULL,
		"Volume of the wind at a hand-opened dungeon door, before distance (M23)",
		0.0, 1.0, 0.2, RW_FLAGS);

	/**
	 * LfConfig:audio-drafty-distance:
	 *
	 * Metres at which the wind falls silent (M23).
	 */
	properties[PROP_AUDIO_DRAFTY_DISTANCE] = g_param_spec_double(
		"audio-drafty-distance", NULL,
		"Metres from a hand-opened dungeon door at which its wind falls silent (M23)",
		0.0, 64.0, 8.0, RW_FLAGS);

	/**
	 * LfConfig:audio-drafty-pitch:
	 *
	 * Pitch a looped wind would use (M23).
	 */
	properties[PROP_AUDIO_DRAFTY_PITCH] = g_param_spec_double(
		"audio-drafty-pitch", NULL,
		"Pitch of the dungeon-door wind. The one-shot request cannot take a pitch; this is the "
		"value a looped wind would use (M23)",
		0.5, 2.0, 0.85, RW_FLAGS);

	/**
	 * LfConfig:rest-sit:
	 *
	 * Activate on a chair, bench or stool sits (M23).
	 */
	properties[PROP_REST_SIT] = g_param_spec_boolean(
		"rest-sit", NULL,
		"On, Activate on a chair, bench or stool sits (the motor stops and the camera drops) "
		"and Activate again stands. A throne that is part of the castle model is not a seat. "
		"Off, Activate does not sit (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:rest-sit-only:
	 *
	 * The rest key does nothing unless seated (M23).
	 */
	properties[PROP_REST_SIT_ONLY] = g_param_spec_boolean(
		"rest-sit-only", NULL,
		"On, the rest key and a rest request do nothing unless you are seated; sitting is what "
		"starts a loiter. Off, rest works as usual (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:rest-sit-menu:
	 *
	 * Sitting opens the rest window once (M23).
	 */
	properties[PROP_REST_SIT_MENU] = g_param_spec_boolean(
		"rest-sit-menu", NULL,
		"On, the rest window opens when you sit. Off, sitting does not open it (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:rest-sit-fatigue:
	 *
	 * Seated, fatigue recovers at our rate (M23).
	 */
	properties[PROP_REST_SIT_FATIGUE] = g_param_spec_boolean(
		"rest-sit-fatigue", NULL,
		"On, sitting recovers 64 classic fatigue units a second, clamped to the maximum. Off, "
		"sitting does not recover fatigue (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:items-chalk:
	 *
	 * General stores stock a piece of chalk (M23).
	 */
	properties[PROP_ITEMS_CHALK] = g_param_spec_boolean(
		"items-chalk", NULL,
		"On, general stores stock a piece of chalk, and the unbound chalk-place and chalk-remove "
		"actions mark or clear the dungeon floor. Marks are saved per interior and drawn on the "
		"3D automap. Off, no chalk is stocked and a mark is refused (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:guilds-bards:
	 *
	 * Perform for pay, and take a singer's jobs (M23).
	 */
	properties[PROP_GUILDS_BARDS] = g_param_spec_boolean(
		"guilds-bards", NULL,
		"On, a performance in a tavern or the street pays from Personality and plays an unused "
		"song, and a joined singer is offered jobs on the journal. Off, a performance pays nothing "
		"and joining is refused (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:rules-skulduggery:
	 *
	 * Lockpicking, pickpocket and stealth use skill and attributes (M23).
	 */
	properties[PROP_RULES_SKULDUGGERY] = g_param_spec_boolean(
		"rules-skulduggery", NULL,
		"On, lockpicking, pickpocket and stealth ignore level and use the skill plus attributes, "
		"stealth trains while sneaking, a locked shop at night is a stealth roll, a house container "
		"take is a pickpocket roll, house loot follows building quality and Luck, and a fence sells five "
		"tools. Off, the classic formulas stand and the fence sells only stolen goods (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:quests-little-events:
	 *
	 * Small outdoor events, and one week in a city (M23).
	 */
	properties[PROP_QUESTS_LITTLE_EVENTS] = g_param_spec_boolean(
		"quests-little-events", NULL,
		"On, a city, hamlet or village can start a short outdoor event from the weather every "
		"9 to 14 hours, and from level 5 one city in the region can shut its lanes for a week. "
		"Off, neither starts (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:quests-courier:
	 *
	 * A printer in one city, and a sheet written from the living world (M23).
	 */
	properties[PROP_QUESTS_COURIER] = g_param_spec_boolean(
		"quests-courier", NULL,
		"On, the printer in Daggerfall sells a press pass, four jobs run in order, seven side jobs "
		"do not, and an issue is written from a raid, a guild rank and a voyage. Off, the printer "
		"sells nothing and no issue is written (M23)",
		FALSE, RW_FLAGS);

	/**
	 * LfConfig:assets-dir:
	 *
	 * Where --fetch-assets and --install-asset put the asset packs, and
	 * where the loaders look for them.
	 */
	properties[PROP_ASSETS_DIR] = g_param_spec_string("assets-dir", NULL,
		"The directory of downloaded asset packs, one subdirectory per pack id; --fetch-assets "
		"and --install-asset write there, and the .dfmod, world-data, world-pack, enemy and "
		"animal loaders read it (null: $XDG_DATA_HOME/librefall/assets; --assets-dir)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:assets-nexus-key-file:
	 *
	 * The file holding the player's Nexus Mods API key.
	 */
	properties[PROP_ASSETS_NEXUS_KEY_FILE] = g_param_spec_string("assets-nexus-key-file", NULL,
		"The file whose first line is your Nexus Mods API key (chmod 600 it); $NEXUS_API_KEY "
		"wins over it (null: $XDG_CONFIG_HOME/librefall/nexus-api-key)",
		NULL, RW_FLAGS);

	/**
	 * LfConfig:assets-nexus-url:
	 *
	 * The Nexus Mods API the packs are fetched through.
	 */
	properties[PROP_ASSETS_NEXUS_URL] = g_param_spec_string("assets-nexus-url", NULL,
		"The Nexus Mods API base URL --fetch-assets and --install-asset nxm:// talk to "
		"(tests and mirrors)",
		"https://api.nexusmods.com", RW_FLAGS);

	g_object_class_install_properties(object_class, N_PROPS, properties);

	/* LfConfig::binding-changed (documented in lf-config.h) */
	signals[SIGNAL_BINDING_CHANGED] = g_signal_new("binding-changed",
		G_TYPE_FROM_CLASS(klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
lf_config_init(LfConfig *self)
{
	guint i;

	/* every value starts at its schema default */
	for (i = 1; i < N_PROPS; i++) {
		g_value_init(&self->values[i], G_PARAM_SPEC_VALUE_TYPE(properties[i]));
		g_param_value_set_default(properties[i], &self->values[i]);
	}

	self->bindings = new_bindings_table();
	for (i = 0; i < G_N_ELEMENTS(default_bindings); i++) {
		g_hash_table_insert(self->bindings,
		                    g_strdup(default_bindings[i].action),
		                    g_strdupv((gchar **)default_bindings[i].keys));
	}

	self->features = new_features_table();
}

/* --- construction --- */

LfConfig *
lf_config_new(void)
{
	return (LfConfig *)g_object_new(LF_TYPE_CONFIG, NULL);
}

LfConfig *
lf_config_get_default(void)
{
	static LfConfig *default_config = NULL;

	/* process lifetime, shared with the C config */
	if (g_once_init_enter_pointer(&default_config))
		g_once_init_leave_pointer(&default_config, lf_config_new());

	return default_config;
}

static void
copy_tables(
	LfConfig *dst,
	LfConfig *src
){
	GHashTableIter iter;
	gpointer key;
	gpointer data;

	g_hash_table_remove_all(dst->bindings);
	g_hash_table_iter_init(&iter, src->bindings);
	while (g_hash_table_iter_next(&iter, &key, &data))
		g_hash_table_insert(dst->bindings, g_strdup((const gchar *)key),
		                    g_strdupv((gchar **)data));

	g_hash_table_remove_all(dst->features);
	g_hash_table_iter_init(&iter, src->features);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		FeatureEntry *from;
		FeatureEntry *to;
		GHashTableIter opt_iter;
		gpointer opt_key;
		gpointer opt_value;

		from = (FeatureEntry *)data;
		to = feature_entry_new();
		to->enabled = from->enabled;
		g_hash_table_iter_init(&opt_iter, from->options);
		while (g_hash_table_iter_next(&opt_iter, &opt_key, &opt_value))
			g_hash_table_insert(to->options, g_strdup((const gchar *)opt_key),
			                    g_strdup((const gchar *)opt_value));
		g_hash_table_insert(dst->features, g_strdup((const gchar *)key), to);
	}
}

LfConfig *
lf_config_copy(LfConfig *self)
{
	LfConfig *copy;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);

	copy = lf_config_new();
	lf_config_assign(copy, self);
	return copy;
}

void
lf_config_assign(
	LfConfig *self,
	LfConfig *source
){
	guint i;

	g_return_if_fail(LF_IS_CONFIG(self));
	g_return_if_fail(LF_IS_CONFIG(source));

	if (self == source)
		return;

	/* go through set_property so notify fires for changed options */
	g_object_freeze_notify(G_OBJECT(self));
	for (i = 1; i < N_PROPS; i++)
		g_object_set_property(G_OBJECT(self), g_param_spec_get_name(properties[i]),
		                      &source->values[i]);
	g_object_thaw_notify(G_OBJECT(self));

	copy_tables(self, source);
}

gchar *
lf_config_find_yaml(const gchar *explicit_path)
{
	gchar *path;

	if (explicit_path != NULL) {
		g_autofree gchar *expanded = NULL;

		/* a leading ~/ is the home directory; --config does not save it */
		expanded = lf_fs_expand_user_path(explicit_path);
		if (g_file_test(expanded, G_FILE_TEST_IS_REGULAR))
			return (gchar *)g_steal_pointer(&expanded);
		return NULL;
	}

	/* the active profile's file, then (another profile without one
	 * yet) the default profile's (U8.6) */
	path = lf_profile_build_config_path(lf_profile_get_active(), "config.yaml");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);
	if (!lf_profile_is_default(lf_profile_get_active())) {
		path = g_build_filename(g_get_user_config_dir(), "librefall", "config.yaml", NULL);
		if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
			return path;
		g_free(path);
	}

	path = g_build_filename(LF_SYSCONFDIR, "librefall", "config.yaml", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	path = g_build_filename(lf_fs_get_install_data_dir(), "librefall", "config.yaml", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

#ifdef LF_DEV_PROJECT_DIR
	path = g_build_filename(LF_DEV_PROJECT_DIR, "data", "config.yaml", NULL);
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);
#endif

	return NULL;
}

/*
 * lf_config_get_user_yaml_path:
 * The first path lf_config_find_yaml() tries without --config.
 */
gchar *
lf_config_get_user_yaml_path(void)
{
	return lf_profile_build_config_path(lf_profile_get_active(), "config.yaml");
}

/*
 * lf_config_save_yaml_file:
 * g_file_set_contents() writes a temporary file beside @path and
 * renames it over the old one, so readers never see half a file.
 */
gboolean
lf_config_save_yaml_file(
	LfConfig     *self,
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *target = NULL;
	g_autofree gchar *dir = NULL;
	g_autofree gchar *text = NULL;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	target = path != NULL ? g_strdup(path) : lf_config_get_user_yaml_path();
	dir = g_path_get_dirname(target);
	if (g_mkdir_with_parents(dir, 0755) != 0) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: cannot create the directory: %s",
		            dir, g_strerror(errno));
		return FALSE;
	}

	text = lf_config_to_yaml(self);
	if (!g_file_set_contents(target, text, -1, &local)) {
		g_set_error(error, LF_ERROR, LF_ERROR_IO, "%s: %s", target, local->message);
		return FALSE;
	}
	return TRUE;
}

/* --- YAML loading (stage, validate, apply) --- */

typedef struct {
	GParamSpec *pspec;
	GValue      value;
} StagedValue;

static void
staged_value_free(gpointer data)
{
	StagedValue *staged;

	staged = (StagedValue *)data;
	g_value_unset(&staged->value);
	g_free(staged);
}

typedef struct {
	GPtrArray  *values;     /* StagedValue* */
	GHashTable *bindings;   /* replacement entries only */
	GHashTable *features;   /* replacement entries only */
} Staging;

static void
staging_clear(Staging *staging)
{
	g_clear_pointer(&staging->values, g_ptr_array_unref);
	g_clear_pointer(&staging->bindings, g_hash_table_unref);
	g_clear_pointer(&staging->features, g_hash_table_unref);
}

static gboolean
is_property_section(const gchar *name)
{
	return g_strv_contains(property_sections, name);
}

static gboolean
stage_property_section(
	Staging      *staging,
	const gchar  *section,
	YamlNode     *node,
	GError      **error
){
	YamlMapping *mapping;
	guint i;
	guint n;

	if (yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "%s: expected a mapping", section);
		return FALSE;
	}

	mapping = yaml_node_get_mapping(node);
	n = yaml_mapping_get_size(mapping);
	for (i = 0; i < n; i++) {
		const gchar *key;
		g_autofree gchar *path = NULL;
		GParamSpec *pspec;
		StagedValue *staged;

		key = yaml_mapping_get_key(mapping, i);
		path = g_strdup_printf("%s.%s", section, key);
		pspec = pspec_for_yaml_path(path);

		/* typos in core sections are reported but not fatal, so an
		 * older binary still starts with a newer config file */
		if (pspec == NULL) {
			g_warning("config: unknown key '%s' ignored", path);
			continue;
		}

		staged = g_new0(StagedValue, 1);
		staged->pspec = pspec;
		if (!value_from_node(pspec, path, yaml_mapping_get_member(mapping, key),
		                     &staged->value, error)) {
			staged_value_free(staged);
			return FALSE;
		}
		g_ptr_array_add(staging->values, staged);
	}
	return TRUE;
}

static gboolean
stage_input_section(
	Staging      *staging,
	YamlNode     *node,
	GError      **error
){
	YamlMapping *mapping;
	guint i;
	guint n;

	if (yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "input: expected a mapping of action: keys");
		return FALSE;
	}

	mapping = yaml_node_get_mapping(node);
	n = yaml_mapping_get_size(mapping);
	for (i = 0; i < n; i++) {
		const gchar *action;
		YamlNode *value;
		YamlNodeType kind;
		GPtrArray *keys;

		action = yaml_mapping_get_key(mapping, i);
		value = yaml_mapping_get_member(mapping, action);
		kind = yaml_node_get_node_type(value);
		keys = g_ptr_array_new_with_free_func(g_free);

		/* one key, a list of keys, or null (unbind) */
		if (kind == YAML_NODE_SCALAR) {
			g_ptr_array_add(keys, g_strdup(yaml_node_get_scalar(value)));
		} else if (kind == YAML_NODE_SEQUENCE) {
			YamlSequence *seq;
			guint j;

			seq = yaml_node_get_sequence(value);
			for (j = 0; j < yaml_sequence_get_length(seq); j++) {
				YamlNode *element;

				element = yaml_sequence_get_element(seq, j);
				if (yaml_node_get_node_type(element) != YAML_NODE_SCALAR) {
					g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
					            "input.%s[%u]: expected a key name", action, j);
					g_ptr_array_unref(keys);
					return FALSE;
				}
				g_ptr_array_add(keys, g_strdup(yaml_node_get_scalar(element)));
			}
		} else if (kind == YAML_NODE_MAPPING) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "input.%s: expected a key name or list", action);
			g_ptr_array_unref(keys);
			return FALSE;
		}

		g_ptr_array_add(keys, NULL);
		/* The factory travel map key was V until nameplates took that
		 * key.  A configuration saved with that one binding would still
		 * open the world map on V and the nameplates cycle would never
		 * be what the key does.  Drop that binding so the default
		 * (unbound; M reaches the world map) applies.  Any other
		 * binding, including one the player chose, is kept. */
		if (g_strcmp0(action, "travel-map") == 0 && keys->len == 2 &&
		    g_ascii_strcasecmp((const gchar *)g_ptr_array_index(keys, 0), "V") == 0) {
			g_ptr_array_unref(keys);
			continue;
		}
		g_hash_table_replace(staging->bindings, g_strdup(action),
		                     g_ptr_array_free(keys, FALSE));
	}
	return TRUE;
}

static gboolean
stage_features_section(
	Staging      *staging,
	YamlNode     *node,
	GError      **error
){
	YamlMapping *mapping;
	guint i;
	guint n;

	if (yaml_node_get_node_type(node) == YAML_NODE_NULL)
		return TRUE;
	if (yaml_node_get_node_type(node) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "features: expected a mapping of feature: settings");
		return FALSE;
	}

	mapping = yaml_node_get_mapping(node);
	n = yaml_mapping_get_size(mapping);
	for (i = 0; i < n; i++) {
		const gchar *id;
		YamlNode *value;
		YamlNodeType kind;
		FeatureEntry *entry;

		id = yaml_mapping_get_key(mapping, i);
		value = yaml_mapping_get_member(mapping, id);
		kind = yaml_node_get_node_type(value);
		entry = feature_entry_new();

		if (kind == YAML_NODE_SCALAR) {
			/* shorthand: "quick-loot: true" */
			gboolean b;

			if (!parse_boolean(yaml_node_get_scalar(value), &b)) {
				g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
				            "features.%s: expected true, false or a mapping", id);
				feature_entry_free(entry);
				return FALSE;
			}
			entry->enabled = b ? 1 : 0;
		} else if (kind == YAML_NODE_MAPPING) {
			YamlMapping *opts;
			guint j;

			opts = yaml_node_get_mapping(value);
			for (j = 0; j < yaml_mapping_get_size(opts); j++) {
				const gchar *opt;
				YamlNode *opt_node;

				opt = yaml_mapping_get_key(opts, j);
				opt_node = yaml_mapping_get_member(opts, opt);

				if (strcmp(opt, "enabled") == 0) {
					gboolean b;

					if (yaml_node_get_node_type(opt_node) != YAML_NODE_SCALAR ||
					    !parse_boolean(yaml_node_get_scalar(opt_node), &b)) {
						g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
						            "features.%s.enabled: expected true or false", id);
						feature_entry_free(entry);
						return FALSE;
					}
					entry->enabled = b ? 1 : 0;
					continue;
				}

				/* everything else belongs to the feature; keep scalars
				 * as text and let the owner validate them */
				if (yaml_node_get_node_type(opt_node) == YAML_NODE_SCALAR) {
					g_hash_table_replace(entry->options, g_strdup(opt),
					                     g_strdup(yaml_node_get_scalar(opt_node)));
				} else {
					g_warning("config: features.%s.%s is not a scalar; ignored", id, opt);
				}
			}
		} else if (kind != YAML_NODE_NULL) {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
			            "features.%s: expected true, false or a mapping", id);
			feature_entry_free(entry);
			return FALSE;
		}

		g_hash_table_replace(staging->features, g_strdup(id), entry);
	}
	return TRUE;
}

static gboolean
load_root(
	LfConfig     *self,
	YamlNode     *root,
	GError      **error
){
	Staging staging;
	YamlMapping *mapping;
	GHashTableIter iter;
	gpointer key;
	gpointer data;
	guint i;
	guint n;

	/* an empty document is a valid, empty configuration */
	if (root == NULL || yaml_node_get_node_type(root) == YAML_NODE_NULL)
		return TRUE;

	if (yaml_node_get_node_type(root) != YAML_NODE_MAPPING) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG,
		            "configuration root must be a mapping");
		return FALSE;
	}

	staging.values = g_ptr_array_new_with_free_func(staged_value_free);
	staging.bindings = new_bindings_table();
	staging.features = new_features_table();

	/* stage: parse and validate everything, touching no live state */
	mapping = yaml_node_get_mapping(root);
	n = yaml_mapping_get_size(mapping);
	for (i = 0; i < n; i++) {
		const gchar *section;
		YamlNode *node;
		gboolean ok;

		section = yaml_mapping_get_key(mapping, i);
		node = yaml_mapping_get_member(mapping, section);

		if (is_property_section(section))
			ok = stage_property_section(&staging, section, node, error);
		else if (strcmp(section, "input") == 0)
			ok = stage_input_section(&staging, node, error);
		else if (strcmp(section, "features") == 0)
			ok = stage_features_section(&staging, node, error);
		else {
			g_warning("config: unknown section '%s' ignored", section);
			ok = TRUE;
		}

		if (!ok) {
			staging_clear(&staging);
			return FALSE;
		}
	}

	/* apply: every value validated, now commit */
	g_object_freeze_notify(G_OBJECT(self));
	for (i = 0; i < staging.values->len; i++) {
		StagedValue *staged;

		staged = (StagedValue *)g_ptr_array_index(staging.values, i);
		g_object_set_property(G_OBJECT(self),
		                      g_param_spec_get_name(staged->pspec),
		                      &staged->value);
	}
	g_object_thaw_notify(G_OBJECT(self));

	g_hash_table_iter_init(&iter, staging.bindings);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		g_hash_table_iter_steal(&iter);
		g_hash_table_replace(self->bindings, key, data);
	}

	g_hash_table_iter_init(&iter, staging.features);
	while (g_hash_table_iter_next(&iter, &key, &data)) {
		g_hash_table_iter_steal(&iter);
		g_hash_table_replace(self->features, key, data);
	}

	staging_clear(&staging);
	return TRUE;
}

gboolean
lf_config_load_yaml_data(
	LfConfig     *self,
	const gchar  *data,
	gssize        length,
	GError      **error
){
	g_autoptr(YamlParser) parser = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(data != NULL, FALSE);

	parser = yaml_parser_new();
	if (!yaml_parser_load_from_data(parser, data, length, error))
		return FALSE;

	return load_root(self, yaml_parser_get_root(parser), error);
}

gboolean
lf_config_load_yaml_file(
	LfConfig     *self,
	const gchar  *path,
	GError      **error
){
	g_autofree gchar *contents = NULL;
	gsize length;
	g_autoptr(GError) local = NULL;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(path != NULL, FALSE);

	if (!g_file_get_contents(path, &contents, &length, error))
		return FALSE;

	if (!lf_config_load_yaml_data(self, contents, (gssize)length, &local)) {
		/* prefix the file name so users know which file to fix */
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lf_config_set_from_string(
	LfConfig     *self,
	const gchar  *key,
	const gchar  *value,
	GError      **error
){
	GParamSpec *pspec;
	GValue gv = G_VALUE_INIT;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	/* features.ID (or features.ID.enabled) switches a feature, as the
	 * YAML's "features: ID: true" does */
	if (g_str_has_prefix(key, "features.")) {
		g_autofree gchar *id = NULL;
		const gchar *rest;
		const gchar *p;

		rest = key + strlen("features.");
		id = g_str_has_suffix(rest, ".enabled")
		     ? g_strndup(rest, strlen(rest) - strlen(".enabled")) : g_strdup(rest);
		for (p = id; *p != '\0'; p++) {
			if (!g_ascii_isalnum(*p) && *p != '-' && *p != '_')
				break;
		}
		if (id[0] == '\0' || *p != '\0') {
			g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown option '%s'", key);
			return FALSE;
		}
		if (value != NULL && (g_ascii_strcasecmp(value, "true") == 0 ||
		                      g_ascii_strcasecmp(value, "yes") == 0 ||
		                      g_ascii_strcasecmp(value, "on") == 0 || strcmp(value, "1") == 0)) {
			lf_config_set_feature_enabled(self, id, TRUE);
			return TRUE;
		}
		if (value != NULL && (g_ascii_strcasecmp(value, "false") == 0 ||
		                      g_ascii_strcasecmp(value, "no") == 0 ||
		                      g_ascii_strcasecmp(value, "off") == 0 || strcmp(value, "0") == 0)) {
			lf_config_set_feature_enabled(self, id, FALSE);
			return TRUE;
		}
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "%s: expected true or false", key);
		return FALSE;
	}

	pspec = pspec_for_yaml_path(key);
	if (pspec == NULL) {
		g_set_error(error, LF_ERROR, LF_ERROR_CONFIG, "unknown option '%s'", key);
		return FALSE;
	}

	if (!value_from_text(pspec, key, value, &gv, error)) {
		g_value_unset(&gv);
		return FALSE;
	}

	g_object_set_property(G_OBJECT(self), g_param_spec_get_name(pspec), &gv);
	g_value_unset(&gv);
	return TRUE;
}

gchar *
lf_config_get_value_string(
	LfConfig    *self,
	const gchar *key
){
	GParamSpec *pspec;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);
	g_return_val_if_fail(key != NULL, NULL);

	pspec = pspec_for_yaml_path(key);
	if (pspec == NULL)
		return NULL;
	return value_to_yaml(&self->values[prop_id_for_pspec(pspec)]);
}

gchar **
lf_config_list_keys(void)
{
	g_autoptr(GTypeClass) klass = NULL;
	GPtrArray *keys;
	guint i;

	/* the class must exist for properties[] to be populated */
	klass = (GTypeClass *)g_type_class_ref(LF_TYPE_CONFIG);

	keys = g_ptr_array_new();
	for (i = 1; i < N_PROPS; i++)
		g_ptr_array_add(keys, yaml_path_for_pspec(properties[i]));
	g_ptr_array_add(keys, NULL);
	return (gchar **)g_ptr_array_free(keys, FALSE);
}

/* --- generation --- */

static const gchar *
type_label(GParamSpec *pspec)
{
	GType type;

	type = G_PARAM_SPEC_VALUE_TYPE(pspec);
	if (type == G_TYPE_STRING)
		return "string";
	if (type == G_TYPE_BOOLEAN)
		return "boolean";
	if (type == G_TYPE_INT)
		return "integer";
	if (type == G_TYPE_DOUBLE)
		return "number";
	if (type == G_TYPE_STRV)
		return "list of strings";
	if (G_TYPE_IS_ENUM(type))
		return "enum";
	return g_type_name(type);
}

/* human-readable allowed range or choices, or NULL */
static gchar *
range_label(GParamSpec *pspec)
{
	GType type;

	type = G_PARAM_SPEC_VALUE_TYPE(pspec);
	if (type == G_TYPE_INT)
		return g_strdup_printf("%d .. %d", G_PARAM_SPEC_INT(pspec)->minimum,
		                       G_PARAM_SPEC_INT(pspec)->maximum);
	if (type == G_TYPE_DOUBLE)
		return g_strdup_printf("%g .. %g", G_PARAM_SPEC_DOUBLE(pspec)->minimum,
		                       G_PARAM_SPEC_DOUBLE(pspec)->maximum);
	if (G_TYPE_IS_ENUM(type)) {
		GEnumClass *klass;
		GString *out;
		guint i;

		klass = G_PARAM_SPEC_ENUM(pspec)->enum_class;
		out = g_string_new(NULL);
		for (i = 0; i < klass->n_values; i++)
			g_string_append_printf(out, "%s%s", i > 0 ? ", " : "",
			                       klass->values[i].value_nick);
		return g_string_free(out, FALSE);
	}
	return NULL;
}

gchar *
lf_config_to_yaml(LfConfig *self)
{
	GString *out;
	g_auto(GStrv) actions = NULL;
	g_auto(GStrv) features = NULL;
	guint s;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);

	out = g_string_new(
		"# librefall configuration\n"
		"#\n"
		"# Precedence (lowest to highest): built-in defaults, this file,\n"
		"# the C configuration (config.c), command line options.\n"
		"# The Daggerfall data path also honours $LIBREFALL_ARENA2, which\n"
		"# overrides everything else.\n"
		"#\n"
		"# Reference: docs/configuration/reference.org\n");

	for (s = 0; property_sections[s] != NULL; s++) {
		g_string_append_printf(out, "\n%s:\n", property_sections[s]);

		for (i = 1; i < N_PROPS; i++) {
			g_autofree gchar *path = NULL;
			g_autofree gchar *value = NULL;
			g_autofree gchar *range = NULL;
			const gchar *dot;

			path = yaml_path_for_pspec(properties[i]);
			if (!g_str_has_prefix(path, property_sections[s]) ||
			    path[strlen(property_sections[s])] != '.')
				continue;

			dot = strchr(path, '.');
			value = value_to_yaml(&self->values[i]);
			range = range_label(properties[i]);

			g_string_append_printf(out, "  # %s", g_param_spec_get_blurb(properties[i]));
			if (range != NULL)
				g_string_append_printf(out, " [%s]", range);
			g_string_append_printf(out, "\n  %s: %s\n", dot + 1, value);
		}
	}

	/* input bindings, sorted for stable output */
	g_string_append(out, "\n# Input bindings: action: key or [keys]\ninput:\n");
	actions = lf_config_list_actions(self);
	for (i = 0; actions[i] != NULL; i++) {
		const gchar * const *keys;
		guint k;

		keys = lf_config_get_binding(self, actions[i]);
		g_string_append_printf(out, "  %s: [", actions[i]);
		for (k = 0; keys != NULL && keys[k] != NULL; k++)
			g_string_append_printf(out, "%s\"%s\"", k > 0 ? ", " : "", keys[k]);
		g_string_append(out, "]\n");
	}

	/* features: owned by each feature, so only what is set is listed */
	g_string_append(out,
		"\n# Optional features: id: true|false or a mapping with enabled: and\n"
		"# feature-specific options.  See docs/features/.\n"
		"features:\n");
	features = lf_config_list_features(self);
	if (features[0] == NULL)
		g_string_append(out, "  # third-person-body: { enabled: true }\n");
	for (i = 0; features[i] != NULL; i++) {
		FeatureEntry *entry;
		GHashTableIter iter;
		gpointer k;
		gpointer v;

		entry = (FeatureEntry *)g_hash_table_lookup(self->features, features[i]);
		g_string_append_printf(out, "  %s:\n", features[i]);
		if (entry->enabled >= 0)
			g_string_append_printf(out, "    enabled: %s\n",
			                       entry->enabled ? "true" : "false");
		g_hash_table_iter_init(&iter, entry->options);
		while (g_hash_table_iter_next(&iter, &k, &v)) {
			g_autofree gchar *escaped = NULL;

			escaped = g_strescape((const gchar *)v, NULL);
			g_string_append_printf(out, "    %s: \"%s\"\n", (const gchar *)k, escaped);
		}
	}

	return g_string_free(out, FALSE);
}

gchar *
lf_config_to_org_reference(void)
{
	g_autoptr(LfConfig) defaults = NULL;
	GString *out;
	guint i;

	defaults = lf_config_new();
	out = g_string_new(
		"#+title: Configuration reference\n"
		"#+description: Every librefall option, generated from the LfConfig schema\n"
		"#+authors: Zach Podbielniak\n"
		"#+categories: librefall configuration\n"
		"\n"
		"Generated by =librefall --generate-config-reference=.  Do not edit;\n"
		"change the property definitions in =src/config/lf-config.c= instead.\n"
		"\n"
		"| Key | Type | Default | Range | Description |\n"
		"|-----+------+---------+-------+-------------|\n");

	for (i = 1; i < N_PROPS; i++) {
		g_autofree gchar *path = NULL;
		g_autofree gchar *value = NULL;
		g_autofree gchar *range = NULL;

		path = yaml_path_for_pspec(properties[i]);
		value = value_to_yaml(&defaults->values[i]);
		range = range_label(properties[i]);

		g_string_append_printf(out, "| =%s= | %s | =%s= | %s | %s |\n",
		                       path, type_label(properties[i]), value,
		                       range != NULL ? range : "",
		                       g_param_spec_get_blurb(properties[i]));
	}

	return g_string_free(out, FALSE);
}

/* --- typed accessors --- */

const gchar *
lf_config_get_arena2_path(LfConfig *self)
{
	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);
	return g_value_get_string(&self->values[PROP_ARENA2_PATH]);
}

void
lf_config_set_arena2_path(
	LfConfig    *self,
	const gchar *path
){
	g_return_if_fail(LF_IS_CONFIG(self));
	g_object_set(self, "arena2-path", path, NULL);
}

LfCameraMode
lf_config_get_camera_mode(LfConfig *self)
{
	g_return_val_if_fail(LF_IS_CONFIG(self), LF_CAMERA_MODE_FIRST_PERSON);
	return (LfCameraMode)g_value_get_enum(&self->values[PROP_CAMERA_MODE]);
}

/* the HUD pieces ui.modern-hud turns on (M8) */
static const gchar * const modern_hud_pieces[] = {
	"ui-quest-tracker", "ui-quest-beacon", "ui-quest-herald", "ui-action-bars",
	"ui-world-tooltips", "ui-quick-loot", "ui-target-frame", "ui-pickup-feed",
	"ui-hit-numbers", "ui-damage-flash", "ui-mode-wheel", "ui-achievement-toasts",
	/* M8 (U8.6) */
	"ui-tutorials", NULL
};

/*
 * lf_config_get_hud_piece:
 * The piece's own boolean, or TRUE under ui.modern-hud for the pieces of
 * the preset; FALSE for a name that is no boolean property.
 */
gboolean
lf_config_get_hud_piece(
	LfConfig    *self,
	const gchar *key
){
	GParamSpec *pspec;
	gboolean value;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(key != NULL, FALSE);

	pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(self), key);
	if (pspec == NULL || G_PARAM_SPEC_VALUE_TYPE(pspec) != G_TYPE_BOOLEAN)
		return FALSE;
	value = FALSE;
	g_object_get(self, key, &value, NULL);
	if (value)
		return TRUE;
	return g_strv_contains(modern_hud_pieces, key) &&
	       g_value_get_boolean(&self->values[PROP_UI_MODERN_HUD]);
}

const gchar * const *
lf_config_get_modern_hud_pieces(void)
{
	return modern_hud_pieces;
}

/* the modern UI: "section.key=value", applied in order */
static const gchar * const modern_ui_settings[] = {
	"ui.skin=plus",
	"ui.modern-hud=true",
	"ui.modern-talk-style=true",
	"ui.item-tooltips=true",
	"ui.enhanced-item-lists=true",
	"ui.map-window=unified",
	"ui.shop-quality=hud",
	NULL
};

const gchar * const *
lf_config_get_modern_ui_settings(void)
{
	return modern_ui_settings;
}

/*
 * lf_config_apply_modern_ui:
 * Every setting through lf_config_set_from_string(), as -s would; the
 * first failure stops (a schema change caught by the tests).
 */
gboolean
lf_config_apply_modern_ui(
	LfConfig  *self,
	GError   **error
){
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);
	g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

	for (i = 0; modern_ui_settings[i] != NULL; i++) {
		g_auto(GStrv) kv = NULL;

		kv = g_strsplit(modern_ui_settings[i], "=", 2);
		if (!lf_config_set_from_string(self, kv[0], kv[1], error))
			return FALSE;
	}
	return TRUE;
}

/* the property of a "section.key=value" setting, or NULL */
static GParamSpec *
modern_ui_pspec(
	LfConfig    *self,
	const gchar *setting,
	gchar      **out_value
){
	g_auto(GStrv) kv = NULL;
	g_autofree gchar *name = NULL;

	kv = g_strsplit(setting, "=", 2);
	name = g_strdelimit(g_strdup(kv[0]), ".", '-');
	*out_value = g_strdup(kv[1]);
	return g_object_class_find_property(G_OBJECT_GET_CLASS(self), name);
}

/*
 * lf_config_is_modern_ui:
 * Compares through a scratch configuration: each setting applied to it
 * and read back, so "true" and an enum's nick compare as values.
 */
gboolean
lf_config_is_modern_ui(LfConfig *self)
{
	g_autoptr(LfConfig) scratch = NULL;
	guint i;

	g_return_val_if_fail(LF_IS_CONFIG(self), FALSE);

	scratch = lf_config_new();
	if (!lf_config_apply_modern_ui(scratch, NULL))
		return FALSE;
	for (i = 0; modern_ui_settings[i] != NULL; i++) {
		g_autofree gchar *value = NULL;
		GValue mine = G_VALUE_INIT;
		GValue preset = G_VALUE_INIT;
		GParamSpec *pspec;
		gboolean same;

		pspec = modern_ui_pspec(self, modern_ui_settings[i], &value);
		if (pspec == NULL)
			return FALSE;
		g_value_init(&mine, pspec->value_type);
		g_value_init(&preset, pspec->value_type);
		g_object_get_property(G_OBJECT(self), pspec->name, &mine);
		g_object_get_property(G_OBJECT(scratch), pspec->name, &preset);
		same = g_param_values_cmp(pspec, &mine, &preset) == 0;
		g_value_unset(&mine);
		g_value_unset(&preset);
		if (!same)
			return FALSE;
	}
	return TRUE;
}

void
lf_config_clear_modern_ui(LfConfig *self)
{
	guint i;

	g_return_if_fail(LF_IS_CONFIG(self));

	for (i = 0; modern_ui_settings[i] != NULL; i++) {
		g_autofree gchar *value = NULL;
		GValue initial = G_VALUE_INIT;
		GParamSpec *pspec;

		pspec = modern_ui_pspec(self, modern_ui_settings[i], &value);
		if (pspec == NULL)
			continue;
		g_value_init(&initial, pspec->value_type);
		g_param_value_set_default(pspec, &initial);
		g_object_set_property(G_OBJECT(self), pspec->name, &initial);
		g_value_unset(&initial);
	}
}

void
lf_config_set_camera_mode(
	LfConfig     *self,
	LfCameraMode  mode
){
	g_return_if_fail(LF_IS_CONFIG(self));
	g_object_set(self, "camera-mode", mode, NULL);
}

const gchar *
lf_config_get_start_location(LfConfig *self)
{
	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);
	return g_value_get_string(&self->values[PROP_WORLD_START_LOCATION]);
}

void
lf_config_set_start_location(
	LfConfig    *self,
	const gchar *name
){
	g_return_if_fail(LF_IS_CONFIG(self));
	g_object_set(self, "world-start-location", name, NULL);
}

/* --- input bindings --- */

const gchar * const *
lf_config_get_binding(
	LfConfig    *self,
	const gchar *action
){
	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);
	g_return_val_if_fail(action != NULL, NULL);

	return (const gchar * const *)g_hash_table_lookup(self->bindings, action);
}

void
lf_config_set_binding(
	LfConfig            *self,
	const gchar         *action,
	const gchar * const *keys
){
	g_return_if_fail(LF_IS_CONFIG(self));
	g_return_if_fail(action != NULL);

	/* listeners (LfGame's input map) re-resolve the keys at once */
	if (keys == NULL)
		g_hash_table_remove(self->bindings, action);
	else
		g_hash_table_replace(self->bindings, g_strdup(action),
		                     g_strdupv((gchar **)keys));
	g_signal_emit(self, signals[SIGNAL_BINDING_CHANGED], 0, action);
}

gchar **
lf_config_list_actions(LfConfig *self)
{
	GPtrArray *names;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->bindings);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}

/* --- features --- */

gboolean
lf_config_feature_is_enabled(
	LfConfig    *self,
	const gchar *feature,
	gboolean     default_enabled
){
	FeatureEntry *entry;

	g_return_val_if_fail(LF_IS_CONFIG(self), default_enabled);
	g_return_val_if_fail(feature != NULL, default_enabled);

	entry = (FeatureEntry *)g_hash_table_lookup(self->features, feature);
	if (entry == NULL || entry->enabled < 0)
		return default_enabled;
	return entry->enabled == 1;
}

void
lf_config_set_feature_enabled(
	LfConfig    *self,
	const gchar *feature,
	gboolean     enabled
){
	FeatureEntry *entry;

	g_return_if_fail(LF_IS_CONFIG(self));
	g_return_if_fail(feature != NULL);

	entry = (FeatureEntry *)g_hash_table_lookup(self->features, feature);
	if (entry == NULL) {
		entry = feature_entry_new();
		g_hash_table_insert(self->features, g_strdup(feature), entry);
	}
	entry->enabled = enabled ? 1 : 0;
}

const gchar *
lf_config_get_feature_option(
	LfConfig    *self,
	const gchar *feature,
	const gchar *option
){
	FeatureEntry *entry;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);
	g_return_val_if_fail(feature != NULL, NULL);
	g_return_val_if_fail(option != NULL, NULL);

	entry = (FeatureEntry *)g_hash_table_lookup(self->features, feature);
	if (entry == NULL)
		return NULL;
	return (const gchar *)g_hash_table_lookup(entry->options, option);
}

gchar **
lf_config_list_features(LfConfig *self)
{
	GPtrArray *names;
	GHashTableIter iter;
	gpointer key;

	g_return_val_if_fail(LF_IS_CONFIG(self), NULL);

	names = g_ptr_array_new();
	g_hash_table_iter_init(&iter, self->features);
	while (g_hash_table_iter_next(&iter, &key, NULL))
		g_ptr_array_add(names, g_strdup((const gchar *)key));
	g_ptr_array_sort_values(names, (GCompareFunc)g_strcmp0);
	g_ptr_array_add(names, NULL);
	return (gchar **)g_ptr_array_free(names, FALSE);
}
