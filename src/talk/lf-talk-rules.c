/*
 * lf-talk-rules.c - the rules of talk, macros and rumours as pure code
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tables and arithmetic of Daggerfall Unity's TalkManager, MacroHelper
 * and DaggerfallDateTime (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop, https://github.com/Interkarma/daggerfall-unity):
 * the reaction and knowledge tables DFU extracted from FALL.EXE (record
 * numbers and modifiers only), the greeting records, the compass
 * directions, the building groups, the "tell me about" organizations
 * and the regional "any X" topics, and the English words DFU's
 * Internal_Strings table gives the macros (month, day, sign and season
 * names, pronouns, titles, crimes, legal standing).  No Bethesda text:
 * every sentence the player reads comes from the user's TEXT.RSC.  See
 * docs/talk/talk.org and docs/talk/macros.org.
 */

#include <math.h>
#include <string.h>

#include "talk/lf-talk-private.h"

/* --- tables (DFU TalkManager fields) --- */

/* questionTypeReactionMods (DFU's change from classic's
 * { 10, -5, 0, 0, 0, -10, -5, -5 }) */
static const gint question_reaction_mods[8] = { 5, 0, 0, 0, 5, 0, 0, 0 };

/* reaction modifiers of Etiquette and Streetwise by social group */
static const gint etiquette_mods[5] = { -10, 5, 10, 15, -15 };
static const gint streetwise_mods[5] = { 10, 5, -10, -15, 15 };

/* answers by social group (3 each: dislike, neutral, like), the first 15
 * when the NPC does not know, the last 15 when it does; commoners and
 * merchants in their corrected order (DFU's note) */
static const guint answers_to_directions[30] = {
	7251, 7266, 7281, 7250, 7265, 7280, 7252, 7267, 7282, 7253, 7268, 7283, 7304, 7269, 7284,
	7256, 7271, 7286, 7255, 7270, 7285, 7257, 7272, 7287, 7258, 7273, 7288, 7259, 7274, 7289
};
static const guint answers_to_non_directions[30] = {
	7251, 7266, 7281, 7250, 7265, 7280, 7252, 7267, 7282, 7253, 7268, 7283, 7304, 7269, 7284,
	7261, 7276, 7291, 7260, 7275, 7290, 7262, 7277, 7292, 7263, 7278, 7293, 7264, 7279, 7294
};

/* knowledge modifiers: 8 classic questions x 5 social groups */
static const gint knowledge_modifiers[40] = {
	5,  7,  0,  0,  4,  1,  2, -2,  3,  7, -3,  0,  7,  2,  4,  4,  3, -2, -4, -3,
	0,  3,  5,  2,  0, -4, -3, -6, -3,  4, -7, -5,  7,  0,  1, -1,  1,  6,  4,  2
};

/* greeting records (FALL.EXE): three per greeting index (very like,
 * like or neutral, dislike) */
static const guint greetings[27] = {
	8550, 8551, 8552, 8553, 8554, 8555, 8556, 8557, 8558, 8559, 8560, 8561, 8562, 8562,
	8563, 8564, 8564, 8565, 8566, 8566, 8567, 8568, 8568, 8569, 8570, 8570, 8571
};

/* infoFactionIDs: the organizations of "tell me about" */
static const gint organizations[LF_TALK_ORGANIZATION_COUNT] = {
	42, 40, 108, 129, 306, 353, 41, 67, 82, 84, 88, 92, 94, 106, 36, 83, 85,
	89, 93, 95, 99, 107, 37, 368, 408, 409, 410, 411, 413, 414, 415, 416, 417, 98
};

/* FactionsAndBuildings: temples and orders by faction id, then stores
 * by building type */
static const gint regional_targets[LF_TALK_REGIONAL_COUNT] = {
	0x1A, 0x15, 0x1D, 0x1B, 0x23, 0x18, 0x21, 0x16, 0x19E, 0x170, 0x19D, 0x198, 0x19A, 0x19B,
	0x199, 0x19F, 0x1A0, 0x1A1, 0x28, 0x29, 0x0F, 0x0A, 0x0D, 0x2, 0x0, 0x3, 0x5, 0x6, 0x8, 0xC
};

