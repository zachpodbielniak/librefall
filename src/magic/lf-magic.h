/*
 * lf-magic.h - the session's magic system
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M5 contract (U5.0), implemented by the contract.  Ported from Daggerfall
 * Unity's EntityEffectBroker.cs (the magic round clock, standard spells)
 * and StartGameBehaviour.SetStartingSpells (MIT License, Copyright (C)
 * 2009-2023 Daggerfall Workshop).  See docs/magic/effects.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_MAGIC_H
#define LF_MAGIC_H

#include <glib-object.h>

#include "lf-types.h"
#include "config/lf-config.h"
#include "hooks/lf-hook-bus.h"
#include "vfs/lf-vfs.h"
#include "formats/lf-class-file.h"
#include "formats/lf-spells-std.h"
#include "formats/lf-magic-def.h"
#include "world/lf-world-time.h"
#include "magic/lf-effect-bundle.h"

G_BEGIN_DECLS

/**
 * LF_MAGIC_MAX_CATCHUP_ROUNDS:
 *
 * Most magic rounds one update runs after a long time skip (two days of
 * minutes; DFU `maxCatchupDays`).
 */
#define LF_MAGIC_MAX_CATCHUP_ROUNDS (2 * 24 * 60)

/**
 * LF_MAGIC_MOD_SPELLS_FILE:
 *
 * The text asset mods add spell records with (Daggerfall Unity's
 * `SpellRecords.json`), merged over SPELLS.STD by lf_magic_new().
 */
#define LF_MAGIC_MOD_SPELLS_FILE "SpellRecords.json"

#define LF_TYPE_MAGIC (lf_magic_get_type())

G_DECLARE_FINAL_TYPE(LfMagic, lf_magic, LF, MAGIC, GObject)

/**
 * LfMagic:
 *
 * The session's magic system (GPU-free, owned by #LfSession,
 * lf_session_get_magic()): the #LfEffectRegistry with every built-in
 * effect and the standard spells of the user's SPELLS.STD
 * (`magic.spells-path`, else ARENA2/SPELLS.STD or the DAGGER directory;
 * without it one message and no standard spells: starting spells, guild
 * spells and MAGIC.DEF's spell enchantments are then empty), MAGIC.DEF
 * (optional), the mods' spell records (every %LF_MAGIC_MOD_SPELLS_FILE on
 * the VFS, lf_effect_registry_merge_spell_records()), the magic round
 * clock and the class starting spells (data/tables/starting-spells.yaml).
 *
 * lf_magic_update() runs every tick after the entities: one magic round
 * per game minute passed (at most %LF_MAGIC_MAX_CATCHUP_ROUNDS at once;
 * each round runs lf_effect_manager_magic_round() of the player and every
 * entity, then emits %LF_HOOK_MAGIC_ROUND), then
 * lf_effect_manager_update() of each.
 */

/**
 * lf_magic_new:
 * @config: the configuration (`magic.spells-path`)
 * @hooks: (nullable): the bus for %LF_HOOK_MAGIC_ROUND
 * @vfs: (nullable): the mounted ARENA2 (SPELLS.STD, MAGIC.DEF)
 *
 * Never fails: a missing file is reported once with g_message(), a
 * broken file (and an explicitly configured `magic.spells-path` that
 * does not load) with g_warning(); the corresponding data stays empty.
 *
 * Returns: (transfer full): the magic system
 */
LfMagic *
lf_magic_new(
	LfConfig  *config,
	LfHookBus *hooks,
	LfVfs     *vfs
);

/**
 * lf_magic_get_registry:
 * @self: an #LfMagic
 *
 * Returns: (transfer none): the session's effect registry
 */
LfEffectRegistry *
lf_magic_get_registry(LfMagic *self);

/**
 * lf_magic_get_spells:
 * @self: an #LfMagic
 *
 * Returns: (transfer none) (nullable): SPELLS.STD, %NULL when absent
 */
LfSpellsStd *
lf_magic_get_spells(LfMagic *self);

