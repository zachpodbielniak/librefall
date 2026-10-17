/*
 * lf-chargen.h - the character creation flow
 *
 * Copyright (C) 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * M4 contract (U4.0); implemented by U4.2 (m4-chargen), porting Daggerfall
 * Unity's StartNewGameWizard and the CreateChar* windows' rules (MIT).
 * See docs/design/m4-contract.org and docs/ui/chargen.org.
 */

#if !defined(LIBREFALL_INSIDE) && !defined(LIBREFALL_COMPILATION)
#error "Only <librefall.h> can be included directly."
#endif

#ifndef LF_CHARGEN_H
#define LF_CHARGEN_H

#include <glib-object.h>

#include "lf-types.h"
#include "lf-enums.h"
#include "ui/windows/chargen/lf-character-document.h"

G_BEGIN_DECLS

/**
 * LF_CHARGEN_CLASS_QUESTION_COUNT:
 *
 * Questions of the class questionnaire (CLASSES.DAT).
 */
#define LF_CHARGEN_CLASS_QUESTION_COUNT (10)

/**
 * LF_CHARGEN_FACE_COUNT:
 *
 * Faces to choose from per race and gender.
 */
#define LF_CHARGEN_FACE_COUNT (10)

/**
 * LF_CHARGEN_MAX_NAME_LENGTH:
 *
 * Longest character name in characters (the classic name field).
 */
#define LF_CHARGEN_MAX_NAME_LENGTH (31)

#define LF_TYPE_CHARGEN (lf_chargen_get_type())
G_DECLARE_FINAL_TYPE(LfChargen, lf_chargen, LF, CHARGEN, GObject)

/**
 * lf_chargen_new:
 * @session: the session the character is for (data files through its
 *   VFS, classes, tables, random source)
 *
 * A character creation at %LF_CHARGEN_STEP_RACE with an empty
 * document.  GPU-free: the windows (lf_chargen_windows_install()) and
 * scripts (lf.chargen) drive it through the functions below; every
 * step's rules live here.  Data files are read by
 * lf_chargen_load_data().
 *
 * Returns: (transfer full): a new #LfChargen
 */
LfChargen *
lf_chargen_new(LfSession *session);

/**
 * lf_chargen_load_data:
 * @self: an #LfChargen
 * @error: return location for a #GError
 *
 * Reads what creation needs from the user's ARENA2: CLASSES.DAT, the
 * BIOG??T?.TXT questionnaires, NAMEGEN.DAT and the race table.  A
 * missing CLASSES.DAT or BIOG file only disables its step (the class
 * questionnaire, answering the biography by hand); a missing class
 * list (CLASS*.CFG) is an error.  The answer table of the class
 * questionnaire comes from the user's FALL.EXE, else from
 * data/tables/class-questions.yaml.  Without TEXT.RSC descriptions and
 * backstories fall back to short librefall notes; without NAMEGEN.DAT
 * there are no random names.  Every step function loads the data on
 * first use too; a failed load keeps nothing, so a later call retries.
 * (U4.2)
 *
 * Returns: %TRUE when creation can run
 */
gboolean
lf_chargen_load_data(
	LfChargen  *self,
	GError    **error
);

/**
 * lf_chargen_get_step:
 * @self: an #LfChargen
 *
 * Returns: the current step
 */
LfChargenStep
lf_chargen_get_step(LfChargen *self);

/**
 * lf_chargen_get_document:
 * @self: an #LfChargen
 *
 * Returns: (transfer none): the character being built
 */
LfCharacterDocument *
lf_chargen_get_document(LfChargen *self);

/**
 * lf_chargen_get_session:
 * @self: an #LfChargen
 *
 * Returns: (transfer none) (nullable): the session, %NULL once it is gone
 */
LfSession *
lf_chargen_get_session(LfChargen *self);

