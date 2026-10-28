/*
 * librefall.h - umbrella header for librefall
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Include only this header from outside the library:
 *   #include <librefall.h>
 */

#ifndef LIBREFALL_H
#define LIBREFALL_H

#define LIBREFALL_INSIDE

#include "lf-version.h"
#include "lf-types.h"
#include "lf-error.h"
#include "lf-enums.h"

#include "util/lf-fs.h"
#include "hooks/lf-hook-event.h"
#include "hooks/lf-hook-bus.h"
#include "config/lf-config.h"
#include "config/lf-config-compiler.h"
#include "vfs/lf-install.h"
#include "vfs/lf-install-locator.h"
#include "vfs/lf-vfs.h"
#include "world/lf-coords.h"
#include "world/lf-transform.h"
#include "world/lf-climate.h"
#include "formats/lf-bsa-file.h"
#include "formats/lf-palette.h"
#include "formats/lf-indexed-image.h"
#include "formats/lf-texture-file.h"
#include "formats/lf-mesh.h"
#include "formats/lf-arch3d-file.h"
#include "formats/lf-block.h"
#include "formats/lf-blocks-file.h"
#include "formats/lf-map-coords.h"
#include "formats/lf-pak-file.h"
#include "formats/lf-maps-file.h"
#include "formats/lf-woods-file.h"
#include "formats/lf-img-file.h"
#include "formats/lf-cif-rci-file.h"
#include "formats/lf-sky-file.h"
#include "formats/lf-snd-file.h"
#include "formats/lf-fnt-file.h"
#include "formats/lf-text-rsc.h"
#include "formats/lf-flats-file.h"
#include "formats/lf-qbn-file.h"
#include "formats/lf-qrc-file.h"
#include "formats/lf-biog-file.h"
#include "formats/lf-classes-dat.h"
#include "formats/lf-namegen-file.h"
#include "formats/lf-faction-file.h"
#include "formats/lf-rumor-file.h"
#include "formats/lf-book-file.h"
#include "formats/lf-spells-std.h"
#include "formats/lf-magic-def.h"
#include "formats/lf-vid-file.h"
#include "formats/lf-flc-file.h"
#include "formats/lf-hmi-file.h"
#include "formats/lf-smf-info.h"
#include "formats/lf-midi-bsa.h"

/* asset layer (depends on the format readers above) */
#include "assets/lf-assets.h"
#include "assets/lf-model-batch.h"
#include "world/lf-collision-geometry.h"
#include "world/lf-scene-object.h"
#include "world/lf-scene.h"
#include "world/lf-location-builder.h"
#include "world/lf-dungeon-exteriors.h"
#include "world/lf-world-packs.h"
#include "world/lf-dungeon-builder.h"
#include "world/lf-dungeon-variants.h"
#include "world/lf-interior-builder.h"
#include "world/lf-terrain-sampler.h"
#include "world/lf-terrain-tiles.h"
#include "world/lf-world-nature.h"
#include "world/lf-world-time.h"
#include "world/lf-streaming-plan.h"
#include "world/lf-wod-locations.h"
#include "world/lf-wod-terrain.h"
#include "world/lf-wod-biomes.h"
#include "world/lf-overworld.h"
#include "game/lf-input.h"
#include "game/lf-camera-rig.h"

/* M2 spine: physics, world spaces, interaction, session, UI */
#include "physics/lf-collision-world.h"
#include "physics/lf-player-motor.h"
#include "physics/lf-flight-path.h"
#include "world/lf-world.h"
#include "interact/lf-action-system.h"
#include "interact/lf-activation.h"
#include "session/lf-session.h"
#include "ui/lf-ui-frame.h"
#include "ui/lf-ui-skin.h"
#include "ui/lf-ui-skin-classic.h"
#include "ui/lf-ui-skin-modern.h"
#include "ui/lf-ui-skin-plus.h"
#include "ui/lf-ui-texture.h"
#include "ui/lf-ui-font-string.h"
#include "ui/lf-ui-button.h"
#include "ui/lf-ui-manager.h"
#include "ui/lf-ui-hud.h"

#include "game/lf-game.h"
#include "game/lf-new-game.h"

/*
 * M3 (fight, loot, save; docs/design/m3-contract.org).  Session and
 * world headers above only use the forward declarations of lf-types.h.
 */
