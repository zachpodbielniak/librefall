/*
 * lf-curses.h - vampirism and lycanthropy gameplay around the curse effects
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M9 lane special (M11 U11.2).  The curse effects themselves (stage one
 * infections, stage two Vampirism-Curse and Lycanthropy-Curse: the
 * advantages, sun and holy damage, thirst, the urge to kill, the
 * shapechange) are U5.2c's (src/magic/effects/lf-effects-special.c,
 * lf-effects-diseases.c).  This module ports what Daggerfall Unity does
 * around them (MIT License, Copyright (C) 2009-2023 Daggerfall Workshop):
 *
 * - VampirismInfection / LycanthropyInfection: the warning dream video
 *   (ANIM0004.VID, ANIM0002.VID) after a day, the vampire's "death"
 *   (ANIM0012.VID), the region of infection deciding the clan
 *   (FormulaHelper.GetVampireClan from the user's FACTION.TXT), the wake
 *   in a random cemetery of the region and TEXT.RSC record 401;
 * - PlayerEntity.AssignPlayerVampireSpells: the clan's spells;
 * - RacialOverrideEffect / VampirismEffect / LycanthropyEffect: the
 *   rest and fast travel checks, the suppressed inventory, talk, crime
 *   and population while transformed, the compound race's name, heads
 *   and paper doll backgrounds, the wereclaws (WEAPON11.CIF), the attack
 *   voices, the racial quests every 38 days and the cure quests every 84
 *   days (PlayerEntity.StartRacialOverrideQuest), the cures
 *   (CurePcDisease's "cure vampirism" / "cure lycanthropy").
 *
 * Simulation only (headless): presentation requests (videos, TEXT.RSC
 * popups) and quest starts are signals the game and the quest machine
 * answer.  See docs/magic/curses.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CURSES_H
#define LF_CURSES_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "formats/lf-faction-file.h"
#include "formats/lf-maps-file.h"

G_BEGIN_DECLS

/**
 * LfCurse:
 * @LF_CURSE_NONE: no curse
 * @LF_CURSE_VAMPIRE: vampirism (stage two)
 * @LF_CURSE_WEREWOLF: werewolf lycanthropy (stage two)
 * @LF_CURSE_WEREBOAR: wereboar lycanthropy (stage two)
 *
 * The racial override curses of the player.
 */
typedef enum {
	LF_CURSE_NONE,
	LF_CURSE_VAMPIRE,
	LF_CURSE_WEREWOLF,
	LF_CURSE_WEREBOAR
} LfCurse;

GType lf_curse_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CURSE (lf_curse_get_type())

/**
 * LfCurseStage:
 * @LF_CURSE_STAGE_NONE: neither infected nor cursed
 * @LF_CURSE_STAGE_INFECTED: a stage one infection in its first day
 * @LF_CURSE_STAGE_DREAMED: a stage one infection past its warning dream
 * @LF_CURSE_STAGE_CURSED: the stage two curse
 *
 * How far an infection has gone.
 */
typedef enum {
	LF_CURSE_STAGE_NONE,
	LF_CURSE_STAGE_INFECTED,
	LF_CURSE_STAGE_DREAMED,
	LF_CURSE_STAGE_CURSED
} LfCurseStage;

GType lf_curse_stage_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CURSE_STAGE (lf_curse_stage_get_type())

/**
 * LfVampireClan:
 * @LF_VAMPIRE_CLAN_NONE: no clan
 * @LF_VAMPIRE_CLAN_VRASETH: the Vraseth
 * @LF_VAMPIRE_CLAN_HAARVENU: the Haarvenu
 * @LF_VAMPIRE_CLAN_THRAFEY: the Thrafey
 * @LF_VAMPIRE_CLAN_LYREZI: the Lyrezi (the default, as classic)
 * @LF_VAMPIRE_CLAN_MONTALION: the Montalion
 * @LF_VAMPIRE_CLAN_KHULARI: the Khulari
 * @LF_VAMPIRE_CLAN_GARLYTHI: the Garlythi
 * @LF_VAMPIRE_CLAN_ANTHOTIS: the Anthotis
 * @LF_VAMPIRE_CLAN_SELENU: the Selenu
 *
 * DFU `VampireClans`: the values are the clans' FACTION.TXT ids.
 */
