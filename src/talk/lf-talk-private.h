/*
 * lf-talk-private.h - the rules of talk, macros and rumours as pure code
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected; exported (not G_GNUC_INTERNAL)
 * for tests/test-talk.c, like the other units' private headers.  The parts of Daggerfall Unity's
 * TalkManager and MacroHelper (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop) that are plain arithmetic or table lookups live
 * here as functions of their inputs, so lf-talk-manager.c, lf-macros.c
 * and lf-rumor-mill.c share them and tests/test-talk.c checks them
 * without a session, a FACTION.TXT or a town.  See docs/talk/talk.org.
 */

#ifndef LF_TALK_PRIVATE_H
#define LF_TALK_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* --- TEXT.RSC record ids the talk system reads (FALL.EXE / DFU) --- */

#define LF_TALK_TEXT_JOKE                 (200)   /* %jok */
#define LF_TALK_TEXT_OATH_BASE            (201)   /* %oth: + faction race */
#define LF_TALK_TEXT_ORGANIZATION_BASE    (860)   /* tell me about an organization */
#define LF_TALK_TEXT_REGIONAL_FOUND       (10)    /* "any X": the town that has one */
#define LF_TALK_TEXT_REGIONAL_NONE        (11)    /* "any X": none in the region */
#define LF_TALK_TEXT_OUT_OF_NEWS          (1457)
#define LF_TALK_TEXT_NO_RESPONSE          (7205)
#define LF_TALK_TEXT_GREETING_DISLIKE     (7206)
#define LF_TALK_TEXT_GREETING_NEUTRAL     (7207)
#define LF_TALK_TEXT_GREETING_LIKE        (7208)
#define LF_TALK_TEXT_GREETING_VERY_LIKE   (7209)
#define LF_TALK_TEXT_WORK_CAPTION         (7211)
#define LF_TALK_TEXT_ASK_TELL_ME_ABOUT    (7212)  /* + tone */
#define LF_TALK_TEXT_PC_GREETING          (7215)  /* + tone */
#define LF_TALK_TEXT_PC_FOLLOW_UP         (7218)  /* + tone */
#define LF_TALK_TEXT_PC_GREETING_NAME     (7221)  /* + tone: what the player calls a stranger */
#define LF_TALK_TEXT_ASK_WHERE_IS         (7225)  /* + tone */
#define LF_TALK_TEXT_ASK_NEWS             (7231)  /* + tone */
#define LF_TALK_TEXT_MARK_ON_MAP          (7332)
#define LF_TALK_TEXT_DIRECTIONS           (7333)
#define LF_TALK_TEXT_WORK_REFUSED         (8075)
#define LF_TALK_TEXT_WORK_NEUTRAL         (8076)
#define LF_TALK_TEXT_WORK_FRIENDLY        (8077)
#define LF_TALK_TEXT_WORK_NONE            (8078)

/* the rumour mill's rumour types (DFU RumorType) and the classic type
 * of a rumour without faction meaning */
#define LF_TALK_RUMOR_COMMON              (0)
#define LF_TALK_RUMOR_QUEST               (1)
#define LF_TALK_RUMOR_TYPE_GENERAL        (100)

/* a rumour lasts this many classic minutes (DFU AddNonQuestRumor) */
#define LF_TALK_RUMOR_LIFETIME            (43140u)

/* DFU ChanceToRevealLocationOnMap, in percent */
#define LF_TALK_REVEAL_ON_MAP_PERCENT     (35)

/* the organizations of "tell me about" (DFU infoFactionIDs) */
#define LF_TALK_ORGANIZATION_COUNT        (34)

/* "any X" regional topics (DFU FactionsAndBuildings) */
#define LF_TALK_REGIONAL_COUNT            (30)

/* --- text --- */

/*
 * lf_talk_tokens_to_variants:
 * The subrecords of a TEXT.RSC record's tokens (DFU's random
 * variants, separated by 0xff), each as one string: text tokens in
 * order, a line break (0x00, 0xfc, 0xfd, end of page) becomes
 * @line_break when the text on both sides is not empty.  Returns a
 * GPtrArray of gchar * (owned), never empty for a record with text.
 */
GPtrArray *
lf_talk_tokens_to_variants(
	GPtrArray   *tokens,
	const gchar *line_break
);

/* --- macros --- */

/*
 * lf_talk_macro_end:
 * Where the macro starting at @text (its '%') ends: DFU's
 * MACRO_TERMINATORS (space and punctuation) or the end of the string.
 */
