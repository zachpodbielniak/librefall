/*
 * lf-chargen-private.h - internals of character creation
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Not installed and not introspected.  Shared by the files of
 * src/ui/windows/chargen/ (the flow, its data, the custom class rules,
 * the windows) and by the lf.chargen script module:
 *
 *   lf-chargen.c          the step machine (LfChargen)
 *   lf-chargen-data.c     what creation reads from ARENA2: the class
 *                         questionnaire (TEXT.RSC 9000, the answer table
 *                         of FALL.EXE), BIOG questionnaires, TEXT.RSC
 *                         records with the biography macros, backstories
 *   lf-chargen-custom.c   the custom class rules: special advantages and
 *                         disadvantages, the difficulty dagger, the
 *                         reputation box, the class affinity
 *   lf-chargen-windows.c  the classic windows
 *
 * Every rule lives in one of the first three files; the windows and the
 * scripts only call them.  The functions are exported (not
 * G_GNUC_INTERNAL) so tests/test-chargen.c can check the rules
 * directly, as the other private headers do.  Portions are ports of Daggerfall Unity's
 * StartNewGameWizard, CreateChar* windows, StatsRollout, SkillsRollout,
 * BiogFile and BiogFileMCP (MIT License, Copyright (C) 2009-2023
 * Daggerfall Workshop); see docs/licenses.org and docs/ui/chargen.org.
 */

#ifndef LF_CHARGEN_PRIVATE_H
#define LF_CHARGEN_PRIVATE_H

#include "librefall.h"

G_BEGIN_DECLS

/* ------------------------------------------------------------------ */
/* numbers of the classic rules                                        */
/* ------------------------------------------------------------------ */

/* the class questionnaire: 10 of the 40 TEXT.RSC questions, 3 answers */
#define LF_CHARGEN_QUESTION_POOL      (40)
#define LF_CHARGEN_CLASS_ANSWERS      (3)
#define LF_CHARGEN_QUESTION_RECORD    (9000)

/* the three questionnaire paths (answer table values, tally order) */
#define LF_CHARGEN_PATH_WARRIOR       (0)
#define LF_CHARGEN_PATH_ROGUE         (1)
#define LF_CHARGEN_PATH_MAGE          (2)
#define LF_CHARGEN_PATH_COUNT         (3)

/* the classic classes CLASS00 .. CLASS17 */
#define LF_CHARGEN_CLASSIC_CLASSES    (18)

/* StatsRollout: 0 .. 10 added to each class attribute, a 6 .. 14 pool */
#define LF_CHARGEN_ATTRIBUTE_ROLL_MAX (10)
#define LF_CHARGEN_BONUS_POOL_MIN     (6)
#define LF_CHARGEN_BONUS_POOL_MAX     (14)

/* SkillsRollout: rolled minima and the per-group bonus pool */
#define LF_CHARGEN_PRIMARY_SKILL_MIN  (28)
#define LF_CHARGEN_MAJOR_SKILL_MIN    (18)
#define LF_CHARGEN_MINOR_SKILL_MIN    (13)
#define LF_CHARGEN_SKILL_ROLL_MAX     (3)
#define LF_CHARGEN_OTHER_SKILL_MIN    (3)
#define LF_CHARGEN_OTHER_SKILL_MAX    (6)
#define LF_CHARGEN_SKILL_POOL         (6)

/* the skill groups of a career (pool indices) */
#define LF_CHARGEN_GROUP_PRIMARY      (0)
#define LF_CHARGEN_GROUP_MAJOR        (1)
#define LF_CHARGEN_GROUP_MINOR        (2)
#define LF_CHARGEN_GROUP_COUNT        (3)

/* the biography questionnaire's answer buttons (BIOG00I0.IMG) */
#define LF_CHARGEN_BIOGRAPHY_ANSWERS  (10)

/* BIOG variants probed per class (BIOGccT0 .. BIOGccT9) */
#define LF_CHARGEN_BIOGRAPHY_VARIANTS (10)

/* TEXT.RSC records the flow and the windows show */
#define LF_CHARGEN_TEXT_DISTRIBUTE_POINTS (14)
#define LF_CHARGEN_TEXT_REPUTATION_CHANGE (35)
#define LF_CHARGEN_TEXT_CLASS_DESCRIPTION (2100)
#define LF_CHARGEN_TEXT_GENDER            (2200)
#define LF_CHARGEN_TEXT_SET_SKILLS        (300)
#define LF_CHARGEN_TEXT_NAME_CLASS        (301)
#define LF_CHARGEN_TEXT_DISTRIBUTE_STATS  (302)
#define LF_CHARGEN_TEXT_BALANCE_ZERO      (303)
#define LF_CHARGEN_TEXT_DAGGER_IN_RED     (306)
#define LF_CHARGEN_TEXT_REFLEXES          (307)
#define LF_CHARGEN_TEXT_CUSTOM_HELP       (2400)