/* the MAPS.BSA key bit index of each regional topic (DFU's lookUpIndexes) */
static const guint8 regional_lookup[LF_TALK_REGIONAL_COUNT] = {
	0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x19, 0x1A, 0x1B, 0x1D, 0x1E, 0x1F, 0x20,
	0x21, 0x22, 0x23, 0x24, 0x27, 0x00, 0x0B, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x0A, 0x0C
};

/* the regions of the knightly orders (topics 8 .. 17) */
static const gint order_regions[10] = {
	0x05, 0x11, 0x12, 0x14, 0x15, 0x16, 0x17, 0x2B, 0x33, 0x37
};

/* DFU Internal_Strings "buildingNames", the "Any %s" captions */
static const gchar *const regional_names[LF_TALK_REGIONAL_COUNT] = {
	"Any Temple of Akatosh", "Any Temple of Arkay", "Any Temple of Dibella",
	"Any Temple of Julianos", "Any Temple of Kynareth", "Any Temple of Mara",
	"Any Temple of Stendarr", "Any Temple of Zen", "Any Order of the Raven",
	"Any Knights of the Dragon", "Any Knights of the Owl", "Any Order of the Candle",
	"Any Knights of the Flame", "Any Host of the Horn", "Any Knights of the Rose",
	"Any Knights of the Wheel", "Any Order of the Scarab", "Any Knights of the Hawk",
	"Any Mages Guild", "Any Fighters Guild", "Any Tavern", "Any Library",
	"Any Weapon Smith", "Any Armorer", "Any Alchemist", "Any Bank", "Any Bookstore",
	"Any Clothing store", "Any Gem store", "Any Pawn shop"
};

static const gchar *const month_names[12] = {
	"Morning Star", "Sun's Dawn", "First Seed", "Rain's Hand", "Second Seed", "Midyear",
	"Sun's Height", "Last Seed", "Hearthfire", "Frostfall", "Sun's Dusk", "Evening Star"
};

static const gchar *const weekday_names[7] = {
	"Sundas", "Morndas", "Tirdas", "Middas", "Turdas", "Fredas", "Loredas"
};

static const gchar *const sign_names[12] = {
	"The Ritual", "The Lover", "The Lord", "The Mage", "The Shadow", "The Steed",
	"The Apprentice", "The Warrior", "The Lady", "The Tower", "The Atronach", "The Thief"
};

static const gchar *const season_names[4] = { "Fall", "Spring", "Summer", "Winter" };

/* --- text --- */

/* whether a token ends a line (the separators DFU turns into spaces) */
static gboolean
token_breaks_line(const LfTextToken *token)
{
	switch (token->type) {
	case LF_TEXT_TOKEN_NEW_LINE:
	case LF_TEXT_TOKEN_JUSTIFY_LEFT:
	case LF_TEXT_TOKEN_JUSTIFY_CENTER:
	case LF_TEXT_TOKEN_END_OF_PAGE:
		return TRUE;
	default:
		return FALSE;
	}
}

/*
 * lf_talk_tokens_to_variants:
 * DFU TokensToString per subrecord.  A pending break is written only
 * between two non-empty texts, so a record's trailing break never
 * leaves a dangling separator.
 */
GPtrArray *
lf_talk_tokens_to_variants(
	GPtrArray   *tokens,
	const gchar *line_break
){
	GPtrArray *variants;
	GString *current;
	gboolean pending;
	guint i;

	variants = g_ptr_array_new_with_free_func(g_free);
	current = g_string_new(NULL);
	pending = FALSE;
	for (i = 0; tokens != NULL && i < tokens->len; i++) {
		const LfTextToken *token;

		token = (const LfTextToken *)g_ptr_array_index(tokens, i);
		if (token->type == LF_TEXT_TOKEN_SUBRECORD_SEPARATOR ||
		    token->type == LF_TEXT_TOKEN_END_OF_RECORD) {
			if (current->len > 0)
				g_ptr_array_add(variants, g_string_free(current, FALSE));
			else
				g_string_free(current, TRUE);
			current = g_string_new(NULL);
			pending = FALSE;
			if (token->type == LF_TEXT_TOKEN_END_OF_RECORD)
				break;
			continue;
		}
		if (token_breaks_line(token)) {
			pending = current->len > 0;
			continue;
		}
		if (token->type != LF_TEXT_TOKEN_TEXT || token->text == NULL || token->text[0] == '\0')
			continue;
		if (pending) {
			/* no doubled spaces when the text already has one */
			if (!(current->len > 0 && current->str[current->len - 1] == ' ') &&
			    token->text[0] != ' ')
				g_string_append(current, line_break);
			pending = FALSE;
		}
		g_string_append(current, token->text);
	}
	if (current->len > 0)
		g_ptr_array_add(variants, g_string_free(current, FALSE));
	else
		g_string_free(current, TRUE);
	return variants;
}