typedef enum {
	LF_VAMPIRE_CLAN_NONE = 0,
	LF_VAMPIRE_CLAN_VRASETH = 150,
	LF_VAMPIRE_CLAN_HAARVENU = 151,
	LF_VAMPIRE_CLAN_THRAFEY = 152,
	LF_VAMPIRE_CLAN_LYREZI = 153,
	LF_VAMPIRE_CLAN_MONTALION = 154,
	LF_VAMPIRE_CLAN_KHULARI = 155,
	LF_VAMPIRE_CLAN_GARLYTHI = 156,
	LF_VAMPIRE_CLAN_ANTHOTIS = 157,
	LF_VAMPIRE_CLAN_SELENU = 158
} LfVampireClan;

GType lf_vampire_clan_get_type(void) G_GNUC_CONST;
#define LF_TYPE_VAMPIRE_CLAN (lf_vampire_clan_get_type())

/**
 * LfCurseRefusal:
 * @LF_CURSE_REFUSAL_NONE: allowed
 * @LF_CURSE_REFUSAL_NOT_SATED: a vampire who has not fed for a day may
 *   not rest (TEXT.RSC %LF_CURSES_TEXT_NOT_SATED)
 * @LF_CURSE_REFUSAL_SUNLIGHT: a vampire may not fast travel by day
 * @LF_CURSE_REFUSAL_SHAPECHANGED: a lycanthrope in beast form has no
 *   inventory and gets no answer when talking
 *
 * Why the curse refused an action (DFU `CheckStartRest`,
 * `CheckFastTravel`, `GetSuppressInventory`, `GetSuppressTalk`).
 */
typedef enum {
	LF_CURSE_REFUSAL_NONE,
	LF_CURSE_REFUSAL_NOT_SATED,
	LF_CURSE_REFUSAL_SUNLIGHT,
	LF_CURSE_REFUSAL_SHAPECHANGED
} LfCurseRefusal;

GType lf_curse_refusal_get_type(void) G_GNUC_CONST;
#define LF_TYPE_CURSE_REFUSAL (lf_curse_refusal_get_type())

/**
 * LF_CURSES_TEXT_NOT_SATED:
 *
 * TEXT.RSC record a vampire's refused rest shows (DFU `notSatedTextID`).
 */
#define LF_CURSES_TEXT_NOT_SATED (36)

/**
 * LF_CURSES_TEXT_DEATH_IS_NOT_ETERNAL:
 *
 * TEXT.RSC record shown when the vampire wakes (DFU
 * `deathIsNotEternalTextID`).
 */
#define LF_CURSES_TEXT_DEATH_IS_NOT_ETERNAL (401)

/**
 * LF_CURSES_VIDEO_VAMPIRE_DREAM:
 *
 * The vampirism infection's warning dream.
 */
#define LF_CURSES_VIDEO_VAMPIRE_DREAM "ANIM0004.VID"

/**
 * LF_CURSES_VIDEO_VAMPIRE_DEATH:
 *
 * The vampire's "death" before the curse.
 */
#define LF_CURSES_VIDEO_VAMPIRE_DEATH "ANIM0012.VID"

/**
 * LF_CURSES_VIDEO_LYCANTHROPE_DREAM:
 *
 * The lycanthropy infections' warning dream.
 */
#define LF_CURSES_VIDEO_LYCANTHROPE_DREAM "ANIM0002.VID"

/**
 * LF_CURSES_QUEST_CURE_VAMPIRISM:
 *
 * The classic vampirism cure quest.
 */
#define LF_CURSES_QUEST_CURE_VAMPIRISM "$CUREVAM"

