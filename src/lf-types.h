/*
 * lf-types.h - forward declarations for librefall types
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Lets headers name each other's types without include cycles.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_TYPES_H
#define LF_TYPES_H

#include <glib-object.h>

G_BEGIN_DECLS

/* config/ */
typedef struct _LfConfig LfConfig;
typedef struct _LfConfigCompiler LfConfigCompiler;

/* hooks/ */
typedef struct _LfHookBus LfHookBus;
typedef struct _LfHookEvent LfHookEvent;

/* vfs/ */
typedef struct _LfInstall LfInstall;
typedef struct _LfInstallLocator LfInstallLocator;

/*
 * M2 spine types, declared early so headers that only pass pointers
 * (camera rig -> collision world, world -> session objects) need not
 * include each other.
 */

/* session/ */
typedef struct _LfSession LfSession;

/* world/ */
typedef struct _LfWorld LfWorld;
typedef struct _LfSceneObject LfSceneObject;
typedef struct _LfCollisionGeometry LfCollisionGeometry;

/* physics/ */
typedef struct _LfCollisionWorld LfCollisionWorld;
typedef struct _LfPlayerMotor LfPlayerMotor;

/* interact/ */
typedef struct _LfActivation LfActivation;
typedef struct _LfActionSystem LfActionSystem;

/* ui/ */
typedef struct _LfUiManager LfUiManager;
typedef struct _LfUiFrame LfUiFrame;
typedef struct _LfUiSkin LfUiSkin;

/*
 * M3 types (fight, loot, save), declared early: the combat formulas take
 * entities and items, entities hold item collections, saves reach every
 * subsystem.
 */

/* rules/ */
typedef struct _LfRandom LfRandom;
typedef struct _LfTables LfTables;

/* entity/ */
typedef struct _LfEntity LfEntity;
typedef struct _LfPlayer LfPlayer;
typedef struct _LfEnemy LfEnemy;
typedef struct _LfEntityManager LfEntityManager;
typedef struct _LfEnemyCatalog LfEnemyCatalog;
typedef struct _LfEnemyAi LfEnemyAi;
typedef struct _LfMobileBillboard LfMobileBillboard;

/* items/ */
typedef struct _LfItem LfItem;
typedef struct _LfItemCollection LfItemCollection;
typedef struct _LfItemTemplateTable LfItemTemplateTable;
typedef struct _LfEquipTable LfEquipTable;
typedef struct _LfContainer LfContainer;
typedef struct _LfLootGenerator LfLootGenerator;
typedef struct _LfBookCatalog LfBookCatalog;
typedef struct _LfLootSystem LfLootSystem;

/* formats/ (M3 readers) */
typedef struct _LfClassFile LfClassFile;
typedef struct _LfMonsterFile LfMonsterFile;
typedef struct _LfItemsFile LfItemsFile;

/* combat/ */
typedef struct _LfMelee LfMelee;
typedef struct _LfWeaponView LfWeaponView;

/* save/ */
typedef struct _LfSaveGame LfSaveGame;

/* audio/ */
typedef struct _LfSoundLibrary LfSoundLibrary;
typedef struct _LfSfx LfSfx;

/*
 * M4 types (front end, character creation, progression, audio,
 * lighting), declared early: the session, the game and the windows
 * pass them around before their headers are included.
 */

/* ui/windows/chargen/, entity/ */
typedef struct _LfCharacterDocument LfCharacterDocument;
typedef struct _LfChargen LfChargen;
typedef struct _LfRaceTemplate LfRaceTemplate;
typedef struct _LfProgression LfProgression;
typedef struct _LfRest LfRest;

/* rules/ */
typedef struct _LfNameGenerator LfNameGenerator;

/* audio/ */
typedef struct _LfMusic LfMusic;
typedef struct _LfMusicPlayer LfMusicPlayer;
typedef struct _LfAmbience LfAmbience;

/* world/ */
typedef struct _LfLighting LfLighting;
typedef struct _LfSceneLight LfSceneLight;