#include "formats/lf-class-file.h"
#include "formats/lf-monster-file.h"
#include "formats/lf-items-file.h"
#include "rules/lf-random.h"
#include "rules/lf-tables.h"
#include "rules/lf-formulas.h"
#include "items/lf-item-template-table.h"
#include "items/lf-item-tier.h"
#include "items/lf-item.h"
#include "items/lf-item-collection.h"
#include "items/lf-equip-table.h"
#include "items/lf-loot-generator.h"
#include "items/lf-container.h"
#include "entity/lf-entity.h"
#include "entity/lf-player.h"
#include "entity/lf-enemy-catalog.h"
#include "entity/lf-mobile-billboard.h"
#include "entity/lf-enemy-ai.h"
#include "entity/lf-enemy.h"
#include "entity/lf-entity-manager.h"
#include "items/lf-loot-system.h"
#include "combat/lf-melee.h"
#include "combat/lf-weapon-view.h"
#include "combat/lf-death.h"
#include "combat/lf-dramatic-death.h"
#include "save/lf-save-game.h"
#include "audio/lf-sound-library.h"
#include "audio/lf-sfx.h"
#include "ui/windows/lf-ui-windows.h"
#include "ui/windows/lf-ui-inventory-window.h"
#include "ui/windows/lf-ui-loot-window.h"
#include "ui/windows/lf-ui-pause-menu.h"
#include "ui/windows/lf-ui-save-window.h"
#include "ui/windows/lf-ui-death-screen.h"

/*
 * M4 (front end, character creation, progression, audio, lighting;
 * docs/design/m4-contract.org).
 */
#include "entity/lf-race-template.h"
#include "rules/lf-name-generator.h"
#include "ui/windows/chargen/lf-character-document.h"
#include "ui/windows/chargen/lf-chargen.h"
#include "ui/windows/chargen/lf-chargen-windows.h"
#include "entity/lf-progression.h"
#include "entity/lf-rest.h"
#include "ui/windows/lf-ui-character-sheet.h"
#include "ui/windows/lf-ui-rest-window.h"
#include "ui/windows/lf-ui-options-window.h"
#include "audio/lf-music.h"
#include "audio/lf-music-player.h"
#include "audio/lf-ambience.h"
#include "world/lf-lighting.h"
#include "media/lf-video-player.h"
#include "game/states/lf-front-end.h"

/*
 * M5 (magic; docs/design/m5-contract.org).
 */
#include "magic/lf-effect-types.h"
#include "magic/lf-effect.h"
#include "magic/lf-incumbent-effect.h"
#include "magic/lf-scripted-effect.h"
#include "magic/lf-effect-bundle.h"
#include "magic/lf-effect-manager.h"
#include "magic/lf-effect-registry.h"
#include "magic/lf-magic-formulas.h"
#include "magic/lf-spellbook.h"
#include "magic/lf-magic.h"
#include "magic/lf-magic-items.h"
#include "magic/effects/lf-effects.h"
#include "combat/lf-missile.h"
#include "combat/lf-spell-cast.h"
#include "combat/lf-enemy-spells.h"
#include "items/lf-enchant.h"
#include "items/lf-potion.h"
#include "ui/windows/magic/lf-ui-spellbook-window.h"
#include "ui/windows/magic/lf-ui-spellmaker-window.h"
#include "ui/windows/magic/lf-ui-potion-maker-window.h"
#include "ui/windows/magic/lf-ui-item-maker-window.h"
#include "ui/windows/magic/lf-ui-use-magic-item-window.h"
#include "ui/windows/magic/lf-ui-active-effects.h"
#include "ui/windows/magic/lf-ui-effect-choice-window.h"

/*
 * Lanes applied by the M6 contract (docs/design/lane-requests/): the M7
 * quest engine, M8 travel, encounters and weather, M8 automaps, M10 UI
 * addons and the UI event catalogue, M11 classic save import.
 */