/* custom classes (CreateCharCustomClass, CreateCharReputationWindow) */
#define LF_CHARGEN_CUSTOM_HP_MIN          (4)
#define LF_CHARGEN_CUSTOM_HP_MAX          (30)
#define LF_CHARGEN_CUSTOM_HP_DEFAULT      (8)
#define LF_CHARGEN_CUSTOM_DIFFICULTY_MIN  (-12)
#define LF_CHARGEN_CUSTOM_DIFFICULTY_MAX  (40)
#define LF_CHARGEN_CUSTOM_ATTRIBUTE_MIN   (10)
#define LF_CHARGEN_CUSTOM_ATTRIBUTE_MAX   (75)
#define LF_CHARGEN_CUSTOM_ATTRIBUTE_BASE  (50)
#define LF_CHARGEN_CUSTOM_REPUTATION_MAX  (10)
#define LF_CHARGEN_CUSTOM_ITEMS_MAX       (7)
#define LF_CHARGEN_CUSTOM_NAME_MAX        (15)

/* ------------------------------------------------------------------ */
/* the flow object                                                     */
/* ------------------------------------------------------------------ */

struct _LfChargen {
	GObject               parent_instance;

	GWeakRef              session;
	LfChargenStep         step;
	LfCharacterDocument  *document;
	guint                 class_question;
	guint                 biography_question;

	/* --- data (lf_chargen_load_data()) --- */
	gboolean              loaded;
	GPtrArray            *classes;          /* LfCareer or NULL per class */
	LfClassesDat         *classes_dat;      /* NULL: no questionnaire */
	guint8                answer_table[LF_CHARGEN_QUESTION_POOL * LF_CHARGEN_CLASS_ANSWERS];
	gchar                *answer_source;    /* "fall-exe 1.07.213", "scan", "table" */
	LfTextRsc            *text;             /* NULL: no TEXT.RSC */
	LfNamegenFile        *namegen;          /* NULL: no NAMEGEN.DAT */
	LfNameGenerator      *names;
	LfRaceTemplate       *races[LF_RACE_COUNT + 1];   /* by LfRace; [0] unused */
	LfRandom             *own_random;       /* without a session random source */

	/* --- class questionnaire --- */
	guint                 questions[LF_CHARGEN_CLASS_QUESTION_COUNT];
	guint                 tallies[LF_CHARGEN_PATH_COUNT];
	gint                  suggested_class;  /* the questionnaire's class, -1 */

	/* --- biography --- */
	LfBiogFile           *biog;             /* the questionnaire answered */
	GPtrArray            *effects;          /* gchar*, tagged as DFU AddEffect */
	gint                  rep_changes[LF_SOCIAL_GROUP_COUNT];

	/* --- attributes and skills --- */
	LfCareer             *rolled_for;       /* the career the attributes were rolled for (ref) */
	gboolean              skills_need_roll;
	gint                  skill_pools[LF_CHARGEN_GROUP_COUNT];
	gboolean              roll_saved;
	gint                  saved_starting[LF_ATTRIBUTE_COUNT];
	gint                  saved_working[LF_ATTRIBUTE_COUNT];
	gint                  saved_pool;
};

/* ------------------------------------------------------------------ */
/* the flow (lf-chargen.c)                                             */
/* ------------------------------------------------------------------ */

/* the session's random source (a fixed-seed fallback without one) */
LfRandom *
lf_chargen_get_random(LfChargen *self);

/* emits LfChargen::message */
void
lf_chargen_emit_message(
	LfChargen   *self,
	const gchar *text
);

/* loads the data unless lf_chargen_load_data() already did */
gboolean
lf_chargen_ensure_data(
	LfChargen  *self,
	GError    **error
);

/* the careers by class number (elements may be NULL) */
GPtrArray *
lf_chargen_get_classes(LfChargen *self);

/* the template of @race (NULL for none) */
LfRaceTemplate *
lf_chargen_get_race_template(
	LfChargen *self,
	LfRace     race
);

/* the race whose provinces have colour @index on TAMRIEL2.IMG, or NONE */
LfRace
lf_chargen_race_for_map_index(
	LfChargen *self,
	guint      index
);

/* whether the class questionnaire, the biography by hand and random
 * names are available (the files exist) */
gboolean
lf_chargen_has_class_questions(LfChargen *self);

gboolean
lf_chargen_has_biography(LfChargen *self);

gboolean
lf_chargen_has_names(LfChargen *self);

/* the counts of the answers so far (warrior, rogue, mage) */
guint
lf_chargen_get_class_tally(
	LfChargen *self,
	guint      path
);