/**
 * LF_CURSES_QUEST_CURE_LYCANTHROPY:
 *
 * The classic lycanthropy cure quest.
 */
#define LF_CURSES_QUEST_CURE_LYCANTHROPY "$CUREWER"

/**
 * LF_CURSES_QUEST_VAMPIRE_INITIAL:
 *
 * The first quest of a new vampire's clan.
 */
#define LF_CURSES_QUEST_VAMPIRE_INITIAL "P0A01L00"

/**
 * LF_CURSES_RACIAL_QUEST_MINUTES:
 *
 * Game minutes between racial quests (38 days,
 * PlayerEntity.StartRacialOverrideQuest(false)).
 */
#define LF_CURSES_RACIAL_QUEST_MINUTES (54720u)

/**
 * LF_CURSES_CURE_QUEST_MINUTES:
 *
 * Game minutes between cure quests (84 days).
 */
#define LF_CURSES_CURE_QUEST_MINUTES (120960u)

/* --- queries on an effect manager (any host; the player in practice) --- */

/**
 * lf_curses_get_curse:
 * @manager: an #LfEffectManager
 *
 * Returns: the host's stage two curse, %LF_CURSE_NONE without one
 */
LfCurse
lf_curses_get_curse(LfEffectManager *manager);

/**
 * lf_curses_get_infection:
 * @manager: an #LfEffectManager
 *
 * Returns: the curse a running stage one infection leads to,
 *   %LF_CURSE_NONE without one
 */
LfCurse
lf_curses_get_infection(LfEffectManager *manager);

/**
 * lf_curses_get_stage:
 * @manager: an #LfEffectManager
 *
 * Returns: how far the host's infection or curse has gone
 */
LfCurseStage
lf_curses_get_stage(LfEffectManager *manager);

/**
 * lf_curses_infect:
 * @manager: an #LfEffectManager
 * @curse: the curse the infection leads to
 *
 * Assigns the stage one infection of @curse (quests, scripts, tests; the
 * monster hits of lf_effects_attach() infect by themselves).  A host
 * that already has a curse ignores it, as DFU.
 *
 * Returns: %TRUE when the infection runs
 */
gboolean
lf_curses_infect(
	LfEffectManager *manager,
	LfCurse          curse
);

/**
 * lf_curses_make_cursed:
 * @manager: an #LfEffectManager
 * @curse: the curse
 * @clan: the vampire's clan (%LF_VAMPIRE_CLAN_NONE: Lyrezi); ignored for
 *   lycanthropy
 *
 * Gives the host the stage two curse at once with its spells, as the
 * classic save import and DFU's console do (no videos, no cemetery).
 *
 * Returns: %TRUE when the host has @curse afterwards
 */
gboolean
lf_curses_make_cursed(
	LfEffectManager *manager,
	LfCurse          curse,
	LfVampireClan    clan
);

/**
 * lf_curses_cure:
 * @manager: an #LfEffectManager
 *
 * Cures the host's curse or infection (DFU quest action "cure
 * vampirism" / "cure lycanthropy", EndVampirism, EndLycanthropy): the
 * curse goes at the next magic round with its spells; a vampire's clan
 * is remembered as the previous clan.
 *
 * Returns: %TRUE when there was something to cure
 */
gboolean
lf_curses_cure(LfEffectManager *manager);

/**
 * lf_curses_get_vampire_clan:
 * @manager: an #LfEffectManager
 *
 * Returns: the host's clan, %LF_VAMPIRE_CLAN_NONE when no vampire
 */
LfVampireClan
lf_curses_get_vampire_clan(LfEffectManager *manager);

/**
 * lf_curses_set_vampire_clan:
 * @manager: an #LfEffectManager
 * @clan: the clan
 *
 * Moves the host's vampirism to @clan: the clan's advantages follow at
 * the next round and the spellbook's vampire spells are replaced by the
 * common ones and @clan's (DFU AssignPlayerVampireSpells).
 *
 * Returns: %FALSE when the host is no vampire or @clan is none
 */