#include "quest/lf-quest-types.h"
#include "quest/lf-quest.h"
#include "quest/lf-quest-qbn.h"
#include "quest/lf-quest-dfu.h"
#include "quest/lf-quest-world.h"
#include "quest/lf-quest-machine.h"
#include "quest/lf-quest-library.h"
#include "travel/lf-travel-time.h"
#include "travel/lf-travel.h"
#include "travel/lf-encounters.h"
#include "travel/lf-travel-map.h"
#include "world/lf-weather.h"
#include "world/lf-weather-view.h"
#include "ui/windows/travel/lf-ui-travel-map-window.h"
#include "automap/lf-automap-geometry.h"
#include "automap/lf-automap.h"
#include "automap/lf-automap-camera.h"
#include "automap/lf-exterior-automap.h"
#include "automap/lf-automap-renderer.h"
#include "ui/windows/automap/lf-ui-automap-view.h"
#include "ui/windows/automap/lf-ui-automap-window.h"
#include "ui/windows/automap/lf-ui-exterior-automap-window.h"
#include "ui/lf-ui-events.h"
#include "ui/addons/lf-ui-addon-host.h"
#include "save/classic/lf-classic-save-tree.h"
#include "save/classic/lf-classic-records.h"
#include "save/classic/lf-classic-save-vars.h"
#include "save/classic/lf-classic-saves.h"
#include "save/classic/lf-classic-import.h"

/*
 * M6 (towns, NPCs, talk, factions, guilds, commerce, crime, live
 * quests; docs/design/m6-contract.org).
 */
#include "society/lf-faction-table.h"
#include "society/lf-guild.h"
#include "society/lf-guild-manager.h"
#include "world/lf-building-directory.h"
#include "entity/lf-npc.h"
#include "entity/lf-city-navigation.h"
#include "entity/lf-mobile-npc.h"
#include "entity/lf-npc-manager.h"
#include "talk/lf-macro-context.h"
#include "talk/lf-macros.h"
#include "talk/lf-rumor-mill.h"
#include "talk/lf-talk-manager.h"
#include "economy/lf-trade.h"
#include "economy/lf-shop.h"
#include "economy/lf-bank.h"
#include "economy/lf-economy.h"
#include "economy/lf-bank-vault.h"
#include "crime/lf-crime-system.h"
#include "crime/lf-court.h"
#include "quest/lf-quest-lists.h"
#include "quest/lf-quest-session-world.h"
#include "ui/windows/talk/lf-ui-talk-window.h"
#include "ui/windows/merchant/lf-ui-merchant-window.h"
#include "ui/windows/bank/lf-ui-bank-window.h"
#include "ui/windows/tavern/lf-ui-tavern-window.h"
#include "ui/windows/guild/lf-ui-guild-window.h"
#include "ui/windows/court/lf-ui-court-window.h"
#include "ui/windows/quest/lf-ui-quest-journal-window.h"
#include "ui/windows/quest/lf-ui-quest-offer-window.h"
#include "ui/windows/quest/lf-ui-message-box.h"

/*
 * M7 contract (docs/design/m7-contract.org): the lanes merged by the
 * contract (special, movement, enemy AI; the render and performance
 * lanes added functions to headers already listed) and the main quest.
 */
#include "magic/artifacts/lf-artifacts.h"
#include "magic/special/lf-daedra.h"
#include "magic/special/lf-curses.h"
#include "ui/windows/daedra/lf-ui-daedra-window.h"
#include "physics/lf-head-bobber.h"
#include "physics/lf-movement.h"
#include "physics/lf-water-renderer.h"
#include "entity/lf-nav-grid.h"
#include "media/lf-cinematics.h"
#include "quest/special/lf-main-quest.h"
#include "quest/lf-quest-certify.h"
#include "ui/windows/credits/lf-ui-credits-window.h"

/*
 * M7 units list any further public headers here, each in its own block.
 */

/* U7.1 (m7-mainquest) */

/* U7.2 (m7-certify) */

/* U7.3 (m7-parity) */
#include "transport/lf-transport.h"
#include "entity/lf-player-history.h"
#include "entity/lf-player-body.h"
#include "items/lf-book-catalog.h"
#include "world/lf-location-alerts.h"
#include "quest/lf-escort-faces.h"
#include "ui/windows/books/lf-ui-book-reader-window.h"
#include "ui/windows/transport/lf-ui-transport-window.h"
#include "ui/windows/history/lf-ui-player-history-window.h"
#include "ui/windows/input/lf-ui-input-box.h"
#include "ui/windows/teleport/lf-ui-teleport-window.h"
#include "ui/windows/hud/lf-ui-hud-extras.h"
#include "ui/windows/parity/lf-ui-parity.h"