/* --- macros --- */

/* DFU MACRO_TERMINATORS */
static gboolean
is_macro_terminator(gchar c)
{
	return c == '\0' || strchr(" %.,'?!/(){}[]\";:|\n\t", c) != NULL;
}

const gchar *
lf_talk_macro_end(const gchar *text)
{
	const gchar *p;

	p = text + 1;
	while (!is_macro_terminator(*p))
		p++;
	return p;
}

/*
 * lf_talk_symbol_end:
 * Quest symbols: one to three '_' (or '=' / '==') then a name of
 * letters, digits and '_' characters closed by '_'.  The name must
 * start with a letter or digit so "__" or "a_b" in prose stay text.
 */
const gchar *
lf_talk_symbol_end(const gchar *text)
{
	const gchar *p;
	const gchar *last;

	p = text;
	if (*p == '=') {
		p++;
		if (*p == '=')
			p++;
	} else if (*p == '_') {
		guint n;

		n = 0;
		while (*p == '_' && n < 3) {
			p++;
			n++;
		}
	} else {
		return NULL;
	}
	if (!g_ascii_isalnum(*p))
		return NULL;
	last = NULL;
	while (g_ascii_isalnum(*p) || *p == '_') {
		if (*p == '_')
			last = p;
		p++;
	}
	/* the closing '_' is the last one of the run (names may hold '_') */
	if (last == NULL)
		return NULL;
	return last + 1;
}

const gchar *
lf_talk_day_suffix(gint day)
{
	if (day == 1 || day == 21)
		return "st";
	if (day == 2 || day == 22)
		return "nd";
	if (day == 3 || day == 23)
		return "rd";
	return "th";
}

const gchar *
lf_talk_month_name(gint month)
{
	return month >= 0 && month < 12 ? month_names[month] : "";
}

const gchar *
lf_talk_weekday_name(gint weekday)
{
	return weekday >= 0 && weekday < 7 ? weekday_names[weekday] : "";
}

const gchar *
lf_talk_birth_sign_name(gint month)
{
	return month >= 0 && month < 12 ? sign_names[month] : "";
}

const gchar *
lf_talk_season_name(gint season)
{
	return season >= 0 && season < 4 ? season_names[season] : "";
}

const gchar *
lf_talk_race_name(LfRace race)
{
	switch (race) {
	case LF_RACE_BRETON:   return "Breton";
	case LF_RACE_REDGUARD: return "Redguard";
	case LF_RACE_NORD:     return "Nord";
	case LF_RACE_DARK_ELF: return "Dark Elf";
	case LF_RACE_HIGH_ELF: return "High Elf";
	case LF_RACE_WOOD_ELF: return "Wood Elf";
	case LF_RACE_KHAJIIT:  return "Khajiit";
	case LF_RACE_ARGONIAN: return "Argonian";
	case LF_RACE_NONE:
	default:
		return NULL;
	}
}

gint
lf_talk_faction_race(LfRace race)
{
	switch (race) {
	case LF_RACE_NORD:     return 0;
	case LF_RACE_KHAJIIT:  return 1;
	case LF_RACE_REDGUARD: return 2;
	case LF_RACE_BRETON:   return 3;
	case LF_RACE_ARGONIAN: return 4;
	case LF_RACE_WOOD_ELF: return 5;
	case LF_RACE_HIGH_ELF: return 6;
	case LF_RACE_DARK_ELF: return 7;
	case LF_RACE_NONE:
	default:
		return -1;
	}
}