/* the question (0 .. 39 of TEXT.RSC 9000) asked at position @position */
guint
lf_chargen_question_index(
	LfChargen *self,
	guint      position
);

/* the remaining bonus skill points of a group */
gint
lf_chargen_get_skill_pool(
	LfChargen *self,
	guint      group
);

/* the group of @skill in the document's career, or -1 */
gint
lf_chargen_skill_group(
	LfChargen *self,
	LfSkill    skill
);

/* "Save roll" / "Load roll" of the bonus attribute window */
gboolean
lf_chargen_save_roll(
	LfChargen  *self,
	GError    **error
);

gboolean
lf_chargen_load_roll(
	LfChargen  *self,
	GError    **error
);

/* ------------------------------------------------------------------ */
/* data (lf-chargen-data.c)                                            */
/* ------------------------------------------------------------------ */

/*
 * fills @table (40 x 3 paths) from FALL.EXE (known size, then the
 * structural scan) or the fallback of data/tables/class-questions.yaml;
 * @out_source names where it came from.  FALSE only when neither is
 * usable.
 */
gboolean
lf_chargen_data_load_answer_table(
	LfVfs     *vfs,
	LfTables  *tables,
	guint8    *table,
	gchar    **out_source,
	GError   **error
);

/*
 * the answer table inside a whole FALL.EXE: the offset of a row of
 * class-questions.yaml whose size matches and validates, else the only
 * validating offset of a scan; -1 when there is none or several
 */
gint64
lf_chargen_data_find_answer_table(
	GBytes    *fall_exe,
	LfTables  *tables,
	gchar    **out_source
);

/*
 * the text of question @index (0 .. 39) of TEXT.RSC record 9000 as
 * lines, the "N." prefix removed; NULL without TEXT.RSC or the record
 */
gchar **
lf_chargen_data_class_question_lines(
	LfTextRsc *text,
	guint      index
);

/* a TEXT.RSC record as lines (JUSTIFY/NEW_LINE tokens break lines),
 * with the biography macros expanded for @self; NULL without it */
gchar **
lf_chargen_data_record_lines(
	LfChargen *self,
	gint       record
);

/* the same joined with newlines; NULL without it */
gchar *
lf_chargen_data_record_text(
	LfChargen *self,
	gint       record
);

/* loads BIOG<class>T<variant>.TXT; NULL (with @error) when missing */
LfBiogFile *
lf_chargen_data_load_biog(
	LfChargen  *self,
	gint        class_index,
	gint        variant,
	GError    **error
);

/* the variants of BIOG<class>T?.TXT that exist, ascending */
GArray *
lf_chargen_data_biography_variants(
	LfChargen *self,
	gint       class_index
);

/* BiogFile.AddEffect: text macros are tagged with the question index */
void
lf_chargen_data_add_effect(
	LfChargen   *self,
	const gchar *effect,
	guint        question
);

/* BiogFile.DigestRepChanges into self->rep_changes */
void
lf_chargen_data_digest_reputation(LfChargen *self);

/*
 * BiogFile.GenerateBackstory: the backstory record (the BIOG file's
 * "#id" or 4116 + class) with every macro expanded, as lines; an empty
 * array without TEXT.RSC
 */
gchar **
lf_chargen_data_generate_backstory(LfChargen *self);

/* the reputation note after the biography (record 35, or a summary) */
gchar *
lf_chargen_data_reputation_message(LfChargen *self);

/* ------------------------------------------------------------------ */
/* custom classes (lf-chargen-custom.c)                                */
/* ------------------------------------------------------------------ */

/* CreateCharSpecialAdvantageWindow's entries, advantages first */
typedef enum {
	LF_CHARGEN_ADV_ACUTE_HEARING,
	LF_CHARGEN_ADV_ADRENALINE_RUSH,
	LF_CHARGEN_ADV_ATHLETICISM,
	LF_CHARGEN_ADV_BONUS_TO_HIT,
	LF_CHARGEN_ADV_EXPERTISE,
	LF_CHARGEN_ADV_IMMUNITY,
	LF_CHARGEN_ADV_INCREASED_MAGERY,
	LF_CHARGEN_ADV_RAPID_HEALING,
	LF_CHARGEN_ADV_REGENERATE_HEALTH,
	LF_CHARGEN_ADV_RESISTANCE,
	LF_CHARGEN_ADV_SPELL_ABSORPTION,
	LF_CHARGEN_ADV_CRITICAL_WEAKNESS,
	LF_CHARGEN_ADV_DAMAGE,
	LF_CHARGEN_ADV_DARKNESS_POWERED_MAGERY,
	LF_CHARGEN_ADV_FORBIDDEN_ARMOR,
	LF_CHARGEN_ADV_FORBIDDEN_MATERIAL,
	LF_CHARGEN_ADV_FORBIDDEN_SHIELDS,
	LF_CHARGEN_ADV_FORBIDDEN_WEAPONRY,
	LF_CHARGEN_ADV_INABILITY_TO_REGEN,
	LF_CHARGEN_ADV_LIGHT_POWERED_MAGERY,
	LF_CHARGEN_ADV_LOW_TOLERANCE,
	LF_CHARGEN_ADV_PHOBIA,
	LF_CHARGEN_ADV_COUNT
} LfChargenAdvantageKind;