/* U7.4 (m7-polish): items/lf-book-catalog.h, listed with U7.3's above
 * (both units wrote the catalog; merged at integration) */

/*
 * M6 units list any further public headers here, each in its own block.
 */

/* U6.2 (m6-society) */

/* U6.3 (m6-npcs) */

/* U6.4 (m6-talk) */

/* U6.5 (m6-economy) */

/* U6.6 (m6-crime) */
#include "crime/lf-crime-formulas.h"

/* U6.7 (m6-quests) */

/*
 * M5 units list any further public headers here, each in its own block.
 */

/* U5.2a (m5-effects-a) */

/* U5.2b (m5-effects-b) */
#include "magic/effects/lf-effect-queries.h"

/* U5.2c (m5-effects-c) */

/* U5.3 (m5-casting) */

/* U5.4 (m5-windows) */

/* U5.5 (m5-items) */

/*
 * M4 units list any further public headers here, each in its own block.
 */

/* U4.2 (m4-chargen) */

/* U4.3 (m4-progression) */

/* U4.4 + U4.5 (m4-music) */

/* U4.6 (m4-lighting) */

/* U4.7 (m4-frontend) */

/* U4.8 (m4-video) */
#include "media/lf-video-sequence.h"

/*
 * M3 units list any further public headers here, each in its own block.
 */

/* U3.1 (readers) */

/* U3.2 (rules) */

/* U3.3 (entities) */

/* U3.4 (items) */
#include "items/lf-item-builder.h"

/* U3.5 (combat) */

/* U3.6 (save) */

/* U3.7 (windows) */

/* U3.8 (audio) */
#include "audio/lf-sound-events.h"

/*
 * M2 units list any further public headers here, each in its own block
 * (separate blocks keep parallel merges conflict-free).
 */

/* U2.2 (scene geometry) */

/* U2.3 (physics) */

/* U2.4 (world spaces, game) */

/* U2.5 (interaction) */

/* U2.6 (session, new game) */

/* U2.7 (UI) */

/* U2.8 (script API) */
#include "features/lf-feature.h"

/* U8.1 (save conversion) */
#include "save/lf-save-upgrade.h"

/* U8.2 (quest log and guidance) */
#include "quest/lf-quest-guidance.h"
#include "quest/lf-quest-objective-source.h"
#include "ui/windows/guidance/lf-ui-quest-log-window.h"
#include "ui/windows/guidance/lf-ui-guidance.h"

/* U8.3 (action bars and macros) */
#include "actionbar/lf-equipment-sets.h"
#include "actionbar/lf-player-actions.h"
#include "actionbar/lf-action-bars.h"
#include "actionbar/lf-key-bindings.h"
#include "macro/lf-user-macro.h"
#include "macro/lf-macro-program.h"
#include "macro/lf-macro-runner.h"
#include "ui/windows/actionbar/lf-ui-action-bars.h"
#include "ui/windows/actionbar/lf-ui-macro-window.h"
#include "ui/windows/actionbar/lf-ui-keybind-window.h"

/* U8.4 (camera and HUD) */
#include "hud/lf-world-tooltip.h"
#include "hud/lf-quick-loot.h"
#include "hud/lf-target-frame.h"
#include "hud/lf-pickup-feed.h"
#include "hud/lf-hit-numbers.h"
#include "hud/lf-nameplates.h"
#include "hud/lf-interaction-wheel.h"
#include "hud/lf-hud-layout.h"
#include "hud/lf-hud.h"
#include "ui/windows/hud/lf-ui-hud-pieces.h"
#include "ui/windows/hud/lf-ui-hud-layout-window.h"

/* M8 (U8.5): the character windows and achievements */
#include "character/lf-skill-tracker.h"
#include "character/lf-reputation.h"
#include "achievement/lf-achievements.h"
#include "ui/windows/character/lf-ui-character-windows.h"