/**
 * lf_chargen_select_race:
 * @self: an #LfChargen
 * @race: a playable race
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_RACE -> %LF_CHARGEN_STEP_GENDER.  (U4.2)
 *
 * Returns: %TRUE when the step advanced; %FALSE with
 *   %LF_ERROR_INVALID_DATA for a wrong step or value
 */
gboolean
lf_chargen_select_race(
	LfChargen  *self,
	LfRace      race,
	GError    **error
);

/**
 * lf_chargen_select_gender:
 * @self: an #LfChargen
 * @gender: %LF_MOBILE_GENDER_MALE or %LF_MOBILE_GENDER_FEMALE
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_GENDER -> %LF_CHARGEN_STEP_CLASS_METHOD.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_select_gender(
	LfChargen       *self,
	LfMobileGender   gender,
	GError         **error
);

/**
 * lf_chargen_choose_class_method:
 * @self: an #LfChargen
 * @generate: %TRUE answers the class questionnaire, %FALSE picks from
 *   the list
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_CLASS_METHOD -> %LF_CHARGEN_STEP_CLASS_QUESTIONS (ten
 * distinct questions of the 40 drawn from the session's random source)
 * or %LF_CHARGEN_STEP_CLASS_LIST.  (U4.2)
 *
 * Returns: %TRUE when the step advanced; %FALSE with %LF_ERROR_NOT_FOUND
 *   for the questionnaire without CLASSES.DAT
 */
gboolean
lf_chargen_choose_class_method(
	LfChargen  *self,
	gboolean    generate,
	GError    **error
);

/**
 * lf_chargen_get_class_question:
 * @self: an #LfChargen
 *
 * Returns: the class question being asked, 0 ..
 *   %LF_CHARGEN_CLASS_QUESTION_COUNT - 1 (meaningful at
 *   %LF_CHARGEN_STEP_CLASS_QUESTIONS)
 */
guint
lf_chargen_get_class_question(LfChargen *self);

/**
 * lf_chargen_answer_class_question:
 * @self: an #LfChargen
 * @answer: 0 (a), 1 (b) or 2 (c)
 * @error: return location for a #GError
 *
 * Tallies the answer (warrior, rogue, mage as CLASSES.DAT says).  After
 * the last question the class CLASSES.DAT selects is suggested
 * (lf_chargen_get_suggested_class()): its TEXT.RSC description, which
 * asks whether the character should be of that class, is the
 * #LfChargen::message and the step stays at
 * %LF_CHARGEN_STEP_CLASS_QUESTIONS until
 * lf_chargen_confirm_suggested_class() answers it (Daggerfall Unity's
 * Yes / No box of CreateCharClassQuestions.EndQuestions).  When no class
 * matches the step moves to %LF_CHARGEN_STEP_CLASS_LIST.  A further
 * answer while the suggestion waits is refused.  (U4.2)
 *
 * Returns: %TRUE when the answer was taken
 */
gboolean
lf_chargen_answer_class_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
);

/**
 * lf_chargen_get_suggested_class:
 * @self: an #LfChargen
 *
 * Returns: the classic class (0 .. 17) the answered questionnaire
 *   suggests and that waits for lf_chargen_confirm_suggested_class(), or
 *   -1 when no suggestion waits
 */
gint
lf_chargen_get_suggested_class(LfChargen *self);

/**
 * lf_chargen_confirm_suggested_class:
 * @self: an #LfChargen
 * @accept: %TRUE for "Yes", %FALSE for "No"
 * @error: return location for a #GError
 *
 * The answer to the questionnaire's suggestion: "Yes" makes the class
 * the document's and moves to %LF_CHARGEN_STEP_BIOGRAPHY_METHOD; "No"
 * turns it down and moves to %LF_CHARGEN_STEP_CLASS_LIST (Daggerfall
 * Unity: `noClassIndex`, the wizard then shows the class list).  (U4.2)
 *
 * Returns: %TRUE when the step advanced; %FALSE with
 *   %LF_ERROR_INVALID_DATA when no suggestion waits
 */