/**
 * lf_magic_get_magic_def:
 * @self: an #LfMagic
 *
 * Returns: (transfer none) (nullable): MAGIC.DEF, %NULL when absent
 */
LfMagicDef *
lf_magic_get_magic_def(LfMagic *self);

/**
 * lf_magic_set_spells:
 * @self: an #LfMagic
 * @spells: (nullable): standard spells (tests, tools)
 *
 * Replaces the standard spells (also in the registry).
 */
void
lf_magic_set_spells(
	LfMagic     *self,
	LfSpellsStd *spells
);

/**
 * lf_magic_set_magic_def:
 * @self: an #LfMagic
 * @magic_def: (nullable): magic item templates (tests, tools)
 */
void
lf_magic_set_magic_def(
	LfMagic    *self,
	LfMagicDef *magic_def
);

/**
 * lf_magic_reset_round_clock:
 * @self: an #LfMagic
 * @clock: the world time
 *
 * DFU `InitMagicRoundTimer`: the next round fires one game minute after
 * now.  The session calls it on a new game and after a load.
 */
void
lf_magic_reset_round_clock(
	LfMagic     *self,
	LfWorldTime *clock
);

/**
 * lf_magic_get_rounds:
 * @self: an #LfMagic
 *
 * Returns: magic rounds run since the last reset
 */
guint
lf_magic_get_rounds(LfMagic *self);

/**
 * lf_magic_update:
 * @self: an #LfMagic
 * @session: the session (player, entities, world time)
 * @delta: seconds of simulation
 *
 * The magic rounds due (see #LfMagic), then the managers' per-tick
 * update.  The first call after creation starts the clock.
 */
void
lf_magic_update(
	LfMagic   *self,
	LfSession *session,
	gdouble    delta
);

/**
 * lf_magic_run_rounds:
 * @self: an #LfMagic
 * @session: the session
 * @rounds: magic rounds to run now (tests, scripts)
 *
 * Runs @rounds rounds at once, as if as many game minutes passed.
 */
void
lf_magic_run_rounds(
	LfMagic   *self,
	LfSession *session,
	guint      rounds
);

/**
 * lf_magic_get_starting_spell_ids:
 * @self: an #LfMagic
 * @class_index: the classic class number 0 .. 17, -1 for a custom class
 * @career: (nullable): the career (custom classes)
 *
 * DFU `SetStartingSpells`: classes 0 .. 6 have a set
 * (data/tables/starting-spells.yaml); a custom class with a magic school
 * among its primary or major skills uses the Spellsword set (1).
 *
 * Returns: (transfer full) (element-type gint): the SPELLS.STD ids
 */
GArray *
lf_magic_get_starting_spell_ids(
	LfMagic        *self,
	gint            class_index,
	const LfCareer *career
);

/**
 * lf_magic_assign_starting_spells:
 * @self: an #LfMagic
 * @entity: the new player
 * @class_index: the classic class number, -1 for a custom class
 *
 * Adds the starting spells (lf_magic_get_starting_spell_ids() with the
 * entity's career) that SPELLS.STD has and the registry can convert to
 * the entity's spellbook.  #LfNewGame calls it.
 *
 * Returns: the number of spells added
 */
guint
lf_magic_assign_starting_spells(
	LfMagic  *self,
	LfEntity *entity,
	gint      class_index
);

/**
 * lf_magic_create_spell_bundle:
 * @self: an #LfMagic
 * @key: an effect key
 * @element: the element
 * @settings: (nullable): the effect settings; %NULL defaults
 *
 * DFU `CreateSpellBundle`: a caster-only spell of one effect.
 *
 * Returns: (transfer full): the bundle settings
 */
LfEffectBundleSettings *
lf_magic_create_spell_bundle(
	LfMagic                *self,
	const gchar            *key,
	LfEffectElement         element,
	const LfEffectSettings *settings
);

G_END_DECLS

#endif /* LF_MAGIC_H */