/* M8 (U8.7): formula hooks, mod settings, the agent, the mod settings window */
#include "rules/lf-formula-hooks.h"
#include "mod/lf-mod-settings.h"
#include "agent/lf-agent.h"
#include "ui/windows/mods/lf-ui-mod-settings-window.h"
/* M8 (U8.6): the front end */
#include "frontend/lf-profile.h"
#include "frontend/lf-graphics-preset.h"
#include "frontend/lf-screenshots.h"
#include "frontend/lf-feature-list.h"
#include "frontend/lf-tutorials.h"
#include "frontend/lf-dev-console.h"
#include "ui/windows/frontend/lf-ui-frontend-windows.h"
/* M8 (U8.8): colour presets, map pins, the way out, the sense pulse and
 * the lever echo */
#include "look/lf-colour-grade.h"
#include "explore/lf-map-pins.h"
#include "explore/lf-way-out.h"

/* M12: navigation (U12.1) */
#include "entity/lf-navigator.h"
#include "entity/lf-nav-mesh.h"
#include "explore/lf-dungeon-sense.h"
#include "ui/windows/explore/lf-ui-explore.h"
#include "interact/lf-bulletin-board.h"
#include "interact/lf-rosy.h"
#include "audio/lf-animal-sounds.h"
/* M11 (U11.1): gear tiers */
#include "gear/lf-gear-table.h"
#include "gear/lf-gear.h"
#include "ui/windows/gear/lf-ui-gear.h"
/* M11 (U11.2): elite and champion foes */
#include "foes/lf-foe-rank.h"
#include "foes/lf-foes.h"
#include "foes/lf-enemy-expansion.h"
/* M11 (U11.4): skills past 100, master perks, leveling, specialisations,
 * signature spells */
#include "mastery/lf-mastery-rules.h"
#include "mastery/lf-mastery.h"

/* M9 (U9.1): Daggerfall Unity loose files, replacement packs, the Overhauls window */
#include "audio/lf-ogg.h"
#include "audio/lf-mp3.h"
#include "replace/lf-dfu-loose.h"
#include "replace/lf-overhauls.h"
#include "ui/windows/overhauls/lf-ui-overhauls-window.h"

/* M9 (U9.3): replacement and added models (also included by lf-assets.h) */
#include "assets/lf-model-registry.h"

/* M9 (U9.4): the opt-in Morrowind readers */
#include "mw/lf-mw-install.h"
#include "mw/lf-mw-bsa.h"
#include "mw/lf-mw-esm.h"
#include "mw/lf-mw-records.h"
#include "mw/lf-mw-nif.h"
#include "mw/lf-mw-mesh.h"
#include "mw/lf-mw-animation.h"
#include "mw/lf-mw-vfs.h"
#include "mw/lf-mw-skeleton.h"
#include "mw/lf-mw-catalog.h"
#include "mw/lf-mw-body.h"
#include "mw/lf-mw-item-map.h"
#include "mw/lf-mw-moves.h"
#include "mw/lf-mw-actor.h"
#include "mw/lf-mw-layer.h"
#include "game/lf-game-mw.h"

/* M9 (U9.5): the world-data replacement layer */
#include "worlddata/lf-world-data.h"

/* M10 (U10.1): the map system */
#include "map/lf-map-transform.h"
#include "map/lf-map-floors.h"
#include "map/lf-map-model.h"
#include "map/lf-map-canvas.h"
#include "map/lf-map-ink.h"
#include "map/lf-held-map.h"
#include "ui/windows/map/lf-ui-map-view.h"
#include "ui/windows/map/lf-ui-map-window.h"

/* M10 (U10.2): roads, real-time travel, the Portal Stone, carriages */
#include "travel/lf-roads.h"
#include "travel/lf-journey.h"
#include "travel/lf-portal-stone.h"
#include "travel/lf-carriages.h"
#include "travel/lf-travel-view.h"
#include "ui/windows/travel/lf-ui-journey.h"

/* M10 (U10.3): steeds and wagons, the merchant yards, the holdings */
#include "steeds/lf-steeds.h"
#include "ui/windows/steeds/lf-ui-steeds.h"

/* M10 (U10.4): parkour and climbing (lf-parkour.h also comes with lf-player-motor.h) */
#include "physics/lf-parkour.h"
#include "ui/lf-parkour-hands.h"