const gchar *
lf_talk_ruler_title(gint ruler)
{
	static const gchar *const titles[12] = {
		"King", "Queen", "Duke", "Duchess", "Marquis", "Marquise",
		"Count", "Countess", "Baron", "Baroness", "Lord", "Lady"
	};

	return ruler >= 1 && ruler <= 12 ? titles[ruler - 1] : "Lord";
}

const gchar *
lf_talk_crime_name(LfCrime crime)
{
	static const gchar *const names[16] = {
		"None", "Attempted Breaking and Entering", "Trespassing", "Breaking and Entering",
		"Assault", "Murder", "Tax Evasion", "Criminal Conspiracy", "Vagrancy", "Smuggling",
		"Piracy", "High Treason", "Pickpocketing", "Theft", "Treason", "Loan Default"
	};

	return (gint)crime >= 0 && (gint)crime < 16 ? names[(gint)crime] : "None";
}

/* DFU LegalReputation's thresholds */
const gchar *
lf_talk_legal_reputation_name(gint reputation)
{
	if (reputation > 80)
		return "revered";
	if (reputation > 60)
		return "esteemed";
	if (reputation > 40)
		return "honored";
	if (reputation > 20)
		return "admired";
	if (reputation > 10)
		return "respected";
	if (reputation > 0)
		return "dependable";
	if (reputation == 0)
		return "a common citizen";
	if (reputation < -80)
		return "hated";
	if (reputation < -60)
		return "pond scum";
	if (reputation < -40)
		return "a villain";
	if (reputation < -20)
		return "a criminal";
	if (reputation < -10)
		return "a scoundrel";
	return "undependable";
}

const gchar *
lf_talk_location_type_name(LfLocationType type)
{
	switch (type) {
	case LF_LOCATION_TYPE_TOWN_CITY:       return "city";
	case LF_LOCATION_TYPE_TOWN_VILLAGE:    return "village";
	case LF_LOCATION_TYPE_TOWN_HAMLET:     return "hamlet";
	case LF_LOCATION_TYPE_HOME_FARMS:      return "farm";
	case LF_LOCATION_TYPE_HOME_POOR:       return "shack";
	case LF_LOCATION_TYPE_HOME_WEALTHY:    return "manor";
	case LF_LOCATION_TYPE_TAVERN:          return "community";
	case LF_LOCATION_TYPE_RELIGION_TEMPLE: return "temple";
	case LF_LOCATION_TYPE_RELIGION_CULT:   return "shrine";
	default:
		return "place";
	}
}

const gchar *
lf_talk_pronoun(
	LfMobileGender gender,
	gint           which
){
	gboolean female;

	female = gender == LF_MOBILE_GENDER_FEMALE;
	switch (which) {
	case 2:
		return female ? "her" : "him";
	case 3:
		return female ? "her" : "his";
	case 4:
		return female ? "hers" : "his";
	case 5:
		return female ? "herself" : "himself";
	case 1:
	default:
		return female ? "she" : "he";
	}
}

gchar *
lf_talk_capitalize(const gchar *text)
{
	gchar *copy;

	copy = g_strdup(text != NULL ? text : "");
	if (copy[0] != '\0')
		copy[0] = g_ascii_toupper(copy[0]);
	return copy;
}

/* --- reactions --- */

gint
lf_talk_reaction_to_player(
	gint faction_rep,
	gint biography_mod,
	gint social_rep,
	gint legal_rep
){
	return faction_rep + biography_mod + social_rep + MIN(legal_rep, 0);
}

gint
lf_talk_classic_question_index(LfTalkQuestion question)
{
	switch (question) {
	case LF_TALK_QUESTION_LOCAL_BUILDING:
	case LF_TALK_QUESTION_REGIONAL:
		return 0;
	case LF_TALK_QUESTION_PERSON:
		return 1;
	case LF_TALK_QUESTION_THING:
		return 2;
	case LF_TALK_QUESTION_WORK:
		return 3;
	case LF_TALK_QUESTION_QUEST_LOCATION:
	case LF_TALK_QUESTION_ORGANIZATION:
		return 4;
	case LF_TALK_QUESTION_QUEST_PERSON:
		return 5;
	case LF_TALK_QUESTION_QUEST_ITEM:
		return 6;
	default:
		return 2;
	}
}