/* the first disadvantage */
#define LF_CHARGEN_ADV_FIRST_DISADVANTAGE (LF_CHARGEN_ADV_CRITICAL_WEAKNESS)

/* one picked entry: the kind and its option (-1 for kinds without) */
typedef struct {
	LfChargenAdvantageKind kind;
	gint                   option;
} LfChargenAdvantage;

/* the entry's list label ("Acute Hearing") and stable nick ("acute-hearing") */
const gchar *
lf_chargen_advantage_label(LfChargenAdvantageKind kind);

const gchar *
lf_chargen_advantage_nick(LfChargenAdvantageKind kind);

gboolean
lf_chargen_advantage_is_disadvantage(LfChargenAdvantageKind kind);

/* the options of the second picker (0 for kinds without), their
 * labels and nicks */
guint
lf_chargen_advantage_option_count(LfChargenAdvantageKind kind);

const gchar *
lf_chargen_advantage_option_label(
	LfChargenAdvantageKind kind,
	gint                   option
);

const gchar *
lf_chargen_advantage_option_nick(
	LfChargenAdvantageKind kind,
	gint                   option
);

/* "resistance:fire" -> entry; FALSE for an unknown nick */
gboolean
lf_chargen_advantage_parse(
	const gchar        *text,
	LfChargenAdvantage *out
);

/* the difficulty points of one entry (GetAdvDisAdjustment) */
gint
lf_chargen_advantage_cost(const LfChargenAdvantage *entry);

/*
 * CannotAddAdvantage: whether @candidate may join @list (no duplicate,
 * no incompatible pair, one magery/darkness/light entry, at most 7 per
 * side); FALSE with a reason in @error
 */
gboolean
lf_chargen_advantage_can_add(
	const LfChargenAdvantage *list,
	guint                     n_list,
	const LfChargenAdvantage *candidate,
	GError                  **error
);

/* ParseCareerData: writes the entry into @career's fields */
void
lf_chargen_advantage_apply(
	LfCareer                 *career,
	const LfChargenAdvantage *entry
);

/* a custom class before editing: no name or skills, attributes 50,
 * 8 hit points per level, spell points x0.5 */
LfCareer *
lf_chargen_custom_career_new(void);

/*
 * the difficulty points of a custom class from its fields: the hit
 * points per level against 8, plus every advantage and disadvantage
 * its fields hold (the inverse of lf_chargen_advantage_apply())
 */
gint
lf_chargen_custom_difficulty(const LfCareer *career);

/* 0.3 + 2.7 * (difficulty + 12) / 52 */
gdouble
lf_chargen_custom_advancement(gint difficulty);

/* the dagger's top (CUST08I0.IMG) for @difficulty, CUST00I0 pixels */
gint
lf_chargen_custom_dagger_y(gint difficulty);

/*
 * validates a custom class and its reputation box (name, twelve
 * distinct skills, hit points, attributes 10 .. 75 adding up to
 * 8 x 50, reputation -10 .. 10 adding up to 0, the dagger in range);
 * FALSE with LF_ERROR_INVALID_DATA and the classic message's record in
 * @out_record (-1 when there is none)
 */
gboolean
lf_chargen_custom_validate(
	const LfCareer  *career,
	const gint      *reputation,
	gint            *out_record,
	GError         **error
);

/* BiogFile.GetClassAffinityIndex over the classic classes */
gint
lf_chargen_custom_affinity(
	const LfCareer *custom,
	GPtrArray      *classes
);

/* ------------------------------------------------------------------ */
/* the player (lf-character-document.c)                                */
/* ------------------------------------------------------------------ */

/*
 * BiogFile.ApplyPlayerEffect for one effect line; text macros, the
 * unimplemented AE/AF/AO and faction reputation (no factions before M6)
 * are skipped.  Returns FALSE for a line the parser rejects (logged by
 * the caller, as DFU logs and goes on).
 */
gboolean
lf_character_document_apply_effect(
	LfPlayer     *player,
	LfSession    *session,
	const gchar  *effect,
	GError      **error
);

/* BiogFile.GetSkillEffects: the skill changes of the effect lines */
void
lf_character_document_skill_effects(
	const LfCharacterDocument *self,
	gint                      *out_skills
);

G_END_DECLS

#endif /* LF_CHARGEN_PRIVATE_H */
