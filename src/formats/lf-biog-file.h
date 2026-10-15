/*
 * lf-biog-file.h - Daggerfall BIOG??T0.TXT biography questionnaire reader
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_BIOG_FILE_H
#define LF_BIOG_FILE_H

#include <gio/gio.h>
#include "lf-types.h"

G_BEGIN_DECLS

/**
 * LF_BIOG_QUESTION_COUNT:
 *
 * Every biography questionnaire has exactly this many questions.
 */
#define LF_BIOG_QUESTION_COUNT (12)

/**
 * LF_BIOG_QUESTION_LINES:
 *
 * A question's text spans at most this many lines.
 */
#define LF_BIOG_QUESTION_LINES (2)

/**
 * LF_BIOG_DEFAULT_BACKSTORY_BASE:
 *
 * TEXT.RSC id of the first class backstory; the backstory of class
 * index N is this plus N unless the file names its own
 * (lf_biog_file_get_backstory_id()).
 */
#define LF_BIOG_DEFAULT_BACKSTORY_BASE (4116)

/**
 * LfBiogEffectKind:
 * @LF_BIOG_EFFECT_SKILL: "N +M": permanent skill N changes by M
 * @LF_BIOG_EFFECT_GOLD: "GP +N" / "GP -N": gold; the sign is in value
 * @LF_BIOG_EFFECT_ITEM: "IT group index material": an item
 * @LF_BIOG_EFFECT_REPUTATION: "rN M": social group N reputation by M
 * @LF_BIOG_EFFECT_FACTION_REPUTATION: "rfN M": faction N reputation by M
 * @LF_BIOG_EFFECT_RESIST_POISON: "RP N"
 * @LF_BIOG_EFFECT_FATIGUE: "FT N"
 * @LF_BIOG_EFFECT_REACTION: "RR N", reaction roll modifier
 * @LF_BIOG_EFFECT_RESIST_DISEASE: "RD N"
 * @LF_BIOG_EFFECT_RESIST_MAGIC: "MR N"
 * @LF_BIOG_EFFECT_AVOID_HIT: "TH N", the avoid-hit modifier
 * @LF_BIOG_EFFECT_TEXT: "#N", "!N" or "?N": a backstory text macro
 *   naming TEXT.RSC record N; the prefix is kept in the effect
 * @LF_BIOG_EFFECT_UNSUPPORTED: "AE ...", "AF ..." or "AO ...", which
 *   classic defines but Daggerfall Unity does not implement
 * @LF_BIOG_EFFECT_UNKNOWN: anything else (DFU logs and ignores it)
 *
 * The answer effect commands of a biography questionnaire, as
 * interpreted by Daggerfall Unity's BiogFile.ApplyPlayerEffect().
 */
typedef enum {
	LF_BIOG_EFFECT_SKILL,
	LF_BIOG_EFFECT_GOLD,
	LF_BIOG_EFFECT_ITEM,
	LF_BIOG_EFFECT_REPUTATION,
	LF_BIOG_EFFECT_FACTION_REPUTATION,
	LF_BIOG_EFFECT_RESIST_POISON,
	LF_BIOG_EFFECT_FATIGUE,
	LF_BIOG_EFFECT_REACTION,
	LF_BIOG_EFFECT_RESIST_DISEASE,
	LF_BIOG_EFFECT_RESIST_MAGIC,
	LF_BIOG_EFFECT_AVOID_HIT,
	LF_BIOG_EFFECT_TEXT,
	LF_BIOG_EFFECT_UNSUPPORTED,
	LF_BIOG_EFFECT_UNKNOWN
} LfBiogEffectKind;

GType lf_biog_effect_kind_get_type(void) G_GNUC_CONST;
#define LF_TYPE_BIOG_EFFECT_KIND (lf_biog_effect_kind_get_type())

#define LF_TYPE_BIOG_EFFECT (lf_biog_effect_get_type())

/**
 * LfBiogEffect:
 * @kind: the command
 * @raw: the effect line as written (trimmed)
 * @prefix: for %LF_BIOG_EFFECT_TEXT the macro prefix ('#', '!' or
 *   '?'), 0 otherwise
 * @id: skill, item group, social group, faction or TEXT.RSC record
 * @value: the modifier or amount; the item's group index
 * @extra: the item's material; 0 for every other kind
 *
 * One parsed answer effect.  A boxed type; see lf_biog_effect_parse().
 */
typedef struct {
	LfBiogEffectKind  kind;
	gchar            *raw;
	gchar             prefix;
	gint              id;
	gint              value;
	gint              extra;
} LfBiogEffect;

GType
lf_biog_effect_get_type(void) G_GNUC_CONST;