gboolean
lf_curses_set_vampire_clan(
	LfEffectManager *manager,
	LfVampireClan    clan
);

/**
 * lf_curses_teach_spells:
 * @manager: an #LfEffectManager
 *
 * Adds the curse's missing spells to the host's spellbook (vampires:
 * the common spells and the clan's; lycanthropes: the shapechange, with
 * no casting animation), each at minimum casting cost and tagged.
 *
 * Returns: the number of spells added
 */
guint
lf_curses_teach_spells(LfEffectManager *manager);

/**
 * lf_curses_is_sated:
 * @manager: an #LfEffectManager
 *
 * Returns: a vampire fed within the last day, or a lycanthrope without
 *   the urge to kill; %TRUE for uncursed hosts
 */
gboolean
lf_curses_is_sated(LfEffectManager *manager);

/**
 * lf_curses_feed:
 * @manager: an #LfEffectManager
 *
 * Sates the host's curse now (a vampire's feeding strike, a
 * lycanthrope's innocent kill; DFU's vamp_feedme).
 */
void
lf_curses_feed(LfEffectManager *manager);

/**
 * lf_curses_is_transformed:
 * @manager: an #LfEffectManager
 *
 * Returns: %TRUE while a lycanthrope is in beast form
 */
gboolean
lf_curses_is_transformed(LfEffectManager *manager);

/**
 * lf_curses_shapechange:
 * @manager: an #LfEffectManager
 * @force: change even within a day of the last change
 *
 * A lycanthrope's change into the beast or back (DFU MorphSelf: once a
 * day into the beast unless forced or wearing Hircine's Ring; health
 * refills; the hands empty).
 *
 * Returns: %TRUE when the form changed
 */
gboolean
lf_curses_shapechange(
	LfEffectManager *manager,
	gboolean         force
);

/* --- the curse's rules for other systems --- */

/**
 * lf_curses_check_rest:
 * @manager: the player's #LfEffectManager
 *
 * DFU `CheckStartRest`.
 *
 * Returns: %LF_CURSE_REFUSAL_NOT_SATED for a vampire who has not fed
 *   for a day, else %LF_CURSE_REFUSAL_NONE
 */
LfCurseRefusal
lf_curses_check_rest(LfEffectManager *manager);

/**
 * lf_curses_check_fast_travel:
 * @manager: the player's #LfEffectManager
 * @clock: (nullable): the world clock
 *
 * DFU `CheckFastTravel`.
 *
 * Returns: %LF_CURSE_REFUSAL_SUNLIGHT for a vampire by day, else
 *   %LF_CURSE_REFUSAL_NONE
 */
LfCurseRefusal
lf_curses_check_fast_travel(
	LfEffectManager *manager,
	LfWorldTime     *clock
);

/**
 * lf_curses_check_inventory:
 * @manager: the player's #LfEffectManager
 *
 * DFU `GetSuppressInventory`.
 *
 * Returns: %LF_CURSE_REFUSAL_SHAPECHANGED in beast form
 */
LfCurseRefusal
lf_curses_check_inventory(LfEffectManager *manager);

/**
 * lf_curses_check_talk:
 * @manager: the player's #LfEffectManager
 *
 * DFU `GetSuppressTalk`.
 *
 * Returns: %LF_CURSE_REFUSAL_SHAPECHANGED in beast form
 */
LfCurseRefusal
lf_curses_check_talk(LfEffectManager *manager);

/**
 * lf_curses_refusal_message:
 * @refusal: a refusal
 *
 * The HUD line of a refusal that has no TEXT.RSC record (DFU's English
 * strings, Daggerfall Unity text table, MIT).
 *
 * Returns: (nullable): the message, %NULL for none and
 *   %LF_CURSE_REFUSAL_NOT_SATED (show %LF_CURSES_TEXT_NOT_SATED)
 */
const gchar *
lf_curses_refusal_message(LfCurseRefusal refusal);