const gchar *
lf_talk_macro_end(const gchar *text);

/*
 * lf_talk_symbol_end:
 * A quest symbol at @text ("_name_", "=name_", "==name_", "__name_",
 * "___name_"): returns the character after its closing '_', or NULL
 * when @text does not start one.
 */
const gchar *
lf_talk_symbol_end(const gchar *text);

/* "1st", "2nd", "3rd", "4th" .. "11th" .. "21st" (DFU GetSuffix) */
const gchar *
lf_talk_day_suffix(gint day);

const gchar *
lf_talk_month_name(gint month);

const gchar *
lf_talk_weekday_name(gint weekday);

const gchar *
lf_talk_birth_sign_name(gint month);

const gchar *
lf_talk_season_name(gint season);

/* the race's display name ("Dark Elf"), NULL for none */
const gchar *
lf_talk_race_name(LfRace race);

/* the faction race (FACTION.TXT race field) of a race, DFU
 * RaceTemplate.GetFactionRaceFromRace; -1 for none */
gint
lf_talk_faction_race(LfRace race);

/* DFU GetRulerTitle: King, Queen, Duke .. Lady (Lord by default) */
const gchar *
lf_talk_ruler_title(gint ruler);

/* %cri: the crime's name, "None" for none */
const gchar *
lf_talk_crime_name(LfCrime crime);

/* %ltn: "revered" .. "hated" for a legal reputation */
const gchar *
lf_talk_legal_reputation_name(gint reputation);

/* %ct: "city", "village", ... for a location type */
const gchar *
lf_talk_location_type_name(LfLocationType type);

/* a pronoun of a gender: @which 1 he/she, 2 him/her, 3 his/her (his,
 * her), 4 his/hers, 5 himself/herself */
const gchar *
lf_talk_pronoun(
	LfMobileGender gender,
	gint           which
);

/* @text with its first letter upper case (newly allocated) */
gchar *
lf_talk_capitalize(const gchar *text);

/* --- reactions --- */

/*
 * lf_talk_reaction_to_player:
 * DFU GetReactionToPlayer: the faction's reputation, the biography's
 * reaction modifier, the player's reputation with the social group;
 * librefall adds a negative legal reputation of the region (a criminal
 * finds people colder; DFU ignores the law here).
 */
gint
lf_talk_reaction_to_player(
	gint faction_rep,
	gint biography_mod,
	gint social_rep,
	gint legal_rep
);

/* classic question index 0 .. 7 (DFU GetClassicQuestionIndex) */
gint
lf_talk_classic_question_index(LfTalkQuestion question);

/*
 * lf_talk_tone_modifier:
 * The tone's part of a reaction: polite uses Etiquette with
 * etiquetteReactionMods, blunt Streetwise with streetwiseReactionMods
 * (by social group, a group above underworld counting as merchants),
 * plus 5 when the skill roll succeeds or -10 when it fails; normal is 0.
 */
gint
lf_talk_tone_modifier(
	LfTalkTone tone,
	gint       social_group,
	gboolean   skill_roll_failed
);

/*
 * lf_talk_reaction_level:
 * DFU GetReactionToPlayer_0_1_2: personality / 5 + the question's
 * modifier + the tone modifier against a roll of 0 .. 20: 0 dislikes
 * (below the roll), 1 neutral (below the roll + 20), 2 likes.
 */
gint
lf_talk_reaction_level(
	gint           personality,
	LfTalkQuestion question,
	gint           tone_modifier,
	gint           roll_to_beat
);

/* the reaction value of lf_talk_reaction_level() before the roll */
gint
lf_talk_reaction_value(
	gint           personality,
	LfTalkQuestion question,
	gint           tone_modifier
);

/* a reaction value against the roll: 0, 1 or 2 */
gint
lf_talk_reaction_level_of(
	gint reaction,
	gint roll_to_beat
);

/* the roll (1 .. 20) the NPC must make to know about a topic: DFU's
 * knowledgeModifiers[question * 5 + group] + 10 */
gint
lf_talk_knowledge_roll_to_beat(
	LfTalkQuestion question,
	gint           social_group
);

/* the TEXT.RSC record of a "where is" (@directions) or other answer:
 * DFU answersToDirections / answersToNonDirections */
guint
lf_talk_answer_record(
	gboolean directions,
	gboolean knows,
	gint     social_group,
	gint     reaction_level
);

/* DFU's greetings table (FALL.EXE): index 0 .. 26 */
guint
lf_talk_greeting_record(guint index);