/**
 * lf_biog_effect_parse:
 * @effect: one effect line of an answer
 * @error: return location for a #GError
 *
 * Interprets an effect with the rules of DFU's ApplyPlayerEffect():
 * whitespace-separated fields, "GP + 100" is read as "GP +100".
 * Unknown commands are not an error (%LF_BIOG_EFFECT_UNKNOWN).
 *
 * Returns: (transfer full) (nullable): the effect, or %NULL with
 *   %LF_ERROR_INVALID_DATA when a known command has a missing or
 *   non-numeric argument
 */
LfBiogEffect *
lf_biog_effect_parse(
	const gchar  *effect,
	GError      **error
);

/**
 * lf_biog_effect_copy:
 * @effect: an #LfBiogEffect
 *
 * Returns: (transfer full): a deep copy
 */
LfBiogEffect *
lf_biog_effect_copy(const LfBiogEffect *effect);

/**
 * lf_biog_effect_free:
 * @effect: (nullable): an #LfBiogEffect
 */
void
lf_biog_effect_free(LfBiogEffect *effect);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(LfBiogEffect, lf_biog_effect_free)

#define LF_TYPE_BIOG_FILE (lf_biog_file_get_type())

G_DECLARE_FINAL_TYPE(LfBiogFile, lf_biog_file, LF, BIOG_FILE, GObject)

/**
 * LfBiogFile:
 *
 * A BIOGccTb.TXT biography questionnaire (class cc, variant b): an
 * optional "#id" backstory line, then twelve numbered questions, each
 * followed by lettered answers whose indented lines are effect
 * commands.
 *
 * Ported from Daggerfall Unity's BiogFile (MIT).
 */

/**
 * lf_biog_file_get_filename:
 * @class_index: the class index (0-17 for the classic classes)
 * @variant: the biography variant (classic data ships only 0)
 *
 * Returns: (transfer full): the file name, e.g. "BIOG03T0.TXT"
 */
gchar *
lf_biog_file_get_filename(
	guint class_index,
	guint variant
);

/**
 * lf_biog_file_new_from_bytes:
 * @bytes: the file contents
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the questionnaire, or %NULL with
 *   %LF_ERROR_INVALID_DATA (fewer than twelve questions, a question
 *   line without its number, a bad "#id" line)
 */
LfBiogFile *
lf_biog_file_new_from_bytes(
	GBytes  *bytes,
	GError **error
);

/**
 * lf_biog_file_new_from_file:
 * @path: path to a BIOG??T?.TXT file
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the questionnaire, or %NULL
 */
LfBiogFile *
lf_biog_file_new_from_file(
	const gchar  *path,
	GError      **error
);

/**
 * lf_biog_file_get_backstory_id:
 * @self: an #LfBiogFile
 *
 * Returns: the TEXT.RSC backstory record named by a leading "#id" line,
 *   or -1 when the file has none (then
 *   %LF_BIOG_DEFAULT_BACKSTORY_BASE + class index applies)
 */
gint
lf_biog_file_get_backstory_id(LfBiogFile *self);

/**
 * lf_biog_file_get_question_count:
 * @self: an #LfBiogFile
 *
 * Returns: the number of questions (%LF_BIOG_QUESTION_COUNT)
 */
guint
lf_biog_file_get_question_count(LfBiogFile *self);

/**
 * lf_biog_file_get_question_line:
 * @self: an #LfBiogFile
 * @question: a question index
 * @line: 0 or 1
 *
 * Returns: (transfer none) (nullable): the line, "" for an unused
 *   second line, %NULL when out of range
 */
const gchar *
lf_biog_file_get_question_line(
	LfBiogFile *self,
	guint       question,
	guint       line
);

/**
 * lf_biog_file_get_answer_count:
 * @self: an #LfBiogFile
 * @question: a question index
 *
 * Returns: the number of answers, 0 when out of range
 */
guint
lf_biog_file_get_answer_count(
	LfBiogFile *self,
	guint       question
);

/**
 * lf_biog_file_get_answer_text:
 * @self: an #LfBiogFile
 * @question: a question index
 * @answer: an answer index
 *
 * Returns: (transfer none) (nullable): the answer text, %NULL when out
 *   of range
 */
const gchar *
lf_biog_file_get_answer_text(
	LfBiogFile *self,
	guint       question,
	guint       answer
);

/**
 * lf_biog_file_get_answer_effects:
 * @self: an #LfBiogFile
 * @question: a question index
 * @answer: an answer index
 *
 * The effect lines, trimmed; interpret one with lf_biog_effect_parse().
 *
 * Returns: (transfer none) (array zero-terminated=1) (nullable): the
 *   effects, %NULL when out of range
 */
const gchar * const *
lf_biog_file_get_answer_effects(
	LfBiogFile *self,
	guint       question,
	guint       answer
);

G_END_DECLS

#endif /* LF_BIOG_FILE_H */