/* social groups above the underworld (DFU: 5 and up) count as merchants */
static gint
clamp_social_group(gint social_group)
{
	if (social_group < 0 || social_group >= LF_SOCIAL_GROUP_COUNT)
		return LF_SOCIAL_GROUP_MERCHANTS;
	return social_group;
}

gint
lf_talk_tone_modifier(
	LfTalkTone tone,
	gint       social_group,
	gboolean   skill_roll_failed
){
	gint group;

	group = clamp_social_group(social_group);
	if (tone == LF_TALK_TONE_POLITE)
		return etiquette_mods[group] + (skill_roll_failed ? -10 : 5);
	if (tone == LF_TALK_TONE_BLUNT)
		return streetwise_mods[group] + (skill_roll_failed ? -10 : 5);
	return 0;
}

gint
lf_talk_reaction_value(
	gint           personality,
	LfTalkQuestion question,
	gint           tone_modifier
){
	return personality / 5 + question_reaction_mods[lf_talk_classic_question_index(question)] +
	       tone_modifier;
}

gint
lf_talk_reaction_level(
	gint           personality,
	LfTalkQuestion question,
	gint           tone_modifier,
	gint           roll_to_beat
){
	return lf_talk_reaction_level_of(lf_talk_reaction_value(personality, question, tone_modifier),
	                                 roll_to_beat);
}

gint
lf_talk_reaction_level_of(
	gint reaction,
	gint roll_to_beat
){
	if (reaction < roll_to_beat)
		return 0;
	/* DFU lowered classic's + 30 to + 20 */
	if (reaction < roll_to_beat + 20)
		return 1;
	return 2;
}

gint
lf_talk_knowledge_roll_to_beat(
	LfTalkQuestion question,
	gint           social_group
){
	return knowledge_modifiers[lf_talk_classic_question_index(question) * 5 +
	                           clamp_social_group(social_group)] + 10;
}

guint
lf_talk_answer_record(
	gboolean directions,
	gboolean knows,
	gint     social_group,
	gint     reaction_level
){
	guint index;

	index = (knows ? 15u : 0u) + 3u * (guint)clamp_social_group(social_group) +
	        (guint)CLAMP(reaction_level, 0, 2);
	return directions ? answers_to_directions[index] : answers_to_non_directions[index];
}

guint
lf_talk_greeting_record(guint index)
{
	return index < G_N_ELEMENTS(greetings) ? greetings[index] : greetings[G_N_ELEMENTS(greetings) - 1];
}

/* DFU GetNPCGreetingRecord's reaction thresholds (0, 10, 30) */
guint
lf_talk_mood_greeting_record(gint reaction)
{
	if (reaction >= 30)
		return LF_TALK_TEXT_GREETING_VERY_LIKE;
	if (reaction >= 10)
		return LF_TALK_TEXT_GREETING_LIKE;
	if (reaction >= 0)
		return LF_TALK_TEXT_GREETING_NEUTRAL;
	return LF_TALK_TEXT_GREETING_DISLIKE;
}

/* --- places --- */

const gchar *
lf_talk_direction_name(
	gfloat east,
	gfloat north
){
	gdouble length;
	gdouble angle;

	length = sqrt((gdouble)east * (gdouble)east + (gdouble)north * (gdouble)north);
	if (length < 1e-6)
		return "this place";
	angle = acos((gdouble)east / length) / G_PI * 180.0;
	if (north < 0.0f)
		angle = 360.0 - angle;
	if (angle < 22.5 || angle >= 337.5)
		return "east";
	if (angle < 67.5)
		return "northeast";
	if (angle < 112.5)
		return "north";
	if (angle < 157.5)
		return "northwest";
	if (angle < 202.5)
		return "west";
	if (angle < 247.5)
		return "southwest";
	if (angle < 292.5)
		return "south";
	return "southeast";
}