/* M11 (U11.5): combat feel */
#include "feel/lf-combat-feel.h"
/* M12 (U12.2): tactics, poise, weapon techniques */
#include "combat/lf-combat-wear.h"
#include "combat/lf-poise.h"
#include "combat/lf-weapon-technique.h"
#include "physics/lf-prop-cover.h"
/* M12 (U12.3): revenants and feuds */
#include "foes/lf-revenant.h"
#include "foes/lf-revenants.h"
#include "ui/windows/revenants/lf-ui-revenants.h"

/* M12 (U12.5): delves */
#include "delves/lf-delve-rules.h"
#include "delves/lf-delves.h"
#include "ui/windows/delves/lf-ui-delves.h"
#include "ui/windows/mastery/lf-ui-perks.h"

/* M17 (U17.2): bot brains, actors, parties, the session's bots */
#include "bots/lf-actor.h"
#include "bots/lf-player-actor.h"
#include "bots/lf-body-actor.h"
#include "bots/lf-bot-party.h"
#include "bots/lf-bot.h"
#include "bots/lf-bots.h"

/* mods (depend on the hooks, config, VFS and the libregnum scripting layer) */
#include "scripting/lf-script-api.h"
#include "mod/lf-mod-host.h"

/* M9 (U9.2): Daggerfall Unity .dfmod bundles (UnityFS) as VFS overlay sources */
#include "formats/lf-unity-bundle.h"
#include "vfs/lf-vfs-source.h"
#include "mod/lf-dfmod.h"
#include "mod/lf-dfmod-settings.h"
#include "mod/lf-dfmod-library.h"

/* asset packs: the catalogue, the installed packs, the Nexus Mods client */
#include "assets/lf-asset-catalog.h"
#include "assets/lf-asset-store.h"
#include "assets/lf-nexus-client.h"

/* M9 (U9.6): localization */
#include "l10n/lf-l10n.h"

/* M12 (U12.4): the town watch fighting monsters in town */
#include "crime/lf-town-watch.h"

/* M13 (U13.1): professions and fishing */
#include "professions/lf-materials-bag.h"
#include "professions/lf-timing-act.h"
#include "professions/lf-professions-table.h"
#include "professions/lf-professions.h"
#include "professions/lf-fishing.h"
#include "ui/windows/professions/lf-ui-professions.h"

/* M13 (U13.2): world quests */
#include "worldquests/lf-world-quest-template.h"
#include "worldquests/lf-world-quest-objective.h"
#include "worldquests/lf-world-quest-objectives.h"
#include "worldquests/lf-world-quest.h"
#include "worldquests/lf-world-quests.h"
#include "ui/windows/worldquests/lf-ui-world-quests.h"

/* M13 (U13.3): hunts */
#include "hunts/lf-prey.h"
#include "hunts/lf-hunts.h"
#include "ui/windows/hunts/lf-ui-hunts.h"

/* M13 (U13.4): custom dungeons, Oblivion gates and world bosses */
#include "world/lf-custom-dungeon.h"
#include "events/lf-gates.h"
#include "events/lf-world-bosses.h"

/* M13 (U13.5): real estate, businesses, investments, their windows */
#include "estate/lf-estate-market.h"
#include "estate/lf-ledger.h"
#include "estate/lf-estate.h"
#include "estate/lf-stock-source.h"
#include "estate/lf-business.h"
#include "estate/lf-investments.h"
#include "ui/windows/estate/lf-ui-estate.h"

/* M13 (U13.6): the living world */
#include "living/lf-day-plan.h"
#include "living/lf-living.h"
#include "living/lf-farm-raids.h"

/* M13 (U13.7): survival */
#include "survival/lf-survival.h"
#include "ui/windows/survival/lf-ui-survival.h"
#include "ui/windows/survival/lf-ui-survival-window.h"

/* M13 (U13.8): law and standing */
#include "crime/lf-law.h"
#include "ui/windows/law/lf-ui-law-window.h"

/* M13 (U13.9): things to do */
#include "activities/lf-activity-games.h"
#include "activities/lf-arena-league.h"
#include "activities/lf-bounty-board.h"
#include "activities/lf-family-line.h"
#include "activities/lf-world-lore.h"
#include "activities/lf-activities.h"
#include "ui/windows/activities/lf-ui-activities.h"