/* game/states/, media/ */
typedef struct _LfFrontEnd LfFrontEnd;
typedef struct _LfVideoPlayer LfVideoPlayer;

/*
 * M5 types (magic), declared early: entities own an effect manager and
 * a spellbook, items carry enchantments, the session owns the magic
 * system and the spell caster.
 */

/* magic/ */
typedef struct _LfEffect LfEffect;
typedef struct _LfIncumbentEffect LfIncumbentEffect;
typedef struct _LfScriptedEffect LfScriptedEffect;
typedef struct _LfEffectBundleSettings LfEffectBundleSettings;
typedef struct _LfEffectBundle LfEffectBundle;
typedef struct _LfLiveBundle LfLiveBundle;
typedef struct _LfEffectManager LfEffectManager;
typedef struct _LfEffectRegistry LfEffectRegistry;
typedef struct _LfSpellbook LfSpellbook;
typedef struct _LfMagic LfMagic;

/* combat/ */
typedef struct _LfSpellCast LfSpellCast;
typedef struct _LfMissile LfMissile;

/*
 * M8 lanes (travel, automap) and the M7 quest lane, applied by the M6
 * contract (docs/design/m6-contract.org).
 */
typedef struct _LfTravel LfTravel;
typedef struct _LfEncounters LfEncounters;
typedef struct _LfWeather LfWeather;
typedef struct _LfAutomap LfAutomap;
typedef struct _LfQuestMachine LfQuestMachine;
typedef struct _LfQuestLibrary LfQuestLibrary;
typedef struct _LfQuestSessionWorld LfQuestSessionWorld;
typedef struct _LfWeatherView LfWeatherView;
typedef struct _LfModHost LfModHost;
typedef struct _LfUiAddonHost LfUiAddonHost;
typedef struct _LfUiEventBridge LfUiEventBridge;

/*
 * M6 (towns; docs/design/m6-contract.org).
 */

/* society/ */
typedef struct _LfFactionTable LfFactionTable;
typedef struct _LfGuild LfGuild;
typedef struct _LfGuildManager LfGuildManager;

/* world/ */
typedef struct _LfBuildingDirectory LfBuildingDirectory;

/* entity/ */
typedef struct _LfNpc LfNpc;
typedef struct _LfMobileNpc LfMobileNpc;
typedef struct _LfCityNavigation LfCityNavigation;
typedef struct _LfNpcManager LfNpcManager;

/* talk/ */
typedef struct _LfMacroContext LfMacroContext;
typedef struct _LfMacroTable LfMacroTable;
typedef struct _LfMacros LfMacros;
typedef struct _LfRumorMill LfRumorMill;
typedef struct _LfTalkManager LfTalkManager;

/* economy/ */
typedef struct _LfShop LfShop;
typedef struct _LfBank LfBank;
typedef struct _LfEconomy LfEconomy;

/* crime/ */
typedef struct _LfCrimeSystem LfCrimeSystem;

/* quest/ (M6) */
typedef struct _LfQuestLists LfQuestLists;

/*
 * M7 (docs/design/m7-contract.org): the lanes merged by the contract
 * and the main quest.
 */

/* physics/ (movement lane) */
typedef struct _LfMovement LfMovement;
typedef struct _LfWater LfWater;
typedef struct _LfWaterRenderer LfWaterRenderer;
typedef struct _LfHeadBobber LfHeadBobber;

/* magic/ (special lane) */
typedef struct _LfCurses LfCurses;
typedef struct _LfDaedraSummoning LfDaedraSummoning;

/* entity/ (enemy AI lane) */
typedef struct _LfNavGrid LfNavGrid;
typedef struct _LfNavigator LfNavigator;   /* M12: GInterface */
typedef struct _LfNavMesh LfNavMesh;

/* media/, quest/ (M7) */
typedef struct _LfCinematics LfCinematics;
typedef struct _LfMainQuest LfMainQuest;
typedef struct _LfQuestRecorder LfQuestRecorder;

/* worlddata/ (M9 U9.5): the readers hold the override registry */
typedef struct _LfWorldData LfWorldData;

G_END_DECLS

#endif /* LF_TYPES_H */