gboolean
lf_chargen_confirm_suggested_class(
	LfChargen  *self,
	gboolean    accept,
	GError    **error
);

/**
 * lf_chargen_select_class:
 * @self: an #LfChargen
 * @class_index: a classic class 0 .. 17, or -1 for a custom class
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_CLASS_LIST -> %LF_CHARGEN_STEP_BIOGRAPHY_METHOD, or
 * %LF_CHARGEN_STEP_CUSTOM_CLASS for -1.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_select_class(
	LfChargen  *self,
	gint        class_index,
	GError    **error
);

/**
 * lf_chargen_set_custom_class:
 * @self: an #LfChargen
 * @career: the class the custom class window built (name, skills,
 *   attributes, hit points per level, special advantages and
 *   disadvantages as career flags; a reference is taken)
 * @reputation: (array fixed-size=5): reputation adjustments per
 *   #LfSocialGroup chosen in the reputation box
 * @error: return location for a #GError
 *
 * Validates the class against the custom class rules (DFU
 * CreateCharCustomClass: a name of 1 .. 15 characters, twelve distinct
 * skills, attributes 10 .. 75 adding up to 400, 4 .. 30 hit points per
 * level, the difficulty dagger within -12 .. 40 as computed from the
 * class's fields, reputation -10 .. 10 adding up to 0; each refusal also
 * shows its classic note as #LfChargen::message), stores a copy with the
 * dagger's advancement multiplier, picks the most similar classic
 * class for the biography questionnaire (DFU
 * BiogFile.GetClassAffinityIndex) and moves to
 * %LF_CHARGEN_STEP_BIOGRAPHY_METHOD.  @career is not changed.  (U4.2)
 *
 * Returns: %TRUE when the class was accepted
 */
gboolean
lf_chargen_set_custom_class(
	LfChargen   *self,
	LfCareer    *career,
	const gint  *reputation,
	GError     **error
);

/**
 * lf_chargen_choose_biography_method:
 * @self: an #LfChargen
 * @answer_questions: %TRUE answers the questionnaire by hand; %FALSE
 *   answers every question at random (the random answers' reputation
 *   changes are reported through #LfChargen::message)
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_BIOGRAPHY_METHOD -> %LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS
 * or %LF_CHARGEN_STEP_NAME.  A random one of the class's BIOG variants
 * is used.  Without a BIOG file the random biography is empty.  (U4.2)
 *
 * Returns: %TRUE when the step advanced; %FALSE with %LF_ERROR_NOT_FOUND
 *   for answering by hand without a BIOG file
 */
gboolean
lf_chargen_choose_biography_method(
	LfChargen  *self,
	gboolean    answer_questions,
	GError    **error
);

/**
 * lf_chargen_get_biography_question:
 * @self: an #LfChargen
 *
 * Returns: the biography question being asked (meaningful at
 *   %LF_CHARGEN_STEP_BIOGRAPHY_QUESTIONS)
 */
guint
lf_chargen_get_biography_question(LfChargen *self);

/**
 * lf_chargen_answer_biography_question:
 * @self: an #LfChargen
 * @answer: index of the answer (0 = a)
 * @error: return location for a #GError
 *
 * Records the answer's effects; after the last question the backstory
 * is generated and the step moves to %LF_CHARGEN_STEP_NAME.  (U4.2)
 *
 * Returns: %TRUE when the answer was taken
 */
gboolean
lf_chargen_answer_biography_question(
	LfChargen  *self,
	guint       answer,
	GError    **error
);

/**
 * lf_chargen_random_name:
 * @self: an #LfChargen
 *
 * A random name for the document's race and gender (NAMEGEN.DAT through
 * #LfNameGenerator).  (U4.2)
 *
 * Returns: (transfer full) (nullable): the name, %NULL without
 *   NAMEGEN.DAT
 */
gchar *
lf_chargen_random_name(LfChargen *self);