/* M14 (U14.1): shadows, volumetric air, clustered lights, interior
 * lighting rules, colour lookup tables */
#include "look/lf-render-quality.h"
#include "look/lf-look-luts.h"

/* M14 (U14.2): the enhanced sky and weather */
#include "world/lf-atmosphere.h"
#include "world/lf-sky-view.h"

/* M14 (U14.3): the world look (water, windows, haze, horizon, landforms, grass, trees) */
#include "look/lf-world-look.h"
#include "look/lf-animal-frames.h"

/* M14 (U14.5): weapon glow, blood decals, the first-person widgets */
#include "effects/lf-weapon-glow.h"
#include "effects/lf-decals.h"
#include "effects/lf-fp-widgets.h"

/* M14 (U14.6): immersive footsteps and armour sway, Better Ambience
 * (reverb zones, underwater low-pass, dungeon fog), sound beds */
#include "audio/lf-footsteps.h"
#include "audio/lf-better-ambience.h"
#include "audio/lf-sound-beds.h"

/* M14 (U14.7): VR: the tracking-to-world rig, gestures, the UI panel, the headset layer */
#include "vr/lf-vr-rig.h"
#include "vr/lf-vr-gesture.h"
#include "vr/lf-vr-panel.h"
#include "vr/lf-vr-keyboard.h"
#include "vr/lf-vr.h"

/* M14 (U14.8): accessibility and the retro view */
#include "look/lf-accessibility.h"
/* M15 (U15.1): sailing, deep water, the harbours (lf-seabed.h also comes
 * with lf-terrain-sampler.h) */
#include "sea/lf-seabed.h"
#include "sea/lf-ship.h"
#include "sea/lf-harbour.h"
#include "sea/lf-sea.h"
#include "ui/windows/sea/lf-ui-sea.h"
#include "sea/lf-naval.h"

/* M15 (U15.3): Captain's Sea, cabins, detailed ships, ocean holes, the
 * Eltheric Ocean */
#include "captain/lf-sea-objective.h"
#include "captain/lf-sea-trade.h"
#include "captain/lf-sea-contract.h"
#include "captain/lf-sea-chart.h"
#include "captain/lf-eltheric.h"
#include "captain/lf-captain.h"
#include "ui/windows/captain/lf-ui-captain.h"

/* M16 (U16.1): online: the wire, the server, the client */
#include "online/lf-online-protocol.h"
#include "online/lf-online-tls.h"
#include "online/lf-server-config.h"
#include "online/lf-server-store.h"
#include "online/lf-server-accounts.h"
#include "online/lf-server.h"
/* M16 (U16.5): server-side mods */
#include "online/lf-server-mods.h"
#include "online/lf-online-client.h"
#include "ui/windows/online/lf-ui-online-window.h"
/* M18 (U18.1): player trade and the auction houses */
#include "online/lf-online-market.h"
#include "online/lf-server-item-authority.h"
#include "online/lf-server-delivery.h"
#include "online/lf-server-market.h"
#include "online/lf-online-goods.h"
#include "ui/windows/online/lf-ui-market-window.h"
/* M18 (U18.2): online professions and crafting orders */
#include "online/lf-online-crafting.h"
#include "online/lf-server-crafting-world.h"
#include "online/lf-server-crafting.h"
#include "ui/windows/online/lf-ui-crafting-window.h"
/* M18 (U18.3): online real estate, businesses, investments, the warden */
#include "online/lf-online-estate.h"
#include "online/lf-server-estate.h"
#include "ui/windows/online/lf-ui-realty-window.h"
/* M18 integration: the realm characters as the market's item authority */
#include "online/lf-server-character-authority.h"

/* M16 (U16.2): presence: chat, roster, friends, moderation, peers */
#include "online/lf-online-social.h"
#include "online/lf-server-social.h"
#include "online/lf-online-presence.h"
#include "ui/windows/online/lf-ui-chat-window.h"
#include "ui/windows/online/lf-ui-roster-window.h"

/* M16 (U16.3): parties and raid groups */
#include "online/lf-online-party.h"
#include "online/lf-server-groups.h"
#include "online/lf-party-frames.h"

/* M16 (U16.4): multiboxing */
#include "online/lf-multibox-link.h"
#include "online/lf-multibox.h"