/**
 * lf_curses_suppresses_crime:
 * @manager: the player's #LfEffectManager
 *
 * Returns: %TRUE when crimes are not recorded (a lycanthrope in beast
 *   form, DFU `SuppressCrime`)
 */
gboolean
lf_curses_suppresses_crime(LfEffectManager *manager);

/**
 * lf_curses_suppresses_population:
 * @manager: the player's #LfEffectManager
 *
 * Returns: %TRUE when town population does not spawn (beast form, DFU
 *   `SuppressPopulationSpawns`)
 */
gboolean
lf_curses_suppresses_population(LfEffectManager *manager);

/**
 * lf_curses_suppresses_combat_voices:
 * @manager: the player's #LfEffectManager
 *
 * Returns: %TRUE when the optional combat voices are replaced by the
 *   beast's (DFU `SuppressOptionalCombatVoices`)
 */
gboolean
lf_curses_suppresses_combat_voices(LfEffectManager *manager);

/**
 * lf_curses_get_weapon_type:
 * @manager: the player's #LfEffectManager
 * @weapon_type: the weapon type the hands hold
 *
 * DFU `SetFPSWeapon`: the beast fights with its claws.
 *
 * Returns: %LF_WEAPON_TYPE_WERECREATURE in beast form (WEAPON11.CIF,
 *   the high pitched swing, no draw sound), else @weapon_type
 */
LfWeaponType
lf_curses_get_weapon_type(
	LfEffectManager *manager,
	LfWeaponType     weapon_type
);

/**
 * lf_curses_roll_attack_sound:
 * @manager: the player's #LfEffectManager
 * @gender: the player's gender
 * @random: the random source
 *
 * The voice of the player's strike that hit (DFU `OnWeaponHitEntity`
 * of LycanthropyEffect: in beast form attack 10%, else bark 20%;
 * `GetCustomRaceGenderAttackSoundData` of VampirismEffect: bark 20%, else
 * attack, by gender).
 *
 * Returns: a DAGGER.SND clip, -1 for none
 */
gint
lf_curses_roll_attack_sound(
	LfEffectManager *manager,
	LfMobileGender   gender,
	LfRandom        *random
);

/**
 * lf_curses_get_race_name:
 * @manager: the player's #LfEffectManager
 *
 * The compound race's name (DFU's "vampire", "werewolf", "wereboar").
 *
 * Returns: (nullable): the name, %NULL without a curse
 */
const gchar *
lf_curses_get_race_name(LfEffectManager *manager);

/**
 * lf_curses_get_head_image:
 * @manager: the player's #LfEffectManager
 * @race: the player's birth race
 * @gender: the player's gender
 * @out_file: (out) (transfer none): the ARENA2 image file
 * @out_record: (out): the record (CIF) or 0 (IMG)
 *
 * DFU `GetCustomHeadImageData`: vampires have one head per birth race
 * and gender (VAMP00I0.CIF: females race - 1, males 8 + race - 1);
 * lycanthropes in beast form the beast's head (WERE01I0.IMG wolf,
 * WERE00I0.IMG boar).
 *
 * Returns: %TRUE when the curse replaces the head
 */
gboolean
lf_curses_get_head_image(
	LfEffectManager  *manager,
	LfRace            race,
	LfMobileGender    gender,
	const gchar     **out_file,
	gint             *out_record
);

/**
 * lf_curses_get_paper_doll_background:
 * @manager: the player's #LfEffectManager
 * @out_file: (out) (transfer none): the ARENA2 image file
 * @out_rect: (out caller-allocates) (array fixed-size=4): x, y, width,
 *   height of the sub-image (of a 125 x 198 image)
 *
 * DFU `GetCustomPaperDollBackgroundTexture`: SCBG08I0.IMG for vampires,
 * WOLF00I0.IMG / BOAR00I0.IMG in beast form, cut at (8, 7, 110, 184).
 *
 * Returns: %TRUE when the curse replaces the background
 */