/**
 * lf_chargen_set_name:
 * @self: an #LfChargen
 * @name: 1 .. %LF_CHARGEN_MAX_NAME_LENGTH printable characters
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_NAME -> %LF_CHARGEN_STEP_FACE; at
 * %LF_CHARGEN_STEP_SUMMARY it renames in place.  Surrounding spaces are
 * trimmed.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_set_name(
	LfChargen    *self,
	const gchar  *name,
	GError      **error
);

/**
 * lf_chargen_set_face:
 * @self: an #LfChargen
 * @face_index: 0 .. %LF_CHARGEN_FACE_COUNT - 1
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_FACE -> %LF_CHARGEN_STEP_BONUS_STATS, rolling the
 * starting attributes, bonus points and maximum health (DFU
 * CreateCharAddBonusStats) the first time and whenever the class changed
 * since the last roll; at %LF_CHARGEN_STEP_SUMMARY it only changes the
 * face.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_set_face(
	LfChargen  *self,
	gint        face_index,
	GError    **error
);

/**
 * lf_chargen_reroll_attributes:
 * @self: an #LfChargen
 * @error: return location for a #GError
 *
 * Rolls the starting attributes, bonus points and maximum health again
 * (the classic "Reroll" button).  (U4.2)
 *
 * Returns: %TRUE at %LF_CHARGEN_STEP_BONUS_STATS
 */
gboolean
lf_chargen_reroll_attributes(
	LfChargen  *self,
	GError    **error
);

/**
 * lf_chargen_add_attribute_points:
 * @self: an #LfChargen
 * @attribute: an attribute
 * @points: points to move from the bonus pool into @attribute
 *   (negative moves them back; never below the rolled value, never
 *   above 100)
 * @error: return location for a #GError
 *
 * At %LF_CHARGEN_STEP_BONUS_STATS and %LF_CHARGEN_STEP_SUMMARY.  The
 * whole amount moves or nothing does.  (U4.2)
 *
 * Returns: %TRUE when the points moved
 */
gboolean
lf_chargen_add_attribute_points(
	LfChargen    *self,
	LfAttribute   attribute,
	gint          points,
	GError      **error
);

/**
 * lf_chargen_add_skill_points:
 * @self: an #LfChargen
 * @skill: a primary, major or minor skill of the class
 * @points: bonus points to add (negative removes them)
 * @error: return location for a #GError
 *
 * Distributes the bonus skill points (DFU CreateCharAddBonusSkills:
 * separate pools of six for primary, major and minor skills; never
 * below the rolled value, never above 100), at
 * %LF_CHARGEN_STEP_BONUS_SKILLS and %LF_CHARGEN_STEP_SUMMARY.  (U4.2)
 *
 * Returns: %TRUE when the points moved
 */
gboolean
lf_chargen_add_skill_points(
	LfChargen  *self,
	LfSkill     skill,
	gint        points,
	GError    **error
);

/**
 * lf_chargen_select_reflexes:
 * @self: an #LfChargen
 * @reflexes: the reflexes
 * @error: return location for a #GError
 *
 * %LF_CHARGEN_STEP_REFLEXES -> %LF_CHARGEN_STEP_SUMMARY; at the summary
 * it changes them in place.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_select_reflexes(
	LfChargen   *self,
	LfReflexes   reflexes,
	GError     **error
);

/**
 * lf_chargen_has_path_page:
 * @self: an #LfChargen
 *
 * Returns: %TRUE when the windows show the path page after the reflexes
 *   (M11: `progression.leveling-choice` or `progression.specialisations`)
 */
gboolean
lf_chargen_has_path_page(LfChargen *self);