/*
 * lf_talk_mood_greeting_record:
 * The greeting of a person without a faction greeting by the reaction
 * (7206 dislike .. 7209 likes very much).
 */
guint
lf_talk_mood_greeting_record(gint reaction);

/* --- places --- */

/*
 * lf_talk_direction_name:
 * DFU DirectionVector2DirectionHintString: "east", "northeast", ...
 * for a vector of @east, @north (any length but zero: "this place").
 */
const gchar *
lf_talk_direction_name(
	gfloat east,
	gfloat north
);

/* the "where is" group caption of a building type ("Taverns"), NULL
 * for types without a group (DFU BuildingTypeToGroupString) */
const gchar *
lf_talk_building_group(LfBuildingType type);

/* the organization faction ids of "tell me about" */
gint
lf_talk_organization_faction(guint index);

/* the "any X" caption of a regional topic */
const gchar *
lf_talk_regional_name(guint index);

/*
 * lf_talk_regional_in_location:
 * DFU CheckLocationKeyForRegionalBuilding: 1 when a location whose
 * MAPS.BSA key is @key has the regional topic @index's building.
 */
gint
lf_talk_regional_in_location(
	guint32 key,
	guint   index
);

/* the faction id or building type of a regional topic (DFU
 * FactionsAndBuildings); @by_type TRUE for stores (index 20 ..) */
gint
lf_talk_regional_target(
	guint     index,
	gboolean *by_type
);

/* the region a knightly order topic belongs to, -1 for the others */
gint
lf_talk_regional_order_region(guint index);

/* --- the rumour mill (lf-rumor-mill.c) --- */

/*
 * LfTalkRumor:
 * One entry of the mill (DFU RumorMillEntry): common rumours keep
 * their faction and region for %fx1, %fx2 and %reg; quest rumours
 * their run and variants.
 */
typedef struct {
	gint      kind;          /* LF_TALK_RUMOR_COMMON or _QUEST */
	guint64   quest_uid;
	gint      faction1;
	gint      faction2;
	gint      region;        /* -1 any */
	gint      type;          /* classic rumour type */
	gint      flags;         /* 1: a sign's message (not spoken) */
	guint32   time_limit;    /* classic minutes; 0 forever */
	gint      text_id;       /* TEXT.RSC record, 0 none */
	GPtrArray *variants;     /* gchar *: the texts */
} LfTalkRumor;

/* the rumours of the mill (LfTalkRumor *, borrowed) */
GPtrArray *
lf_rumor_mill_peek(LfRumorMill *self);

/*
 * lf_rumor_mill_pick_rumor:
 * DFU GetValidRumors + WeightedRandomRumor: the spoken rumours valid
 * in @region (signs and other regions' rumours skipped; a rumour of a
 * faction flagged 1 skipped three times in four), one picked with
 * @quest_weight for quest rumours, 1 for the others.  NULL when none.
 */
const LfTalkRumor *
lf_rumor_mill_pick_rumor(
	LfRumorMill    *self,
	LfRandom       *random,
	gint            region,
	gint            quest_weight,
	LfFactionTable *factions
);

/* --- the macros (lf-macros.c) --- */

/* the session's TEXT.RSC (loaded once), NULL without one */
LfTextRsc *
lf_macros_get_text(LfMacros *self);

/* one of a record's variants as written (no expansion), NULL without */
gchar *
lf_macros_get_record_text(
	LfMacros *self,
	guint     id
);

/*
 * lf_macros_set_rumor:
 * The faction and region context of %fx1, %fx2, %fl1, %fl2, %ol1,
 * %lt1 and %reg (DFU MacroHelper.SetFactionIdsAndRegionID); -1 resets.
 */
void
lf_macros_set_rumor(
	LfMacros *self,
	gint      faction1,
	gint      faction2,
	gint      region
);

/* the player's current region index, -1 outside any (the session's) */
gint
lf_macros_current_region(LfMacros *self);

/* a full name of the region's name bank and @gender (random gender
 * for %LF_MOBILE_GENDER_UNSPECIFIED); NULL without NAMEGEN.DAT */
gchar *
lf_macros_random_name(
	LfMacros       *self,
	LfMobileGender  gender
);

/* the talk system's own macros (lf-talk-manager.c): the conversation's
 * context while a person talks, NULL otherwise */
gchar *
lf_talk_manager_resolve_macro(
	LfTalkManager *self,
	const gchar   *macro
);

G_END_DECLS

#endif /* LF_TALK_PRIVATE_H */