gboolean
lf_curses_get_paper_doll_background(
	LfEffectManager  *manager,
	const gchar     **out_file,
	gint             *out_rect
);

/**
 * lf_curses_suppresses_paper_doll:
 * @manager: the player's #LfEffectManager
 *
 * Returns: %TRUE when the paper doll shows no body and no items (beast
 *   form, DFU `SuppressPaperDollBodyAndItems`)
 */
gboolean
lf_curses_suppresses_paper_doll(LfEffectManager *manager);

/* --- clans and places --- */

/**
 * lf_vampire_clan_get_name:
 * @clan: a clan
 *
 * Returns: (nullable): the clan's name ("Lyrezi"), %NULL for none
 */
const gchar *
lf_vampire_clan_get_name(LfVampireClan clan);

/**
 * lf_curses_clan_for_region:
 * @factions: (nullable): FACTION.TXT
 * @region: a region index
 *
 * DFU `FormulaHelper.GetVampireClan`: the `vam` faction of the region's
 * province faction (type 7).
 *
 * Returns: the clan, %LF_VAMPIRE_CLAN_LYREZI when unknown (as classic)
 */
LfVampireClan
lf_curses_clan_for_region(
	LfFactionFile *factions,
	gint           region
);

/**
 * lf_curses_pick_cemetery:
 * @maps: MAPS.BSA
 * @region: a region index
 * @random: the random source
 *
 * DFU `VampirismInfection.GetRandomCemetery`: a random location of
 * @region whose dungeon is a cemetery.
 *
 * Returns: (transfer full) (nullable): the location, %NULL when the
 *   region has none
 */
LfLocation *
lf_curses_pick_cemetery(
	LfMapsFile *maps,
	gint        region,
	LfRandom   *random
);

/* --- the session's curse keeper --- */

#define LF_TYPE_CURSES (lf_curses_get_type())

G_DECLARE_FINAL_TYPE(LfCurses, lf_curses, LF, CURSES, GObject)

/**
 * LfCurses:
 *
 * Follows the session's player across ticks, new games and loads: it
 * notices infections (and the region they started in), their warning
 * dreams and the curse that follows, runs the vampire's transformation
 * (clan from the region of infection, cemetery, videos, record 401),
 * notices cures and starts the racial and cure quests on their days.
 * Its state is the session save's "curses" section.
 *
 * Signals:
 *
 * - #LfCurses::video-requested (name): the presentation plays an ARENA2
 *   VID (the dream, the death) and does not let a key skip it;
 * - #LfCurses::text-requested (record id): the presentation shows a
 *   TEXT.RSC record as a message box;
 * - #LfCurses::quest-requested (name, faction id, is cure): the quest
 *   machine starts quest @name; a %NULL name asks for a quest of the
 *   vampire guild group for faction id (DFU GetGuildQuest(Vampires));
 * - #LfCurses::transformed (#LfCurse): the player became @curse (after
 *   the transformation scene);
 * - #LfCurses::cured (#LfCurse): the player's curse ended; the quest
 *   machine ends its quests (DFU EndVampireQuests, EndLycanthropyQuests).
 */

/**
 * LfCursesQuestFunc:
 * @name: (nullable): a quest name, %NULL for a vampire guild quest
 * @faction_id: the clan's faction id for guild quests, else 0
 * @is_cure: a cure quest
 * @user_data: (closure): data given with the function
 *
 * Starts a racial quest; the quest machine plugs one in.
 *
 * Returns: %TRUE when a quest started
 */
typedef gboolean (*LfCursesQuestFunc)(const gchar *name,
                                      gint         faction_id,
                                      gboolean     is_cure,
                                      gpointer     user_data);

/**
 * lf_curses_new:
 * @session: the session
 *
 * Returns: (transfer full): a keeper for @session (weak)
 */
LfCurses *
lf_curses_new(LfSession *session);