const gchar *
lf_talk_building_group(LfBuildingType type)
{
	switch (type) {
	case LF_BUILDING_TYPE_ALCHEMIST:      return "Alchemists";
	case LF_BUILDING_TYPE_ARMORER:        return "Armorers";
	case LF_BUILDING_TYPE_BANK:           return "Banks";
	case LF_BUILDING_TYPE_BOOKSELLER:     return "Bookstores";
	case LF_BUILDING_TYPE_CLOTHING_STORE: return "Clothing stores";
	case LF_BUILDING_TYPE_GEM_STORE:      return "Gem stores";
	case LF_BUILDING_TYPE_GENERAL_STORE:  return "General stores";
	case LF_BUILDING_TYPE_GUILD_HALL:     return "Guilds";
	case LF_BUILDING_TYPE_LIBRARY:        return "Libraries";
	case LF_BUILDING_TYPE_PAWN_SHOP:      return "Pawn shops";
	case LF_BUILDING_TYPE_TAVERN:         return "Taverns";
	case LF_BUILDING_TYPE_WEAPON_SMITH:   return "Weapon smiths";
	case LF_BUILDING_TYPE_TEMPLE:         return "Local temples";
	default:
		return NULL;
	}
}

gint
lf_talk_organization_faction(guint index)
{
	return index < LF_TALK_ORGANIZATION_COUNT ? organizations[index] : -1;
}

const gchar *
lf_talk_regional_name(guint index)
{
	return index < LF_TALK_REGIONAL_COUNT ? regional_names[index] : NULL;
}

/* bit @shift (counted from the top of the byte as DFU's shifts do) */
static gint
key_bit(
	guint8 byte,
	guint  shift_left
){
	return (gint)((guint8)(byte << shift_left) >> 7);
}

gint
lf_talk_regional_in_location(
	guint32 key,
	guint   index
){
	guint8 temple_flags;
	guint8 store_flags;
	guint8 guild_flags;
	guint lookup;

	if (index >= LF_TALK_REGIONAL_COUNT)
		return 0;
	temple_flags = (guint8)(key & 0xff);
	store_flags = (guint8)((key >> 8) & 0xff);
	guild_flags = (guint8)((key >> 16) & 0xff);
	lookup = regional_lookup[index];
	switch (lookup) {
	case 0x00: return store_flags & 1;          /* tavern */
	case 0x03: return key_bit(store_flags, 6);  /* weapon smith */
	case 0x04: return key_bit(store_flags, 5);  /* armorer */
	case 0x05: return key_bit(store_flags, 4);  /* alchemist */
	case 0x06: return key_bit(store_flags, 3);  /* bank */
	case 0x07: return key_bit(store_flags, 2);  /* bookstore */
	case 0x08: return key_bit(store_flags, 1);  /* clothing store */
	case 0x0A: return store_flags >> 7;         /* gem store */
	case 0x0B: return guild_flags & 1;          /* library */
	case 0x0C: return key_bit(guild_flags, 1);  /* pawn shop */
	case 0x0D:                                  /* temples by god */
		switch (regional_targets[index]) {
		case 21: return key_bit(temple_flags, 6);   /* Arkay */
		case 22: return temple_flags >> 7;          /* Zen */
		case 24: return key_bit(temple_flags, 2);   /* Mara */
		case 26: return temple_flags & 1;           /* Akatosh */
		case 27: return key_bit(temple_flags, 4);   /* Julianos */
		case 29: return key_bit(temple_flags, 5);   /* Dibella */
		case 33: return key_bit(temple_flags, 1);   /* Stendarr */
		case 35: return key_bit(temple_flags, 3);   /* Kynareth */
		default: return 0;
		}
	case 0x19: case 0x1A: case 0x1B: case 0x1D: case 0x1E:
	case 0x1F: case 0x20: case 0x21: case 0x22: case 0x23:
		return key_bit(guild_flags, 6);         /* knightly orders */
	case 0x24: return key_bit(guild_flags, 5);  /* the mages guild */
	case 0x27: return key_bit(guild_flags, 2);  /* the fighters guild */
	default:
		return 0;
	}
}

gint
lf_talk_regional_target(
	guint     index,
	gboolean *by_type
){
	if (by_type != NULL)
		*by_type = index >= 20;
	return index < LF_TALK_REGIONAL_COUNT ? regional_targets[index] : -1;
}

gint
lf_talk_regional_order_region(guint index)
{
	return index >= 8 && index <= 17 ? order_regions[index - 8] : -1;
}