/**
 * lf_chargen_set_path:
 * @self: an #LfChargen
 * @leveling: the character's leveling mode
 * @specialisation: the character's arcane specialisation (none for none)
 * @error: return location for a #GError
 *
 * The path page (M11, U11.4), at the reflexes or the summary step: the
 * leveling mode (any with `progression.leveling-choice`, else only
 * `progression.leveling`) and a specialisation (with
 * `progression.specialisations`).  Refusals are %LF_ERROR_UNSUPPORTED
 * (an option is off) or %LF_ERROR_INVALID_DATA (a step or value); the
 * document keeps its path then.
 *
 * Returns: %TRUE when set
 */
gboolean
lf_chargen_set_path(
	LfChargen         *self,
	LfLevelingMode     leveling,
	LfSpecialisation   specialisation,
	GError           **error
);

/**
 * lf_chargen_next:
 * @self: an #LfChargen
 * @error: return location for a #GError
 *
 * Accepts a step that has no choice of its own: the bonus attribute
 * step and the bonus skill step (rolling the skills when the class or
 * the biography changed), each once no points are left; otherwise the
 * classic "distribute your bonus points" note is the #LfChargen::message
 * and the call fails with %LF_ERROR_INVALID_DATA.  (U4.2)
 *
 * Returns: %TRUE when the step advanced
 */
gboolean
lf_chargen_next(
	LfChargen  *self,
	GError    **error
);

/**
 * lf_chargen_accept:
 * @self: an #LfChargen
 * @error: return location for a #GError
 *
 * At %LF_CHARGEN_STEP_SUMMARY: validates the document, moves to
 * %LF_CHARGEN_STEP_DONE and emits #LfChargen::finished.  (U4.2)
 *
 * Returns: %TRUE when the character is finished
 */
gboolean
lf_chargen_accept(
	LfChargen  *self,
	GError    **error
);

/**
 * lf_chargen_back:
 * @self: an #LfChargen
 *
 * The previous step, as each classic window's "cancel" leads (DFU
 * StartNewGameWizard *_OnClose cancel branches): gender, class list and
 * summary (its Restart) go to the race; class method to gender;
 * questions to class method; custom class and biography method to the
 * class list; biography questions and name to the biography method;
 * face to name; bonus attributes to face; bonus skills to bonus
 * attributes; reflexes to bonus skills.  At %LF_CHARGEN_STEP_RACE it
 * emits #LfChargen::cancelled instead.  (U4.2)
 *
 * Returns: %TRUE when the step changed
 */
gboolean
lf_chargen_back(LfChargen *self);

/**
 * lf_chargen_roll_random:
 * @self: an #LfChargen
 * @error: return location for a #GError
 *
 * A complete random character (`start.skip-chargen`): race, gender, a
 * classic class, random biography answers, a NAMEGEN name, a face,
 * rolled attributes with the bonus points spread, bonus skills spread,
 * average reflexes.  Moves to %LF_CHARGEN_STEP_DONE and emits
 * #LfChargen::finished.  Draws from the session's random source.
 * (U4.2)
 *
 * Returns: (transfer none) (nullable): the finished document
 */
LfCharacterDocument *
lf_chargen_roll_random(
	LfChargen  *self,
	GError    **error
);

/**
 * LfChargen::step-changed:
 * @chargen: the #LfChargen
 * @step: the new #LfChargenStep
 *
 * The flow moved to another step; the windows show its window.
 */

/**
 * LfChargen::message:
 * @chargen: the #LfChargen
 * @text: a player-facing note (the reputation changes of random
 *   biography answers, why a choice was refused)
 *
 * A message box for the windows; scripts and tests may ignore it.
 */

/**
 * LfChargen::finished:
 * @chargen: the #LfChargen
 * @document: the finished #LfCharacterDocument
 *
 * Creation is complete (lf_chargen_accept() or lf_chargen_roll_random());
 * the front end starts the new game with @document.
 */

/**
 * LfChargen::cancelled:
 * @chargen: the #LfChargen
 *
 * The player backed out of the first step; the front end returns to the
 * title menu.
 */

G_END_DECLS

#endif /* LF_CHARGEN_H */