/**
 * lf_curses_get_for_session:
 * @session: the session
 *
 * The session's keeper: lf_session_get_curses() (the session owns it,
 * updates it every tick and saves it as section "curses" since the M7
 * contract).
 *
 * Returns: (transfer none) (nullable): the keeper
 */
LfCurses *
lf_curses_get_for_session(LfSession *session);

/**
 * lf_curses_session_reset:
 * @self: an #LfCurses
 * @load: %TRUE after a load, %FALSE for a new game
 *
 * The keeper adopts the session's player as it is now (its curse,
 * infection and clan), unless @load is %TRUE and the load just restored
 * the "curses" section (lf_curses_restore_state()).  The session calls
 * it on %LF_HOOK_NEW_GAME and %LF_HOOK_LOAD.
 */
void
lf_curses_session_reset(
	LfCurses *self,
	gboolean  load
);

/**
 * lf_curses_update:
 * @self: an #LfCurses
 *
 * Follows the player's infection and curse once (the session tick):
 * new infections remember the region, dreams and the vampire's death
 * request their videos, a new vampire gets the clan of its region of
 * infection, wakes in a cemetery of the current region (when it has
 * one) and sees record 401, a cured curse emits #LfCurses::cured,
 * racial and cure quests start on their days.
 */
void
lf_curses_update(LfCurses *self);

/**
 * lf_curses_set_quest_func:
 * @self: an #LfCurses
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   starts racial quests
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Without a function quests are only signalled.
 */
void
lf_curses_set_quest_func(
	LfCurses          *self,
	LfCursesQuestFunc  func,
	gpointer           user_data,
	GDestroyNotify     destroy
);

/**
 * lf_curses_roll_quest:
 * @self: an #LfCurses
 * @is_cure: the 84 day cure roll rather than the 38 day racial roll
 *
 * DFU `StartQuest` of the player's curse: a vampire's cure quest at a
 * roll of 10 .. 100 below 30, its clan's first quest (P0A01L00) at 1 ..
 * 100 below 50 and, once started, a clan guild quest at the same odds;
 * a lycanthrope's cure quest at 1 .. 100 below 30 unless one already
 * runs.  The quest is signalled and handed to the quest function.
 *
 * Returns: %TRUE when a quest was requested
 */
gboolean
lf_curses_roll_quest(
	LfCurses *self,
	gboolean  is_cure
);

/**
 * lf_curses_get_infection_region:
 * @self: an #LfCurses
 *
 * Returns: the region the running infection started in, -1 when unknown
 */
gint
lf_curses_get_infection_region(LfCurses *self);

/**
 * lf_curses_get_previous_clan:
 * @self: an #LfCurses
 *
 * Returns: the clan of the player's last cured vampirism (DFU
 *   `PreviousVampireClan`)
 */
LfVampireClan
lf_curses_get_previous_clan(LfCurses *self);

/**
 * lf_curses_cure_player:
 * @self: an #LfCurses
 *
 * lf_curses_cure() on the session's player, remembering a vampire's
 * clan and dropping a cure quest's bookkeeping.
 *
 * Returns: %TRUE when something was cured
 */
gboolean
lf_curses_cure_player(LfCurses *self);

/**
 * lf_curses_save_state:
 * @self: an #LfCurses
 *
 * Returns: (transfer full): the keeper's state (`a{sv}`: "infection"
 *   (s), "region" (i), "dream" (b), "curse" (i, the curse already
 *   handled), "last-minute" (u), "previous-clan" (i), "cure-running" (b))
 */
GVariant *
lf_curses_save_state(LfCurses *self);

/**
 * lf_curses_restore_state:
 * @self: an #LfCurses
 * @state: a state lf_curses_save_state() wrote
 * @error: return location for a #GError
 *
 * Every key is optional; wrong types fail with %LF_ERROR_INVALID_DATA
 * before anything changes.
 *
 * Returns: %TRUE when restored
 */
gboolean
lf_curses_restore_state(
	LfCurses  *self,
	GVariant  *state,
	GError   **error
);

G_END_DECLS

#endif /* LF_CURSES_H */