/* tooling lane: --sandbox */
#include "sandbox/lf-sandbox.h"
/* M17 (U17.1): the shared world */
#include "online/lf-server-room-source.h"
#include "online/lf-server-world.h"
#include "online/lf-server-session-source.h"
#include "online/lf-online-world.h"

/* M17 (U17.3): server bots */
#include "online/lf-server-actor.h"
#include "online/lf-server-bot-party.h"
#include "online/lf-server-bots.h"
/* M19 (U19.1): the group finder */
#include "online/lf-online-finder.h"
#include "online/lf-server-finder.h"
#include "ui/windows/finder/lf-ui-finder-window.h"
/* M19 (U19.2): player against player */
#include "online/lf-online-pvp.h"
#include "online/lf-server-pvp.h"
#include "ui/windows/online/lf-ui-pvp-window.h"

/* M19 (U19.3): world raids */
#include "online/lf-server-raids.h"

/* M19 (U19.4): big content: sigils, the Firmament, super dungeons, Elite
 * Gates, the sea serpent */
#include "bigcontent/lf-group-scale.h"
#include "bigcontent/lf-content-defs.h"
#include "bigcontent/lf-content-ledger.h"
#include "bigcontent/lf-serpent-fight.h"
#include "bigcontent/lf-super-wing.h"
#include "bigcontent/lf-big-content.h"
#include "bigcontent/lf-server-content.h"

/* M21 (U21.1): controllers, the one-click setup, the pad's window navigation */
#include "controller/lf-controller.h"
#include "ui/lf-ui-nav.h"

/* M21 (U21.2): the appearance collection and transmogrification */
#include "transmog/lf-transmog.h"
#include "ui/windows/transmog/lf-ui-transmog.h"

/* M21 (U21.3): WoW style item tooltips, extensible by mods */
#include "tooltip/lf-tooltip-provider.h"
#include "tooltip/lf-item-tooltips.h"
#include "ui/windows/tooltip/lf-ui-item-tooltip.h"

/* M21 (U21.4): the loot filter and its editor */
#include "loot/lf-loot-filter.h"
#include "ui/windows/lootfilter/lf-ui-loot-filter-window.h"

/* M21 (U21.5): photo mode over libregnum's LrgPhotoMode */
#include "photo/lf-photo.h"
/* gaps (G10): photo mode's JPEG and WebP files */
#include "photo/lf-photo-export.h"

/* M21 (U21.6): WoW style death, spirit healers and resurrection stones */
#include "spirit/lf-spirit-rules.h"
#include "spirit/lf-spirit.h"

/* tab targeting: the target, the focus, auto-attack (combat.tab-targeting) */
#include "combat/lf-targeting.h"

/* G7 (U8.2): the exterior walking planner */
#include "world/lf-exterior-path.h"

/* G7 (U8.8): the picker window (bookshelves, map pins) */
#include "ui/windows/picker/lf-ui-picker-window.h"

/* M22 (U22.1): headless control: the command layer, the control socket, autoplay */
#include "control/lf-control.h"
#include "control/lf-autoplay.h"

/* M24: the brain, a decision model that plays the game */
#include "brain/lf-brain.h"
/* M22 (U22.2): the MCP server, AI agents playing a character */
#include "mcp/lf-mcp-server.h"

/* M22 (U22.3): multibox layouts on gowl, the box controller and channel */
#include "multibox/lf-box-layout.h"
#include "multibox/lf-gowl-client.h"
#include "multibox/lf-box-placer.h"
#include "multibox/lf-box-controller.h"
#include "multibox/lf-box-client.h"
#include "multibox/lf-box-launch.h"

/* M23 (U23.4): airships, drafty secret doors, sitting, chalk marks */
#include "travel/lf-airship.h"
#include "audio/lf-drafty-doors.h"
#include "game/lf-seat.h"
#include "items/lf-chalk.h"
#include "items/lf-harvest.h"

/* M23 (U23.5): bards, thief tools, little events, the city sheet */
#include "society/lf-bards.h"
#include "items/lf-thief-gear.h"
#include "quest/lf-little-events.h"
#include "quest/lf-courier.h"

#undef LIBREFALL_INSIDE

#endif /* LIBREFALL_H */
